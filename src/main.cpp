#include "project.hpp"

#include <sqlite3.h>
#include <spatialindex/SpatialIndex.h>
#include <spatialindex/Version.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <sys/utsname.h>
#include <tuple>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

struct Options {
    std::string output;
    std::vector<size_t> sizes{1000, 5000, 20000};
    std::vector<std::string> distributions{"independent", "correlated", "anticorrelated"};
    size_t k = 20;
    int repeats = 3;
    uint32_t seed = 42;
    uint32_t cache_kib = 256;
    double weight = 0.5;
};

static double elapsed(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

static std::string number(double value)
{
    std::ostringstream out;
    out << std::setprecision(17) << value;
    return out.str();
}

class Sql {
public:
    explicit Sql(const std::string &path, uint32_t cache_kib)
    {
        if (sqlite3_open(path.c_str(), &db_) != SQLITE_OK) {
            std::string error = db_ ? sqlite3_errmsg(db_) : "Cannot allocate SQLite connection";
            sqlite3_close(db_);
            throw std::runtime_error(error);
        }
        exec("PRAGMA page_size=4096; PRAGMA mmap_size=0; PRAGMA temp_store=MEMORY; PRAGMA cache_size=-" +
             std::to_string(cache_kib));
    }
    ~Sql() { sqlite3_close(db_); }
    Sql(const Sql &) = delete;
    Sql &operator=(const Sql &) = delete;

    void exec(const std::string &sql)
    {
        char *error = nullptr;
        if (sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &error) != SQLITE_OK) {
            std::string message = error ? error : sqlite3_errmsg(db_);
            sqlite3_free(error);
            throw std::runtime_error(message);
        }
    }

    sqlite3_stmt *prepare(const std::string &sql)
    {
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
            throw std::runtime_error(sqlite3_errmsg(db_));
        }
        return stmt;
    }

    void insert(const Points &points)
    {
        exec("CREATE TABLE hotels(id INTEGER PRIMARY KEY, x REAL NOT NULL, y REAL NOT NULL); BEGIN");
        auto *stmt = prepare("INSERT INTO hotels VALUES(?,?,?)");
        for (const auto &p : points) {
            sqlite3_bind_int64(stmt, 1, static_cast<sqlite3_int64>(p.id));
            sqlite3_bind_double(stmt, 2, p.x);
            sqlite3_bind_double(stmt, 3, p.y);
            if (sqlite3_step(stmt) != SQLITE_DONE) {
                sqlite3_finalize(stmt);
                throw std::runtime_error(sqlite3_errmsg(db_));
            }
            sqlite3_reset(stmt);
        }
        sqlite3_finalize(stmt);
        exec("COMMIT");
    }

    Points query(const std::string &sql)
    {
        auto *stmt = prepare(sql);
        Points result;
        int rc;
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            result.push_back({static_cast<uint64_t>(sqlite3_column_int64(stmt, 0)),
                              sqlite3_column_double(stmt, 1), sqlite3_column_double(stmt, 2)});
        }
        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE) {
            throw std::runtime_error(sqlite3_errmsg(db_));
        }
        return result;
    }

    void explain(const std::string &sql, std::ostream &out)
    {
        auto *stmt = prepare("EXPLAIN QUERY PLAN " + sql);
        out << sql << '\n';
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            out << "  " << sqlite3_column_text(stmt, 3) << '\n';
        }
        sqlite3_finalize(stmt);
        out << '\n';
    }

    IoStats stats()
    {
        auto value = [this](int op) {
            int current = 0, high = 0;
            if (sqlite3_db_status(db_, op, &current, &high, 0) != SQLITE_OK) {
                throw std::runtime_error("SQLite cache counters unavailable");
            }
            return static_cast<uint64_t>(current);
        };
        auto misses = value(SQLITE_DBSTATUS_CACHE_MISS);
        return {misses, value(SQLITE_DBSTATUS_CACHE_WRITE),
                value(SQLITE_DBSTATUS_CACHE_HIT), misses};
    }
private:
    sqlite3 *db_ = nullptr;
};

