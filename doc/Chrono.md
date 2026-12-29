# Dates, Times and Intervals

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Include `<tao/pq.hpp>` or `<tao/pq/chrono.hpp>` to use the standard C++ calendar and clock types.
The same conversions apply to direct and prepared statements, dynamic parameters, arrays and typed text COPY.

With an [open connection](Connection.md#creating-a-connection), bind a calendar date directly and read it back as the same C++ type.

```c++
using namespace std::chrono;

const auto date = 2024y / February / 29;

const auto result = connection->execute( "SELECT $1", date );
const auto day = result.as< year_month_day >();
```

`day` equals `date`. See [precision](#exact-conversions), [time zones](#dates-and-time-zones) and [intervals](#intervals) when choosing a representation.

## Mapping C++ and PostgreSQL types

| C++ type in `std::chrono` | PostgreSQL type | Meaning |
|---|---|---|
| `year_month_day` | `date` | Calendar date |
| `sys_time<D>`, including `system_clock::time_point` | `timestamptz` | Instant on the system clock |
| `local_time<D>` | `timestamp` | Local date and clock reading with no time zone |
| `hh_mm_ss<D>` | `time` | Time of day, including exactly `24:00:00` |
| `duration<Rep, Period>` | `interval` | Calendar months, calendar days or elapsed time, depending on the period |

This independent example binds several types in column order.

```c++
using namespace std::chrono;

const auto date = 2024y / February / 29;
const auto instant = sys_days( date ) + 12h + 30min;
const auto local = local_days( date ) + 12h + 30min;
const auto clock_time = hh_mm_ss( 12h + 30min );

const auto result = connection->execute(
   "SELECT $1, $2, $3, $4, $5",
   date, instant, local, clock_time, days( 1 ) );

const auto row = result.at( 0 );
const auto day = row.get< year_month_day >( 0 );
const auto when = row.get< sys_seconds >( 1 );
const auto wall_time = row.get< local_seconds >( 2 );
const auto time_of_day = row.get< hh_mm_ss< seconds > >( 3 );
const auto span = row.get< days >( 4 );
```

Each scalar parameter owns its formatted text and supplies the corresponding PostgreSQL type OID for ordinary SQL.
For prepared statements and COPY, match the target SQL type to the C++ type. PostgreSQL interprets the text according to that target type.
For ordinary SQL, [array parameters](Parameter-Type-Conversion.md#array-parameter-types) carry the corresponding array OID.
For example, `SELECT $1` with an empty `std::vector<year_month_day>` returns a `date[]`.
Result values own their data and survive the originating result or COPY row. Use `std::optional<T>` for SQL NULL.

## Exact conversions

A binding failure leaves the statement unsent. If reading a value fails, the [result remains usable](Result-Type-Conversion.md#after-a-conversion-failure). For a [COPY reader](Bulk-Transfer.md#recovering-from-read-errors), the current row may already have been fetched.

Conversion requires an exact fit in both directions. PostgreSQL stores times, timestamps and the elapsed component of intervals in microseconds.
A value of `1000ns` binds as one microsecond. A value of `1001ns` throws `std::invalid_argument` before sending the parameter.
Reading a fractional second into `sys_seconds` or `seconds` throws `tao::pq::conversion_error`.
Choose the rounding policy explicitly when the source has finer precision.

```c++
using namespace std::chrono;

const auto now = round< microseconds >( system_clock::now() );
const auto stored = connection->execute( "SELECT $1", now )
   .as< sys_time< microseconds > >();
```

Use `floor`, `ceil` or `time_point_cast` instead when those semantics suit the application.
PostgreSQL can still round values in SQL or when storing them in a column with a lower precision, such as `timestamp(3)`.

The traits support the standard integral duration aliases from nanoseconds through years, including the native integral ticks of `system_clock`.
Custom durations require a supported integer representation and a period whose reduced numerator can be multiplied by one million in `std::intmax_t`.
Floating-point representations and clocks other than `system_clock` and `local_t` have no built-in conversion.

For both parameters and results, the tick count must fit in `std::int64_t` before and after scaling.
The scaled count must also fit the destination representation.
For example, binding an unsigned nanosecond count above `INT64_MAX` throws `std::invalid_argument` even if the equivalent number of microseconds is an exact fit.

For `hh_mm_ss<D>`, the period denominator must divide one billion so the clock reading has exact decimal precision through nanoseconds.
For portable code, choose a signed representation for `D`, as in `hh_mm_ss<seconds>` or `hh_mm_ss<microseconds>`.
Some standard libraries cannot construct `hh_mm_ss<D>` when `D::rep` is unsigned ([LWG 4274](https://cplusplus.github.io/LWG/issue4274)).
On those libraries, reading a `time` into `hh_mm_ss<duration<unsigned>>` fails to compile even when the type satisfies `tao::pq::result_type`.
You can still use unsigned durations directly for [intervals](#intervals).

## Dates and time zones

Use PostgreSQL's default `DateStyle = ISO` for date and timestamp results.
The date ordering setting (`MDY`, `DMY` or `YMD`) does not affect ISO output.
taoPQ leaves session settings unchanged and parses the text returned by the server.
You can inspect the reported setting with [`parameter_status("DateStyle")`](Session.md#connection-and-server-metadata).

* `sys_time` parameters include the UTC offset `+00`. Results require a numeric offset. taoPQ applies it, including any offset minutes or seconds, so the session's time zone need not be UTC.
  The result parser accepts offsets from `-168` through `+169` hours to cover [POSIX session time zones](https://www.postgresql.org/docs/17/datetime-posix-timezone-specs.html), including daylight saving time.
* `local_time` preserves the displayed date and time. It rejects a supplied offset. Use PostgreSQL's `AT TIME ZONE` when you need to resolve a local time in a specific zone.
* `sys_days` and `local_days` are time points. Use `year_month_day` for a SQL `date`.
* `hh_mm_ss` preserves the distinction between `00:00:00` and `24:00:00`. Negative times and times past the end of the day are invalid. Use a duration for elapsed time.

Dates and timestamps must fit between November 24, 4714 BC and December 31, 32767 AD and within the selected C++ representation.
The displayed calendar date and the normalized instant must both fit. C++ year zero corresponds to 1 BC.
PostgreSQL infinity values have no built-in chrono representation.
Invalid calendar values, out-of-range values and inexact conversions throw `std::invalid_argument` for parameters and `tao::pq::conversion_error` for results.

## Intervals

Use PostgreSQL's default `IntervalStyle = postgres` for interval results.
PostgreSQL stores [months, days and microseconds independently](https://www.postgresql.org/docs/17/datatype-datetime.html#DATATYPE-INTERVAL-INPUT).
taoPQ chooses the corresponding field by the duration's period.

| Duration | PostgreSQL storage | Example |
|---|---|---|
| `years`, `months` | Signed 32-bit calendar months | `years(2)` sends 24 months |
| `weeks`, `days` | Signed 32-bit calendar days | `weeks(2)` sends 14 days |
| `hours`, `minutes`, `seconds`, subsecond durations and other periods | Signed 64-bit elapsed microseconds | `24h` sends 86,400,000,000 microseconds |

This mapping applies to duration parameters, including custom durations with the same periods as the standard aliases.
C++ defines `months` and `years` using average durations. taoPQ uses their counts as calendar units when binding an interval.
Around a daylight-saving transition, adding `days(1)` to a timestamp with time zone can advance it by 23 or 25 hours. Adding `24h` advances it by exactly 24 hours.

You can read `1 year 2 mons` as `months(14)`. Reading it as `years` would lose two months and throws.
Likewise, reading `1 day` as `hours`, `24:00:00` as `days`, or a mixed interval such as `1 day 02:00:00` as a single duration throws.
Zero is representable in every supported duration. For mixed intervals, select the components separately or read the original text as `std::string`.
