#include "project.hpp"

#include <spatialindex/SpatialIndex.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <queue>
#include <random>
#include <stdexcept>
#include <tuple>

namespace {

bool coordinate_order(const Point &a, const Point &b)
{
    return std::tie(a.x, a.y, a.id) < std::tie(b.x, b.y, b.id);
}

void append_sorted(Points &result, const Point &point)
{
    if (result.empty() || point.y < result.back().y ||
        (point.x == result.back().x && point.y == result.back().y)) {
        result.push_back(point);
    }
}

Points divide_skyline(const Points &points, size_t begin, size_t end, size_t ways)
{
    Points result;
    if (end - begin <= 32) {
        for (size_t i = begin; i < end; ++i) {
            append_sorted(result, points[i]);
        }
        return result;
    }
    const size_t count = end - begin;
    const size_t parts = std::min(ways, count);
    for (size_t part = 0; part < parts; ++part) {
        const size_t first = begin + count * part / parts;
        const size_t last = begin + count * (part + 1) / parts;
        for (const Point &point : divide_skyline(points, first, last, ways)) {
            append_sorted(result, point);
        }
    }
    return result;
}

class BerkeleyStorage : public SpatialIndex::IStorageManager {
public:
    BerkeleyStorage(Store &store, DB *pages, bool writable)
        : store_(store), pages_(pages), writable_(writable) {}

    void loadByteArray(SpatialIndex::id_type id, uint32_t &length,
                       uint8_t **data) override
    {
        const std::string bytes = store_.get(pages_, integer_key(id));
        if (bytes.size() > std::numeric_limits<uint32_t>::max()) {
            throw std::runtime_error("R-tree page is too large");
        }
        length = static_cast<uint32_t>(bytes.size());
        *data = new uint8_t[length];
        std::memcpy(*data, bytes.data(), length);
    }

    void storeByteArray(SpatialIndex::id_type &id, uint32_t length,
                        const uint8_t *const data) override
    {
        if (!writable_) {
            // query destruction rewrites the unchanged index header
            if (id == SpatialIndex::StorageManager::NewPage) {
                throw std::runtime_error("Cannot allocate an R-tree page during a query");
            }
            return;
        }
        if (id == SpatialIndex::StorageManager::NewPage) {
            id = next_id_++;
        }
        store_.put(pages_, integer_key(id), data, length);
    }

    void deleteByteArray(SpatialIndex::id_type id) override
    {
        if (!writable_) {
            throw std::runtime_error("Cannot delete an R-tree page during a query");
        }
        std::string bytes = integer_key(id);
        DBT key{};
        key.data = bytes.data();
        key.size = static_cast<uint32_t>(bytes.size());
        const int error = pages_->del(pages_, nullptr, &key, 0);
        if (error != 0) {
            throw std::runtime_error(db_strerror(error));
        }
    }

    void flush() override
    {
        if (writable_) {
            store_.sync();
        }
    }

private:
    Store &store_;
    DB *pages_;
    bool writable_;
    SpatialIndex::id_type next_id_ = 0;
};

struct Candidate {
    Point lower;
    bool data;
};

struct CandidateOrder {
    bool operator()(const Candidate &a, const Candidate &b) const
    {
        const double a_distance = a.lower.x + a.lower.y;
        const double b_distance = b.lower.x + b.lower.y;
        return std::tie(a_distance, a.lower.x, a.lower.y, a.lower.id, a.data) >
               std::tie(b_distance, b.lower.x, b.lower.y, b.lower.id, b.data);
    }
};

class SkylineStrategy : public SpatialIndex::IQueryStrategy {
public:
    Points result;

