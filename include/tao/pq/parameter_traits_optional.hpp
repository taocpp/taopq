// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_TRAITS_OPTIONAL_HPP
#define TAO_PQ_PARAMETER_TRAITS_OPTIONAL_HPP

#include <concepts>
#include <cstddef>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

#include <tao/pq/is_array.hpp>
#include <tao/pq/null.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/parameter_traits.hpp>

template< tao::pq::internal::parameter_component T >
struct tao::pq::parameter_traits< std::optional< T > >
{
private:
   using input_t = std::optional< T >;
   using traits_t = parameter_traits< std::decay_t< T > >;

   std::optional< traits_t > m_traits;

   // A conditional expression makes MSVC try to copy immovable traits (C2280).
   // Default construction followed by emplace triggers GCC 15/16's -Wmaybe-uninitialized.
   template< typename U >
   static constexpr auto make_traits( U&& v ) noexcept( std::is_nothrow_constructible_v< traits_t, decltype( *std::forward< U >( v ) ) > ) -> std::optional< traits_t >
   {
      if( v ) {
         return std::optional< traits_t >( std::in_place, *std::forward< U >( v ) );
      }
      return std::nullopt;
   }

public:
   static constexpr std::size_t columns = traits_t::columns;
   static constexpr bool self_contained = traits_t::self_contained;

   explicit constexpr parameter_traits( std::nullopt_t ) noexcept
   {}

   // An implicit conversion to input_t could leave the traits borrowing a temporary.
   explicit constexpr parameter_traits( const std::same_as< input_t > auto& v ) noexcept( std::is_nothrow_constructible_v< traits_t, const T& > )
      requires parameter_type_direct< const T& >
      : m_traits( make_traits( v ) )
   {}

   // Adding const to an owning optional would also make its character buffers const.
   explicit constexpr parameter_traits( std::same_as< input_t > auto& v ) noexcept( std::is_nothrow_constructible_v< traits_t, T& > )
      requires( internal::has_character_buffer< T > && parameter_type_direct< T& > )
      : m_traits( make_traits( v ) )
   {}

   explicit constexpr parameter_traits( std::same_as< input_t > auto&& v ) noexcept( std::is_nothrow_constructible_v< traits_t, T&& > )
      requires parameter_type_direct< T >
      : m_traits( make_traits( std::forward< decltype( v ) >( v ) ) )
   {}

   // Only instance-dependent metadata falls back to the defaults for pq::null.
   template< std::size_t I >
      requires internal::has_static_type< traits_t, I >
   [[nodiscard]] static constexpr auto type() noexcept( noexcept( traits_t::template type< I >() ) ) -> oid
   {
      return traits_t::template type< I >();
   }

   template< std::size_t I >
      requires( !internal::has_static_type< traits_t, I > )
   [[nodiscard]] constexpr auto type() const noexcept( noexcept( std::declval< const traits_t& >().template type< I >() ) ) -> oid
   {
      return m_traits ? m_traits->template type< I >() : oid::invalid;
   }

   template< std::size_t I >
   [[nodiscard]] constexpr auto value() const noexcept( noexcept( std::declval< const traits_t& >().template value< I >() ) ) -> const char*
   {
      return m_traits ? m_traits->template value< I >() : nullptr;
   }

   template< std::size_t I >
   [[nodiscard]] constexpr auto length() const noexcept( noexcept( std::declval< const traits_t& >().template length< I >() ) ) -> int
   {
      return m_traits ? m_traits->template length< I >() : 0;
   }

   template< std::size_t I >
      requires internal::has_static_format< traits_t, I >
   [[nodiscard]] static constexpr auto format() noexcept( noexcept( traits_t::template format< I >() ) ) -> int
   {
      return traits_t::template format< I >();
   }

   template< std::size_t I >
      requires( !internal::has_static_format< traits_t, I > )
   [[nodiscard]] constexpr auto format() const noexcept( noexcept( std::declval< const traits_t& >().template format< I >() ) ) -> int
   {
      return m_traits ? m_traits->template format< I >() : 0;
   }

   // T can span multiple columns. Each missing column maps to
   // column zero of the single-column null_t traits.
   template< std::size_t I >
      requires internal::has_element< traits_t, I >
   void element( std::string& data ) const
   {
      if( m_traits ) {
         m_traits->template element< I >( data );
      }
      else {
         parameter_traits< null_t >::element< 0 >( data );
      }
   }

   template< std::size_t I >
      requires internal::has_copy_to< traits_t, I >
   void copy_to( std::string& data ) const
   {
      if( m_traits ) {
         m_traits->template copy_to< I >( data );
      }
      else {
         parameter_traits< null_t >::copy_to< 0 >( data );
      }
   }
};

#endif
