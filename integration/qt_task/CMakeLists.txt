cmake_minimum_required(VERSION 3.25)
project(taopq_qt_task LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(Qt6 6.1 REQUIRED COMPONENTS Core)

add_executable(qt_task main.cpp request.cpp request.hpp)
set_target_properties(qt_task PROPERTIES AUTOMOC ON)
target_link_libraries(qt_task PRIVATE taocpp::taopq Qt6::Core)
