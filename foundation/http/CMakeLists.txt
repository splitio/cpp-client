add_library(http OBJECT)

target_sources(http
    PRIVATE src/request.cpp
    PRIVATE src/response.cpp
    PRIVATE src/headers.cpp
    PRIVATE src/callback.cpp
    PRIVATE src/sse.cpp)

target_include_directories (http PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(http 
    PUBLIC coreutil  # Callbacks accept Expected types
    PUBLIC logging   # Constructors require logger
    PUBLIC backports # type traits
)
