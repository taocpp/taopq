// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/nonblocking_copy.hpp>

#include <cassert>
#include <format>
#include <stdexcept>
#include <utility>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/copy_parser.hpp>
#include <tao/pq/internal/copy_reader_buffer.hpp>
#include <tao/pq/internal/native_result.hpp>
#include <tao/pq/internal/nonblocking_guard.hpp>
#include <tao/pq/internal/recursion_guard.hpp>

#include "internal/exclusive_operation.hpp"

namespace tao::pq
{
   namespace internal
   {
      enum class copy_read_mode
      {
         typed,
         raw,
         drain
      };

      class copy_operation final
      {
         enum class phase
         {
            initial,
            starting,
            ready,
            reading_end,
            committing,
            aborting,
            finished
         };

         std::shared_ptr< transaction > m_guard;
         exclusive_operation m_access;
         const bool m_reader;
         phase m_phase = phase::initial;
         bool m_write = true;
         bool m_draining = false;
         bool m_end_sent = false;
         native_result m_result;
         // Points into output only after serialization succeeds.
         std::string_view m_pending;
         std::size_t m_queued = 0;

         // A conditional expression makes MSVC require a move of the immovable guard (C2280).
         [[nodiscard]] auto release_access() noexcept -> nonblocking_guard
         {
            if( m_access.active() ) {
               return m_access.release();
            }
            // Conversion can fail before successful submission activates COPY.
            return nonblocking_guard( m_guard->connection() );
         }

         void release() noexcept
         {
            const auto cleanup = release_access();
            m_phase = phase::finished;
            m_result.reset();
            m_pending = {};
            std::string().swap( output );
            m_guard.reset();
         }

         void abandon() noexcept
         {
            if( m_access.active() ) {
               m_access.get().invalidate();
            }
            if( m_guard ) {
               release();
            }
         }

         [[noreturn]] void throw_phase_error() const
         {
            switch( m_phase ) {
               case phase::initial:
               case phase::starting:
                  throw std::logic_error( "COPY startup incomplete, call poll() until it returns true" );
               case phase::ready:
               case phase::reading_end:
                  if( m_draining ) {
                     throw std::logic_error( "COPY reader is draining, continue with try_drain()" );
                  }
                  if( m_phase == phase::reading_end ) {
                     throw std::logic_error( "COPY reader is awaiting the final response, repeat the read" );
                  }
                  throw std::logic_error( "COPY insertion pending, call poll() until it returns true before inserting again" );
               case phase::committing:
                  throw std::logic_error( "COPY commit in progress, continue with try_commit()" );
               case phase::aborting:
                  throw std::logic_error( "COPY abort in progress, continue with try_abort()" );
               case phase::finished:
                  throw std::logic_error( "COPY transfer already finished" );
            }
            std::unreachable();
         }

         void check_active() const
         {
            if( !m_access.active() ) {
               throw_phase_error();
            }
            if( m_access.get().m_dispatching || row.m_busy ) {
               throw std::logic_error( "recursive COPY operation" );
            }
         }

         template< typename F >
         auto transfer( F action )
         {
            const recursion_guard busy( row.m_busy, "recursive COPY operation" );
            try {
               if( !m_access.get().is_open() ) {
                  throw connection_error( "connection closed during COPY" );
               }
               return action();
            }
            catch( ... ) {
               abandon();
               throw;
            }
         }

         void consume()
         {
            auto& c = m_access.get();
            c.consume_input_impl( m_result.get() );
            c.dispatch_notifications_impl( connection::notification_delivery::automatic );
         }

