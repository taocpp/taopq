#include "utils/getenv.hpp"

#include <exception>
#include <iostream>
#include <memory>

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

   const auto version = PQlibVersion();
   std::cout << "libpq " << version / 10000 << '.' << version % 10000 << '\n';

   const auto database = tao::pq::internal::getenv( "TAOPQ_TEST_DATABASE", "" );
   if( !database.empty() ) {
      const std::unique_ptr< PGconn, decltype( &PQfinish ) > connection( PQconnectdb( database.c_str() ), &PQfinish );
      if( !connection || PQstatus( connection.get() ) != CONNECTION_OK ) {
         std::cerr << "Unable to connect to the PostgreSQL test server\n";
         return 1;
      }
      const auto server = PQserverVersion( connection.get() );
      std::cout << "PostgreSQL server " << server / 10000 << '.' << server % 10000 << '\n';
   }
   return 0;
}
catch( const std::exception& e ) {
   std::cerr << e.what() << '\n';
   return 1;
}
