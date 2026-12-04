#include "project.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>

static void check(int rc)
{
    if (rc != 0) {
        throw std::runtime_error(db_strerror(rc));
    }
}

Store::Store(const std::string &directory, uint32_t cache_kib)
{
    std::filesystem::create_directories(directory);
    check(db_env_create(&env_, 0));
    try {
        check(env_->set_cachesize(env_, 0, cache_kib * 1024, 1));
        check(env_->set_mp_mmapsize(env_, 0));
        check(env_->open(env_, directory.c_str(),
                         DB_CREATE | DB_INIT_MPOOL | DB_PRIVATE, 0600));
    } catch (...) {
        env_->close(env_, 0);
        throw;
    }
}

Store::~Store()
{
    for (auto it = databases_.rbegin(); it != databases_.rend(); ++it) {
        (*it)->close(*it, 0);
    }
    env_->close(env_, 0);
}

DB *Store::open(const std::string &name, bool create)
{
    DB *db = nullptr;
    check(db_create(&db, env_, 0));
    try {
        check(db->set_pagesize(db, 4096));
        check(db->open(db, nullptr, name.c_str(), nullptr, DB_BTREE,
                       DB_NOMMAP | (create ? DB_CREATE : DB_RDONLY), 0600));
    } catch (...) {
        db->close(db, 0);
        throw;
    }
    databases_.push_back(db);
    return db;
}

void Store::put(DB *db, const std::string &key, const void *data, size_t size)
{
    DBT k{}, v{};
    k.data = const_cast<char *>(key.data());
    k.size = static_cast<uint32_t>(key.size());
    v.data = const_cast<void *>(data);
    v.size = static_cast<uint32_t>(size);
    check(db->put(db, nullptr, &k, &v, 0));
}

std::string Store::get(DB *db, const std::string &key)
{
    DBT k{}, v{};
    k.data = const_cast<char *>(key.data());
    k.size = static_cast<uint32_t>(key.size());
    check(db->get(db, nullptr, &k, &v, 0));
    return std::string(static_cast<const char *>(v.data), v.size);
}

void Store::scan(DB *db, const std::function<bool(const Point &)> &visit)
{
    DBC *cursor = nullptr;
    check(db->cursor(db, nullptr, &cursor, 0));
    try {
        DBT k{}, v{};
        int rc;
        while ((rc = cursor->get(cursor, &k, &v, DB_NEXT)) == 0) {
            if (v.size != sizeof(Point)) {
                throw std::runtime_error("Invalid point record");
            }
            Point p{};
            std::memcpy(&p, v.data, sizeof(p));
            if (!visit(p)) {
                break;
            }
        }
        if (rc != 0 && rc != DB_NOTFOUND) {
            check(rc);
        }
    } catch (...) {
        cursor->close(cursor);
        throw;
    }
    check(cursor->close(cursor));
}

IoStats Store::stats()
{
    // these counters measure database cache traffic rather than physical disk operations
    DB_MPOOL_STAT *s = nullptr;
    check(env_->memp_stat(env_, &s, nullptr, 0));
    IoStats result{s->st_page_in, s->st_page_out, s->st_cache_hit, s->st_cache_miss};
    std::free(s);
    return result;
}

void Store::sync()
{
    check(env_->memp_sync(env_, nullptr));
}

std::string integer_key(uint64_t value)
{
    std::string key(8, '\0');
    for (size_t i = 0; i < 8; ++i) {
        key[i] = static_cast<char>(value >> (56 - i * 8));
    }
    return key;
}

std::string ordered_key(double first, double second, uint64_t id)
{
    // map floating point order to the byte order used by the btree
    auto encode = [](double value) {
        uint64_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        bits = (bits >> 63) ? ~bits : (bits ^ (uint64_t{1} << 63));
        return integer_key(bits);
    };
    return encode(first) + encode(second) + integer_key(id);
}
