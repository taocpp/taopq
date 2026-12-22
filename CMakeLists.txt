cmake_minimum_required(VERSION 3.25)

project(taopq
  VERSION 0.9.0
  LANGUAGES CXX
  DESCRIPTION "A lightweight C++ client library for accessing a PostgreSQL database"
  HOMEPAGE_URL "https://github.com/taocpp/taopq"
)

set(CMAKE_CXX_EXTENSIONS OFF)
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

configure_file(cmake/version.hpp.in include/tao/pq/internal/version.hpp @ONLY)

add_library(taopq STATIC)
add_library(taocpp::taopq ALIAS taopq)

target_sources(taopq
  PRIVATE
  src/lib/pq/connection.cpp
  src/lib/pq/connection_pool.cpp
  src/lib/pq/exception.cpp
  src/lib/pq/field.cpp
  src/lib/pq/internal/demangle.cpp
  src/lib/pq/internal/poll.cpp
  src/lib/pq/internal/strtox.cpp
  src/lib/pq/large_object.cpp
  src/lib/pq/parameter_traits.cpp
  src/lib/pq/pipeline.cpp
  src/lib/pq/result.cpp
  src/lib/pq/result_traits.cpp
  src/lib/pq/result_traits_array.cpp
  src/lib/pq/row.cpp
  src/lib/pq/table_field.cpp
  src/lib/pq/table_reader.cpp
  src/lib/pq/table_row.cpp
  src/lib/pq/table_writer.cpp
  src/lib/pq/transaction.cpp
  src/lib/pq/transaction_base.cpp
  PUBLIC FILE_SET HEADERS
  BASE_DIRS include "${CMAKE_CURRENT_BINARY_DIR}/include"
  FILES
  include/tao/pq.hpp
  include/tao/pq/access_mode.hpp
  include/tao/pq/binary.hpp
  include/tao/pq/bind.hpp
  include/tao/pq/connection.hpp
  include/tao/pq/connection_pool.hpp
  include/tao/pq/connection_status.hpp
  include/tao/pq/exception.hpp
  include/tao/pq/field.hpp
  include/tao/pq/internal/aggregate.hpp
  include/tao/pq/internal/demangle.hpp
  include/tao/pq/internal/exclusive_scan.hpp
  include/tao/pq/internal/format_as.hpp
  include/tao/pq/internal/from_chars.hpp
  include/tao/pq/internal/gen.hpp
  include/tao/pq/internal/integer_type.hpp
  include/tao/pq/internal/log.hpp
  include/tao/pq/internal/parameter_traits_helper.hpp
  include/tao/pq/internal/poll.hpp
  include/tao/pq/internal/pool.hpp
  include/tao/pq/internal/strtox.hpp
  include/tao/pq/internal/view_iterator.hpp
  include/tao/pq/internal/zsv.hpp
  include/tao/pq/is_aggregate.hpp
  include/tao/pq/is_array.hpp
  include/tao/pq/isolation_level.hpp
  include/tao/pq/large_object.hpp
  include/tao/pq/log.hpp
  include/tao/pq/notification.hpp
  include/tao/pq/null.hpp
  include/tao/pq/oid.hpp
  include/tao/pq/parameter.hpp
  include/tao/pq/parameter_traits.hpp
  include/tao/pq/parameter_traits_aggregate.hpp
  include/tao/pq/parameter_traits_array.hpp
  include/tao/pq/parameter_traits_optional.hpp
  include/tao/pq/parameter_traits_pair.hpp
  include/tao/pq/parameter_traits_tuple.hpp
  include/tao/pq/pipeline.hpp
  include/tao/pq/pipeline_status.hpp
  include/tao/pq/poll.hpp
  include/tao/pq/result.hpp
  include/tao/pq/result_status.hpp
  include/tao/pq/result_traits.hpp
  include/tao/pq/result_traits_aggregate.hpp
  include/tao/pq/result_traits_array.hpp
  include/tao/pq/result_traits_optional.hpp
  include/tao/pq/result_traits_pair.hpp
  include/tao/pq/result_traits_tuple.hpp
  include/tao/pq/row.hpp
  include/tao/pq/table_field.hpp
  include/tao/pq/table_reader.hpp
  include/tao/pq/table_row.hpp
  include/tao/pq/table_writer.hpp
  include/tao/pq/transaction.hpp
  include/tao/pq/transaction_base.hpp
  include/tao/pq/transaction_status.hpp
  include/tao/pq/version.hpp
  "${CMAKE_CURRENT_BINARY_DIR}/include/tao/pq/internal/version.hpp"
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
if(BUILD_TESTING)
  enable_testing()
  add_subdirectory(test)
endif()

if(TAOPQ_BUILD_EXAMPLES)
  add_subdirectory(example)
endif()

include(cmake/Install.cmake)
