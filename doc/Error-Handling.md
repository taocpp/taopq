# Error Handling

[Manual](TOC.md) · [By task](How-To.md) · [By API](API.md)

Choose a handler by the failure you can address. Before retrying, answer three questions separately.

1. **Can I reuse the connection?** Use the [recovery checklist](#can-i-reuse-the-connection).
2. **Can I continue the transaction?** A [statement error](#recovering-a-transaction-or-savepoint) can require rollback even when the connection stays open.
3. **Did the operation take effect?** A conversion can fail after a successful write. A lost response can leave the [commit outcome](#transaction-outcomes) unknown.

[Catch an exception](#choosing-an-exception-handler) · [Read diagnostics](#structured-diagnostics) · [Recover](#recovery) · [Check a commit](#transaction-outcomes) · [Decide whether to retry](#retry-decisions)

## Choosing an exception handler

`tao::pq::error` is the common base of taoPQ's operational exception types.
Choose a more specific handler when your application can respond to that failure differently.

### Arguments and results

| Failure | Exception to catch |
|---|---|
| Invalid argument value | `std::invalid_argument` |
| Excessive size or count | `std::length_error` |
| Invalid index | `std::out_of_range` |
| Operation unavailable in the current state | [`std::logic_error`](#standard-exceptions) |
| Unexpected row or column count during conversion or a count mismatch in an [explicit result assertion](Result.md#explicit-result-assertions) | [`tao::pq::result_error`](#result-errors) |
| Invalid field value or unexpected SQL NULL | [`tao::pq::conversion_error`](#result-errors) |

### Connections, capacity and waits

| Failure | Exception to catch |
|---|---|
| Connection establishment fails without a SQLSTATE | `tao::pq::connection_error` |
| libpq reports a failed flush or input read without a retained server error | [`tao::pq::connection_error`](#transport-failures) |
| PostgreSQL reports SQLSTATE class `08` | `tao::pq::connection_exception` |
| The default polling function reports a network failure | `tao::pq::network_error` |
| A synchronous taoPQ wait or deadline expires outside commit, or a [task group deadline](Task-Groups.md#deadlines) expires | [`tao::pq::timeout_reached`](Timeouts.md#errors-and-recovery) |
| A bounded pool has no available capacity | [`tao::pq::pool_exhausted`](#pool-exhaustion) |

### SQL and cancellation

| Failure | Exception to catch |
|---|---|
| PostgreSQL reports [query cancellation](Cancellation.md#query-cancellation) (SQLSTATE `57014`) | `tao::pq::query_canceled` on the thread processing the result, except during [synchronous COPY reader cancellation or COPY writer abort](Bulk-Transfer.md#cancellation-and-abortion), which accept any `57014` |
| Native cancellation request fails | `tao::pq::error` on the thread sending the request |
| Any SQLSTATE exception, including class `08` | `tao::pq::sql_error` |

### Commit and other failures

| Failure | Exception to catch |
|---|---|
| The server confirms rollback with the `ROLLBACK` command tag at commit | [`tao::pq::commit_rolled_back`](#taopqcommit_rolled_back) |
| The outcome of a commit is uncertain | [`tao::pq::transaction_outcome_unknown`](#taopqtransaction_outcome_unknown) |
| `retry_transaction()` fails and its rollback also fails | [`tao::pq::rollback_failed`](#taopqrollback_failed) |
| Other operational failure, including a libpq error result without a usable SQLSTATE | `tao::pq::error` |

A handler for `tao::pq::error` covers the library exceptions above. Standard exceptions and exceptions propagated from application code can also reach the caller.

After catching an exception, check [what remains usable](#recovery) and [whether a retry is safe](#retry-decisions).

### Reporting errors

Use `e.what()` to see why an operation failed. The [tutorial](Getting-Started.md) reports unexpected exceptions once, in the outer handler of `main()`.
Handlers that only clean up and rethrow can leave reporting to the caller.

**Review diagnostics before sharing output or writing production logs.** Messages can contain connection details, SQL or values such as the email address in a duplicate-key error.
Omit or redact sensitive data.

<!-- source: example/tutorial/main.cpp -->
```c++
catch( const std::exception& e ) {
   std::cerr << e.what() << '\n';
   return EXIT_FAILURE;
}
```

Use the exception type to decide how to respond. The wording of `what()` can vary.
For `conversion_error`, inspect the [field and array positions](Result-Type-Conversion.md#diagnostic-fields).
For `sql_error`, inspect the [SQLSTATE](#sqlstate) and [SQL diagnostics](#structured-diagnostics).

## C++ source locations

Every exception derived from `tao::pq::error` provides `location()`.
It returns a `std::source_location` by value without allocating or changing the message returned by `what()`.

When debugging, print the source location alongside the message. File names can include build paths.

```c++
try {
   conn->execute( "SELECT 1 / 0" );
}
catch( const tao::pq::error& e ) {
   const auto where = e.location();
   std::cerr << where.file_name() << ':' << where.line()
             << " in " << where.function_name()
             << ": " << e.what() << '\n';
   throw;
}
```

For errors raised by taoPQ, the location normally identifies the line in taoPQ that constructs the exception.
For built-in result conversions, it identifies where the conversion failed, even when taoPQ adds the field or array position later.
For SQL errors it identifies where taoPQ submitted the error for SQLSTATE dispatch, even if the code is unknown or malformed.
The application call to `execute()` is outside this information. PostgreSQL's own source file, line and function remain
available separately in the [structured diagnostics](#structured-diagnostics).

The exception stores a copy of the location. Copying, moving or rethrowing an exception preserves its origin.
A wrapper such as `transaction_outcome_unknown` has its own location. A nested taoPQ exception retains its original location.
Standard exceptions and exceptions propagated from user code receive no additional information.

When constructing an exception yourself, the default location records the construction site.
To forward an earlier location, pass it as the final constructor argument, for example
`tao::pq::error( "failed", where )` or `tao::pq::sql_error( "failed", "P0001", {}, where )`.
The empty braces supply empty diagnostics.

Function names and column information depend on the compiler.

## Standard exceptions

taoPQ uses standard exceptions for errors it detects in arguments and API usage.

| Exception | Examples |
|---|---|
| `std::invalid_argument` | Invalid [text argument](Statement.md#text-arguments), [notification channel name](Notifications.md#channel-names) or prepared statement name, non-ASCII `char` parameter, unterminated character array, embedded NUL in a text parameter or connection string, invalid pool limits, zero-width slice or wrong number of columns in a [typed COPY insert](Bulk-Transfer.md#writing-rows) |
| `std::length_error` | Excessive parameter count, oversized parameter or negative binary parameter length |
| `std::out_of_range` | Invalid index passed to `at()`, unknown column name or slice outside the row |
| `std::logic_error` | Using a moved-from, consumed or expired [cancellation handle](Cancellation.md#query-cancellation), incorrect transaction order, invalid [transaction start state](Transaction.md#construction-and-failure-guarantees), committing with pending results or an aborted savepoint, starting COPY in pipeline mode, advancing, draining or cancelling a [COPY reader](Bulk-Transfer.md#reader-callbacks) during a read or container collection, accessing a [COPY row](Bulk-Transfer.md#row-access-and-bounds) when none is available, inserting into a finished writer or using typed reads or writes during binary COPY |

Pending results throw `std::logic_error` when they prevent another command, prepared statement management or a pipeline mode change. Keep the owner alive and finish reading the response.
Reading without a pending result, selecting chunk mode without a pending query, using typed binary COPY reads and accessing large objects in an aborted transaction also raise `std::logic_error`.
Nonpositive chunk sizes raise `std::invalid_argument` and oversized large object transfers raise `std::length_error`.

Opening a [second pipeline on the same connection](Pipeline.md#pipeline-ownership) or consuming a synchronization marker before it is due throws `std::logic_error`.
Calling `consume_sync()` without queuing a marker leaves pending results available.

Throughout the API, allocation failures such as `std::bad_alloc` normally propagate unchanged.
This includes failures while constructing exceptions or diagnostics. Individual entries describe exceptions to this rule. Cleanup paths that cannot throw handle failures locally. For example, a pool discards a returned connection if it cannot allocate storage for it.

## Application exceptions

Exceptions thrown by application code during parameter conversion, result conversion or COPY serialization propagate unchanged. This includes custom traits, `to_taopq()` and `from_taopq()`.
[Parameter cleanup](Parameter-Type-Conversion.md#parameter-cleanup) must never throw.
See [errors in custom conversions](Result-Type-Conversion.md#errors-in-custom-conversions) for the difference between a failed argument conversion and an exception from your function.
A failure while binding parameters occurs before the statement is sent. A result conversion can fail after the statement has taken effect.

| Callback or operation | If it throws |
|---|---|
| [Pool session reset](Connection-Pool.md#resetting-sessions-on-checkout) | The pool discards the session and propagates the failure without retrying. With `discard_all`, `try_borrow_idle()` throws `std::logic_error`. |
| [Pool initialization](Connection-Pool.md#initializing-new-connections) | The pool discards the candidate and rethrows the original exception. |
| [Pool validation](Connection-Pool.md#custom-validation) | The pool rejects the connection. A rejected new or reinitialized connection causes `tao::pq::error`. |
| [Pool maintenance notification](Connection-Pool.md#maintenance-notifications) | The pool reports the failure through logging and preserves the operation's outcome. |
| [Logging](Logging.md#logging) | taoPQ suppresses the callback exception and continues the operation. |
| [Server notice capture or handler](Notifications.md#server-notices-and-warnings) | The connection saves the first failure for `take_notice_exception()`. A warning alone does not throw a SQL exception. |
| [Notification handler](Notifications.md#notification-framework) | Explicit delivery propagates immediately. Automatic delivery saves the first failure for `take_notification_exception()`. |
| Custom polling | The exception normally propagates. During [commit](#taopqtransaction_outcome_unknown), an uncertain outcome nests the original exception. Cleanup after a confirmed outcome preserves that outcome. |
| [Destructor cleanup](Logging.md#failure-and-cleanup-events) | Cleanup failures are suppressed and can be observed through the corresponding logging callbacks. |

A [recursive protocol operation on the same connection](Callbacks.md#callback-reentrancy) or replacement of an executing polling function throws `std::logic_error` inside that callback.
Changing the [connection logger](Logging.md#logging) during a call violates a precondition and can cause undefined behavior.
These rules apply to the operation in which the exception occurs. For example, a conversion failure inside pool initialization reaches the caller, while one inside a logging callback is suppressed.

## Operational failures

Catch `tao::pq::error` after any more specific handlers. taoPQ throws this base type directly for the following operational failures.

* An empty query or a missing or unexpected result for a submitted command.
* Native failure to enable chunk mode for a pending query.
* A statement that returns ordinary rows when a COPY operation was expected, or an unexpected `COPY TO STDOUT`.
* [Large object](Large-Object.md) operation failures and short writes.

The message is available through `what()`. [Error verbosity and context](Session.md#error-verbosity-and-context) control libpq formatting without changing structured diagnostic fields. Only `tao::pq::sql_error` and its subclasses carry a SQLSTATE.

Failures in libpq while quoting an identifier (including a notification channel) or computing a password throw `tao::pq::error`.
Exhaustion of the connection's savepoint identifiers also throws `tao::pq::error`.

## Result errors

`tao::pq::result_error` derives from `tao::pq::error`. It covers a mismatch between the returned rows or columns and the requested C++ type.
The [explicit result assertions](Result.md#explicit-result-assertions) throw the same exception when the returned row count, column count or affected row count differs from the expected count.
If the statement reports no affected row count, `expect_rows_affected()` throws `std::logic_error` just like `rows_affected()`.
`result_error` also reports malformed [text COPY rows](Bulk-Transfer.md#reading-rows), including invalid escape sequences and unexpected field counts.
An unexpected command tag or invalid row count on [COPY completion](Bulk-Transfer.md#checking-the-final-response) raises `result_error` on the final read, `table_reader::drain()` or `table_writer::finish()`. The same applies to `table_reader::cancel()` if COPY succeeded before cancellation.

`tao::pq::conversion_error` derives from `result_error` and covers failures to convert individual values, including array elements and COPY fields.
Use its [`diagnostics` member](Result-Type-Conversion.md#diagnostic-fields) to [find the failing row](Result-Type-Conversion.md#find-the-failing-row).
Constructing `conversion_error` with a message and an optional source location leaves the diagnostics empty. Changing the fields does not update the message.
For [COPY recovery](Bulk-Transfer.md#recovering-from-read-errors), a failed field conversion leaves the parsed row available for inspection. A malformed text row is discarded.

Catch `conversion_error` first if you handle these failures differently.
This excerpt assumes the function returns an integer ID and handles reporting for its caller. The message can include a preview of the value. [Check for sensitive data before sharing it](#reporting-errors).

```c++
try {
   return result.as< int >();
}
catch( const tao::pq::conversion_error& e ) {
   std::cerr << "Invalid ID. " << e.what() << '\n';
   throw;
}
catch( const tao::pq::result_error& e ) {
   std::cerr << "Expected one ID. " << e.what() << '\n';
   throw;
}
```

These exceptions describe client-side failures and have no SQLSTATE.
For example, `conn->execute( "SELECT $1", "abc" ).as< int >()` throws `conversion_error` when taoPQ converts the result.
With `conn->execute( "SELECT $1::integer", "abc" )`, PostgreSQL rejects the input with `invalid_text_representation` (SQLSTATE `22P02`).

## SQL errors

When taoPQ reports a PostgreSQL error with a SQLSTATE, it throws `tao::pq::sql_error` or a subclass.
The `sqlstate` member preserves the code supplied by PostgreSQL, including codes unknown to taoPQ.
A well-formed SQLSTATE consists of exactly five ASCII characters, each an uppercase letter or a digit.
taoPQ checks the code before extracting structured diagnostics. A missing or malformed code produces
`tao::pq::error` with the original libpq message. During [commit](#taopqtransaction_outcome_unknown), this error is nested.

<details class="custom-block details">
<summary>Public declarations of <code>error</code> and <code>sql_error</code></summary>

```c++
namespace tao::pq
{
   struct error : std::runtime_error
   {
      explicit error( const char* message,
                      const std::source_location location
                      = std::source_location::current() );

      explicit error( const std::string& message,
                      const std::source_location location
                      = std::source_location::current() );

      [[nodiscard]] auto location() const noexcept
         -> std::source_location;
   };

   struct sql_error : error
   {
      std::string sqlstate;
      sql_diagnostics diagnostics;

      sql_error( const char* what,
                 const std::string_view in_sqlstate,
                 sql_diagnostics&& in_diagnostics = {},
                 const std::source_location location
                 = std::source_location::current() );

      sql_error( const char* what,
                 const std::string_view in_sqlstate,
                 const sql_diagnostics& in_diagnostics,
                 const std::source_location location
                 = std::source_location::current() );
   };
}  // namespace tao::pq
```

</details>

### Structured diagnostics

<details class="custom-block details">
<summary>Members and defaults of <code>sql_diagnostics</code></summary>

```c++
struct sql_diagnostics
{
   std::optional< std::string > severity = std::nullopt;
   std::optional< std::string > severity_localized = std::nullopt;

   std::optional< std::string > message_primary = std::nullopt;
   std::optional< std::string > detail = std::nullopt;
   std::optional< std::string > hint = std::nullopt;

   // PostgreSQL reports one-based character positions.
   std::optional< std::size_t > statement_position = std::nullopt;
   std::optional< std::size_t > internal_position = std::nullopt;
   std::optional< std::string > internal_query = std::nullopt;
   std::optional< std::string > context = std::nullopt;

   std::optional< std::string > schema_name = std::nullopt;
   std::optional< std::string > table_name = std::nullopt;
   std::optional< std::string > column_name = std::nullopt;
   std::optional< std::string > datatype_name = std::nullopt;
   std::optional< std::string > constraint_name = std::nullopt;

   std::optional< std::string > source_file = std::nullopt;
   std::optional< std::size_t > source_line = std::nullopt;
   std::optional< std::string > source_function = std::nullopt;
};
```

</details>

Every `sql_error` and its subclasses expose the [diagnostic fields supplied by libpq](https://www.postgresql.org/docs/17/libpq-exec.html#LIBPQ-PQRESULTERRORFIELD) through `e.diagnostics`, including for an unknown SQLSTATE.
Use these fields to identify the affected object without parsing localized error messages.

```c++
try {
   conn->execute(
      "INSERT INTO users (email) VALUES ($1)", email );
}
catch( const tao::pq::unique_violation& e ) {
   if( ( e.diagnostics.table_name == "users" ) &&
       ( e.diagnostics.constraint_name == "users_email_key" ) ) {
      // e.what() can expose the email address.
      throw duplicate_email();
   }
   throw;
}
```

`tao::pq::sql_diagnostics` is an owning aggregate available from `<tao/pq/sql_diagnostics.hpp>` and `<tao/pq.hpp>`.
For server errors, taoPQ copies the text fields and parses the numeric fields before throwing.
The exception retains no libpq result or connection. Reading the fields in place requires no allocation or parsing.

Catch SQL exceptions by `const` reference. Constructing or copying a SQL exception can allocate and throw.
Copies of the exception or of `e.diagnostics` own independent field values.

When constructing an exception manually, use designated initializers to supply only the fields you need.
Omitted fields are absent. Passing just the message and SQLSTATE leaves all fields absent.

```c++
throw tao::pq::unique_violation(
   "duplicate email address", "23505",
   { .constraint_name = "users_email_key" } );
```

Passing an existing `sql_diagnostics` lvalue copies its fields. Use `std::move` to transfer them from a mutable value.

| Members | Meaning |
|---|---|
| `severity`, `severity_localized` | Non-localized severity such as `ERROR`, and the server's localized severity |
| `message_primary`, `detail`, `hint` | Primary message, additional explanation and suggested action |
| `statement_position` | Error position in the submitted SQL |
| `internal_query`, `internal_position` | SQL generated inside the server and the position within it |
| `context` | Execution context, such as a function call stack |
| `schema_name`, `table_name`, `column_name`, `datatype_name`, `constraint_name` | Object names supplied by the server |
| `source_file`, `source_line`, `source_function` | Location in the PostgreSQL server source code |

Each field is independently optional. Text fields use `std::optional<std::string>`, so a present empty string remains distinct from an absent field.
The two positions and `source_line` use `std::optional<std::size_t>`. Positions count characters starting at one, even for multibyte text.
Missing, malformed, zero or out-of-range numbers leave the corresponding field empty and preserve the original exception type.

For server errors, `e.what()` returns the formatted libpq error message. Use `e.diagnostics.message_primary` for the primary message alone.
For manually constructed exceptions, `e.what()` returns the message supplied to the constructor.
Individual fields can contain the same [sensitive data as the formatted message](#reporting-errors).

### When diagnostics are available

PostgreSQL can report a failure after an operation has started or after some rows have arrived. Inspect the `sql_error` at the point where taoPQ receives the error result.

In a [coroutine task](Event-Loop.md#exceptions-and-recovery), catch failures at the corresponding `co_await`.
Uncaught exceptions propagate through awaiting parents to the driver's poll or the [Asio await expression](Integrations.md#results-and-execution).

| Operation | Where to catch the exception |
|---|---|
| Ordinary or prepared statements | `prepare()` for synchronous preparation errors, `execute()` for synchronous execution errors |
| [Nonblocking prepared statement management](Prepared-Statements.md#nonblocking-prepared-statement-management) | The start method for validation or submission failures, `poll()` for server errors and failures reading the response |
| [Nonblocking queries](Event-Loop.md#running-one-statement) | `query.poll()` or [`stream.poll_next()`](Event-Loop.md#streaming-a-query), even after earlier chunks arrived |
| [Separate sends, manual streaming and pipelines](Transaction.md#statement-execution) | `get_result()` or `try_get_result()` for the failing statement, even after earlier chunks arrived |
| [COPY](Bulk-Transfer.md#transfer-lifecycle) | The reader or writer constructor, the final read or drain, `table_writer::finish()` or a server error other than `57014` during [reader cancellation or writer abort](Bulk-Transfer.md#cancellation-and-abortion) |
| [Nonblocking COPY](Nonblocking-COPY.md#nonblocking-copy) | Startup `poll()`, the final read or drain, `try_finish()` or `try_abort()` (except `57014` during abort). A pending step can still fail. |
| [Deferred constraints](Transaction.md#committing-a-transaction) | `transaction::commit()` for an explicit commit. In autocommit mode, `execute()`, the final `get_result()` or [COPY completion](Bulk-Transfer.md#checking-the-final-response) can report the failure |
| [Implicit pipeline commit](Pipeline.md#deferred-errors-at-synchronization) | `consume_sync()`, `get_result()` or `try_get_result()` after the last statement result. The sync marker still needs to be consumed |

In a pipeline, [a complete statement error consumes one command response](Pipeline.md#recognizing-command-completion). A deferred error at synchronization leaves the marker pending.
Save the original error and [drain all outstanding groups](Pipeline.md#draining-a-pipeline) before leaving pipeline mode.

A pool can return the connection to another borrower before your handler runs. The exception still describes the original failure.
To keep selected diagnostics beyond the handler, copy them instead of storing a reference. To preserve the exception's dynamic type and all its diagnostics for later rethrow, capture `std::current_exception()` in the handler and use `std::rethrow_exception()`.

## SQLSTATE

taoPQ maps all SQLSTATEs listed in Appendix A of [PostgreSQL 17](https://www.postgresql.org/docs/17/errcodes-appendix.html), [18](https://www.postgresql.org/docs/18/errcodes-appendix.html) and [19](https://www.postgresql.org/docs/19/errcodes-appendix.html).
The exception types are available regardless of the libpq version used to build taoPQ or the server version used at runtime.
The mapping for `72000` (`snapshot_too_old`) remains available for older servers.

Look up a class, condition or exception name in the [SQLSTATE index](SQLSTATE.md).

`transaction_timeout` and `idle_session_timeout` represent SQLSTATEs reported by PostgreSQL.
A synchronous client polling timeout normally throws `timeout_reached`. During top-level commit, [confirmation determines the outcome](#transaction-outcomes).
[Application timers](Timeouts.md#client-and-application-deadlines) leave expiry handling to the caller. For server timeouts, see [SQLSTATEs and recovery](Timeouts.md#postgresql-timeouts).

### Class of Error

The first two characters identify the class and the last three identify the condition.
Each recognized class derives from `tao::pq::sql_error`.
Catch a specific condition before its class, then catch `tao::pq::sql_error` for other SQL errors.
For example, `tao::pq::integrity_constraint_violation` catches both `unique_violation` (`23505`) and `foreign_key_violation` (`23503`).
An unknown condition in a recognized class throws the class exception itself. An unknown class throws `tao::pq::sql_error`.
In both cases, `sqlstate` preserves the full five-character code.

### Specific Error Conditions

Exception names generally follow PostgreSQL's condition names. Two mappings use distinct names:

* `00000` (`successful_completion`) maps to `tao::pq::success`. A successful PostgreSQL response does not trigger a SQL exception.
* `39004` maps to `tao::pq::external_null_value_not_allowed` to distinguish it from `22004` (`tao::pq::null_value_not_allowed`).

When PostgreSQL uses a condition name in several classes, the C++ name takes a class argument.
For example, `string_data_right_truncation<warning>` represents `01004` and `string_data_right_truncation<data_exception>` represents `22001`.
The [condition list](SQLSTATE.md#conditions) includes the specializations for SQL routines and external routines.

## Recovery

[Reuse table](#connection-reuse-after-failure) · [Transactions](#recovering-a-transaction-or-savepoint) · [Nonblocking operations](#recovering-nonblocking-operations) · [Pool checkouts](#returning-a-pooled-connection) · [Commit](#transaction-outcomes) · [Examples](#recovery-examples) · [Retries](#retry-decisions)

### Can I reuse the connection?

1. **Check `is_open()`.** If it returns `false`, obtain another connection.
2. **Finish outstanding work.** Process the original response and any cancellation attempt. Finish active [streams, transfers or pipelines](#specialized-operations).
3. **Check `transaction_status()`.** For `transaction_status::error`, roll back the failed savepoint or transaction.
4. **Use the current owner.** Continue through the current transaction or finish it before starting unrelated work.
5. **Check session state.** Restore application settings or [discard the checkout](#returning-a-pooled-connection) if the next borrower should not inherit them.

> [!IMPORTANT]
> **Decide separately whether to [retry the operation](#retry-decisions).** A failed statement can leave the connection usable. A write can succeed even if you lose the connection before receiving its response.

### Connection reuse after failure

The table assumes the connection was usable before the failure and any required cleanup succeeds. SQL error rows assume an open connection and a complete response.
For [specialized operations](#specialized-operations), finish the protocol steps below before issuing new commands.

| What happened | Reuse? | Next step |
|---|---|---|
| Parameter conversion failed before submission | Yes | Correct the input. No new statement was sent. |
| [Absolute deadline](Timeouts.md#one-deadline-for-a-request) prevented synchronous statement submission | Yes | Clear or replace the deadline before continuing. |
| [Result conversion](Result-Type-Conversion.md#after-a-conversion-failure) failed after completion | Yes | Inspect the retained result. The command already ran. |
| SQL error in autocommit | Yes | Handle the error and continue. |
| SQL error in a database transaction | After recovery | Roll back the transaction. |
| SQL error inside a savepoint | After recovery | Roll back the child to resume the parent. |
| [Statement or lock timeout](Timeouts.md#postgresql-timeouts) | After recovery | Apply the SQL error rule for the current transaction context. |
| PostgreSQL reported `query_canceled` | After recovery | Finish any cancellation dispatch and recover the transaction if needed. |
| [Cancellation dispatch](Cancellation.md#cancellation-outcomes) failed | Depends | Resolve the original response. Discard the connection if a late request could affect later work. |
| [Application deadline](Timeouts.md#deadlines-in-an-event-loop) expired | Depends | Finish recovery within the remaining budget or abandon the work. |
| Allocation failed (`std::bad_alloc`) while constructing a result | Depends | Check for closure and unfinished work. Verify the outcome of a write before retrying. |
| Native chunk mode selection failed during `stream_start()` | No | The statement was submitted. Check the outcome before retrying. |
| Pending `query_attempt` or `query_stream` destroyed or overwritten | No | Obtain a new connection. |
| [Direct transaction](Transaction.md#direct-transactions) abandoned with unread results | No | Check whether the command took effect. |
| Last owner of a [pipeline](Pipeline.md#abandonment-and-reuse) released with unread responses or an unsynchronized group | No | Check [which groups may have committed](Pipeline.md#what-confirms-a-commit) before retrying. |
| Final [synchronous polling timeout](Timeouts.md#client-side-waits) or [incomplete synchronous response](Connection.md#interrupted-synchronous-operations) | No | Obtain a new connection and check the write outcome. |
| [Transport failure](#transport-failures), explicit closure or unexpected COPY during nonblocking query retrieval | No | Release the closed connection and obtain another one. |
| Transaction rollback or savepoint release failed after dispatch | No | Release the [finished handle](Transaction.md#rollback-outcomes) and obtain a new connection. |
| [Commit outcome unknown](#taopqtransaction_outcome_unknown) | No | [Reconcile the operation](#reconciling-an-uncertain-write) on another connection before retrying. |

### What connection status tells you

[Session status](Session.md#checking-status) describes libpq's view. Even `c->is_open() && c->is_idle()` can be true while taoPQ holds a provisional result or a direct transaction still owns the connection.

| Observation | What you know | What to consider |
|---|---|---|
| `is_open()` | libpq considers the connection open. | A later I/O operation can still fail. |
| `is_idle()` | libpq reports no active command or database transaction. | Check for unfinished retrieval, a current owner or pipeline mode. |
| `!is_busy()` | The next native result call would not wait for input. | The response may still need more input to finish. |
| `transaction_status::error` | The transaction has failed. | Check which savepoint or transaction to roll back. |
| SQL exception | PostgreSQL supplied a diagnostic. | Check `is_open()`. taoPQ preserves the SQL error even if [later I/O fails](#transport-failures). |

### Recovering a transaction or savepoint

In autocommit, an ordinary SQL error needs no rollback once you have consumed the complete response.
Inside a failed transaction, roll back the [current handle](Transaction.md#transaction-ordering). Call `tr->rollback()` for a top-level transaction or `child->rollback()` to return to the parent after a savepoint error.
For [nonblocking control](Transaction.md#nonblocking-control), call `rollback_start()` on the same owner and poll the returned attempt to completion.

**If you see `in_failed_sql_transaction` (`25P02`), look for the first error.**
PostgreSQL rejected a later command because the transaction was already aborted. Preserve the original [SQL diagnostics](#structured-diagnostics).
See the [savepoint recovery table](Transaction.md#savepoint-recovery-decisions) and [rollback examples](#recovery-examples).

### Recovering nonblocking operations

Keep a [pending attempt](Event-Loop.md#attempt-lifetime) alive and continue polling it. To stop a query and keep the session, [request cancellation](Cancellation.md#graceful-cancellation).
If dispatch finishes first, keep reading the response. If the query finishes first, finish dispatch before issuing another command, including rollback.

Destroying a pending `query_attempt` or `query_stream` closes its connection without waiting or sending a cancellation request. Remove its socket watch first.

```c++
{
   auto query = c->execute_start( "SELECT 1" );
   // The attempt is still pending because we never polled it.
}
// c->is_open() is now false.
```

Keep your transaction or savepoint handle until you finish it. [Abandoning a transaction started nonblockingly](Transaction.md#transaction-destruction) closes the connection.
The same applies when a nonblocking operation releases the last owner of a transaction that needs rollback, even if it started synchronously.

The [cancellation example](../example/cancellation/main.cpp) drives both sockets, rolls back and verifies reuse.
The [event-loop example](../example/event_loop/transaction.hpp) handles a [pending commit](Event-Loop.md#handling-an-in-flight-commit) separately so it can report the outcome.

### Returning a pooled connection

Keep a checkout reference while deciding whether the session is safe for another borrower.
After rollback, a connection can pass the [pool reuse checks](Connection-Pool.md#reuse-checks) and still carry [session settings from earlier work](Connection-Pool.md#session-state).
If those settings or a possible late cancellation make reuse unsafe, call [`c->discard_on_return()`](Connection.md#discard-on-return) before releasing the checkout.
You can return a healthy session after recovering from an ordinary SQL or conversion error.

The checkout occupies a slot until its [last owner](Connection-Pool.md#ownership-and-return) releases it, even after closure.
A transaction, pending query or cancellation attempt can keep it alive. An unused cancellation handle holds only a weak reference.

### Specialized operations

| Operation | Before reusing the connection |
|---|---|
| [`query_stream`](Event-Loop.md#streaming-a-query) | Drain with `poll_next()` before attempting rollback or reuse. |
| [Manual streaming](Transaction.md#stopping-a-stream-early) | Drain the response or roll back the enclosing database transaction or savepoint. A direct transaction requires draining. |
| Poll callback interrupted manual result retrieval | If still open and the next result has yet to be retrieved, resume with `get_result()` or [`try_get_result()`](Transaction.md#nonblocking-result-retrieval) on the same owner. |
| [Pipeline](Pipeline.md#recovering-from-failures) SQL error | Drain all groups and finish the pipeline before rolling back a failed transaction. |
| [Pipeline result conversion](Pipeline.md#exceptions-and-result-processing) failed | Resume at the next expected response. Check whether it is [safe to synchronize an open group](Pipeline.md#partially-submitted-groups). |
| [COPY reader](Bulk-Transfer.md#recovering-from-read-errors) | A field conversion error leaves the current row available. Resume reading, [drain or cancel](Bulk-Transfer.md#stopping-a-reader-early). |
| [COPY writer](Bulk-Transfer.md#recovering-a-writer) | Check whether any part of the insertion was sent before retrying. Drive [nonblocking cleanup](Nonblocking-COPY.md#stopping-a-transfer) to completion. |
| Notice or automatic notification handler threw | Retrieve the saved exception with `take_notice_exception()` or `take_notification_exception()`. Explicit notification delivery propagates exceptions directly. A handler failure alone says nothing about commit success. |

### Transaction outcomes

For a managed top-level commit, identify **which operation raised the exception and when**. The same [commit outcomes](Transaction.md#top-level-commit-outcomes) apply to `commit()` and [nonblocking commit](Transaction.md#reporting-a-nonblocking-commit).
Catch specific exceptions before `tao::pq::error`. Both `commit_rolled_back` and `transaction_outcome_unknown` derive directly from that base, so a `sql_error` handler misses both.

| Exception at this stage | What you know |
|---|---|
| `std::logic_error` from a [local precondition](Transaction.md#before-submission) | No command was submitted. Resolve the outstanding work or ownership conflict. |
| `timeout_reached` before synchronous commit submission | The transaction remains current. [Clear or extend the deadline](Timeouts.md#deadlines-during-transaction-completion) before finishing it. |
| `connection_error` because the connection was already closed | This call could not submit `COMMIT`. Obtain another connection. |
| [`commit_rolled_back`](#taopqcommit_rolled_back) | PostgreSQL rolled back the transaction. Look for the earlier statement error. |
| `sql_error` reporting a definitive commit rejection | The transaction ended without committing. Inspect the [diagnostics](#structured-diagnostics). |
| [`transaction_outcome_unknown`](#taopqtransaction_outcome_unknown) | The write might have committed. Reconcile it before replay. |

A nested exception explains a failure to confirm the outcome. Even a nested `serialization_failure` cannot establish rejection or justify automatic replay.
After a confirmed rollback or rejection, no additional rollback is needed. Apply the [retry criteria](#retry-decisions) to the entire transaction.
For an aborted savepoint, [roll back the child](Transaction.md#savepoint-recovery-decisions) before resuming the parent.

An interrupted response to manual transaction SQL, an autocommit write or an implicit pipeline transaction can leave the outcome uncertain without a dedicated commit exception.
For [pipeline writes](Pipeline.md#what-confirms-a-commit), check each implicit group through its synchronization marker, including [later groups](Pipeline.md#deciding-whether-to-retry).

### Reconciling an uncertain write

Suppose an application creates an order. Generate an operation ID **once per logical request**, before starting the transaction.
Keep the ID and the original request across attempts. Give `orders.operation_id` a non-null unique constraint and store the ID with the order.

```sql
INSERT INTO orders (operation_id, customer_id, amount)
VALUES ($1, $2, $3)
```

If commit confirmation is lost, taoPQ closes the connection and neither retries the managed commit nor sends a rollback. Use another connection to look up that same ID. Read from a session that can see recent commits. A lagging replica can miss the order.

```sql
SELECT customer_id, amount
FROM orders
WHERE operation_id = $1
```

- **Matching order.** Use the recorded result. Avoid creating a second order.
- **Different request under the same ID.** Treat this as a conflict. Uniqueness alone cannot verify the request contents.
- **No row yet.** The original transaction may still be completing. Keep the outcome unresolved or retry only through a procedure that safely handles a concurrent or completed insert with the same ID and verifies the stored request.

This lookup covers the order recorded by the transaction. Reconcile external effects such as payment requests or messages separately.

### Recovery examples

Each example assumes a fresh, idle `connection` created with `tao::pq::connection::create()`, or a `pool` created with `tao::pq::connection_pool::create()` in the last example. Include `<tao/pq.hpp>`, `<iostream>` and `<stdexcept>`.

**Roll back an aborted transaction.** The rollback ends the transaction. Start new work through the connection.

```c++
const auto tr = connection->transaction();

try {
   tr->execute( "SELECT 1 / 0" );
}
catch( const tao::pq::division_by_zero& ) {
   tr->rollback();
}

connection->execute( "SELECT 1" );
```

**Keep the parent transaction.** This statement deliberately fails. Roll back the child before resuming the parent.

```c++
const auto parent = connection->transaction();
const auto child = parent->subtransaction();

try {
   child->execute( "SELECT 1 / 0" );
}
catch( const tao::pq::division_by_zero& ) {
   child->rollback();
}

parent->execute( "SELECT 1" );
parent->commit();
```

When the statement can succeed, [release the savepoint outside the statement handler](Transaction.md#recovering-from-an-expected-conflict) so release failures propagate separately.

**Handle a rejected commit.** A deferred constraint lets the insert succeed before PostgreSQL rejects the transaction.

```c++
const auto tr = connection->transaction();
tr->execute(
   "CREATE TEMP TABLE ids "
   "(id integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
tr->execute( "INSERT INTO ids (id) VALUES ($1), ($1)", 1 );

try {
   tr->commit();
}
catch( const tao::pq::unique_violation& e ) {
   std::cerr << "Commit rejected. SQLSTATE "
             << e.sqlstate << ": " << e.what() << '\n';
}
```

**Preserve an uncertain outcome.** This example deliberately interrupts the wait for the commit response. For a real write, retain an application operation ID so the caller can check its effects on a new connection.

```c++
const auto tr = connection->transaction();
tr->execute( "SELECT 1" );

connection->set_poll_callback(
   []( auto, auto ) -> tao::pq::poll::status {
      throw std::runtime_error( "Interrupted wait" );
   } );

try {
   tr->commit();
}
catch( const tao::pq::transaction_outcome_unknown& e ) {
   std::cerr << e.what()
             << "\nCheck commit status before retrying.\n";
   throw;  // The caller must reconcile the outcome.
}
```

**Resume an interrupted asynchronous wait.** This example intentionally interrupts the first socket wait. Buffered results can bypass the callback. Keep the direct transaction alive and read the original response once polling works again.

```c++
struct interrupted {};

const auto tr = connection->direct();
tr->send( "SELECT $1", 42 );

connection->set_poll_callback(
   []( auto, auto ) -> tao::pq::poll::status {
      throw interrupted{};
   } );

try {
   (void)tr->get_result();
   connection->reset_poll_callback();
}
catch( const interrupted& ) {
   connection->reset_poll_callback();
   std::cout << tr->get_result().as< int >() << '\n';
}
```

**Discard a pool checkout.** Mark it before changing session state that another borrower should never inherit. The pool discards it when the last owner releases it, including during stack unwinding.

```c++
{
   const auto checkout = pool->connection();
   checkout->discard_on_return();
   checkout->execute(
      "CREATE TEMP TABLE private_work (id integer)" );
}
```

### Retry decisions

Only [`retry_transaction()`](Transaction.md#retrying-transactions) automatically retries a transaction. Check the [automatic replay rules](Transaction.md#failure-and-replay-rules), especially after [savepoint recovery](Transaction.md#savepoints-and-automatic-retries).
In an event loop, [decide whether to replay](Transaction.md#deciding-whether-to-replay) after transaction cleanup or a definitive commit outcome.

The table below guides application decisions. When [replay is safe](Transaction.md#replay-safety) and a retry is appropriate, start a new transaction and repeat the application logic that chose the SQL and its parameters. Include the commit in the attempt. See [PostgreSQL's serialization failure guidance](https://www.postgresql.org/docs/17/mvcc-serialization-failure-handling.html).

| Failure | Retry guidance |
|---|---|
| `serialization_failure` (`40001`) | Retry the complete transaction if its effects are safe to repeat. |
| `deadlock_detected` (`40P01`) | A whole-transaction retry often succeeds. Investigate recurring lock ordering conflicts. |
| `unique_violation` (`23505`) | No automatic retry. Retry only if application logic can resolve the conflict, for example by choosing a new key. |
| `query_canceled` (`57014`) | Respect the cancellation or deadline. Decide explicitly whether to start again. |
| Connection failure | Establish whether the write could have committed. Reconnect before retrying. |
| `transaction_outcome_unknown` | Reconcile the operation first or use an idempotent operation that safely tolerates repetition. |
| Parameter or result conversion error | Fix the input or conversion. Repeating the SQL can duplicate an already successful write. |

Use `max_attempts` and [`deadline`](Transaction.md#one-deadline-across-attempts) together to bound retries.
If you use GCC on macOS, check the [nested exception workaround](Installation.md#gcc-on-macos) before calling `std::rethrow_if_nested()`.
If the deadline prevents an otherwise eligible retry after cleanup, catch `timeout_reached` and use `std::rethrow_if_nested()` to inspect the original `serialization_failure` or `deadlock_detected` and its diagnostics.
An ordinary timeout can have no nested cause. When the last permitted attempt fails and cleanup succeeds, the original SQL error takes precedence.
If the helper's rollback fails, catch [`rollback_failed`](#taopqrollback_failed) to inspect both exceptions. A savepoint destructor preserves the original exception during unwinding.
A [confirmed or uncertain commit](Transaction.md#committing-a-transaction) keeps its outcome regardless of deadline expiry.

Database rollback cannot undo external effects such as sending an email. Defer those effects until the commit is confirmed or make them safe to repeat.

## Pool Exhaustion

When a [bounded connection pool](Connection-Pool.md#connection-limits) has no reusable connection and cannot reserve another slot, `connection()`, [`connection_start()`](Connection-Pool.md#nonblocking-checkout) and `execute()` throw `tao::pq::pool_exhausted`.
This exception derives directly from `tao::pq::error` and has no SQLSTATE. The pool has not sent the requested statement.
During [pooled transaction retries](Connection-Pool.md#checkout-and-backoff), exhaustion can also occur after backoff, before the next attempt starts.
Release an existing checkout or use a connection you already hold. If you need to defer the request, [compare checkout methods and arrange a retry](Connection-Pool.md#choosing-a-checkout-method).
With the default `preserve` policy, [`try_borrow_idle()`](Connection-Pool.md#application-managed-creation) returns an empty pointer when no suitable connection is idle.

## Connection Errors

A failed [connection attempt](Connection.md) throws `tao::pq::connection_error` when libpq provides only an error message.
For [structured connection parameters](Connection.md#structured-connection-parameters), invalid text and empty keywords throw `std::invalid_argument` when the entry is constructed. libpq rejects unknown options when opening a connection, which can happen after pool creation.
The same exception reports a missing or unsupported [database or client encoding](Connection.md#creating-a-connection) during connection creation.
This type derives directly from `tao::pq::error`. Use `what()` for the message.

PostgreSQL errors in SQLSTATE class `08` derive from `tao::pq::connection_exception`, which derives from `tao::pq::sql_error`.
For example, SQLSTATE `08006` throws `tao::pq::connection_failure`. A reported `08000` throws `tao::pq::connection_exception` itself.

### Transport failures

When `PQflush()` returns `-1` or `PQconsumeInput()` returns `0`, taoPQ closes the connection and throws `tao::pq::connection_error` with the failing operation and any available libpq message.
This includes manual event-loop I/O, notification reads and the same I/O inside synchronous operations and nonblocking attempts.

If taoPQ has already received a server error with a valid SQLSTATE for the response it is finishing, it preserves the typed exception and structured diagnostics when further I/O fails. The connection is still closed.
libpq can defer a write error to receive a more informative server response. Continue reading results after a successful flush. taoPQ does not issue extra reads to search for diagnostics after an explicit I/O failure.

Check `is_open()` before attempting recovery. A complete SQL error response can leave the connection usable. Check the transaction status to determine whether rollback is needed.
Failures from the default operating-system polling function raise `network_error`. See [custom polling exceptions](#application-exceptions) and [commit outcomes](#taopqtransaction_outcome_unknown).

## Other Exceptions

### `tao::pq::rollback_failed`

If [`retry_transaction()`](Transaction.md#final-outcomes) on a connection or pool tries to roll back a failed attempt and that rollback throws, taoPQ closes the connection and stops retrying.
Catch `rollback_failed` before its direct base `tao::pq::error`. A handler for `timeout_reached` or `sql_error` alone misses this failure.

```c++
struct rollback_failed : error
{
   std::exception_ptr original_exception;
   std::exception_ptr rollback_exception;

   rollback_failed( std::exception_ptr original,
                    std::exception_ptr rollback,
                    const std::source_location location =
                       std::source_location::current() );
};
```

Both pointers are nonempty when taoPQ throws this exception. `original_exception` holds the failure that triggered rollback. `rollback_exception` holds the failure during cleanup.
Use `std::rethrow_exception()` on each separately to inspect its type and diagnostics. Application callbacks can throw values outside the `std::exception` hierarchy.

The [reservation example](../example/transaction_retry/main.cpp) catches each cause inside `report_failure()` so it can report both.

<!-- source: example/transaction_retry/main.cpp -->
```c++
catch( const tao::pq::rollback_failed& e ) {
   report_failure( "Reservation", e.original_exception );
   report_failure( "Rollback", e.rollback_exception );
   return EXIT_FAILURE;
}
```

Before repeating any work, check [replay safety](Transaction.md#replay-safety) even if the original exception was a serialization failure.
Calling [`rollback()` yourself](Transaction.md#rollback-outcomes) propagates the rollback error directly.

### `tao::pq::commit_rolled_back`

Both [`transaction::commit()`](Transaction.md#committing-a-transaction) and [polling a nonblocking commit](Transaction.md#reporting-a-nonblocking-commit) throw `tao::pq::commit_rolled_back` when PostgreSQL confirms a rollback with the `ROLLBACK` command tag.
The exception derives directly from `tao::pq::error`, so existing handlers for that base class still catch it.
The command tag carries no SQLSTATE.

If PostgreSQL definitively rejects `COMMIT`, taoPQ preserves the corresponding SQLSTATE exception.
For example, a deferred unique constraint violation throws `tao::pq::unique_violation` (SQLSTATE `23505`).

### `tao::pq::transaction_outcome_unknown`

[`transaction::commit()`](Transaction.md#committing-a-transaction) and [nonblocking commit](Transaction.md#nonblocking-transaction-control) throw this exception when the server may have committed the transaction but taoPQ cannot establish the outcome.
It derives directly from `tao::pq::error`. A timeout, connection failure, missing or unexpected response, or exception from a polling callback can cause it.
A COMMIT error with a missing or malformed SQLSTATE leaves the outcome uncertain.
The same applies to SQLSTATE class `08` (connection exceptions) and `40003` (statement completion unknown).

The original exception is nested. With [GCC on macOS](Installation.md#gcc-on-macos), inspecting the cause can terminate the process unless both taoPQ and the application use the workaround.
Report the uncertain outcome first. The nested exception explains why confirmation failed, even when the cause is a timeout.

```c++
try {
   tr->commit();
}
catch( const tao::pq::transaction_outcome_unknown& e ) {
   std::cerr << e.what() << '\n';

   try {
      std::rethrow_if_nested( e );
   }
   catch( const tao::pq::sql_error& cause ) {
      std::cerr << "SQLSTATE " << cause.sqlstate << ": "
                << cause.what() << '\n';
   }
   catch( const std::exception& cause ) {
      std::cerr << "Cause: " << cause.what() << '\n';
   }
   catch( ... ) {
      // A polling callback can throw any type.
      std::cerr
         << "Nested cause is not a std::exception.\n";
   }
   throw;  // Preserve the uncertain outcome for the caller.
}
```

Local checks such as transaction ordering and pending results still throw `std::logic_error` before dispatch.
If the connection is already closed before taoPQ attempts the commit, it throws `tao::pq::connection_error`.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
