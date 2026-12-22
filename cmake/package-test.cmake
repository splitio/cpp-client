cmake_policy(SET CMP0057 NEW)

# Installs the built SDK and consumes it with find_package alone, three ways: everything at once, each
# product with a separate commons install (matching the separate release archives), and separate prefixes.
# The other product must be absent. Run with cmake -P and -DBUILD_DIR, -DPREFIX, -DSAMPLE_DIR, -DWORK_DIR,
# and optionally -DCONFIG, -DGENERATOR, -DPRODUCTS=server_side,client_side and
# -DEXTRA_PREFIX_PATH (where the consumer finds additional dependencies).

foreach(var BUILD_DIR PREFIX SAMPLE_DIR WORK_DIR)
    if(NOT ${var})
        message(FATAL_ERROR "package-test: ${var} is not set")
    endif()
endforeach()
if(NOT CONFIG)
    set(CONFIG Release)
endif()
if(NOT PRODUCTS)
    set(PRODUCTS "server_side,client_side")
endif()
string(REPLACE "," ";" PRODUCTS "${PRODUCTS}")
function(split_run)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        string(REPLACE ";" " " command "${ARGN}")
        message(FATAL_ERROR "package-test: failed (${result}): ${command}")
    endif()
endfunction()

string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef run_id)
set(ROOT_PREFIX "${PREFIX}/split-package-${run_id}")
set(ROOT_WORK "${WORK_DIR}/split-package-${run_id}")
if(EXISTS "${ROOT_PREFIX}" OR EXISTS "${ROOT_WORK}")
    message(FATAL_ERROR "package-test: generated test directories already exist")
endif()
file(MAKE_DIRECTORY "${ROOT_PREFIX}" "${ROOT_WORK}")

get_filename_component(sample_parent "${SAMPLE_DIR}" DIRECTORY)
set(sample_server_side "${SAMPLE_DIR}")
set(sample_client_side "${sample_parent}/device")

function(split_expect prefix path)
    if(NOT EXISTS ${prefix}/${path})
        message(FATAL_ERROR "package-test: ${path} is not installed in ${prefix}")
    endif()
endfunction()

function(split_expect_absent prefix path)
    if(EXISTS ${prefix}/${path})
        message(FATAL_ERROR "package-test: ${path} is installed in ${prefix} but belongs to another product")
    endif()
endfunction()

# Installs the listed components (all of them when none is listed) into a fresh prefix.
function(split_install prefix)
    file(MAKE_DIRECTORY "${prefix}")
    if(NOT ARGN)
        split_run(${CMAKE_COMMAND} --install ${BUILD_DIR} --prefix ${prefix} --config ${CONFIG})
    endif()
    foreach(component IN LISTS ARGN)
        split_run(${CMAKE_COMMAND} --install ${BUILD_DIR} --prefix ${prefix} --config ${CONFIG}
            --component ${component})
    endforeach()
endfunction()

# Configures, builds (and for the offline sample runs) the sample of `product` against `prefix`.
function(split_consume prefix work product)
    set(generator_args "")
    if(GENERATOR)
        set(generator_args -G ${GENERATOR})
    endif()
    # Passed through the environment: a list does not survive as one command-line argument.
    set(prefix_path ${prefix} ${EXTRA_PREFIX_PATH})
    if(NOT CMAKE_HOST_WIN32)
        string(REPLACE ";" ":" prefix_path "${prefix_path}")
    endif()
    set(ENV{CMAKE_PREFIX_PATH} "${prefix_path}")
    split_run(${CMAKE_COMMAND} -S ${sample_${product}} -B ${work} ${generator_args}
        -DCMAKE_BUILD_TYPE=${CONFIG})
    split_run(${CMAKE_COMMAND} --build ${work} --config ${CONFIG})
    # The networked device sample is only compiled: it needs an approved client-side credential and writes
    # impressions. The offline server sample runs.
    if(product STREQUAL "server_side")
        split_run(${CMAKE_CTEST_COMMAND} --test-dir ${work} -C ${CONFIG} --output-on-failure)
    endif()
endfunction()

# 1. Everything installed at once: the layout, the licence, the notices, and a consumer of each product.
set(all_prefix "${ROOT_PREFIX}/all")
split_install(${all_prefix})
file(GLOB commons_config ${all_prefix}/lib*/cmake/split-commons/split-commons-config.cmake)
if(NOT commons_config)
    message(FATAL_ERROR "package-test: split-commons-config.cmake is not installed")
