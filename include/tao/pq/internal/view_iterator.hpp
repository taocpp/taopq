// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_VIEW_ITERATOR_HPP
#define TAO_PQ_INTERNAL_VIEW_ITERATOR_HPP

#include <compare>
#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>

namespace tao::pq::internal
{
   template< typename T >
   struct arrow_proxy
   {
      T value;

      [[nodiscard]] constexpr auto operator->() const noexcept -> const T*
      {
         return &value;
      }
   };

   // Borrow the result, but keep row views by value so iterators outlive temporary slices.
   template< typename Range, typename Value, typename Source = Range >
   class view_iterator
   {
      friend Range;

      Source m_source{};
      std::size_t m_index = 0;

      constexpr view_iterator( const Source& source, const std::size_t index ) noexcept
         : m_source( source ),
           m_index( index )
      {}

      [[nodiscard]] constexpr auto at( const std::size_t index ) const noexcept -> Value
      {
         if constexpr( std::is_pointer_v< Source > ) {
            return ( *m_source )[ index ];
         }
         else {
            return m_source[ index ];
         }
      }

   public:
      using value_type = Value;
      using difference_type = std::ptrdiff_t;
      using reference = Value;
      using pointer = arrow_proxy< Value >;
      using iterator_concept = std::random_access_iterator_tag;
      // Legacy forward iterators must yield lvalue references.
      using iterator_category = std::input_iterator_tag;

      view_iterator() = default;

      [[nodiscard]] constexpr auto operator*() const noexcept -> reference
      {
         return at( m_index );
      }

      [[nodiscard]] constexpr auto operator->() const noexcept -> pointer
      {
         return { **this };
      }

      [[nodiscard]] constexpr auto operator[]( const difference_type n ) const noexcept -> reference
      {
         return at( m_index + n );
      }

      constexpr auto operator++() noexcept -> view_iterator&
      {
         ++m_index;
         return *this;
      }

      constexpr auto operator++( int ) noexcept -> view_iterator
      {
         const auto previous = *this;
         ++*this;
         return previous;
      }

      constexpr auto operator--() noexcept -> view_iterator&
      {
         --m_index;
         return *this;
      }

      constexpr auto operator--( int ) noexcept -> view_iterator
      {
         const auto previous = *this;
         --*this;
         return previous;
      }

      constexpr auto operator+=( const difference_type n ) noexcept -> view_iterator&
      {
         m_index += n;
         return *this;
      }

      constexpr auto operator-=( const difference_type n ) noexcept -> view_iterator&
      {
         m_index -= n;
         return *this;
      }

      friend constexpr void swap( view_iterator& lhs, view_iterator& rhs ) noexcept
      {
         std::swap( lhs.m_source, rhs.m_source );
         std::swap( lhs.m_index, rhs.m_index );
      }

      [[nodiscard]] friend constexpr auto operator+( view_iterator it, const difference_type n ) noexcept -> view_iterator
      {
         it += n;
         return it;
      }

      [[nodiscard]] friend constexpr auto operator+( const difference_type n, view_iterator it ) noexcept -> view_iterator
      {
         return it + n;
      }

      [[nodiscard]] friend constexpr auto operator-( view_iterator it, const difference_type n ) noexcept -> view_iterator
      {
         it -= n;
         return it;
      }

      [[nodiscard]] friend constexpr auto operator-( const view_iterator& lhs, const view_iterator& rhs ) noexcept -> difference_type
      {
         return static_cast< difference_type >( lhs.m_index ) - static_cast< difference_type >( rhs.m_index );
      }

      [[nodiscard]] constexpr auto operator==( const view_iterator& rhs ) const noexcept -> bool
      {
         return m_index == rhs.m_index;
      }

      [[nodiscard]] constexpr auto operator<=>( const view_iterator& rhs ) const noexcept
      {
         return m_index <=> rhs.m_index;
      }
   };

}  // namespace tao::pq::internal

#endif
