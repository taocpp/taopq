// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef SRC_TEST_PARAMETER_TYPES_HPP
#define SRC_TEST_PARAMETER_TYPES_HPP

#include <array>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

#include <tao/pq/bind.hpp>
#include <tao/pq/is_aggregate.hpp>
#include <tao/pq/parameter_traits.hpp>

namespace example
{
   struct rvalue_only
   {};

   struct const_input
   {};

   struct optional_value
   {
      int number;
   };

   // An unconditional throw makes MSVC diagnose the rest of the traits constructor as unreachable.
   struct throwing_parameter
   {
      bool fail = true;

      [[nodiscard]] auto to_taopq() const -> int
      {
         if( fail ) {
            throw std::invalid_argument( "conversion failed" );
         }
         return 42;
      }
   };

   // An unconditional TEST_FAILED in to_taopq() triggers MSVC C4702 in the caller.
   // Keep the flag outside the parameter so copies record conversions too.
   struct conversion_probe
   {
      bool& converted;

      [[nodiscard]] auto to_taopq() const noexcept -> int
      {
         converted = true;
         return 42;
      }
   };

   struct throwing_metadata
   {};

   template< bool Array, bool Copy >
   struct number
   {
      int value;
   };

   using incomplete_copy = std::pair< int, number< false, false > >;

   template< typename T >
   struct record
   {
      T value;
   };

   template< typename T >
   struct converted
   {
      T value;

      auto to_taopq() const -> T
      {
         return value;
      }
   };

   template< typename T >
   struct member_reference
   {
      T& value;

      auto to_taopq() const noexcept -> T&
      {
         return value;
      }
   };

   template< typename T >
   struct bound_reference
   {
      T& value;
   };

   // Clang 16 lacks aggregate deduction for these reference members.
   template< typename T >
   member_reference( T& ) -> member_reference< T >;

   template< typename T >
   bound_reference( T& ) -> bound_reference< T >;

   struct immovable
   {
      int value;

      explicit immovable( const int v ) noexcept
         : value( v )
      {}

      immovable( const immovable& ) = delete;
      immovable( immovable&& ) = delete;

      [[nodiscard]] auto to_taopq() const noexcept -> int
      {
         return value;
      }
   };

   struct mixed
   {
      std::array< char, 3 > bytes{ 'a', '\0', 'b' };
      int format = 1;
      tao::pq::oid type = tao::pq::oid::int4;
   };
}  // namespace example

template< typename T >
inline constexpr bool tao::pq::is_aggregate_parameter< example::record< T > > = true;

template< typename T >
struct tao::pq::bind< example::bound_reference< T > >
{
   static auto to_taopq( const example::bound_reference< T >& input ) noexcept -> T&
   {
      return input.value;
   }
};

template<>
struct tao::pq::parameter_traits< example::rvalue_only >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( example::rvalue_only&& )
      : tao::pq::parameter_traits< int >( 42 )
   {}
};

template<>
struct tao::pq::parameter_traits< example::const_input >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const example::const_input& )
      : tao::pq::parameter_traits< int >( 42 )
   {}

   explicit parameter_traits( example::const_input& )
      : tao::pq::parameter_traits< int >( 13 )
   {}

   parameter_traits( example::const_input&& ) = delete;
   parameter_traits( const example::const_input&& ) = delete;
};

template<>
struct tao::pq::parameter_traits< example::throwing_metadata >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( example::throwing_metadata /*unused*/ )
      : tao::pq::parameter_traits< int >( 42 )
   {}

   template< std::size_t I >
   static auto type() -> tao::pq::oid
   {
      throw std::invalid_argument( "type" );
   }

   template< std::size_t I >
   static auto format() -> int
   {
      throw std::invalid_argument( "format" );
   }
};

template<>
struct tao::pq::parameter_traits< example::optional_value >
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const example::optional_value& v ) noexcept
      : tao::pq::parameter_traits< int >( v.number )
   {}

   explicit parameter_traits( example::optional_value&& v )
      : tao::pq::parameter_traits< int >( v.number )
   {
      if( v.number < 0 ) {
         throw std::invalid_argument( "negative value" );
      }
      v.number = 0;
   }

   // A singleton tuple must pass its element even when the whole tuple is accepted.
   explicit parameter_traits( const std::tuple< example::optional_value >& /*unused*/ )
      : tao::pq::parameter_traits< int >( -1 )
   {}

   parameter_traits( const parameter_traits& ) = delete;
   parameter_traits( parameter_traits&& ) = delete;
};

template< bool Array, bool Copy >
struct tao::pq::parameter_traits< example::number< Array, Copy > > final
   : tao::pq::parameter_traits< int >
{
   explicit parameter_traits( const example::number< Array, Copy > v )
      : tao::pq::parameter_traits< int >( v.value )
   {}

   parameter_traits( const parameter_traits& ) = delete;
   parameter_traits( parameter_traits&& ) = delete;

   template< std::size_t I >
      requires Array
   void element( std::string& data ) const&
   {
      data += value< I >();
   }

   // An rvalue overload alone does not provide array support.
   template< std::size_t I >
   void element( std::string& data ) &&
   {
      data += "17";
   }

   template< std::size_t I >
      requires Copy
   void copy_to( std::string& data ) const
   {
      data += value< I >();
   }
};

// One binary bytea and one binary int4. Only the integer supports COPY.
// The two columns need an instance for different parts of their metadata.
template<>
struct tao::pq::parameter_traits< example::mixed > final
{
   static constexpr std::size_t columns = 2;
   static constexpr bool self_contained = false;

   const example::mixed& input;

   explicit parameter_traits( const example::mixed& v ) noexcept
      : input( v )
   {}

   parameter_traits( const parameter_traits& ) = delete;
   parameter_traits( parameter_traits&& ) = delete;

   template< std::size_t I >
      requires( I == 0 )
   static constexpr auto type() noexcept -> oid
   {
      return oid::bytea;
   }

   template< std::size_t I >
      requires( I == 1 )
   auto type() const noexcept -> oid
   {
      return input.type;
   }

   template< std::size_t I >
      requires( I == 0 )
   auto format() const noexcept -> int
   {
      return input.format;
   }

   template< std::size_t I >
      requires( I == 1 )
   static auto format() -> int
   {
      return 1;
   }

   template< std::size_t I >
   auto value() const noexcept( I == 0 ) -> const char*
   {
      return I == 0 ? input.bytes.data() : "\0\0\0\x2a";
   }

   template< std::size_t I >
   static constexpr auto length() noexcept( I == 1 ) -> int
   {
      return I == 0 ? 3 : 4;
   }

   template< std::size_t I >
      requires( I == 1 )
   void copy_to( std::string& data ) const&
   {
      data += "42";
   }
};

#endif
