# Verify the public find_package version check against the compatibility mode selected for each release.
if(NOT WORK_DIR)
    message(FATAL_ERROR "package-compatibility-test: WORK_DIR is not set")
endif()
include(CMakePackageConfigHelpers)
include(${CMAKE_CURRENT_LIST_DIR}/package-compatibility.cmake)
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

function(split_expect_find installed requested expected)
    string(REPLACE "." "_" case_name "${installed}-${requested}")
    set(package_dir "${WORK_DIR}/${case_name}")
    file(MAKE_DIRECTORY "${package_dir}")
    split_package_version_compatibility("${installed}" compatibility)
    write_basic_package_version_file(
        "${package_dir}/split-commons-config-version.cmake"
        VERSION "${installed}"
        COMPATIBILITY "${compatibility}")
    file(WRITE "${package_dir}/split-commons-config.cmake" "")
    unset(split-commons_DIR CACHE)
    find_package(split-commons "${requested}" CONFIG QUIET NO_DEFAULT_PATH PATHS "${package_dir}")
    if(expected AND NOT split-commons_FOUND)
        message(FATAL_ERROR "commons ${installed} rejected required minimum ${requested}")
    elseif(NOT expected AND split-commons_FOUND)
        message(FATAL_ERROR "commons ${installed} accepted incompatible minimum ${requested}")
    endif()
endfunction()

# Before 1.0, patches are compatible within one minor; older and newer minor releases are not.
split_expect_find("0.1.0" "0.1.0" ON)
split_expect_find("0.1.0" "0.0.9" OFF)
split_expect_find("0.1.0" "0.1.1" OFF)
split_expect_find("0.1.1" "0.1.0" ON)
split_expect_find("0.2.0" "0.1.0" OFF)
split_expect_find("0.1.0" "1.0.0" OFF)

# From 1.0, backward compatibility spans the major, but never an older minimum or a newer major.
split_expect_find("1.0.0" "1.0.0" ON)
split_expect_find("1.1.0" "1.0.0" ON)
split_expect_find("1.0.0" "1.1.0" OFF)
split_expect_find("1.0.0" "0.1.0" OFF)
split_expect_find("2.0.0" "1.0.0" OFF)

file(REMOVE_RECURSE "${WORK_DIR}")
