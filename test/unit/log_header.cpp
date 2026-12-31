// Copyright (c) 2024-2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/log.hpp>

#ifdef TAO_PQ_INTERNAL_LOG_HPP
#error "The public logging header must not include the dispatch implementation"
#endif

#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <type_traits>

namespace
{
   using connection_events = tao::pq::log::connection_t;
   using int_result = std::function< void( const tao::pq::connection&, int ) >;
   using simple_operation = tao::pq::log::connection_operation< int() >;
   static_assert( std::is_same_v< simple_operation, tao::pq::log::operation< tao::pq::log::connection_callback< void() >, int_result > > );
   using read_operation = tao::pq::log::connection_operation< int( int fd, std::size_t bytes ) >;
   static_assert( std::is_same_v< read_operation, tao::pq::log::operation< tao::pq::log::connection_callback< void( int, std::size_t ) >, int_result > > );
   static_assert( std::is_same_v< decltype( connection_events::is_busy ), simple_operation > );
   static_assert( std::is_same_v< decltype( connection_events::flush ), simple_operation > );
   static_assert( std::is_same_v< decltype( connection_events::send_flush_request ), simple_operation > );
   static_assert( std::is_same_v< decltype( connection_events::cancel ), simple_operation > );
   static_assert( std::is_same_v< decltype( connection_events::put_copy_data.before ), std::function< void( const tao::pq::connection&, std::size_t ) > > );
   static_assert( std::is_same_v< decltype( connection_events::put_copy_end.before ), std::function< void( const tao::pq::connection&, bool ) > > );
   static_assert( std::is_same_v< decltype( connection_events::set_chunk_mode.before ), std::function< void( const tao::pq::connection&, int ) > > );
   static_assert( std::is_same_v< decltype( tao::pq::log::large_object.close ), tao::pq::log::connection_operation< int( int fd ) > > );
   static_assert( std::is_same_v< decltype( tao::pq::log::large_object.read ), read_operation > );

   static_assert( std::is_same_v< decltype( connection_events::get_result ), tao::pq::log::connection_operation< const PGresult*( std::chrono::steady_clock::time_point end ) > > );

   using connection_ref = const tao::pq::connection&;
   static_assert( std::is_same_v< decltype( connection_events::timeout ), std::function< void( connection_ref ) > > );
   static_assert( std::is_same_v< decltype( connection_events::invalidated ), std::function< void( connection_ref ) > > );
   static_assert( std::is_same_v< decltype( connection_events::notification ), std::function< void( connection_ref, const tao::pq::notification& ) > > );
   static_assert( std::is_same_v< decltype( connection_events::notice ), std::function< void( connection_ref, const tao::pq::notice& ) > > );
   static_assert( std::is_same_v< decltype( connection_events::wait ), std::function< void( connection_ref, tao::pq::socket_interest, std::chrono::steady_clock::time_point ) > > );
   static_assert( std::is_same_v< decltype( connection_events::poll.before ), std::function< void( connection_ref, tao::pq::socket_interest, std::optional< std::chrono::milliseconds > ) > > );
   static_assert( std::is_same_v< decltype( connection_events::poll.result ), std::function< void( connection_ref, tao::pq::socket_interest, tao::pq::poll::status ) > > );

   using prepare_callback = std::function< void( const tao::pq::connection&, const char*, const char* ) >;
   using name_callback = std::function< void( const tao::pq::connection&, const char* ) >;
   static_assert( std::is_same_v< decltype( connection_events::send_describe_prepared ), tao::pq::log::operation< name_callback, int_result > > );
   static_assert( std::is_same_v< decltype( connection_events::send_close_prepared ), tao::pq::log::operation< name_callback, int_result > > );
   using query_callback = std::function< void( const tao::pq::connection&, const char*, int, const Oid*, const char* const*, const int*, const int* ) >;
   using prepared_callback = std::function< void( const tao::pq::connection&, const char*, int, const char* const*, const int*, const int* ) >;
   static_assert( std::is_same_v< decltype( connection_events::send_prepare ), tao::pq::log::operation< prepare_callback, int_result > > );
   static_assert( std::is_same_v< decltype( connection_events::send_query ), tao::pq::log::operation< query_callback, int_result > > );
   static_assert( std::is_same_v< decltype( connection_events::send_query_prepared ), tao::pq::log::operation< prepared_callback, int_result > > );

   // A handler taking const references would also accept mutable arguments.
   // Check the callback types themselves with const objects.
   using log_types = tao::pq::log;
   static_assert( std::is_invocable_v< decltype( log_types::connection_pool.borrow ), const tao::pq::connection_pool&, const tao::pq::connection& > );
   static_assert( std::is_invocable_v< decltype( log_types::connection.flush.before ), const tao::pq::connection& > );
   static_assert( std::is_invocable_v< decltype( log_types::connection.flush.result ), const tao::pq::connection&, int > );
   static_assert( std::is_invocable_v< decltype( log_types::connection.get_result.result ), const tao::pq::connection&, const PGresult* > );
   static_assert( std::is_invocable_v< decltype( log_types::connection.notification ), const tao::pq::connection&, const tao::pq::notification& > );
   static_assert( std::is_invocable_v< decltype( log_types::connection.notice ), const tao::pq::connection&, const tao::pq::notice& > );
   static_assert( std::is_invocable_v< decltype( log_types::transaction.commit_rolled_back ), const tao::pq::transaction& > );
   static_assert( std::is_invocable_v< decltype( log_types::transaction.commit_outcome_unknown ), const tao::pq::transaction& > );
   static_assert( std::is_invocable_v< decltype( log_types::transaction.commit_cleanup_failed ), const tao::pq::transaction& > );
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
   return ( logger.connection.flush.before && !logger.connection.flush.result ) ? 0 : 1;
}
