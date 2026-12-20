// Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_INTERNAL_RESIZE_UNINITIALIZED_HPP
#define TAO_PQ_INTERNAL_RESIZE_UNINITIALIZED_HPP

#include <cstddef>
#include <utility>
#include <vector>

namespace tao::pq::internal
{
   // the below uses a hack to call private member functions of a class, described here:
   // https://github.com/facebook/folly/blob/master/folly/memory/UninitializedMemoryHacks.h

   namespace  // NOLINT(google-build-namespaces)
   {
      struct odr_helper;

#if defined( _LIBCPP_VECTOR )

      void resize_uninitialized_proxy( std::vector< std::byte >& v, const std::size_t n ) noexcept;

      template< typename T, auto M >
      struct vector_proxy
      {
         friend void resize_uninitialized_proxy( T& v, const std::size_t n ) noexcept
         {
            // v.__end_ = v.data() + n;
            v.*M = v.data() + n;

#if !defined( _LIBCPP_HAS_NO_ASAN ) && defined( __has_feature )
#if __has_feature( address_sanitizer )
            __sanitizer_annotate_contiguous_container( v.data(),
                                                       v.data() + v.capacity(),
                                                       v.data() + v.size(),
                                                       v.data() + n );
#endif
#endif
         }
      };

      template struct vector_proxy< std::vector< std::byte >, &std::vector< std::byte >::__end_ >;

#elif defined( _GLIBCXX_VECTOR )

      void resize_uninitialized_proxy( std::vector< std::byte >& v, const std::size_t n ) noexcept;

      template< typename T, typename B, auto Mimpl, auto Mfinish >
      struct vector_proxy
      {
         friend void resize_uninitialized_proxy( T& v, const std::size_t n ) noexcept
         {
            // v._M_impl._M_finish = v.data() + n;
            reinterpret_cast< B& >( v ).*Mimpl.*Mfinish = v.data() + n;
         }
      };

      template struct vector_proxy< std::vector< std::byte >,
                                    std::vector< std::byte >::_Base,
                                    &std::vector< std::byte >::_M_impl,
                                    &decltype( std::declval< std::vector< std::byte > >()._M_impl )::_M_finish >;

#elif defined( _MSC_VER )

      void resize_uninitialized_proxy( std::vector< std::byte >& v, const std::size_t n ) noexcept;

      template< typename T, auto Mypair, auto Myval2, auto Mylast >
      struct vector_proxy
      {
         friend void resize_uninitialized_proxy( T& v, const std::size_t n ) noexcept
         {
            // v._Mypair._Myval2._Mylast = v.data() + n;
            v.*Mypair.*Myval2.*Mylast = v.data() + n;
         }
      };

      template struct vector_proxy< std::vector< std::byte >,
                                    &std::vector< std::byte >::_Mypair,
                                    &decltype( std::declval< std::vector< std::byte > >()._Mypair )::_Myval2,
                                    &decltype( std::declval< std::vector< std::byte > >()._Mypair._Myval2 )::_Mylast >;

#else

      // generic version

      struct no_init_byte
      {
         std::byte b;
         no_init_byte() noexcept {}  // NOLINT(modernize-use-equals-default)
      };

      static_assert( sizeof( std::vector< std::byte > ) == sizeof( std::vector< no_init_byte > ) );
      static_assert( alignof( std::vector< std::byte > ) == alignof( std::vector< no_init_byte > ) );

      inline void resize_uninitialized_proxy( std::vector< std::byte >& v, const std::size_t n ) noexcept
      {
         // undefined behaviour?
         reinterpret_cast< std::vector< no_init_byte >& >( v ).resize( n );
      }

#endif

   }  // namespace

   template< typename = odr_helper >
   void resize_uninitialized( std::vector< std::byte >& v, const std::size_t n )
   {
      if( n <= v.size() ) {
         v.resize( n );
      }
      else {
         if( n > v.capacity() ) {
            v.reserve( n );
         }
         internal::resize_uninitialized_proxy( v, n );
      }
   }

}  // namespace tao::pq::internal

#endif
