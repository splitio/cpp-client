add_library(http OBJECT
    src/request.cpp
    src/response.cpp)

target_include_directories (http PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(http coreutil)
