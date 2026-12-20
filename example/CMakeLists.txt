add_executable(taopq_example_get_version get_version/main.cpp)
target_link_libraries(taopq_example_get_version PRIVATE taocpp::taopq)
taopq_set_warnings(taopq_example_get_version)

add_custom_target(examples
  COMMAND taopq_example_get_version
  COMMENT "Run the PostgreSQL version example"
  VERBATIM
)
