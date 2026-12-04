# Performance Improvements in Multi-Criteria Ranking Queries

This project compares TOP-K and Skyline queries in SQL and Berkeley DB. The implementation uses C++17 and libspatialindex to build an R-tree whose nodes are stored directly in Berkeley DB. Python generates a standalone HTML report without additional packages.

## Materials for the second interim report

- [Chapter 3 in English](docs/chapter3.tex): insert after Chapter 2 in the main LaTeX document
- [Additional BibTeX references](docs/chapter3-references.bib): add these entries to the existing `.bib` file
- [Library installation and short tutorials](docs/libraries.md)
- [Saved dimensionality report](docs/measurements/dimensions/report.html): download the repository and open this file in a browser
- [Turkish narration script](docs/demo-chapter3-tr.md)

Chapter 3 uses the measurements in `docs/measurements/dimensions`. This is a separate BBS experiment with 2, 3, 4, 6, and 8 dimensions. The main TOP-K/Skyline comparison uses two-dimensional data.

```bash
./run_dimensions.sh
```

For a short demonstration:

```bash
./run_dimensions.sh --sizes 1000 --dimensions 2,4,8 --repeats 3
```

Each run saves the input coordinates, pairwise reference results, BBS results, and repeated measurements in a separate directory. Query time, Berkeley DB page reads, and R-tree node visits are reported separately. Increasing dimensionality affects both pruning and node size: node capacity is fixed at 64 entries in every experiment. BBS results are checked against a full pairwise comparison for each dataset.

In the saved experiment with 20,000 records, increasing the dimension count from 2 to 8 increased the Skyline size from 6 to 3,851 points, median query time from 0.087 to 60.297 ms, and page reads from 11 to 941. These measurements belong to one run with seed 42; timings will vary on other computers. Database page reads are not physical SSD accesses.

## Open the existing demonstration

On the development computer, the earlier verified results are in `results/demo`. This directory is not included in Git. After cloning, run `./run_demo.sh` to generate a new set of results. The dependencies are already installed on the development Mac.

```bash
cd "/Users/nikita/Desktop/sorting optimize"
open results/demo/report.html
```

The two-dimensional report is in Turkish and works without a server or internet connection. It provides controls for the data distribution, TOP-K or Skyline, query time or page reads, along with charts, returned records, measurement tables, and index construction costs.

## Repeat the experiment

```bash
./run_demo.sh
```

The script builds the program, checks correctness, and runs 12 methods on three dataset sizes and three distributions, with three repetitions. Each run creates a separate `results/demo-DATE-TIME-PID` directory and preserves existing results. The path to the new `report.html` is printed at the end. Open that file in a browser.

Short run for a classroom demonstration:

```bash
./run_demo.sh --sizes 1000,5000 --repeats 3
```

Larger experiment:

```bash
./run_demo.sh --sizes 1000,10000,100000 --repeats 5 --weight 0.7 --k 10 --cache-kib 256
```

SQL Skyline can take a long time on large datasets because dominance checks are expensive. For a live demonstration, use the saved report and a short run.

## Install on another computer

macOS with Command Line Tools and Homebrew installed:

```bash
brew install cmake berkeley-db@5 spatialindex python
./run_demo.sh
```

Ubuntu / Debian:

```bash
sudo apt-get update
sudo apt-get install build-essential cmake libdb-dev libspatialindex-dev libsqlite3-dev python3 sqlite3
./run_demo.sh
```

On Windows, use Ubuntu through WSL and follow the Ubuntu commands. A native Windows build has not been tested.

