add_library(coreutil OBJECT)

target_sources(coreutil
    PRIVATE src/threadpool.cpp)

find_package(Threads REQUIRED)
target_link_libraries(coreutil Threads::Threads)

target_include_directories(coreutil PUBLIC include/)


