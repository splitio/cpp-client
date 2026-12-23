# hiredis: the Redis consumer mode of the server-side product (not built without it). An installed copy is used when found; otherwise the pinned
# release is downloaded and built as a static library. hiredis_ssl (with OpenSSL) adds TLS.

option(SPLIT_REDIS "Build the Redis consumer mode (hiredis)" ON)
set(SPLIT_REDIS_TLS "AUTO" CACHE STRING "Redis TLS through hiredis_ssl and OpenSSL: ON, OFF or AUTO")
string(TOUPPER "${SPLIT_REDIS_TLS}" SPLIT_REDIS_TLS)
if(NOT SPLIT_REDIS_TLS MATCHES "^(ON|OFF|AUTO)$")
    message(FATAL_ERROR "SPLIT_REDIS_TLS must be ON, OFF or AUTO (case-insensitive)")
endif()

set(SPLIT_HIREDIS_TARGET "")
set(SPLIT_HIREDIS_SSL_TARGET "")
if(NOT SPLIT_REDIS OR NOT SPLIT_SERVER_SIDE)
    return()
endif()

set(_split_want_tls OFF)
if(SPLIT_REDIS_TLS STREQUAL "ON")
    find_package(OpenSSL REQUIRED)
    set(_split_want_tls ON)
elseif(SPLIT_REDIS_TLS STREQUAL "AUTO")
    find_package(OpenSSL QUIET)
    set(_split_want_tls ${OPENSSL_FOUND})
endif()

find_package(hiredis CONFIG QUIET)
if(TARGET hiredis::hiredis)
    set(SPLIT_HIREDIS_TARGET hiredis::hiredis)
    message(STATUS "split: hiredis ${hiredis_VERSION} (installed)")
    string(APPEND SPLIT_SERVER_PACKAGE_DEPENDENCIES "find_dependency(hiredis CONFIG)\n")
    split_system_notice(hiredis "${hiredis_VERSION}, installed copy")
    if(_split_want_tls)
        find_package(hiredis_ssl CONFIG QUIET)
        if(TARGET hiredis::hiredis_ssl)
            set(SPLIT_HIREDIS_SSL_TARGET hiredis::hiredis_ssl)
            string(APPEND SPLIT_SERVER_PACKAGE_DEPENDENCIES "find_dependency(hiredis_ssl CONFIG)\n")
        endif()
    endif()
