#include "project.hpp"

#include <spatialindex/SpatialIndex.h>
#include <spatialindex/Version.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <sys/utsname.h>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

struct Options {
    fs::path output;
    std::vector<size_t> sizes{1000, 5000, 20000};
    std::vector<size_t> dimensions{2, 3, 4, 6, 8};
    uint32_t seed = 42;
    uint32_t cache_kib = 256;
    size_t repeats = 3;
};

static double elapsed(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

static NdPoints generate(size_t n, size_t dimensions, uint32_t seed)
{
    std::mt19937 rng(seed);
    NdPoints points;
    points.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        NdPoint point{i + 1, {}};
        // consume all eight coordinates so every experiment uses the same projections
        for (size_t d = 0; d < 8; ++d) {
            const double value = static_cast<double>(rng()) / 4294967296.0;
            if (d < dimensions) {
                point.coordinates.push_back(value);
            }
        }
        points.push_back(std::move(point));
    }
    return points;
}

static NdPoints reference(const NdPoints &points)
{
    NdPoints result;
    for (const auto &point : points) {
        bool dominated = false;
        for (const auto &other : points) {
            bool no_worse = true, strictly_better = false;
            for (size_t d = 0; d < point.coordinates.size(); ++d) {
                if (other.coordinates[d] > point.coordinates[d]) {
                    no_worse = false;
                    break;
                }
                strictly_better |= other.coordinates[d] < point.coordinates[d];
            }
            if (no_worse && strictly_better) {
                dominated = true;
                break;
            }
        }
        if (!dominated) {
            result.push_back(point);
        }
    }
    return result;
}

static void verify(NdPoints actual, NdPoints expected)
{
    const auto by_id = [](const NdPoint &a, const NdPoint &b) { return a.id < b.id; };
    std::sort(actual.begin(), actual.end(), by_id);
    std::sort(expected.begin(), expected.end(), by_id);
    if (actual.size() != expected.size()) {
        throw std::runtime_error("BBS result count differs from pairwise reference");
    }
    for (size_t i = 0; i < actual.size(); ++i) {
        if (actual[i].id != expected[i].id || actual[i].coordinates != expected[i].coordinates) {
            throw std::runtime_error("BBS result differs from pairwise reference");
        }
    }
}

struct Measurement {
    NdPoints points;
    double ms;
    IoStats io;
    uint64_t nodes;
};

static Measurement query(const fs::path &path, int64_t index_id, uint32_t dimensions,
                         uint32_t cache_kib)
{
    Store store(path.string(), cache_kib);
    DB *pages = store.open("rtree.db");
    const IoStats before = store.stats();
    uint64_t nodes = 0;
    const auto start = Clock::now();
    auto points = skyline_rtree_nd(store, pages, index_id, dimensions, &nodes);
    const double ms = elapsed(start);
    const IoStats after = store.stats();
    return {std::move(points), ms,
            {after.reads - before.reads, after.writes - before.writes,
             after.hits - before.hits, after.misses - before.misses}, nodes};
}

static int64_t build(const fs::path &path, const NdPoints &points,
                     uint32_t dimensions, uint32_t cache_kib)
{
    Store store(path.string(), cache_kib);
    auto id = build_rtree_nd(store, store.open("rtree.db", true), points, dimensions);
    store.sync();
    return id;
}

static void save_points(const fs::path &path, const NdPoints &points, size_t dimensions)
{
    std::ofstream out(path);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << "id";
    for (size_t d = 0; d < dimensions; ++d) {
        out << ",x" << d + 1;
    }
    out << '\n' << std::setprecision(17);
    for (const auto &point : points) {
        out << point.id;
        for (double value : point.coordinates) {
            out << ',' << value;
        }
        out << '\n';
    }
}

