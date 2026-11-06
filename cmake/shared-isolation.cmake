# A shared split_sdk keeps the static libraries it links (the bundled PCRE2 and hiredis, or an
# installed static copy) private: their symbols are not exported, so the SDK always calls its own
# copy, and an application's PCRE2 or hiredis is never bound to the SDK's. The public API keeps
# its default visibility. A static split_sdk is unchanged.

get_target_property(_split_sdk_type split_sdk TYPE)
if(NOT _split_sdk_type STREQUAL "SHARED_LIBRARY")
    return()
endif()

# 0.x releases may change the ABI in a minor version, so the soname carries major.minor there.
if(PROJECT_VERSION_MAJOR EQUAL 0)
    set(SPLIT_SOVERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR})
else()
    set(SPLIT_SOVERSION ${PROJECT_VERSION_MAJOR})
endif()
set_target_properties(split_sdk PROPERTIES VERSION ${PROJECT_VERSION} SOVERSION ${SPLIT_SOVERSION})

# The static libraries split_sdk links, which end up inside it.
set(SPLIT_ISOLATED_TARGETS "")
foreach(_split_dep IN ITEMS ${SPLIT_PCRE2_TARGET} ${SPLIT_HIREDIS_TARGET} ${SPLIT_HIREDIS_SSL_TARGET})
    if(NOT TARGET ${_split_dep})
        continue()
    endif()
    get_target_property(_split_dep_type ${_split_dep} TYPE)
    if(_split_dep_type STREQUAL "UNKNOWN_LIBRARY")
        get_target_property(_split_dep_file ${_split_dep} IMPORTED_LOCATION)
        if(_split_dep_file MATCHES "\\.a$")
            set(_split_dep_type STATIC_LIBRARY)
        endif()
    endif()
    if(_split_dep_type STREQUAL "STATIC_LIBRARY")
        list(APPEND SPLIT_ISOLATED_TARGETS ${_split_dep})
    endif()
endforeach()

if(APPLE)
    # ld64 hides every global symbol of an archive loaded with -load_hidden.
    set(CMAKE_LINK_LIBRARY_USING_SPLIT_HIDDEN "LINKER:-load_hidden,<LIBRARY>")
    set(CMAKE_LINK_LIBRARY_USING_SPLIT_HIDDEN_SUPPORTED TRUE)
    foreach(_split_dep IN LISTS SPLIT_ISOLATED_TARGETS)
        set_property(TARGET split_sdk PROPERTY LINK_LIBRARY_OVERRIDE_${_split_dep} SPLIT_HIDDEN)
    endforeach()
elseif(UNIX)
    # GNU ld, gold and lld make the symbols of every linked archive local to the library.
    target_link_options(split_sdk PRIVATE "LINKER:--exclude-libs,ALL")
else()
    message(STATUS "split: shared-library dependency isolation is not applied on this platform")
    return()
endif()

if(SPLIT_ISOLATED_TARGETS)
    message(STATUS "split: shared split_sdk hides the symbols of ${SPLIT_ISOLATED_TARGETS}")
else()
    return()
endif()

# split_shared_isolation_symbols: no symbol defined by an isolated archive is exported, and the
# public API is.
set(_split_archives "")
foreach(_split_dep IN LISTS SPLIT_ISOLATED_TARGETS)
    list(APPEND _split_archives "$<TARGET_FILE:${_split_dep}>")
endforeach()
string(REPLACE ";" "$<SEMICOLON>" _split_archives "${_split_archives}")
add_test(NAME split_shared_isolation_symbols COMMAND ${CMAKE_COMMAND}
    -DNM=${CMAKE_NM}
    -DLIBRARY=$<TARGET_FILE:split_sdk>
    "-DARCHIVES=${_split_archives}"
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/shared_isolation_symbols.cmake)

# split_shared_isolation_*: another PCRE2 and hiredis (a stand-in that counts its calls) is loaded
# in the same process. "preloaded" loads it before split_sdk, so the SDK must not bind to it;
# "application" loads it after, so the application's own calls must still reach it.
add_library(split_isolation_other SHARED tests/shared_isolation_other.cpp)
split_configure_target(split_isolation_other)
set(_split_isolation_tests "")
foreach(_split_order IN ITEMS preloaded application)
    set(_split_exe split_shared_isolation_${_split_order})
    add_executable(${_split_exe} tests/shared_isolation_test.cpp)
    target_include_directories(${_split_exe} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    if(_split_order STREQUAL "preloaded")
        target_link_libraries(${_split_exe} PRIVATE split_isolation_other split_sdk)
        target_compile_definitions(${_split_exe} PRIVATE SPLIT_ISOLATION_PRELOADED)
    else()
        target_link_libraries(${_split_exe} PRIVATE split_sdk split_isolation_other)
    endif()
    if(SPLIT_PCRE2_TARGET IN_LIST SPLIT_ISOLATED_TARGETS)
        target_compile_definitions(${_split_exe} PRIVATE SPLIT_ISOLATION_PCRE2)
    endif()
    if(SPLIT_HIREDIS_TARGET AND SPLIT_HIREDIS_TARGET IN_LIST SPLIT_ISOLATED_TARGETS)
        target_compile_definitions(${_split_exe} PRIVATE SPLIT_ISOLATION_HIREDIS)
    endif()
    split_configure_target(${_split_exe})
    add_test(NAME ${_split_exe} COMMAND ${_split_exe})
    list(APPEND _split_isolation_tests ${_split_exe})
endforeach()
if(APPLE AND SPLIT_SANITIZER STREQUAL "address")
    # The same macOS ASan start-up workaround as the other tests (split_asan_dyld_shim).
    set_tests_properties(${_split_isolation_tests} PROPERTIES ENVIRONMENT
        "ASAN_OPTIONS=detect_leaks=0;DYLD_INSERT_LIBRARIES=$<TARGET_FILE:split_asan_dyld_shim>")
endif()
