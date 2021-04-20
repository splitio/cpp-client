add_library(coreutil OBJECT
    src/threadpool.cpp)

target_include_directories(coreutil PUBLIC include/)
