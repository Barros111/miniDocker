cmake_minimum_required(VERSION 3.28)
project(minidocker C)

set(CMAKE_C_STANDARD 23)

add_executable(minidocker main.c)
target_compile_options(minidocker PRIVATE -Wall -Wextra)
target_compile_definitions(minidocker PRIVATE _GNU_SOURCE)