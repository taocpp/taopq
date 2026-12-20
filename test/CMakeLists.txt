option(TAOPQ_BUILD_INTEGRATION_TESTS "Build tests that require PostgreSQL" ON)
option(TAOPQ_TEST_UBSAN "Check that UBSan terminates on undefined behavior" OFF)

function(taopq_add_tests category)
  foreach(name IN LISTS ARGN)
    set(target taopq_test_${name})
    add_executable(${target} ${category}/${name}.cpp)
    target_link_libraries(${target} PRIVATE taocpp::taopq)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    taopq_set_warnings(${target})
    if(WIN32)
      target_link_libraries(${target} PRIVATE wsock32)
    endif()

    add_test(NAME ${name} COMMAND ${target})
    set_tests_properties(${name} PROPERTIES LABELS ${category} TIMEOUT 180)
  endforeach()
endfunction()

taopq_add_tests(unit
  getenv
  log_header
  parameter_type
  resize_uninitialized
  result_type
  strtox
)

if(TAOPQ_TEST_UBSAN)
  taopq_add_tests(unit ubsan)
  # CTest treats an abort as a failure even with WILL_FAIL.
  set_tests_properties(ubsan PROPERTIES WILL_FAIL TRUE ENVIRONMENT "UBSAN_OPTIONS=abort_on_error=0")
endif()

if(TAOPQ_BUILD_INTEGRATION_TESTS)
  taopq_add_tests(integration
    aggregate
    array
    basic_datatypes
    chunk_mode
    connection
    connection_pool
    example
    exception
    large_object
    log
    notifications
    parameter
    password
    pipeline_mode
    result
    row
    single_row_mode
    table_reader
    table_writer
    traits
    transaction
  )
  set_tests_properties(chunk_mode PROPERTIES SKIP_RETURN_CODE 77)
endif()
