#!/usr/bin/env bash

CURRENT_DIR=${PWD##*/}

if [ "$CURRENT_DIR" != "build" ]; then
    echo "this script must be run fron project/build folder"
    exit 1
fi

cmake \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
    -DCMAKE_BUILD_TYPE=Debug \
    -DSPLITIO_LOG_LEVEL=SPLITIO_LOG_LEVEL_TRACE \
    -DSPLITIO_STATIC_ANALYSIS=ON \
    -DBUILD_TESTING=ON \
    -DSPLITIO_BUILD_TESTING=ON \
    -DSPLITIO_TESTING_STATIC_ANALYSIS=OFF \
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

#ARGS="-VV" ctest
