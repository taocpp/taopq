// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/log.hpp>

#ifdef TAO_PQ_INTERNAL_LOG_HPP
#error "The public logging header must not include the dispatch implementation"
#endif

#include <cstddef>
#include <functional>
#include <type_traits>

namespace
{
   using connection_events = tao::pq::log::connection_t;
   using simple_operation = tao::pq::log::connection_operation< int >;
   static_assert( std::is_same_v< decltype( connection_events::is_busy ), simple_operation > );
   static_assert( std::is_same_v< simple_operation, tao::pq::log::operation< connection_events::flush_t, connection_events::flush_result_t > > );
   static_assert( std::is_same_v< decltype( connection_events::cancel ), simple_operation > );
   static_assert( std::is_same_v< connection_events::put_copy_data_t, std::function< void( const tao::pq::connection&, std::size_t ) > > );
   static_assert( std::is_same_v< connection_events::put_copy_end_t, std::function< void( const tao::pq::connection&, bool ) > > );
   static_assert( std::is_same_v< connection_events::set_chunk_mode_t, std::function< void( const tao::pq::connection&, int ) > > );
   static_assert( std::is_same_v< tao::pq::log::large_object_t::operation< int, int >, decltype( connection_events::set_chunk_mode ) > );
   static_assert( std::is_same_v< decltype( tao::pq::log::large_object.read ), tao::pq::log::connection_operation< int, int, std::size_t > > );

   // A handler taking const references would also accept mutable arguments.
   // Check the callback types themselves with const objects.
   using log_types = tao::pq::log;
   static_assert( std::is_invocable_v< log_types::connection_pool_t::connection_event_t, const tao::pq::connection_pool&, const tao::pq::connection& > );
   static_assert( std::is_invocable_v< log_types::connection_t::flush_t, const tao::pq::connection& > );
   static_assert( std::is_invocable_v< log_types::connection_t::flush_result_t, const tao::pq::connection&, int > );
   static_assert( std::is_invocable_v< log_types::connection_t::get_result_result_t, const tao::pq::connection&, const PGresult* > );
   static_assert( std::is_invocable_v< log_types::connection_t::notification_t, const tao::pq::connection&, const tao::pq::notification& > );
   static_assert( std::is_invocable_v< log_types::transaction_t::commit_rolled_back_t, const tao::pq::transaction& > );
   static_assert( std::is_invocable_v< log_types::transaction_t::destructor_rollback_failed_t, const tao::pq::transaction& > );
   static_assert( std::is_invocable_v< log_types::pipeline_t::destructor_finish_failed_t, const tao::pq::pipeline& > );
   static_assert( std::is_invocable_v< log_types::table_reader_t::destructor_cleanup_failed_t, const tao::pq::table_reader& > );
   static_assert( std::is_invocable_v< log_types::table_writer_t::destructor_cleanup_failed_t, const tao::pq::table_writer& > );
   static_assert( std::is_invocable_v< decltype( log_types::large_object.read.before ), const tao::pq::connection&, int, std::size_t > );
   static_assert( std::is_invocable_v< decltype( log_types::large_object.read.result ), const tao::pq::connection&, int > );
   static_assert( std::is_invocable_v< log_types::large_object_t::destructor_close_failed_t, const tao::pq::large_object& > );

}  // namespace

auto main() -> int
{
   tao::pq::log logger;
   logger.connection.flush.before = []( const tao::pq::connection& ) {};
   return logger.connection.flush.before && !logger.connection.flush.result ? 0 : 1;
}
