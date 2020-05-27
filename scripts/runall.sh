#!/usr/bin/env bash

CURRENT_DIR=${PWD##*/}

if [ "$CURRENT_DIR" != "build" ]; then
    echo "this script must be run fron project/build folder"
    exit 1
fi

cmake \
    -DBUILD_TESTING=ON \
    -DSPLITIO_BUILD_TESTING=ON \
    -DUSE_BOOST_PRIMITIVES=OFF \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
    -DCMAKE_CXX_CLANG_TIDY="$(which clang-tidy)" \
    -DCMAKE_CXX_CPPCHECK="$(which cppcheck);--error-exitcode=1" \
    ..

if [ $? -ne 0 ]; then
    echo "Cmake build generation failed. exiting."
    exit 1
fi

cmake --build .
if [ $? -ne 0 ]; then
    echo "Make building failed. exiting."
    exit 1
fi

ARGS="-VV" ctest
