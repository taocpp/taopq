// Copyright (c) 2026-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_VIEW_ITERATOR_HPP
#define TAO_PQ_INTERNAL_VIEW_ITERATOR_HPP

#include <compare>
#include <cstddef>
#include <iterator>
#include <type_traits>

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
   template< typename Range, typename Value, typename Source = Range, bool Reverse = false >
   class view_iterator
   {
      friend Range;
      friend class view_iterator< Range, Value, Source, !Reverse >;

      Source m_source{};
      // Reverse positions are the negated base positions. Both directions advance by +1.
      std::ptrdiff_t m_position = 0;

      constexpr view_iterator( const Source& source, const std::ptrdiff_t position ) noexcept
         : m_source( source ),
           m_position( position )
      {}

      [[nodiscard]] constexpr auto at( const std::ptrdiff_t position ) const noexcept -> Value
      {
         const auto index = static_cast< std::size_t >( Reverse ? -1 - position : position );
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

      template< bool Other >
         requires( Reverse && !Other )
      explicit constexpr view_iterator( const view_iterator< Range, Value, Source, Other >& it ) noexcept
         : m_source( it.m_source ),
           m_position( -it.m_position )
      {}

      [[nodiscard]] constexpr auto base() const noexcept -> view_iterator< Range, Value, Source >
         requires Reverse
      {
         return { m_source, -m_position };
      }

      [[nodiscard]] constexpr auto operator*() const noexcept -> reference
      {
         return at( m_position );
      }

      [[nodiscard]] constexpr auto operator->() const noexcept -> pointer
      {
         return { **this };
      }

      [[nodiscard]] constexpr auto operator[]( const difference_type n ) const noexcept -> reference
      {
         return at( m_position + n );
      }

      constexpr auto operator++() noexcept -> view_iterator&
      {
         ++m_position;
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
         --m_position;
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
         m_position += n;
         return *this;
      }

      constexpr auto operator-=( const difference_type n ) noexcept -> view_iterator&
      {
         m_position -= n;
         return *this;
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
         return lhs.m_position - rhs.m_position;
      }

      [[nodiscard]] constexpr auto operator==( const view_iterator& rhs ) const noexcept -> bool
      {
         return m_position == rhs.m_position;
      }

      [[nodiscard]] constexpr auto operator<=>( const view_iterator& rhs ) const noexcept
      {
         return m_position <=> rhs.m_position;
      }
   };

   template< typename Range, typename Value, typename Source = Range >
   using reverse_view_iterator = view_iterator< Range, Value, Source, true >;

}  // namespace tao::pq::internal

#endif
