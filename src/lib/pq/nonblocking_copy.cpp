// Copyright (c) 2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#include <tao/pq/nonblocking_copy.hpp>

#include <format>
#include <stdexcept>

#include <libpq-fe.h>

#include <tao/pq/connection.hpp>
#include <tao/pq/exception.hpp>
#include <tao/pq/internal/copy_parser.hpp>
#include <tao/pq/internal/copy_reader_buffer.hpp>
#include <tao/pq/internal/recursion_guard.hpp>

namespace tao::pq
{
   namespace internal
   {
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
         const bool m_reader;
         phase m_phase = phase::initial;
         bool m_write = true;
         bool m_draining = false;
         bool m_end_sent = false;
         std::unique_ptr< PGresult, decltype( &PQclear ) > m_result{ nullptr, &PQclear };
         // Points into output only after serialization succeeds.
         std::string_view m_pending;
         std::size_t m_queued = 0;

         auto source() const noexcept -> connection&
         {
            return *m_guard->connection();
         }

         void release() noexcept
         {
            const auto c = m_guard->connection();
            c->m_operation_active = false;
            m_phase = phase::finished;
            m_result.reset();
            m_pending = {};
            std::string().swap( output );
            // The guard may be the last owner of a transaction with automatic rollback.
            const bool previous = std::exchange( c->m_nonblocking_read, true );
            m_guard.reset();
            c->m_nonblocking_read = previous;
         }

         void check_active() const
         {
            if( !m_guard || source().m_dispatching || row.m_busy ) {
               throw std::logic_error( "inactive or recursive COPY operation" );
            }
         }

         template< typename F >
         auto transfer( F action )
         {
            const recursion_guard busy( row.m_busy, "recursive COPY operation" );
            try {
               if( !source().is_open() ) {
                  throw connection_error( "connection closed during COPY" );
               }
               return action();
            }
            catch( ... ) {
               if( m_guard ) {
                  source().invalidate();
                  release();
               }
               throw;
            }
         }

         void consume()
         {
            source().consume_input_impl();
            source().dispatch_notifications( connection::notification_delivery::automatic );
         }

