#include <spatialindex/SpatialIndex.h>

#include <algorithm>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

class Visitor : public SpatialIndex::IVisitor {
public:
    std::vector<SpatialIndex::id_type> ids;

    void visitNode(const SpatialIndex::INode &) override {}

    void visitData(const SpatialIndex::IData &data) override
    {
        ids.push_back(data.getIdentifier());
    }

    void visitData(std::vector<const SpatialIndex::IData *> &items) override
    {
        for (const auto *item : items) {
            visitData(*item);
        }
    }
};

int main()
{
    try {
        std::unique_ptr<SpatialIndex::IStorageManager> storage(
            SpatialIndex::StorageManager::createNewMemoryStorageManager());
        SpatialIndex::id_type index_id;
        std::unique_ptr<SpatialIndex::ISpatialIndex> tree(
            SpatialIndex::RTree::createNewRTree(*storage, 0.7, 16, 16, 2,
                                              SpatialIndex::RTree::RV_RSTAR, index_id));
        const double points[][2] = {{0.2, 0.8}, {0.7, 0.1}, {0.4, 0.4}};
        for (size_t i = 0; i < 3; ++i) {
            SpatialIndex::Point point(points[i], 2);
            tree->insertData(0, nullptr, point, static_cast<SpatialIndex::id_type>(i + 1));
        }
        const double low[] = {0.1, 0.3};
        const double high[] = {0.5, 0.9};
        SpatialIndex::Region rectangle(low, high, 2);
        Visitor visitor;
        tree->intersectsWithQuery(rectangle, visitor);
        std::sort(visitor.ids.begin(), visitor.ids.end());
        if (visitor.ids != std::vector<SpatialIndex::id_type>{1, 3} || !tree->isIndexValid()) {
            throw std::runtime_error("Unexpected R-tree result");
        }
        std::cout << "R-tree range IDs";
        for (const auto id : visitor.ids) {
            std::cout << ' ' << id;
        }
        std::cout << "\nPASS\n";
        return 0;
    } catch (Tools::Exception &error) {
        std::cerr << error.what() << '\n';
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
    }
    return 1;
}
