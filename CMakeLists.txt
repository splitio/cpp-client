CMAKE_MINIMUM_REQUIRED(VERSION 3.12)

set(PROJECT_VERSION 0.1.0)

project("splitio-client"
        VERSION "${PROJECT_VERSION}"
        LANGUAGES CXX)

option(BUILD_SHARED_LIBS "Build splitio as a shared library" OFF)
option(SPLITIO_BUILD_TESTING "Build splitio-client tests" OFF)
option(SPLITIO_BUILD_EXAMPLES "Build example snippets" OFF)
option(SPLIITO_STATIC_ANALYSYS "Run static analysis tools" ON)

# Release by default
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

include(cmake/out_of_source.cmake)      # Ensure the build is done in a separate folder
include(cmake/compiler_settings.cmake)  # Setup basic compiler flags (C++11, no extensions, color output)
include(cmake/symbol_visibility.cmake)  # Setup symbol-visibility based on whether testing is enabled or not.
include(cmake/coverage.cmake)           # Import coverage enabling function (used on targets)
include(cmake/compiler_warnings.cmake)  # Import compiler warning enabling function (used on targets)
include(cmake/static_analysis.cmake)    # Setup static analysis
include(cmake/sanitizers.cmake)         # Import runtime sanitization enabling function (used on targets)
include(cmake/doxygen.cmake)            # Allow building associated documentation

add_subdirectory(foundation)            # Build internal foundation libraries
add_subdirectory(components)            # Build internal split-specific components
add_subdirectory(optional)              # Pluggable storages, impression listener, etc.
add_subdirectory(src)                   # Build main project

if (SPLITIO_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if (BUILD_TESTING AND SPLITIO_BUILD_TESTING)
    add_subdirectory(test)
endif()
