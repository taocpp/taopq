# FindPostgreSQL caches the headers and library independently, even on failure.
if(CMAKE_CROSSCOMPILING)
  return()
endif()
if(PostgreSQL_INCLUDE_DIR AND (PostgreSQL_LIBRARY OR PostgreSQL_LIBRARY_RELEASE OR PostgreSQL_LIBRARY_DEBUG))
  return()
endif()

# An explicit root must not pick up a different installation from PATH.
set(taopq_explicit_pg_config OFF)
if(PostgreSQL_ROOT OR NOT "$ENV{PostgreSQL_ROOT}" STREQUAL "")
  find_program(taopq_pg_config NAMES pg_config HINTS ${PostgreSQL_ROOT} ENV PostgreSQL_ROOT
               PATH_SUFFIXES bin NO_DEFAULT_PATH NO_CACHE)
elseif(TAOPQ_PG_CONFIG)
  set(taopq_pg_config "${TAOPQ_PG_CONFIG}")
  set(taopq_explicit_pg_config ON)
  # FindPostgreSQL otherwise exports server headers from an unrelated installation.
  # taoPQ only needs the client. Keep any server directory selected by the caller.
  if(NOT PostgreSQL_TYPE_INCLUDE_DIR)
    set(PostgreSQL_TYPE_INCLUDE_DIR "")
  endif()
else()
  find_program(taopq_pg_config NAMES pg_config NO_CACHE)
endif()
if(NOT taopq_pg_config)
  return()
endif()

foreach(dir IN ITEMS includedir libdir)
  execute_process(
    COMMAND "${taopq_pg_config}" "--${dir}"
    OUTPUT_VARIABLE ${dir}
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE status
  )
  if(NOT status STREQUAL "0" OR NOT IS_DIRECTORY "${${dir}}")
    if(taopq_explicit_pg_config)
      message(FATAL_ERROR "TAOPQ_PG_CONFIG: '${taopq_pg_config} --${dir}' did not report a valid directory")
    endif()
    return()
  endif()
endforeach()

# Restrict explicit selections to the reported paths. Ordinary hints can lose
# to a competing installation in CMAKE_PREFIX_PATH.
if(NOT PostgreSQL_INCLUDE_DIR)
  if(taopq_explicit_pg_config)
    if(NOT EXISTS "${includedir}/libpq-fe.h")
      message(FATAL_ERROR "TAOPQ_PG_CONFIG: missing ${includedir}/libpq-fe.h")
    endif()
    set(PostgreSQL_INCLUDE_DIR "${includedir}")
  else()
    list(APPEND CMAKE_INCLUDE_PATH "${includedir}")
  endif()
endif()
if(NOT PostgreSQL_LIBRARY AND NOT PostgreSQL_LIBRARY_RELEASE AND NOT PostgreSQL_LIBRARY_DEBUG)
  if(taopq_explicit_pg_config)
    find_library(PostgreSQL_LIBRARY NAMES pq libpq PATHS "${libdir}" NO_DEFAULT_PATH NO_CACHE)
    if(NOT PostgreSQL_LIBRARY)
      message(FATAL_ERROR "TAOPQ_PG_CONFIG: no libpq library in ${libdir}")
    endif()
  else()
    list(APPEND CMAKE_LIBRARY_PATH "${libdir}")
  endif()
endif()
