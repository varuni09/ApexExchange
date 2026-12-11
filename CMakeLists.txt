cmake_minimum_required(VERSION 3.20)
project(ApexExchange LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(APEX_WARNINGS -Wall -Wextra -Wpedantic -Werror)

# Core library: shared by the exchange, tests, and later the replay tools.
add_library(apex_core
    src/core/order.cpp
    src/orderbook/order_book.cpp
    src/matching/reference_engine.cpp
    src/marketdata/itch.cpp
    src/marketdata/frame_reader.cpp
    src/replay/replay_order_book.cpp
    src/replay/replay_engine.cpp
    src/analytics/market_snapshot.cpp
    src/analytics/snapshot_csv.cpp
    src/persistence/journal.cpp
    src/persistence/snapshot.cpp
    src/networking/server.cpp
)
target_include_directories(apex_core PUBLIC include)
target_compile_options(apex_core PRIVATE ${APEX_WARNINGS})

# Exchange application
add_executable(apex_exchange apps/exchange/main.cpp)
target_link_libraries(apex_exchange PRIVATE apex_core)
target_compile_options(apex_exchange PRIVATE ${APEX_WARNINGS})

# Latency measurement tool (per-operation percentiles)
add_executable(apex_latency_bench apps/latency_bench/main.cpp)
target_include_directories(apex_latency_bench PRIVATE tests)  # reuses the random generator
target_link_libraries(apex_latency_bench PRIVATE apex_core)
target_compile_options(apex_latency_bench PRIVATE ${APEX_WARNINGS})

# Heap-allocation counter (replaces global operator new/delete; Experiment 004)
add_executable(apex_alloc_count apps/alloc_count/main.cpp)
target_include_directories(apex_alloc_count PRIVATE tests)
target_link_libraries(apex_alloc_count PRIVATE apex_core)
target_compile_options(apex_alloc_count PRIVATE ${APEX_WARNINGS})

# ITCH file statistics tool
add_executable(apex_itch_stats apps/itch_stats/main.cpp)
add_executable(apex_market_replay apps/market_replay/main.cpp)
target_link_libraries(apex_market_replay PRIVATE apex_core)
target_compile_options(apex_market_replay PRIVATE ${APEX_WARNINGS})

target_link_libraries(apex_itch_stats PRIVATE apex_core)
target_compile_options(apex_itch_stats PRIVATE ${APEX_WARNINGS})

# ---------------- Tests ----------------
option(APEX_BUILD_TESTS "Build ApexExchange tests" ON)

if(APEX_BUILD_TESTS)
    include(FetchContent)
    FetchContent_Declare(
        googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    enable_testing()

    add_executable(apex_tests
        tests/unit/order_test.cpp
        tests/unit/order_book_test.cpp
        tests/unit/free_list_pool_test.cpp
        tests/differential/differential_test.cpp
        tests/unit/itch_parser_test.cpp
        tests/unit/frame_reader_test.cpp
        tests/unit/md_feed_test.cpp
        tests/unit/md_udp_test.cpp
        tests/unit/md_session_test.cpp
        tests/unit/spsc_queue_test.cpp
        tests/unit/journal_pipeline_test.cpp
        tests/unit/replay_order_book_test.cpp
        tests/unit/replay_engine_test.cpp
        tests/unit/market_snapshot_test.cpp
        tests/unit/snapshot_csv_test.cpp
        tests/unit/portfolio_test.cpp
        tests/unit/strategy_sim_test.cpp
        tests/fuzz/itch_random_bytes_test.cpp
        tests/recovery/journal_test.cpp
        tests/recovery/journal_fuzz_test.cpp
        tests/recovery/replay_recovery_test.cpp
        tests/recovery/snapshot_recovery_test.cpp
        tests/integration/server_test.cpp
        tests/integration/server_pipeline_test.cpp
        tests/integration/server_failure_test.cpp
        tests/integration/server_disconnect_test.cpp
        tests/integration/server_slow_consumer_test.cpp
    )
    target_include_directories(apex_tests PRIVATE tests)
    target_link_libraries(apex_tests PRIVATE apex_core GTest::gtest_main)
    target_compile_options(apex_tests PRIVATE ${APEX_WARNINGS})

    include(GoogleTest)
    gtest_discover_tests(apex_tests)
endif()

# ---------------- Benchmarks ----------------
option(APEX_BUILD_BENCHMARKS "Build ApexExchange benchmarks" ON)

if(APEX_BUILD_BENCHMARKS)
    include(FetchContent)
    FetchContent_Declare(
        googlebenchmark
        URL https://github.com/google/benchmark/archive/refs/tags/v1.9.1.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googlebenchmark)

    add_executable(apex_benchmarks benchmarks/matching/order_book_benchmark.cpp)
    target_include_directories(apex_benchmarks PRIVATE tests)
    target_link_libraries(apex_benchmarks PRIVATE apex_core benchmark::benchmark_main)
    target_compile_options(apex_benchmarks PRIVATE ${APEX_WARNINGS})
endif()

# Journal write-latency tool (Phase 7 benchmark)
add_executable(apex_journal_bench apps/journal_bench/main.cpp)
target_link_libraries(apex_journal_bench PRIVATE apex_core)
target_compile_options(apex_journal_bench PRIVATE ${APEX_WARNINGS})

# TCP exchange server (Phase 6)
add_executable(apex_exchange_server apps/exchange_server/main.cpp)
target_link_libraries(apex_exchange_server PRIVATE apex_core)
target_compile_options(apex_exchange_server PRIVATE ${APEX_WARNINGS})

# TCP trading client + round-trip latency tool (Phase 6b)
add_executable(apex_trading_client apps/trading_client/main.cpp)
target_link_libraries(apex_trading_client PRIVATE apex_core)
target_compile_options(apex_trading_client PRIVATE ${APEX_WARNINGS})

# Pipelined TCP client (Phase 6c)
add_executable(apex_pipeline_client apps/pipeline_client/main.cpp)
target_link_libraries(apex_pipeline_client PRIVATE apex_core)
target_compile_options(apex_pipeline_client PRIVATE ${APEX_WARNINGS})

# Experiment 007: queue benchmark (SPSC vs mutex)
find_package(Threads REQUIRED)
add_executable(apex_queue_bench apps/queue_bench/main.cpp)
target_include_directories(apex_queue_bench PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(apex_queue_bench PRIVATE Threads::Threads)

add_executable(apex_kill9_client apps/kill9_client/main.cpp)
target_link_libraries(apex_kill9_client PRIVATE apex_core)

add_executable(apex_strategy_sim apps/strategy_sim/main.cpp)
target_link_libraries(apex_strategy_sim PRIVATE apex_core)

# WebAssembly interface (Phase 10): native build for tests and the native side of the comparison
add_library(apex_wasm_api STATIC wasm/apex_wasm.cpp)
target_link_libraries(apex_wasm_api PUBLIC apex_core)
add_executable(apex_wasm_api_test wasm/test_api.cpp)
target_link_libraries(apex_wasm_api_test PRIVATE apex_wasm_api)
add_executable(apex_wasm_scenario wasm/scenario_native.cpp)
target_link_libraries(apex_wasm_scenario PRIVATE apex_wasm_api)
add_test(NAME WasmApi COMMAND apex_wasm_api_test)
