cmake_minimum_required(VERSION 3.16)
project(jolt_shim LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

find_package(Jolt REQUIRED)
add_library(jolt_shim STATIC jolt_shim.cpp)
target_include_directories(jolt_shim PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(jolt_shim PRIVATE Jolt::Jolt)
