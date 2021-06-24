add_library(runtime OBJECT)

target_include_directories(runtime
    PUBLIC include/)

target_sources(runtime
    PRIVATE src/runtime.cpp)

target_link_libraries(runtime
    PUBLIC logging
    PUBLIC mpspp
    PUBLIC api
    PUBLIC storage)
