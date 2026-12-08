# Installation. The library installs the way the Dart SDK publishes: three packages with their own
# versions, and an install component for each, so a product ships with only what it needs.
#
#   component / package     contents                                                       version file
#   commons / split-commons split::commons, the shared headers, licences and notices,       versions/commons
#                           the optional "openfeature" CMake component
#   server_side /           split::server_side, split/server_side.hpp, split/server_side/    versions/server_side
#     split-server-side     (find_dependency(split-commons))
#   client_side /           split::client_side, split/client_side.hpp, split/client_side/    versions/client_side
#     split-client-side     (find_dependency(split-commons))
#   openfeature             the OpenFeature provider and the OpenFeature C++ SDK            (with commons)
#
# Install commons and a product separately: `cmake --install build --component commons` and then
# `--component server_side`. tools/package-release.sh creates one release archive for each component.

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(${CMAKE_CURRENT_LIST_DIR}/package-compatibility.cmake)

set(SPLIT_PACKAGE_ROOT ${CMAKE_INSTALL_LIBDIR}/cmake)

# --- split-commons ------------------------------------------------------------------------------------------
# hiredis belongs to the server-side package; everything else fetched is needed by the commons.
set(SPLIT_COMMONS_BUNDLED ${SPLIT_BUNDLED_TARGETS})
set(SPLIT_SERVER_BUNDLED "")
foreach(_split_target IN ITEMS hiredis hiredis_ssl)
    if(_split_target IN_LIST SPLIT_COMMONS_BUNDLED)
        list(REMOVE_ITEM SPLIT_COMMONS_BUNDLED ${_split_target})
        list(APPEND SPLIT_SERVER_BUNDLED ${_split_target})
    endif()
endforeach()

install(TARGETS split_commons
    EXPORT split-commons-targets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT commons
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT commons
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT commons)
# The fetched static dependencies go in a directory of their own so they cannot shadow a system copy.
if(NOT SPLIT_SDK_SHARED AND SPLIT_COMMONS_BUNDLED)
    install(TARGETS ${SPLIT_COMMONS_BUNDLED}
        EXPORT split-commons-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}/split-sdk COMPONENT commons)
endif()

# The shared headers: everything under include/split except the products' and the OpenFeature provider's.
install(DIRECTORY include/split DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} COMPONENT commons
    PATTERN server_side* EXCLUDE
    PATTERN client_side* EXCLUDE
    PATTERN openfeature.hpp EXCLUDE)

# --- the products ---------------------------------------------------------------------------------------------

if(SPLIT_SERVER_SIDE)
    install(TARGETS split_server_side
        EXPORT split-server-side-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT server_side
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT server_side
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT server_side)
    if(NOT SPLIT_SDK_SHARED AND SPLIT_SERVER_BUNDLED)
        install(TARGETS ${SPLIT_SERVER_BUNDLED}
            EXPORT split-server-side-targets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}/split-sdk COMPONENT server_side)
    endif()
    install(FILES include/split/server_side.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/split COMPONENT server_side)
    install(DIRECTORY include/split/server_side DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/split
        COMPONENT server_side)
endif()

if(SPLIT_CLIENT_SIDE)
    install(TARGETS split_client_side
        EXPORT split-client-side-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT client_side
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT client_side
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT client_side)
    install(FILES include/split/client_side.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/split COMPONENT client_side)
    install(DIRECTORY include/split/client_side DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/split COMPONENT client_side)
endif()

# --- the OpenFeature provider -------------------------------------------------------------------------------
# The optional "openfeature" component of split-commons (split::openfeature). It can only be installed when
# Abseil is an installed package or installs itself.
set(SPLIT_INSTALL_OPENFEATURE FALSE)
option(SPLIT_REQUIRE_OPENFEATURE_INSTALL "Fail configuration unless the OpenFeature provider is built and installable" OFF)
if(SPLIT_OPENFEATURE)
    if(absl_FOUND OR ABSL_ENABLE_INSTALL)
        set(SPLIT_INSTALL_OPENFEATURE TRUE)
    else()
        message(STATUS "split: the OpenFeature provider is not installed: Abseil was fetched without install rules")
    endif()
endif()
if(SPLIT_REQUIRE_OPENFEATURE_INSTALL AND NOT SPLIT_INSTALL_OPENFEATURE)
    message(FATAL_ERROR "SPLIT_REQUIRE_OPENFEATURE_INSTALL is ON, but the OpenFeature provider cannot be installed. "
                        "Set SPLIT_OPENFEATURE=ON and provide an installed Abseil (find_package(absl CONFIG)).")
