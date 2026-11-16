cmake_minimum_required(VERSION 3.24)
project(split_commons_test_package LANGUAGES CXX)
find_package(split-commons CONFIG REQUIRED)
add_executable(consumer consumer.cpp)
target_compile_features(consumer PRIVATE cxx_std_17)
target_link_libraries(consumer PRIVATE split::commons)

# Present when the package was built with the openfeature option.
if(TARGET split::openfeature)
    add_executable(consumer_openfeature consumer_openfeature.cpp)
    target_compile_features(consumer_openfeature PRIVATE cxx_std_17)
    target_link_libraries(consumer_openfeature PRIVATE split::openfeature)
endif()
