// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_TRAITS_PAIR_HPP
#define TAO_PQ_PARAMETER_TRAITS_PAIR_HPP

#include <cstddef>
#include <string>
#include <type_traits>
#include <utility>

#include <tao/pq/internal/gen.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/parameter_traits.hpp>

template< tao::pq::parameter_type_direct T, tao::pq::parameter_type_direct U >
struct tao::pq::parameter_traits< std::pair< T, U > >
{
private:
   using first_t = parameter_traits< std::decay_t< T > >;
   using second_t = parameter_traits< std::decay_t< U > >;

   using pair_t = std::pair< first_t, second_t >;
   pair_t m_pair;

   using gen = internal::gen< first_t::columns, second_t::columns >;

public:
   explicit parameter_traits( const std::pair< T, U >& pair ) noexcept( noexcept( pair_t( pair ) ) )
      : m_pair( pair )
   {}

   explicit parameter_traits( std::pair< T, U >&& pair ) noexcept( noexcept( pair_t( std::move( pair ) ) ) )
      : m_pair( std::move( pair ) )
   {}

   static constexpr std::size_t columns = first_t::columns + second_t::columns;
   static constexpr bool self_contained = first_t::self_contained && second_t::self_contained;

   template< std::size_t I >
   [[nodiscard]] constexpr auto type() const noexcept( noexcept( std::get< gen::indices[ I ].outer >( m_pair ).template type< gen::indices[ I ].inner >() ) ) -> oid
   {
      return std::get< gen::indices[ I ].outer >( m_pair ).template type< gen::indices[ I ].inner >();
   }

   template< std::size_t I >
   [[nodiscard]] constexpr auto value() const noexcept( noexcept( std::get< gen::indices[ I ].outer >( m_pair ).template value< gen::indices[ I ].inner >() ) ) -> const char*
   {
      return std::get< gen::indices[ I ].outer >( m_pair ).template value< gen::indices[ I ].inner >();
   }

   template< std::size_t I >
   [[nodiscard]] constexpr auto length() const noexcept( noexcept( std::get< gen::indices[ I ].outer >( m_pair ).template length< gen::indices[ I ].inner >() ) ) -> int
   {
      return std::get< gen::indices[ I ].outer >( m_pair ).template length< gen::indices[ I ].inner >();
   }

   template< std::size_t I >
   [[nodiscard]] constexpr auto format() const noexcept( noexcept( std::get< gen::indices[ I ].outer >( m_pair ).template format< gen::indices[ I ].inner >() ) ) -> int
   {
      return std::get< gen::indices[ I ].outer >( m_pair ).template format< gen::indices[ I ].inner >();
   }

   template< std::size_t I >
   void copy_to( std::string& data ) const
   {
      std::get< gen::indices[ I ].outer >( m_pair ).template copy_to< gen::indices[ I ].inner >( data );
   }
};

#endif
