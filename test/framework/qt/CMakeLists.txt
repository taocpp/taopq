cmake_minimum_required(VERSION 3.25)
project(taopq_qt_reuse LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(Qt6 6.1 REQUIRED COMPONENTS Core)

set(example_dir "${CMAKE_CURRENT_SOURCE_DIR}/../../../integration/qt")
add_executable(qt_reuse reuse.cpp "${example_dir}/query.cpp" "${example_dir}/query.hpp")
set_target_properties(qt_reuse PROPERTIES AUTOMOC ON)
target_include_directories(qt_reuse PRIVATE "${example_dir}" ../..)
target_link_libraries(qt_reuse PRIVATE taocpp::taopq Qt6::Core)
