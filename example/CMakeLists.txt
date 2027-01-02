foreach(name IN ITEMS
    get_version tutorial pool_checkout transaction_retry
    column_names aggregate_readers aggregate_users bulk_transfer streaming pipeline listen_notify
    event_loop cancellation nonblocking_copy multiplexed nonblocking_pool)
  add_executable(taopq_example_${name} ${name}/main.cpp)
  target_link_libraries(taopq_example_${name} PRIVATE taocpp::taopq)
  taopq_set_warnings(taopq_example_${name})
  if(MSVC)
    # The examples read the environment before starting any work.
    target_compile_definitions(taopq_example_${name} PRIVATE _CRT_SECURE_NO_WARNINGS)
  endif()

  if(BUILD_TESTING AND TAOPQ_BUILD_INTEGRATION_TESTS)
    add_test(NAME ${name} COMMAND "${CMAKE_COMMAND}"
      "-DEXAMPLE=$<TARGET_FILE:taopq_example_${name}>"
      -P "${PROJECT_SOURCE_DIR}/test/run_example.cmake")
    # The launcher must override an existing standalone setting.
    set_tests_properties(${name} PROPERTIES LABELS "integration;example" TIMEOUT 180
      ENVIRONMENT "TAOPQ_CONNECTION_STRING=invalid")
  endif()
endforeach()
