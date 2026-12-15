# Finds the shared conformance suite (the cases/ and vectors/ directories, about 18 MB, from
# rust-client/conformance) and sets SPLIT_CONFORMANCE_FOUND. The suite is not copied into this
# repository: it is owned by rust-client and carries no licence of its own, so it is located, not
# vendored.
#
# Where it looks, first match wins:
#   1. -DSPLIT_CONFORMANCE_DIR=<dir>, or the environment variable of the same name;
#   2. <source>/conformance-suite       (a checkout or symlink kept next to the code, git-ignored);
#   3. <source>/../rust-client/conformance and the same beside each of the next three parent
#      directories;
#   4. <parent>/*/rust-client/conformance for the same parent directories. This is how a git worktree
#      (../cpp-client-wt/<name>) or a workspace with one directory per project finds the suite.
# An explicit path that does not hold the suite is an error to report, not a reason to search on.
# Nothing found: the configure step says so, in a WARNING, and the conformance test is not registered.
# SPLIT_REQUIRE_CONFORMANCE=ON turns that into a failure.

set(SPLIT_CONFORMANCE_DIR "" CACHE PATH
    "The shared conformance suite (cases/ and vectors/). Empty: look in the usual places (cmake/conformance.cmake)")

function(split_find_conformance_suite)
    set(_explicit "${SPLIT_CONFORMANCE_DIR}")
    # Earlier versions cached ../rust-client/conformance as the default. Treat that value as unset,
    # so an existing build directory also searches.
    get_filename_component(_old_default "${CMAKE_CURRENT_SOURCE_DIR}/../rust-client/conformance" ABSOLUTE)
    if(_explicit STREQUAL "${_old_default}" AND NOT IS_DIRECTORY "${_explicit}/cases")
        set(_explicit "")
    endif()
    if(NOT _explicit AND DEFINED ENV{SPLIT_CONFORMANCE_DIR})
        set(_explicit "$ENV{SPLIT_CONFORMANCE_DIR}")
    endif()

    set(_found "")
    set(_how "")
    if(_explicit)
        if(IS_DIRECTORY "${_explicit}/cases")
            set(_found "${_explicit}")
            set(_how "SPLIT_CONFORMANCE_DIR")
        endif()
    else()
        set(_candidates "${CMAKE_CURRENT_SOURCE_DIR}/conformance-suite")
        set(_dir "${CMAKE_CURRENT_SOURCE_DIR}")
        set(_parents "")
        foreach(_level RANGE 1 4)
            get_filename_component(_dir "${_dir}" DIRECTORY)
            list(APPEND _parents "${_dir}")
            list(APPEND _candidates "${_dir}/rust-client/conformance")
        endforeach()
        foreach(_parent IN LISTS _parents)
            file(GLOB _siblings LIST_DIRECTORIES true "${_parent}/*/rust-client/conformance")
            list(SORT _siblings)
            list(APPEND _candidates ${_siblings})
        endforeach()
        foreach(_candidate IN LISTS _candidates)
            if(IS_DIRECTORY "${_candidate}/cases")
                set(_found "${_candidate}")
                set(_how "found by search")
                break()
            endif()
        endforeach()
    endif()

    if(_found)
        message(STATUS "split: conformance suite at ${_found} (${_how})")
    else()
        if(_explicit)
            set(_where "SPLIT_CONFORMANCE_DIR=${_explicit} has no cases/ directory")
        else()
            set(_where "no conformance suite found next to this checkout or in a parent directory")
        endif()
        string(CONCAT _help "To enable the ~310k-case suite, check out rust-client and pass "
                            "-DSPLIT_CONFORMANCE_DIR=<path to rust-client/conformance> (or set that environment "
                            "variable, or link it at ${CMAKE_CURRENT_SOURCE_DIR}/conformance-suite).")
        if(SPLIT_REQUIRE_CONFORMANCE)
            message(FATAL_ERROR "split: ${_where}. ${_help}")
        endif()
        message(WARNING "split: ${_where}. The conformance test is SKIPPED, so evaluation, impressions, "
                        "localhost and SSE behaviour are not checked against the shared cases. ${_help}")
    endif()
    set(SPLIT_CONFORMANCE_FOUND "${_found}" PARENT_SCOPE)
endfunction()
