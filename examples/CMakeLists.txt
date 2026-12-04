add_executable(bdb_sql_basics bdb_sql_basics.cpp)
target_include_directories(bdb_sql_basics PRIVATE ${BDB_INCLUDE_DIR})
target_link_libraries(bdb_sql_basics PRIVATE ${BDB_LIBRARY} SQLite::SQLite3)
target_compile_options(bdb_sql_basics PRIVATE -Wall -Wextra -Wpedantic)

add_executable(rtree_basics rtree_basics.cpp)
target_include_directories(rtree_basics PRIVATE ${SPATIALINDEX_INCLUDE_DIR})
target_link_libraries(rtree_basics PRIVATE ${SPATIALINDEX_LIBRARY})
target_compile_options(rtree_basics PRIVATE -Wall -Wextra -Wpedantic)

add_test(NAME library_bdb_sql COMMAND bdb_sql_basics)
add_test(NAME library_rtree COMMAND rtree_basics)
