# Aggregate Support

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

[Register a struct](#registration) to pass it as a query argument or read a row into it.
taoPQ matches members to SQL positions in declaration order. List the columns explicitly, especially when two members have the same type.
The [complete example](#example) uses one struct for inserts and queries.

Include `<tao/pq.hpp>` and `<string>`. Register the type at namespace scope before using it in a query.

<!-- source: example/aggregate_users/main.cpp -->
```c++
struct user
{
   std::string name;
   unsigned age;
   std::string planet;
};

// Parameters and result columns follow member declaration order.
template<>
inline constexpr bool tao::pq::is_aggregate< user > = true;
```

This registers both conversion directions. See [requirements](#requirements), [one-way registration](#registration) and [reading a row](#reading-an-aggregate).

## Requirements

Use a [C++ aggregate](https://en.cppreference.com/w/cpp/types/is_aggregate) with no base classes and at most 99 direct members.
Both `std::is_empty_v<T>` and `std::is_union_v<T>` must be false. Each built-in array counts as one member regardless of its extent.

* For parameter conversion, every member must be a supported fixed-width parameter. Members can be references.
  [Parameter customizations](Parameter-Type-Conversion.md#aggregates) apply to each member individually.
  When decomposing a parameter, taoPQ takes ordinary members by reference and copies bit-field values using their declared types.
  The [generated parameter traits](Parameter-Type-Conversion.md#taopqparameter_traits-t-) are immovable because member traits can borrow those copies.
  The [bounded text rules](Parameter-Type-Conversion.md#zero-bytes-in-text) apply to `char[N]` members and to buffers inside members such as `std::array<char[8], 2>`.
* For result conversion, each member must be a supported result value. Members such as `const int` are fine.
  Reference members (`T&`, `const T&` and `T&&`) are rejected, including those inside nested aggregates, pairs and tuples.
  See [References in result types](Result-Type-Conversion.md#references-in-result-types) for alternatives.
  Generated result conversions also reject bit-fields because a value can fit the declared type and still exceed the field width.
  For example, `8` fits in `unsigned` but cannot be stored in `unsigned state : 3`.
  Use an ordinary member or check the range in a [custom conversion](Result-Type-Conversion.md#custom-data-types) before initializing the bit-field.

A one-member aggregate consumes exactly the columns of its member. For example, a registered `struct user_id { int value; };` reads one column through a row conversion.
You can use it with `field.as< user_id >()`, `field.optional< user_id >()` or as the element of a tuple.
The same rules apply to COPY fields. SQL array results require [direct conversions](Result-Type-Conversion.md#direct-and-row-conversions) for their elements.

## Registration

<details class="custom-block details">
<summary>Defaults for <code>is_aggregate</code>, <code>is_aggregate_parameter</code> and <code>is_aggregate_result</code></summary>

```c++
template< typename >
inline constexpr bool is_aggregate = false;
template< typename T >
inline constexpr bool is_aggregate_result = is_aggregate< T >;
template< typename T >
inline constexpr bool is_aggregate_parameter = is_aggregate< T >;
```

</details>

Specialize the variable template for the directions you need.
The specialization must be visible before the first conversion or compile-time check in each translation unit that uses it.
If several translation units need the specialization, put it in a shared header.

| Direction | Set to `true` for your type `T` |
|---|---|
| [Both](#example) | `tao::pq::is_aggregate<T>` |
| Parameters only | `tao::pq::is_aggregate_parameter<T>` |
| Results only | `tao::pq::is_aggregate_result<T>` |

For example, `user_input` borrows a string. Register it for parameters only.
Keep the [referenced string](Parameter-Type-Conversion.md#string-parameters) alive and unchanged through the call, including during callbacks.

```c++
struct user_input
{
   const std::string& name;
   int age;
};

template<>
inline constexpr bool
   tao::pq::is_aggregate_parameter< user_input > = true;
```

Registering this type for both directions with `is_aggregate` would still leave `tao::pq::result_type< user_input >` false.
For results, store the name as a `std::string` to own it or a `std::string_view` to borrow it from the result.

## Character buffers

A built-in `char[N]` member supplies one text parameter. For example, the following type has two members and supplies two parameters.

```c++
struct label_row
{
   int id;
   char label[ 8 ];
};

template<>
inline constexpr bool
   tao::pq::is_aggregate_parameter< label_row > = true;
```

In a mutable row, the first NUL ends the text. In a const row, the buffer must contain exactly one NUL in its last position.
The same checks apply to [dynamic binding](Statement.md#dynamic-parameters) and typed COPY rows.

```c++
label_row row{ 42, "abc" };
conn->execute( "SELECT $1, $2", row );
```

Passing this row as const throws `std::invalid_argument` because the buffer has unused capacity after the first NUL.
For result conversion, use a supported type such as `std::string`. taoPQ does not write query or COPY results into built-in character arrays.

<a id="direct-result-conversion"></a>

## Reading an aggregate

Use [`row.as< user >()`](Result.md#row-data-conversion) for a single query row or [`reader.row().as< user >()`](Bulk-Transfer.md#converting-rows-and-slices) for the current row of either COPY reader.
Every member must support conversion from that row type. For example, a conversion that uses query column names is unavailable for COPY.

Use [`iter< user >()`](Result.md#typed-iteration) to convert rows on demand. The query view below owns the result.

```c++
const auto users = conn->execute(
   "SELECT name, age, planet FROM users" ).iter< user >();

for( const auto u : users ) {
   process( u );
}
```

For [typed COPY iteration](Bulk-Transfer.md#typed-copy-iteration), keep the blocking reader alive throughout the loop.

```c++
tao::pq::table_reader reader(
   conn->direct(),
   "COPY (SELECT name, age, planet FROM users) TO STDOUT" );

for( const auto u : reader.iter< user >() ) {
   process( u );
}
```

Members such as `std::string_view` borrow the underlying storage.
For query rows, keep [an owner of the data](Result.md#copies-moves-and-assignment) alive. For COPY, use borrowed members before advancing the reader, canceling the transfer or destroying the reader. Choose `std::string` to retain text.
Use self-contained members when [returning an aggregate](Event-Loop.md#returning-an-aggregate) if the coroutine holds the last copy of the result.

## Example

Use the [tutorial database and build](Getting-Started.md#build-and-run).
Build `taopq_example_aggregate_users` and run `ctest --preset dev -R '^aggregate_users$' -V`.
The [complete example](../example/aggregate_users/main.cpp) registers one type for both directions.
It uses the `user` registration at the start of this chapter.

Each `user` expands into three parameters in member order.
Start with an open connection named `conn`. The temporary table belongs to this connection. The query returns the same three columns in the same order.

<!-- source: example/aggregate_users/main.cpp -->
```c++
conn->execute(
   "CREATE TEMP TABLE users (name text PRIMARY KEY, "
   "age integer NOT NULL, planet text NOT NULL)" );

const auto insert = conn->prepare(
   "users.insert",
   "INSERT INTO users (name, age, planet) "
   "VALUES ($1, $2, $3)" );

conn->execute( insert, user{ "Ada", 36, "Earth" } )
   .expect_rows_affected( 1 );
conn->execute( insert, user{ "Grace", 85, "Earth" } )
   .expect_rows_affected( 1 );

const auto rows = conn->execute(
   "SELECT name, age, planet FROM users ORDER BY name" );
rows.expect_rows( 2 );

for( const auto u : rows.iter< user >() ) {
   std::cout << u.name << " from " << u.planet << " was "
             << u.age << " years old.\n";
}
```

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
