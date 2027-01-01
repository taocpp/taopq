cmake_minimum_required(VERSION 3.25)
project(taopq_glib_task LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLIB REQUIRED IMPORTED_TARGET glib-2.0>=2.36)

add_executable(glib_task main.cpp)
target_link_libraries(glib_task PRIVATE taocpp::taopq PkgConfig::GLIB)
