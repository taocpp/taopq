cmake_minimum_required(VERSION 3.25)
project(taopq_qt_group LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(Qt6 6.1 REQUIRED COMPONENTS Core)

add_executable(qt_group main.cpp)
target_link_libraries(qt_group PRIVATE taocpp::taopq Qt6::Core)
