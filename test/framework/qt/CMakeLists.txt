cmake_minimum_required(VERSION 3.25)
project(taopq_qt_tests LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(Qt6 6.1 REQUIRED COMPONENTS Core Network)

set(example_dir ../../../integration/qt)
add_library(qt_query STATIC "${example_dir}/query.cpp" "${example_dir}/query.hpp")
set_target_properties(qt_query PROPERTIES AUTOMOC ON)
target_include_directories(qt_query PUBLIC "${example_dir}")
target_link_libraries(qt_query PUBLIC taocpp::taopq Qt6::Core)

foreach(test IN ITEMS reuse failures)
  add_executable(qt_${test} "${test}.cpp")
  target_include_directories(qt_${test} PRIVATE ../..)
  target_link_libraries(qt_${test} PRIVATE qt_query)
endforeach()
target_link_libraries(qt_failures PRIVATE Qt6::Network)
