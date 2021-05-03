add_subdirectory(extern)

add_library(serialization OBJECT
    src/json.cpp)

target_include_directories(serialization
    PUBLIC include)

target_link_libraries(serialization
    PUBLIC coreutil
    PRIVATE backports
    PUBLIC nlohmann_json::nlohmann_json # making it part of the interface voids having an opaque pointer
                                        # in an object library. It will end up private in the final library.
)