         // Return false only after checking buffered input and attempting one socket read.
         auto response( const bool starting ) -> bool
         {
            auto& c = m_access.get();
            bool consumed = false;
            while( true ) {
               if( !m_result && c.read_native_result( m_result, nullptr ) ) {
                  if( !m_result ) {
                     throw pq::error( "missing COPY response" );
                  }
                  const auto status = PQresultStatus( m_result.get() );
                  if( starting && ( status == ( m_reader ? PGRES_COPY_OUT : PGRES_COPY_IN ) ) ) {
                     return true;
                  }
                  if( ( status != PGRES_COMMAND_OK ) && ( status != PGRES_FATAL_ERROR ) && !( starting && ( ( status == PGRES_EMPTY_QUERY ) || ( status == PGRES_TUPLES_OK ) ) ) ) {
                     if( starting && ( status == PGRES_COPY_IN ) ) {
                        throw pq::error( "COPY reader requires COPY TO STDOUT, got COPY FROM STDIN, connection closed" );
                     }
                     if( starting && ( status == PGRES_COPY_OUT ) ) {
                        throw pq::error( "COPY writer requires COPY FROM STDIN, got COPY TO STDOUT, connection closed" );
                     }
                     throw pq::error( "unexpected COPY response, connection closed" );
                  }
               }
               if( m_result && c.complete_response( m_result, nullptr ) ) {
                  return true;
               }
               if( consumed ) {
                  return false;
               }
               consume();
               consumed = true;
            }
         }

         auto startup() -> bool
         {
            if( m_write ) {
               m_write = !m_access.get().try_flush_impl( m_result.get() );
            }
            if( !response( true ) ) {
               return false;
            }
            const auto result = std::move( m_result );
            const auto status = PQresultStatus( result.get() );
            if( status != ( m_reader ? PGRES_COPY_OUT : PGRES_COPY_IN ) ) {
               release();
               if( status == PGRES_FATAL_ERROR ) {
                  throw_sqlstate( result.get() );
               }
               throw pq::error( m_reader ? "COPY reader requires COPY TO STDOUT" : "COPY writer requires COPY FROM STDIN" );
            }
            row.m_columns = PQnfields( result.get() );
            row.m_binary = ( PQbinaryTuples( result.get() ) != 0 );
            if( m_reader && !row.m_binary ) {
               row.m_fields = std::make_unique_for_overwrite< const char*[] >( row.m_columns );
            }
            m_write = false;
            m_phase = phase::ready;
            return true;
         }

         auto finish() -> std::optional< std::size_t >
         {
            if( !response( false ) ) {
               return std::nullopt;
            }
            const auto result = std::move( m_result );
            const bool aborting = ( m_phase == phase::aborting );
            // The response is complete. Release before throwing so abandon() skips invalidation.
            release();
            if( aborting ) {
               check_copy_abort( result.get() );
               // try_abort() needs an engaged optional to signal completion. The count is unused.
               return 0;
            }
            return check_copy_result( result.get() );
         }

         auto send_pending() -> bool
         {
            // Bound libpq buffering even if it accepts more data while the socket is full.
            constexpr auto limit = connection::copy_chunk_size;
            while( !m_pending.empty() ) {
               const auto chunk = m_pending.substr( 0, limit - m_queued );
               const auto size = chunk.size();
               if( !m_access.get().try_put_copy_data( chunk ) ) {
                  m_write = true;
                  return false;
               }
               m_pending.remove_prefix( size );
               m_queued += size;
               if( m_queued == limit ) {
                  m_queued = 0;
                  m_write = !m_access.get().try_flush_impl();
                  if( m_write ) {
                     return false;
                  }
               }
            }
            return true;
         }

         auto resume_write() -> bool
         {
            if( m_write ) {
               consume();
               m_write = !m_access.get().try_flush_impl();
               if( m_write ) {
                  return false;
               }
               m_queued = 0;
            }
            return send_pending();
         }

      public:
         copy_reader_buffer row;
         std::string output;

         copy_operation( const std::shared_ptr< transaction >& guard, const bool reader ) noexcept
            : m_guard( guard ),
              m_reader( reader )
         {
            row.m_busy = false;
         }

         ~copy_operation()
         {
            assert( !row.m_busy );
            abandon();
         }

         copy_operation( const copy_operation& ) = delete;
         copy_operation( copy_operation&& ) = delete;
         void operator=( const copy_operation& ) = delete;
         void operator=( copy_operation&& ) = delete;

         auto guard() const noexcept -> transaction&
         {
            return *m_guard;
         }

         void activate() noexcept
         {
            m_access.acquire( m_guard->connection(), connection::exclusive_operation_kind::copy );
            m_phase = phase::starting;
         }

         static auto get( const std::unique_ptr< copy_operation >& op ) -> copy_operation&
         {
            if( !op ) {
               throw std::logic_error( "empty COPY handle" );
            }
            return *op;
         }

         auto interest() const -> socket_interest
         {
            check_active();
            return { m_access.get().socket(), true, m_write };
         }

