option(SPLITIO_TESTING_STATIC_ANALYSIS "Run static analysis on unit tests" OFF)
if(NOT ${SPLITIO_TESTING_STATIC_ANALYSIS})
    set(CMAKE_CXX_CPPCHECK "")
    set(CMAKE_CXX_CLANG_TIDY "")
    set(CMAKE_CXX_INCLUDE_WHAT_YOU_USE "")
endif()

# Add test framework dependency
set(CATCH2_DIR "extern/catch2")
add_subdirectory("${CATCH2_DIR}" "${CATCH2_DIR}")

# Add test helpers
add_subdirectory(util)

# Add test cases
add_subdirectory(foundation)
add_subdirectory(components)
add_subdirectory(optional)

add_subdirectory(splitio)
add_subdirectory(integration)

add_executable(unit_tests
    ${FOUNDATION_TEST_FILES}
    ${COMPONENTS_TEST_FILES}
    ${OPTIONAL_TEST_FILES}
    # ${SPLITIO_INTERFACE_TEST_FILES}
    main.cpp)

target_link_libraries(unit_tests
    PRIVATE Catch2::Catch2
    PRIVATE splitio
    PRIVATE http
    PRIVATE backports
    PRIVATE mpspp
    PRIVATE mpspp_curl
    PRIVATE coreutil
    PRIVATE logging
    PRIVATE serialization
    PRIVATE models
    PRIVATE api
    PRIVATE storage
    PRIVATE pluggable_storage
    PRIVATE runtime
    PRIVATE synchronizer)

# Link against winsock if in windows
if (WIN32)
    target_link_libraries(unit_tests
        PRIVATE wsock32
        PRIVATE ws2_32)
endif()

EnableCompilerWarnings(unit_tests)
EnableRuntimeSanitizers(unit_tests)

# # Grant the tests access to non-public headers:
# target_include_directories(unit_tests
#     PRIVATE $<TARGET_PROPERTY:splitio,INCLUDE_DIRECTORIES>)

# add_executable(integration_tests
#     ${INTEGRATION_TEST_FILES})
#    main.cpp)

# target_link_libraries(integration_tests
    #    Catch2::Catch2
    #    coreutil
    #    http
    #    integration_testutils)

# Enable using catch's cmake modules
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/${CATCH2_DIR}/contrib")

# Discover tests
include(CTest)
include(Catch)
 catch_discover_tests(unit_tests)
# catch_discover_tests(integration_tests)
