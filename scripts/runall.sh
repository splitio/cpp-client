#!/usr/bin/env bash

CURRENT_DIR=${PWD##*/}

if [ "$CURRENT_DIR" != "build" ]; then
    echo "this script must be run fron project/build folder"
    exit 1
fi

cmake \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
    -DCMAKE_BUILD_TYPE=Debug \
    -DBUILD_TESTING=ON \
    -DSPLITIO_BUILD_TESTING=ON \
    -DSPLITIO_STATIC_ANALYSIS=ON \
    -DSPLITIO_LOG_LEVEL=SPLITIO_LOG_LEVEL_TRACE \
    ..
#    -DCMAKE_CXX_CLANG_TIDY="$(which clang-tidy)" \
#    -DCMAKE_CXX_CPPCHECK="$(which cppcheck);--error-exitcode=1;--suppress=internalAstError" \

if [ $? -ne 0 ]; then
    echo "Cmake build generation failed. exiting."
    exit 1
fi

cmake --build .
if [ $? -ne 0 ]; then
    echo "Make building failed. exiting."
    exit 1
fi

#ARGS="-VV" ctest
