# CMake generated Testfile for 
# Source directory: /Users/mayank/intent/workspaces/later-add/cpp-client
# Build directory: /Users/mayank/intent/workspaces/later-add/cpp-client/build-asan
# 
# This file includes the relevant testing commands required for 
# testing this directory and lists subdirectories to be tested as well.
add_test(split_tests "/Users/mayank/intent/workspaces/later-add/cpp-client/build-asan/split_tests")
set_tests_properties(split_tests PROPERTIES  ENVIRONMENT "ASAN_OPTIONS=detect_leaks=0" _BACKTRACE_TRIPLES "/Users/mayank/intent/workspaces/later-add/cpp-client/CMakeLists.txt;67;add_test;/Users/mayank/intent/workspaces/later-add/cpp-client/CMakeLists.txt;0;")
