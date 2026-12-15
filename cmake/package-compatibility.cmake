# A 0.x minor release may change the API or ABI; from 1.0.0 compatibility is preserved within the major.
function(split_package_version_compatibility version output)
    if(version MATCHES "^0\\.")
        set(${output} SameMinorVersion PARENT_SCOPE)
    else()
        set(${output} SameMajorVersion PARENT_SCOPE)
    endif()
endfunction()
