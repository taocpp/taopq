# Coroutines

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

If your application already uses an event loop, you can write database operations in order and let the loop handle other work while PostgreSQL responds.
For a program that can wait for each result, the [synchronous API](Getting-Started.md#bind-a-value) is simpler.

## Awaiting a query

Here is the [first query](Getting-Started.md#bind-a-value) as a coroutine.
Each `co_await` suspends the coroutine only if the operation needs to wait for I/O.

```c++
#include <string>

#include <tao/pq.hpp>
#include <tao/pq/task.hpp>

auto greet( std::string info ) -> tao::pq::task< std::string >
{
   const auto c = co_await tao::pq::connection::connect_start( info );
   const auto result = co_await c->execute_start(
      "SELECT 'Hello, ' || $1", "Ada" );
   co_return result.as< std::string >();
}
```

The connection stays alive across the second `co_await`. Once the query completes, `co_return` gives the caller an owning string, `"Hello, Ada"`.

## Running the task

Calling `greet( "dbname=taopq_demo" )` creates a [task](Event-Loop.md#composing-attempts-with-coroutines). The first poll starts it.
taoPQ needs no scheduler or worker thread.

- **Inside another taoPQ task**, use `co_await greet( "dbname=taopq_demo" )`. Catch [exceptions](Event-Loop.md#exceptions-and-recovery) at the await.
- **With an existing event loop**, choose a [runnable framework example](Integrations.md) or [poll the task yourself](Event-Loop.md#polling-and-completion). [Direct Asio awaits](Integrations.md#awaiting-tasks-in-asio) and [task groups for GLib, libevent, libuv and Qt](Task-Groups.md) are experimental.
- **To try it without an event loop**, use the [synchronous helper](Event-Loop.md#waiting-in-the-examples) from the checkout with `complete( greet( "dbname=taopq_demo" ), deadline )`.

You can also [stream results](Event-Loop.md#awaiting-stream-results), [use COPY](Nonblocking-COPY.md#awaiting-copy-operations) or [roll back a transaction after an error](Event-Loop.md#exceptions-and-recovery).

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
