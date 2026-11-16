cmake_minimum_required(VERSION 3.24)

project(split-cpp-sdk
    DESCRIPTION "Harness FME C++ SDK"
    LANGUAGES CXX)

# Each library has its own version, in a one-line file under versions/ (see versions/README.md), like each Dart
# package has its own pubspec version. There is no single SDK version.
foreach(_split_library IN ITEMS commons server_side client_side)
    file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/versions/${_split_library} _split_version LIMIT_COUNT 1)
    if(NOT _split_version MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
        message(FATAL_ERROR "versions/${_split_library} must hold <major>.<minor>.<patch>, found '${_split_version}'")
    endif()
    string(TOUPPER ${_split_library} _split_upper)
    set(SPLIT_${_split_upper}_VERSION ${_split_version})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/versions/${_split_library})
endforeach()

if(NOT DEFINED CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 17)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(SPLIT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
set(SPLIT_SANITIZER "" CACHE STRING "Sanitizer for the build: address, undefined, thread, or empty")
option(SPLIT_REQUIRE_CONFORMANCE "Fail configuration when the conformance suite is missing" OFF)
# SPLIT_CONFORMANCE_DIR, the location of the shared conformance suite, is declared and searched for in
# cmake/conformance.cmake.
set(SPLIT_DART_FIXTURES_DIR "" CACHE PATH
    "The Dart SDK's shared evaluation fixtures (dart-client/packages/e2e/test/shared_data); empty skips them")
# Tests run on the build host, so a cross build skips them unless asked.
if(CMAKE_CROSSCOMPILING)
    set(_split_tests_default OFF)
else()
    set(_split_tests_default ON)
endif()
option(SPLIT_BUILD_TESTS "Build the unit tests and the conformance runner and register them with CTest" ${_split_tests_default})
option(SPLIT_TEST_JUNIT_CASES "Have ctest's split_tests also write one JUnit <testcase> per test case to <build>/junit-cases.xml" OFF)
option(SPLIT_CONFIGS "Build the Harness Configs and AI config client (include/split/configs.hpp; beta wire protocol)" ON)
option(SPLIT_DEVICE_PROFILE "Lean build for devices: turns the Redis consumer (hiredis, OpenSSL) off" OFF)
if(SPLIT_DEVICE_PROFILE)
    set(SPLIT_REDIS OFF CACHE BOOL "Build the Redis consumer mode (hiredis)" FORCE)
endif()

set(SPLIT_SANITIZER_FLAGS "")
if(SPLIT_SANITIZER)
    if(MSVC)
        message(FATAL_ERROR "SPLIT_SANITIZER is not supported with MSVC")
    endif()
    if(SPLIT_SANITIZER STREQUAL "address")
        set(SPLIT_SANITIZER_FLAGS "-fsanitize=address,undefined" "-fno-sanitize-recover=undefined" "-fno-omit-frame-pointer")
    elseif(SPLIT_SANITIZER STREQUAL "undefined")
        set(SPLIT_SANITIZER_FLAGS "-fsanitize=undefined" "-fno-sanitize-recover=undefined" "-fno-omit-frame-pointer")
    elseif(SPLIT_SANITIZER STREQUAL "thread")
        set(SPLIT_SANITIZER_FLAGS "-fsanitize=thread" "-fno-omit-frame-pointer")
    else()
        message(FATAL_ERROR "Unknown SPLIT_SANITIZER '${SPLIT_SANITIZER}'. Use address, undefined, or thread.")
    endif()
endif()
option(SPLIT_FUZZ "Build the libFuzzer targets in tests/fuzz (Clang with SPLIT_SANITIZER=address; see cmake/fuzz.cmake)" OFF)
if(SPLIT_FUZZ)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR NOT SPLIT_SANITIZER STREQUAL "address")
        message(FATAL_ERROR "SPLIT_FUZZ needs Clang and -DSPLIT_SANITIZER=address")
    endif()
    # Coverage instrumentation for the SDK itself; the fuzz targets add the engine when they link.
    list(APPEND SPLIT_SANITIZER_FLAGS "-fsanitize=fuzzer-no-link")
endif()

