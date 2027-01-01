cmake_minimum_required(VERSION 3.25)
project(taopq_qt_clean_tests LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(Qt6 6.1 REQUIRED COMPONENTS Core Network)

function(add_qt_test target driver example)
  # Let AUTOMOC scan the example. The test includes it through its driver
  # header, so compiling it separately would define main() twice.
  set(source "${CMAKE_CURRENT_SOURCE_DIR}/../../../integration/${example}/main.cpp")
  set_source_files_properties("${source}" PROPERTIES HEADER_FILE_ONLY TRUE)
  add_executable(${target} "${driver}" "${source}")
  set_target_properties(${target} PROPERTIES AUTOMOC ON)
  target_include_directories(${target} PRIVATE . ../..)
  target_link_libraries(${target} PRIVATE taocpp::taopq Qt6::Core)
endfunction()

add_qt_test(qt_clean_reuse ../qt/reuse.cpp qt_clean)
add_qt_test(qt_clean_failures failures.cpp qt_clean)
target_link_libraries(qt_clean_failures PRIVATE Qt6::Network)
add_qt_test(qt_task_clean_test ../qt_task/task.cpp qt_task_clean)