         // Return false only after checking buffered input and attempting one socket read.
         auto response( const bool starting ) -> bool
         {
            auto& c = source();
            bool consumed = false;
            while( true ) {
               if( !m_result && c.read_result( m_result, nullptr ) ) {
                  if( !m_result ) {
                     throw pq::error( "missing COPY response" );
                  }
                  const auto status = PQresultStatus( m_result.get() );
                  if( starting && status == ( m_reader ? PGRES_COPY_OUT : PGRES_COPY_IN ) ) {
                     return true;
                  }
                  if( status != PGRES_COMMAND_OK && status != PGRES_FATAL_ERROR && !( starting && ( status == PGRES_EMPTY_QUERY || status == PGRES_TUPLES_OK ) ) ) {
                     throw pq::error( "unexpected COPY response or direction" );
                  }
               }
               if( m_result && c.advance_response( m_result, nullptr ) ) {
                  if( !c.is_open() ) {
                     throw connection_error( "connection lost during COPY" );
                  }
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
               m_write = source().flush_impl();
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
               throw pq::error( m_reader ? "expected COPY TO statement" : "expected COPY FROM statement" );
            }
            row.m_columns = PQnfields( result.get() );
            row.m_binary = PQbinaryTuples( result.get() ) != 0;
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
            const bool aborting = m_phase == phase::aborting;
            release();
            if( aborting ) {
               check_copy_abort( result.get() );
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
               if( !source().try_put_copy_data( chunk ) ) {
                  m_write = true;
                  return false;
               }
               m_pending.remove_prefix( size );
               m_queued += size;
               if( m_queued == limit ) {
                  m_queued = 0;
                  m_write = source().flush_impl();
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
               m_write = source().flush_impl();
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
            if( m_guard ) {
               if( m_phase != phase::initial ) {
                  source().invalidate();
               }
               release();
            }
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
            source().m_operation_active = true;
            m_phase = phase::starting;
         }

         static auto get( const std::shared_ptr< copy_operation >& op ) -> copy_operation&
         {
            if( !op ) {
               throw std::logic_error( "empty COPY handle" );
            }
            return *op;
         }

         auto socket() const -> int
         {
            check_active();
            return source().socket();
         }

         auto wait_for_write() const -> bool
         {
            check_active();
            return m_write;
         }

         auto columns() const -> std::size_t
         {
            if( m_phase == phase::starting ) {
               throw std::logic_error( "COPY not started" );
            }
            return row.m_columns;
         }

         auto poll() -> bool
         {
            check_active();
            if( m_phase == phase::starting ) {
               return transfer( [ this ] { return startup(); } );
            }
            if( m_phase != phase::ready || m_draining ) {
               throw std::logic_error( "COPY already finishing" );
            }
            return transfer( [ this ] { return m_reader || resume_write(); } );
         }

         auto read( const bool drain, const bool typed ) -> std::optional< std::string_view >
         {
            check_active();
            if( ( m_phase != phase::ready && m_phase != phase::reading_end ) || ( m_draining && !drain ) ) {
               throw std::logic_error( "COPY reader not ready" );
            }
            if( typed && row.m_binary ) {
               throw result_error( "typed COPY reading requires text format" );
            }
            m_draining = drain;
            row.m_has_row = false;
            row.m_buffer_size = 0;
            row.m_buffer.reset();
            return transfer( [ this ]() -> std::optional< std::string_view > {
               bool consumed = false;
               while( m_phase == phase::ready ) {
                  const auto size = source().try_get_copy_data( row.m_buffer );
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
               return std::string_view{};
            } );
         }

         auto parse() -> bool
         {
            check_active();
            if( row.m_has_row ) {
               return true;
            }
            if( !row.m_buffer_size ) {
               return false;
            }
            if( row.m_binary ) {
               throw result_error( "typed COPY reading requires text format" );
            }
            row.parse_buffer();
            return true;
         }

         auto check_insert( const std::optional< std::size_t > columns ) const -> connection&
         {
            check_active();
            if( m_phase != phase::ready || m_write || !m_pending.empty() ) {
               throw std::logic_error( "COPY writer not ready" );
            }
            if( columns ) {
               if( row.m_binary ) {
                  throw std::logic_error( "typed COPY writing requires text format" );
               }
               if( *columns != row.m_columns ) {
                  throw std::invalid_argument( std::format( "COPY expected {} columns, got {}", row.m_columns, *columns ) );
               }
            }
            return source();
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
               throw std::logic_error( "invalid COPY finish operation" );
            }
            return transfer( [ this, abort ]() -> std::optional< std::size_t > {
               if( !resume_write() ) {
                  return std::nullopt;
               }
               if( !m_end_sent ) {
                  if( !source().try_put_copy_end( abort ? "COPY FROM aborted" : nullptr ) ) {
                     m_write = true;
                     return std::nullopt;
                  }
                  m_end_sent = true;
                  m_write = source().flush_impl();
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
      : m_operation( std::make_shared< internal::copy_operation >( guard, true ) )
   {
      m_operation->row.m_owner = m_operation;
   }

   auto nonblocking_table_reader::guard() const noexcept -> transaction&
   {
      return m_operation->guard();
   }

   void nonblocking_table_reader::activate() noexcept
   {
      m_operation->activate();
   }

   auto nonblocking_table_reader::socket() const -> int
   {
      return internal::copy_operation::get( m_operation ).socket();
   }

   auto nonblocking_table_reader::wait_for_write() const -> bool
   {
      return internal::copy_operation::get( m_operation ).wait_for_write();
   }

   auto nonblocking_table_reader::columns() const -> std::size_t
   {
      return internal::copy_operation::get( m_operation ).columns();
   }

   auto nonblocking_table_reader::poll() -> bool
   {
      const auto op = m_operation;
      return internal::copy_operation::get( op ).poll();
   }

   nonblocking_table_writer::nonblocking_table_writer( const std::shared_ptr< transaction >& guard )
      : m_operation( std::make_shared< internal::copy_operation >( guard, false ) )
   {
   }

   auto nonblocking_table_writer::guard() const noexcept -> transaction&
   {
      return m_operation->guard();
   }

   void nonblocking_table_writer::activate() noexcept
   {
      m_operation->activate();
   }

   auto nonblocking_table_writer::socket() const -> int
   {
      return internal::copy_operation::get( m_operation ).socket();
   }

   auto nonblocking_table_writer::wait_for_write() const -> bool
   {
      return internal::copy_operation::get( m_operation ).wait_for_write();
   }

   auto nonblocking_table_writer::columns() const -> std::size_t
   {
      return internal::copy_operation::get( m_operation ).columns();
   }

   auto nonblocking_table_writer::poll() -> bool
   {
      const auto op = m_operation;
      return internal::copy_operation::get( op ).poll();
   }

   auto nonblocking_table_reader::try_get_row() -> copy_read_status
   {
      const auto op = m_operation;
      const auto data = internal::copy_operation::get( op ).read( false, true );
      if( !data ) {
         return copy_read_status::pending;
      }
      if( data->empty() ) {
         return copy_read_status::done;
      }
      op->row.parse_buffer();
      return copy_read_status::row;
   }

   auto nonblocking_table_reader::try_get_raw_data() & -> std::optional< std::string_view >
   {
      const auto op = m_operation;
      const auto data = internal::copy_operation::get( op ).read( false, false );
      if( data && !data->empty() && op.use_count() == 1 ) {
         throw std::logic_error( "COPY reader destroyed during raw read" );
      }
      return data;
   }

   auto nonblocking_table_reader::try_drain() -> bool
   {
      const auto op = m_operation;
      return internal::copy_operation::get( op ).read( true, false ).has_value();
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

   auto nonblocking_table_writer::begin_insert( const std::shared_ptr< internal::copy_operation >& op, const std::size_t columns ) -> std::pair< connection&, std::string& >
   {
      auto& c = internal::copy_operation::get( op ).check_insert( columns );
      return { c, op->output };
   }

   void nonblocking_table_writer::submit( const std::shared_ptr< internal::copy_operation >& op )
   {
      op->submit();
   }

   void nonblocking_table_writer::write_raw( const std::string_view data )
   {
      const auto op = m_operation;
      internal::copy_operation::get( op ).check_insert( std::nullopt );
      op->output.assign( data );
      op->submit();
   }

   void nonblocking_table_writer::insert_raw( const binary_view data )
   {
      write_raw( data.empty() ? std::string_view{} : std::string_view( reinterpret_cast< const char* >( data.data() ), data.size() ) );
   }

   auto nonblocking_table_writer::try_commit() -> std::optional< std::size_t >
   {
      const auto op = m_operation;
      return internal::copy_operation::get( op ).end_write( false );
   }

   auto nonblocking_table_writer::try_abort() -> bool
   {
      const auto op = m_operation;
      return internal::copy_operation::get( op ).end_write( true ).has_value();
   }

}  // namespace tao::pq