function(split_configure_target target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8)
        if(SPLIT_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        if(SPLIT_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
    if(SPLIT_SANITIZER_FLAGS)
        target_compile_options(${target} PRIVATE ${SPLIT_SANITIZER_FLAGS})
        target_link_options(${target} PRIVATE ${SPLIT_SANITIZER_FLAGS})
    endif()
endfunction()

include(cmake/dependencies.cmake)
include(cmake/redis.cmake)

# The library is split the way the Dart SDK is (splitio_commons, splitio_client_side, splitio_server_side):
#
#   split_commons       core, runtime and sdk: evaluation, synchronization, streaming, recording and the
#                       factory machinery both products share. Knows neither product (see
#                       tools/check-code-quality.sh for the include rules that keep it so).
#   split_server_side   the server-side SDK: localhost mode, consumer mode (Redis and storage wrappers),
#                       segment definitions, the Configs client. Links split_commons.
#   split_client_side   the client-side SDK: per-key memberships, the persistent cache, several keys on one
#                       factory. Links split_commons.
#   split_sdk           both of the above, for programs and tools that want everything.
#
# A program that links one product does not carry the other's code. Both can be linked into one program.
option(SPLIT_SERVER_SIDE "Build the server-side SDK (split::server_side)" ON)
option(SPLIT_CLIENT_SIDE "Build the client-side SDK (split::client_side)" ON)
if(NOT SPLIT_SERVER_SIDE AND NOT SPLIT_CLIENT_SIDE)
    message(FATAL_ERROR "split: turn on SPLIT_SERVER_SIDE, SPLIT_CLIENT_SIDE or both")
endif()
if(SPLIT_BUILD_TESTS AND NOT (SPLIT_SERVER_SIDE AND SPLIT_CLIENT_SIDE))
    message(STATUS "split: the tests exercise both products, so they are not built when one is off")
    set(SPLIT_BUILD_TESTS OFF)
endif()
if(NOT SPLIT_SERVER_SIDE)
    # The Redis consumer and the Configs client belong to the server-side product.
    set(SPLIT_CONFIGS OFF)
    set(SPLIT_HIREDIS_TARGET "")
    set(SPLIT_HIREDIS_SSL_TARGET "")
endif()

add_library(split_commons
    src/version.cpp
    src/core/client.cpp
    src/core/evaluator.cpp
    src/core/events.cpp
    src/core/fallback.cpp
    src/core/hash.cpp
    src/core/impressions.cpp
    src/core/input.cpp
    src/core/int128.cpp
    src/core/json.cpp
    src/core/matcher.cpp
    src/core/model.cpp
    src/core/push.cpp
    src/core/pycompat.cpp
    src/core/regex.cpp
    src/core/semver.cpp
    src/core/unicode.cpp
    src/core/unicode_tables.cpp
    src/core/validation.cpp
    src/runtime/api.cpp
    src/runtime/config.cpp
    src/runtime/delivery.cpp
    src/runtime/fork.cpp
    src/runtime/http.cpp
    src/runtime/net.cpp
    src/runtime/push.cpp
    src/runtime/recorder.cpp
    src/runtime/runtime.cpp
    src/runtime/senders.cpp
    src/runtime/status.cpp
    src/runtime/storage.cpp
    src/runtime/sync.cpp
    src/runtime/telemetry.cpp
    src/sdk/config.cpp
    src/sdk/dispatcher.cpp
    src/sdk/inner.cpp
    src/sdk/ready_timer.cpp
    src/sdk/factory.cpp)
add_library(split::commons ALIAS split_commons)
# Each library's version has one source: its file in versions/. Each product's version.cpp builds its own
# "cpp_st-<version>" or "cpp_mt-<version>" from it (see include/split/version.hpp).
set_source_files_properties(src/version.cpp PROPERTIES
    COMPILE_DEFINITIONS "SPLIT_COMMONS_VERSION_STRING=\"${SPLIT_COMMONS_VERSION}\"")
set_target_properties(split_commons PROPERTIES EXPORT_NAME commons)

target_include_directories(split_commons
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src)
# The internal headers include nlohmann/json, so in-tree targets that include them (tests, the
# conformance runner) need it too. Installed consumers only see include/split, which does not.
target_link_libraries(split_commons
    PUBLIC $<BUILD_INTERFACE:${SPLIT_JSON_TARGET}>
    PRIVATE ${SPLIT_PCRE2_TARGET} CURL::libcurl ZLIB::ZLIB Threads::Threads)
if(WIN32)
    target_link_libraries(split_commons PRIVATE ws2_32)
endif()
target_compile_features(split_commons PUBLIC cxx_std_17)
split_configure_target(split_commons)
if(SPLIT_SANITIZER_FLAGS)
    target_link_options(split_commons INTERFACE ${SPLIT_SANITIZER_FLAGS})
endif()

# What a product library needs on top of the commons: the in-tree headers (the flavor code includes them),
# the same warnings, and the commons to link.
function(split_add_product_library target export_name)
    add_library(${target} ${ARGN})
    add_library(split::${export_name} ALIAS ${target})
    set_target_properties(${target} PROPERTIES EXPORT_NAME ${export_name})
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(${target} PUBLIC split_commons PRIVATE Threads::Threads)
    target_compile_features(${target} PUBLIC cxx_std_17)
    split_configure_target(${target})
endfunction()

get_target_property(_split_commons_kind split_commons TYPE)
if(_split_commons_kind STREQUAL "SHARED_LIBRARY")
    set(SPLIT_SDK_SHARED TRUE)
else()
    set(SPLIT_SDK_SHARED FALSE)
endif()
set(SPLIT_PRODUCT_TARGETS "")
set(SPLIT_PRODUCT_COMPONENTS "")

if(SPLIT_SERVER_SIDE)
    split_add_product_library(split_server_side server_side
        src/server_side/client.cpp
        src/server_side/factory.cpp
        src/server_side/flavor.cpp
        src/server_side/edition.cpp
        src/server_side/local_backends.cpp
        src/server_side/localhost.cpp
        src/server_side/localhost_file.cpp
        src/server_side/consumer.cpp
        src/server_side/pluggable.cpp
        src/server_side/segment_definitions.cpp
        src/server_side/version.cpp)
    set_source_files_properties(src/server_side/version.cpp PROPERTIES
        COMPILE_DEFINITIONS "SPLIT_SERVER_SIDE_VERSION_STRING=\"${SPLIT_SERVER_SIDE_VERSION}\"")
    list(APPEND SPLIT_PRODUCT_TARGETS split_server_side)
    list(APPEND SPLIT_PRODUCT_COMPONENTS server_side)
    if(SPLIT_CONFIGS)
        target_sources(split_server_side PRIVATE
            src/server_side/configs_core.cpp src/server_side/configs_runtime.cpp src/server_side/configs.cpp)
    endif()
    if(SPLIT_HIREDIS_TARGET)
        target_sources(split_server_side PRIVATE src/server_side/redis.cpp)
        target_compile_definitions(split_server_side PRIVATE SPLIT_WITH_REDIS)
        # hiredis_ssl first: in a static link it needs symbols from hiredis.
        if(SPLIT_HIREDIS_SSL_TARGET)
            target_compile_definitions(split_server_side PRIVATE SPLIT_REDIS_TLS)
            target_link_libraries(split_server_side PRIVATE ${SPLIT_HIREDIS_SSL_TARGET})
        endif()
        target_link_libraries(split_server_side PRIVATE ${SPLIT_HIREDIS_TARGET})
    endif()
endif()

if(SPLIT_CLIENT_SIDE)
    split_add_product_library(split_client_side client_side
        src/client_side/factory.cpp
        src/client_side/flavor.cpp
        src/client_side/edition.cpp
        src/client_side/cache.cpp
        src/client_side/key_registry.cpp
        src/client_side/memberships.cpp
        src/client_side/version.cpp)
    set_source_files_properties(src/client_side/version.cpp PROPERTIES
        COMPILE_DEFINITIONS "SPLIT_CLIENT_SIDE_VERSION_STRING=\"${SPLIT_CLIENT_SIDE_VERSION}\"")
    list(APPEND SPLIT_PRODUCT_TARGETS split_client_side)
    list(APPEND SPLIT_PRODUCT_COMPONENTS client_side)
endif()

# Everything, for programs and tools that do not care which product they carry.
add_library(split_sdk INTERFACE)
add_library(split::sdk ALIAS split_sdk)
set_target_properties(split_sdk PROPERTIES EXPORT_NAME sdk)
target_link_libraries(split_sdk INTERFACE ${SPLIT_PRODUCT_TARGETS})
include(cmake/shared-isolation.cmake)
include(cmake/fuzz.cmake)

if(SPLIT_BUILD_TESTS)
add_executable(split_tests
    tests/main.cpp
    tests/junit.cpp
    tests/junit_test.cpp
    tests/version_test.cpp
    tests/sdk_version_test.cpp
    tests/shared_fixture_test.cpp
    tests/core_evaluator_test.cpp
    tests/core_events_test.cpp
    tests/core_fallback_test.cpp
    tests/core_hash_test.cpp
    tests/core_int128_test.cpp
    tests/core_input_test.cpp
    tests/core_impressions_test.cpp
    tests/core_json_unicode_test.cpp
    tests/core_localhost_test.cpp
    tests/core_pycompat_test.cpp
    tests/core_push_test.cpp
    tests/core_regex_test.cpp
    tests/core_semver_test.cpp
    tests/core_validation_test.cpp
    tests/fork_test.cpp
    tests/host_safety_test.cpp
    tests/mock_server.cpp
    tests/runtime_configs_test.cpp
    tests/runtime_consumer_test.cpp
    tests/runtime_consumer_edge_test.cpp
    tests/runtime_delivery_test.cpp
    tests/runtime_device_test.cpp
    tests/runtime_device_push_test.cpp
    tests/runtime_outage_test.cpp
    tests/runtime_http_test.cpp
    tests/client_side_api_test.cpp
    tests/sdk_layer_test.cpp
    tests/parity_consent_test.cpp
    tests/parity_events_test.cpp
    tests/parity_impressions_test.cpp
    tests/parity_pii_test.cpp
    tests/runtime_callback_test.cpp
    tests/runtime_keys_test.cpp
    tests/runtime_push_test.cpp
    tests/runtime_rates_test.cpp
    tests/runtime_flavor_test.cpp
    tests/runtime_localhost_test.cpp
    tests/runtime_recorder_test.cpp
    tests/runtime_storage_test.cpp
    tests/runtime_sync_test.cpp
    tests/runtime_telemetry_test.cpp
    tests/sdk_test.cpp
    tests/sdk_try_create_test.cpp
    tests/core_model_test.cpp
    # Listed last (history: with this file earlier, the fork test hung under AddressSanitizer on GCC 11; that test
    # is now skipped there, see docs/qualification-results.md, "the ASan fork test hangs on GCC 11").
    tests/core_attribute_rules_test.cpp)
if(SPLIT_CONFIGS)
    target_sources(split_tests PRIVATE tests/configs_test.cpp)
endif()
target_link_libraries(split_tests PRIVATE Threads::Threads ZLIB::ZLIB)
# version_test reads each library's version back out of its file in versions/ to check the compiled-in one against it.
set_source_files_properties(tests/version_test.cpp PROPERTIES COMPILE_DEFINITIONS
    "SPLIT_TEST_VERSIONS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/versions\"")
# The runtime HTTP, sync, delivery and push tests run against a loopback mock server.
if(WIN32)
    target_link_libraries(split_tests PRIVATE ws2_32)
endif()
if(SPLIT_HIREDIS_TARGET)
    target_sources(split_tests PRIVATE tests/runtime_redis_test.cpp)
endif()
target_include_directories(split_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/tests)
target_link_libraries(split_tests PRIVATE split_sdk)
split_configure_target(split_tests)

add_executable(split_conformance conformance/runner.cpp conformance/evaluation.cpp conformance/impressions.cpp conformance/validation.cpp conformance/localhost.cpp conformance/sse.cpp)
target_include_directories(split_conformance PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(split_conformance PRIVATE split_sdk)
split_configure_target(split_conformance)
endif()  # SPLIT_BUILD_TESTS

include(cmake/openfeature.cmake)
if(SPLIT_OPENFEATURE AND SPLIT_BUILD_TESTS)
    add_executable(split_openfeature_tests tests/main.cpp tests/junit.cpp tests/openfeature_test.cpp tests/mock_server.cpp)
    target_include_directories(split_openfeature_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(split_openfeature_tests PRIVATE split_openfeature split_sdk Threads::Threads)
    if(WIN32)
        target_link_libraries(split_openfeature_tests PRIVATE ws2_32)
    endif()
    split_configure_target(split_openfeature_tests)
endif()

if(SPLIT_BUILD_TESTS)
enable_testing()
add_test(NAME split_tests COMMAND split_tests)
add_test(NAME split_openfeature_source_policy COMMAND ${CMAKE_COMMAND}
    -DSDK_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
    -DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/source-policy-test
    -DUPSTREAM_SOURCE=${openfeature_cpp_sdk_SOURCE_DIR}
    "-DTEST_GENERATOR=${CMAKE_GENERATOR}"
    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/openfeature-source-test.cmake)
set(SPLIT_TESTS split_tests)
if(SPLIT_OPENFEATURE AND SPLIT_BUILD_TESTS)
    add_test(NAME split_openfeature_tests COMMAND split_openfeature_tests)
    list(APPEND SPLIT_TESTS split_openfeature_tests)
endif()
# A program that links one product must not carry the other's code. Each program runs, and its symbols are
# checked: the client-side classes must be absent from the server-side program and the other way round.
# (A shared build keeps the products in separate libraries, so there it only proves the program links and runs.)
if(SPLIT_SERVER_SIDE AND SPLIT_CLIENT_SIDE)
    add_executable(split_link_server_only tests/link/server_only.cpp)
    target_link_libraries(split_link_server_only PRIVATE split_server_side)
    split_configure_target(split_link_server_only)
    add_executable(split_link_client_only tests/link/client_only.cpp)
    target_link_libraries(split_link_client_only PRIVATE split_client_side)
    split_configure_target(split_link_client_only)
    add_test(NAME split_link_server_only_runs COMMAND split_link_server_only)
    add_test(NAME split_link_client_only_runs COMMAND split_link_client_only)
    if(NOT SPLIT_SDK_SHARED)
        add_test(NAME split_link_server_only_symbols COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM} -DEXECUTABLE=$<TARGET_FILE:split_link_server_only>
            "-DPATTERNS=11client_side;7runtime11DeviceCache;7runtime11KeyRegistry;MakeClientSideFlavor;ClientMemberships"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/expect-absent-symbols.cmake)
        add_test(NAME split_link_client_only_symbols COMMAND ${CMAKE_COMMAND}
            -DNM=${CMAKE_NM} -DEXECUTABLE=$<TARGET_FILE:split_link_client_only>
            "-DPATTERNS=11server_side;7runtime9Localhost;7runtime15ConsumerStorage;7runtime12RedisBackend;7runtime16PluggableBackend;MakeServerSideFlavor;SegmentDefinitions;ConfigsClient"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/expect-absent-symbols.cmake)
    endif()
endif()
include(cmake/conformance.cmake)
split_find_conformance_suite()
include(cmake/dart-fixtures.cmake)
split_register_dart_fixtures()
if(SPLIT_CONFORMANCE_FOUND)
    add_test(NAME split_conformance COMMAND split_conformance "${SPLIT_CONFORMANCE_FOUND}")
    list(APPEND SPLIT_TESTS split_conformance)
endif()
if(SPLIT_SANITIZER STREQUAL "address" OR SPLIT_SANITIZER STREQUAL "undefined")
    add_executable(split_ubsan_failure_probe tests/ubsan_failure_probe.cpp)
    split_configure_target(split_ubsan_failure_probe)
    add_test(NAME split_ubsan_failure COMMAND ${CMAKE_COMMAND}
        -DPROBE=$<TARGET_FILE:split_ubsan_failure_probe>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/expect-ubsan-failure.cmake)
    list(APPEND SPLIT_TESTS split_ubsan_failure)
endif()
# ThreadSanitizer kills a process that starts a thread after a multi-threaded fork, but creating a
# new factory in the child is the supported way to use the SDK after fork() (README, "Forking"), and
# the fork tests check exactly that. Let them run; TSan's reports in such a child are less reliable.
if(SPLIT_SANITIZER STREQUAL "thread")
    set_tests_properties(${SPLIT_TESTS} PROPERTIES ENVIRONMENT "TSAN_OPTIONS=die_after_fork=0")
endif()
# Apple's ASan rejects detect_leaks and aborts before main. Linux keeps the
# default, so the Linux CI run is the leak check.
if(APPLE AND SPLIT_SANITIZER STREQUAL "address")
    # macOS 26.4 deadlocks every ASan binary at startup (llvm/llvm-project#182943):
    # dyld_shared_cache_iterate_text allocates before ASan's allocator is ready.
    # The shim redirects that call. Remove it once the toolchain ships the fix.
    add_library(split_asan_dyld_shim SHARED cmake/asan-dyld-shim.c)
    target_link_libraries(split_asan_dyld_shim PRIVATE dl)
    set_target_properties(split_asan_dyld_shim PROPERTIES OUTPUT_NAME asan-dyld-shim)
    set_tests_properties(${SPLIT_TESTS} PROPERTIES ENVIRONMENT
        "ASAN_OPTIONS=detect_leaks=0;DYLD_INSERT_LIBRARIES=$<TARGET_FILE:split_asan_dyld_shim>")
endif()
# `split_tests` is one ctest entry holding every case. Its own runner can write a JUnit file with one entry per
# case (`split_tests --junit=<path>`); this option does so under ctest, next to ctest's own --output-junit file.
if(SPLIT_TEST_JUNIT_CASES)
    set_property(TEST split_tests APPEND PROPERTY ENVIRONMENT "SPLIT_TEST_JUNIT=${CMAKE_CURRENT_BINARY_DIR}/junit-cases.xml")
endif()
endif()  # SPLIT_BUILD_TESTS

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(SPLIT_PACKAGE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/split-sdk)
get_target_property(SPLIT_SDK_TYPE split_commons TYPE)
if(SPLIT_SDK_TYPE STREQUAL "SHARED_LIBRARY")
    set(SPLIT_SDK_SHARED TRUE)
else()
    set(SPLIT_SDK_SHARED FALSE)
endif()

install(TARGETS split_commons ${SPLIT_PRODUCT_TARGETS} split_sdk
    EXPORT split-sdk-targets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
# The fetched static dependencies go in a directory of their own so they cannot shadow a system copy.
if(NOT SPLIT_SDK_SHARED AND SPLIT_BUNDLED_TARGETS)
    install(TARGETS ${SPLIT_BUNDLED_TARGETS}
        EXPORT split-sdk-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}/split-sdk)
endif()

# A header whose implementation is not built is not installed.
set(SPLIT_HEADER_EXCLUDES "")
if(NOT SPLIT_CONFIGS)
    list(APPEND SPLIT_HEADER_EXCLUDES PATTERN configs.hpp EXCLUDE)
endif()

# The OpenFeature provider is the optional package component "openfeature" (split::openfeature).
# It can only be installed when Abseil is an installed package or installs itself.
set(SPLIT_INSTALL_OPENFEATURE FALSE)
option(SPLIT_REQUIRE_OPENFEATURE_INSTALL "Fail configuration unless the OpenFeature provider is built and installable" OFF)
if(SPLIT_OPENFEATURE)
    if(absl_FOUND OR ABSL_ENABLE_INSTALL)
        set(SPLIT_INSTALL_OPENFEATURE TRUE)
    else()
        message(STATUS "split: the OpenFeature provider is not installed: Abseil was fetched without install rules")
    endif()
endif()
if(SPLIT_REQUIRE_OPENFEATURE_INSTALL AND NOT SPLIT_INSTALL_OPENFEATURE)
    message(FATAL_ERROR "SPLIT_REQUIRE_OPENFEATURE_INSTALL is ON, but the OpenFeature provider cannot be installed. "
                        "Set SPLIT_OPENFEATURE=ON and provide an installed Abseil (find_package(absl CONFIG)).")
endif()
if(SPLIT_INSTALL_OPENFEATURE)
    set_target_properties(split_openfeature PROPERTIES EXPORT_NAME openfeature)
    set_target_properties(openfeature_cpp PROPERTIES EXPORT_NAME openfeature_cpp_sdk)
    target_include_directories(split_openfeature PUBLIC $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_include_directories(openfeature_cpp SYSTEM PUBLIC $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    install(TARGETS split_openfeature
        EXPORT split-sdk-openfeature-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(TARGETS openfeature_cpp
        EXPORT split-sdk-openfeature-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}/split-sdk)
    install(DIRECTORY ${openfeature_cpp_sdk_SOURCE_DIR}/openfeature/
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/openfeature
        FILES_MATCHING PATTERN "*.h")
    install(EXPORT split-sdk-openfeature-targets
        FILE split-sdk-openfeature-targets.cmake
        NAMESPACE split::
        DESTINATION ${SPLIT_PACKAGE_DIR})
    install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} ${SPLIT_HEADER_EXCLUDES})
    split_bundled_notice(openfeature-cpp-sdk 0.1.4 ${openfeature_cpp_sdk_SOURCE_DIR}/LICENSE)
    split_system_notice(Abseil "${absl_VERSION}, installed copy, linked by split::openfeature")
else()
    install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} PATTERN openfeature.hpp EXCLUDE
            ${SPLIT_HEADER_EXCLUDES})
endif()

# The SDK's approved licence is separate from its third-party notices.
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/split-sdk)

