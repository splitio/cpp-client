add_library(synchronizer INTERFACE)

target_include_directories(api
    INTERFACE include/)    

target_link_libraries(synchronizer
    INTERFACE coreutil # expected
    INTERFACE api
    INTERFACE logging
)
