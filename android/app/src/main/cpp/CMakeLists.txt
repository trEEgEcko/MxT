cmake_minimum_required(VERSION 3.18)
project(mxt C)
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../../../../src)
add_library(mxt SHARED
    jni_bridge.c
    ${SRC}/host.c ${SRC}/x86.c ${SRC}/hle.c ${SRC}/com.c ${SRC}/pe_loader.c)
target_include_directories(mxt PRIVATE ${SRC})
target_compile_options(mxt PRIVATE -O2 -w)
target_link_libraries(mxt log m aaudio)
