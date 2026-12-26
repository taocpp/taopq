// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_TRAITS_OPTIONAL_HPP
#define TAO_PQ_PARAMETER_TRAITS_OPTIONAL_HPP

#include <cstddef>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

#include <tao/pq/is_array.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/parameter_traits.hpp>

template< tao::pq::internal::parameter_component T >
struct tao::pq::parameter_traits< std::optional< T > >
{
private:
   using U = parameter_traits< std::decay_t< T > >;
   std::optional< U > m_forwarder;

public:
   explicit constexpr parameter_traits( std::optional< T >& v ) noexcept( std::is_nothrow_constructible_v< U, T& > )
      requires( internal::has_character_buffer< T > && parameter_type_direct< T& > )
      : m_forwarder( v.transform( []( T& value ) { return U( value ); } ) )
   {}

   explicit constexpr parameter_traits( const std::optional< T >& v ) noexcept( std::is_nothrow_constructible_v< U, const T& > )
      requires parameter_type_direct< const T& >
      : m_forwarder( v.transform( []( const T& value ) { return U( value ); } ) )
   {}

   explicit constexpr parameter_traits( std::optional< T >&& v ) noexcept( std::is_nothrow_constructible_v< U, T&& > )
      requires parameter_type_direct< T >
      : m_forwarder( std::move( v ).transform( []( T&& value ) { return U( std::forward< T >( value ) ); } ) )
   {}

   static constexpr std::size_t columns = U::columns;
   static constexpr bool self_contained = U::self_contained;

   // Only instance-dependent metadata falls back to the defaults for pq::null.
   template< std::size_t I >
      requires internal::has_static_type< U, I >
   [[nodiscard]] static constexpr auto type() noexcept( noexcept( U::template type< I >() ) ) -> oid
   {
      return U::template type< I >();
   }

   template< std::size_t I >
      requires( !internal::has_static_type< U, I > )
   [[nodiscard]] constexpr auto type() const noexcept( noexcept( m_forwarder->template type< I >() ) ) -> oid
   {
      return m_forwarder ? m_forwarder->template type< I >() : oid::invalid;
   }

   template< std::size_t I >
   [[nodiscard]] constexpr auto value() const noexcept( noexcept( m_forwarder ? m_forwarder->template value< I >() : nullptr ) ) -> const char*
   {
      return m_forwarder ? m_forwarder->template value< I >() : nullptr;
   }

   template< std::size_t I >
   [[nodiscard]] constexpr auto length() const noexcept( noexcept( m_forwarder ? m_forwarder->template length< I >() : 0 ) ) -> int
   {
      return m_forwarder ? m_forwarder->template length< I >() : 0;
   }

   template< std::size_t I >
      requires internal::has_static_format< U, I >
   [[nodiscard]] static constexpr auto format() noexcept( noexcept( U::template format< I >() ) ) -> int
   {
      return U::template format< I >();
   }

   template< std::size_t I >
      requires( !internal::has_static_format< U, I > )
   [[nodiscard]] constexpr auto format() const noexcept( noexcept( m_forwarder->template format< I >() ) ) -> int
   {
      return m_forwarder ? m_forwarder->template format< I >() : 0;
   }

   template< std::size_t I >
      requires internal::has_element< U, I >
   void element( std::string& data ) const
   {
      if( m_forwarder ) {
         m_forwarder->template element< I >( data );
      }
      else {
         data += "NULL";
      }
   }

   template< std::size_t I >
      requires internal::has_copy_to< U, I >
   void copy_to( std::string& data ) const
   {
      if( m_forwarder ) {
         m_forwarder->template copy_to< I >( data );
      }
      else {
         data += "\\N";
      }
   }
};

#endif
