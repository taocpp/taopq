#include <string_view>

#include <tao/pq.hpp>

static_assert( std::string_view( TAO_PQ_VERSION ) == EXPECTED_VERSION );
static_assert( TAO_PQ_VERSION_MAJOR == EXPECTED_MAJOR );
static_assert( TAO_PQ_VERSION_MINOR == EXPECTED_MINOR );
static_assert( TAO_PQ_VERSION_PATCH == EXPECTED_PATCH );

int main()
{
   static_assert( tao::pq::result_traits< int >::from( "42" ) == 42 );
   return PQlibVersion() > 0 && tao::pq::result_traits< bool >::from( "t" ) ? 0 : 1;
}