Build and run individual stages:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4
ctest --test-dir build --output-on-failure
./build/multicriteria --output results/my-run --sizes 1000,5000,20000
python3 scripts/report.py results/my-run
```

`--output` must point to a new directory. Other options are `--k`, `--weight`, `--seed`, `--repeats`, `--cache-kib`, and `--distributions independent,correlated,anticorrelated`. The price weight is set by `--weight`; the distance weight is `1 − weight`. Weights from 0 to 1, K=0, and K larger than the record count are supported.

## Implemented methods

| Query | Methods |
| --- | --- |
| TOP-K | SQLite `ORDER BY … LIMIT` with and without an expression index; Berkeley DB full sorting, a heap of K candidates, and reading the first K records from a score-ordered B-tree |
| Skyline | SQLite `NOT EXISTS` with and without an `(x,y,id)` index; Berkeley DB Block Nested Loop, binary Divide & Conquer, M-way Divide & Conquer with 8 partitions, B-tree, and R-tree BBS |

Both criteria are minimised: `x` is normalised price and `y` is normalised distance from the beach, each between 0 and 1. TOP-K minimises `w*x + (1-w)*y`, using the record ID to break equal-score ties. Skyline retains every record for which no other record is at least as good in both criteria and strictly better in at least one. Records with different IDs and identical coordinates are preserved.

The generator uses seed 42 to produce independent, positively correlated, and negatively correlated data. The correlated distributions include noise; their exact formulas are in `generate()` in `src/main.cpp`. Using the same seed gives shared record prefixes across dataset sizes.

## Demonstrate the SQL queries

```bash
sqlite3 -header -column results/demo/independent_20000/hotels.sqlite < sql/queries.sql
cat results/demo/independent_20000/query_plans.txt
```

`sql/queries.sql` uses the default weights of 0.5/0.5 and K=20. For experiments with other weights, use the exact queries saved in that run's `query_plans.txt`. The unindexed TOP-K plan shows `SCAN` and a temporary B-tree; the indexed plan shows `COVERING INDEX score_idx`.

## Measurement method

- Query time includes reading records, computation, and collecting all results. Data generation, index construction, connection opening, and result verification are performed separately.
- Each measurement starts with a new private Berkeley DB environment or SQLite connection. Opening a handle may load metadata pages before timing begins. The operating system cache is retained, so this is not a fully cold SSD experiment.
- Berkeley DB measurements use differences in `st_page_in`, `st_page_out`, `st_cache_hit`, and `st_cache_miss`. The R-tree uses these same counters because its nodes are stored in Berkeley DB.
- SQLite uses `SQLITE_DBSTATUS_CACHE_MISS`, `CACHE_WRITE`, and `CACHE_HIT`. Pages are 4,096 bytes. SQLite sorting uses `temp_store=MEMORY`, and memory mapping is disabled for both engines.
- These counters measure **page I/O between the database cache and the file layer**, not physical SSD operations. They are not counts of `read()` system calls or device IOPS. Speedups are best compared within the same engine.
- The report shows the median of three repetitions by default; individual measurements are available in CSV files. Method order is shuffled reproducibly. Library versions, platform details, and parameters are saved in `metadata.json`.
- Loading and construction of each index are measured separately, including Berkeley DB synchronisation. `build.csv` reports each index size separately; SQLite sizes are measured as file growth. Input points for Berkeley DB loading and indexing are already in RAM, while SQLite builds indexes from its table. These preparation steps are not identical operations across engines.
- SQLite uses a transaction and journal; Berkeley DB runs without a transaction log. Preparation times therefore do not represent equal recovery guarantees. The demonstration uses a Release build, C++17, and `-ffp-contract=off` to keep score calculations consistent.

BNL keeps its candidate window in RAM. D&C and M-way read records from Berkeley DB, sort them, and process partitions in RAM. These implementations do not spill partitions to disk. The database cache limit does not restrict C++ container memory. B-tree Skyline is specialised for two dimensions. The TOP-K index depends on the weights and is rebuilt in a new run when they change.

## Correctness checks

`--self-test` checks all 12 methods on the same datasets: empty input, duplicates, equal scores, boundary weights, K=0, K>N, fully anti-correlated data, and random data. For small datasets, the Skyline reference uses an independent full pairwise comparison. Every benchmark also verifies complete results: ordered TOP-K records and the Skyline set. A mismatch stops the program with an error and prevents a report from claiming successful verification.

## Files

| Path | Contents |
| --- | --- |
| `src/algorithms.cpp` | TOP-K, five Skyline methods, and the libspatialindex to Berkeley DB adapter |
| `src/store.cpp` | Berkeley DB access, B-tree keys, cursors, and I/O counters |
| `src/main.cpp` | Data generation, SQLite, benchmarks, and correctness checks |
| `sql/queries.sql` | Four SQL queries for demonstration |
| `scripts/report.py` | Standalone HTML report generator without external dependencies |
| `docs/research.md` | Research, applications, and sources in Turkish |
| `docs/demo-tr.md` | Presentation script in Turkish |
| `results/demo/results.csv` | Individual measurements |
| `results/demo/build.csv` | Loading and index construction times and sizes |
| `results/demo/*/answers.csv` | Complete TOP-K and Skyline results |
| `results/demo/*/hotels.csv` | Complete input datasets |
| `results/demo/*/bdb/` | Berkeley DB files |

The review of recent work from 2025–2026 in `docs/research.md` is separate from the implemented classical algorithms. Published research results are not presented as measurements from this project. An index may be slower than a full scan on a particular workload; the report retains those results as well.
