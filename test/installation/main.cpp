#include <string_view>

#include <tao/pq.hpp>

static_assert( std::string_view( TAO_PQ_VERSION ) == EXPECTED_VERSION );
static_assert( TAO_PQ_VERSION_MAJOR == EXPECTED_MAJOR );
static_assert( TAO_PQ_VERSION_MINOR == EXPECTED_MINOR );
static_assert( TAO_PQ_VERSION_PATCH == EXPECTED_PATCH );

int main()
{
   static_assert( tao::pq::result_traits< int >::from( "42" ) == 42 );
   // Keep the transaction symbol in optimized builds.
   auto volatile chunk_mode = &tao::pq::transaction::set_chunk_mode;
   if( ( chunk_mode == nullptr ) || ( PQlibVersion() < 170000 ) || !tao::pq::result_traits< bool >::from( "t" ) ) {
      return 1;
   }

   // libpq rejects malformed connection strings before contacting a server.
   try {
      (void)tao::pq::connection::create( "=" );
   }
   catch( const tao::pq::connection_error& ) {
      return 0;
   }
   return 1;
}