endif()
if(SPLIT_INSTALL_OPENFEATURE)
    set_target_properties(split_openfeature PROPERTIES EXPORT_NAME openfeature)
    set_target_properties(openfeature_cpp PROPERTIES EXPORT_NAME openfeature_cpp_sdk)
    target_include_directories(split_openfeature PUBLIC $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_include_directories(openfeature_cpp SYSTEM PUBLIC $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    install(TARGETS split_openfeature
        EXPORT split-commons-openfeature-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT openfeature
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT openfeature
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT openfeature)
    install(TARGETS openfeature_cpp
        EXPORT split-commons-openfeature-targets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}/split-sdk COMPONENT openfeature)
    install(DIRECTORY ${openfeature_cpp_sdk_SOURCE_DIR}/openfeature/
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/openfeature COMPONENT openfeature
        FILES_MATCHING PATTERN "*.h")
    install(FILES include/split/openfeature.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/split COMPONENT openfeature)
    install(EXPORT split-commons-openfeature-targets
        FILE split-commons-openfeature-targets.cmake
        NAMESPACE split::
        DESTINATION ${SPLIT_PACKAGE_ROOT}/split-commons
        COMPONENT openfeature)
    split_bundled_notice(openfeature-cpp-sdk 0.1.4 ${openfeature_cpp_sdk_SOURCE_DIR}/LICENSE)
    split_system_notice(Abseil "${absl_VERSION}, installed copy, linked by split::openfeature")
endif()

# --- licence and third-party notices (with every distributed component) ---------------------------------
# The SDK's approved licence is separate from its third-party notices. The standalone commons archive also
# carries its changelog. Product archives are independent distributions, so they need the same licence and
# notice metadata even though they do not contain the commons component.
set(SPLIT_NOTICE_COMPONENTS commons)
if(SPLIT_SERVER_SIDE)
    list(APPEND SPLIT_NOTICE_COMPONENTS server_side)
endif()
if(SPLIT_CLIENT_SIDE)
    list(APPEND SPLIT_NOTICE_COMPONENTS client_side)
endif()
foreach(component IN LISTS SPLIT_NOTICE_COMPONENTS)
    install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/split-sdk COMPONENT ${component})
endforeach()
install(FILES changelogs/commons.md DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/split-sdk/changelogs
    COMPONENT commons)

# Third-party notices, in share/doc/split-sdk/third-party. This is not the SDK's own licence.
set(SPLIT_NOTICE_DIR ${CMAKE_INSTALL_DATAROOTDIR}/doc/split-sdk/third-party)
get_property(SPLIT_NOTICE_NAMES GLOBAL PROPERTY SPLIT_NOTICE_NAMES)
get_property(_split_notice_lines GLOBAL PROPERTY SPLIT_NOTICE_LINES)
foreach(name IN LISTS SPLIT_NOTICE_NAMES)
    get_property(_split_files GLOBAL PROPERTY SPLIT_NOTICE_FILES_${name})
    foreach(file IN LISTS _split_files)
        if(NOT EXISTS ${file})
            message(FATAL_ERROR "split: licence file ${file} of ${name} not found")
        endif()
    endforeach()
    foreach(component IN LISTS SPLIT_NOTICE_COMPONENTS)
        install(FILES ${_split_files} DESTINATION ${SPLIT_NOTICE_DIR}/${name} COMPONENT ${component})
    endforeach()
endforeach()
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/THIRD-PARTY.txt
    "Third-party software in this build of the Harness FME C++ SDK.\n"
    "Bundled components ship their upstream licence files unchanged in the directory named after them.\n"
    "Components used from the system are listed only; their notices come with the copy you install.\n\n"
    "${_split_notice_lines}")
foreach(component IN LISTS SPLIT_NOTICE_COMPONENTS)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/THIRD-PARTY.txt DESTINATION ${SPLIT_NOTICE_DIR} COMPONENT ${component})
endforeach()

# --- the package configs ---------------------------------------------------------------------------------------
# One per library: cmake/<package>-config.cmake.in, versioned by the library's own version.
function(split_install_package package component version)
    split_package_version_compatibility(${version} _split_compatibility)
    set(_dir ${SPLIT_PACKAGE_ROOT}/${package})
    install(EXPORT ${package}-targets
        FILE ${package}-targets.cmake
        NAMESPACE split::
        DESTINATION ${_dir}
        COMPONENT ${component})
    configure_package_config_file(
        cmake/${package}-config.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/${package}-config.cmake
        INSTALL_DESTINATION ${_dir})
    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/${package}-config-version.cmake
        VERSION ${version}
        COMPATIBILITY ${_split_compatibility})
    install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/${package}-config.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/${package}-config-version.cmake
        DESTINATION ${_dir}
        COMPONENT ${component})
endfunction()

split_install_package(split-commons commons ${SPLIT_COMMONS_VERSION})
if(SPLIT_SERVER_SIDE)
    split_install_package(split-server-side server_side ${SPLIT_SERVER_SIDE_VERSION})
endif()
if(SPLIT_CLIENT_SIDE)
    split_install_package(split-client-side client_side ${SPLIT_CLIENT_SIDE_VERSION})
endif()