endif()
split_expect(${all_prefix} include/split/factory.hpp)
foreach(product IN LISTS PRODUCTS)
    string(REPLACE "_" "-" package "split-${product}")
    file(GLOB product_config ${all_prefix}/lib*/cmake/${package}/${package}-config.cmake)
    if(NOT product_config)
        message(FATAL_ERROR "package-test: ${package}-config.cmake is not installed")
    endif()
    split_expect(${all_prefix} include/split/${product}.hpp)
endforeach()
if(PROJECT_LICENSE)
    split_expect(${all_prefix} ${PROJECT_LICENSE})
    file(SHA256 "${all_prefix}/${PROJECT_LICENSE}" installed_license_hash)
    file(SHA256 "${PROJECT_LICENSE_SOURCE}" source_license_hash)
    if(NOT installed_license_hash STREQUAL source_license_hash)
        message(FATAL_ERROR "package-test: the installed project licence differs from LICENSE")
    endif()
endif()
# A non-empty licence directory for every bundled dependency (NOTICES, comma-separated) listed in THIRD-PARTY.txt.
if(NOTICE_DIR)
    split_expect(${all_prefix} ${NOTICE_DIR}/THIRD-PARTY.txt)
    file(READ ${all_prefix}/${NOTICE_DIR}/THIRD-PARTY.txt listing)
    string(REPLACE "," ";" notices "${NOTICES}")
    foreach(name IN LISTS notices)
        file(GLOB licence_files ${all_prefix}/${NOTICE_DIR}/${name}/*)
        if(NOT licence_files)
            message(FATAL_ERROR "package-test: no licence files installed for ${name}")
        endif()
        foreach(file IN LISTS licence_files)
            file(SIZE ${file} size)
            if(size EQUAL 0)
                message(FATAL_ERROR "package-test: ${file} is empty")
            endif()
        endforeach()
        if(NOT listing MATCHES "(^|\n)${name} [^\n]*bundled")
            message(FATAL_ERROR "package-test: THIRD-PARTY.txt does not list ${name} as bundled")
        endif()
    endforeach()
endif()
foreach(product IN LISTS PRODUCTS)
    split_consume(${all_prefix} ${ROOT_WORK}/all-${product} ${product})
endforeach()

# 2. Commons and one product, matching the separate commons and product release archives. The other
# product must be absent, and the product's sample builds against the two components.
set(components_extra "")
foreach(product IN LISTS PRODUCTS)
    set(prefix "${ROOT_PREFIX}/only-${product}")
    split_install(${prefix} commons ${product})
    split_expect(${prefix} include/split/${product}.hpp)
    foreach(other IN LISTS PRODUCTS)
        if(NOT other STREQUAL product)
            string(REPLACE "_" "-" other_package "split-${other}")
            split_expect_absent(${prefix} include/split/${other}.hpp)
            split_expect_absent(${prefix} include/split/${other})
            file(GLOB other_config ${prefix}/lib*/cmake/${other_package})
            if(other_config)
                message(FATAL_ERROR "package-test: ${other_package} is installed in the ${product} package")
            endif()
        endif()
    endforeach()
    split_consume(${prefix} ${ROOT_WORK}/only-${product} ${product})
endforeach()

# 3. Commons and each product in different prefixes. The product target must carry its own install-interface
# include directory instead of relying on the commons prefix for its public headers.
foreach(product IN LISTS PRODUCTS)
    set(commons_prefix "${ROOT_PREFIX}/separate-${product}-commons")
    set(product_prefix "${ROOT_PREFIX}/separate-${product}")
    split_install(${commons_prefix} commons ${components_extra})
    split_install(${product_prefix} ${product})
    split_consume("${commons_prefix};${product_prefix}" ${ROOT_WORK}/separate-${product} ${product})
endforeach()

# 4. Both products in separate archives, with commons discovered from the other product's prefix. Each product
# target must carry its own public include path rather than relying on whichever commons prefix CMake selects first.
if("server_side" IN_LIST PRODUCTS AND "client_side" IN_LIST PRODUCTS)
    split_consume("${ROOT_PREFIX}/only-client_side;${ROOT_PREFIX}/only-server_side"
        "${ROOT_WORK}/separate-prefixes-server" server_side)
    split_consume("${ROOT_PREFIX}/only-server_side;${ROOT_PREFIX}/only-client_side"
        "${ROOT_WORK}/separate-prefixes-client" client_side)
endif()

# These unique directories were created by this run; never erase the configured parent paths.
file(REMOVE_RECURSE "${ROOT_PREFIX}" "${ROOT_WORK}")
