# Error Handling

## SQL errors

When an SQL statement is [executed](Statement.md) and the execution fails, an exception is thrown.
The base class for the exceptions thrown in this case is `tao::pq::sql_error`, which is derived from `tao::pq::error`, which in turn is derived from [`std::runtime_error`➚](https://en.cppreference.com/w/cpp/error/runtime_error).

```c++
namespace tao::pq
{
   struct error
      : std::runtime_error
   {
      using std::runtime_error::runtime_error;
   };

   struct sql_error
      : error
   {
      std::string sqlstate;

      // ctor...
   };
}
```

The exception's `what()`-method will return the error message returned from the server.

## SQLSTATE

Depending on the [SQLSTATE➚](https://en.wikipedia.org/wiki/SQLSTATE) returned from the server as documented in [Appendix A➚](https://www.postgresql.org/docs/current/errcodes-appendix.html) of the PostgreSQL documentation, we throw an accordingly named exception class.

### Class of Error

The first two characters of the error code denote the class of errors, while the last three characters indicate a specific condition within that class.
Thus, an application that does not recognize the specific error code might still be able to infer what to do from the error class.

For each class of errors, there is an exception class derived from `tao::pq::sql_error`.
As an example, if the class is "02" ("no data"), the exception class that is thrown is either derived from `tao::pq::no_data` if a more specific error condition is recognized, or `tao::pq::no_data` itself will be the exception class that is thrown if only the class itself is recognized by taoPQ.

### Specific Error Conditions

If a specific error condition is recognized, an exception named after [Appendix A➚](https://www.postgresql.org/docs/current/errcodes-appendix.html) will be thrown, derived from the exception class of the class of error.

There are some cases in which the name can not be simply taken from that table, as they are used multiple times in different classes of errors.
In those cases the exception class is a class template and you need to add the class of error as a template parameter.

Specifically, this is necessary to distinguish the following exceptions:

* `tao::pq::string_data_right_truncation< tao::pq::warning >` (SQLSTATE "01004")
* `tao::pq::string_data_right_truncation< tao::pq::data_exception >` (SQLSTATE "22001")

and these exceptions from class "sql routine exception":

* `tao::pq::modifying_sql_data_not_permitted< tao::pq::sql_routine_exception >` (SQLSTATE "2F002")
* `tao::pq::prohibited_sql_statement_attempted< tao::pq::sql_routine_exception >` (SQLSTATE "2F003")
* `tao::pq::reading_sql_data_not_permitted< tao::pq::sql_routine_exception >` (SQLSTATE "2F004")

vs these exceptions from class "external routine exception":

* `tao::pq::modifying_sql_data_not_permitted< tao::pq::external_routine_exception >` (SQLSTATE "38002")
* `tao::pq::prohibited_sql_statement_attempted< tao::pq::external_routine_exception >` (SQLSTATE "38003")
* `tao::pq::reading_sql_data_not_permitted< tao::pq::external_routine_exception >` (SQLSTATE "38004")

## Pool Exhaustion

When a [bounded connection pool](Connection-Pool.md#connection-limits) has no reusable connection and cannot reserve another slot, `connection()` and `execute()` throw `tao::pq::pool_exhausted`.
This exception derives directly from `tao::pq::error` and has no SQLSTATE. The pool has not sent the requested statement.
Release an existing checkout, use a connection you already hold, or use [`try_borrow()`](Connection-Pool.md#application-managed-creation) for an idle-only checkout that returns an empty pointer when none is available.

## Connection Errors

PostgreSQL only delivers an SQLSTATE when a statement is executed.
In other situations, e.g. when opening a connection fails, no SQLSTATE is available.
We throw an exception of type `tao::pq::connection_error` in that case, with a dummy SQLSTATE of "08000".

The same exception can also be thrown when calling the connection's `get_notifications()`-method when the connection is broken.

## Other Exceptions

### `tao::pq::commit_rolled_back`

[`transaction::commit()`](Transaction.md#committing-a-transaction) throws `tao::pq::commit_rolled_back` when PostgreSQL confirms a rollback with the `ROLLBACK` command tag.
The exception derives directly from `tao::pq::error`, so existing handlers for that base class still catch it.
The command tag carries no SQLSTATE.

If PostgreSQL definitively rejects `COMMIT`, taoPQ preserves the corresponding SQLSTATE exception.
For example, a deferred unique constraint violation throws `tao::pq::unique_violation` (SQLSTATE `23505`).

### `tao::pq::transaction_outcome_unknown`

[`transaction::commit()`](Transaction.md#committing-a-transaction) throws this exception when the server may have committed the transaction but taoPQ cannot establish the outcome.
It derives directly from `tao::pq::error`. A timeout, connection failure, missing or unexpected response, or exception from a polling callback can cause it.
During commit, taoPQ also treats SQLSTATE class `08` (connection exceptions) and `40003` (statement completion unknown) as uncertain.

The original exception is nested. For example, code that previously caught `tao::pq::timeout_reached` directly during commit must now handle the uncertain outcome first.

```c++
try {
   tr->commit();
}
catch( const tao::pq::transaction_outcome_unknown& e ) {
   try {
      std::rethrow_if_nested( e );
   }
   catch( const std::exception& cause ) {
      std::cerr << cause.what() << '\n';
   }
   catch( ... ) {
      // A custom polling callback can throw a non-standard exception.
   }
   throw;  // Preserve the uncertain outcome for the caller.
}
```

Local checks such as transaction ordering and pending results still throw `std::logic_error` before dispatch.
If the connection is already closed before taoPQ attempts the commit, it throws `tao::pq::connection_error`.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
