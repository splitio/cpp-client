add_executable(main main.cpp)
target_link_libraries(main
    sse
    coreutil
    backports
    mpspp
    http
    mpspp_curl
    logging)

EnableCompilerWarnings(main)

add_library(splitio 
    splitio/attributes.cpp
    splitio/client.cpp
    splitio/csplitio.cpp)

EnableCompilerWarnings(splitio)

target_include_directories(splitio
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    SYSTEM PUBLIC ${CMAKE_PROJECT_DIR}/include)  # SYSTEM prevents this includes from propagating it's own warnings to projects using this library

install(TARGETS splitio
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
