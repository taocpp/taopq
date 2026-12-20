cmake_minimum_required(VERSION 3.25)

# Read version from version.hpp
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/include/tao/pq/version.hpp" taopq_VERSION_DATA)
string(REGEX MATCH "#define TAO_PQ_VERSION \"([^\"]+)\"" _ ${taopq_VERSION_DATA})
set(taopq_VERSION "${CMAKE_MATCH_1}")

project(taopq
  VERSION ${taopq_VERSION}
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

find_package(PostgreSQL REQUIRED)

add_library(taopq)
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
  BASE_DIRS include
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
  include/tao/pq/internal/resize_uninitialized.hpp
  include/tao/pq/internal/strtox.hpp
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
)

target_compile_features(taopq PUBLIC cxx_std_23)
taopq_set_warnings(taopq)
target_link_libraries(taopq PUBLIC PostgreSQL::PostgreSQL)
if(WIN32)
  target_link_libraries(taopq PUBLIC ws2_32)
endif()

set_target_properties(taopq PROPERTIES
  VERSION ${PROJECT_VERSION}
  SOVERSION ${PROJECT_VERSION_MAJOR}
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON
)

if(NOT PROJECT_IS_TOP_LEVEL)
  return()
endif()

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(test)
endif()

if(TAOPQ_BUILD_EXAMPLES)
  add_subdirectory(example)
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(taopq_pc_dir "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
if(IS_ABSOLUTE "${taopq_pc_dir}")
  set(taopq_pc_prefix "${CMAKE_INSTALL_PREFIX}")
else()
  # Account for nested library directories such as lib/x86_64-linux-gnu.
  file(RELATIVE_PATH taopq_pc_relative "${CMAKE_INSTALL_FULL_LIBDIR}/pkgconfig" "${CMAKE_INSTALL_PREFIX}")
  string(REGEX REPLACE "/$" "" taopq_pc_relative "${taopq_pc_relative}")
  set(taopq_pc_prefix "\${pcfiledir}/${taopq_pc_relative}")
endif()
set(taopq_pc_libdir "\${prefix}")
set(taopq_pc_includedir "\${prefix}")
cmake_path(APPEND taopq_pc_libdir "${CMAKE_INSTALL_LIBDIR}")
cmake_path(APPEND taopq_pc_includedir "${CMAKE_INSTALL_INCLUDEDIR}")
if(WIN32)
  set(taopq_pc_private_libs "-lws2_32")
endif()
configure_file(cmake/taopq.pc.in taopq.pc @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/taopq.pc" DESTINATION "${taopq_pc_dir}")

set(taopq_config_dir "${CMAKE_INSTALL_LIBDIR}/cmake/taopq")
install(TARGETS taopq EXPORT taopq-targets FILE_SET HEADERS)
install(FILES LICENSE_1_0.txt DESTINATION "${CMAKE_INSTALL_DOCDIR}")
install(EXPORT taopq-targets
  FILE taopqTargets.cmake
  NAMESPACE taocpp::
  DESTINATION "${taopq_config_dir}"
)

configure_package_config_file(
  cmake/taopqConfig.cmake.in
  "${CMAKE_CURRENT_BINARY_DIR}/taopqConfig.cmake"
  INSTALL_DESTINATION "${taopq_config_dir}"
)
write_basic_package_version_file(
  "${CMAKE_CURRENT_BINARY_DIR}/taopqConfigVersion.cmake"
  COMPATIBILITY SameMajorVersion
)
install(FILES
  "${CMAKE_CURRENT_BINARY_DIR}/taopqConfig.cmake"
  "${CMAKE_CURRENT_BINARY_DIR}/taopqConfigVersion.cmake"
  DESTINATION "${taopq_config_dir}"
)
export(EXPORT taopq-targets FILE taopqTargets.cmake NAMESPACE taocpp::)
