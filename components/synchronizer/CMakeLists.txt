add_library(synchronizer OBJECT)

target_include_directories(api
    PUBLIC include/)

target_sources(synchronizer
    PRIVATE src/synchronizer.cpp
    PRIVATE src/readiness.cpp
    PRIVATE src/splits.cpp)

target_link_libraries(synchronizer
    PUBLIC coreutil # expected
    PUBLIC backports
    PUBLIC api
    PUBLIC logging
    PUBLIC runtime)
