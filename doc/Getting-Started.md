# Getting Started

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Start with a standalone query, then [run the tutorial](#build-and-run) from a checkout without installing taoPQ.
The tutorial inserts two readers, recovers from a duplicate name and reads the saved rows.

[Build and run](#build-and-run) · [Write rows](#insert-two-rows-together) · [Recover](#recover-from-an-expected-error) · [Read rows](#read-the-rows)

## Bind a value

This complete program prints `Hello, Ada`. Use your database name in place of `taopq_demo`.
See [Installation](Installation.md#run-a-first-query) to build it in your own project.

<!-- source: doc/Installation.md -->
```c++
#include <iostream>
#include <string>

#include <tao/pq.hpp>

auto main() -> int
{
   const auto connection = tao::pq::connection::create(
      "dbname=taopq_demo" );

   const auto result = connection->execute(
      "SELECT 'Hello, ' || $1", "Ada" );

   std::cout << result.as< std::string >() << '\n';
}
```

- `create()` opens a connection and returns a shared owner. Pass `""` to use [libpq defaults and environment variables](Connection.md#creating-a-connection).
- `execute()` sends the SQL and the value for [`$1`](Statement.md#positional-parameters) separately and waits for a result.
- `as<std::string>()` requires one row and one column. The returned string can outlive the result.

You can replace `"Ada"` with a variable, even if the name contains an apostrophe.
Bind values as arguments. Formatting user input into SQL can cause SQL injection.
Use [identifier quoting](Connection.md#quoting-identifiers) for dynamic table or column names.

## Build and run

The [tutorial program](../example/tutorial/main.cpp) starts with the same query. It catches exceptions that would terminate the minimal program.
For the commands below, CTest requires `TAOPQ_TEST_CONNECTION_STRING` and overrides any [standalone example setting](../example/README.md#use-the-code-in-your-application).

Check the [build requirements](Requirements.md#at-a-glance).
Use a dedicated database where your role can create temporary tables. The tutorial leaves no permanent tables.
Keep credentials out of source code and logs.

Run these commands from the checkout in a POSIX shell. If you already have a suitable database, skip `createdb` and substitute its name.

```sh
createdb taopq_demo
export TAOPQ_TEST_CONNECTION_STRING='dbname=taopq_demo'
```

In PowerShell, use this assignment in place of `export`.

```powershell
$env:TAOPQ_TEST_CONNECTION_STRING = 'dbname=taopq_demo'
```

With [GCC on macOS](Installation.md#gcc-on-macos), add `-DCMAKE_VISIBILITY_INLINES_HIDDEN=ON` to the first command below. Run all three commands in the same shell.

```sh
cmake --preset dev
cmake --build --preset dev --target taopq_example_tutorial
ctest --preset dev -R '^tutorial$' -V
```

**The duplicate-key error is expected.** The tutorial deliberately inserts the same name twice and recovers. CTest should report that `tutorial` passed.
CTest can show the diagnostic from standard error before the greeting. The wording depends on the server.
[Check for sensitive data](Error-Handling.md#reporting-errors) before sharing the output.

Look for these three lines of standard output among CTest’s messages.

```text
Hello, Ada
Ada - London
Grace - unknown
```

## Insert two rows together

<!-- source: example/tutorial/main.cpp -->
```c++
connection->execute(
   "CREATE TEMP TABLE readers "
   "(name text PRIMARY KEY, city text)" );

const auto insert = connection->prepare(
   "add_reader",
   "INSERT INTO readers (name, city) VALUES ($1, $2)" );

const auto tr = connection->transaction();
tr->execute( insert, "Ada", "London" )
   .expect_rows_affected( 1 );
tr->execute( insert, "Grace", tao::pq::null )
   .expect_rows_affected( 1 );
```

`prepare()` registers the statement on this session. The tutorial reuses the returned identifier for all three inserts.
`transaction()` starts a [database transaction](Transaction.md#choosing-a-transaction-type) so both inserts commit together. Each assertion checks the number of affected rows before commit.
`tao::pq::null` sends SQL NULL. An empty string would store a known, empty city name.

## Recover from an expected error

The next insert deliberately violates the primary key so you can practice recovering from a failed statement.
If a duplicate should simply leave the existing row unchanged, see [ignoring a duplicate](#ignoring-a-duplicate) below.

> [!WARNING]
> After a statement error, roll back the failed savepoint before using the parent transaction again. Rolling back the parent would also undo both earlier inserts.

<!-- source: example/tutorial/main.cpp -->
```c++
// Roll back just the duplicate insert by using a savepoint.
const auto child = tr->subtransaction();
try {
   child->execute( insert, "Ada", "Paris" );
   std::cerr << "Unexpectedly accepted a duplicate name.\n";
   return EXIT_FAILURE;
}
catch( const tao::pq::unique_violation& e ) {
   child->rollback();
   std::clog << "Expected duplicate name. "
             << e.what() << '\n';
}

tr->commit();
```

On the expected error, `rollback()` restores the parent transaction. See [what survives a savepoint rollback](Transaction.md#what-survives-rollback) when the child runs several statements. The tutorial prints PostgreSQL's message so you can see which key conflicted.
In this example, the detail can include `(name)=(Ada)`.
`commit()` makes the first two inserts visible in this session's temporary table.
For an unexpected error, consult the [outcome table](Transaction.md#top-level-commit-outcomes) before retrying any write.

## Read the rows

<!-- source: example/tutorial/main.cpp -->
```c++
const auto rows = connection->execute(
   "SELECT name, city FROM readers ORDER BY name" );
rows.expect_rows( 2 );

for( const auto row : rows ) {
   const auto name = row[ "name" ].view();
   const auto city = row[ "city" ].optional< std::string >();
   std::cout << name << " - "
             << city.value_or( "unknown" ) << '\n';
}
```

`name` is a `std::string_view` borrowing from `rows`. Keep `rows` or a [copy of the result](Result.md#copies-moves-and-assignment) alive while using it.
`city` owns a string when the column has a value. An empty optional means SQL NULL.
Rolling back the savepoint preserved Ada’s original city, `London`.
Grace’s city is SQL NULL, so `value_or("unknown")` supplies the displayed value.

## Ignoring a duplicate

If the application should keep the existing city when a name is already present, let PostgreSQL handle that conflict.
Use this statement **in place of the savepoint and its error handler**, before `tr->commit()`.

```c++
tr->execute(
   "INSERT INTO readers (name, city) VALUES ($1, $2) "
   "ON CONFLICT (name) DO NOTHING",
   "Ada", "Paris" );
```

PostgreSQL skips the duplicate without raising an error. Ada's city remains `"London"`.
If you need to distinguish a new row from a skipped duplicate, check [`rows_affected()`](Result.md#non-query-results) on the result.
It returns one when PostgreSQL inserts a row and zero when it skips a duplicate. Other errors still propagate.

## Next Steps

- [Run the greeting query asynchronously](Coroutines.md) with C++ coroutines.
- [Execute a prepared statement by name](Statement.md#prepared-statements) with `"add_reader"_prepared` if another part of your application prepared it on the same session.
- [Look up a reader by name](Result-Type-Conversion.md#composing-optional-results) on this connection before the program exits. Distinguish a missing reader from an unknown city.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
