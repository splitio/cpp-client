# OpenFeature has no upstream CMake package: it requires source, even when Abseil is installed.
# An explicit source directory is the supported way to build the provider without downloading.
include(FetchContent)

if(FETCHCONTENT_SOURCE_DIR_OPENFEATURE_CPP_SDK)
    if(NOT IS_ABSOLUTE "${FETCHCONTENT_SOURCE_DIR_OPENFEATURE_CPP_SDK}")
        message(FATAL_ERROR "FETCHCONTENT_SOURCE_DIR_OPENFEATURE_CPP_SDK must be an absolute path.")
    endif()
    foreach(required LICENSE openfeature/client_api.cpp openfeature/provider.h)
        if(NOT EXISTS "${FETCHCONTENT_SOURCE_DIR_OPENFEATURE_CPP_SDK}/${required}")
            message(FATAL_ERROR "FETCHCONTENT_SOURCE_DIR_OPENFEATURE_CPP_SDK is not a usable OpenFeature "
                                "C++ SDK source directory: missing ${required}.")
        endif()
    endforeach()
elseif(NOT SPLIT_FETCH_DEPENDENCIES)
    message(FATAL_ERROR "OpenFeature C++ SDK source is required and SPLIT_FETCH_DEPENDENCIES is OFF. "
                        "Set FETCHCONTENT_SOURCE_DIR_OPENFEATURE_CPP_SDK to the absolute path of "
                        "the extracted OpenFeature C++ SDK v0.1.4 sources.")
endif()

FetchContent_Declare(openfeature_cpp_sdk
    URL https://github.com/open-feature/cpp-sdk/archive/refs/tags/v0.1.4.tar.gz
    URL_HASH SHA256=16b4e2805576d08e7dfc7080074f7263c48f301fb8684b07726fa98c955387d3
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
# No CMakeLists.txt upstream, so this only acquires the source directory.
FetchContent_MakeAvailable(openfeature_cpp_sdk)
if(FETCHCONTENT_SOURCE_DIR_OPENFEATURE_CPP_SDK)
    message(STATUS "split: OpenFeature C++ SDK (provided source)")
else()
    message(STATUS "split: OpenFeature C++ SDK 0.1.4 (fetched)")
endif()