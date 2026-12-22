cmake_minimum_required(VERSION 3.25)
project(taopq_consumer LANGUAGES CXX)

set(original_include_path "${CMAKE_INCLUDE_PATH}")
set(original_library_path "${CMAKE_LIBRARY_PATH}")
find_package(taopq CONFIG REQUIRED)
if(NOT "${CMAKE_INCLUDE_PATH}" STREQUAL "${original_include_path}"
   OR NOT "${CMAKE_LIBRARY_PATH}" STREQUAL "${original_library_path}")
  message(FATAL_ERROR "taopq changed the consumer's search paths")
endif()

get_target_property(library_type taocpp::taopq TYPE)
if(NOT library_type STREQUAL "STATIC_LIBRARY")
  message(FATAL_ERROR "Expected a static taoPQ library, got ${library_type}")
endif()

# Check headers even when the umbrella header does not include them.
get_target_property(include_dirs taocpp::taopq INTERFACE_INCLUDE_DIRECTORIES)
set(source_include "${CMAKE_CURRENT_SOURCE_DIR}/../../include")
file(GLOB_RECURSE headers RELATIVE "${source_include}" "${source_include}/*.hpp")
foreach(header IN ITEMS ${headers} tao/pq/internal/version.hpp)
  unset(header_path)
  find_file(header_path NAMES "${header}" PATHS ${include_dirs} NO_DEFAULT_PATH NO_CACHE REQUIRED)
endforeach()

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

  # Prefer the installation selected by find_package, retaining libpq's search path.
  file(REAL_PATH "${taopq_DIR}/../../pkgconfig" pc_dir)
  file(TO_CMAKE_PATH "$ENV{PKG_CONFIG_PATH}" pc_path)
  list(PREPEND pc_path "${pc_dir}")
  cmake_path(CONVERT "${pc_path}" TO_NATIVE_PATH_LIST pc_path)
  set(ENV{PKG_CONFIG_PATH} "${pc_path}")
  pkg_check_modules(TAOPQ REQUIRED IMPORTED_TARGET "taopq=${taopq_VERSION}")

  pkg_get_variable(resolved_dir taopq pcfiledir)
  file(REAL_PATH "${resolved_dir}" resolved_dir)
  if(NOT resolved_dir STREQUAL pc_dir)
    message(FATAL_ERROR "Expected taopq.pc in ${pc_dir}, found it in ${resolved_dir}")
  endif()

  get_target_property(configs taocpp::taopq IMPORTED_CONFIGURATIONS)
  foreach(config IN LISTS configs)
    get_target_property(archive taocpp::taopq IMPORTED_LOCATION_${config})
    file(REAL_PATH "${archive}" archive)
    if(NOT archive IN_LIST TAOPQ_LINK_LIBRARIES)
      message(FATAL_ERROR "Expected ${archive} in pkg-config libraries: ${TAOPQ_LINK_LIBRARIES}")
    endif()
  endforeach()

  add_test(NAME pkg_config_requires
    COMMAND "${PKG_CONFIG_EXECUTABLE}" ${PKG_CONFIG_ARGN} --print-requires taopq
  )
  set_tests_properties(pkg_config_requires PROPERTIES
    ENVIRONMENT_MODIFICATION "PKG_CONFIG_PATH=path_list_prepend:${pc_dir}"
    PASS_REGULAR_EXPRESSION "(^|\n)libpq +>= +17([ \n]|$)"
  )

  add_executable(pkg_config_consumer main.cpp)
  target_compile_features(pkg_config_consumer PRIVATE cxx_std_23)
  target_link_libraries(pkg_config_consumer PRIVATE PkgConfig::TAOPQ)
  add_test(NAME installed_pkg_config COMMAND pkg_config_consumer)
endif()