static std::string expression(double weight)
{
    return "(" + number(weight) + " * x + " + number(1.0 - weight) + " * y)";
}

static std::string query_sql(const std::string &method, const Options &o)
{
    if (method == "sql_scan" || method == "sql_index") {
        return "SELECT id,x,y FROM hotels " +
               std::string(method == "sql_scan" ? "NOT INDEXED" : "INDEXED BY score_idx") +
               " ORDER BY " + expression(o.weight) + ",id LIMIT " + std::to_string(o.k);
    }
    return "SELECT h.id,h.x,h.y FROM hotels AS h NOT INDEXED WHERE NOT EXISTS "
           "(SELECT 1 FROM hotels AS d " +
           std::string(method == "sql_not_exists" ? "NOT INDEXED" : "INDEXED BY xy_idx") +
           " WHERE d.x <= h.x AND d.y <= h.y AND (d.x < h.x OR d.y < h.y))";
}

static Points generate(size_t n, const std::string &distribution, uint32_t seed)
{
    std::mt19937 rng(seed);
    auto unit = [&rng]() { return static_cast<double>(rng() % 1000001) / 1000000.0; };
    Points points;
    points.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        double x = unit(), y = unit();
        if (distribution == "correlated") {
            y = std::clamp(x + (y - 0.5) * 0.1, 0.0, 1.0);
        } else if (distribution == "anticorrelated") {
            y = std::clamp(1.0 - x + (y - 0.5) * 0.1, 0.0, 1.0);
        }
        points.push_back({i + 1, x, y});
    }
    return points;
}

static Points reference_skyline(Points points)
{
    Points result;
    if (points.size() <= 512) {
        for (const auto &p : points) {
            bool dominated = std::any_of(points.begin(), points.end(), [&p](const Point &q) {
                return q.x <= p.x && q.y <= p.y && (q.x < p.x || q.y < p.y);
            });
            if (!dominated) {
                result.push_back(p);
            }
        }
        return result;
    }
    std::sort(points.begin(), points.end(), [](const Point &a, const Point &b) {
        return std::tie(a.x, a.y, a.id) < std::tie(b.x, b.y, b.id);
    });
    double y = std::numeric_limits<double>::infinity(), x = y;
    for (const auto &p : points) {
        if (p.y < y || (p.y == y && p.x == x)) {
            result.push_back(p);
            x = p.x;
            y = p.y;
        }
    }
    return result;
}

static void verify(Points actual, Points expected, bool ordered, const std::string &method)
{
    auto by_id = [](const Point &a, const Point &b) { return a.id < b.id; };
    if (!ordered) {
        std::sort(actual.begin(), actual.end(), by_id);
        std::sort(expected.begin(), expected.end(), by_id);
    }
    if (actual.size() != expected.size()) {
        throw std::runtime_error(method + ": result count mismatch: " +
                                 std::to_string(actual.size()) + " != " + std::to_string(expected.size()));
    }
    for (size_t i = 0; i < actual.size(); ++i) {
        if (actual[i].id != expected[i].id || actual[i].x != expected[i].x || actual[i].y != expected[i].y) {
            throw std::runtime_error(method + ": result mismatch at " + std::to_string(i));
        }
    }
}

static const std::vector<std::string> methods{
    "sql_scan", "sql_index", "bdb_sort", "bdb_heap", "bdb_score_index",
    "sql_not_exists", "sql_not_exists_index", "bdb_bnl", "bdb_dc",
    "bdb_mway", "bdb_btree", "bdb_rtree_bbs"
};

static bool is_topk(const std::string &method)
{
    return std::find(methods.begin(), methods.begin() + 5, method) != methods.begin() + 5;
}

