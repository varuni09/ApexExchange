cmake_minimum_required(VERSION 3.20)
project(ApexExchange LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(apex_exchange apps/exchange/main.cpp)
target_compile_options(apex_exchange PRIVATE -Wall -Wextra -Wpedantic -Werror)