# Third-party notices, in share/doc/split-sdk/third-party. This is not the SDK's own licence.
set(SPLIT_NOTICE_DIR ${CMAKE_INSTALL_DATAROOTDIR}/doc/split-sdk/third-party)
get_property(SPLIT_NOTICE_NAMES GLOBAL PROPERTY SPLIT_NOTICE_NAMES)
get_property(_split_notice_lines GLOBAL PROPERTY SPLIT_NOTICE_LINES)
foreach(name IN LISTS SPLIT_NOTICE_NAMES)
    get_property(_split_files GLOBAL PROPERTY SPLIT_NOTICE_FILES_${name})
    foreach(file IN LISTS _split_files)
        if(NOT EXISTS ${file})
            message(FATAL_ERROR "split: licence file ${file} of ${name} not found")
        endif()
    endforeach()
    install(FILES ${_split_files} DESTINATION ${SPLIT_NOTICE_DIR}/${name})
endforeach()
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/THIRD-PARTY.txt
    "Third-party software in this build of the Harness FME C++ SDK.\n"
    "Bundled components ship their upstream licence files unchanged in the directory named after them.\n"
    "Components used from the system are listed only; their notices come with the copy you install.\n\n"
    "${_split_notice_lines}")
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/THIRD-PARTY.txt DESTINATION ${SPLIT_NOTICE_DIR})
install(EXPORT split-sdk-targets
    FILE split-sdk-targets.cmake
    NAMESPACE split::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/split-sdk)

