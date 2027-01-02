// Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch
// Distributed under the Boost Software License, Version 1.0.
// (See accompanying file LICENSE_1_0.txt or copy at https://www.boost.org/LICENSE_1_0.txt)

#ifndef TAO_PQ_EXACT_NAME_HPP
#define TAO_PQ_EXACT_NAME_HPP

#include <string>
#include <utility>

#include <tao/pq/text_type.hpp>

namespace tao::pq
{
   class exact_name final
   {
   private:
      friend class result;
      friend class row;

      std::string m_name;

   public:
      template< text_type T >
      explicit exact_name( T&& name )
      {
         internal::check_text( name );
         m_name = std::forward< T >( name );
      }
   };

}  // namespace tao::pq

#endif