static int64_t build(const fs::path &dir, const Points &points, const Options &o,
                     const std::string &distribution, std::ostream &out)
{
    fs::create_directories(dir);
    auto record = [&](const std::string &name, Clock::time_point start, uintmax_t bytes) {
        out << distribution << ',' << points.size() << ',' << name << ',' << elapsed(start)
            << ',' << bytes << '\n';
    };
    {
        Sql sql((dir / "hotels.sqlite").string(), o.cache_kib);
        auto start = Clock::now();
        sql.insert(points);
        auto previous = fs::file_size(dir / "hotels.sqlite");
        record("sqlite_load", start, previous);
        start = Clock::now();
        sql.exec("CREATE INDEX score_idx ON hotels(" + expression(o.weight) + ",id,x,y)");
        auto current = fs::file_size(dir / "hotels.sqlite");
        record("sqlite_score_index", start, current - previous);
        previous = current;
        start = Clock::now();
        sql.exec("CREATE INDEX xy_idx ON hotels(x,y,id)");
        record("sqlite_xy_index", start, fs::file_size(dir / "hotels.sqlite") - previous);
        std::ofstream plans(dir / "query_plans.txt");
        for (const auto &m : {"sql_scan", "sql_index", "sql_not_exists", "sql_not_exists_index"}) {
            sql.explain(query_sql(m, o), plans);
        }
    }
    Store store((dir / "bdb").string(), o.cache_kib);
    auto start = Clock::now();
    DB *data = store.open("data.db", true);
    for (const auto &p : points) {
        store.put(data, integer_key(p.id), &p, sizeof(p));
    }
    store.sync();
    record("bdb_load", start, fs::file_size(dir / "bdb/data.db"));
    start = Clock::now();
    DB *scores = store.open("score.db", true);
    for (const auto &p : points) {
        store.put(scores, ordered_key(score(p, o.weight), 0, p.id), &p, sizeof(p));
    }
    store.sync();
    record("bdb_score_index", start, fs::file_size(dir / "bdb/score.db"));
    start = Clock::now();
    DB *xy = store.open("xy.db", true);
    for (const auto &p : points) {
        store.put(xy, ordered_key(p.x, p.y, p.id), &p, sizeof(p));
    }
    store.sync();
    record("bdb_xy_index", start, fs::file_size(dir / "bdb/xy.db"));
    start = Clock::now();
    DB *pages = store.open("rtree.db", true);
    int64_t index_id = build_rtree(store, pages, points);
    store.sync();
    record("bdb_rtree", start, fs::file_size(dir / "bdb/rtree.db"));
    std::ofstream(dir / "rtree_id.txt") << index_id << '\n';
    std::ofstream csv(dir / "hotels.csv");
    csv << "id,x,y\n" << std::setprecision(17);
    for (const auto &p : points) {
        csv << p.id << ',' << p.x << ',' << p.y << '\n';
    }
    return index_id;
}

struct Measurement {
    Points result;
    double ms;
    IoStats io;
};

static IoStats difference(const IoStats &a, const IoStats &b)
{
    return {a.reads - b.reads, a.writes - b.writes, a.hits - b.hits, a.misses - b.misses};
}

static Measurement run(const fs::path &dir, const std::string &method,
                       const Options &o, int64_t index_id)
{
    if (method.rfind("sql_", 0) == 0) {
        Sql sql((dir / "hotels.sqlite").string(), o.cache_kib);
        auto before = sql.stats();
        auto start = Clock::now();
        auto result = sql.query(query_sql(method, o));
        double ms = elapsed(start);
        return {std::move(result), ms, difference(sql.stats(), before)};
    }
    Store store((dir / "bdb").string(), o.cache_kib);
    std::string filename = method == "bdb_score_index" ? "score.db" :
                           method == "bdb_btree" ? "xy.db" :
                           method == "bdb_rtree_bbs" ? "rtree.db" : "data.db";
    DB *db = store.open(filename);
    // opening a handle can read metadata before the measured query begins
    auto before = store.stats();
    auto start = Clock::now();
    Points result;
    if (method == "bdb_score_index") {
        if (o.k != 0) {
            store.scan(db, [&](const Point &p) {
                result.push_back(p);
                return result.size() < o.k;
            });
        }
    } else if (method == "bdb_btree") {
        result = skyline_btree(store, db);
    } else if (method == "bdb_bnl") {
        result = skyline_bnl(store, db);
    } else if (method == "bdb_heap") {
        result = topk_heap(store, db, o.k, o.weight);
    } else if (method == "bdb_rtree_bbs") {
        result = skyline_rtree(store, db, index_id);
    } else {
        Points points;
        store.scan(db, [&](const Point &p) { points.push_back(p); return true; });
        result = method == "bdb_sort" ? topk_sort(std::move(points), o.k, o.weight) :
                 skyline_dc(std::move(points), method == "bdb_dc" ? 2 : 8);
    }
    double ms = elapsed(start);
    return {std::move(result), ms, difference(store.stats(), before)};
}

