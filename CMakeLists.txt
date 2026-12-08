cmake_minimum_required(VERSION 3.20)
project(ApexExchange LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(APEX_WARNINGS -Wall -Wextra -Wpedantic -Werror)

# Core library: shared by the exchange, and later by replay tools and tests.
add_library(apex_core
    src/core/order.cpp
    src/orderbook/order_book.cpp
)
target_include_directories(apex_core PUBLIC include)
target_compile_options(apex_core PRIVATE ${APEX_WARNINGS})

# Exchange application
add_executable(apex_exchange apps/exchange/main.cpp)
target_link_libraries(apex_exchange PRIVATE apex_core)
target_compile_options(apex_exchange PRIVATE ${APEX_WARNINGS})