static void self_test()
{
    const auto path = fs::temp_directory_path() /
        ("skyline-dimensions-test-" + std::to_string(Clock::now().time_since_epoch().count()));
    size_t checks = 0;
    auto check = [&](const NdPoints &points, uint32_t dimensions) {
        const auto dir = path / std::to_string(checks);
        const auto id = build(dir, points, dimensions, 256);
        const auto m = query(dir, id, dimensions, 256);
        verify(m.points, reference(points));
        if (m.io.writes != 0 || m.nodes == 0) {
            throw std::runtime_error("Unexpected writes or missing R-tree node reads");
        }
        ++checks;
    };
    try {
        for (uint32_t d : {2U, 3U, 4U, 6U, 8U}) {
            check({}, d);
            check({{1, std::vector<double>(d, 0.0)}}, d);
            check({{1, std::vector<double>(d, 0.2)}, {2, std::vector<double>(d, 0.2)},
                   {3, std::vector<double>(d, 0.8)}}, d);
            for (uint32_t seed = 0; seed < 4; ++seed) {
                auto points = generate(300, d, seed);
                for (auto &point : points) {
                    for (double &value : point.coordinates) {
                        value = static_cast<int>(value * 8) / 8.0;
                    }
                }
                check(points, d);
            }
            NdPoints anti;
            for (uint64_t i = 0; i < 200; ++i) {
                std::vector<double> values(d, 0.5);
                values[0] = double(i) / 256;
                values[1] = 1.0 - values[0];
                anti.push_back({i + 1, std::move(values)});
            }
            check(anti, d);
        }
    } catch (...) {
        std::cerr << "Failed test artifacts: " << path << '\n';
        throw;
    }
    fs::remove_all(path);
    std::cout << "PASS: " << checks << " disk-backed ND BBS checks against pairwise reference\n";
}

static uint64_t integer(const std::string &value, uint64_t minimum, uint64_t maximum)
{
    if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos) {
        throw std::runtime_error("Expected an integer: " + value);
    }
    const uint64_t parsed = std::stoull(value);
    if (parsed < minimum || parsed > maximum) {
        throw std::runtime_error("Value out of range: " + value);
    }
    return parsed;
}

static std::vector<size_t> list(const std::string &value, size_t minimum, size_t maximum)
{
    if (value.empty() || value.back() == ',') {
        throw std::runtime_error("Expected a nonempty comma-separated list");
    }
    std::stringstream stream(value);
    std::string item;
    std::vector<size_t> result;
    while (std::getline(stream, item, ',')) {
        result.push_back(integer(item, minimum, maximum));
    }
    std::sort(result.begin(), result.end());
    if (std::adjacent_find(result.begin(), result.end()) != result.end()) {
        throw std::runtime_error("Duplicate list values");
    }
    return result;
}

static Options options(int argc, char **argv)
{
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string key = argv[i];
        if (i + 1 == argc) {
            throw std::runtime_error("Missing value for " + key);
        }
        const std::string value = argv[++i];
        if (key == "--output") o.output = value;
        else if (key == "--sizes") o.sizes = list(value, 1, 100000);
        else if (key == "--dimensions") o.dimensions = list(value, 2, 8);
        else if (key == "--seed") o.seed = integer(value, 0, UINT32_MAX);
        else if (key == "--repeats") o.repeats = integer(value, 1, 100);
        else if (key == "--cache-kib") o.cache_kib = integer(value, 32, 1048576);
        else throw std::runtime_error("Unknown option: " + key);
    }
    if (o.output.empty()) {
        throw std::runtime_error("Supply --output DIR");
    }
    return o;
}

