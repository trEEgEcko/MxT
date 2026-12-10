cmake_minimum_required(VERSION 3.16)
project(manxtt_port C)
set(CMAKE_C_STANDARD 11)

add_executable(manxtt_host src/main.c)

enable_testing()
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME tools COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/test_tools.py)
endif()
