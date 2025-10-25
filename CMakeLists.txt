cmake_minimum_required(VERSION 3.10)
project(j2534-shim VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(j2534_shim SHARED src/j2534_shim.cpp)
target_include_directories(j2534_shim PRIVATE include)

if (MSVC)
  # export all symbols for easier debugging
  target_compile_definitions(j2534_shim PRIVATE _WINDLL)
endif()
