cmake_minimum_required(VERSION 3.25)

set(helper "${CMAKE_CURRENT_LIST_DIR}/../../cmake/taopqPostgreSQL.cmake")
unset(ENV{PostgreSQL_ROOT})
set(CMAKE_INCLUDE_PATH "existing include")
set(CMAKE_LIBRARY_PATH "existing lib")

function(check_no_hints reason)
  if(NOT CMAKE_INCLUDE_PATH STREQUAL "existing include" OR NOT CMAKE_LIBRARY_PATH STREQUAL "existing lib")
    message(FATAL_ERROR "Unexpected pg_config hints ${reason}")
  endif()
endfunction()

# A missing tool must leave ordinary FindPostgreSQL discovery untouched.
block()
  set(CMAKE_FIND_USE_CMAKE_ENVIRONMENT_PATH OFF)
  set(CMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH OFF)
  set(CMAKE_FIND_USE_CMAKE_SYSTEM_PATH OFF)
  include("${helper}")
  check_no_hints("without pg_config")
endblock()

# A broken explicit selection must fail even when automatic discovery would work.
execute_process(
  COMMAND "${CMAKE_COMMAND}" "-DTAOPQ_PG_CONFIG=${CMAKE_CURRENT_BINARY_DIR}/missing/pg_config" -P "${helper}"
  RESULT_VARIABLE status
  ERROR_VARIABLE error
)
if(status EQUAL 0 OR NOT error MATCHES "TAOPQ_PG_CONFIG")
  message(FATAL_ERROR "Expected a diagnostic for a missing TAOPQ_PG_CONFIG: ${error}")
endif()

find_program(pg_config NAMES pg_config)
if(NOT pg_config)
  return()
endif()

foreach(setting IN ITEMS CMAKE_CROSSCOMPILING PostgreSQL_ROOT)
  block()
    set(${setting} ON)
    set(TAOPQ_PG_CONFIG "${pg_config}")
    include("${helper}")
    check_no_hints("with ${setting}")
  endblock()
endforeach()

execute_process(COMMAND "${pg_config}" --includedir OUTPUT_VARIABLE headers OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(COMMAND "${pg_config}" --libdir OUTPUT_VARIABLE libraries OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT IS_DIRECTORY "${headers}" OR NOT IS_DIRECTORY "${libraries}")
  include("${helper}")
  check_no_hints("with an incomplete installation")
  return()
endif()

# Reconfigure after FindPostgreSQL found only one half of the installation.
block()
  set(PostgreSQL_INCLUDE_DIR "${headers}" CACHE PATH "")
  set(PostgreSQL_LIBRARY_RELEASE "PostgreSQL_LIBRARY_RELEASE-NOTFOUND" CACHE FILEPATH "")
  include("${helper}")
  if(NOT CMAKE_INCLUDE_PATH STREQUAL "existing include" OR NOT CMAKE_LIBRARY_PATH STREQUAL "existing lib;${libraries}")
    message(FATAL_ERROR "Cached headers prevented discovery of the missing library")
  endif()
endblock()
unset(PostgreSQL_INCLUDE_DIR CACHE)
unset(PostgreSQL_LIBRARY_RELEASE CACHE)

block()
  set(PostgreSQL_LIBRARY "selected library")
  include("${helper}")
  if(NOT CMAKE_INCLUDE_PATH STREQUAL "existing include;${headers}" OR NOT CMAKE_LIBRARY_PATH STREQUAL "existing lib")
    message(FATAL_ERROR "A selected library prevented discovery of the missing headers")
  endif()
endblock()

include("${helper}")
if(NOT CMAKE_INCLUDE_PATH STREQUAL "existing include;${headers}" OR NOT CMAKE_LIBRARY_PATH STREQUAL "existing lib;${libraries}")
  message(FATAL_ERROR "Expected additional search hints from ${pg_config}")
endif()

# An explicit selection must win over a competing installation.
block()
  set(TAOPQ_PG_CONFIG "${pg_config}")
  set(CMAKE_PREFIX_PATH "${CMAKE_CURRENT_BINARY_DIR}/competing")
  file(MAKE_DIRECTORY "${CMAKE_PREFIX_PATH}/include" "${CMAKE_PREFIX_PATH}/lib")
  file(TOUCH "${CMAKE_PREFIX_PATH}/include/libpq-fe.h"
             "${CMAKE_PREFIX_PATH}/lib/libpq.a" "${CMAKE_PREFIX_PATH}/lib/libpq.lib")
  include("${helper}")
  cmake_path(GET PostgreSQL_LIBRARY PARENT_PATH selected_libdir)
  # On Windows, find_library can expand the short path reported by pg_config.
  file(REAL_PATH "${libraries}" expected_libdir)
  file(REAL_PATH "${selected_libdir}" selected_libdir)
  if(NOT PostgreSQL_INCLUDE_DIR STREQUAL headers OR NOT selected_libdir STREQUAL expected_libdir)
    message(FATAL_ERROR "Expected libpq from ${pg_config}, got ${PostgreSQL_INCLUDE_DIR} and ${PostgreSQL_LIBRARY}")
  endif()
endblock()
