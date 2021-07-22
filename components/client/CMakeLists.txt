add_library(client OBJECT)

target_sources(client
    PRIVATE src/manager.cpp
    PRIVATE src/factory.cpp)

target_include_directories(client
    PUBLIC include/)    

target_link_libraries(client
    PUBLIC coreutil
    PUBLIC logging
    PUBLIC models
    PUBLIC storage
    PUBLIC synchronizer
)
