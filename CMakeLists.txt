CMAKE_MINIMUM_REQUIRED(VERSION 3.1)

set(PROJECT_VERSION 0.1.0)

project("splitio-client"
        VERSION "${PROJECT_VERSION}"
        LANGUAGES CXX)

option(BUILD_SHARED_LIBS "Build splitio as a shared library" ON)
option(SPLITIO_BUILD_TESTING "Build splitio-client tests" ON)
option(USE_BOOST_PRIMITIVES "Use lib-boost for optional, filesystem & variant implementations" OFF)
option(BUILD_EXAMPLES "Build example snippets" OFF)

if (BUILD_TESTING AND SPLITIO_BUILD_TESTING)
    enable_testing()
    set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS YES)
else()
    # If we're not building tests, ensure that only the main API is exported
    set(CMAKE_CXX_VISIBILITY_PRESET hidden)
    set(CMAKE_CXX_VISIBILITY_INLINES_HIDDEN YES)
endif()

# Requires C++17 || (C++11 && Boost)
if (USE_BOOST_PRIMITIVES)
    set(CMAKE_CXX_STANDARD 11)
    find_package(Boost 1.60 REQUIRED COMPONENTS filesystem)
else()
    set(CMAKE_CXX_STANDARD 17)
endif()

# Let the code know whether we're using boost or not
configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/src/splitio/util/config.hpp.in"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/splitio/util/config.hpp")

# Enforce the resolved C++ standard
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Release by default
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

include_directories(${CMAKE_CURRENT_SOURCE_DIR}/include)
include_directories(${CMAKE_CURRENT_BINARY_DIR}/include)
include(GNUInstallDirs)

add_subdirectory(src)

include(GenerateExportHeader)
# generate_export_header("splitio")

if (BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if (BUILD_TESTING AND SPLITIO_BUILD_TESTING)
    add_subdirectory(test)
endif()

