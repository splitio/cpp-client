set(SPLITIO_LOG_LEVEL "SPLITIO_LOG_LEVEL_OFF" CACHE STRING "Minimum log level to be enabled in code")
set_property(CACHE SPLITIO_LOG_LEVEL PROPERTY STRINGS
    SPLITIO_LOG_LEVEL_TRACE 
    SPLITIO_LOG_LEVEL_DEBUG 
    SPLITIO_LOG_LEVEL_INFO 
    SPLITIO_LOG_LEVEL_WARN 
    SPLITIO_LOG_LEVEL_ERROR 
    SPLITIO_LOG_LEVEL_CRITICAL
    SPLITIO_LOG_LEVEL_OFF)

configure_file(logcfg.hpp.in include/splitio/foundation/logging/logcfg.hpp)


add_library(logging OBJECT
    src/logger.cpp)

target_include_directories(logging 
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PUBLIC ${PROJECT_BINARY_DIR}/foundation/logging/include)  # config is made public because it's referenced by the main header

# Add External logging library
add_subdirectory(extern)
target_link_libraries(logging spdlog::spdlog)
