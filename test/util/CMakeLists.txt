add_library(integration_testutils OBJECT)

target_include_directories(integration_testutils
    PUBLIC include/)

target_sources(integration_testutils
    PRIVATE src/server.cpp)

target_link_libraries(integration_testutils
    PUBLIC http
    PUBLIC coreutil
    PRIVATE backports)
