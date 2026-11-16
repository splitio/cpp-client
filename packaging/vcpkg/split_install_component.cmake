# Shared by the product ports. The product's CMake build also builds the commons (they live in the same source
# tree), but the port installs only its own install component: the commons come from the split-commons port,
# which is why a product port depends on it. vcpkg_cmake_install would install every component.

function(split_install_component component)
    set(_builds "")
    if(NOT DEFINED VCPKG_BUILD_TYPE OR VCPKG_BUILD_TYPE STREQUAL "release")
        list(APPEND _builds "rel|${CURRENT_PACKAGES_DIR}")
    endif()
    if(NOT DEFINED VCPKG_BUILD_TYPE OR VCPKG_BUILD_TYPE STREQUAL "debug")
        list(APPEND _builds "dbg|${CURRENT_PACKAGES_DIR}/debug")
    endif()
    foreach(_build IN LISTS _builds)
        string(REPLACE "|" ";" _parts "${_build}")
        list(GET _parts 0 _suffix)
        list(GET _parts 1 _prefix)
        vcpkg_execute_required_process(
            COMMAND ${CMAKE_COMMAND} --install "${CURRENT_BUILDTREES_DIR}/${TARGET_TRIPLET}-${_suffix}"
                    --prefix "${_prefix}" --component ${component}
            WORKING_DIRECTORY "${CURRENT_BUILDTREES_DIR}"
            LOGNAME "install-${component}-${TARGET_TRIPLET}-${_suffix}")
    endforeach()
endfunction()
