add_library(integration_testutils OBJECT)

target_include_directories(integration_testutils
    PUBLIC include/)

target_sources(integration_testutils
    PRIVATE src/server.cpp)

find_package(Threads REQUIRED)

target_link_libraries(integration_testutils
    PUBLIC http
    PUBLIC coreutil
    PRIVATE backports
    PRIVATE Threads::Threads)

if (WIN32)
    target_link_libraries(integration_testutils
        PRIVATE wsock32
        PRIVATE ws2_32)
endif()
