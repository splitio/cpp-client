add_executable(example1)

target_sources(example1 PRIVATE ex01.cpp)

target_link_libraries(example1 
    PRIVATE client
    PRIVATE synchronizer
    PRIVATE models
    PRIVATE api
    PRIVATE mpspp
    PRIVATE mpspp_curl
    PRIVATE serialization
    PRIVATE http
    PRIVATE runtime
    PRIVATE logging
    PRIVATE storage)
