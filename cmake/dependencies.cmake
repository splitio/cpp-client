# Third-party dependencies. An installed copy (vcpkg, Conan, system) is used when CMake can find
# one; otherwise a pinned release is downloaded and checked against its SHA-256.

include(FetchContent)

option(SPLIT_FETCH_DEPENDENCIES "Download pinned dependencies when no installed copy is found" ON)

# A static library passes its private dependencies on to whatever links it. Installed copies are
# found again by the package config (SPLIT_PACKAGE_DEPENDENCIES for split-commons,
# SPLIT_SERVER_PACKAGE_DEPENDENCIES for split-server-side); fetched static libraries are installed with
# the package (SPLIT_BUNDLED_TARGETS) and their own install rules are skipped.
set(SPLIT_PACKAGE_DEPENDENCIES "")
set(SPLIT_SERVER_PACKAGE_DEPENDENCIES "")
set(SPLIT_BUNDLED_TARGETS "")

function(split_skip_install source_dir)
    set_property(DIRECTORY ${source_dir} PROPERTY EXCLUDE_FROM_ALL ON)
endfunction()

# Third-party notices for the package. A fetched dependency that ends up in the installed library
# (compiled in, linked into the shared library, or installed next to the static one) ships its
# upstream licence files unchanged; a dependency used from the system is only listed.
set_property(GLOBAL PROPERTY SPLIT_NOTICE_NAMES "")
set_property(GLOBAL PROPERTY SPLIT_NOTICE_LINES "")

function(split_bundled_notice name version)
    set_property(GLOBAL APPEND PROPERTY SPLIT_NOTICE_NAMES ${name})
    set_property(GLOBAL PROPERTY SPLIT_NOTICE_FILES_${name} ${ARGN})
    set_property(GLOBAL APPEND_STRING PROPERTY SPLIT_NOTICE_LINES
        "${name} ${version}: bundled; upstream licence files in ${name}/\n")
endfunction()

function(split_system_notice name detail)
    set_property(GLOBAL APPEND_STRING PROPERTY SPLIT_NOTICE_LINES
        "${name}: ${detail}; its notice is not included here, take it from the copy you install\n")
endfunction()

function(split_require_fetch name)
    if(NOT SPLIT_FETCH_DEPENDENCIES)
        message(FATAL_ERROR "${name} was not found and SPLIT_FETCH_DEPENDENCIES is OFF. "
                            "Install it or set CMAKE_PREFIX_PATH.")
    endif()
endfunction()

# nlohmann/json: flag definitions, segment payloads and the conformance cases.
find_package(nlohmann_json 3.11 CONFIG QUIET)
if(nlohmann_json_FOUND)
    message(STATUS "split: nlohmann_json ${nlohmann_json_VERSION} (installed)")
    set(SPLIT_JSON_TARGET nlohmann_json::nlohmann_json)
    split_system_notice(nlohmann_json "${nlohmann_json_VERSION}, header-only, compiled into the library from an installed copy")
else()
    split_require_fetch(nlohmann_json)
    set(JSON_Install OFF CACHE INTERNAL "")
    set(JSON_BuildTests OFF CACHE INTERNAL "")
    FetchContent_Declare(nlohmann_json
        URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
        URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(nlohmann_json)
    message(STATUS "split: nlohmann_json 3.12.0 (fetched)")
    set(SPLIT_JSON_TARGET nlohmann_json::nlohmann_json)
    split_bundled_notice(nlohmann_json 3.12.0 ${nlohmann_json_SOURCE_DIR}/LICENSE.MIT)
endif()

# libcurl: every HTTP request. The system copy is used, so TLS follows the platform's
# libcurl build (OpenSSL on Linux, Secure Transport on macOS, Schannel on Windows).
find_package(CURL 7.68 REQUIRED)
message(STATUS "split: libcurl ${CURL_VERSION_STRING} (installed)")
split_system_notice(libcurl "${CURL_VERSION_STRING}, system copy, linked")

# zlib: gzip and zlib payloads of streaming notifications. The system copy is used.
find_package(ZLIB REQUIRED)
message(STATUS "split: zlib ${ZLIB_VERSION_STRING} (installed)")
split_system_notice(zlib "${ZLIB_VERSION_STRING}, system copy, linked")

find_package(Threads REQUIRED)

# PCRE2: MATCHES_STRING, with match and depth limits so a pattern cannot backtrack without bound.
find_package(PCRE2 CONFIG COMPONENTS 8BIT QUIET)
if(PCRE2_FOUND AND TARGET PCRE2::8BIT)
    message(STATUS "split: PCRE2 ${PCRE2_VERSION} (installed)")
    set(SPLIT_PCRE2_TARGET PCRE2::8BIT)
    string(APPEND SPLIT_PACKAGE_DEPENDENCIES "find_dependency(PCRE2 CONFIG COMPONENTS 8BIT)\n")
    split_system_notice(PCRE2 "${PCRE2_VERSION}, installed copy")
else()
    split_require_fetch(PCRE2)
    enable_language(C)
    set(PCRE2_BUILD_PCRE2_8 ON CACHE INTERNAL "")
    set(PCRE2_BUILD_PCRE2_16 OFF CACHE INTERNAL "")
    set(PCRE2_BUILD_PCRE2_32 OFF CACHE INTERNAL "")
    set(PCRE2_BUILD_PCRE2GREP OFF CACHE INTERNAL "")
    set(PCRE2_BUILD_TESTS OFF CACHE INTERNAL "")
    set(PCRE2_SUPPORT_JIT OFF CACHE INTERNAL "")
    set(PCRE2_STATIC_PIC ON CACHE INTERNAL "")
    set(BUILD_STATIC_LIBS ON CACHE INTERNAL "")
    set(PCRE2_SUPPORT_LIBBZ2 OFF CACHE INTERNAL "")
    set(PCRE2_SUPPORT_LIBZ OFF CACHE INTERNAL "")
    set(PCRE2_SUPPORT_LIBEDIT OFF CACHE INTERNAL "")
    set(PCRE2_SUPPORT_LIBREADLINE OFF CACHE INTERNAL "")
    FetchContent_Declare(pcre2
        URL https://github.com/PCRE2Project/pcre2/releases/download/pcre2-10.49/pcre2-10.49.tar.gz
        URL_HASH SHA256=929f0b20e62879252a15886b06c89f1edef61a363cbd5826fb041080a5e557ae
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(pcre2)
    split_skip_install(${pcre2_SOURCE_DIR})
    message(STATUS "split: PCRE2 10.49 (fetched)")
    set(SPLIT_PCRE2_TARGET pcre2-8-static)
    list(APPEND SPLIT_BUNDLED_TARGETS pcre2-8-static)
    split_bundled_notice(PCRE2 10.49 ${pcre2_SOURCE_DIR}/LICENCE.md ${pcre2_SOURCE_DIR}/COPYING)
endif()
