add_subdirectory(api)
add_subdirectory(storage)
add_subdirectory(synchronizer)

set(COMPONENTS_TEST_FILES
    ${COMPONENTS_API_TEST_FILES}
    ${COMPONENTS_STORAGE_TEST_FILES}
    ${COMPONENTS_SYNCHRONIZER_TEST_FILES}
    PARENT_SCOPE)
