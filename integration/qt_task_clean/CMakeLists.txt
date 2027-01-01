cmake_minimum_required(VERSION 3.25)
project(qt_task_clean LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(Qt6 6.1 REQUIRED COMPONENTS Core)

add_executable(qt_task_clean main.cpp)
set_target_properties(qt_task_clean PROPERTIES AUTOMOC ON)
target_link_libraries(qt_task_clean PRIVATE taocpp::taopq Qt6::Core)
