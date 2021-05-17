add_library(api OBJECT)

target_sources(api
    PRIVATE src/splits.cpp)

target_link_libraries(api
    PRIVATE mpspp_curl)

target_include_directories(api
    PUBLIC include)
