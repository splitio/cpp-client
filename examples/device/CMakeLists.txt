cmake_minimum_required(VERSION 3.24)
project(split-device-sample LANGUAGES CXX)

option(SPLIT_SAMPLE_OPENFEATURE "Also compile the networked OpenFeature device sample" OFF)
if(SPLIT_SAMPLE_OPENFEATURE)
    find_package(split-sdk CONFIG REQUIRED COMPONENTS openfeature client_side)
else()
    find_package(split-sdk CONFIG REQUIRED COMPONENTS client_side)
endif()
add_executable(split_device_sample main.cpp)
target_compile_features(split_device_sample PRIVATE cxx_std_20)
target_link_libraries(split_device_sample PRIVATE split::client_side)

if(SPLIT_SAMPLE_OPENFEATURE)
    add_executable(split_device_openfeature_sample main.cpp)
    target_compile_features(split_device_openfeature_sample PRIVATE cxx_std_20)
    target_compile_definitions(split_device_openfeature_sample PRIVATE SPLIT_SAMPLE_OPENFEATURE)
    target_link_libraries(split_device_openfeature_sample PRIVATE split::openfeature split::client_side)
endif()

# No automatic test: running this sample contacts the configured FME environment
# and records real impressions. Use an approved test credential and target.