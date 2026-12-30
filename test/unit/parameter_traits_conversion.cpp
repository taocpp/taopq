// Copyright (c) 2023-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include "utils/macros.hpp"
#include "utils/parameter_traits.hpp"
#include "utils/parameter_types.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <memory_resource>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <vector>

#include <tao/pq/bind.hpp>
#include <tao/pq/parameter_traits.hpp>
#include <tao/pq/parameter_traits_optional.hpp>
#include <tao/pq/parameter_traits_tuple.hpp>

namespace example
{
   struct unsupported
   {};

   struct recursive_conversion
   {
      auto to_taopq() const -> recursive_conversion;
   };

   struct mutable_member
   {
      auto to_taopq() -> int;
   };

   struct rvalue_member
   {
      auto to_taopq() && -> int;
   };

   struct overloaded_member
   {
      auto to_taopq() & -> int = delete;
      auto to_taopq() && -> int = delete;

      auto to_taopq() const& -> int
      {
         return 42;
      }
   };

   struct mutable_free
   {};

   auto to_taopq( mutable_free& ) -> int;

   struct mutable_bind
   {};

   struct hidden_friend
   {
      int value;

      friend auto to_taopq( const hidden_friend& input ) -> int
      {
         return input.value;
      }
   };

   struct late_overload
   {};

   struct explicit_copy
   {
      explicit explicit_copy( const explicit_copy& ) noexcept;
      auto to_taopq() const -> int;
   };

   struct private_copy
   {
      auto to_taopq() const -> int;

   private:
      private_copy( const private_copy& );
   };

   struct move_only
   {
      move_only() = default;
      move_only( move_only&& ) noexcept = default;
      auto to_taopq() const -> int;
   };

   template< typename T >
   struct member_result
   {
      auto to_taopq() const noexcept -> T;
   };

   template< typename T >
   struct bound_result
   {};

   template< typename T >
   struct free_result
   {
      T value;
   };

   template< typename T >
   auto to_taopq( const free_result< T >& input ) -> T
   {
      return input.value;
   }
}  // namespace example

namespace tao::pq
{
   // Ordinary lookup in parameter_traits sees only declarations visible at template definition.
   auto to_taopq( const example::late_overload& ) -> int;
}  // namespace tao::pq

template<>
struct tao::pq::bind< example::mutable_bind >
{
   static auto to_taopq( example::mutable_bind& ) -> int;
};

template< typename T >
struct tao::pq::bind< example::bound_result< T > >
{
   static auto to_taopq( const example::bound_result< T >& ) noexcept -> T;
};

namespace
{
   using namespace tao::pq::test;
   using example::converted;
   using example::free_result;
   using example::unsupported;
   using tao::pq::oid;
   using tao::pq::parameter_traits;
   using tao::pq::parameter_type;

   // All three customization paths receive a const lvalue, even for mutable inputs.
   static_assert( check_argument< example::mutable_member&, calls{} >() );
   static_assert( check_argument< example::rvalue_member, calls{} >() );
   static_assert( check_argument< example::mutable_free&, calls{} >() );
   static_assert( check_argument< example::mutable_bind&, calls{} >() );
   static_assert( check_scalar_arguments< example::overloaded_member >() );
   static_assert( check_scalar_arguments< example::bound_result< int > >() );
   static_assert( check_scalar_arguments< free_result< int > >() );
   static_assert( check_scalar_arguments< example::hidden_friend >() );

   // A qualified call can find this overload, but ADL for the application type cannot.
   static_assert( std::same_as< decltype( tao::pq::to_taopq( example::late_overload{} ) ), int > );
   static_assert( check_argument< example::late_overload, calls{} >() );

   template< template< typename > typename Adapter >
   consteval auto check_conversion_result() -> bool
   {
      static_assert( !parameter_type< Adapter< unsupported > > );
      static_assert( !parameter_type< Adapter< std::tuple< int, unsupported > > > );
      static_assert( !parameter_type< Adapter< example::rvalue_only > > );
      static_assert( !parameter_type< Adapter< tao::pq::parameter<> > > );
      using invalid = Adapter< const example::immovable& >;
      static_assert( !requires( const invalid& input ) { tao::pq::to_taopq( input ); } );
      static_assert( check_argument< invalid, calls{} >() );
      static_assert( !parameter_type< std::optional< invalid > > );
      static_assert( !parameter_type< std::tuple< int, invalid > > );
      static_assert( !parameter_type< std::vector< invalid > > );
      static_assert( !parameter_type< Adapter< const example::private_copy& > > );
      static_assert( !parameter_type< Adapter< const example::explicit_copy& > > );
      static_assert( parameter_type< Adapter< const std::string& > > );
      static_assert( !noexcept( tao::pq::to_taopq( Adapter< const std::string& >{} ) ) );
      static_assert( parameter_type< Adapter< example::move_only&& > > );
      static_assert( noexcept( tao::pq::to_taopq( Adapter< example::move_only&& >{} ) ) );
      static_assert( parameter_type< Adapter< example::immovable > > );
      static_assert( noexcept( tao::pq::to_taopq( Adapter< example::immovable >{} ) ) );
      return true;
   }

