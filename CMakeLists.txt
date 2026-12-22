cmake_minimum_required(VERSION 3.25)
project(DeviceScope VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

option(DS_WARNINGS_AS_ERRORS "Stop the build on a warning in our own code" ON)
option(DS_BUILD_TESTS "Build the tests" ON)
option(DS_BUILD_FUZZERS "Build the fuzz targets (clang with libFuzzer)" OFF)
set(DS_SANITIZE "" CACHE STRING "Sanitizers for the whole build, for example address,undefined")

if(DS_SANITIZE)
    add_compile_options(-fsanitize=${DS_SANITIZE} -fno-omit-frame-pointer -fno-sanitize-recover=all)
    add_link_options(-fsanitize=${DS_SANITIZE})
endif()

include(cmake/Warnings.cmake)
include(cmake/Dependencies.cmake)

add_subdirectory(src/core)

if(DS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
if(DS_BUILD_FUZZERS)
    add_subdirectory(fuzz)
endif()
