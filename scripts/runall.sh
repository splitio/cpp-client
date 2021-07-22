#!/usr/bin/env bash

# Check where we're runnign this script from
function validate_out_of_source() {
    SOURCE_FOLDER=$(git rev-parse --show-toplevel)
    if [ ! $? -eq 0 ]; then
        echo "git rev-parse failed. cannot determine repo folder."
        exit 1
    fi

    if [ ${SOURCE_FOLDER} -eq $PWD ]; then
        echo "this script must be run fron project/build folder"
        exit 1
    fi
}

function fetch_config_file() {
    CFG_FILE=$1
    if [ -z "$CFG_FILE" ]; then
        echo "no conf supplied. exiting"
        exit 2
    fi
    if [ ! -f "$CFG_FILE" ]; then
        echo "error locating file $CFG_FILE. Aborting"
    fi
    source "$CFG_FILE"
    if [ $? -ne 0 ]; then
        echo "sourcing config file failed. Aborting"
        exit 2
    fi
}

function generate_cmake_args() {
    CMAKE_COMMAND_LINE=""
    if [ ! -z ${BUILD_TYPE+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DCMAKE_BUILD_TYPE=${BUILD_TYPE}"
    fi

    if [ ! -z ${EXPORT_COMPILE_COMMANDS+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DCMAKE_EXPORT_COMPILE_COMMANDS=${EXPORT_COMPILE_COMMANDS}"
    fi

    if [ ! -z ${LOG_LEVEL+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DSPLITIO_LOG_LEVEL=${LOG_LEVEL}"
    fi

    if [ ! -z ${STATIC_ANALYSIS+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DSPLITIO_STATIC_ANALYSIS=${STATIC_ANALYSIS}"
    fi

    if [ ! -z ${ADDRESS_SANITIZER+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DSPLITIO_ADDRESS_SANITIZER=${ADDRESS_SANITIZER}"
    fi

    if [ ! -z ${LEAK_SANITIZER+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DSPLITIO_LEAK_SANITIZER=${LEAK_SANITIZER}"
    fi

    if [ ! -z ${MEMORY_SANITIZER+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DSPLITIO_MEMORY_SANITIZER=${MEMORY_SANITIZER}"
    fi

    if [ ! -z ${THREAD_SANITIZER+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DSPLITIO_THREAD_SANITIZER=${THREAD_SANITIZER}"
    fi

    if [ ! -z ${UB_SANITIZER+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DSPLITIO_UB_SANITIZER=${UB_SANITIZER}"
    fi

    if [ ! -z ${TESTING+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DSPLITIO_BUILD_TESTING=${TESTING} -DBUILD_TESTING=${TESTING}"
    fi

    if [ ! -z ${TESTING_STATIC_ANALYSYS+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DSPLITIO_TESTING_STATIC_ANALYSIS=${TESTING_STATIC_ANALYSYS}"
    fi

    if [ ! -z ${DOXYGEN+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DSPLITIO_ENABLE_DOXYGEN=${DOXYGEN}"
    fi

    if [ ! -z ${BUILD_EXAMPLES+x} ]; then
        CMAKE_COMMAND_LINE="${CMAKE_COMMAND_LINE} -DSPLITIO_BUILD_EXAMPLES=${BUILD_EXAMPLES}"
    fi

}

fetch_config_file $1
generate_cmake_args
cmake ${CMAKE_COMMAND_LINE} ..
if [ $? -ne 0 ]; then
    echo "Cmake build generation failed. exiting."
    exit 3
fi

cmake --build .
if [ $? -ne 0 ]; then
    echo "Make building failed. exiting."
    exit 4
fi
