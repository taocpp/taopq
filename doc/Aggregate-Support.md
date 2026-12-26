# Aggregate Support

taoPQ allows the direct use of "simple" aggregates as parameters and result types.

## Requirements

An aggregate data type `T` suitable for taoPQ support must meet the following requirements:

* [`std::is_aggregate_v< T >`➚](https://en.cppreference.com/w/cpp/types/is_aggregate) must yield `true`.
* [`std::is_empty_v< T >`➚](https://en.cppreference.com/w/cpp/types/is_empty) must yield `false`.
* [`std::is_union_v< T >`➚](https://en.cppreference.com/w/cpp/types/is_union) must yield `false`.
* `T` must not have any base classes.
* `T` must have at most 99 direct members. Each built-in array counts as one member regardless of its extent.
* For parameter conversion, every member must be a supported fixed-width parameter. Members can be references.
  When decomposing a parameter, taoPQ takes ordinary members by reference and copies bit-field values using their declared types.
  The [bounded text rules](Parameter-Type-Conversion.md#zero-bytes-in-text) apply to `char[N]` members and to buffers inside members such as `std::array<char[8], 2>`.
* For result conversion, each member must be a supported result value. Members such as `const int` are fine.
  Reference members (`T&`, `const T&` and `T&&`) are rejected, including those inside nested aggregates, pairs and tuples.
  See [References in result types](Result-Type-Conversion.md#references-in-result-types) for alternatives.

A one-member aggregate consumes exactly the columns of its member. For example, a registered `struct user_id { int value; };` reads one column through a row conversion.
You can use it with `field.as< user_id >()`, `field.optional< user_id >()` or as the element of a tuple.
The same rules apply to COPY fields. SQL array results require [direct conversions](Result-Type-Conversion.md#direct-and-row-conversions) for their elements.

## Registration

We currently require explicit registration of aggregate data types.
This is done as a precaution, and to avoid conflicts with other data types.

A data type `T` can be registered as both a parameter and a result type by specializing `tao::pq::is_aggregate` as follows:

```c++
template<>
inline constexpr bool tao::pq::is_aggregate< T > = true;
```

If necessary, you can control independently whether a data type is suitable as a parameter or a result type by specializing `tao::pq::is_aggregate_parameter` and `tao::pq::is_aggregate_result` as follows:

```c++
template<>
inline constexpr bool tao::pq::is_aggregate_parameter< T > = true;

template<>
inline constexpr bool tao::pq::is_aggregate_result< T > = true;
```

Registration alone does not guarantee that conversion is possible.
For example, an aggregate can borrow a string from the caller when used as a parameter.
The caller must keep that string alive and unchanged while taoPQ uses it.
The [generated parameter traits](Parameter-Type-Conversion.md#taopqparameter_traits-t-) are immovable because member traits can borrow bit-field copies stored in the adapter.

```c++
struct user_input
{
   const std::string& name;
   int age;
};

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< user_input > = true;
```

Registering this type for both directions with `is_aggregate` would still leave `tao::pq::result_type< user_input >` false.
For results, store the name as a `std::string` to own it or a `std::string_view` to borrow it from a named result.

## Character buffers

A built-in `char[N]` member supplies one text parameter. For example, the following type has two members and supplies two parameters.

```c++
struct label_row
{
   int id;
   char label[ 8 ];
};

template<>
inline constexpr bool tao::pq::is_aggregate_parameter< label_row > = true;
```

In a mutable row, the first NUL ends the text. In a const row, the buffer must contain exactly one NUL in its last position.
The same checks apply to [dynamic binding](Statement.md#dynamic-parameters) and typed COPY rows.

```c++
label_row row{ 42, "abc" };
conn->execute( "SELECT $1::integer, $2::text", row );
```

Passing this row as const throws `std::invalid_argument` because the buffer has unused capacity after the first NUL.
For result conversion, use a supported type such as `std::string`. taoPQ does not write query or COPY results into built-in character arrays.

## Direct Result Conversion

A registered aggregate can be initialized directly from a `tao::pq::row` or a `tao::pq::table_row` when every member supports conversion from that row type.
For example, given a registered `user` with members for name, age and planet, both loops convert one row at a time.

```c++
const auto result = conn->execute( "SELECT name, age, planet FROM users" );
for( const user u : result ) {
   process( u );
}

tao::pq::table_reader reader( conn->direct(), "COPY (SELECT name, age, planet FROM users) TO STDOUT" );
for( const user u : reader ) {
   process( u );
}
```

The conversion calls `row.as<T>()`, including its column-count and SQL NULL checks. A conversion that uses query column names can work on a query result but is unavailable for COPY.
The same rules apply to rows from a nonblocking COPY reader. Implicit conversion can affect overload resolution. Use `row.as<T>()` to select a specific type.

A converted aggregate owns its value members. Members such as `std::string_view` still borrow the underlying storage.
For query rows, keep the result alive and unchanged. For COPY, use borrowed members before advancing the reader, canceling the transfer or destroying the reader. Choose `std::string` to retain text.

## Example

The following is a short, but complete example of how to use aggregates with taoPQ:

```c++
#include <iostream>
#include <tao/pq.hpp>

// an aggregate
struct user
{
   std::string name;
   unsigned age;
   std::string planet;
};

template<>
inline constexpr bool tao::pq::is_aggregate< user > = true;

int main()
{
   // open a connection to the database
   const auto conn = tao::pq::connection::create( "dbname=template1" );

   // execute statements
   conn->execute( "DROP TABLE IF EXISTS users" );
   conn->execute( "CREATE TABLE users ( name TEXT PRIMARY KEY, age INTEGER NOT NULL, planet TEXT NOT NULL )" );

   // prepare statements
   const auto insert_user = conn->prepare( "insert_user", "INSERT INTO users ( name, age, planet ) VALUES ( $1, $2, $3 )" );

   // execute previously prepared statements
   conn->execute( insert_user, user{ "R. Daneel Olivaw", 19230, "Earth" } );
   conn->execute( insert_user, user{ "R. Giskard Reventlov", 42, "Aurora" } );

   // query and convert data
   for( const user u : conn->execute( "SELECT name, age, planet FROM users" ) ) {
      std::cout << u.name << " from " << u.planet << " was " << u.age << " years old.\n";
   }
}
```

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
