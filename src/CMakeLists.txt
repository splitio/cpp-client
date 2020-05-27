set(SPLITIO_SOURCES
    splitio/attributes.cpp)

add_library(splitio ${SPLITIO_SOURCES})

target_include_directories(splitio
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE $<$<BOOL:${USE_BOOST_PRIMITIVES}>:${Boost_INCLUDE_DIR}>
    SYSTEM PUBLIC ${CMAKE_PROJECT_DIR}/include)  # SYSTEM prevents this includes from propagating it's own warnings to projects using this library

install(TARGETS splitio
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
