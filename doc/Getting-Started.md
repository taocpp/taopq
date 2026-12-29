# Getting Started

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

This tutorial builds a [program](../example/tutorial/main.cpp) from a taoPQ checkout. It inserts two readers and recovers from a duplicate name.
For a standalone application, start with [a first query in your own project](Installation.md#run-a-first-query).

The program starts with a query that prints `Hello, Ada`. Its [connection helper](../example/connection_info.hpp) reads the database settings described below.

<!-- source: example/tutorial/main.cpp -->
```c++
const auto connection = tao::pq::connection::create(
   connection_info() );

const auto result = connection->execute(
   "SELECT 'Hello, ' || $1", "Ada" );
std::cout << result.as< std::string >() << '\n';
```

[Build and run](#build-and-run) · [Bind a value](#bind-a-value) · [Write rows](#insert-two-rows-together) · [Recover](#recover-from-an-expected-error) · [Read rows](#read-the-rows)

You need a [C++23 toolchain, CMake and libpq](Requirements.md) and access to a UTF-8 PostgreSQL database.
On macOS, check the [GCC build instructions](Installation.md#gcc-on-macos) first.

## Build and run

Use a dedicated database where your role can create temporary tables. The tutorial leaves no permanent tables.
It prints exception messages to help you diagnose failures. [Check for sensitive data](Error-Handling.md#reporting-errors) before sharing the output.
Run these commands from a taoPQ checkout. Skip `createdb` if you already have a suitable database and change the connection string accordingly.

```sh
createdb taopq_demo
export TAOPQ_TEST_DATABASE='dbname=taopq_demo'
cmake --preset dev
cmake --build --preset dev --target taopq_example_tutorial
ctest --preset dev -R '^tutorial$' -V
```

The tutorial's [`connection_info()` helper](../example/connection_info.hpp) reads `TAOPQ_TEST_DATABASE`. In your own code, pass a [libpq connection string](Connection.md#creating-a-connection) or [structured parameters](Connection.md#structured-connection-parameters) directly to `create()`.
Keep credentials out of source code and logs.

## Bind a value

Pass application data as separate arguments. Concatenating or formatting user input into SQL can cause SQL injection.

`create()` opens a connection and returns a shared owner. `execute()` waits for a result.
PostgreSQL receives the SQL and the name for [`$1`](Statement.md#positional-parameters) separately.
The SQL operator `||` joins the fixed greeting and the name when PostgreSQL runs the query.
You can replace `"Ada"` with a variable without changing the SQL, even if the name contains an apostrophe.
Use [identifier quoting](Connection.md#quoting-identifiers) for dynamic table or column names.
`as<std::string>()` requires one row and one column. The returned string owns its contents and can outlive the result.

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
If another part of your application prepares the statement, you can [execute it by name](Statement.md#prepared-statements) with `"add_reader"_prepared`.
`transaction()` starts a database transaction. Each assertion checks the number of affected rows before commit.
`tao::pq::null` sends SQL NULL. An empty string would store a known, empty city name.

## Recover from an expected error

The next insert deliberately violates the primary key so you can practice recovering from a failed statement.
Put it in a savepoint so that rolling it back preserves the earlier inserts.
If a duplicate should simply leave the existing row unchanged, see [ignoring a duplicate](#ignoring-a-duplicate) below.

> [!WARNING]
> After a statement error, roll back the failed savepoint before using the parent transaction again. Rolling back the parent would also undo both earlier inserts.

<!-- source: example/tutorial/main.cpp -->
```c++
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

On the expected error, `rollback()` restores the parent transaction. The tutorial prints PostgreSQL's message so you can see which key conflicted.
In this example, the detail can include `(name)=(Ada)`.
The tutorial fails if PostgreSQL accepts the duplicate.
`commit()` makes the first two inserts visible in this session's temporary table.
For an unexpected error, consult the [outcome table](Error-Handling.md#transaction-outcomes) before retrying any write.

### Ignoring a duplicate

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

## Read the rows

<!-- source: example/tutorial/main.cpp -->
```c++
const auto rows = connection->execute(
   "SELECT name, city FROM readers ORDER BY name" );
rows.expect_rows( 2 );
for( const auto& row : rows ) {
   const auto name = row[ "name" ].view();
   const auto city = row[ "city" ].optional< std::string >();
   std::cout << name << " - "
             << city.value_or( "unknown" ) << '\n';
}
```

`name` is a `std::string_view` borrowing from `rows`. Keep the result alive and unchanged while using it.
`city` owns a string when the column has a value. An empty optional means SQL NULL.
The query orders the output by name. Standard output contains the greeting and the two saved rows.
The diagnostic for the expected duplicate goes to standard error. Its wording depends on the server.

```text
Hello, Ada
Ada - London
Grace - unknown
```

## Next Steps

- [Look up a reader by name](Result-Type-Conversion.md#composing-optional-results) on this connection before the program exits. Distinguish a missing reader from an unknown city.
- [Choose a task](How-To.md) or [look up a type or operation](API.md).
- <a name="choosing-headers"></a>[Choose individual headers](Headers.md#choosing-headers) or <a name="customizing-taopq"></a>[add a conversion](Headers.md#customizing-taopq).
- <a name="advanced-topics"></a>Check [ownership and failure rules](Concepts.md) before introducing pooling, callbacks or nonblocking work.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
