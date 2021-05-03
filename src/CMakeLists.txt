add_executable(main main.cpp)
 target_link_libraries(main
     sse
     coreutil
     backports
     mpspp
     http
     mpspp_curl
     logging)
 
 EnableRuntimeSanitizers(main)
 EnableCompilerWarnings(main)
 
add_executable(main2 main2.cpp)
target_link_libraries(main2
    PRIVATE serialization)

add_library(splitio 
    splitio/attributes.cpp
    splitio/client.cpp
    splitio/csplitio.cpp)

EnableCompilerWarnings(splitio)
EnableRuntimeSanitizers(splitio)


add_executable(main3 main3.cpp)
target_link_libraries(main3
    PUBLIC coreutil)

target_include_directories(splitio
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    PUBLIC ${PROJECT_SOURCE_DIR}/include)

install(TARGETS splitio
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
