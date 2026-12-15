# A shared SDK library keeps the static libraries it links (the bundled PCRE2 and hiredis, or an
# installed static copy) private: their symbols are not exported, so the SDK always calls its own
# copy, and an application's PCRE2 or hiredis is never bound to the SDK's. The public API keeps
# its default visibility. Static libraries are unchanged. PCRE2 is inside split_commons and hiredis
# inside split_server_side, so each library is isolated from the archives it links.

get_target_property(_split_commons_type split_commons TYPE)
if(NOT _split_commons_type STREQUAL "SHARED_LIBRARY")
    return()
endif()

# 0.x releases may change the ABI in a minor version, so the soname carries major.minor there. Each library has its
# own version and so its own soname (versions/).
foreach(_split_library IN ITEMS split_commons ${SPLIT_PRODUCT_TARGETS})
    string(REGEX REPLACE "^split_" "" _split_name ${_split_library})
    string(TOUPPER ${_split_name} _split_upper)
    set(_split_version ${SPLIT_${_split_upper}_VERSION})
    string(REGEX MATCH "^([0-9]+)\\.([0-9]+)" _split_unused ${_split_version})
    if(CMAKE_MATCH_1 EQUAL 0)
        set(_split_soversion ${CMAKE_MATCH_1}.${CMAKE_MATCH_2})
    else()
        set(_split_soversion ${CMAKE_MATCH_1})
    endif()
    set_target_properties(${_split_library} PROPERTIES VERSION ${_split_version} SOVERSION ${_split_soversion})
endforeach()

# The static archives a library links, which end up inside it.
function(split_isolated_archives out)
    set(found "")
    foreach(_split_dep IN LISTS ARGN)
        if(NOT _split_dep OR NOT TARGET ${_split_dep})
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
            list(APPEND found ${_split_dep})
        endif()
    endforeach()
    set(${out} ${found} PARENT_SCOPE)
endfunction()

if(NOT APPLE AND NOT UNIX)
    message(STATUS "split: shared-library dependency isolation is not applied on this platform")
    return()
endif()

set(SPLIT_ISOLATED_TARGETS "")
set(_split_isolated_pairs "")
foreach(_split_library IN ITEMS split_commons ${SPLIT_PRODUCT_TARGETS})
    if(_split_library STREQUAL "split_commons")
        split_isolated_archives(_split_archives ${SPLIT_PCRE2_TARGET})
    elseif(_split_library STREQUAL "split_server_side")
        split_isolated_archives(_split_archives ${SPLIT_HIREDIS_TARGET} ${SPLIT_HIREDIS_SSL_TARGET})
    else()
        set(_split_archives "")
    endif()
    if(NOT _split_archives)
        continue()
    endif()
    if(APPLE)
        # ld64 hides every global symbol of an archive loaded with -load_hidden.
        set(CMAKE_LINK_LIBRARY_USING_SPLIT_HIDDEN "LINKER:-load_hidden,<LIBRARY>")
        set(CMAKE_LINK_LIBRARY_USING_SPLIT_HIDDEN_SUPPORTED TRUE)
        foreach(_split_dep IN LISTS _split_archives)
            set_property(TARGET ${_split_library} PROPERTY LINK_LIBRARY_OVERRIDE_${_split_dep} SPLIT_HIDDEN)
        endforeach()
    else()
        # GNU ld, gold and lld make the symbols of every linked archive local to the library.
        target_link_options(${_split_library} PRIVATE "LINKER:--exclude-libs,ALL")
    endif()
    list(APPEND SPLIT_ISOLATED_TARGETS ${_split_archives})
    list(APPEND _split_isolated_pairs "${_split_library}")
    set(_split_archives_of_${_split_library} ${_split_archives})
endforeach()

if(NOT SPLIT_ISOLATED_TARGETS)
    return()
endif()
message(STATUS "split: shared libraries hide the symbols of ${SPLIT_ISOLATED_TARGETS}")

# split_shared_isolation_symbols_<library>: no symbol defined by an archive inside the library is
# exported, and the public API is.
foreach(_split_library IN LISTS _split_isolated_pairs)
    set(_split_archives "")
    foreach(_split_dep IN LISTS _split_archives_of_${_split_library})
        list(APPEND _split_archives "$<TARGET_FILE:${_split_dep}>")
    endforeach()
    string(REPLACE ";" "$<SEMICOLON>" _split_archives "${_split_archives}")
    add_test(NAME split_shared_isolation_symbols_${_split_library} COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:${_split_library}>
        "-DARCHIVES=${_split_archives}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/shared_isolation_symbols.cmake)
endforeach()

# split_shared_isolation_*: another PCRE2 and hiredis (a stand-in that counts its calls) is loaded
# in the same process. "preloaded" loads it before the SDK libraries, so the SDK must not bind to it;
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
