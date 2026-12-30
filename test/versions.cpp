#include "utils/getenv.hpp"

#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

#include <libpq-fe.h>

auto main() -> int
try {
#ifdef _LIBCPP_VERSION
   std::cout << "libc++ " << _LIBCPP_VERSION << '\n';
#endif
#ifdef __GLIBCXX__
   std::cout << "libstdc++ " << _GLIBCXX_RELEASE << " (" << __GLIBCXX__ << ")\n";
#ifdef _GLIBCXX_USE_CXX11_ABI
   std::cout << "_GLIBCXX_USE_CXX11_ABI=" << _GLIBCXX_USE_CXX11_ABI << '\n';
#endif
#endif
#ifdef _MSVC_STL_VERSION
   std::cout << "MSVC STL " << _MSVC_STL_VERSION << " (" << _MSVC_STL_UPDATE << ")\n";
#endif

   const auto report_version = []( const char* name, const int version, const std::string& expected_major ) -> void {
      const auto major = version / 10000;
      std::cout << name << ' ' << major << '.' << version % 10000 << '\n';
      if( !expected_major.empty() && ( major != std::stoi( expected_major ) ) ) {
         throw std::runtime_error( std::string( "Expected " ) + name + " major version " + expected_major );
      }
   };
   report_version( "libpq", PQlibVersion(), tao::pq::internal::getenv( "TAOPQ_TEST_LIBPQ_MAJOR", "" ) );

   const auto expected_server = tao::pq::internal::getenv( "TAOPQ_TEST_SERVER_MAJOR", "" );
   const auto database = tao::pq::internal::getenv( "TAOPQ_TEST_CONNECTION_STRING", "" );
   if( database.find_first_not_of( " \t\n\r\f\v" ) != std::string::npos ) {
      const std::unique_ptr< PGconn, decltype( &PQfinish ) > connection( PQconnectdb( database.c_str() ), &PQfinish );
      if( !connection || ( PQstatus( connection.get() ) != CONNECTION_OK ) ) {
         std::cerr << "Unable to connect to the PostgreSQL test server\n";
         return 1;
      }
      report_version( "PostgreSQL server", PQserverVersion( connection.get() ), expected_server );
   }
   else if( !expected_server.empty() ) {
      throw std::runtime_error( "Set TAOPQ_TEST_CONNECTION_STRING to check the PostgreSQL server version" );
   }
   return 0;
}
catch( const std::exception& e ) {
   std::cerr << e.what() << '\n';
   return 1;
}
