add_library(coreutil OBJECT)

target_sources(coreutil
    PRIVATE src/threadpool.cpp)

find_package(Threads REQUIRED)
target_link_libraries(coreutil
    PUBLIC Threads::Threads
    PUBLIC backports)

target_include_directories(coreutil PUBLIC include/)