static void self_test()
{
    algorithm_tests();
    auto dir = fs::temp_directory_path() /
               ("multicriteria-test-" + std::to_string(Clock::now().time_since_epoch().count()));
    fs::create_directory(dir);
    size_t cases = 0, checks = 0;
    auto test = [&](const Points &points, double weight, size_t k) {
        Options o;
        o.weight = weight;
        o.k = k;
        auto path = dir / std::to_string(cases++);
        std::ostringstream unused;
        auto index_id = build(path, points, o, "test", unused);
        auto sky = reference_skyline(points);
        Points top = points;
        std::stable_sort(top.begin(), top.end(), [&](const Point &a, const Point &b) {
            double sa = weight * a.x + (1.0 - weight) * a.y;
            double sb = weight * b.x + (1.0 - weight) * b.y;
            return sa == sb ? a.id < b.id : sa < sb;
        });
        top.resize(std::min(k, top.size()));
        for (const auto &method : methods) {
            auto m = run(path, method, o, index_id);
            verify(m.result, is_topk(method) ? top : sky, is_topk(method), method);
            if (m.io.writes != 0) {
                throw std::runtime_error(method + ": read query wrote pages");
            }
            ++checks;
        }
    };
    try {
        test({}, 0.5, 0);
        test({{1, 0, 0}}, 0.5, 20);
        Points ties{{9, 0.2, 0.8}, {2, 0.2, 0.8}, {3, 0.5, 0.5}, {4, 0.8, 0.2},
                    {5, 0.9, 0.9}, {6, 0.2, 0.9}, {7, 1, 0}, {8, 0, 1}};
        for (double weight : {0.0, 0.25, 0.5, 1.0}) {
            for (size_t k : {size_t{0}, size_t{1}, size_t{5}, size_t{100}}) {
                test(ties, weight, k);
            }
        }
        test({{1, 0, 0}, {2, 0, 0}, {3, 0, 1}, {4, 1, 0}, {5, 1, 1}}, 0.5, 3);
        Points anti, identical;
        for (uint64_t i = 0; i < 200; ++i) {
            anti.push_back({i + 1, double(i) / 200, 1.0 - double(i) / 200});
            identical.push_back({i + 1, 0.25, 0.25});
        }
        test(anti, 0.5, 30);
        test(identical, 0.5, 30);
        for (uint32_t seed = 0; seed < 12; ++seed) {
            for (const auto &distribution : {"independent", "correlated", "anticorrelated"}) {
                test(generate(80 + seed * 7, distribution, seed), 0.37, 20);
            }
        }
    } catch (...) {
        std::cerr << "Failed test artifacts: " << dir << '\n';
        throw;
    }
    fs::remove_all(dir);
    std::cout << "PASS: " << cases << " datasets, " << checks
              << " SQL/Berkeley DB checks, including ties, empty input, k=0, k>N, weights 0/1.\n";
}

static std::vector<std::string> split(const std::string &value)
{
    std::stringstream stream(value);
    std::string item;
    std::vector<std::string> result;
    while (std::getline(stream, item, ',')) {
        result.push_back(item);
    }
    return result;
}

static uint64_t integer(const std::string &value)
{
    if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos) {
        throw std::runtime_error("Expected a nonnegative integer: " + value);
    }
    return std::stoull(value);
}

