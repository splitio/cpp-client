cmake_minimum_required(VERSION 3.24)
project(split-device-sample LANGUAGES CXX)

find_package(split-client-side CONFIG REQUIRED)
add_executable(split_device_sample main.cpp)
target_compile_features(split_device_sample PRIVATE cxx_std_20)
target_link_libraries(split_device_sample PRIVATE split::client_side)

# No automatic test: running this sample contacts the configured FME environment
# and records real impressions. Use an approved test credential and target.