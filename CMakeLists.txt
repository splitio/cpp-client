cmake_minimum_required(VERSION 3.16)

project(split-cpp-sdk
    VERSION 0.0.0
    DESCRIPTION "Harness FME C++ SDK"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(SPLIT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(SPLIT_SANITIZER "Sanitizer for the test build: address, undefined, thread, or empty" "")

add_library(split_sdk
    src/version.cpp)
add_library(split::sdk ALIAS split_sdk)

target_include_directories(split_sdk
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)

target_compile_features(split_sdk PUBLIC cxx_std_17)

if(MSVC)
    target_compile_options(split_sdk PRIVATE /W4)
    if(SPLIT_WARNINGS_AS_ERRORS)
        target_compile_options(split_sdk PRIVATE /WX)
    endif()
else()
    target_compile_options(split_sdk PRIVATE -Wall -Wextra -Wpedantic)
    if(SPLIT_WARNINGS_AS_ERRORS)
        target_compile_options(split_sdk PRIVATE -Werror)
    endif()
endif()

add_executable(split_tests tests/version_test.cpp)
target_link_libraries(split_tests PRIVATE split_sdk)
if(NOT MSVC)
    target_compile_options(split_tests PRIVATE -Wall -Wextra -Wpedantic)
    if(SPLIT_WARNINGS_AS_ERRORS)
        target_compile_options(split_tests PRIVATE -Werror)
    endif()
endif()

if(SPLIT_SANITIZER)
    if(MSVC)
        message(FATAL_ERROR "SPLIT_SANITIZER is not supported with MSVC")
    endif()
    if(SPLIT_SANITIZER STREQUAL "address")
        set(SPLIT_SANITIZER_FLAGS "-fsanitize=address,undefined" "-fno-omit-frame-pointer")
    elseif(SPLIT_SANITIZER STREQUAL "undefined")
        set(SPLIT_SANITIZER_FLAGS "-fsanitize=undefined" "-fno-omit-frame-pointer")
    elseif(SPLIT_SANITIZER STREQUAL "thread")
        set(SPLIT_SANITIZER_FLAGS "-fsanitize=thread" "-fno-omit-frame-pointer")
    else()
        message(FATAL_ERROR "Unknown SPLIT_SANITIZER '${SPLIT_SANITIZER}'. Use address, undefined, or thread.")
    endif()
    target_compile_options(split_sdk PRIVATE ${SPLIT_SANITIZER_FLAGS})
    target_link_options(split_sdk PUBLIC ${SPLIT_SANITIZER_FLAGS})
    target_compile_options(split_tests PRIVATE ${SPLIT_SANITIZER_FLAGS})
    target_link_options(split_tests PRIVATE ${SPLIT_SANITIZER_FLAGS})
endif()

enable_testing()
add_test(NAME split_tests COMMAND split_tests)
# Apple's ASan rejects detect_leaks and aborts before main. Linux keeps the
# default, so the Linux CI run is the leak check.
if(APPLE AND SPLIT_SANITIZER STREQUAL "address")
    set_tests_properties(split_tests PROPERTIES ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0")
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

install(TARGETS split_sdk
    EXPORT split-sdk-targets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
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
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/split-sdk-config.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/split-sdk-config-version.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/split-sdk)
