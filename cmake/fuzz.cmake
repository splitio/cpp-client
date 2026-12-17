# libFuzzer targets for everything that parses bytes from outside the process. No new dependency:
# libFuzzer ships with Clang. Not part of the default build or of CTest.
#
#   CC=clang CXX=clang++ cmake -S . -B build-fuzz -DSPLIT_FUZZ=ON -DSPLIT_SANITIZER=address \
#       -DSPLIT_BUILD_TESTS=OFF -DCMAKE_BUILD_TYPE=RelWithDebInfo
#   cmake --build build-fuzz
#   build-fuzz/fuzz_api_parsers -max_total_time=600 -timeout=10 tests/fuzz/corpus/api_parsers
#
# tools/fuzz.sh does this in a container and runs every target for a fixed time.
if(NOT SPLIT_FUZZ)
    return()
endif()

foreach(target IN ITEMS api_parsers push definitions matchers evaluator cache http)
    add_executable(fuzz_${target} tests/fuzz/fuzz_${target}.cpp)
    target_include_directories(fuzz_${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(fuzz_${target} PRIVATE split_sdk)
    split_configure_target(fuzz_${target})
    target_link_options(fuzz_${target} PRIVATE -fsanitize=fuzzer)
endforeach()
