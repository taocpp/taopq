cmake_minimum_required(VERSION 3.25)
project(taopq_boost_asio_wait LANGUAGES CXX)

find_package(taopq CONFIG REQUIRED)
find_package(Boost 1.85 CONFIG REQUIRED)
find_package(Threads REQUIRED)

add_executable(boost_asio_wait wait.cpp)
target_include_directories(boost_asio_wait PRIVATE ../../../integration/boost_asio ../..)
target_link_libraries(boost_asio_wait PRIVATE taocpp::taopq Boost::headers Threads::Threads)
