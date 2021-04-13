CMAKE_MINIMUM_REQUIRED(VERSION 3.1)

set(PROJECT_VERSION 0.1.0)

project("splitio-client"
        VERSION "${PROJECT_VERSION}"
        LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)

# CXX_VISIBILITY_PRESET
cmake_policy(SET CMP0063 NEW) 

option(BUILD_SHARED_LIBS "Build splitio as a shared library" OFF)
option(SPLITIO_BUILD_TESTING "Build splitio-client tests" OFF)
option(SPLITIO_BUILD_EXAMPLES "Build example snippets" OFF)
option(SPLIITO_STATIC_ANALYSYS "Run static analysis tools" ON)
if (BUILD_TESTING AND SPLITIO_BUILD_TESTING)
    enable_testing()
    set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS YES)
else()
    # If we're not building tests, ensure that only the main API is exported
    set(CMAKE_CXX_VISIBILITY_PRESET hidden)
    set(CMAKE_CXX_VISIBILITY_INLINES_HIDDEN YES)
endif()

# Enforce the resolved C++ standard
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Release by default
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# TODO: REVIEW THIS!
# include_directories(${CMAKE_CURRENT_SOURCE_DIR}/include)
# include_directories(${CMAKE_CURRENT_BINARY_DIR}/include)
# include(GNUInstallDirs)

# Setup compiler warnings
include(cmake/compiler_warnings.cmake)

# Setup static analysis
include(cmake/static_analysis.cmake)

# Internal libraries
add_subdirectory(libs)

# Main project
add_subdirectory(src)



include(GenerateExportHeader)
# generate_export_header("splitio")

if (BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if (BUILD_TESTING AND SPLITIO_BUILD_TESTING)
    add_subdirectory(test)
endif()