static Options options(int argc, char **argv)
{
    Options o;
    for (int i = 1; i < argc; ++i) {
        std::string key = argv[i];
        if (i + 1 == argc) {
            throw std::runtime_error("Missing value for " + key);
        }
        std::string value = argv[++i];
        if (key == "--output") {
            o.output = value;
        } else if (key == "--sizes") {
            o.sizes.clear();
            for (const auto &item : split(value)) {
                auto n = integer(item);
                if (n == 0 || n > 10000000) {
                    throw std::runtime_error("Dataset size must be 1..10000000");
                }
                o.sizes.push_back(n);
            }
        } else if (key == "--distributions") {
            o.distributions = split(value);
        } else if (key == "--k") {
            o.k = integer(value);
            if (o.k > static_cast<uint64_t>(INT64_MAX)) {
                throw std::runtime_error("K exceeds SQLite LIMIT range");
            }
        } else if (key == "--weight") {
            size_t used;
            o.weight = std::stod(value, &used);
            if (used != value.size()) {
                throw std::runtime_error("Invalid weight");
            }
        } else if (key == "--repeats") {
            auto n = integer(value);
            if (n == 0 || n > 100) {
                throw std::runtime_error("Repeats must be 1..100");
            }
            o.repeats = static_cast<int>(n);
        } else if (key == "--cache-kib") {
            auto n = integer(value);
            if (n < 32 || n > 1048576) {
                throw std::runtime_error("Cache must be 32..1048576 KiB");
            }
            o.cache_kib = static_cast<uint32_t>(n);
        } else if (key == "--seed") {
            auto n = integer(value);
            if (n > UINT32_MAX) {
                throw std::runtime_error("Seed exceeds uint32");
            }
            o.seed = static_cast<uint32_t>(n);
        } else {
            throw std::runtime_error("Unknown option " + key);
        }
    }
    if (o.output.empty() || o.sizes.empty() || o.distributions.empty()) {
        throw std::runtime_error("Supply --output and nonempty sizes/distributions");
    }
    if (!std::isfinite(o.weight) || o.weight < 0 || o.weight > 1) {
        throw std::runtime_error("Weight must be between 0 and 1");
    }
    for (const auto &d : o.distributions) {
        if (d != "independent" && d != "correlated" && d != "anticorrelated") {
            throw std::runtime_error("Unknown distribution: " + d);
        }
    }
    std::sort(o.sizes.begin(), o.sizes.end());
    o.sizes.erase(std::unique(o.sizes.begin(), o.sizes.end()), o.sizes.end());
    std::set<std::string> unique(o.distributions.begin(), o.distributions.end());
    if (unique.size() != o.distributions.size()) {
        throw std::runtime_error("Duplicate distributions");
    }
    return o;
}

static void metadata(const Options &o)
{
    struct utsname os{};
    uname(&os);
    std::ofstream out(fs::path(o.output) / "metadata.json");
    out << "{\n\"seed\":" << o.seed << ",\"k\":" << o.k
        << ",\"weight\":" << number(o.weight) << ",\"cache_kib\":" << o.cache_kib
        << ",\"page_size\":4096,\"repeats\":" << o.repeats << ",\"sizes\":[";
    for (size_t i = 0; i < o.sizes.size(); ++i) {
        out << (i ? "," : "") << o.sizes[i];
    }
    out << "],\"distributions\":[";
    for (size_t i = 0; i < o.distributions.size(); ++i) {
        out << (i ? "," : "") << '"' << o.distributions[i] << '"';
    }
    out << "],\"berkeley_db\":\"" << DB_VERSION_MAJOR << '.' << DB_VERSION_MINOR << '.' << DB_VERSION_PATCH
        << "\",\"sqlite\":\"" << sqlite3_libversion()
        << "\",\"spatialindex\":\"" << SIDX_VERSION_MAJOR << '.' << SIDX_VERSION_MINOR << '.' << SIDX_VERSION_REV
        << "\",\"platform\":\"" << os.sysname << ' ' << os.release << ' ' << os.machine
        << "\",\"compiler\":\"" << __VERSION__
        << "\",\"cache_mode\":\"fresh database cache per query; OS cache retained; handles opened before timing\"}\n";
}