         auto columns() const -> std::size_t
         {
            if( m_phase == phase::starting ) {
               throw_phase_error();
            }
            return row.m_columns;
         }

         auto poll() -> bool
         {
            check_active();
            if( m_phase == phase::starting ) {
               return transfer( [ this ] { return startup(); } );
            }
            if( ( m_phase != phase::ready ) || m_draining ) {
               throw_phase_error();
            }
            return transfer( [ this ] { return m_reader || resume_write(); } );
         }

         auto read( const copy_read_mode mode ) -> std::optional< std::string_view >
         {
            check_active();
            const bool drain = ( mode == copy_read_mode::drain );
            if( ( ( m_phase != phase::ready ) && ( m_phase != phase::reading_end ) ) || ( m_draining && !drain ) ) {
               throw_phase_error();
            }
            if( mode == copy_read_mode::typed ) {
               row.require_text();
            }
            m_draining = drain;
            row.clear_buffer();
            return transfer( [ this ]() -> std::optional< std::string_view > {
               bool consumed = false;
               while( m_phase == phase::ready ) {
                  const auto size = m_access.get().try_get_copy_data( row.m_buffer );
                  if( !size ) {
                     if( consumed ) {
                        return std::nullopt;
                     }
                     consume();
                     consumed = true;
                  }
                  else if( *size == 0 ) {
                     m_phase = phase::reading_end;
                  }
                  else if( !m_draining ) {
                     row.m_buffer_size = *size;
                     return std::string_view( row.m_buffer.get(), *size );
                  }
               }
               if( !finish() ) {
                  return std::nullopt;
               }
               // An engaged empty view signals completion. std::nullopt means more input is needed.
               return std::string_view{};
            } );
         }

         auto parse() -> bool
         {
            // Release can run callbacks before the finishing operation returns.
            if( ( m_phase == phase::finished ) && !row.m_busy ) {
               return false;
            }
            check_active();
            return row.parse_if_buffered();
         }

         auto check_insert( const std::optional< std::size_t > columns ) const -> connection&
         {
            check_active();
            if( ( m_phase != phase::ready ) || m_write || !m_pending.empty() ) {
               throw_phase_error();
            }
            if( columns ) {
               if( row.m_binary ) {
                  throw std::logic_error( "cannot insert typed rows into binary COPY, use insert_raw()" );
               }
               if( *columns != row.m_columns ) {
                  throw std::invalid_argument( std::format( "COPY expected {} columns, got {}", row.m_columns, *columns ) );
               }
            }
            return m_access.get();
         }

         void submit()
         {
            m_pending = output;
            transfer( [ this ] { return send_pending(); } );
         }

         auto end_write( const bool abort ) -> std::optional< std::size_t >
         {
            check_active();
            const auto requested = abort ? phase::aborting : phase::committing;
            if( m_phase == phase::ready ) {
               m_phase = requested;
               if( abort ) {
                  m_pending = {};
               }
            }
            if( m_phase != requested ) {
               throw_phase_error();
            }
            return transfer( [ this, abort ]() -> std::optional< std::size_t > {
               if( !resume_write() ) {
                  return std::nullopt;
               }
               if( !m_end_sent ) {
                  if( !m_access.get().try_put_copy_end( abort ? "COPY FROM aborted" : nullptr ) ) {
                     m_write = true;
                     return std::nullopt;
                  }
                  // A pending flush must resume without sending the COPY end marker again.
                  m_end_sent = true;
                  m_write = !m_access.get().try_flush_impl();
                  if( m_write ) {
                     return std::nullopt;
                  }
               }
               return finish();
            } );
         }
      };
   }  // namespace internal

   nonblocking_table_reader::nonblocking_table_reader( const std::shared_ptr< transaction >& guard )
      : m_operation( std::make_unique< internal::copy_operation >( guard, true ) )
   {}

   nonblocking_table_reader::nonblocking_table_reader( nonblocking_table_reader&& ) noexcept = default;

   auto nonblocking_table_reader::operator=( nonblocking_table_reader&& ) noexcept -> nonblocking_table_reader& = default;

   nonblocking_table_reader::~nonblocking_table_reader() = default;

   auto nonblocking_table_reader::guard() const noexcept -> transaction&
   {
      return m_operation->guard();
   }

