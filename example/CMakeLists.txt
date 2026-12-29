foreach(name IN ITEMS
    get_version tutorial pool_checkout
    aggregate_readers aggregate_users bulk_transfer streaming listen_notify
    event_loop nonblocking_copy multiplexed)
  add_executable(taopq_example_${name} ${name}/main.cpp)
  target_link_libraries(taopq_example_${name} PRIVATE taocpp::taopq)
  taopq_set_warnings(taopq_example_${name})

  if(BUILD_TESTING AND TAOPQ_BUILD_INTEGRATION_TESTS)
    add_test(NAME ${name} COMMAND taopq_example_${name})
    set_tests_properties(${name} PROPERTIES LABELS "integration;example" TIMEOUT 180
      ENVIRONMENT "TAOPQ_REQUIRE_TEST_DATABASE=1")
  endif()
endforeach()
