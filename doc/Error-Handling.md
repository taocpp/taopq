# Error Handling

## Choosing an exception handler

`tao::pq::error` is the common base of taoPQ's operational exception types.
Choose a more specific handler when your application can respond to that failure differently.

| Failure | Exception to catch |
|---|---|
| Invalid argument value | `std::invalid_argument` |
| Excessive size or count | `std::length_error` |
| Invalid index | `std::out_of_range` |
| Operation unavailable in the current state | [`std::logic_error`](#standard-exceptions) |
| Connection establishment fails without a SQLSTATE | `tao::pq::connection_error` |
| libpq reports a failed flush or input read without a retained server error | [`tao::pq::connection_error`](#transport-failures) |
| PostgreSQL reports SQLSTATE class `08` | `tao::pq::connection_exception` |
| PostgreSQL reports [query cancellation](Connection.md#query-cancellation) (SQLSTATE `57014`) | `tao::pq::query_canceled` on the thread processing the result, except during [COPY writer abort](Bulk-Transfer.md#aborting-copy-and-handling-errors), which accepts any `57014` |
| Native cancellation request fails | `tao::pq::error` on the thread sending the request |
| Any SQLSTATE exception, including class `08` | `tao::pq::sql_error` |
| Unexpected row or column count during conversion or a count mismatch in an [explicit result assertion](Result.md#explicit-result-assertions) | [`tao::pq::result_error`](#result-errors) |
| Invalid field value or unexpected SQL NULL | [`tao::pq::conversion_error`](#result-errors) |
| The default polling function reports a network failure | `tao::pq::network_error` |
| The operation reaches its polling or absolute deadline | `tao::pq::timeout_reached` |
| A bounded pool has no available capacity | [`tao::pq::pool_exhausted`](#pool-exhaustion) |
| Other operational failure, including a libpq error result without a usable SQLSTATE | `tao::pq::error` |
| The outcome of a commit is uncertain | [`tao::pq::transaction_outcome_unknown`](#taopqtransaction_outcome_unknown) |

A handler for `tao::pq::error` covers the library exceptions above. Standard exceptions and exceptions propagated from application code can also reach the caller.

See [Recovery](#recovery) for what to do after catching an exception.

## C++ source locations

Every exception derived from `tao::pq::error` provides `location()`.
It returns a `std::source_location` by value without allocating or changing the message returned by `what()`.

```c++
try {
   conn->execute( "SELECT 1 / 0" );
}
catch( const tao::pq::error& e ) {
   const auto where = e.location();
   std::cerr << where.file_name() << ':' << where.line() << " in "
             << where.function_name() << ": " << e.what() << '\n';
   throw;
}
```

For errors raised by taoPQ, the location normally identifies the line in taoPQ that constructs the exception.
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

Treat location details as debugging information. File names can include build paths, and function names and column information
depend on the compiler. Rebuild the library and its consumers together when upgrading because the exception layout has changed.

## Standard exceptions

taoPQ uses standard exceptions for errors it detects in arguments and API usage.

| Exception | Examples |
|---|---|
| `std::invalid_argument` | Invalid [text argument](Statement.md#text-arguments), [notification channel name](Connection.md#channel-names) or prepared statement name, non-ASCII `char` parameter, unterminated character array, embedded NUL in a text parameter or connection string, invalid pool limits, zero-width slice or wrong number of columns in a [typed COPY insert](Bulk-Transfer.md#writing-rows) |
| `std::length_error` | Excessive parameter count, oversized parameter or negative binary parameter length |
| `std::out_of_range` | Invalid index passed to `at()`, unknown column name or slice outside the row |
| `std::logic_error` | Using a moved-from, consumed or expired [cancellation handle](Connection.md#query-cancellation), recursive binding or replacement with arguments on a [dynamic parameter list](Statement.md#dynamic-parameters), incorrect transaction order, invalid [transaction start state](Transaction.md#construction-and-failure-guarantees), committing with pending results or an aborted savepoint, starting COPY in pipeline mode, recursively advancing or cancelling a [COPY reader](Bulk-Transfer.md#reader-callbacks), accessing a [COPY row](Bulk-Transfer.md#row-access-and-bounds) when none is available, inserting into a finished writer or using typed reads or writes during binary COPY |

**Migration.** Pending results now cause `std::logic_error` when they prevent another command, prepared statement management or a pipeline mode change. Keep the owner alive and finish reading the response. For premature pipeline exit, queue any missing synchronization point and consume all results and markers before retrying.
Reading without a pending result, selecting a streaming mode without a pending query, using typed binary COPY reads and accessing large objects in an aborted transaction also raise `std::logic_error`.
Nonpositive chunk sizes raise `std::invalid_argument` and oversized large object transfers raise `std::length_error`.

These local errors previously raised exceptions derived from `tao::pq::error`. Handlers for `tao::pq::error` or `std::runtime_error` no longer catch them, and standard exceptions have no `location()`.
Catch `std::invalid_argument`, `std::length_error` and `std::out_of_range` before their base `std::logic_error` if you need to distinguish them.
A missing connection socket now raises `tao::pq::connection_error`, which remains catchable as `tao::pq::error`.

Conflicting [pipeline ownership](Transaction.md#pipeline-ownership) and attempts to consume a synchronization marker before it is due throw `std::logic_error`.
This includes calling `consume_sync()` without queuing a marker, which previously threw `tao::pq::error`. Pending results remain available.

Allocation failures such as `std::bad_alloc` normally propagate unchanged. Cleanup paths that cannot throw handle failures locally. For example, a pool discards a returned connection if it cannot allocate storage for it.

## Application exceptions

Exceptions from parameter and result conversions propagate unchanged. This includes custom traits, `to_taopq()`, `from_taopq()` and COPY serialization.
A failure while binding parameters occurs before the statement is sent. A result conversion can fail after the statement has taken effect.

| Callback or operation | If it throws |
|---|---|
| [Pool session reset](Connection-Pool.md#resetting-sessions-on-checkout) | The pool discards the session and propagates the failure without retrying. With `discard_all`, `try_borrow()` throws `std::logic_error`. |
| [Pool initialization](Connection-Pool.md#initializing-new-connections) | The pool discards the candidate and rethrows the original exception. |
| [Pool validation](Connection-Pool.md#custom-validation) | The pool rejects the connection. A rejected new or reinitialized connection causes `tao::pq::error`. |
| [Pool maintenance notification](Connection-Pool.md#maintenance-notifications) | The pool reports the failure through logging and preserves the operation's outcome. |
| [Logging](Connection.md#logging) | taoPQ suppresses the callback exception and continues the operation. |
| [Server notice capture or handler](Connection.md#server-notices-and-warnings) | The connection saves the first failure for `take_notice_exception()`. A warning alone does not throw a SQL exception. |
| [Notification handler](Connection.md#notification-framework) | Explicit delivery propagates immediately. Automatic delivery saves the first failure for `take_notification_exception()`. |
| Custom polling | The exception normally propagates. During [commit](#taopqtransaction_outcome_unknown), an uncertain outcome nests the original exception. Cleanup after a confirmed outcome preserves that outcome. |
| [Destructor cleanup](Connection.md#failure-and-cleanup-events) | Cleanup failures are suppressed and can be observed through the corresponding logging callbacks. |

A [prohibited operation from a callback](Connection.md#callback-reentrancy), including replacement of an executing polling function, throws `std::logic_error` inside that callback.
These rules apply to the operation in which the exception occurs. For example, a conversion failure inside pool initialization reaches the caller, while one inside a logging callback is suppressed.

## Operational failures

Catch `tao::pq::error` after any more specific handlers. taoPQ throws this base type directly for the following operational failures.

* An empty query or a missing or unexpected result for a submitted command.
* Native failure to enable single-row or chunked mode for a pending query.
* A statement that returns ordinary rows when a COPY operation was expected, or an unexpected `COPY TO STDOUT`.
* [Large object](Large-Object.md) operation failures and short writes.

These failures previously threw `std::runtime_error` directly. Existing handlers for `std::runtime_error` still catch them because `tao::pq::error` derives from it.
The message is available through `what()`. [Error verbosity and context](Connection.md#error-verbosity-and-context) control libpq formatting without changing structured diagnostic fields. Only `tao::pq::sql_error` and its subclasses carry a SQLSTATE.

Failures reported by libpq while escaping a notification channel identifier or computing a password now throw `tao::pq::error` with libpq's message. Update handlers that previously caught `std::invalid_argument` for these operations.
Exhausting the connection's internal savepoint identifiers also throws `tao::pq::error` (previously `std::overflow_error`).

## Result errors

`tao::pq::result_error` derives from `tao::pq::error`. It covers a mismatch between the returned rows or columns and the requested C++ type.
The [explicit result assertions](Result.md#explicit-result-assertions) throw the same exception when the returned row count, column count or affected row count differs from the expected count.
If the statement reports no affected row count, `expect_rows_affected()` throws `std::logic_error` just like `rows_affected()`.
It also reports malformed [text COPY rows](Bulk-Transfer.md#reading-rows), including invalid escape sequences and unexpected field counts.
An unexpected command tag or invalid row count on [COPY completion](Bulk-Transfer.md#finishing-a-transfer) raises `result_error` in `table_writer::commit()`, the final read or `table_reader::cancel()` when COPY completed before cancellation.
Its subclass `tao::pq::conversion_error` covers failures to convert individual values, including array elements and COPY fields.
For [COPY recovery](Bulk-Transfer.md#recovering-from-read-errors), a failed field conversion leaves the parsed row available for inspection. A malformed text row is discarded.
Catch the subclass first if you handle these failures differently.

```c++
try {
   const auto id = result.as< int >();
   std::cout << id << '\n';
}
catch( const tao::pq::conversion_error& e ) {
   std::cerr << "Invalid integer or unexpected NULL. " << e.what() << '\n';
}
catch( const tao::pq::result_error& e ) {
   std::cerr << "Expected one row and one column. " << e.what() << '\n';
}
```

These exceptions describe client-side failures and have no SQLSTATE.
For example, converting the text returned by `SELECT 'abc'` to `int` throws `conversion_error`.
In contrast, PostgreSQL rejects `SELECT 'abc'::integer` with `invalid_text_representation` (SQLSTATE `22P02`).

### Migrating result handlers

Use `result_error` for row and column count mismatches previously reported as `std::runtime_error` or `std::out_of_range`.
Use `conversion_error` for built-in conversions that previously threw `std::invalid_argument`, `std::out_of_range`, `std::overflow_error`, `std::underflow_error` or `std::runtime_error`.
Both types derive indirectly from `std::runtime_error`. Explicit invalid indices and slice bounds still throw `std::out_of_range`.
Exceptions from [user-defined conversions](Result-Type-Conversion.md#conversion-errors) propagate unchanged.

## SQL errors

When taoPQ reports a PostgreSQL error with a SQLSTATE, it throws `tao::pq::sql_error` or a subclass.
The `sqlstate` member preserves the code supplied by PostgreSQL, including codes unknown to taoPQ.
A well-formed SQLSTATE consists of exactly five ASCII characters, each an uppercase letter or a digit.
taoPQ checks the code before extracting structured diagnostics. A missing or malformed code produces
`tao::pq::error` with the original libpq message. During [commit](#taopqtransaction_outcome_unknown), this error is nested.

```c++
namespace tao::pq
{
   struct error
      : std::runtime_error
   {
      explicit error( const char* message, std::source_location location = std::source_location::current() );
      explicit error( const std::string& message, std::source_location location = std::source_location::current() );

      [[nodiscard]] auto location() const noexcept -> std::source_location;
   };

   struct sql_error
      : error
   {
      std::string sqlstate;
      sql_diagnostics diagnostics;

      sql_error( const char* what, std::string_view in_sqlstate,
                 sql_diagnostics&& in_diagnostics = {},
                 std::source_location location = std::source_location::current() );
      sql_error( const char* what, std::string_view in_sqlstate,
                 const sql_diagnostics& in_diagnostics,
                 std::source_location location = std::source_location::current() );
   };
}
```

### Structured diagnostics

Every `sql_error` and its subclasses expose the [diagnostic fields supplied by libpq](https://www.postgresql.org/docs/17/libpq-exec.html#LIBPQ-PQRESULTERRORFIELD) through `e.diagnostics`, including for an unknown SQLSTATE.
Use these fields to identify the affected object without parsing localized error messages.

```c++
try {
   conn->execute( "INSERT INTO users (email) VALUES ($1)", email );
}
catch( const tao::pq::unique_violation& e ) {
   if( e.diagnostics.table_name == "users" &&
       e.diagnostics.constraint_name == "users_email_key" ) {
      throw duplicate_email();
   }
   throw;
}
```

`tao::pq::sql_diagnostics` is an owning aggregate available from `<tao/pq/sql_diagnostics.hpp>` and `<tao/pq.hpp>`.
taoPQ copies the text and parses numeric fields before throwing. The exception retains no libpq result or connection.
Reading its public members requires no allocation or parsing. Constructing or copying the exception can allocate.
Copy `e.diagnostics` to keep an independent snapshot after the handler returns.

When constructing an exception manually, use designated initializers to supply only the fields you need.
Omitted fields are absent. Passing just the message and SQLSTATE leaves all fields absent.

```c++
throw tao::pq::unique_violation( "duplicate email address", "23505",
                                 { .constraint_name = "users_email_key" } );
```

Passing an existing `sql_diagnostics` lvalue copies its fields. Use `std::move` to transfer them from a mutable value.
See the [design decision and measurements](Diagnostics-Experiment.md) for the rationale.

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

`e.what()` still returns the formatted libpq error message. Use `e.diagnostics.message_primary` for the primary message alone.
Both the formatted message and individual fields can contain sensitive values or SQL fragments. Select and redact fields before logging them.

### When diagnostics are available

PostgreSQL can report a failure after an operation has started or after some rows have arrived. Inspect the `sql_error` at the point where taoPQ receives the error result.

| Operation | Where to catch the exception |
|---|---|
| Ordinary or prepared statements | `prepare()` for synchronous preparation errors, `execute()` for synchronous execution errors |
| [Nonblocking prepared statement management](Connection.md#nonblocking-prepared-statement-management) | The start method for validation or submission failures, `poll()` for server errors and failures reading the response |
| [Separate sends, streaming and pipelines](Transaction.md#statement-execution) | `get_result()` for the failing statement, even after earlier rows or chunks succeeded |
| [COPY](Bulk-Transfer.md) | The reader or writer constructor, a read through the end of the stream, `table_writer::commit()` or a server error other than `57014` surfaced by [`table_writer::abort()`](Bulk-Transfer.md#aborting-copy-and-handling-errors) |
| [Nonblocking COPY](Bulk-Transfer.md#nonblocking-copy) | Startup `poll()`, the final read or drain, `try_commit()` or `try_abort()` (except `57014` during abort). A pending step can still fail. |
| [Deferred constraints](Transaction.md#committing-a-transaction) | `transaction::commit()` for an explicit commit. In autocommit mode, `execute()`, the final `get_result()` or COPY completion can report the failure |
| [Implicit pipeline commit](Transaction.md#pipeline-mode) | `consume_sync()` or `get_result()` after the last statement result. The sync marker still needs to be consumed |

A pipeline's skipped commands have status `pipeline_aborted`. Inspect the exception for the original failing command and continue consuming results through the synchronization point.

A pool can return the connection to another borrower before your handler runs. The exception still describes the original failure.
To keep selected diagnostics beyond the handler, copy them instead of storing a reference. To preserve the exception's dynamic type and all its diagnostics for later rethrow, capture `std::current_exception()` in the handler and use `std::rethrow_exception()`.

## SQLSTATE

taoPQ maps all SQLSTATEs listed in Appendix A of [PostgreSQL 17](https://www.postgresql.org/docs/17/errcodes-appendix.html), [18](https://www.postgresql.org/docs/18/errcodes-appendix.html) and [19](https://www.postgresql.org/docs/19/errcodes-appendix.html).
The exception types are available regardless of the libpq version used to build taoPQ or the server version used at runtime.
The mapping for `72000` (`snapshot_too_old`) remains available for older servers.

The following conditions now have specific exception types. All names in the table are in `tao::pq`.

| SQLSTATE | Exception | Base class |
|---|---|---|
| `10608` | `invalid_argument_for_xquery` | `xquery_error` |
| `22P07` | `datum_version_mismatch` | `data_exception` |
| `2203G` | `sql_json_item_cannot_be_cast_to_target_type` | `data_exception` |
| `25P04` | `transaction_timeout` | `invalid_transaction_state` |
| `57P05` | `idle_session_timeout` | `operator_intervention` |
| `58P03` | `file_name_too_long` | `system_error` |

`transaction_timeout` and `idle_session_timeout` represent SQLSTATEs reported by PostgreSQL.
A timeout detected by taoPQ's own polling deadline still throws `timeout_reached`. See [timeout exceptions and recovery](Timeouts.md#errors-and-recovery) for the corresponding SQLSTATEs and commit rules.

### Class of Error

The first two characters of the error code denote the class of errors, while the last three characters indicate a specific condition within that class.
Thus, an application that does not recognize the specific error code might still be able to infer what to do from the error class.

Each recognized class derives from `tao::pq::sql_error`.
For example, a handler for `tao::pq::xquery_error` catches both `invalid_argument_for_xquery` and unknown conditions in class `10`.
An unknown condition in a recognized class throws the class exception itself. An unknown class throws `tao::pq::sql_error`.
In both cases, `sqlstate` preserves the full five-character code.

### Specific Error Conditions

Exception names generally follow PostgreSQL's condition names. Two mappings use distinct names:

* `00000` (`successful_completion`) maps to `tao::pq::success`. Successful statements do not throw.
* `39004` maps to `tao::pq::external_null_value_not_allowed` to distinguish it from `22004` (`tao::pq::null_value_not_allowed`).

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

## Recovery

After an exception, answer three questions separately.

1. **Can I reuse the connection?** If taoPQ closed it, obtain another one. Otherwise finish any outstanding response or transfer. [Connection status](Connection.md#checking-status) alone cannot establish that the connection is ready for new work.
2. **Can I continue the transaction?** A server error can leave the connection open with the database transaction in `transaction_status::error`. Roll back the current savepoint or the transaction before continuing.
3. **Did the operation take effect?** A conversion can fail after a write succeeds. A confirmed commit stands even if cleanup closes the connection. Losing the response to an autocommit write can leave the outcome unknown.

The table assumes an ordinary SQL error with a complete response and successful cleanup unless stated otherwise. A connection failure or a second error during cleanup can change what remains usable.

| Failure | State and next step |
|---|---|
| Parameter conversion before submission | The statement was never sent. Correct the input. |
| Conversion of a returned result | The command has already run. Inspect the result or handle the conversion failure without repeating the command. Finish any remaining stream. |
| SQL error in autocommit | The statement failed. After consuming its response you can send another command. |
| SQL error in a database transaction | Roll back the transaction. If a savepoint contains the error, roll back that savepoint to recover the parent. |
| Rejected top-level commit or `commit_rolled_back` | The transaction has ended without committing. Handle the rejection or earlier SQL error. No further rollback is needed. |
| [`transaction_outcome_unknown`](#taopqtransaction_outcome_unknown) | The connection is closed. Reconcile the operation on a new connection before deciding whether to repeat it. |
| [Absolute deadline](Timeouts.md#one-deadline-for-a-request) before submission | Clear or replace the deadline. The connection and current transaction remain usable. Rollback that cannot perform required cleanup closes the connection. |
| [Client polling timeout](Timeouts.md#client-side-waits) | The connection is closed. During commit, use the [commit outcome rules](Transaction.md#committing-a-transaction). |
| [Interrupted synchronous command](Connection.md#interrupted-synchronous-operations) | After submission, failure to obtain the response closes the connection. Check the outcome of an autocommit write. |
| Poll callback interrupts an asynchronous read | If the connection remains open and the next result has yet to be retrieved, resume with `get_result()` or [`try_get_result()`](Transaction.md#nonblocking-result-retrieval) on the same owner. |
| [Nonblocking transaction control](Transaction.md#ownership-and-recovery) reaches a hard deadline | Close the connection and poll the attempt once more. A confirmed commit keeps its outcome. An unconfirmed commit raises `transaction_outcome_unknown`. |
| [Explicit closure](Connection.md#closing-a-connection) or unexpected COPY during nonblocking retrieval | Obtain a new connection. Check the outcome before repeating a write. |
| [Direct transaction](Transaction.md#direct-transactions) abandoned with unread results outside pipeline mode | The connection is closed. The command may have completed. |
| Failed transaction rollback or failed savepoint release after dispatch | The connection is closed. Discard the transaction and obtain a new connection. |
| [Pipeline](Transaction.md#pipeline-mode) SQL error | Consume skipped results and the synchronization marker. Finish the pipeline before rolling back an explicit transaction. |
| [Query cancellation](Connection.md#query-cancellation) | Keep reading the original response even if cancellation dispatch failed. Handle `query_canceled` like any other SQL error. |
| [COPY read error](Bulk-Transfer.md#recovering-from-read-errors) | A field conversion leaves the current row available. Finish or cancel an active reader before using the transaction again. |
| Notice or automatic notification handler throws | Retrieve the saved exception with `take_notice_exception()` or `take_notification_exception()`. Explicit notification delivery propagates exceptions directly. A handler failure alone says nothing about commit success. |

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
connection->execute( "SELECT 42" );
```

**Keep the parent transaction.** Create the savepoint before the statement that can fail. The parent becomes current again after the child ends.

```c++
const auto parent = connection->transaction();
const auto child = parent->subtransaction();
try {
   child->execute( "SELECT 1 / 0" );
   child->commit();
}
catch( const tao::pq::division_by_zero& ) {
   child->rollback();
}
parent->execute( "SELECT 42" );
parent->commit();
```

**Handle a rejected commit.** A deferred constraint lets the insert succeed before PostgreSQL rejects the transaction.

```c++
const auto tr = connection->transaction();
tr->execute( "CREATE TEMP TABLE ids (id integer UNIQUE DEFERRABLE INITIALLY DEFERRED)" );
tr->execute( "INSERT INTO ids VALUES (1), (1)" );
try {
   tr->commit();
}
catch( const tao::pq::unique_violation& e ) {
   std::cerr << "Commit rejected. SQLSTATE " << e.sqlstate << '\n';
}
```

**Preserve an uncertain outcome.** This example deliberately interrupts the wait for the commit response. For a real write, retain an application operation ID so the caller can check its effects on a new connection.

```c++
const auto tr = connection->transaction();
tr->execute( "SELECT 42" );
connection->set_poll_callback( []( int, bool, int ) -> tao::pq::poll::status {
   throw std::runtime_error( "Interrupted wait" );
} );
try {
   tr->commit();
}
catch( const tao::pq::transaction_outcome_unknown& e ) {
   std::cerr << e.what() << '\n';
   throw;  // The caller must reconcile the outcome.
}
```

**Resume an interrupted asynchronous wait.** Here the callback throws before the first result is retrieved. Keep the direct transaction alive and read the original response once polling works again.

```c++
struct interrupted {};
const auto tr = connection->direct();
tr->send( "SELECT 42" );
connection->set_poll_callback( []( int, bool, int ) -> tao::pq::poll::status {
   throw interrupted{};
} );
try {
   (void)tr->get_result();
}
catch( const interrupted& ) {
   connection->reset_poll_callback();
   std::cout << tr->get_result().as< int >() << '\n';
}
```

**Recover a pipeline.** The second command in this group is skipped. A deferred error reported by `consume_sync()` itself requires [another read of the pending marker](Transaction.md#pipeline-mode).

```c++
const auto pl = connection->pipeline();
pl->send( "SELECT 1 / 0" );
pl->send( "SELECT 42" );
pl->sync();
try {
   (void)pl->get_result();
}
catch( const tao::pq::division_by_zero& ) {
   std::cerr << "First command failed\n";
}
const auto second = pl->get_result();
if( second.status() == tao::pq::result_status::pipeline_aborted ) {
   std::cerr << "Second command skipped\n";
}
pl->consume_sync();
pl->finish();
```

**Discard a pool checkout.** Mark it before changing session state that another borrower should never inherit. The pool discards it when the last owner releases it, including during stack unwinding.

```c++
{
   const auto checkout = pool->connection();
   checkout->discard_on_return();
   checkout->execute( "CREATE TEMP TABLE private_work (id integer)" );
}
```

### Retry decisions

Only [`retry_transaction()`](Transaction.md#retrying-transactions) automatically retries a transaction. It handles serialization failures and deadlocks within a bounded number of attempts. Other operations propagate failures directly. When a retry is appropriate, start a new transaction and repeat the application logic that chose the SQL and its parameters. Include the commit in the attempt. See [PostgreSQL's serialization failure guidance](https://www.postgresql.org/docs/17/mvcc-serialization-failure-handling.html).

| Failure | Retry guidance |
|---|---|
| `serialization_failure` (`40001`) | Retry the complete transaction if its effects are safe to repeat. |
| `deadlock_detected` (`40P01`) | A whole-transaction retry often succeeds. Investigate recurring lock ordering conflicts. |
| `unique_violation` (`23505`) | Retry only if application logic can resolve the conflict, for example by choosing a new key. |
| `query_canceled` (`57014`) | Respect the cancellation or deadline. Decide explicitly whether to start again. |
| Connection failure | Establish whether the write could have committed. Reconnect before retrying. |
| `transaction_outcome_unknown` | Reconcile the operation first or use an idempotent operation that safely tolerates repetition. |
| Parameter or result conversion error | Fix the input or conversion. Repeating the SQL can duplicate an already successful write. |

Use `max_attempts` and [`deadline`](Transaction.md#one-deadline-across-attempts) together to bound retries.
If you use GCC on macOS, check the [nested exception workaround](Installation.md#gcc-on-macos) before calling `std::rethrow_if_nested()`.
If the deadline prevents an otherwise eligible retry after cleanup, catch `timeout_reached` and use `std::rethrow_if_nested()` to inspect the original `serialization_failure` or `deadlock_detected` and its diagnostics.
An ordinary timeout can have no nested cause. A failed rollback propagates its own exception. When the last permitted attempt fails and cleanup succeeds, the original SQL error takes precedence.
A [confirmed or uncertain commit](Transaction.md#committing-a-transaction) keeps its outcome regardless of deadline expiry.

Database rollback cannot undo external effects such as sending an email. Defer those effects until the commit is confirmed or make them safe to repeat.

## Pool Exhaustion

When a [bounded connection pool](Connection-Pool.md#connection-limits) has no reusable connection and cannot reserve another slot, `connection()`, [`connection_start()`](Connection-Pool.md#nonblocking-checkout) and `execute()` throw `tao::pq::pool_exhausted`.
This exception derives directly from `tao::pq::error` and has no SQLSTATE. The pool has not sent the requested statement.
Release an existing checkout, use a connection you already hold, or, with the default `preserve` policy, use [`try_borrow()`](Connection-Pool.md#application-managed-creation) for an idle-only checkout that returns an empty pointer when none is available.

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
Previously a failed flush threw the less specific `tao::pq::error`, and manual I/O could leave the native handle attached.

If taoPQ has already received a server error with a valid SQLSTATE for the response it is finishing, it preserves the typed exception and structured diagnostics when further I/O fails. The connection is still closed.
libpq can defer a write error to receive a more informative server response. Continue reading results after a successful flush. taoPQ does not issue extra reads to search for diagnostics after an explicit I/O failure.

Check `is_open()` before attempting recovery. A complete SQL error response can leave the connection usable. Check the transaction status to determine whether rollback is needed.
Failures from the default operating-system polling function still raise `network_error`. Application polling exceptions and [commit outcomes](#taopqtransaction_outcome_unknown) retain their existing handling.

### Migrating connection error handlers

Previously, `connection_error` also represented SQLSTATE class `08` and supplied a synthetic `08000` for local failures.
It no longer has a `sqlstate` member. Keep `connection_error` for local connection failures and use `connection_exception` for class `08`.
If you previously caught `sql_error` to handle both, add a separate handler for `connection_error`.

```c++
try {
   const auto conn = tao::pq::connection::create( info );
   conn->execute( "SELECT 1" );
}
catch( const tao::pq::connection_error& e ) {
   std::cerr << e.what() << '\n';
}
catch( const tao::pq::sql_error& e ) {
   std::cerr << e.sqlstate << ' ' << e.what() << '\n';
}
```

## Other Exceptions

### `tao::pq::commit_rolled_back`

[`transaction::commit()`](Transaction.md#committing-a-transaction) throws `tao::pq::commit_rolled_back` when PostgreSQL confirms a rollback with the `ROLLBACK` command tag.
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
For example, code that previously caught `tao::pq::timeout_reached` directly during commit must now handle the uncertain outcome first.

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
