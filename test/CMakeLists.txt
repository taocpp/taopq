option(TAOPQ_BUILD_INTEGRATION_TESTS "Build tests that require PostgreSQL" ON)
option(TAOPQ_TEST_UBSAN "Check that UBSan terminates on undefined behavior" OFF)

option(TAOPQ_TEST_HEADERS "Compile each public header in isolation" OFF)
if(TAOPQ_TEST_HEADERS)
  file(GLOB headers CONFIGURE_DEPENDS RELATIVE "${PROJECT_SOURCE_DIR}/include"
    "${PROJECT_SOURCE_DIR}/include/tao/pq.hpp"
    "${PROJECT_SOURCE_DIR}/include/tao/pq/*.hpp"
  )
  add_library(taopq_test_headers OBJECT)
  set_target_properties(taopq_test_headers PROPERTIES UNITY_BUILD OFF)
  target_link_libraries(taopq_test_headers PRIVATE taocpp::taopq)
  taopq_set_warnings(taopq_test_headers)
  foreach(header IN LISTS headers)
    set(source "${CMAKE_CURRENT_BINARY_DIR}/headers/${header}.cpp")
    file(GENERATE OUTPUT "${source}" CONTENT "#include <${header}>\n")
    target_sources(taopq_test_headers PRIVATE "${source}")
  endforeach()
endif()

# Check that reserved scalar conversions have explicit specializations.
add_library(taopq_test_trait_instantiation OBJECT trait_instantiation.cpp)
target_link_libraries(taopq_test_trait_instantiation PRIVATE taocpp::taopq)
taopq_set_warnings(taopq_test_trait_instantiation)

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

# Exercise the launcher without a database or an example executable.
foreach(case IN ITEMS missing blank)
  add_test(NAME example_database_${case} COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/run_example.cmake")
  set_tests_properties(example_database_${case} PROPERTIES LABELS unit
    PASS_REGULAR_EXPRESSION "Set TAOPQ_TEST_CONNECTION_STRING")
endforeach()
set_tests_properties(example_database_missing PROPERTIES ENVIRONMENT_MODIFICATION "TAOPQ_TEST_CONNECTION_STRING=unset:")
set_tests_properties(example_database_blank PROPERTIES ENVIRONMENT "TAOPQ_TEST_CONNECTION_STRING= \t ")

taopq_add_tests(unit
  binary
  channel_name
  chrono
  connection_info
  copy_parser
  enum_format
  field_header
  floating_point
  getenv
  log_header
  multiplexed_poll
  native_result
  nested_exception
  parameter_traits
  parameter_traits_aggregate
  parameter_traits_array
  parameter_traits_chrono
  parameter_traits_composite
  parameter_traits_conversion
  parameter_traits_optional
  parameter_type
  placeholder
  poll
  prepared_name
  recursion_guard
  result_header
  result_traits
  result_type
  row_header
  sqlstate
  table_field_header
  table_reader_header
  table_row_header
  task
  text_type
)

target_sources(taopq_test_parameter_type PRIVATE
  unit/parameter_type_arguments.cpp
  unit/parameter_type_limits.cpp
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
    parameter_serialization
    password
    pipeline_mode
    pool_allocation
    prepared
    prepared_attempt
    query_attempt
    query_stream
    recovery
    result
    retry_transaction
    row
    session_reset
    sql_diagnostics
    table_reader
    table_writer
    task_attempts
    task_copy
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

  # Redirect only this executable's copies. The static library and the test's
  # forwarding functions continue to use unmodified libpq.
  target_sources(taopq_test_transport_failure PRIVATE
    ../src/lib/pq/cancel_handle.cpp
    ../src/lib/pq/connection_io.cpp
    ../src/lib/pq/internal/query_state.cpp
    ../src/lib/pq/pipeline.cpp
  )
  set_source_files_properties(../src/lib/pq/cancel_handle.cpp PROPERTIES COMPILE_DEFINITIONS
    "PQcancelCreate=taopq_test_cancel_create;PQcancelStart=taopq_test_cancel_start")
  set_source_files_properties(../src/lib/pq/connection_io.cpp PROPERTIES COMPILE_DEFINITIONS
    "PQflush=taopq_test_flush;PQconsumeInput=taopq_test_consume;PQisBusy=taopq_test_busy;PQsendQueryPrepared=taopq_test_send_prepared")
  set_source_files_properties(../src/lib/pq/internal/query_state.cpp PROPERTIES COMPILE_DEFINITIONS
    "PQsetChunkedRowsMode=taopq_test_chunk_mode")
  set_source_files_properties(../src/lib/pq/pipeline.cpp PROPERTIES COMPILE_DEFINITIONS
    "PQenterPipelineMode=taopq_test_enter_pipeline;PQpipelineSync=taopq_test_pipeline_sync")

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
