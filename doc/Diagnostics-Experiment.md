# SQL diagnostics design decision

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

taoPQ eagerly copies PostgreSQL diagnostics into an [owning aggregate with public members](Error-Handling.md#structured-diagnostics).
Handlers can read fields without allocating or parsing. Copies are independent, and exceptions never extend the lifetime of a libpq result.
Manually constructed errors use the same representation as server errors.

## Memory trade-off

The lazy prototype in `a0fcba1` shared the entire error result and returned owning values from accessors.
It reduced `sizeof(sql_error)` from 536 to 72 bytes and avoided allocations when copying the measured exceptions.
Keeping a single exception alive cost more memory in all three cases.

| Error | Eager, bytes held | Lazy, bytes held |
|---|---:|---:|
| Syntax error | 663 | 2,471 |
| Raised unique violation | 834 | 2,546 |
| Raised error with 8 KiB detail | 17,095 | 27,176 |

The probe estimated bytes held before field access after releasing the caller's result.
It counted the exception object, live ordinary C++ allocations and any retained result reported by `PQresultMemorySize()`.
Allocator overhead and exception runtime metadata are excluded.

## Dispatcher stack usage

Passing diagnostics by value to the exception constructor caused Clang to reserve space for a temporary at each throw site.
The `const sql_diagnostics&` and `sql_diagnostics&&` overloads allow direct construction of the member by copy or move.

| Eager dispatcher frame | By value | Reference overloads |
|---|---:|---:|
| Apple Clang 21, `-O0` | 160,608 B | 13,872 B |
| Apple Clang 21, `-O3` | 137,472 B | 64 B |

Measurements used macOS arm64, libc++, libpq and PostgreSQL 19.0.
Stack figures are compiler reports from `-Wframe-larger-than=1` for the string-based `internal::throw_sqlstate` overload alone.
Sizes depend on the platform and compiler.
