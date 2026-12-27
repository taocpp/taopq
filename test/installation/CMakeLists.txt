cmake_minimum_required(VERSION 3.25)
project(taopq_consumer LANGUAGES CXX)

if(TAOPQ_PG_CONFIG AND NOT CMAKE_CROSSCOMPILING AND NOT PostgreSQL_ROOT AND NOT DEFINED ENV{PostgreSQL_ROOT})
  # FindPostgreSQL searches for server headers separately from the client.
  set(competing "${CMAKE_CURRENT_BINARY_DIR}/competing/include")
  file(MAKE_DIRECTORY "${competing}/catalog")
  file(TOUCH "${competing}/catalog/pg_type.h")
  list(PREPEND CMAKE_INCLUDE_PATH "${competing}")
endif()

set(original_include_path "${CMAKE_INCLUDE_PATH}")
set(original_library_path "${CMAKE_LIBRARY_PATH}")
find_package(taopq CONFIG REQUIRED)
if(NOT "${CMAKE_INCLUDE_PATH}" STREQUAL "${original_include_path}"
   OR NOT "${CMAKE_LIBRARY_PATH}" STREQUAL "${original_library_path}")
  message(FATAL_ERROR "taopq changed the consumer's search paths")
endif()
if(competing)
  get_target_property(pg_includes PostgreSQL::PostgreSQL INTERFACE_INCLUDE_DIRECTORIES)
  if(competing IN_LIST pg_includes)
    message(FATAL_ERROR "Explicit libpq selection imported unrelated server headers: ${pg_includes}")
  endif()
endif()

# A rejected request clears the cached taopq_DIR. Keep searching only this package.
set(package_dir "${taopq_DIR}")
function(check_version version expected)
  find_package(taopq ${version} CONFIG QUIET PATHS "${package_dir}" NO_DEFAULT_PATH)
  if(NOT taopq_FOUND EQUAL expected)
    message(FATAL_ERROR "Unexpected result for taopq ${version}: found=${taopq_FOUND}")
  endif()
endfunction()

math(EXPR next_patch "${taopq_VERSION_PATCH} + 1")
check_version("${taopq_VERSION_MAJOR}.${taopq_VERSION_MINOR}.${next_patch}" 0)
# Before 1.0, even a minor version difference can break the public API.
check_version("0.9.0" 0)
if(taopq_VERSION_MAJOR GREATER 0)
  check_version("${taopq_VERSION_MAJOR}.0.0" 1)
endif()
find_package(taopq ${taopq_VERSION} EXACT CONFIG REQUIRED PATHS "${package_dir}" NO_DEFAULT_PATH)

get_target_property(library_type taocpp::taopq TYPE)
if(NOT library_type STREQUAL "STATIC_LIBRARY")
  message(FATAL_ERROR "Expected a static taoPQ library, got ${library_type}")
endif()

# Check headers even when the umbrella header does not include them.
get_target_property(include_dirs taocpp::taopq INTERFACE_INCLUDE_DIRECTORIES)
set(source_include "${CMAKE_CURRENT_SOURCE_DIR}/../../include")
file(GLOB_RECURSE headers RELATIVE "${source_include}" "${source_include}/*.hpp")
foreach(header IN ITEMS ${headers} tao/pq/internal/config.hpp tao/pq/internal/version.hpp)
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

  # CMake and pkg-config can refer to the same archive through different symlinks.
  set(resolved_libraries "")
  foreach(library IN LISTS TAOPQ_LINK_LIBRARIES)
    if(IS_ABSOLUTE "${library}")
      file(REAL_PATH "${library}" resolved)
      list(APPEND resolved_libraries "${resolved}")
    endif()
  endforeach()
  get_target_property(configs taocpp::taopq IMPORTED_CONFIGURATIONS)
  foreach(config IN LISTS configs)
    get_target_property(archive taocpp::taopq IMPORTED_LOCATION_${config})
    file(REAL_PATH "${archive}" archive)
    if(NOT archive IN_LIST resolved_libraries)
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
