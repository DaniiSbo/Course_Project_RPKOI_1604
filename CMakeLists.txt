cmake_minimum_required(VERSION 3.10)
project(KP C)

set(CMAKE_C_STANDARD 99)

add_executable(KP main.c)
if(UNIX AND NOT APPLE)
	target_link_libraries(KP m)
endif()
