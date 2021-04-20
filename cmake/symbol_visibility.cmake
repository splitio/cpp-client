# CXX_VISIBILITY_PRESET
cmake_policy(SET CMP0063 NEW) 

if (BUILD_TESTING AND SPLITIO_BUILD_TESTING)
    enable_testing()
    set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS YES)
else()
    # If we're not building tests, ensure that only the main API is exported
    set(CMAKE_CXX_VISIBILITY_PRESET hidden)
    set(CMAKE_CXX_VISIBILITY_INLINES_HIDDEN YES)
endif()

include(GenerateExportHeader)
# generate_export_header("splitio")

