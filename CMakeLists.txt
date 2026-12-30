cmake_minimum_required(VERSION 3.25)

project(taopq
  VERSION 0.10.0
  LANGUAGES CXX
  DESCRIPTION "A lightweight C++ client library for accessing a PostgreSQL database"
  HOMEPAGE_URL "https://github.com/taocpp/taopq"
)

set(CMAKE_CXX_EXTENSIONS OFF)
option(TAOPQ_USE_EXPLICIT_TEXT_LENGTHS "Use undocumented libpq support for explicit text parameter lengths" OFF)
if(PROJECT_IS_TOP_LEVEL)
  option(TAOPQ_DEVELOPER_WARNINGS "Enable strict warnings on taoPQ targets" OFF)
  option(TAOPQ_BUILD_EXAMPLES "Build taoPQ examples" ON)
endif()
include(cmake/Warnings.cmake)

set(taopq_minimum_libpq_version 17)
block()
  include(cmake/taopqPostgreSQL.cmake)
  find_package(PostgreSQL ${taopq_minimum_libpq_version} REQUIRED)
endblock()

configure_file(cmake/config.hpp.in include/tao/pq/internal/config.hpp @ONLY)
configure_file(cmake/version.hpp.in include/tao/pq/internal/version.hpp @ONLY)

add_library(taopq STATIC
  src/lib/pq/cancel_attempt.cpp
  src/lib/pq/cancel_handle.cpp
  src/lib/pq/chrono.cpp
  src/lib/pq/connection.cpp
  src/lib/pq/connection_attempt.cpp
  src/lib/pq/connection_copy.cpp
  src/lib/pq/connection_io.cpp
  src/lib/pq/connection_notifications.cpp
  src/lib/pq/connection_pool.cpp
  src/lib/pq/exception.cpp
  src/lib/pq/field.cpp
  src/lib/pq/internal/copy_parser.cpp
  src/lib/pq/internal/demangle.cpp
  src/lib/pq/internal/poll.cpp
  src/lib/pq/internal/query_state.cpp
  src/lib/pq/internal/strtox.cpp
  src/lib/pq/large_object.cpp
  src/lib/pq/nonblocking_copy.cpp
  src/lib/pq/parameter_traits.cpp
  src/lib/pq/pipeline.cpp
  src/lib/pq/placeholder.cpp
  src/lib/pq/prepared_attempt.cpp
  src/lib/pq/query_attempt.cpp
  src/lib/pq/result.cpp
  src/lib/pq/result_traits.cpp
  src/lib/pq/result_traits_array.cpp
  src/lib/pq/row.cpp
  src/lib/pq/table_field.cpp
  src/lib/pq/table_reader.cpp
  src/lib/pq/table_row.cpp
  src/lib/pq/table_writer.cpp
  src/lib/pq/transaction.cpp
)
add_library(taocpp::taopq ALIAS taopq)

target_include_directories(taopq PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
)

target_compile_features(taopq PUBLIC cxx_std_23)
taopq_set_warnings(taopq)
target_link_libraries(taopq PUBLIC PostgreSQL::PostgreSQL)
if(WIN32)
  target_link_libraries(taopq PUBLIC ws2_32)
endif()

if(NOT PROJECT_IS_TOP_LEVEL)
  return()
endif()

option(TAOPQ_REPORT_VERSIONS "Report toolchain and dependency versions during the build" OFF)
if(TAOPQ_REPORT_VERSIONS)
  message(STATUS "CMake ${CMAKE_VERSION} (${CMAKE_GENERATOR})")
  message(STATUS "C++ compiler: ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} (${CMAKE_CXX_COMPILER})")
  add_executable(taopq_versions test/versions.cpp)
  target_compile_features(taopq_versions PRIVATE cxx_std_23)
  target_link_libraries(taopq_versions PRIVATE PostgreSQL::PostgreSQL)
  taopq_set_warnings(taopq_versions)
  add_custom_target(report_versions ALL COMMAND taopq_versions VERBATIM)
endif()

option(BUILD_TESTING "Build the tests" ON)
# Regenerate CTestTestfile.cmake even when tests have just been disabled.
enable_testing()
if(BUILD_TESTING)
  add_subdirectory(test)
endif()

if(TAOPQ_BUILD_EXAMPLES)
  add_subdirectory(example)
endif()

include(cmake/Install.cmake)
