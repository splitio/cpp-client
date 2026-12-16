# Compatibility mode of an installed package version, shared by the install rules and their test.
# Before 1.0.0 a minor bump may break the API or ABI (versions/README.md), so only the same minor is compatible;
# from 1.0.0 the same major is.
function(split_package_compatibility version out)
    if(version VERSION_LESS 1.0.0)
        set(${out} SameMinorVersion PARENT_SCOPE)
    else()
        set(${out} SameMajorVersion PARENT_SCOPE)
    endif()
endfunction()
