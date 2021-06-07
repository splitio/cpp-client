add_subdirectory(backports)
add_subdirectory(coreutil)
add_subdirectory(http)
add_subdirectory(mpspp)
add_subdirectory(serialization)

set (FOUNDATION_TEST_FILES
    ${BACKPORTS_TEST_FILES}
    ${MPSPP_TEST_FILES}
    ${HTTP_TEST_FILES}
    ${COREUTIL_TEST_FILES}
    ${SERIALIZATION_TEST_FILES}
    PARENT_SCOPE)
