# The Dart SDK's shared evaluation fixtures (dart-client/packages/e2e/test/shared_data: three suites
# of split definitions, segments and expected treatments and impressions) run against the C++
# client-side SDK by tests/shared_fixture_test.cpp. They live in another repository, so the test is
# optional: it is registered as split_dart_fixtures only when SPLIT_DART_FIXTURES_DIR names that
# directory, and the same cases inside split_tests skip themselves when it does not.
#
#     cmake -S . -B build -DSPLIT_DART_FIXTURES_DIR=<dart-client>/packages/e2e/test/shared_data

function(split_register_dart_fixtures)
    set(_dir "${SPLIT_DART_FIXTURES_DIR}")
    if(NOT _dir AND DEFINED ENV{SPLIT_DART_FIXTURES_DIR})
        set(_dir "$ENV{SPLIT_DART_FIXTURES_DIR}")
    endif()
    if(NOT _dir)
        message(STATUS "split: Dart shared fixtures are skipped. To run them, pass "
                       "-DSPLIT_DART_FIXTURES_DIR=<dart-client>/packages/e2e/test/shared_data")
        return()
    endif()
    file(GLOB _suites LIST_DIRECTORIES false "${_dir}/*/test_cases.json")
    if(NOT _suites)
        message(WARNING "split: SPLIT_DART_FIXTURES_DIR=${_dir} has no <suite>/test_cases.json; "
                        "the Dart shared fixtures are skipped.")
        return()
    endif()
    list(LENGTH _suites _count)
    message(STATUS "split: Dart shared fixtures at ${_dir} (${_count} suites)")
    add_test(NAME split_dart_fixtures COMMAND split_tests shared_fixture_)
    set_tests_properties(split_dart_fixtures PROPERTIES
        ENVIRONMENT "SPLIT_DART_FIXTURES_DIR=${_dir};SPLIT_TEST_REQUIRE_FIXTURES=SPLIT_DART_FIXTURES_DIR")
    # The same cases with the Dart-only shapes rewritten into the wire format (see tests/shared_fixture_test.cpp), so
    # that the behaviour behind them is checked too.
    add_test(NAME split_dart_fixtures_wire_format COMMAND split_tests shared_fixture_)
    set_tests_properties(split_dart_fixtures_wire_format PROPERTIES ENVIRONMENT
        "SPLIT_DART_FIXTURES_DIR=${_dir};SPLIT_DART_FIXTURES_NORMALIZE=1;SPLIT_TEST_REQUIRE_FIXTURES=SPLIT_DART_FIXTURES_DIR")
endfunction()
