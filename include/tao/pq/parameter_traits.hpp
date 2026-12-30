// Copyright (c) 2020-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PARAMETER_TRAITS_HPP
#define TAO_PQ_PARAMETER_TRAITS_HPP

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <libpq-fe.h>

#include <tao/pq/binary.hpp>
#include <tao/pq/bind.hpp>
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
      struct direct_parameter_selector;
      template< oid Type >
      struct explicit_text_parameter;

      struct checked_text_parameter
      {
         const char* data;
         int size;
      };

      [[nodiscard]] constexpr auto format_boolean( const bool v ) noexcept -> checked_text_parameter
      {
         return v ? checked_text_parameter{ "TRUE", 4 } : checked_text_parameter{ "FALSE", 5 };
      }

      [[nodiscard]] auto encode_bytea( binary_view bytes ) -> std::string;

      template< typename T >
      concept floating_point_type = std::same_as< T, float > || std::same_as< T, double > || std::same_as< T, long double >;

      // Allow for the sign, decimal point, signed exponent and terminating zero.
      template< typename T >
      inline constexpr std::size_t floating_point_buffer_size = std::numeric_limits< T >::max_digits10 + 10;

      template< typename T >
      auto format_floating_point( std::span< char > buffer, T value ) -> int;

      template< typename T >
      concept character_pointer = std::same_as< T, const char* > || std::same_as< T, char* >;

      // Static metadata is available without a value, even when it is evaluated at runtime.
      template< typename Traits, std::size_t I >
      concept has_static_type = requires { Traits::template type< I >(); };

      template< typename Traits, std::size_t I >
      concept has_static_value = requires { Traits::template value< I >(); };

      template< typename Traits, std::size_t I >
      concept has_static_length = requires { Traits::template length< I >(); };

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

      template< typename Traits, std::size_t I >
      concept has_static_element = requires( std::string& s ) { Traits::template element< I >( s ); };

      template< typename Traits, std::size_t I >
      concept has_static_copy_to = requires( std::string& s ) { Traits::template copy_to< I >( s ); };

      template< typename Traits, std::size_t I >
      concept has_parameter_column = requires( const Traits& t ) {
         { t.template type< I >() } -> std::same_as< oid >;
         { t.template value< I >() } -> std::same_as< const char* >;
         { t.template length< I >() } -> std::same_as< int >;
         { t.template format< I >() } -> std::same_as< int >;
      };

      // Clang counts the operands of a fold against its expression nesting limit.
      [[nodiscard]] consteval auto all_true( const std::initializer_list< bool > results ) noexcept -> bool
      {
         return std::find( results.begin(), results.end(), false ) == results.end();
      }

      template< typename Traits, std::size_t... Is >
      consteval auto has_parameter_columns( std::index_sequence< Is... > ) -> bool
      {
         return all_true( { has_parameter_column< Traits, Is >... } );
      }

   }  // namespace internal

   template< typename T >
   concept parameter_type_direct = ( !internal::character_pointer< std::decay_t< T > > || text_type< T > ) && requires {
      parameter_traits< std::decay_t< T > >( std::declval< T >() );
      requires std::same_as< decltype( parameter_traits< std::decay_t< T > >::columns ), const std::size_t >;
      typename std::integral_constant< std::size_t, parameter_traits< std::decay_t< T > >::columns >;
      requires( parameter_traits< std::decay_t< T > >::columns > 0 );
      requires( parameter_traits< std::decay_t< T > >::columns <= PQ_QUERY_PARAM_MAX_LIMIT );
      requires std::same_as< decltype( parameter_traits< std::decay_t< T > >::self_contained ), const bool >;
      typename std::bool_constant< parameter_traits< std::decay_t< T > >::self_contained >;
      requires internal::has_parameter_columns< parameter_traits< std::decay_t< T > > >( std::make_index_sequence< parameter_traits< std::decay_t< T > >::columns >() );
   };

   namespace internal
   {
      template< typename... As >
      concept direct_parameters = all_true( { parameter_type_direct< As >... } );

      template< typename T >
      concept parameter_component = parameter_type_direct< const T& > || parameter_type_direct< T >;

      // Subtract each width to avoid overflowing the sum.
      [[nodiscard]] consteval auto fits_parameter_limit( const std::initializer_list< std::size_t > widths ) noexcept -> bool
      {
         std::size_t remaining = PQ_QUERY_PARAM_MAX_LIMIT;
         for( const auto width : widths ) {
            if( width > remaining ) {
               return false;
            }
            remaining -= width;
         }
         return true;
      }

      // Check the total before instantiating the composite's column indices.
      template< typename... Ts >
      concept composite_parameter = ( sizeof...( Ts ) != 0 ) && all_true( { parameter_component< Ts >... } ) && fits_parameter_limit( { parameter_traits< std::decay_t< Ts > >::columns... } );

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
         : internal::char_pointer_helper( internal::format_boolean( v ).data )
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

   // Explicit specializations prevent applications from replacing these scalar conversions.
   template<>
   struct parameter_traits< signed char >
      : internal::to_chars_helper
   {
      explicit constexpr parameter_traits( const std::same_as< signed char > auto v ) noexcept
         : internal::to_chars_helper( v )
      {}
   };

   template<>
   struct parameter_traits< unsigned char >
      : internal::to_chars_helper
   {
      explicit constexpr parameter_traits( const std::same_as< unsigned char > auto v ) noexcept
         : internal::to_chars_helper( v )
      {}
   };

   template<>
   struct parameter_traits< short >
      : internal::to_chars_helper
   {
      explicit constexpr parameter_traits( const std::same_as< short > auto v ) noexcept
         : internal::to_chars_helper( v )
      {}
   };

   template<>
   struct parameter_traits< unsigned short >
      : internal::to_chars_helper
   {
      explicit constexpr parameter_traits( const std::same_as< unsigned short > auto v ) noexcept
         : internal::to_chars_helper( v )
      {}
   };

   template<>
   struct parameter_traits< int >
      : internal::to_chars_helper
   {
      explicit constexpr parameter_traits( const std::same_as< int > auto v ) noexcept
         : internal::to_chars_helper( v )
      {}
   };

   template<>
   struct parameter_traits< unsigned int >
      : internal::to_chars_helper
   {
      explicit constexpr parameter_traits( const std::same_as< unsigned int > auto v ) noexcept
         : internal::to_chars_helper( v )
      {}
   };

   template<>
   struct parameter_traits< long >
      : internal::to_chars_helper
   {
      explicit constexpr parameter_traits( const std::same_as< long > auto v ) noexcept
         : internal::to_chars_helper( v )
      {}
   };

   template<>
   struct parameter_traits< unsigned long >
      : internal::to_chars_helper
   {
      explicit constexpr parameter_traits( const std::same_as< unsigned long > auto v ) noexcept
         : internal::to_chars_helper( v )
      {}
   };

   template<>
   struct parameter_traits< long long >
      : internal::to_chars_helper
   {
      explicit constexpr parameter_traits( const std::same_as< long long > auto v ) noexcept
         : internal::to_chars_helper( v )
      {}
   };

   template<>
   struct parameter_traits< unsigned long long >
      : internal::to_chars_helper
   {
      explicit constexpr parameter_traits( const std::same_as< unsigned long long > auto v ) noexcept
         : internal::to_chars_helper( v )
      {}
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

   template<>
   struct parameter_traits< float >
      : internal::buffer_helper< internal::floating_point_buffer_size< float > >
   {
      explicit parameter_traits( const float v )
      {
         internal::format_floating_point( m_buffer, v );
      }
   };

   template<>
   struct parameter_traits< double >
      : internal::buffer_helper< internal::floating_point_buffer_size< double > >
   {
      explicit parameter_traits( const double v )
      {
         internal::format_floating_point( m_buffer, v );
      }
   };

   template<>
   struct parameter_traits< long double >
      : internal::buffer_helper< internal::floating_point_buffer_size< long double > >
   {
      explicit parameter_traits( const long double v )
      {
         internal::format_floating_point( m_buffer, v );
      }
   };

   namespace internal
   {
      template< text_type T >
      [[nodiscard]] constexpr auto check_text_parameter( T& value ) -> checked_text_parameter
      {
         if constexpr( std::is_array_v< T > ) {
            const auto buffer = check_text_buffer( value );
            if( buffer.error ) {
               throw std::invalid_argument( buffer.error );
            }
            return { value, checked_parameter_length( buffer.size ) };
         }
         else if constexpr( std::is_pointer_v< T > ) {
            // A null parameter pointer denotes SQL NULL.
            return { value, value ? checked_parameter_length( std::char_traits< char >::length( value ) ) : 0 };
         }
         else {
            if( text_error( value ) ) {
               throw std::invalid_argument( "zero byte in text parameter" );
            }
            // A default-constructed view represents empty text, even when data() is null.
            return { value.empty() ? "" : value.data(), checked_parameter_length( value.size() ) };
         }
      }

   }  // namespace internal

   template<>
   struct parameter_traits< char* >
      : internal::char_pointer_helper
   {
      // Deduce the original argument before array-to-pointer conversion.
      template< text_type T >
         requires internal::character_pointer< std::decay_t< T > >
      explicit parameter_traits( T&& input )
         : internal::char_pointer_helper( internal::check_text_parameter( input ).data )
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

   template<>
   struct parameter_traits< const char* >
      : internal::char_pointer_helper
   {
      // Deduce the original argument before array-to-pointer conversion.
      template< text_type T >
         requires internal::character_pointer< std::decay_t< T > >
      explicit parameter_traits( T&& input )
         : internal::char_pointer_helper( internal::check_text_parameter( input ).data )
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

   template<>
   struct parameter_traits< std::string >
   {
   private:
      const std::string& m_v;

   public:
      // An implicit conversion could leave us borrowing a temporary string.
      explicit parameter_traits( const std::same_as< std::string > auto& v )
         : m_v( v )
      {
         static_cast< void >( internal::check_text_parameter( v ) );
      }

      static constexpr std::size_t columns = 1;
      static constexpr bool self_contained = false;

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

   template<>
   struct parameter_traits< std::string_view >
   {
   private:
      // libpq requires a terminator for text format. Validate before copying.
      std::string m_v;

      [[nodiscard]] static auto checked( const std::string_view v ) -> std::string_view
      {
         static_cast< void >( internal::check_text_parameter( v ) );
         return v;
      }

   public:
      // An implicit conversion could lose an array bound.
      explicit parameter_traits( const std::same_as< std::string_view > auto& v )
         : m_v( checked( v ) )
      {}

      static constexpr std::size_t columns = 1;
      static constexpr bool self_contained = true;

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

   class binary_parameter final
   {
      friend struct parameter_traits< binary_parameter >;

      binary_view m_bytes;

   public:
      template< internal::binary_range R >
         requires std::ranges::borrowed_range< R >
      explicit binary_parameter( R&& value )
         : m_bytes( pq::to_binary_view( value ) )
      {}
   };

   template<>
   struct parameter_traits< binary_parameter >
      : internal::char_pointer_helper
   {
   private:
      int m_length;

   public:
      // An implicit conversion could borrow bytes from a temporary owner.
      explicit parameter_traits( const std::same_as< binary_parameter > auto& v )
         // libpq interprets a null pointer as SQL NULL even when the length is zero.
         : internal::char_pointer_helper( v.m_bytes.empty() ? "" : reinterpret_cast< const char* >( v.m_bytes.data() ) ),
           m_length( internal::checked_parameter_length( v.m_bytes.size() ) )
      {}

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return oid::bytea;
      }

      template< std::size_t I >
      [[nodiscard]] constexpr auto length() const noexcept -> int
      {
         return m_length;
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto format() noexcept -> int
      {
         return 1;
      }
   };

   namespace internal
   {
      struct bytea_helper
         : owned_text_helper
      {
         explicit bytea_helper( const binary_view bytes )
            : owned_text_helper( internal::encode_bytea( bytes ) )
         {}

         template< std::size_t I >
         [[nodiscard]] static constexpr auto type() noexcept -> oid
         {
            return oid::bytea;
         }

         template< std::size_t I >
         void element( std::string& data ) const
         {
            // Array and COPY input each consume one level of backslash escaping.
            data += '\\';
            data += m_text;
         }

         template< std::size_t I >
         void copy_to( std::string& data ) const
         {
            element< I >( data );
         }
      };

   }  // namespace internal

   template< typename Byte, std::size_t Extent >
      requires( std::same_as< Byte, std::byte > || std::same_as< Byte, const std::byte > )
   struct parameter_traits< std::span< Byte, Extent > >
      : internal::bytea_helper
   {
      explicit parameter_traits( const std::span< const std::byte, Extent > v )
         : internal::bytea_helper( v )
      {}

   private:
      friend struct internal::direct_parameter_selector;
      using owned_text_traits = parameter_traits;
   };

   template< typename Allocator >
   struct parameter_traits< std::vector< std::byte, Allocator > >
      : internal::bytea_helper
   {
      // Some allocator pointer types prevent vector-to-span conversion on libstdc++.
      explicit parameter_traits( const std::vector< std::byte, Allocator >& v )
         : internal::bytea_helper( binary_view( v.data(), v.size() ) )
      {}

   private:
      friend struct internal::direct_parameter_selector;
      using owned_text_traits = parameter_traits;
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
      // The adapter stores the conversion result and constructs its traits in place.
      template< typename R, typename T >
      concept parameter_conversion_result = !std::same_as< R, T > && std::same_as< R, std::decay_t< R > > && parameter_type_direct< const R& >;

   }  // namespace internal

   template< typename T >
      requires requires( const T& t ) {
         { to_taopq( t ) } -> internal::parameter_conversion_result< T >;
      }
   struct parameter_traits< T >
   {
      using result_t = decltype( to_taopq( std::declval< const T& >() ) );

   private:
      using traits_t = parameter_traits< result_t >;

      // The traits can borrow the stored result, which must outlive them.
      std::conditional_t< internal::has_character_buffer< result_t >, result_t, const result_t > m_result;
      traits_t m_traits;

   public:
      static constexpr std::size_t columns = traits_t::columns;

      // Destroying m_result can require an input-owned memory resource even when m_traits owns the encoding.
      // A stored std::string keeps its borrowing traits valid and manages its own storage.
      static constexpr bool self_contained = std::same_as< result_t, std::string > || ( traits_t::self_contained && std::is_trivially_destructible_v< result_t > );

      explicit parameter_traits( const T& t ) noexcept( noexcept( result_t( to_taopq( t ) ) ) && noexcept( traits_t( m_result ) ) )
         : m_result( to_taopq( t ) ),
           m_traits( m_result )
      {}
      ~parameter_traits() = default;

      parameter_traits( const parameter_traits& ) = delete;
      parameter_traits( parameter_traits&& ) = delete;
      auto operator=( const parameter_traits& ) -> parameter_traits& = delete;
      auto operator=( parameter_traits&& ) -> parameter_traits& = delete;

      template< std::size_t I >
         requires internal::has_static_type< traits_t, I >
      [[nodiscard]] static constexpr auto type() noexcept( noexcept( traits_t::template type< I >() ) ) -> oid
      {
         return traits_t::template type< I >();
      }

      template< std::size_t I >
         requires( !internal::has_static_type< traits_t, I > )
      [[nodiscard]] constexpr auto type() const noexcept( noexcept( m_traits.template type< I >() ) ) -> oid
      {
         return m_traits.template type< I >();
      }

      template< std::size_t I >
         requires internal::has_static_value< traits_t, I >
      [[nodiscard]] static constexpr auto value() noexcept( noexcept( traits_t::template value< I >() ) ) -> const char*
      {
         return traits_t::template value< I >();
      }

      template< std::size_t I >
         requires( !internal::has_static_value< traits_t, I > )
      [[nodiscard]] constexpr auto value() const noexcept( noexcept( m_traits.template value< I >() ) ) -> const char*
      {
         return m_traits.template value< I >();
      }

      template< std::size_t I >
         requires internal::has_static_length< traits_t, I >
      [[nodiscard]] static constexpr auto length() noexcept( noexcept( traits_t::template length< I >() ) ) -> int
      {
         return traits_t::template length< I >();
      }

      template< std::size_t I >
         requires( !internal::has_static_length< traits_t, I > )
      [[nodiscard]] constexpr auto length() const noexcept( noexcept( m_traits.template length< I >() ) ) -> int
      {
         return m_traits.template length< I >();
      }

      template< std::size_t I >
         requires internal::has_static_format< traits_t, I >
      [[nodiscard]] static constexpr auto format() noexcept( noexcept( traits_t::template format< I >() ) ) -> int
      {
         return traits_t::template format< I >();
      }

      template< std::size_t I >
         requires( !internal::has_static_format< traits_t, I > )
      [[nodiscard]] constexpr auto format() const noexcept( noexcept( m_traits.template format< I >() ) ) -> int
      {
         return m_traits.template format< I >();
      }

      template< std::size_t I >
         requires( internal::has_element< traits_t, I > && internal::has_static_element< traits_t, I > )
      static constexpr void element( std::string& data ) noexcept( noexcept( traits_t::template element< I >( data ) ) )
      {
         traits_t::template element< I >( data );
      }

      template< std::size_t I >
         requires( internal::has_element< traits_t, I > && !internal::has_static_element< traits_t, I > )
      constexpr void element( std::string& data ) const noexcept( noexcept( m_traits.template element< I >( data ) ) )
      {
         m_traits.template element< I >( data );
      }

      template< std::size_t I >
         requires( internal::has_copy_to< traits_t, I > && internal::has_static_copy_to< traits_t, I > )
      static constexpr void copy_to( std::string& data ) noexcept( noexcept( traits_t::template copy_to< I >( data ) ) )
      {
         traits_t::template copy_to< I >( data );
      }

      template< std::size_t I >
         requires( internal::has_copy_to< traits_t, I > && !internal::has_static_copy_to< traits_t, I > )
      constexpr void copy_to( std::string& data ) const noexcept( noexcept( m_traits.template copy_to< I >( data ) ) )
      {
         m_traits.template copy_to< I >( data );
      }
   };

}  // namespace tao::pq

#endif
