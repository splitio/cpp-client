# In-repo port: it builds the checkout it sits in (packaging/vcpkg/ports/<port> is four levels below the repo
# root). Use it as an overlay: vcpkg install split-server-side --overlay-ports=packaging/vcpkg/ports
# A port in a registry would fetch the release tag instead (vcpkg_from_github) and keep the rest.
set(SOURCE_PATH "${CMAKE_CURRENT_LIST_DIR}/../../../..")
get_filename_component(SOURCE_PATH "${SOURCE_PATH}" ABSOLUTE)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DSPLIT_BUILD_TESTS=OFF
        -DSPLIT_FETCH_DEPENDENCIES=OFF
        -DSPLIT_SERVER_SIDE=OFF
        -DSPLIT_CLIENT_SIDE=OFF
        -DSPLIT_OPENFEATURE=OFF
        -DSPLIT_WARNINGS_AS_ERRORS=OFF)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME split-commons CONFIG_PATH lib/cmake/split-commons)

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include" "${CURRENT_PACKAGES_DIR}/debug/share")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
