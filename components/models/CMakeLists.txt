add_library(models OBJECT)

target_sources(models
    PRIVATE src/matchers.cpp
    PRIVATE src/partition.cpp
    PRIVATE src/condition.cpp
    PRIVATE src/split.cpp)

target_include_directories(models
    PUBLIC include/)

target_link_libraries(models
    PUBLIC coreutil)
