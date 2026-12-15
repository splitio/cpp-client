# A client-side consumer of a local installation created with:
#   cmake --install build --prefix dist/local-sdk --component commons --config Release
#   cmake --install build --prefix dist/local-sdk --component client_side --config Release
#   cmake -S examples/client-side-package-consumer -B build-client-side-package-consumer -DCMAKE_PREFIX_PATH=$PWD/dist/local-sdk
cmake_minimum_required(VERSION 3.24)

project(split-client-side-package-consumer LANGUAGES CXX)

find_package(split-client-side CONFIG REQUIRED)

enable_testing()

add_executable(split_client_side_package_consumer main.cpp)
target_link_libraries(split_client_side_package_consumer PRIVATE split::client_side)
add_test(NAME split_client_side_package_consumer COMMAND split_client_side_package_consumer)
