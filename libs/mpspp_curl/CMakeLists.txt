find_package(CURL REQUIRED)

add_library(mpspp_curl OBJECT
    src/handles.cpp
    src/reqctx.cpp
    src/session.cpp
    src/headers.cpp
    src/static.cpp
    src/errormap.cpp)

target_include_directories(mpspp_curl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(mpspp_curl
    PRIVATE backports
    PUBLIC coreutil         # returns of Expected<> type
    PUBLIC http             # use of http::Request, etc in interfaces
    PUBLIC sse              # use of sse::Event in interfaces
    PUBLIC mpspp            # accepts a loop pointer in the constructor
    PUBLIC logging          # accepts a logger in the constructor
    PUBLIC CURL::libcurl    # TODO(mredolatti): MAKE THIS PRIVATE!
)
