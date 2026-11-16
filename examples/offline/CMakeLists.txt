# A standalone consumer of the installed SDK. Configure it against an install prefix:
#   cmake -S examples/offline -B build-sample -DCMAKE_PREFIX_PATH=/path/to/prefix
cmake_minimum_required(VERSION 3.24)

project(split-offline-sample LANGUAGES CXX)

option(SPLIT_SAMPLE_OPENFEATURE "Also build the OpenFeature sample (needs the openfeature component)" OFF)

if(SPLIT_SAMPLE_OPENFEATURE)
    find_package(split-sdk CONFIG REQUIRED COMPONENTS openfeature server_side)
else()
    find_package(split-sdk CONFIG REQUIRED COMPONENTS server_side)
endif()

enable_testing()

add_executable(split_offline_sample main.cpp)
target_link_libraries(split_offline_sample PRIVATE split::server_side)
target_compile_definitions(split_offline_sample PRIVATE
    SPLIT_SAMPLE_FLAGS="${CMAKE_CURRENT_SOURCE_DIR}/flags.yaml")
add_test(NAME split_offline_sample COMMAND split_offline_sample)

if(SPLIT_SAMPLE_OPENFEATURE)
    add_executable(split_openfeature_sample openfeature.cpp)
    target_link_libraries(split_openfeature_sample PRIVATE split::openfeature split::server_side)
    target_compile_definitions(split_openfeature_sample PRIVATE
        SPLIT_SAMPLE_FLAGS="${CMAKE_CURRENT_SOURCE_DIR}/flags.yaml")
    add_test(NAME split_openfeature_sample COMMAND split_openfeature_sample)
endif()
