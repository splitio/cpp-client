# TODO: REMOVE INTERFACE AND SET THE APPRORIATE VISIBILITY!
 add_library(api INTERFACE)

# target_sources(api
#     PRIVATE src/splits.cpp
#     PRIVATE src/dtos/split.cpp)

target_include_directories(api
    INTERFACE include/)    

target_link_libraries(api
    INTERFACE mpspp_curl
    INTERFACE serialization
    INTERFACE coreutil # expected
    INTERFACE models
)