else()
    find_path(SPLIT_HIREDIS_INCLUDE hiredis/hiredis.h)
    find_library(SPLIT_HIREDIS_LIBRARY hiredis)
    if(SPLIT_HIREDIS_INCLUDE AND SPLIT_HIREDIS_LIBRARY)
        add_library(split_hiredis UNKNOWN IMPORTED)
        set_target_properties(split_hiredis PROPERTIES
            IMPORTED_LOCATION "${SPLIT_HIREDIS_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${SPLIT_HIREDIS_INCLUDE}")
        set(SPLIT_HIREDIS_TARGET split_hiredis)
        message(STATUS "split: hiredis ${SPLIT_HIREDIS_LIBRARY} (installed)")
        split_system_notice(hiredis "installed copy")
        # The package config recreates the imported target from the same library file.
        string(APPEND SPLIT_SERVER_PACKAGE_DEPENDENCIES
            "if(NOT TARGET split_hiredis)\n"
            "    add_library(split_hiredis UNKNOWN IMPORTED)\n"
            "    set_target_properties(split_hiredis PROPERTIES IMPORTED_LOCATION \"${SPLIT_HIREDIS_LIBRARY}\")\n"
            "endif()\n")
        if(_split_want_tls)
            find_library(SPLIT_HIREDIS_SSL_LIBRARY hiredis_ssl)
            if(SPLIT_HIREDIS_SSL_LIBRARY)
                add_library(split_hiredis_ssl UNKNOWN IMPORTED)
                set_target_properties(split_hiredis_ssl PROPERTIES
                    IMPORTED_LOCATION "${SPLIT_HIREDIS_SSL_LIBRARY}"
                    INTERFACE_LINK_LIBRARIES "OpenSSL::SSL;OpenSSL::Crypto")
                set(SPLIT_HIREDIS_SSL_TARGET split_hiredis_ssl)
                string(APPEND SPLIT_SERVER_PACKAGE_DEPENDENCIES
                    "find_dependency(OpenSSL)\n"
                    "if(NOT TARGET split_hiredis_ssl)\n"
                    "    add_library(split_hiredis_ssl UNKNOWN IMPORTED)\n"
                    "    set_target_properties(split_hiredis_ssl PROPERTIES\n"
                    "        IMPORTED_LOCATION \"${SPLIT_HIREDIS_SSL_LIBRARY}\"\n"
                    "        INTERFACE_LINK_LIBRARIES \"OpenSSL::SSL;OpenSSL::Crypto\")\n"
                    "endif()\n")
            endif()
        endif()
    else()
        split_require_fetch(hiredis)
        enable_language(C)
        set(_split_shared ${BUILD_SHARED_LIBS})
        set(BUILD_SHARED_LIBS OFF)
        set(DISABLE_TESTS ON CACHE INTERNAL "")
        set(ENABLE_EXAMPLES OFF CACHE INTERNAL "")
        set(ENABLE_NUGET OFF CACHE INTERNAL "")
        set(ENABLE_SSL ${_split_want_tls} CACHE INTERNAL "")
        # Extracted into a directory named hiredis, so <hiredis/hiredis.h> resolves as it does
        # against an installed copy.
        FetchContent_Declare(hiredis
            URL https://github.com/redis/hiredis/archive/refs/tags/v1.5.0.tar.gz
            URL_HASH SHA256=eec7ef8641d221e144a58d5ef8d733c8c75c7fd487097a233aacb4fa33981cfb
            SOURCE_DIR ${CMAKE_BINARY_DIR}/_deps/hiredis-src/hiredis
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        # Do not generate hiredis's own install/export sets: hiredis_ssl links hiredis on Windows, and
        # exporting both through Split's server-side set otherwise conflicts with hiredis's sets.
        set(_split_previous_skip_install_rules ${CMAKE_SKIP_INSTALL_RULES})
        set(CMAKE_SKIP_INSTALL_RULES ON)
        FetchContent_MakeAvailable(hiredis)
        set(CMAKE_SKIP_INSTALL_RULES ${_split_previous_skip_install_rules})
        get_filename_component(_split_hiredis_name ${hiredis_SOURCE_DIR} NAME)
        if(NOT TARGET hiredis OR NOT _split_hiredis_name STREQUAL "hiredis")
            message(FATAL_ERROR "hiredis sources at ${hiredis_SOURCE_DIR} are not usable. With "
                                "FETCHCONTENT_SOURCE_DIR_HIREDIS, point at a directory named hiredis "
                                "that holds hiredis's CMakeLists.txt.")
        endif()
        get_filename_component(_split_hiredis_parent ${hiredis_SOURCE_DIR} DIRECTORY)
        split_skip_install(${hiredis_SOURCE_DIR})
        set(BUILD_SHARED_LIBS ${_split_shared})
        target_include_directories(hiredis INTERFACE $<BUILD_INTERFACE:${_split_hiredis_parent}>)
        set_target_properties(hiredis PROPERTIES POSITION_INDEPENDENT_CODE ON)
        set(SPLIT_HIREDIS_TARGET hiredis)
        list(APPEND SPLIT_BUNDLED_TARGETS hiredis)
        if(_split_want_tls AND TARGET hiredis_ssl)
            target_include_directories(hiredis_ssl INTERFACE $<BUILD_INTERFACE:${_split_hiredis_parent}>)
            set_target_properties(hiredis_ssl PROPERTIES POSITION_INDEPENDENT_CODE ON)
            target_link_libraries(hiredis_ssl INTERFACE OpenSSL::SSL OpenSSL::Crypto)
            set(SPLIT_HIREDIS_SSL_TARGET hiredis_ssl)
            list(APPEND SPLIT_BUNDLED_TARGETS hiredis_ssl)
            string(APPEND SPLIT_SERVER_PACKAGE_DEPENDENCIES "find_dependency(OpenSSL)\n")
        endif()
        message(STATUS "split: hiredis 1.5.0 (fetched)")
        split_bundled_notice(hiredis 1.5.0 ${hiredis_SOURCE_DIR}/COPYING)
    endif()
endif()

if(SPLIT_REDIS_TLS STREQUAL "ON" AND NOT SPLIT_HIREDIS_SSL_TARGET)
    message(FATAL_ERROR "SPLIT_REDIS_TLS is ON but hiredis_ssl was not found")
endif()
if(SPLIT_HIREDIS_SSL_TARGET)
    message(STATUS "split: Redis TLS enabled")
    split_system_notice(OpenSSL "${OPENSSL_VERSION}, system copy, linked for Redis TLS")
endif()