    void getNextEntry(const SpatialIndex::IEntry &entry,
                      SpatialIndex::id_type &next, bool &fetch) override
    {
        const auto *node = dynamic_cast<const SpatialIndex::INode *>(&entry);
        if (node == nullptr) {
            throw std::runtime_error("R-tree query returned an unexpected entry");
        }
        for (uint32_t i = 0; i < node->getChildrenCount(); ++i) {
            SpatialIndex::IShape *raw_shape = nullptr;
            node->getChildShape(i, &raw_shape);
            std::unique_ptr<SpatialIndex::IShape> shape(raw_shape);
            SpatialIndex::Region region;
            shape->getMBR(region);
            Point lower{static_cast<uint64_t>(node->getChildIdentifier(i)),
                        region.getLow(0), region.getLow(1)};
            if (!is_dominated(lower)) {
                pending_.push({lower, node->isLeaf()});
            }
        }
        fetch = false;
        while (!pending_.empty()) {
            const Candidate candidate = pending_.top();
            pending_.pop();
            if (is_dominated(candidate.lower)) {
                continue;
            }
            if (!candidate.data) {
                next = static_cast<SpatialIndex::id_type>(candidate.lower.id);
                fetch = true;
                return;
            }
            result.push_back(candidate.lower);
            frontier_.emplace(candidate.lower.x, candidate.lower.y);
        }
    }

private:
    bool is_dominated(const Point &point) const
    {
        auto it = frontier_.upper_bound(point.x);
        if (it == frontier_.begin()) {
            return false;
        }
        --it;
        return it->second < point.y ||
               (it->second == point.y && it->first < point.x);
    }

    std::priority_queue<Candidate, std::vector<Candidate>, CandidateOrder> pending_;
    std::map<double, double> frontier_;
};

bool dominates_nd(const NdPoint &a, const NdPoint &b)
{
    // equal coordinates keep both records in the skyline
    bool strict = false;
    for (size_t i = 0; i < a.coordinates.size(); ++i) {
        if (a.coordinates[i] > b.coordinates[i]) {
            return false;
        }
        strict = strict || a.coordinates[i] < b.coordinates[i];
    }
    return strict;
}

struct NdCandidate {
    NdPoint lower;
    double distance;
    bool data;
};

struct NdCandidateOrder {
    bool operator()(const NdCandidate &a, const NdCandidate &b) const
    {
        return std::tie(a.distance, a.lower.coordinates, a.lower.id, a.data) >
               std::tie(b.distance, b.lower.coordinates, b.lower.id, b.data);
    }
};

class NdSkylineStrategy : public SpatialIndex::IQueryStrategy {
public:
    explicit NdSkylineStrategy(uint32_t dimensions) : dimensions_(dimensions) {}

    NdPoints result;
    uint64_t node_reads = 0;

    void getNextEntry(const SpatialIndex::IEntry &entry,
                      SpatialIndex::id_type &next, bool &fetch) override
    {
        const auto *node = dynamic_cast<const SpatialIndex::INode *>(&entry);
        if (node == nullptr) {
            throw std::runtime_error("R-tree query returned an unexpected entry");
        }
        if (node_reads == 0) {
            SpatialIndex::IShape *raw_shape = nullptr;
            entry.getShape(&raw_shape);
            std::unique_ptr<SpatialIndex::IShape> shape(raw_shape);
            if (shape->getDimension() != dimensions_) {
                throw std::runtime_error("R-tree dimension does not match the query");
            }
        }
        ++node_reads;
        for (uint32_t i = 0; i < node->getChildrenCount(); ++i) {
            SpatialIndex::IShape *raw_shape = nullptr;
            node->getChildShape(i, &raw_shape);
            std::unique_ptr<SpatialIndex::IShape> shape(raw_shape);
            SpatialIndex::Region region;
            shape->getMBR(region);
            NdCandidate candidate{{static_cast<uint64_t>(node->getChildIdentifier(i)),
                                   std::vector<double>(dimensions_)}, 0, node->isLeaf()};
            for (uint32_t dimension = 0; dimension < dimensions_; ++dimension) {
                candidate.lower.coordinates[dimension] = region.getLow(dimension);
                candidate.distance += region.getLow(dimension);
            }
            if (!is_dominated(candidate.lower)) {
                pending_.push(std::move(candidate));
            }
        }
        fetch = false;
        while (!pending_.empty()) {
            NdCandidate candidate = pending_.top();
            pending_.pop();
            // newer skyline points may now dominate an entry that was queued earlier
            if (is_dominated(candidate.lower)) {
                continue;
            }
            if (!candidate.data) {
                // only fetch a child node if its lower corner survived pruning
                next = static_cast<SpatialIndex::id_type>(candidate.lower.id);
                fetch = true;
                return;
            }
            result.push_back(std::move(candidate.lower));
        }
    }

private:
    bool is_dominated(const NdPoint &point) const
    {
        return std::any_of(result.begin(), result.end(), [&](const NdPoint &other) {
            return dominates_nd(other, point);
        });
    }

