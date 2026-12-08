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
)
target_include_directories(apex_core PUBLIC include)
target_compile_options(apex_core PRIVATE ${APEX_WARNINGS})

# Exchange application
add_executable(apex_exchange apps/exchange/main.cpp)
target_link_libraries(apex_exchange PRIVATE apex_core)
target_compile_options(apex_exchange PRIVATE ${APEX_WARNINGS})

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
        tests/differential/differential_test.cpp
    )
    target_include_directories(apex_tests PRIVATE tests)
    target_link_libraries(apex_tests PRIVATE apex_core GTest::gtest_main)
    target_compile_options(apex_tests PRIVATE ${APEX_WARNINGS})

    include(GoogleTest)
    gtest_discover_tests(apex_tests)
endif()
