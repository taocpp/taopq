option(TAOPQ_BUILD_INTEGRATION_TESTS "Build tests that require PostgreSQL" ON)
option(TAOPQ_TEST_UBSAN "Check that UBSan terminates on undefined behavior" OFF)

function(taopq_add_tests category)
  foreach(name IN LISTS ARGN)
    set(target taopq_test_${name})
    add_executable(${target} ${category}/${name}.cpp)
    target_link_libraries(${target} PRIVATE taocpp::taopq)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    taopq_set_warnings(${target})

    add_test(NAME ${name} COMMAND ${target})
    set_tests_properties(${name} PROPERTIES LABELS ${category} TIMEOUT 180)
  endforeach()
endfunction()

if(NOT CMAKE_CROSSCOMPILING)
  add_test(NAME pg_config COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/installation/pg_config.cmake")
  set_tests_properties(pg_config PROPERTIES LABELS unit)
endif()

taopq_add_tests(unit
  binary
  channel_name
  chrono
  connection_info
  copy_parser
  floating_point
  getenv
  log_header
  multiplexed_poll
  parameter_type
  placeholder
  poll
  prepared_name
  recursion_guard
  result_type
  sqlstate
  strtox
  text_type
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
    callback_reentrancy
    cancel_handle
    chrono_types
    checkout_deadline
    chunk_mode
    commit
    connection
    connection_attempt
    connection_parameters
    connection_pool
    connection_pool_attempt
    copy_stream
    cursor
    deadline
    example
    exception
    floating_point_parameters
    iterator
    large_object
    log
    multiplexed_queries
    nonblocking
    notices
    notifications
    oid
    parameter
    password
    pipeline_mode
    pool_allocation
    prepared
    prepared_attempt
    recovery
    result
    retry_transaction
    row
    session_reset
    single_row_mode
    sql_diagnostics
    table_reader
    table_writer
    text_input
    traits
    transaction
    transaction_attempt
    transport_failure
  )

  # Inject interrupted waits and timeouts only into this test's connection attempt.
  target_sources(taopq_test_checkout_deadline PRIVATE ../src/lib/pq/connection_attempt.cpp)
  set_source_files_properties(../src/lib/pq/connection_attempt.cpp PROPERTIES COMPILE_DEFINITIONS
    "poll_connect=taopq_test_poll_connect")

  # Redirect only this executable's copy of connection.cpp. The static library
  # and the test's forwarding functions continue to use unmodified libpq.
  target_sources(taopq_test_transport_failure PRIVATE ../src/lib/pq/connection.cpp)
  set_source_files_properties(../src/lib/pq/connection.cpp PROPERTIES COMPILE_DEFINITIONS
    "PQflush=taopq_test_flush;PQconsumeInput=taopq_test_consume;PQisBusy=taopq_test_busy;PQpipelineSync=taopq_test_pipeline_sync")

  # Wrap scalar operator new on LP64 Linux so sanitizer runtimes retain their
  # allocation operators. _Znwm is operator new(unsigned long) in the Itanium ABI.
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    target_compile_definitions(taopq_test_pool_allocation PRIVATE TAOPQ_TEST_WRAP_NEW)
    target_link_options(taopq_test_pool_allocation PRIVATE "LINKER:--wrap=_Znwm")
  endif()

  find_package(Threads REQUIRED)
  target_link_libraries(taopq_test_cancel_handle PRIVATE Threads::Threads)
  target_link_libraries(taopq_test_connection_pool PRIVATE Threads::Threads)
  target_link_libraries(taopq_test_floating_point_parameters PRIVATE Threads::Threads)
endif()