   static_assert( check_conversion_result< example::member_result >() );
   static_assert( check_conversion_result< example::bound_result >() );

   static_assert( check_parameter_adapter< example::bound_result< int > >() );
   static_assert( check_parameter_adapter< converted< std::tuple< std::string, int > > >() );
   static_assert( check_parameter_adapter< example::bound_result< converted< std::string > > >() );
   static_assert( check_parameter_adapter< std::optional< converted< std::string > > >() );
   // Assignment to a tuple of references can write through to the caller's inputs.
   static_assert( check_parameter_adapter< converted< std::tuple< int& > > >() );

   using pmr_bytes = std::pmr::vector< std::byte >;
   static_assert( parameter_traits< converted< int > >::self_contained );
   static_assert( parameter_traits< pmr_bytes >::self_contained );
   static_assert( !parameter_traits< converted< std::vector< std::byte > > >::self_contained );
   static_assert( !parameter_traits< converted< pmr_bytes > >::self_contained );
   static_assert( !parameter_traits< converted< std::tuple< int, pmr_bytes > > >::self_contained );

   static_assert( !parameter_type< example::recursive_conversion > );
   static_assert( !parameter_type< free_result< unsupported > > );
   static_assert( !parameter_type< free_result< const int& > > );
   static_assert( !parameter_type< free_result< const std::string > > );

   struct throwing_copy
   {
      bool fail = true;

      throwing_copy() = default;

      // Direct initialization prefers this constructor. Returning by value ignores it.
      explicit throwing_copy( throwing_copy& ) noexcept = default;

      // An unconditional throw makes MSVC flag the rest of the conversion as unreachable (C4702).
      throwing_copy( const throwing_copy& other )
         : fail( other.fail )
      {
         if( fail ) {
            throw std::bad_alloc();
         }
      }

      [[nodiscard]] auto to_taopq() const noexcept -> int
      {
         return 42;
      }
   };

   struct view_parameter
   {
      std::string text;

      [[nodiscard]] auto to_taopq() const noexcept -> std::string_view
      {
         return text;
      }
   };

   void check_chained_conversion()
   {
      struct source
      {
         auto to_taopq() const noexcept -> example::immovable
         {
            return example::immovable( 42 );
         }
      };
      static_assert( noexcept( parameter_traits< source >( source{} ) ) );
      static_assert( check_parameter_adapter< source >() );
      check_plain_text( source{}, "42" );
   }

   void check_owned_strings()
   {
      using text = converted< std::string >;
      static_assert( check_scalar_arguments< text >() );
      static_assert( check_parameter_adapter< text >() );
      static_assert( check_text_traits< text, oid::invalid, true >() );
      static_assert( check_forwarding< text, 0, std::string >() );
      static_assert( !std::is_base_of_v< parameter_traits< std::string >, parameter_traits< text > > );
      static_assert( check_text_traits< view_parameter, oid::invalid, true >() );
      static_assert( parameter_traits< std::optional< view_parameter > >::self_contained );
      static_assert( !std::is_nothrow_constructible_v< parameter_traits< view_parameter >, const view_parameter& > );

      // Both encodings must outlive the source, including a view into its string.
      const parameter_traits< text > saved( text{ R"(\N)" } );
      const parameter_traits< view_parameter > view( view_parameter{ "NULL" } );
      check_column< 0 >( saved, column{ oid::invalid, 0, 0, R"(\N)", R"(\\N)" } );
      check_element( saved, R"("\\N")" );
      check_column< 0 >( view, literal_null[ 0 ] );
      check_element( view, R"("NULL")" );
      check_invalid_text( text{ std::string( "a\0b", 3 ) } );
      check_invalid_text( view_parameter{ std::string( "a\0b", 3 ) } );
   }

