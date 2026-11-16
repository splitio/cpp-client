cmake_minimum_required(VERSION 3.24)
project(server_side_test_package LANGUAGES CXX)
find_package(split-server-side CONFIG REQUIRED)
add_executable(consumer consumer.cpp)
target_compile_features(consumer PRIVATE cxx_std_17)
target_link_libraries(consumer PRIVATE split::server_side)

# Built with -o split-commons/*:openfeature=True: the provider takes this product's factory.
find_package(split-commons CONFIG QUIET)
if(TARGET split::openfeature)
    add_executable(consumer_openfeature consumer_openfeature.cpp)
    target_compile_features(consumer_openfeature PRIVATE cxx_std_17)
    target_link_libraries(consumer_openfeature PRIVATE split::openfeature split::server_side)
endif()
