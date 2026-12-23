cmake_minimum_required(VERSION 3.20)
project(osca_lab_6_8 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
add_compile_options(-Wall -Wextra -Wpedantic)

find_package(PkgConfig REQUIRED)
pkg_check_modules(ZMQ REQUIRED IMPORTED_TARGET libzmq)
find_package(Threads REQUIRED)

add_library(common src/message.cpp src/transport.cpp)
target_include_directories(common PUBLIC include)
target_link_libraries(common PUBLIC PkgConfig::ZMQ)

add_executable(controller src/controller.cpp src/tree.cpp src/process.cpp src/command.cpp)
target_link_libraries(controller PRIVATE common Threads::Threads)

add_executable(worker src/worker.cpp)
target_link_libraries(worker PRIVATE common)
