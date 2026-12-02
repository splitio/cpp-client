# A client-side consumer of a local installation created with:
#   cmake --install build --prefix dist/local-sdk --component commons --config Release
#   cmake --install build --prefix dist/local-sdk --component client_side --config Release
#   cmake -S examples/local-prefix -B build-local-prefix -DCMAKE_PREFIX_PATH=$PWD/dist/local-sdk
cmake_minimum_required(VERSION 3.24)

project(split-local-prefix-sample LANGUAGES CXX)

find_package(split-client-side CONFIG REQUIRED)

enable_testing()

add_executable(split_local_prefix_sample main.cpp)
target_link_libraries(split_local_prefix_sample PRIVATE split::client_side)
add_test(NAME split_local_prefix_sample COMMAND split_local_prefix_sample)