    uint32_t dimensions_;
    std::priority_queue<NdCandidate, std::vector<NdCandidate>, NdCandidateOrder> pending_;
};

std::vector<uint64_t> ids(const Points &points)
{
    std::vector<uint64_t> result;
    for (const Point &point : points) {
        result.push_back(point.id);
    }
    std::sort(result.begin(), result.end());
    return result;
}

} // namespace

double score(const Point &point, double weight)
{
    return weight * point.x + (1.0 - weight) * point.y;
}

bool dominates(const Point &a, const Point &b)
{
    return a.x <= b.x && a.y <= b.y && (a.x < b.x || a.y < b.y);
}

Points topk_sort(Points points, size_t k, double weight)
{
    std::sort(points.begin(), points.end(), [weight](const Point &a, const Point &b) {
        const double a_score = score(a, weight);
        const double b_score = score(b, weight);
        return std::tie(a_score, a.id) < std::tie(b_score, b.id);
    });
    points.resize(std::min(k, points.size()));
    return points;
}

Points topk_heap(Store &store, DB *db, size_t k, double weight)
{
    if (k == 0) {
        return {};
    }
    const auto order = [weight](const Point &a, const Point &b) {
        const double a_score = score(a, weight);
        const double b_score = score(b, weight);
        return std::tie(a_score, a.id) < std::tie(b_score, b.id);
    };
    std::priority_queue<Point, Points, decltype(order)> heap(order);
    store.scan(db, [&](const Point &point) {
        if (heap.size() < k) {
            heap.push(point);
        } else if (order(point, heap.top())) {
            heap.pop();
            heap.push(point);
        }
        return true;
    });
    Points result(heap.size());
    for (size_t i = result.size(); i > 0; --i) {
        result[i - 1] = heap.top();
        heap.pop();
    }
    return result;
}

Points skyline_bnl(Store &store, DB *db)
{
    Points window;
    store.scan(db, [&](const Point &point) {
        if (std::any_of(window.begin(), window.end(), [&](const Point &other) {
            return dominates(other, point);
        })) {
            return true;
        }
        window.erase(std::remove_if(window.begin(), window.end(), [&](const Point &other) {
            return dominates(point, other);
        }), window.end());
        window.push_back(point);
        return true;
    });
    return window;
}

Points skyline_dc(Points points, size_t ways)
{
    if (ways < 2) {
        throw std::runtime_error("Divide and conquer needs at least two partitions");
    }
    std::sort(points.begin(), points.end(), coordinate_order);
    return divide_skyline(points, 0, points.size(), ways);
}

Points skyline_btree(Store &store, DB *db)
{
    Points result;
    store.scan(db, [&](const Point &point) {
        append_sorted(result, point);
        return true;
    });
    return result;
}

int64_t build_rtree(Store &store, DB *pages, const Points &points)
{
    try {
        BerkeleyStorage storage(store, pages, true);
        SpatialIndex::id_type index_id;
        std::unique_ptr<SpatialIndex::ISpatialIndex> tree(
            SpatialIndex::RTree::createNewRTree(storage, 0.7, 64, 64, 2,
                                              SpatialIndex::RTree::RV_RSTAR, index_id));
        for (const Point &point : points) {
            const double coordinates[] = {point.x, point.y};
            SpatialIndex::Point shape(coordinates, 2);
            tree->insertData(0, nullptr, shape, static_cast<SpatialIndex::id_type>(point.id));
        }
        tree->flush();
        return index_id;
    } catch (Tools::Exception &error) {
        throw std::runtime_error(error.what());
    }
}

Points skyline_rtree(Store &store, DB *pages, int64_t index_id)
{
    try {
        BerkeleyStorage storage(store, pages, false);
        std::unique_ptr<SpatialIndex::ISpatialIndex> tree(
            SpatialIndex::RTree::loadRTree(storage, index_id));
        SkylineStrategy strategy;
        tree->queryStrategy(strategy);
        return std::move(strategy.result);
    } catch (Tools::Exception &error) {
        throw std::runtime_error(error.what());
    }
}

