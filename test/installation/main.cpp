#include <tao/pq.hpp>

int main()
{
   static_assert( tao::pq::result_traits< int >::from( "42" ) == 42 );
   return tao::pq::result_traits< bool >::from( "t" ) ? 0 : 1;
}
