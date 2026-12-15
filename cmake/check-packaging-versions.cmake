# Fails when a package-manager recipe disagrees with the library versions in versions/. Conan reads the
# files itself; a vcpkg manifest holds the version as text, so it has to be kept in step. Run with cmake -P and
# -DSOURCE_DIR=<repository root>.
if(NOT SOURCE_DIR)
    message(FATAL_ERROR "check-packaging-versions: SOURCE_DIR is not set")
endif()
set(_pairs "commons|split-commons" "server_side|split-server-side" "client_side|split-client-side")
foreach(pair IN LISTS _pairs)
    string(REPLACE "|" ";" parts "${pair}")
    list(GET parts 0 library)
    list(GET parts 1 port)
    file(STRINGS ${SOURCE_DIR}/versions/${library} expected LIMIT_COUNT 1)
    file(READ ${SOURCE_DIR}/packaging/vcpkg/ports/${port}/vcpkg.json manifest)
    string(JSON actual GET "${manifest}" version)
    if(NOT actual STREQUAL expected)
        message(SEND_ERROR "packaging/vcpkg/ports/${port}/vcpkg.json has version ${actual}, versions/${library} has ${expected}")
    endif()
endforeach()