   template< template< typename > typename Reference >
   void check_reference()
   {
      using input = Reference< const std::string >;
      using traits = parameter_traits< input >;
      static_assert( std::same_as< typename traits::result_t, std::string > );
      static_assert( check_text_traits< input, oid::invalid, true >() );
      std::string text = "NULL";
      const traits snapshot( input{ text } );
      text.clear();
      check_column< 0 >( snapshot, literal_null[ 0 ] );
      check_element( snapshot, R"("NULL")" );

      // Array references are checked before decay. The resulting pointer still borrows.
      static_assert( !parameter_type< Reference< const char[] > > );
      static_assert( !parameter_type< Reference< volatile char[ 4 ] > > );
      const char valid[] = "NULL";
      static_assert( std::same_as< decltype( tao::pq::to_taopq( Reference< decltype( valid ) >{ valid } ) ), const char* > );
      static_assert( !noexcept( tao::pq::to_taopq( Reference< decltype( valid ) >{ valid } ) ) );
      check_encoding( Reference< decltype( valid ) >{ valid }, literal_null, R"("NULL")" );

      using buffer = Reference< char[ 8 ] >;
      static_assert( std::same_as< typename parameter_traits< buffer >::result_t, char* > );
      static_assert( check_text_traits< buffer, oid::invalid, false >() );
      char value[ 8 ] = "NULL";
      TEST_ASSERT( parameter_traits< buffer >( buffer{ value } ).template value< 0 >() == value );
      check_encoding( buffer{ value }, literal_null, R"("NULL")" );
      check_invalid_text( Reference< const char[ 8 ] >{ value } );
      const char* missing = nullptr;
      static_assert( noexcept( tao::pq::to_taopq( Reference< decltype( missing ) >{ missing } ) ) );
      check_encoding( Reference< decltype( missing ) >{ missing }, untyped_null, "NULL" );
   }

   template< template< typename > typename Reference >
   void check_copy_failure()
   {
      throwing_copy original;
      const Reference< throwing_copy > ref{ original };
      static_assert( noexcept( tao::pq::to_taopq( original ) ) );
      static_assert( !noexcept( tao::pq::to_taopq( ref ) ) );
      static_assert( !noexcept( parameter_traits< Reference< throwing_copy > >( ref ) ) );
      tao::pq::parameter< 2 > params( 1 );
      try {
         params.bind( ref );
         TEST_FAILED;
      }
      catch( const std::bad_alloc& ) {
         TEST_ASSERT( params.size() == 1 );
      }
      original.fail = false;
      params.bind( ref );
      TEST_ASSERT( params.size() == 2 );
   }

   void check_static_access()
   {
      using input = converted< tao::pq::null_t >;
      using traits = parameter_traits< input >;
      static_assert( check_single_component< converted, tao::pq::null_t >() );
      static_assert( !std::is_nothrow_constructible_v< traits, const input& > );
      static_assert( ( traits::value< 0 >() == nullptr ) && ( traits::length< 0 >() == 0 ) );
      std::string data;
      static_assert( !noexcept( traits::element< 0 >( data ) ) && !noexcept( traits::copy_to< 0 >( data ) ) );
      check_encoding( input{ tao::pq::null }, untyped_null, "NULL" );

      using wrapped_oid = converted< std::tuple< oid > >;
      static_assert( parameter_traits< wrapped_oid >::type< 0 >() == oid::oid );
      static_assert( parameter_traits< std::vector< wrapped_oid > >::type< 0 >() == oid::oid_array );
      check_plain_text( wrapped_oid{ { oid::int4 } }, "23", oid::oid );
   }

   void check_composite()
   {
      using input = converted< example::mixed >;
      static_assert( check_parameter_adapter< input >() );
      static_assert( check_single_component< converted, example::mixed >() );
      static_assert( check_argument< const input&, sql_only_calls, 2 >() );
      static_assert( check_array< input, false >() );
      check_encoding( input{ {} }, mixed_columns );

      // A free function must return a value, but that value can contain references.
      using fields = std::tuple< const example::mixed&, const std::string& >;
      using row = free_result< fields >;
      static_assert( check_parameter_adapter< row >() );
      static_assert( check_single_component< free_result, fields >() );
      static_assert( check_argument< const row&, sql_only_calls, 3 >() );
      static_assert( !parameter_traits< row >::self_contained );
      const example::mixed bytes;
      const std::string name = "NULL";
      const row value{ std::tie( bytes, name ) };
      TEST_ASSERT( parameter_traits< row >( value ).value< 2 >() == name.c_str() );
      check_encoding( value, std::array{ mixed_columns[ 0 ], mixed_columns[ 1 ], literal_null[ 0 ] } );
   }

   void check_access()
   {
      example::overloaded_member input_value;
      check_plain_text( input_value, "42" );
      check_plain_text( example::overloaded_member{}, "42" );
      check_plain_text( example::hidden_friend{ 42 }, "42" );
      check_plain_text( converted< example::const_input >{}, "42" );
      using buffers = std::array< char[ 4 ], 1 >;
      using input = converted< std::tuple< buffers > >;
      buffers data{ "ab" };
      check_encoding( input{ std::tuple{ data } }, std::array{ plain_text_column( R"({"ab"})" ) }, R"("{\"ab\"}")" );
      data.front()[ 2 ] = data.front()[ 3 ] = 'c';
      check_invalid_text( input{ std::tuple{ data } } );
   }
}  // namespace

auto main() -> int
{
   check_chained_conversion();
   check_owned_strings();
   check_reference< example::member_reference >();
   check_reference< example::bound_reference >();
   check_copy_failure< example::member_reference >();
   check_copy_failure< example::bound_reference >();
   check_static_access();
   check_composite();
   check_access();
   tao::pq::test::check_number_serialization< example::converted >();
}
