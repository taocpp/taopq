cmake_minimum_required(VERSION 3.25)
project(taopq_libuv_task_test LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUV REQUIRED IMPORTED_TARGET libuv>=1.40)

add_executable(libuv_task_test ../task_driver.cpp)
target_include_directories(libuv_task_test PRIVATE . ../../../integration/libuv_task ../..)
target_link_libraries(libuv_task_test PRIVATE taocpp::taopq PkgConfig::LIBUV)
