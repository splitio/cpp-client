add_subdirectory(api)
add_subdirectory(storage)

set(COMPONENTS_TEST_FILES
    ${COMPONENTS_API_TEST_FILES}
    ${COMPONENTS_STORAGE_TEST_FILES}
    PARENT_SCOPE)