static void benchmark(const Options &o)
{
    if (fs::exists(o.output)) {
        throw std::runtime_error("Output already exists; choose a new --output directory");
    }
    fs::create_directories(o.output);
    metadata(o);
    std::ofstream results(fs::path(o.output) / "results.csv");
    std::ofstream builds(fs::path(o.output) / "build.csv");
    std::ofstream samples(fs::path(o.output) / "points.csv");
    if (!results || !builds || !samples) {
        throw std::runtime_error("Cannot create output files");
    }
    results << "distribution,n,query,method,repeat,ms,page_reads,page_writes,cache_hits,cache_misses,result_count,verified\n";
    builds << "distribution,n,component,ms,bytes\n";
    samples << "distribution,n,id,x,y,topk,skyline\n" << std::setprecision(17);
    results << std::setprecision(10);
    for (const auto &distribution : o.distributions) {
        for (size_t n : o.sizes) {
            auto points = generate(n, distribution, o.seed);
            auto dir = fs::path(o.output) / (distribution + "_" + std::to_string(n));
            std::cout << "\n" << distribution << " N=" << n << ": building databases..." << std::endl;
            auto index_id = build(dir, points, o, distribution, builds);
            auto top = topk_sort(points, o.k, o.weight);
            auto sky = reference_skyline(points);
            std::set<uint64_t> top_ids, sky_ids;
            for (const auto &p : top) { top_ids.insert(p.id); }
            for (const auto &p : sky) { sky_ids.insert(p.id); }
            std::ofstream answers(dir / "answers.csv");
            answers << "query,rank,id,x,y,score\n" << std::setprecision(17);
            for (size_t i = 0; i < top.size(); ++i) {
                const auto &p = top[i];
                answers << "topk," << i + 1 << ',' << p.id << ',' << p.x << ',' << p.y << ',' << score(p, o.weight) << '\n';
            }
            for (const auto &p : sky) {
                answers << "skyline,," << p.id << ',' << p.x << ',' << p.y << ',' << score(p, o.weight) << '\n';
            }
            for (const auto &p : points) {
                if (p.id <= 2000 || top_ids.count(p.id) || sky_ids.count(p.id)) {
                    samples << distribution << ',' << n << ',' << p.id << ',' << p.x << ',' << p.y << ','
                            << top_ids.count(p.id) << ',' << sky_ids.count(p.id) << '\n';
                }
            }
            for (int repeat = 1; repeat <= o.repeats; ++repeat) {
                auto order = methods;
                std::mt19937 rng(o.seed + static_cast<uint32_t>(repeat));
                std::shuffle(order.begin(), order.end(), rng);
                for (const auto &method : order) {
                    auto m = run(dir, method, o, index_id);
                    bool topk = is_topk(method);
                    verify(m.result, topk ? top : sky, topk, method);
                    results << distribution << ',' << n << ',' << (topk ? "topk" : "skyline") << ',' << method
                            << ',' << repeat << ',' << m.ms << ',' << m.io.reads << ',' << m.io.writes
                            << ',' << m.io.hits << ',' << m.io.misses << ',' << m.result.size() << ",true\n";
                    results.flush();
                    std::cout << "  [" << repeat << '/' << o.repeats << "] " << std::left << std::setw(23) << method
                              << std::right << std::setw(10) << std::fixed << std::setprecision(3) << m.ms << " ms  "
                              << std::setw(6) << m.io.reads << " pages  " << m.result.size() << " rows  OK\n";
                }
                std::cout << std::flush;
            }
        }
    }
    std::cout << "\nAll results verified. Output: " << o.output << '\n';
}

int main(int argc, char **argv)
{
    try {
        if (argc == 2 && std::string(argv[1]) == "--self-test") {
            self_test();
        } else if (argc == 1 || (argc == 2 && std::string(argv[1]) == "--help")) {
            std::cout << "ÇOK-KRİTER SIRALAMA SORGULARINDA PERFORMANS İYİLEŞTİRMELERİ\n"
                      << "Usage: multicriteria --output DIR [--sizes 1000,5000,20000]\n"
                      << "  [--distributions independent,correlated,anticorrelated]\n"
                      << "  [--repeats 3] [--k 20] [--weight 0.5] [--seed 42] [--cache-kib 256]\n"
                      << "  --self-test  Run cross-engine correctness tests\n";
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
    return 0;
}
