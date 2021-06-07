add_library(storage OBJECT)

target_include_directories(storage
    PUBLIC include/)

target_sources(storage
    PRIVATE src/inmemory/split.cpp)

target_link_libraries(storage
    PUBLIC models
    PUBLIC coreutil)
