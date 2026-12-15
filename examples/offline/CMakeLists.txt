# A standalone consumer of the installed SDK. Configure it against an install prefix:
#   cmake -S examples/offline -B build-sample -DCMAKE_PREFIX_PATH=/path/to/prefix
cmake_minimum_required(VERSION 3.24)

project(split-offline-sample LANGUAGES CXX)

find_package(split-server-side CONFIG REQUIRED)

enable_testing()

add_executable(split_offline_sample main.cpp)
target_link_libraries(split_offline_sample PRIVATE split::server_side)
target_compile_definitions(split_offline_sample PRIVATE
    SPLIT_SAMPLE_FLAGS="${CMAKE_CURRENT_SOURCE_DIR}/flags.yaml")
add_test(NAME split_offline_sample COMMAND split_offline_sample)
