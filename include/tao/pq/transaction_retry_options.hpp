// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_TRANSACTION_RETRY_OPTIONS_HPP
#define TAO_PQ_TRANSACTION_RETRY_OPTIONS_HPP

#include <chrono>
#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <type_traits>

#include <tao/pq/access_mode.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/isolation_level.hpp>

namespace tao::pq
{
   class transaction;

   struct transaction_retry_options
   {
      std::size_t max_attempts = 3;
      isolation_level isolation = isolation_level::default_isolation_level;
      access_mode access = access_mode::default_access_mode;
      std::function< void( std::size_t, const sql_error& ) > on_retry = {};
      std::optional< std::chrono::steady_clock::time_point > deadline = std::nullopt;
   };

   namespace internal
   {
      template< typename F >
      using retry_result = std::invoke_result_t< F&, const std::shared_ptr< transaction >& >;

      // Returning the provisional value after COMMIT must not throw.
      template< typename T >
      concept retry_value = !std::is_reference_v< T > && std::is_nothrow_constructible_v< std::remove_cv_t< T >, T&& > && std::is_nothrow_destructible_v< T >;

      template< typename F >
      concept retry_callable = std::invocable< F&, const std::shared_ptr< transaction >& > && ( std::is_void_v< retry_result< F > > || retry_value< retry_result< F > > );

   }  // namespace internal

}  // namespace tao::pq

#endif
