#include <db.h>
#include <sqlite3.h>

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

static void check_db(int rc)
{
    if (rc != 0) {
        throw std::runtime_error(db_strerror(rc));
    }
}

static void check_sql(int rc, sqlite3 *db)
{
    if (rc != SQLITE_OK) {
        throw std::runtime_error(db ? sqlite3_errmsg(db) : sqlite3_errstr(rc));
    }
}

int main()
{
    DB *db = nullptr;
    sqlite3 *sql = nullptr;
    sqlite3_stmt *stmt = nullptr;
    try {
        check_db(db_create(&db, nullptr, 0));
        check_db(db->open(db, nullptr, nullptr, nullptr, DB_BTREE, DB_CREATE, 0));
        char name[] = "hotel1";
        char value[] = "Hotel A";
        DBT key{}, data{}, found{};
        key.data = name;
        key.size = sizeof(name) - 1;
        data.data = value;
        data.size = sizeof(value) - 1;
        check_db(db->put(db, nullptr, &key, &data, 0));
        check_db(db->get(db, nullptr, &key, &found, 0));
        const std::string result(static_cast<const char *>(found.data), found.size);
        if (result != "Hotel A") {
            throw std::runtime_error("Unexpected Berkeley DB value");
        }
        std::cout << "Berkeley DB hotel1 = " << result << '\n';

        const int open_rc = sqlite3_open(":memory:", &sql);
        check_sql(open_rc, sql);
        check_sql(sqlite3_exec(sql,
            "CREATE TABLE hotels(id INTEGER PRIMARY KEY, x REAL, y REAL);"
            "INSERT INTO hotels VALUES (1,0.2,0.8),(2,0.7,0.1),(3,0.4,0.4);",
            nullptr, nullptr, nullptr), sql);
        check_sql(sqlite3_prepare_v2(sql,
            "SELECT id, 0.5*x + 0.5*y AS score FROM hotels ORDER BY score,id LIMIT 2",
            -1, &stmt, nullptr), sql);
        const int expected[] = {2, 3};
        size_t count = 0;
        int rc;
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            const int id = sqlite3_column_int(stmt, 0);
            const double score = sqlite3_column_double(stmt, 1);
            if (count >= 2 || id != expected[count] || std::abs(score - 0.4) > 1e-12) {
                throw std::runtime_error("Unexpected SQLite result");
            }
            std::cout << "SQLite id=" << id << " score=" << score << '\n';
            ++count;
        }
        if (rc != SQLITE_DONE || count != 2) {
            throw std::runtime_error("SQLite query did not return two rows");
        }
        rc = sqlite3_finalize(stmt);
        stmt = nullptr;
        check_sql(rc, sql);
        check_sql(sqlite3_close(sql), sql);
        sql = nullptr;
        rc = db->close(db, 0);
        db = nullptr;
        check_db(rc);
        std::cout << "PASS\n";
        return 0;
    } catch (const std::exception &error) {
        if (stmt) sqlite3_finalize(stmt);
        if (sql) sqlite3_close(sql);
        if (db) db->close(db, 0);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
