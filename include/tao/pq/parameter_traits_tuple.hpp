// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_TRAITS_TUPLE_HPP
#define TAO_PQ_PARAMETER_TRAITS_TUPLE_HPP

#include <cstddef>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

#include <tao/pq/internal/gen.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/parameter_traits.hpp>

template< tao::pq::parameter_type_direct... Ts >
   requires( sizeof...( Ts ) != 0 )
struct tao::pq::parameter_traits< std::tuple< Ts... > >
{
private:
   using tuple_t = std::tuple< parameter_traits< std::decay_t< Ts > >... >;
   tuple_t m_tuple;

   using gen = internal::gen< parameter_traits< std::decay_t< Ts > >::columns... >;

public:
   // Unpack explicitly so a single element's traits never receive the entire tuple.
   explicit parameter_traits( const std::tuple< Ts... >& tuple ) noexcept( noexcept( std::make_from_tuple< tuple_t >( tuple ) ) )
      : m_tuple( std::make_from_tuple< tuple_t >( tuple ) )
   {}

   explicit parameter_traits( std::tuple< Ts... >&& tuple ) noexcept( noexcept( std::make_from_tuple< tuple_t >( std::move( tuple ) ) ) )
      : m_tuple( std::make_from_tuple< tuple_t >( std::move( tuple ) ) )
   {}

   static constexpr std::size_t columns = ( 0 + ... + parameter_traits< std::decay_t< Ts > >::columns );
   static constexpr bool self_contained = ( parameter_traits< std::decay_t< Ts > >::self_contained && ... );

   template< std::size_t I >
   [[nodiscard]] constexpr auto type() const noexcept( noexcept( std::get< gen::indices[ I ].outer >( m_tuple ).template type< gen::indices[ I ].inner >() ) ) -> oid
   {
      return std::get< gen::indices[ I ].outer >( m_tuple ).template type< gen::indices[ I ].inner >();
   }

   template< std::size_t I >
   [[nodiscard]] constexpr auto value() const noexcept( noexcept( std::get< gen::indices[ I ].outer >( m_tuple ).template value< gen::indices[ I ].inner >() ) ) -> const char*
   {
      return std::get< gen::indices[ I ].outer >( m_tuple ).template value< gen::indices[ I ].inner >();
   }

   template< std::size_t I >
   [[nodiscard]] constexpr auto length() const noexcept( noexcept( std::get< gen::indices[ I ].outer >( m_tuple ).template length< gen::indices[ I ].inner >() ) ) -> int
   {
      return std::get< gen::indices[ I ].outer >( m_tuple ).template length< gen::indices[ I ].inner >();
   }

   template< std::size_t I >
   [[nodiscard]] constexpr auto format() const noexcept( noexcept( std::get< gen::indices[ I ].outer >( m_tuple ).template format< gen::indices[ I ].inner >() ) ) -> int
   {
      return std::get< gen::indices[ I ].outer >( m_tuple ).template format< gen::indices[ I ].inner >();
   }

   template< std::size_t I >
      requires( sizeof...( Ts ) == 1 )
   void element( std::string& data ) const
   {
      std::get< gen::indices[ I ].outer >( m_tuple ).template element< gen::indices[ I ].inner >( data );
   }

   template< std::size_t I >
   void copy_to( std::string& data ) const
   {
      std::get< gen::indices[ I ].outer >( m_tuple ).template copy_to< gen::indices[ I ].inner >( data );
   }
};

#endif
