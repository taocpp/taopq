cmake_minimum_required(VERSION 3.25)
project(taopq_glib_task_test LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLIB REQUIRED IMPORTED_TARGET glib-2.0>=2.36)

add_executable(glib_task_test ../task_driver.cpp)
target_include_directories(glib_task_test PRIVATE . ../../../integration/glib_task ../..)
target_link_libraries(glib_task_test PRIVATE taocpp::taopq PkgConfig::GLIB)