   void nonblocking_table_reader::activate() noexcept
   {
      m_operation->activate();
   }

   auto nonblocking_table_reader::interest() const -> socket_interest
   {
      return internal::copy_operation::get( m_operation ).interest();
   }

   auto nonblocking_table_reader::columns() const -> std::size_t
   {
      return internal::copy_operation::get( m_operation ).columns();
   }

   auto nonblocking_table_reader::poll() -> bool
   {
      return internal::copy_operation::get( m_operation ).poll();
   }

   nonblocking_table_writer::nonblocking_table_writer( const std::shared_ptr< transaction >& guard )
      : m_operation( std::make_unique< internal::copy_operation >( guard, false ) )
   {}

   nonblocking_table_writer::nonblocking_table_writer( nonblocking_table_writer&& ) noexcept = default;

   auto nonblocking_table_writer::operator=( nonblocking_table_writer&& ) noexcept -> nonblocking_table_writer& = default;

   nonblocking_table_writer::~nonblocking_table_writer() = default;

   auto nonblocking_table_writer::guard() const noexcept -> transaction&
   {
      return m_operation->guard();
   }

   void nonblocking_table_writer::activate() noexcept
   {
      m_operation->activate();
   }

   auto nonblocking_table_writer::interest() const -> socket_interest
   {
      return internal::copy_operation::get( m_operation ).interest();
   }

   auto nonblocking_table_writer::columns() const -> std::size_t
   {
      return internal::copy_operation::get( m_operation ).columns();
   }

   auto nonblocking_table_writer::poll() -> bool
   {
      return internal::copy_operation::get( m_operation ).poll();
   }

   auto nonblocking_table_reader::try_get_row() -> copy_read_status
   {
      auto& op = internal::copy_operation::get( m_operation );
      const auto data = op.read( internal::copy_read_mode::typed );
      if( !data ) {
         return copy_read_status::pending;
      }
      if( data->empty() ) {
         return copy_read_status::done;
      }
      op.row.decode_row();
      return copy_read_status::row;
   }

   auto nonblocking_table_reader::try_get_raw_data() & -> std::optional< std::string_view >
   {
      return internal::copy_operation::get( m_operation ).read( internal::copy_read_mode::raw );
   }

   auto nonblocking_table_reader::try_drain() -> bool
   {
      return internal::copy_operation::get( m_operation ).read( internal::copy_read_mode::drain ).has_value();
   }

   auto nonblocking_table_reader::parse_row() -> bool
   {
      return internal::copy_operation::get( m_operation ).parse();
   }

   auto nonblocking_table_reader::has_row() const noexcept -> bool
   {
      return m_operation && m_operation->row.m_has_row;
   }

   auto nonblocking_table_reader::row() & -> table_row
   {
      auto& buffer = internal::copy_operation::get( m_operation ).row;
      buffer.ensure_row();
      return { buffer, 0, buffer.m_columns };
   }

   auto nonblocking_table_reader::fields() const& noexcept -> std::span< const char* const >
   {
      if( !has_row() ) {
         return {};
      }
      return { m_operation->row.m_fields.get(), m_operation->row.m_columns };
   }

   auto nonblocking_table_writer::begin_insert( const std::size_t columns ) -> std::pair< connection&, std::string& >
   {
      auto& op = internal::copy_operation::get( m_operation );
      return { op.check_insert( columns ), op.output };
   }

   void nonblocking_table_writer::submit()
   {
      m_operation->submit();
   }

   void nonblocking_table_writer::write_raw( const std::string_view data )
   {
      auto& op = internal::copy_operation::get( m_operation );
      op.check_insert( std::nullopt );
      op.output.assign( data );
      op.submit();
   }

   void nonblocking_table_writer::insert_raw( const binary_view data )
   {
      write_raw( data.empty() ? std::string_view{} : std::string_view( reinterpret_cast< const char* >( data.data() ), data.size() ) );
   }

   auto nonblocking_table_writer::try_commit() -> std::optional< std::size_t >
   {
      return internal::copy_operation::get( m_operation ).end_write( false );
   }

   auto nonblocking_table_writer::try_abort() -> bool
   {
      return internal::copy_operation::get( m_operation ).end_write( true ).has_value();
   }

}  // namespace tao::pq
