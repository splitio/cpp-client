# In-repo port: it builds the checkout it sits in (packaging/vcpkg/ports/<port> is four levels below the repo
# root). Use it as an overlay: vcpkg install split-server-side --overlay-ports=packaging/vcpkg/ports
# A port in a registry would fetch the release tag instead (vcpkg_from_github) and keep the rest.
set(SOURCE_PATH "${CMAKE_CURRENT_LIST_DIR}/../../../..")
get_filename_component(SOURCE_PATH "${SOURCE_PATH}" ABSOLUTE)

set(OPENFEATURE_OPTIONS -DSPLIT_OPENFEATURE=OFF)
if("openfeature" IN_LIST FEATURES)
    # The OpenFeature C++ SDK has no CMake build and no vcpkg port: the provider compiles its sources. Same
    # release as cmake/openfeature-source.cmake.
    vcpkg_download_distfile(OPENFEATURE_SDK_ARCHIVE
        URLS "https://github.com/open-feature/cpp-sdk/archive/refs/tags/v0.1.4.tar.gz"
        FILENAME "open-feature-cpp-sdk-0.1.4.tar.gz"
        SHA512 2cd5299a32098167a9358d15245a3a62bbb6bed1ae4a102d9f2d1232740d9332f4fee7ef524028e5a164b42330557079731cec8eec84be7507ef35f787880fc9)
    vcpkg_extract_source_archive(OPENFEATURE_SDK_SOURCE
        ARCHIVE "${OPENFEATURE_SDK_ARCHIVE}")
    set(OPENFEATURE_OPTIONS
        -DSPLIT_OPENFEATURE=ON
        # A missing Abseil fails the configuration instead of skipping the provider.
        -DSPLIT_REQUIRE_OPENFEATURE_INSTALL=ON
        "-DFETCHCONTENT_SOURCE_DIR_OPENFEATURE_CPP_SDK=${OPENFEATURE_SDK_SOURCE}")
endif()

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DSPLIT_BUILD_TESTS=OFF
        -DSPLIT_FETCH_DEPENDENCIES=OFF
        -DSPLIT_SERVER_SIDE=OFF
        -DSPLIT_CLIENT_SIDE=OFF
        ${OPENFEATURE_OPTIONS}
        -DSPLIT_WARNINGS_AS_ERRORS=OFF)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME split-commons CONFIG_PATH lib/cmake/split-commons)

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include" "${CURRENT_PACKAGES_DIR}/debug/share")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
