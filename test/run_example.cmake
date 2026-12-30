cmake_minimum_required(VERSION 3.25)

# Reject blank connection strings before the example can use libpq defaults.
# Keep credentials in the inherited environment, out of CTest command lines.
string(ASCII 11 12 vertical_whitespace)
if(NOT "$ENV{TAOPQ_TEST_CONNECTION_STRING}" MATCHES "[^ \t\r\n${vertical_whitespace}]")
  message(FATAL_ERROR "Set TAOPQ_TEST_CONNECTION_STRING to a connection string or URI for a dedicated PostgreSQL test database.")
endif()

set(ENV{TAOPQ_CONNECTION_STRING} "$ENV{TAOPQ_TEST_CONNECTION_STRING}")
execute_process(COMMAND "${EXAMPLE}" COMMAND_ERROR_IS_FATAL ANY)
