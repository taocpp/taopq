cmake_minimum_required(VERSION 3.25)
project(taopq_consumer LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE taocpp::taopq)

enable_testing()
add_test(NAME installed_package COMMAND consumer)
