# The OpenFeature provider. The OpenFeature C++ SDK builds with Bazel only, so its sources are
# compiled here, against Abseil (installed, or the pinned release).

option(SPLIT_OPENFEATURE "Build the OpenFeature provider (downloads the OpenFeature C++ SDK and Abseil if needed)" OFF)
if(NOT SPLIT_OPENFEATURE)
    return()
endif()

find_package(absl CONFIG QUIET)
if(TARGET absl::status AND TARGET absl::statusor)
    message(STATUS "split: Abseil ${absl_VERSION} (installed)")
else()
    split_require_fetch(abseil-cpp)
    set(ABSL_PROPAGATE_CXX_STD ON CACHE INTERNAL "")
    set(ABSL_BUILD_TESTING OFF CACHE INTERNAL "")
    set(ABSL_ENABLE_INSTALL OFF CACHE INTERNAL "")
    FetchContent_Declare(abseil-cpp
        URL https://github.com/abseil/abseil-cpp/releases/download/20250814.2/abseil-cpp-20250814.2.tar.gz
        URL_HASH SHA256=f9148fb00ec98a2396bdf875c99a78e6a70afa662b107862d92b285d857a8320
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(abseil-cpp)
    message(STATUS "split: Abseil 20250814.2 (fetched)")
endif()

include(${CMAKE_CURRENT_LIST_DIR}/openfeature-source.cmake)

set(_of ${openfeature_cpp_sdk_SOURCE_DIR}/openfeature)
add_library(openfeature_cpp STATIC
    ${_of}/client_api.cpp
    ${_of}/evaluation_context.cpp
    ${_of}/feature_provider_status_manager.cpp
    ${_of}/flag_evaluation_details.cpp
    ${_of}/global_context_manager.cpp
    ${_of}/hook.cpp
    ${_of}/hook_context.cpp
    ${_of}/hook_data.cpp
    ${_of}/noop_provider.cpp
    ${_of}/openfeature_api.cpp
    ${_of}/provider_repository.cpp
    ${_of}/resolution_details.cpp
    ${_of}/value.cpp
    ${_of}/memory_provider/in_memory_provider.cpp)
add_library(openfeature::sdk ALIAS openfeature_cpp)
target_include_directories(openfeature_cpp SYSTEM PUBLIC $<BUILD_INTERFACE:${openfeature_cpp_sdk_SOURCE_DIR}>)
target_compile_features(openfeature_cpp PUBLIC cxx_std_17)
target_link_libraries(openfeature_cpp PUBLIC absl::status absl::statusor Threads::Threads)
set_target_properties(openfeature_cpp PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(SPLIT_SANITIZER_FLAGS)
    target_compile_options(openfeature_cpp PRIVATE ${SPLIT_SANITIZER_FLAGS})
endif()

add_library(split_openfeature src/openfeature/provider.cpp)
add_library(split::openfeature ALIAS split_openfeature)
target_include_directories(split_openfeature
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(split_openfeature PUBLIC split_commons openfeature_cpp PRIVATE $<BUILD_INTERFACE:${SPLIT_JSON_TARGET}>)
split_configure_target(split_openfeature)
