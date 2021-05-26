find_package(Threads)

add_library(mpspp OBJECT
    src/event.cpp
    src/loop.cpp
    src/clocks.cpp
    src/selectw.cpp
    src/selfpipe.cpp
    src/fdtracker.cpp
    src/eventhandle.cpp
    src/tetracker.cpp
    "$<$<STREQUAL:${CMAKE_SYSTEM_NAME},Windows>:src/plat_win32.cpp>"
    "$<$<IN_LIST:${CMAKE_SYSTEM_NAME},Linux;Darwin>:src/plat_posix.cpp>")

target_include_directories (mpspp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(mpspp 
    PUBLIC coreutil # loop class uses a thread-safe queue
    PRIVATE backports
    PRIVATE Threads::Threads
    PUBLIC logging      # Used internally, accepted in the constructor interface
)
