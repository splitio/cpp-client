# In-repo port, see split-commons. This one installs only the client-side component; the commons come from the
# split-commons port at the same revision.
set(SOURCE_PATH "${CMAKE_CURRENT_LIST_DIR}/../../../..")
get_filename_component(SOURCE_PATH "${SOURCE_PATH}" ABSOLUTE)
include("${CMAKE_CURRENT_LIST_DIR}/../../split_install_component.cmake")

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DSPLIT_BUILD_TESTS=OFF
        -DSPLIT_FETCH_DEPENDENCIES=OFF
        -DSPLIT_SERVER_SIDE=OFF
        -DSPLIT_CLIENT_SIDE=ON
        -DSPLIT_OPENFEATURE=OFF
        -DSPLIT_WARNINGS_AS_ERRORS=OFF)
vcpkg_cmake_build()
split_install_component(client_side)
# The split-commons port owns the shared licence and notice paths; vcpkg_install_copyright below
# retains this product's licence without introducing a file-ownership conflict.
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/share/doc")
vcpkg_cmake_config_fixup(PACKAGE_NAME split-client-side CONFIG_PATH lib/cmake/split-client-side)

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include" "${CURRENT_PACKAGES_DIR}/debug/share")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
