add_library(api OBJECT)

target_sources(api
    PRIVATE src/client.cpp
    PRIVATE src/dtos/split_changes.cpp)

target_include_directories(api
    PUBLIC include/)    

target_link_libraries(api
    PUBLIC storage
    PUBLIC http
    PUBLIC serialization
    PUBLIC mpspp_curl
    PUBLIC coreutil # expected
    PUBLIC models
    PUBLIC logging
)
