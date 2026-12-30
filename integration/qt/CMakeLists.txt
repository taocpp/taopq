cmake_minimum_required(VERSION 3.25)
project(taopq_qt LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(Qt6 6.1 REQUIRED COMPONENTS Core)

add_executable(qt_example main.cpp query.cpp query.hpp)
set_target_properties(qt_example PROPERTIES AUTOMOC ON)
target_link_libraries(qt_example PRIVATE taocpp::taopq Qt6::Core)
