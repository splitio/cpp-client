# Fails when EXECUTABLE defines or references a symbol whose (mangled) name contains one of PATTERNS.
# Used to check that a program linking one SDK product carries none of the other's code. Run with
# cmake -P, -DNM, -DEXECUTABLE and -DPATTERNS (a ;-separated list).
cmake_minimum_required(VERSION 3.24)

foreach(var NM EXECUTABLE PATTERNS)
    if(NOT ${var})
        message(FATAL_ERROR "absent-symbols: ${var} is not set")
    endif()
endforeach()

execute_process(COMMAND ${NM} ${EXECUTABLE} RESULT_VARIABLE result OUTPUT_VARIABLE listing ERROR_VARIABLE error)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "absent-symbols: ${NM} ${EXECUTABLE} failed: ${error}")
endif()
string(LENGTH "${listing}" listing_size)
if(listing_size LESS 1000)
    message(FATAL_ERROR "absent-symbols: nm listed almost nothing for ${EXECUTABLE}; the executable is stripped?")
endif()

set(found "")
foreach(pattern IN LISTS PATTERNS)
    string(REGEX MATCHALL "[^\n]*${pattern}[^\n]*" hits "${listing}")
    if(hits)
        list(GET hits 0 first)
        list(APPEND found "${pattern}: ${first}")
    endif()
endforeach()
if(found)
    string(REPLACE ";" "\n  " found "${found}")
    message(FATAL_ERROR "absent-symbols: ${EXECUTABLE} carries code of the other product:\n  ${found}")
endif()
message(STATUS "absent-symbols: ${EXECUTABLE} is clean")
