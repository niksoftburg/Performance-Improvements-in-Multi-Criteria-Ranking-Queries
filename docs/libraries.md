# Library installation and practical tutorials

These two small C++17 programs demonstrate direct use of the libraries required by the project. They check their results and return a nonzero exit status on failure. They are learning examples; the disk experiments remain in `src/`.

## 1. Install the dependencies

On macOS, install Apple's Command Line Tools if they are missing (`xcode-select --install`), then use Homebrew:

```bash
brew install cmake berkeley-db@5 spatialindex
```

The project locates the keg-only Berkeley DB 5 package explicitly. On the tested Mac, CMake finds SQLite in the Apple SDK. If SQLite development files are unavailable, `brew install sqlite` provides another installation. The official package pages are [Berkeley DB 5](https://formulae.brew.sh/formula/berkeley-db@5), [libspatialindex](https://formulae.brew.sh/formula/spatialindex), and [SQLite](https://formulae.brew.sh/formula/sqlite).

For Debian or Ubuntu:

```bash
sudo apt-get update
sudo apt-get install build-essential cmake libdb-dev libspatialindex-dev libsqlite3-dev
```

Development packages provide the headers and libraries used by the compiler; see the official Debian pages for [libdb-dev](https://packages.debian.org/trixie/libdb-dev), [libspatialindex-dev](https://packages.debian.org/trixie/libspatialindex-dev), and [libsqlite3-dev](https://packages.debian.org/trixie/libsqlite3-dev). These Linux commands describe installation; the executions documented below were checked on macOS.

Run the following commands from the project directory:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target bdb_sql_basics rtree_basics -j 4
./build/examples/bdb_sql_basics
./build/examples/rtree_basics
ctest --test-dir build -R '^library_' --output-on-failure
```

The examples reuse the project's detected dependency paths and `SQLite::SQLite3` target. No server process or Python package is required.

## 2. Berkeley DB C API: put and get

Open [bdb_sql_basics.cpp](../examples/bdb_sql_basics.cpp). Its first part performs these operations:

1. `db_create()` allocates a database handle.
2. `DB->open()` creates a temporary B-tree. Both names are null, so this tutorial does not create a persistent database file.
3. Zero-initialized `DBT` objects describe the key `hotel1` and value `Hotel A` as byte sequences with explicit lengths.
4. `DB->put()` stores the pair; `DB->get()` reads it back.
5. The program compares the retrieved value with `Hotel A` and closes the handle.

This uses Berkeley DB's **C API from C++**, matching `src/store.cpp`; it does not use the separate Berkeley DB C++ wrapper. With default `DBT` flags, Berkeley DB owns the returned buffer, so the example copies it into a `std::string` before another database operation. See the official [C API reference](https://docs.oracle.com/cd/E17275_01/html/api_reference/C/index.html), [temporary database parameters](https://docs.oracle.com/cd/E17275_01/html/api_reference/C/dbopen.html), and [DBT ownership rules](https://docs.oracle.com/cd/E17275_01/html/api_reference/C/dbt.html).

In the main project, `Store` instead opens persistent files in a private Berkeley DB environment. It provides B-tree insertion, retrieval, cursor scans, and memory-pool statistics. The tutorial proves basic API use; it does not measure disk I/O.

## 3. SQLite C API: execute a TOP-K query

The second part of the same example opens an independent SQLite `:memory:` database. Berkeley DB and SQLite are separate engines in this project; SQL is not executed by Berkeley DB.

`sqlite3_exec()` creates a three-row table. `sqlite3_prepare_v2()` prepares this query:

```sql
SELECT id, 0.5*x + 0.5*y AS score
FROM hotels
ORDER BY score, id
LIMIT 2;
```

`sqlite3_step()` advances through the rows; `sqlite3_column_int()` and `sqlite3_column_double()` retrieve their values. The example verifies IDs 2 and 3, checks both scores against 0.4 with a floating-point tolerance, requires exactly two rows, then finalizes the statement and closes the connection. This follows the lifecycle described in the official [SQLite C/C++ introduction](https://sqlite.org/cintro.html).

Observed output from the complete example:

```text
Berkeley DB hotel1 = Hotel A
SQLite id=2 score=0.4
SQLite id=3 score=0.4
PASS
```

In `src/main.cpp`, the same API family operates on persistent `hotels.sqlite` files, executes TOP-K and Skyline SQL, and collects SQLite page-cache counters.

## 4. libspatialindex C++ API: insert and query an R-tree

Open [rtree_basics.cpp](../examples/rtree_basics.cpp). It creates a memory storage manager and a two-dimensional R*-tree, then inserts:

| ID | x | y |
| --- | --- | --- |
| 1 | 0.2 | 0.8 |
| 2 | 0.7 | 0.1 |
| 3 | 0.4 | 0.4 |

`intersectsWithQuery()` searches the rectangle `0.1 ≤ x ≤ 0.5`, `0.3 ≤ y ≤ 0.9`. A small `IVisitor` implementation receives matching records. IDs 1 and 3 lie inside; ID 2 lies outside. The example sorts the returned IDs, verifies the exact result, and checks `isIndexValid()`.

Observed output:

```text
R-tree range IDs 1 3
PASS
```

The official [library overview](https://libspatialindex.org/en/latest/overview.html) explains storage managers and visitors; the [C++ interface definitions](https://libspatialindex.org/en/latest/doxygen/SpatialIndex_8h_source.html) specify the methods used here. Memory storage keeps this tutorial short and repeatable.

The actual Skyline benchmark in `src/algorithms.cpp` uses a custom `BerkeleyStorage` implementation of `IStorageManager`, which stores R-tree node bytes in Berkeley DB. `SkylineStrategy` uses `IQueryStrategy` for BBS traversal and dominance pruning. A rectangle query alone is not a Skyline implementation. The BBS reference is Papadias, Tao, Fu, and Seeger, [Progressive Skyline Computation in Database Systems](https://doi.org/10.1145/1061318.1061320), *ACM Transactions on Database Systems*, 30(1), 41–82, 2005; the bibliographic details are confirmed by the [authors' institution](https://researchportal.hkust.edu.hk/en/publications/progressive-skyline-computation-in-database-systems/).

## 5. What to demonstrate

Run both examples, show their `PASS` output, and point to the API calls in the corresponding source files. Then open `src/store.cpp`, the SQLite class in `src/main.cpp`, and `BerkeleyStorage` in `src/algorithms.cpp` to show how the same libraries support the complete experiment. The runnable examples verify library integration; benchmark results and performance claims must come from the main program's measured runs.