configure_package_config_file(
    cmake/split-sdk-config.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/split-sdk-config.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/split-sdk)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/split-sdk-config-version.cmake
    VERSION ${SPLIT_COMMONS_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/split-sdk-config.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/split-sdk-config-version.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/split-sdk)

# Installs into SPLIT_PACKAGE_TEST_PREFIX and builds examples/offline against it with find_package.
set(SPLIT_PACKAGE_TEST_PREFIX "" CACHE PATH
    "Install prefix for the split_package test; empty leaves the test unregistered")
if(SPLIT_PACKAGE_TEST_PREFIX)
    string(REPLACE ";" "$<SEMICOLON>" _split_prefix_path "${CMAKE_PREFIX_PATH}")
    string(REPLACE ";" "," _split_notice_names "${SPLIT_NOTICE_NAMES}")
    add_test(NAME split_package COMMAND ${CMAKE_COMMAND}
        -DBUILD_DIR=${CMAKE_BINARY_DIR}
        -DPREFIX=${SPLIT_PACKAGE_TEST_PREFIX}
        -DSAMPLE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/examples/offline
        -DWORK_DIR=${CMAKE_BINARY_DIR}/package-test
        -DCONFIG=$<CONFIG>
        "-DGENERATOR=${CMAKE_GENERATOR}"
        -DOPENFEATURE=${SPLIT_INSTALL_OPENFEATURE}
        -DPROJECT_LICENSE=${CMAKE_INSTALL_DATAROOTDIR}/doc/split-sdk/LICENSE
        -DPROJECT_LICENSE_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/LICENSE
        "-DNOTICES=${_split_notice_names}"
        -DNOTICE_DIR=${SPLIT_NOTICE_DIR}
        "-DEXTRA_PREFIX_PATH=${_split_prefix_path}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/package-test.cmake)
endif()
