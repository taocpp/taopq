# Lazy SQL diagnostics experiment

This prototype compares the eager implementation at `cd019b9` with a handle that reads fields on demand.
The choice of representation and public API remains open.

## Ownership

* Ordinary, streaming and pipeline errors share the result already owned by `tao::pq::result`.
* Prepared commands, COPY setup and reader cleanup transfer their unique result on failure.
* COMMIT still reads severity and SQLSTATE immediately. An uncertain failure transfers the result into the nested exception. A confirmed rejection keeps the result until cleanup finishes and then transfers it.
* The exception retains the formatted message and SQLSTATE eagerly. Each diagnostic lookup returns an owning value. Numeric fields are parsed on each access.
* A second shared pointer supports manually supplied fields. At most one of the two pointers is populated. Empty handles have no fields.

The handle keeps no connection or pool checkout alive. A saved exception or handle retains the complete error result, including potentially sensitive data. This can delay libpq result destruction callbacks until the final owner goes away, potentially on another thread.

## Measurements

Apple Clang 21, libc++, macOS arm64, libpq and PostgreSQL 19.0, UTF-8, C locale.
All sizes are in bytes and depend on the platform and build.

| Object or stack frame | Eager | Lazy |
|---|---:|---:|
| `sizeof(sql_diagnostics)` | 496 | 32 |
| `sizeof(sql_error)` and `sizeof(unique_violation)` | 536 | 72 |
| SQLSTATE dispatcher at `-O0` | 160,608 | 31,680 |
| SQLSTATE dispatcher at `-O3` | 137,472 | 8,976 |
| Dispatcher with constructor control at `-O0` | 13,872 | 13,872 |
| Dispatcher with constructor control at `-O3` | 64 | 64 |

These are compiler reports for the single string-based dispatcher frame. In a separate compile-only control, replacing the by-value `sql_error` constructor parameter with `sql_diagnostics&&` eliminated the large per-branch temporaries in optimized builds for both representations. This control omits lvalue support and is excluded from the prototype.

| Error | libpq result | Eager held | Lazy held | Eager throw | Lazy throw, shared | Lazy throw, unique | Eager copy | Lazy copy |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Syntax error | 2,264 | 663 | 2,471 | 2 / 127 | 1 / 95 | 2 / 135 | 1 / 32 | 0 / 0 |
| Raised unique violation | 2,264 | 834 | 2,546 | 4 / 298 | 1 / 170 | 2 / 210 | 3 / 128 | 0 / 0 |
| Raised error with 8 KiB detail | 18,761 | 17,095 | 27,176 | 3 / 16,559 | 1 / 8,303 | 2 / 8,343 | 2 / 8,256 | 0 / 0 |

Throw and copy entries show ordinary C++ allocation calls / requested bytes at `-O3`.
The shared path allocates a 40-byte control block before dispatch in both versions.
The unique path pays that cost during lazy dispatch.
Reading the primary message twice costs 32 bytes per read for the first two lazy cases.
The short message in the last case fits in the string object. Eager reads by reference allocate nothing.

Held bytes estimate the memory retained by one caught exception before field access and after releasing the caller's result.
They sum the object size, live tracked allocations and `PQresultMemorySize()` when the result remains alive.
The probe checks that the result and tracked allocations are released after each case.
The estimate excludes allocator overhead, exception runtime metadata and allocations outside the tracked ordinary `operator new` calls.
These are per-case footprint measurements. No latency or throughput inference is intended.

The smaller lazy object and cheaper copies come with higher retained memory in all three cases.
An application that saves one field can release the result immediately by discarding the handle and exception.

## Reproduction

From the repository root, set `TAOPQ_TEST_DATABASE` as in [Development](Development.md).
Use a Clang toolchain and a matching `pg_config`. The standalone probe replaces allocation functions only in its own executable.

```sh
set -eu
out=$(mktemp -d)
git archive cd019b9 include src/lib/pq/exception.cpp | tar -x -C "$out"
for mode in eager lazy; do
   root=.
   flag=
   if [ "$mode" = eager ]; then
      root=$out
      flag=-DTAOPQ_EAGER
   fi
   for level in 0 3; do
      clang++ -std=c++23 -O"$level" -I"$root/include" -I"$(pg_config --includedir)" \
         -Wframe-larger-than=1 -c "$root/src/lib/pq/exception.cpp" \
         -o "$out/$mode.o" 2>"$out/$mode-$level.log"
      grep 'stack frame size.*throw_sqlstate(char' "$out/$mode-$level.log"
   done
   clang++ -std=c++23 -O3 -I"$root/include" -I"$(pg_config --includedir)" $flag \
      test/experimental/diagnostics.cpp "$out/$mode.o" \
      -L"$(pg_config --libdir)" -lpq -o "$out/$mode"
   "$out/$mode"
done
```

For the constructor control, repeat only the frame compilations on scratch copies after replacing
`sql_diagnostics in_diagnostics` with `sql_diagnostics&& in_diagnostics` in both `exception.hpp` and `exception.cpp`.
