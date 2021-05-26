add_library(sse OBJECT
    src/sse.cpp
    src/parser.cpp
    src/callbacks.cpp)

target_include_directories(sse
    PUBLIC include)

target_link_libraries(sse
    PUBLIC coreutil  # expected in the interface
    PUBLIC logging   # accepts a logging in constructor
    PRIVATE backports)
