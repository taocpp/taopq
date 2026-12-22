add_executable(taopq_example_get_version get_version/main.cpp)
target_link_libraries(taopq_example_get_version PRIVATE taocpp::taopq)
taopq_set_warnings(taopq_example_get_version)

if(BUILD_TESTING AND TAOPQ_BUILD_INTEGRATION_TESTS)
  add_test(NAME get_version COMMAND taopq_example_get_version)
  set_tests_properties(get_version PROPERTIES LABELS "integration;example" TIMEOUT 180)
endif()
