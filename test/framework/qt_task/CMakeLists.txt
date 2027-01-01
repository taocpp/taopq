cmake_minimum_required(VERSION 3.25)
project(taopq_qt_task_test LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(Qt6 6.1 REQUIRED COMPONENTS Core)

set(example_dir ../../../integration/qt_task)
add_executable(qt_task_test task.cpp "${example_dir}/request.cpp" "${example_dir}/request.hpp")
set_target_properties(qt_task_test PROPERTIES AUTOMOC ON)
target_include_directories(qt_task_test PRIVATE "${example_dir}" ../..)
target_link_libraries(qt_task_test PRIVATE taocpp::taopq Qt6::Core)
