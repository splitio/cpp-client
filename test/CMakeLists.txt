set(CATCH2_DIR "extern/catch2")

add_subdirectory("${CATCH2_DIR}" "${CATCH2_DIR}")

add_executable(tests
    main.cpp
    splitio/util/backports/test_any.cpp
    splitio/util/backports/test_span.cpp
    splitio/util/backports/test_string_view.cpp
    splitio/util/test_result.cpp
    splitio/test_client.cpp
    splitio/test_attributes.cpp
    splitio/test_c.cpp)

target_link_libraries(tests 
    Catch2::Catch2
    splitio 
    $<TARGET_PROPERTY:splitio,LINK_LIBRARIES>)

# Catch2 headers have a flakey fail on a macro expansion. avoid that check
if (CMAKE_CXX_CPPCHECK) 
    set_property(
        TARGET tests
        PROPERTY CXX_CPPCHECK "${CMAKE_CXX_CPPCHECK};--suppress=preprocessorErrorDirective")
endif()

target_include_directories(tests
    PRIVATE $<TARGET_PROPERTY:splitio,INCLUDE_DIRECTORIES>)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/${CATCH2_DIR}/contrib")

include(CTest)
include(Catch)
catch_discover_tests(tests)
