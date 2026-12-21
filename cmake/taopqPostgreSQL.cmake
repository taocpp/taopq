# FindPostgreSQL caches the headers and library independently, even on failure.
if(CMAKE_CROSSCOMPILING)
  return()
endif()
if(PostgreSQL_INCLUDE_DIR AND (PostgreSQL_LIBRARY OR PostgreSQL_LIBRARY_RELEASE OR PostgreSQL_LIBRARY_DEBUG))
  return()
endif()

# An explicit root must not pick up a different installation from PATH.
if(PostgreSQL_ROOT OR NOT "$ENV{PostgreSQL_ROOT}" STREQUAL "")
  find_program(taopq_pg_config NAMES pg_config HINTS ${PostgreSQL_ROOT} ENV PostgreSQL_ROOT
               PATH_SUFFIXES bin NO_DEFAULT_PATH NO_CACHE)
else()
  find_program(TAOPQ_PG_CONFIG NAMES pg_config NO_CACHE)
  set(taopq_pg_config "${TAOPQ_PG_CONFIG}")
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
    return()
  endif()
endforeach()

# Keep FindPostgreSQL responsible for version checks and platform library names.
if(NOT PostgreSQL_INCLUDE_DIR)
  list(APPEND CMAKE_INCLUDE_PATH "${includedir}")
endif()
if(NOT PostgreSQL_LIBRARY AND NOT PostgreSQL_LIBRARY_RELEASE AND NOT PostgreSQL_LIBRARY_DEBUG)
  list(APPEND CMAKE_LIBRARY_PATH "${libdir}")
endif()
