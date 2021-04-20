option(SPLITIO_ENABLE_COVERAGE "Enable coverage reporting for gcc/clang" FALSE)

function(enable_coverage target)
    if(SPLITIO_ENABLE_COVERAGE)
        target_compile_options(${PROJECT_NAME} INTERFACE --coverage -O0 -g)
        target_link_libraries(${PROJECT_NAME} INTERFACE --coverage)
    endif()
endfunction()
