add_library(tasks INTERFACE)

target_include_directories(tasks 
    INTERFACE include/)

target_link_libraries(tasks
    INTERFACE mpspp
    INTERFACE storage
    INTERFACE synchronizer)
