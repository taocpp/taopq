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
#include <tao/pq/null.hpp>
#include <tao/pq/oid.hpp>
#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   template< typename >
   struct parameter_traits;

   namespace internal
   {
      // helper for arrays
      void array_append( std::string& buffer, std::string_view data );

      // helper for table_writer
      void table_writer_append( std::string& buffer, std::string_view data );

      // Allow for the sign, decimal point, signed exponent and terminating zero.
      template< typename T >
      inline constexpr std::size_t floating_point_buffer_size = std::numeric_limits< T >::max_digits10 + 10;

      template< typename T >
      void format_floating_point( std::span< char > buffer, T value );

      template< typename T >
      concept character_pointer = std::same_as< T, const char* > || std::same_as< T, char* >;

      template< typename T >
      concept parameter_type_has_element = requires( const parameter_traits< std::decay_t< T > >& t, std::string& s ) {
         { t.template element< 0 >( s ) } -> std::same_as< void >;
      };

   }  // namespace internal

   template< typename T >
   concept parameter_type_direct = ( !internal::character_pointer< std::decay_t< T > > || text_type< T > ) && requires( const parameter_traits< std::decay_t< T > >& t, std::string& s ) {
      { parameter_traits< std::decay_t< T > >::columns } -> std::same_as< const std::size_t& >;
      requires( parameter_traits< std::decay_t< T > >::columns > 0 );
      { parameter_traits< std::decay_t< T > >::self_contained } -> std::same_as< const bool& >;
      { t.template type< 0 >() } -> std::same_as< oid >;
      { t.template value< 0 >() } -> std::same_as< const char* >;
      { t.template length< 0 >() } -> std::same_as< int >;
      { t.template format< 0 >() } -> std::same_as< int >;
      { t.template copy_to< 0 >( s ) } -> std::same_as< void >;
   } && ( ( parameter_traits< std::decay_t< T > >::columns >= 2 ) || internal::parameter_type_has_element< T > );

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
      const std::span< const std::byte, Extent > m_v;

   public:
      explicit parameter_traits( const std::span< const std::byte, Extent > v ) noexcept
         : m_v( v )
      {}

      static constexpr std::size_t columns = 1;
      static constexpr bool self_contained = false;

      template< std::size_t I >
      [[nodiscard]] static constexpr auto type() noexcept -> oid
      {
         return oid::bytea;
      }

      template< std::size_t I >
      [[nodiscard]] constexpr auto value() const noexcept -> const char*
      {
         return m_v.empty() ? "" : reinterpret_cast< const char* >( m_v.data() );
      }

      template< std::size_t I >
      [[nodiscard]] constexpr auto length() const -> int
      {
         return internal::checked_parameter_length( m_v.size() );
      }

      template< std::size_t I >
      [[nodiscard]] static constexpr auto format() noexcept -> int
      {
         return 1;
      }

      template< std::size_t I >
      void element( std::string& data ) const
      {
         // generate bytea hex format
         constexpr char hex[] = "0123456789abcdef";
         auto pos = data.size();
         data.resize_and_overwrite( pos + 3 + ( 2 * m_v.size() ), [ & ]( char* buf, std::size_t buf_size ) noexcept {
            buf[ pos++ ] = '\\';
            buf[ pos++ ] = '\\';
            buf[ pos++ ] = 'x';
            for( const auto c : m_v ) {
               const auto byte = std::to_integer< unsigned char >( c );
               buf[ pos++ ] = hex[ byte >> 4 ];
               buf[ pos++ ] = hex[ byte & 15 ];
            }
            return buf_size;
         } );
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

   // Both adapters return by value. Include any copy from a reference in noexcept.
   // default free function to detect member function to_taopq()
   [[nodiscard]] auto to_taopq( const auto& t ) noexcept( noexcept( auto( t.to_taopq() ) ) )
      requires requires { t.to_taopq(); }
   {
      return t.to_taopq();
   }

   // default free function to detect bind<T>::to_taopq()
   template< typename T >
   [[nodiscard]] auto to_taopq( const T& t ) noexcept( noexcept( auto( bind< T >::to_taopq( t ) ) ) )
      requires requires { bind< T >::to_taopq( t ); }
   {
      return bind< T >::to_taopq( t );
   }

   // note: calls to to_taopq are unqualified to enable ADL

   namespace internal
   {
      template< typename T >
      struct parameter_holder
      {
         using result_t = decltype( to_taopq( std::declval< const T& >() ) );
         const result_t result;

         explicit parameter_holder( const T& t ) noexcept( noexcept( result_t( to_taopq( t ) ) ) )
            : result( to_taopq( t ) )
         {}
      };

   }  // namespace internal

   template< typename T >
      requires requires( const T& t ) { to_taopq( t ); }
   struct parameter_traits< T >
      : private internal::parameter_holder< T >,
        public parameter_traits< typename internal::parameter_holder< T >::result_t >
   {
      using typename internal::parameter_holder< T >::result_t;

      // Storing a conversion result by value does not extend the lifetime of a view.
      static constexpr bool self_contained = parameter_traits< result_t >::self_contained || std::same_as< result_t, std::string > || std::same_as< result_t, binary >;

      explicit parameter_traits( const T& t ) noexcept( noexcept( internal::parameter_holder< T >( t ),
                                                                  parameter_traits< result_t >( internal::parameter_holder< T >::result ) ) )
         : internal::parameter_holder< T >( t ),
           parameter_traits< result_t >( internal::parameter_holder< T >::result )
      {}
   };

}  // namespace tao::pq

#endif
