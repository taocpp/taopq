// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/log.hpp>

#ifdef TAO_PQ_INTERNAL_LOG_HPP
#error "The public logging header must not include the dispatch implementation"
#endif

#include <chrono>
#include <cstddef>
#include <functional>
#include <type_traits>

namespace
{
   using connection_events = tao::pq::log::connection_t;
   using simple_operation = tao::pq::log::connection_operation< int() >;
   static_assert( std::is_same_v< simple_operation, tao::pq::log::operation< connection_events::callback_t, connection_events::int_result_t > > );
   using read_operation = tao::pq::log::connection_operation< int( int fd, std::size_t bytes ) >;
   static_assert( std::is_same_v< read_operation, tao::pq::log::operation< tao::pq::log::connection_callback< int, std::size_t >, connection_events::int_result_t > > );
   static_assert( std::is_same_v< decltype( connection_events::is_busy ), simple_operation > );
   static_assert( std::is_same_v< decltype( connection_events::flush ), simple_operation > );
   static_assert( std::is_same_v< decltype( connection_events::cancel ), simple_operation > );
   static_assert( std::is_same_v< decltype( connection_events::put_copy_data.before ), std::function< void( const tao::pq::connection&, std::size_t ) > > );
   static_assert( std::is_same_v< decltype( connection_events::put_copy_end.before ), std::function< void( const tao::pq::connection&, bool ) > > );
   static_assert( std::is_same_v< decltype( connection_events::set_chunk_mode.before ), std::function< void( const tao::pq::connection&, int ) > > );
   static_assert( std::is_same_v< decltype( tao::pq::log::large_object.close ), tao::pq::log::connection_operation< int( int fd ) > > );
   static_assert( std::is_same_v< decltype( tao::pq::log::large_object.read ), read_operation > );

   static_assert( std::is_same_v< decltype( connection_events::get_result ), tao::pq::log::connection_operation< const PGresult*( std::chrono::steady_clock::time_point end ) > > );
   static_assert( std::is_same_v< decltype( connection_events::timeout ), decltype( connection_events::invalidated ) > );
   static_assert( std::is_same_v< decltype( connection_events::send_query.result ), decltype( connection_events::flush.result ) > );

   // A handler taking const references would also accept mutable arguments.
   // Check the callback types themselves with const objects.
   using log_types = tao::pq::log;
   static_assert( std::is_invocable_v< decltype( log_types::connection_pool.borrow ), const tao::pq::connection_pool&, const tao::pq::connection& > );
   static_assert( std::is_invocable_v< decltype( log_types::connection.flush.before ), const tao::pq::connection& > );
   static_assert( std::is_invocable_v< decltype( log_types::connection.flush.result ), const tao::pq::connection&, int > );
   static_assert( std::is_invocable_v< decltype( log_types::connection.get_result.result ), const tao::pq::connection&, const PGresult* > );
   static_assert( std::is_invocable_v< decltype( log_types::connection.notification ), const tao::pq::connection&, const tao::pq::notification& > );
   static_assert( std::is_invocable_v< decltype( log_types::transaction.commit_rolled_back ), const tao::pq::transaction& > );
   static_assert( std::is_invocable_v< decltype( log_types::transaction.destructor_rollback_failed ), const tao::pq::transaction& > );
   static_assert( std::is_invocable_v< decltype( log_types::pipeline.destructor_finish_failed ), const tao::pq::pipeline& > );
   static_assert( std::is_invocable_v< decltype( log_types::table_reader.destructor_cleanup_failed ), const tao::pq::table_reader& > );
   static_assert( std::is_invocable_v< decltype( log_types::table_writer.destructor_cleanup_failed ), const tao::pq::table_writer& > );
   static_assert( std::is_invocable_v< decltype( log_types::large_object.read.before ), const tao::pq::connection&, int, std::size_t > );
   static_assert( std::is_invocable_v< decltype( log_types::large_object.read.result ), const tao::pq::connection&, int > );
   static_assert( std::is_invocable_v< decltype( log_types::large_object.destructor_close_failed ), const tao::pq::large_object& > );

}  // namespace

auto main() -> int
{
   tao::pq::log logger;
   logger.connection.flush.before = []( const tao::pq::connection& ) {};
   return logger.connection.flush.before && !logger.connection.flush.result ? 0 : 1;
}
