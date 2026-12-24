// Copyright (c) 2024-2026 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_PIPELINE_HPP
#define TAO_PQ_PIPELINE_HPP

#include <memory>

#include <tao/pq/transaction_base.hpp>

namespace tao::pq
{
   class connection;
   class transaction;

   class pipeline final
      : public transaction_base
   {
   private:
      std::shared_ptr< transaction_base > m_previous;

      friend class transaction;

      using transaction_base::consume_pipeline_sync;

      void finish_impl();

      // pass-key idiom
      class private_key final
      {
         private_key() = default;
         friend class transaction;
      };

   public:
      pipeline( const private_key /*unused*/, const std::shared_ptr< pq::connection >& connection );

      ~pipeline() override;

      pipeline( const pipeline& ) = delete;
      pipeline( pipeline&& ) = delete;
      void operator=( const pipeline& ) = delete;
      void operator=( pipeline&& ) = delete;

      void send_flush_request();
      void sync();
      void consume_sync();

      void finish();
   };

}  // namespace tao::pq

#endif
