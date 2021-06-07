add_library(pluggable_storage INTERFACE)

target_include_directories(pluggable_storage
    INTERFACE include/)

target_link_libraries(pluggable_storage
    INTERFACE models
    INTERFACE coreutil
    INTERFACE backports
    INTERFACE serialization
    INTERFACE api)
