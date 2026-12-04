#pragma once

#include <db.h>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct Point {
    uint64_t id;
    double x;
    double y;
};

using Points = std::vector<Point>;

struct NdPoint {
    uint64_t id;
    std::vector<double> coordinates;
};

using NdPoints = std::vector<NdPoint>;

struct IoStats {
    uint64_t reads = 0;
    uint64_t writes = 0;
    uint64_t hits = 0;
    uint64_t misses = 0;
};

class Store {
public:
    Store(const std::string &directory, uint32_t cache_kib = 256);
    ~Store();
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;
    DB *open(const std::string &name, bool create = false);
    void put(DB *db, const std::string &key, const void *data, size_t size);
    std::string get(DB *db, const std::string &key);
    void scan(DB *db, const std::function<bool(const Point &)> &visit);
    IoStats stats();
    void sync();
private:
    DB_ENV *env_ = nullptr;
    std::vector<DB *> databases_;
};

std::string integer_key(uint64_t value);
std::string ordered_key(double first, double second, uint64_t id);
double score(const Point &p, double weight);
bool dominates(const Point &a, const Point &b);
Points topk_sort(Points points, size_t k, double weight);
Points topk_heap(Store &store, DB *db, size_t k, double weight);
Points skyline_bnl(Store &store, DB *db);
Points skyline_dc(Points points, size_t ways);
Points skyline_btree(Store &store, DB *db);
int64_t build_rtree(Store &store, DB *pages, const Points &points);
Points skyline_rtree(Store &store, DB *pages, int64_t index_id);
int64_t build_rtree_nd(Store &store, DB *pages, const NdPoints &points, uint32_t dimensions);
NdPoints skyline_rtree_nd(Store &store, DB *pages, int64_t index_id, uint32_t dimensions,
                         uint64_t *node_reads = nullptr);
void algorithm_tests();
