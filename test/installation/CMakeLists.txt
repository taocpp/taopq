cmake_minimum_required(VERSION 3.25)
project(taopq_consumer LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)

get_target_property(library_type taocpp::taopq TYPE)
if(NOT library_type STREQUAL "STATIC_LIBRARY")
  message(FATAL_ERROR "Expected a static taoPQ library, got ${library_type}")
endif()

add_compile_definitions(
  EXPECTED_VERSION="${taopq_VERSION}"
  EXPECTED_MAJOR=${taopq_VERSION_MAJOR}
  EXPECTED_MINOR=${taopq_VERSION_MINOR}
  EXPECTED_PATCH=${taopq_VERSION_PATCH}
)

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE taocpp::taopq)

enable_testing()
add_test(NAME installed_package COMMAND consumer)

option(TAOPQ_TEST_PKG_CONFIG "Test the installed pkg-config metadata" OFF)
if(TAOPQ_TEST_PKG_CONFIG)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(TAOPQ REQUIRED IMPORTED_TARGET "taopq=${taopq_VERSION}")

  pkg_get_variable(pc_dir taopq pcfiledir)
  add_test(NAME pkg_config_requires
    COMMAND "${PKG_CONFIG_EXECUTABLE}" ${PKG_CONFIG_ARGN} --print-requires taopq
  )
  set_tests_properties(pkg_config_requires PROPERTIES
    ENVIRONMENT_MODIFICATION "PKG_CONFIG_PATH=path_list_prepend:${pc_dir}"
    PASS_REGULAR_EXPRESSION "(^|\n)libpq([ \n]|$)"
  )

  list(FIND TAOPQ_STATIC_LIBRARIES taopq taopq_index)
  list(FIND TAOPQ_STATIC_LIBRARIES pq pq_index)
  if(taopq_index LESS 0 OR pq_index LESS_EQUAL taopq_index)
    message(FATAL_ERROR "Expected taopq before pq in static libraries: ${TAOPQ_STATIC_LIBRARIES}")
  endif()

  add_executable(pkg_config_consumer main.cpp)
  target_compile_features(pkg_config_consumer PRIVATE cxx_std_23)
  target_link_libraries(pkg_config_consumer PRIVATE PkgConfig::TAOPQ)
  add_test(NAME installed_pkg_config COMMAND pkg_config_consumer)
endif()
