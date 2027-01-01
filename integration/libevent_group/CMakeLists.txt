cmake_minimum_required(VERSION 3.25)
project(taopq_libevent_group LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBEVENT REQUIRED IMPORTED_TARGET libevent_core>=2.1)

add_executable(libevent_group main.cpp)
target_link_libraries(libevent_group PRIVATE taocpp::taopq PkgConfig::LIBEVENT)