int64_t build_rtree_nd(Store &store, DB *pages, const NdPoints &points, uint32_t dimensions)
{
    if (dimensions < 2) {
        throw std::runtime_error("R-tree requires at least two dimensions");
    }
    for (const NdPoint &point : points) {
        if (point.coordinates.size() != dimensions || point.id == 0 ||
            point.id > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
            throw std::runtime_error("Invalid multidimensional point");
        }
        for (double coordinate : point.coordinates) {
            if (!std::isfinite(coordinate) || coordinate < 0 || coordinate > 1) {
                throw std::runtime_error("Coordinates must be finite values between zero and one");
            }
        }
    }
    try {
        BerkeleyStorage storage(store, pages, true);
        SpatialIndex::id_type index_id;
        std::unique_ptr<SpatialIndex::ISpatialIndex> tree(
            SpatialIndex::RTree::createNewRTree(storage, 0.7, 64, 64, dimensions,
                                              SpatialIndex::RTree::RV_RSTAR, index_id));
        for (const NdPoint &point : points) {
            SpatialIndex::Point shape(point.coordinates.data(), dimensions);
            tree->insertData(0, nullptr, shape, static_cast<SpatialIndex::id_type>(point.id));
        }
        tree->flush();
        return index_id;
    } catch (Tools::Exception &error) {
        throw std::runtime_error(error.what());
    }
}

NdPoints skyline_rtree_nd(Store &store, DB *pages, int64_t index_id, uint32_t dimensions,
                         uint64_t *node_reads)
{
    if (dimensions < 2) {
        throw std::runtime_error("R-tree requires at least two dimensions");
    }
    try {
        BerkeleyStorage storage(store, pages, false);
        std::unique_ptr<SpatialIndex::ISpatialIndex> tree(
            SpatialIndex::RTree::loadRTree(storage, index_id));
        NdSkylineStrategy strategy(dimensions);
        tree->queryStrategy(strategy);
        if (node_reads != nullptr) {
            *node_reads = strategy.node_reads;
        }
        return std::move(strategy.result);
    } catch (Tools::Exception &error) {
        throw std::runtime_error(error.what());
    }
}

void algorithm_tests()
{
    std::vector<Points> cases{
        {}, {{1, 0, 0}},
        {{1, 0.2, 0.7}, {2, 0.2, 0.7}, {3, 0.3, 0.7}, {4, 0.2, 0.8}, {5, 0.1, 0.9}},
        {{1, 0, 0}, {2, 0, 0}, {3, 0, 1}, {4, 1, 0}, {5, 1, 1}},
        {{1, 0, 1}, {2, 0.25, 0.75}, {3, 0.5, 0.5}, {4, 0.75, 0.25}, {5, 1, 0}}
    };
    std::mt19937 random(42);
    for (size_t trial = 0; trial < 20; ++trial) {
        Points points;
        for (size_t i = 0; i < 200; ++i) {
            points.push_back({i + 1, (random() % 31) / 30.0, (random() % 31) / 30.0});
        }
        cases.push_back(std::move(points));
    }
    for (const Points &points : cases) {
        Points expected;
        for (const Point &point : points) {
            if (std::none_of(points.begin(), points.end(), [&](const Point &other) {
                return dominates(other, point);
            })) {
                expected.push_back(point);
            }
        }
        for (size_t ways : {2, 8}) {
            if (ids(skyline_dc(points, ways)) != ids(expected)) {
                throw std::runtime_error("Divide and conquer skyline test failed");
            }
        }
    }
    const Points tied{{4, 1, 0}, {1, 0, 1}, {3, 0.5, 0.5}, {2, 0, 0}};
    const Points best = topk_sort(tied, 3, 0.5);
    if (best.size() != 3 || best[0].id != 2 || best[1].id != 1 || best[2].id != 3 ||
        !topk_sort(tied, 0, 0.5).empty() || topk_sort(tied, 10, 0.5).size() != 4) {
        throw std::runtime_error("Top-k sorting test failed");
    }
}
