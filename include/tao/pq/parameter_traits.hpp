// Copyright (c) 2020-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_TRAITS_HPP
#define TAO_PQ_PARAMETER_TRAITS_HPP

#include <concepts>
#include <cstddef>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <tao/pq/binary.hpp>
#include <tao/pq/bind.hpp>
#include <tao/pq/internal/integer_type.hpp>
#include <tao/pq/internal/parameter_traits_helper.hpp>
#include <tao/pq/is_array.hpp>
#include <tao/pq/null.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   template< typename >
   struct parameter_traits;

   namespace internal
   {
      [[nodiscard]] auto encode_bytea( binary_view bytes ) -> std::string;

      // Allow for the sign, decimal point, signed exponent and terminating zero.
      template< typename T >
      inline constexpr std::size_t floating_point_buffer_size = std::numeric_limits< T >::max_digits10 + 10;

      template< typename T >
      void format_floating_point( std::span< char > buffer, T value );

      template< typename T >
      concept character_pointer = std::same_as< T, const char* > || std::same_as< T, char* >;

      // Static metadata is available without a value, even when it is evaluated at runtime.
      template< typename Traits, std::size_t I >
      concept has_static_type = requires { Traits::template type< I >(); };

      template< typename Traits, std::size_t I >
      concept has_static_format = requires { Traits::template format< I >(); };

      template< typename Traits, std::size_t I >
      concept has_element = requires( const Traits& t, std::string& s ) {
         { t.template element< I >( s ) } -> std::same_as< void >;
      };

      template< typename Traits, std::size_t I >
      concept has_copy_to = requires( const Traits& t, std::string& s ) {
         { t.template copy_to< I >( s ) } -> std::same_as< void >;
      };

   }  // namespace internal

   template< typename T >
   concept parameter_type_direct = ( !internal::character_pointer< std::decay_t< T > > || text_type< T > ) && requires( const parameter_traits< std::decay_t< T > >& t ) {
      parameter_traits< std::decay_t< T > >( std::declval< T >() );
      { parameter_traits< std::decay_t< T > >::columns } -> std::same_as< const std::size_t& >;
      requires( parameter_traits< std::decay_t< T > >::columns > 0 );
      { parameter_traits< std::decay_t< T > >::self_contained } -> std::same_as< const bool& >;
      { t.template type< 0 >() } -> std::same_as< oid >;
      { t.template value< 0 >() } -> std::same_as< const char* >;
      { t.template length< 0 >() } -> std::same_as< int >;
      { t.template format< 0 >() } -> std::same_as< int >;
   };

   namespace internal
   {
      template< typename T >
      concept parameter_component = parameter_type_direct< const T& > || parameter_type_direct< T >;

   }  // namespace internal

   template<>
   struct parameter_traits< null_t >
   {
      explicit parameter_traits( null_t /*unused*/ ) noexcept
      {}

      static constexpr std::size_t columns = 1;
      static constexpr bool self_contained = true;

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return oid::invalid;
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto value() noexcept -> const char*
      {
         return nullptr;
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto length() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto format() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      static void element( std::string& data )
      {
         data += "NULL";
      }

      template< std::size_t I >
      static void copy_to( std::string& data )
      {
         data += "\\N";
      }
   };

   template<>
   struct parameter_traits< bool >
      : internal::char_pointer_helper
   {
      static constexpr bool self_contained = true;

      explicit parameter_traits( const bool v ) noexcept
         : internal::char_pointer_helper( v ? "TRUE" : "FALSE" )
      {}

      template< std::size_t I >
      void element( std::string& data ) const
      {
         data += m_p;
      }

      template< std::size_t I >
      void copy_to( std::string& data ) const
      {
         data += m_p;
      }
   };

   template<>
   struct parameter_traits< char >
      : internal::buffer_helper< 2 >
   {
      explicit constexpr parameter_traits( const char v )
      {
         if( v == '\0' ) {
            throw std::invalid_argument( "zero byte in text parameter" );
         }
         if( static_cast< unsigned char >( v ) >= 0x80 ) {
            throw std::invalid_argument( "non-ASCII char parameter" );
         }
         m_buffer[ 0 ] = v;
         m_buffer[ 1 ] = '\0';
      }

      template< std::size_t I >
      void element( std::string& data ) const
      {
         internal::array_append( data, std::string_view( m_buffer, 1 ) );
      }

      template< std::size_t I >
      void copy_to( std::string& data ) const
      {
         internal::table_writer_append( data, std::string_view( m_buffer, 1 ) );
      }
   };

   template< internal::integer_type T >
   struct parameter_traits< T >
      : internal::to_chars_helper
   {
      using internal::to_chars_helper::to_chars_helper;
   };

   template<>
   struct parameter_traits< oid >
      : internal::to_chars_helper
   {
      explicit constexpr parameter_traits( const oid v ) noexcept
         : internal::to_chars_helper( std::to_underlying( v ) )
      {}

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return oid::oid;
      }
   };

   template< typename T >
      requires( std::same_as< T, float > || std::same_as< T, double > || std::same_as< T, long double > )
   struct parameter_traits< T >
      : internal::buffer_helper< internal::floating_point_buffer_size< T > >
   {
      explicit parameter_traits( const T v )
      {
         internal::format_floating_point( this->m_buffer, v );
      }
   };

   template< internal::character_pointer P >
   struct parameter_traits< P >
      : internal::char_pointer_helper
   {
      // Deduce the original argument before array-to-pointer conversion.
      template< text_type T >
         requires std::is_bounded_array_v< std::remove_reference_t< T > >
      explicit parameter_traits( T&& buffer )
         : internal::char_pointer_helper( internal::checked_c_str( buffer ) )
      {}

      template< text_type T >
         requires std::is_pointer_v< std::remove_reference_t< T > >
      explicit parameter_traits( T&& pointer ) noexcept
         : internal::char_pointer_helper( pointer )
      {}

      template< std::size_t I >
      void element( std::string& data ) const
      {
         if( m_p ) {
            internal::array_append( data, m_p );
         }
         else {
            parameter_traits< null_t >::element< I >( data );
         }
      }

      template< std::size_t I >
      void copy_to( std::string& data ) const
      {
         if( m_p ) {
            internal::table_writer_append( data, m_p );
         }
         else {
            parameter_traits< null_t >::copy_to< I >( data );
         }
      }
   };

   template< typename T >
      requires( std::same_as< T, std::string > || std::same_as< T, std::string_view > )
   struct parameter_traits< T >
   {
   private:
      // libpq requires a terminator for text format. Only strings already guarantee one.
      std::conditional_t< std::same_as< T, std::string >, const std::string&, std::string > m_v;

      [[nodiscard]] static auto checked( const T& v ) -> const T&
      {
         if( v.find( '\0' ) != std::string_view::npos ) {
            throw std::invalid_argument( "zero byte in text parameter" );
         }
         static_cast< void >( internal::checked_parameter_length( v.size() ) );
         return v;
      }

   public:
      explicit parameter_traits( const T& v )
         : m_v( checked( v ) )
      {}

      static constexpr std::size_t columns = 1;
      static constexpr bool self_contained = std::same_as< T, std::string_view >;

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return oid::invalid;
      }

      template< std::size_t I >
      [[nodiscard]] auto value() const noexcept -> const char*
      {
         return m_v.c_str();
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto length() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto format() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      void element( std::string& data ) const
      {
         internal::array_append( data, m_v );
      }

      template< std::size_t I >
      void copy_to( std::string& data ) const
      {
         internal::table_writer_append( data, m_v );
      }
   };

   template< std::size_t Extent >
   struct parameter_traits< std::span< const std::byte, Extent > >
   {
   private:
      std::string m_v;

   public:
      explicit parameter_traits( const std::span< const std::byte, Extent > v )
         : m_v( internal::encode_bytea( v ) )
      {}

      static constexpr std::size_t columns = 1;
      static constexpr bool self_contained = true;

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return oid::bytea;
      }

      template< std::size_t I >
      [[nodiscard]] auto value() const noexcept -> const char*
      {
         return m_v.c_str();
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto length() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto format() noexcept -> int
      {
         return 0;
      }

      template< std::size_t I >
      void element( std::string& data ) const
      {
         // Array and COPY input each consume one level of backslash escaping.
         data += '\\';
         data += m_v;
      }

      template< std::size_t I >
      void copy_to( std::string& data ) const
      {
         element< I >( data );
      }
   };

   template< std::size_t Extent >
   struct parameter_traits< std::span< std::byte, Extent > >
      : parameter_traits< std::span< const std::byte, Extent > >
   {
      using parameter_traits< std::span< const std::byte, Extent > >::parameter_traits;
   };

   template< typename Allocator >
   struct parameter_traits< std::vector< std::byte, Allocator > >
      : parameter_traits< binary_view >
   {
      using parameter_traits< binary_view >::parameter_traits;
   };

   namespace internal
   {
      template< typename T >
      concept character_array = std::is_array_v< std::remove_reference_t< T > > && std::same_as< std::remove_extent_t< std::remove_cvref_t< T > >, char >;

      template< typename T >
      concept adaptable_parameter = !character_array< T > || text_type< T >;

      // In unevaluated expressions, passing by value models the adapters' return
      // statements. Direct initialization with auto( expr ) also considers explicit constructors.
      template< typename T >
      void accept_parameter_value( T ) noexcept;

      // Check the original bound and mutability before the adapter decays
      // an array reference to a pointer. Actual pointers can still be NULL.
      template< text_type T >
      [[nodiscard]] auto checked_parameter_buffer( T&& buffer )
      {
         internal::check_text( buffer );
         return buffer;
      }
   }  // namespace internal

   // Both adapters return by value. Account for validation and copies from references.
   // default free function to detect member function to_taopq()
   [[nodiscard]] auto to_taopq( const auto& t ) noexcept( !internal::character_array< decltype( t.to_taopq() ) > && noexcept( internal::accept_parameter_value( t.to_taopq() ) ) )
      requires requires {
         { t.to_taopq() } -> internal::adaptable_parameter;
         internal::accept_parameter_value( t.to_taopq() );
      }
   {
      if constexpr( internal::character_array< decltype( t.to_taopq() ) > ) {
         return internal::checked_parameter_buffer( t.to_taopq() );
      }
      else {
         return t.to_taopq();
      }
   }

   // default free function to detect bind<T>::to_taopq()
   template< typename T >
   [[nodiscard]] auto to_taopq( const T& t ) noexcept( !internal::character_array< decltype( bind< T >::to_taopq( t ) ) > && noexcept( internal::accept_parameter_value( bind< T >::to_taopq( t ) ) ) )
      requires requires {
         { bind< T >::to_taopq( t ) } -> internal::adaptable_parameter;
         internal::accept_parameter_value( bind< T >::to_taopq( t ) );
      }
   {
      if constexpr( internal::character_array< decltype( bind< T >::to_taopq( t ) ) > ) {
         return internal::checked_parameter_buffer( bind< T >::to_taopq( t ) );
      }
      else {
         return bind< T >::to_taopq( t );
      }
   }

   // note: calls to to_taopq are unqualified to enable ADL

   namespace internal
   {
      // The adapter stores the conversion result and inherits its exact traits.
      template< typename R, typename T >
      concept parameter_conversion_result = !std::same_as< R, T > && std::same_as< R, std::decay_t< R > > && parameter_type_direct< const R& >;

      template< typename T >
      struct parameter_holder
      {
         using result_t = decltype( to_taopq( std::declval< const T& >() ) );
         std::conditional_t< has_character_buffer< result_t >, result_t, const result_t > result;

         explicit parameter_holder( const T& t ) noexcept( noexcept( result_t( to_taopq( t ) ) ) )
            : result( to_taopq( t ) )
         {}
      };

   }  // namespace internal

   template< typename T >
      requires requires( const T& t ) {
         { to_taopq( t ) } -> internal::parameter_conversion_result< T >;
      }
   struct parameter_traits< T >
      : private internal::parameter_holder< T >,
        public parameter_traits< typename internal::parameter_holder< T >::result_t >
   {
      using typename internal::parameter_holder< T >::result_t;

      // Storing a conversion result by value does not extend the lifetime of a view.
      static constexpr bool self_contained = parameter_traits< result_t >::self_contained || std::same_as< result_t, std::string >;

      explicit parameter_traits( const T& t ) noexcept( noexcept( internal::parameter_holder< T >( t ),
                                                                  parameter_traits< result_t >( internal::parameter_holder< T >::result ) ) )
         : internal::parameter_holder< T >( t ),
           parameter_traits< result_t >( internal::parameter_holder< T >::result )
      {}

      // The inherited traits can borrow this adapter's stored conversion result.
      parameter_traits( const parameter_traits& ) = delete;
      parameter_traits( parameter_traits&& ) = delete;
      auto operator=( const parameter_traits& ) -> parameter_traits& = delete;
      auto operator=( parameter_traits&& ) -> parameter_traits& = delete;
   };

}  // namespace tao::pq

#endif
