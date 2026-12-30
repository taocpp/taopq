cmake_minimum_required(VERSION 3.25)
project(taopq_libevent_wait LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBEVENT REQUIRED IMPORTED_TARGET libevent_core>=2.1)

add_executable(libevent_wait wait.cpp)
target_include_directories(libevent_wait PRIVATE ../../../integration/libevent ../..)
target_link_libraries(libevent_wait PRIVATE taocpp::taopq PkgConfig::LIBEVENT)