static void benchmark(const Options &o)
{
    if (fs::exists(o.output)) {
        throw std::runtime_error("Output already exists; choose a new directory");
    }
    fs::create_directories(o.output);
    std::ofstream results(o.output / "dimensions.csv"), builds(o.output / "build.csv");
    results.exceptions(std::ios::badbit | std::ios::failbit);
    builds.exceptions(std::ios::badbit | std::ios::failbit);
    results << "n,dimensions,repeat,ms,page_reads,page_writes,cache_hits,cache_misses,node_reads,result_count,verified\n"
            << std::setprecision(10);
    builds << "n,dimensions,ms,bytes\n" << std::setprecision(10);
    struct utsname os{};
    uname(&os);
    std::ofstream meta(o.output / "metadata.txt");
    meta.exceptions(std::ios::badbit | std::ios::failbit);
    meta << "seed=" << o.seed << "\nrepeats=" << o.repeats << "\ncache_kib=" << o.cache_kib
         << "\npage_size=4096\nnode_capacity=64\ndistribution=independent\n"
         << "projection=first d coordinates of the same 8D points\n"
         << "cache=fresh BDB environment per query; OS cache retained; handles opened before timing\n"
         << "io=Berkeley DB page transfers, not physical SSD operations\n"
         << "oracle=full pairwise comparison outside query timing\n"
         << "build_type=" << PROJECT_BUILD_TYPE << "\ncompiler=" << __VERSION__
         << "\nplatform=" << os.sysname << ' ' << os.release << ' ' << os.machine
         << "\nberkeley_db=" << DB_VERSION_MAJOR << '.' << DB_VERSION_MINOR << '.' << DB_VERSION_PATCH
         << "\nspatialindex=" << SIDX_VERSION_MAJOR << '.' << SIDX_VERSION_MINOR << '.' << SIDX_VERSION_REV << '\n';
    meta << "sizes=";
    for (size_t i = 0; i < o.sizes.size(); ++i) meta << (i ? "," : "") << o.sizes[i];
    meta << "\ndimensions=";
    for (size_t i = 0; i < o.dimensions.size(); ++i) meta << (i ? "," : "") << o.dimensions[i];
    meta << '\n';
    meta.flush();
    const NdPoints example{{1, {0.2, 0.8}}, {2, {0.5, 0.5}}, {3, {0.8, 0.2}},
                           {4, {0.9, 0.9}}, {5, {0.2, 0.8}}, {6, {0.3, 0.9}}};
    const auto example_dir = o.output / "example";
    const auto example_id = build(example_dir, example, 2, o.cache_kib);
    const auto example_result = query(example_dir, example_id, 2, o.cache_kib);
    verify(example_result.points, {example[0], example[1], example[2], example[4]});
    save_points(example_dir / "input.csv", example, 2);
    save_points(example_dir / "bbs.csv", example_result.points, 2);
    std::cout << "Example PASS: expected and actual skyline IDs = 1 2 3 5\n";
    for (size_t n : o.sizes) {
        for (size_t d : o.dimensions) {
            const auto points = generate(n, d, o.seed);
            const auto expected = reference(points);
            const auto dir = o.output / ("n" + std::to_string(n) + "_d" + std::to_string(d));
            const auto start = Clock::now();
            const auto index_id = build(dir, points, static_cast<uint32_t>(d), o.cache_kib);
            const double build_ms = elapsed(start);
            builds << n << ',' << d << ',' << build_ms << ',' << fs::file_size(dir / "rtree.db") << '\n';
            save_points(dir / "input.csv", points, d);
            save_points(dir / "reference.csv", expected, d);
            for (size_t repeat = 1; repeat <= o.repeats; ++repeat) {
                const auto m = query(dir, index_id, static_cast<uint32_t>(d), o.cache_kib);
                verify(m.points, expected);
                if (m.io.writes != 0) {
                    throw std::runtime_error("Read-only BBS query wrote database pages");
                }
                results << n << ',' << d << ',' << repeat << ',' << m.ms << ',' << m.io.reads << ','
                        << m.io.writes << ',' << m.io.hits << ',' << m.io.misses << ',' << m.nodes << ','
                        << m.points.size() << ",true\n";
                results.flush();
                if (repeat == 1) save_points(dir / "bbs.csv", m.points, d);
                std::cout << "N=" << n << " d=" << d << " repeat=" << repeat << " skyline=" << m.points.size()
                          << " ms=" << std::fixed << std::setprecision(3) << m.ms << " pages=" << m.io.reads
                          << " nodes=" << m.nodes << " OK" << std::endl;
            }
        }
    }
}

int main(int argc, char **argv)
{
    try {
        if (argc == 2 && std::string(argv[1]) == "--self-test") {
            self_test();
        } else if (argc == 1 || (argc == 2 && std::string(argv[1]) == "--help")) {
            std::cout << "Usage: skyline_dimensions --output DIR [--sizes 1000,5000,20000]\n"
                      << "  [--dimensions 2,3,4,6,8] [--repeats 3] [--seed 42] [--cache-kib 256]\n"
                      << "  --self-test  Check disk-backed BBS against pairwise dominance\n";
        } else {
            benchmark(options(argc, argv));
        }
    } catch (Tools::Exception &error) {
        std::cerr << "libspatialindex error: " << error.what() << '\n';
        return 1;
    } catch (const std::exception &error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
