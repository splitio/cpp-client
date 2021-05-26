add_library(http OBJECT
    src/request.cpp
    src/response.cpp
    src/headers.cpp
    src/callback.cpp)

target_include_directories (http PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(http 
    PUBLIC coreutil # Callbacks accept Expected types
    PUBLIC backports # type traits
)
