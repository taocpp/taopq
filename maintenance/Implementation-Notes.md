# Implementation notes

[Maintenance](README.md)

- **Connections** · [Source files](#connection-implementation) · [Protocol access](#protocol-access-and-command-eligibility) · [Nonblocking operations](#exclusive-nonblocking-operations) · [Pool checkout](#connection-pool-checkout)
- **Results** · [Retrieval and ownership](#result-retrieval-and-ownership) · [Pipeline accounting](#pipeline-accounting) · [Views](#row-and-field-views) · [Diagnostics](#result-conversion-diagnostics) · [Containers](#collecting-rows-into-containers)
- **Parameters** · [Expansion](#fixed-width-parameter-expansion) · [Adapter lifetimes](#adapter-lifetimes) · [Owned text](#single-column-parameters-that-own-their-text) · [Aggregates](#aggregate-member-counting) · [Pairs and tuples](#pair-and-tuple-parameters) · [Dynamic storage](#dynamic-parameter-storage)
- **Build constraints** · [Application conversions](#keeping-application-conversions-out-of-library-code)
- **Coroutines** · [Direct task awaits in Asio](#direct-task-awaits-in-asio)

## Connection implementation

The [connection class](../include/tao/pq/connection.hpp) owns the native handle and the protocol state. Its member definitions are grouped by operation.

| Source | Responsibility |
| --- | --- |
| [connection.cpp](../src/lib/pq/connection.cpp) | Construction, configuration, metadata, identifier quoting, callback guards and invalidation |
| [connection_io.cpp](../src/lib/pq/connection_io.cpp) | Query submission, deadlines, polling, transport errors and response boundaries |
| [connection_copy.cpp](../src/lib/pq/connection_copy.cpp) | COPY startup, data transfer and completion |
| [connection_notifications.cpp](../src/lib/pq/connection_notifications.cpp) | Notice handlers, channel subscriptions and notification delivery |
| [pipeline.cpp](../src/lib/pq/pipeline.cpp) | Pipeline ownership, command accounting, flushing and synchronization |
| [prepared_attempt.cpp](../src/lib/pq/prepared_attempt.cpp) | Synchronous and nonblocking preparation, description and deallocation |
| [transaction.cpp](../src/lib/pq/transaction.cpp) | Transaction factories, cleanup and retry helpers |

Query I/O, COPY and notification delivery use the same [private `connection::receive()` template](../src/lib/pq/internal/connection_receive.hpp).
Each call site needs the definition for its own lambda. Keep `notice_capture` in the named `tao::pq::internal` namespace so all three translation units share one receiver and one active capture per thread.
The guard borrows the pending notice buffer only during the native call and restores the previous receiver before invoking application callbacks.
The [notices test](../test/integration/notices.cpp) checks receiver restoration across a query, COPY and explicit notification delivery on the same connection.

### Protocol access and command eligibility

The [caller keeps objects alive during calls](../doc/Callbacks.md#lifetime-during-calls), so a member function can borrow `this` across callbacks.
The connection borrows a pointer to the current transaction, pipeline or COPY guard. Each child retains its parent until it restores the previous owner.
For operations on a transaction or pipeline, `check_query_access()` checks this ordering before calling `check_protocol_access()`.
For a new root handle, `check_root()` checks protocol access first. Both ordering checks use `current_owner_description()` only for an ownership conflict.
This distinction matters during a nonblocking savepoint start. The parent reports the current savepoint, while a new root reports the operation in progress.
`check_protocol_access()` rejects competing operations during a callback or an exclusive nonblocking operation. The operation itself uses the internal I/O functions to make progress.
Outside callbacks, `close()` remains available during an exclusive operation.

A pipeline remains the current owner even when its queue is empty. The ownership checks above exclude active pipelines before pipeline entry, transaction or savepoint creation, COPY and large object operations.
Prepared statement management can run through the connection inside a transaction, so it checks pipeline mode explicitly. Command submission uses the mode to decide whether another command can be queued. The pool checks the native mode before reuse.

Public [status queries](../doc/Session.md#checking-status) report libpq's state. Internally, `effective_transaction_status()` counts a saved provisional result as active even if libpq has processed `ReadyForQuery`.
Use the same status for the decision and its diagnostic. Recheck after a callback, native operation or return to the event loop.

| Operation | Requirements after access and ownership checks |
| --- | --- |
| Start a database transaction | Idle |
| Create a savepoint | In a valid database transaction. |
| [`require_database_transaction()`](../doc/Transaction.md#requiring-a-database-transaction) and large object operations | In a valid database transaction with a top-level or savepoint handle. A manual `BEGIN` on a direct handle does not qualify. |
| Start COPY | In a valid database transaction or idle with a direct handle. A direct handle can also use a manual `BEGIN`. |
| Manage prepared statements | Outside pipeline mode with no pending response. PostgreSQL handles commands in an aborted transaction. |
| Submit an asynchronous query | No pending response outside pipeline mode. Pipelines allow additional submissions. |
| Enter a new pipeline | No pending response or retained streaming mode. |
| Reuse a pooled connection | Effectively idle with pipeline mode off. A retained streaming mode is allowed only while a reset is pending. The pool applies its [other reuse checks](../doc/Connection-Pool.md#reuse-checks) separately. |

Both blocking and nonblocking COPY entry points validate the statement before acquiring the transaction guard.
For `std::string_view`, the temporary [`checked_statement`](../include/tao/pq/internal/statement.hpp) owns the NUL-terminated SQL.
Pass `checked_statement( statement ).get()` directly to the constructor that submits the command. The returned `internal::statement` borrows that storage only until the end of the full-expression.

### Exclusive nonblocking operations

After checking eligibility, an operation reserves the protocol through [`internal::exclusive_operation`](../src/lib/pq/internal/exclusive_operation.hpp).
An active reservation owns a shared connection reference, including any pool checkout. `get()` borrows the connection while the reservation is active.

| Operation | Acquisition | Owner retained by the operation |
| --- | --- | --- |
| [Query](../src/lib/pq/query_attempt.cpp) | Allocate before binding, reserve after successful submission | The direct transaction, explicit transaction or savepoint |
| [Prepared statement](../src/lib/pq/prepared_attempt.cpp) | During construction, before submission | The current transaction or savepoint, if any |
| [Transaction control](../src/lib/pq/transaction.cpp) | During construction, including a direct finish that completes locally on its first poll | The transaction and its parents. A successful start transfers the live transaction to the caller. A finish detaches it. |
| [COPY](../src/lib/pq/nonblocking_copy.cpp) | After successful submission | The COPY guard and its parent. |

[`query_stream`](../include/tao/pq/query_stream.hpp) owns a query attempt. Validate `rows_per_chunk` before submission, then enable chunk mode under the reservation before any input is processed.
If mode selection fails, the attempt closes the connection. The manual mode setter leaves its caller in charge of the pending response.
Keep the reservation through every `PGRES_TUPLES_CHUNK`, including short chunks. Only release it after consuming the terminal response and separator.
Expose `poll_next()` so single-result completion helpers cannot mistake a chunk for completion.

Query, transaction and prepared statement attempts own their operation through a `unique_ptr`. The [handle lifetime rules](../doc/Event-Loop.md#attempt-lifetime) allow `poll()` to borrow it through callbacks.
Define move operations and destructors where the operation type is complete.
Their polls call `guard_poll()` before entering their error handlers so a rejected recursive call leaves the outer poll intact.
The guard retains the connection until it has restored the recursion flag.

`copy_operation::start()` constructs the operation before sending the command.
If submission fails, the destructor drops the guard under nonblocking protection even though there is no reservation to release.
The [transport failure test](../test/integration/transport_failure.cpp) drops the last external transaction owner during submission to check that cleanup never waits for rollback.

Each nonblocking COPY handle owns its operation through a `unique_ptr`. Moving the handle between calls leaves the operation at the same address, so borrowed rows and the writer's view of unsent bytes remain valid.
The caller keeps the handle alive and in place during calls and borrowed conversions. The busy flag guards transfer I/O.
The operation destructor asserts that this flag is clear. Moving the handle alone bypasses the destructor. Parameter serialization and row or field conversion do not set the flag.

When the operation finishes, keep the guard returned by `release()` in scope while dropping the retained owners.
This ends exclusive access immediately and keeps the connection alive with blocking destructor rollback disabled.
Dropping the last owner of a parent transaction can run its destructor here. A consumed handle must release its checkout even if the caller keeps the handle.

Release a synchronized response before propagating a query, prepared statement or COPY error. For abandonment or an incomplete, unrecoverable response, invalidate the connection before releasing the reservation.
Transaction control first distinguishes an unknown COMMIT outcome from a confirmed outcome with failed cleanup. Its logging and outcome handling stay in the transaction implementation.
The reservation destructor invalidates any still-active connection as a fallback. Each operation remains responsible for releasing its own transaction owners in the correct order.

### Result retrieval and ownership

Use [`stream_options`](../include/tao/pq/query_stream.hpp) for both `set_chunk_mode()` and `stream_start()`.
With an `int` parameter, `set_chunk_mode( true )` looks like a switch but requests one row per chunk.
The [transaction and pipeline tests](../test/integration/transaction.cpp) reject bare Boolean and integer arguments.
Writing `{ .rows_per_chunk = 256 }` identifies the unit, distinguishes the size from SQL parameters and makes narrowing conversions ill-formed.
Use a chunk size of one for individual rows so all data chunks have the same `tuples_chunk` status.

The [connection I/O implementation](../src/lib/pq/connection_io.cpp) wraps each `PQgetResult()` return value in an [`internal::native_result`](../include/tao/pq/internal/native_result.hpp) inside the `receive()` callback.
This gives the result an exclusive owner before notice delivery can interrupt the read. Logging and diagnostic functions borrow the pointer only for the duration of the call.

| Operation | Contract |
| --- | --- |
| `read_native_result(out, end)` | Read one native result. With a null deadline pointer, `false` means more input is needed and leaves `out` unchanged. On `true`, an empty owner means the response separator was consumed. |
| `complete_response(result, end)` | Read through the separator. A late `PGRES_FATAL_ERROR` can replace `PGRES_COMMAND_OK` or `PGRES_TUPLES_OK`, for example when a deferred constraint fails. On `false`, the caller retains the current result for the next attempt. |
| [`read_query_result(result, end)`](../src/lib/pq/internal/query_state.cpp) | Consume a saved or initial result, or read the first one. Return rows, chunks and Sync markers immediately. For an incomplete nonblocking read, save any provisional result on the connection and return an empty owner. |

Passing a deadline by value to `read_native_result()` or `complete_response()` selects the blocking overload. The latter consumes the provisional owner and returns the final one.
If the connection fails during completion, preserve any server error already received so the caller still gets its SQLSTATE and diagnostics.
Synchronous execution and prepared commands use `require_first_result()` to invalidate the connection if the first read fails or returns a separator. These callers cannot resume the read.

Each blocking `get_result()` calls [`operation_deadline()`](../include/tao/pq/connection.hpp), even when the next row is already buffered.
It reads the clock to calculate a relative timeout or to report the start of an unlimited operation to [`get_result.before` or `wait`](../doc/Logging.md#waiting-for-results).
An absolute deadline already supplies the timestamp. Keep the separate expiry checks before submission and while consuming buffered results.

[Transaction control](../src/lib/pq/transaction.cpp) requires a separator immediately after the command result. Blocking commands use `expect_response_end()` and nonblocking attempts check the separator in a separate phase.
Classify a top-level COMMIT before reading its separator. Losing the connection before confirmation can leave the outcome unknown. A cleanup failure after confirmation invalidates the connection and preserves the confirmed outcome.

Update command accounting before constructing a public [`result`](../doc/Result.md#copying-moving-and-assigning-results), since allocating the shared owner or translating a server error can throw.
The constructor consumes a nonempty native owner. The last shared owner calls `PQclear()`, even if the connection has already been destroyed.
The [result test](../test/integration/result.cpp) uses libpq events to check native identity and destruction on success and SQL failure.

### Pipeline accounting

`connection::pipeline()` creates a root handle directly, avoiding a separate transaction allocation. Only `transaction::pipeline()` supplies a parent.
An active pipeline can therefore have an empty `m_previous`. Use `m_connection` to distinguish an active pipeline from a finished one.

Both `transaction::send()` and [`pipeline::send()`](../include/tao/pq/pipeline.hpp) record a command only after the shared submission code returns successfully.
This relies on [nonthrowing parameter cleanup](../doc/Parameter-Type-Conversion.md#parameter-cleanup). Checking the traits destructor alone would miss temporaries bound to constructor parameters.

A transaction tracks one pending response. A [pipeline](../src/lib/pq/pipeline.cpp) owns its queue because only that handle can submit commands and consume responses until it finishes.
The pipeline counts unread commands in the open group and in each group closed by a queued Sync.
The oldest queued group takes precedence over the open group. A row or chunk leaves the count unchanged. A complete command response advances the count before constructing the public result, even for an empty query or a SQL error.

* A flush can deliver every command result while the open group still needs a Sync. Allocate the marker before native submission so allocation failure leaves the group available for retry. A failed native Sync invalidates the connection.
* When the oldest group reaches zero, a deferred SQL error can precede its synchronization marker. Only `pipeline::sync_consumed()` removes the group, after validating that the marker is due. An unexpected marker invalidates the connection. Consecutive markers can represent empty groups.
* The [pipeline test](../test/integration/pipeline_mode.cpp) exercises queued markers followed by an open group. The [SQL diagnostics test](../test/integration/sql_diagnostics.cpp) checks recovery after a deferred error at Sync.

### Connection pool checkout

Synchronous and nonblocking checkout share [`connection_pool::checkout_state`](../src/lib/pq/connection_pool.cpp).
It keeps the pool alive, snapshots the checkout settings before reserving capacity and owns one reservation.
Check the idle list, enforce the total limit and reserve the slot in one critical section so concurrent checkouts cannot claim the same capacity.
Update the [pool counters](../doc/Connection-Pool.md#pool-statistics) under the pool mutex. Run I/O and callbacks outside that lock.
Capture the timeout and logger together under the settings mutex. Copy the polling callback after releasing it because the callable's copy constructor can run user code.

| Phase | Ownership and accounting |
| --- | --- |
| Empty | No candidate selected yet, an idle-only miss, a cancelled reservation or a completed handoff. |
| Creating | One slot in `creating` through initialization and validation. Nonblocking creation owns the native connection attempt while connecting. |
| Resetting | One detached candidate in `processing`. Nonblocking reset also owns the direct transaction and tracks whether output needs flushing. Release the transaction before checking for exclusive ownership. |
| Ready | One connection counted in `borrowed`. Hand it to the caller or let its deleter return it to the pool. |

Use the idle entry's reset marker for both validation and checkout. A fresh idle entry can move straight to ready, including with `discard_all`.
Only a returned entry awaiting `DISCARD ALL` can retain streaming mode during idle storage, cleanup and selection.
The ordinary send clears the mode. Require it to be clear both before and after the initializer.

Apply the [checkout settings](../doc/Connection-Pool.md#borrowing-connections) once. Move the polling callback into the connection before reset, initialization or direct handoff so the borrower keeps its state and any initializer overrides.
Keep the pool logger snapshot and checkout deadline independent of the connection settings. The initializer can replace the connection logger and shorten its own deadline.

Attachment commits the reservation and moves the candidate into the ready phase before notifications and logging. Keep phase changes nonthrowing. Expiry during handoff follows the usual return path.

On failure, call `fail()` while handling the exception so the logger can inspect it. Destruction cancels any remaining creation or reset as abandoned.
Both paths close detached resources and release the reservation before notifying observers. A cancelled request is empty, so its destructor cannot report abandonment again.
During `poll()`, move the checkout state out of the handle so recursive `poll()` and `interest()` calls see an inactive handle.
Restore ownership only for a pending checkout. On either terminal outcome the local owner releases the pool before control returns to the caller.

### Keeping application conversions out of library code

The compiled library cannot see specializations declared only in application code.
Instantiating the same traits in the library can make the program ill-formed without a diagnostic, even when only a template constraint needs the traits.
[`rows_affected()`](../src/lib/pq/result.cpp) parses the command count with `internal::from_chars` and translates conversion failures at the call site.
[`notify()`](../src/lib/pq/connection_notifications.cpp) binds an internal text type through the normal execution path.

Keep [reserved scalar conversions](../doc/Headers.md#reserved-scalar-conversions) explicit. A constrained partial specialization would let an application replace the conversion for an individual type.
The ten integer result specializations share `internal::integer_result<T>` for parsing and ownership.
The [compile-only test](../test/trait_instantiation.cpp) redeclares the specializations and checks that the types still support direct conversion.
With only a partial specialization, the declaration would leave the corresponding traits incomplete.

## Direct task awaits in Asio

The [experimental integration](../doc/Integrations.md#awaiting-tasks-in-asio) keeps the definition of [`task<T>`](../include/tao/pq/task.hpp) identical across translation units.
Its rvalue call operator participates only when a matching `task_initiation` specialization is visible.
The [Boost.Asio](../include/tao/pq/experimental/boost_asio.hpp) and [standalone Asio](../include/tao/pq/experimental/asio.hpp) headers recognize their own operation and signature probes.
Both libraries can accept the actual handler. Its associated executor selects the right implementation, even when `get_executor()` returns a reference.

Asio's `await_transform` currently checks for cancellation before constructing the awaiter, which holds a reference to the task.
Only after suspension does Asio invoke the task's call operator and let the adapter move the task into the operation.
The [ownership tests](../test/framework/asio_task/main.cpp) check this ordering because it determines whether a named task survives rejection.
Once initiated, `async_compose` has its own cancellation state. It only sees requests delivered after it attaches to the coroutine's slot.

The [shared operation](../include/tao/pq/internal/asio_task.hpp) uses `async_compose` to drive the whole task tree.
Keep the descriptor at a stable address when moving the handler into a wait. Release the registration before polling, since libpq can change the socket. Destroy a pending task before resuming the caller on cancellation.

During strand shutdown, destroying the completion handler can immediately destroy the awaiting coroutine and its locals.
`async_compose` can destroy that handler before its implementation object. A task stored there could outlive data it borrows from the caller.
Each post and wait holds an `asio_task_pending`. Its member order ensures that destruction releases the socket registration first, then destroys the task and finally the composed handler.
The wrapper forwards Asio associations and the separate continuation hint to the composed handler. It calls that handler on each completion so Asio clears the previous cancellation slot.

The non-void completion signature carries an exception pointer and a private `asio_delivery<T>`. An error needs no default-constructed `T`.
Asio rethrows the exception on resume. On success, the awaiter extracts the value where a throwing move can propagate into the coroutine.
This relies on the transformed awaiter having the completion signature among its template arguments. Argument-dependent lookup then finds the hidden `operator co_await` in `asio_delivery<T>`.
Asio does not guarantee this representation. Keep the [exact-type checks](Testing.md#direct-task-awaits-in-asio) to catch a change that would expose the delivery object to callers.

## Row and field views

[`field`](../include/tao/pq/row.hpp) and [`table_field`](../include/tao/pq/table_row.hpp) store a row view by value and a column index relative to that view.
This preserves the slice bounds even after the original view is reassigned or destroyed. The underlying result or COPY buffer remains borrowed.
Define each row before its field, then define the inline accessors that construct fields after both types are complete.

Use [`internal::check_column()` and `internal::check_slice()`](../include/tao/pq/internal/check_columns.hpp) before adding the slice offset or checking for a current COPY row.
Check the offset before subtracting it from the available width to avoid unsigned overflow. Keep the zero-width slice check first.

[`internal::convert_field<T>()`](../include/tao/pq/result_traits.hpp) reads nullable text for traits with `null()`. Otherwise it calls the source's `get()` to preserve the source-specific NULL diagnostic.
For non-null text, pass an `internal::result_input` to [`internal::result_parser::convert<T>()`](#result-conversion-diagnostics).
Forward the whole input through built-in wrappers. It borrows the row and its slice-relative column only during conversion, so text conversions can obtain the field length without making every parser look it up.
COPY fields, decoded array elements and standalone `from()` calls have no query row and use null-terminated text.

Pass `input.data` as a `const char*` lvalue to custom `result_traits<T>::from()` overloads.
The `result_type_direct` concept checks a pointer lvalue. Passing `get()` or `c_str()` directly to a custom `from()` can select a different overload.
For direct conversions, require a callable `null()` to return exactly `T` so fields, array elements and wrappers receive the same type.
Check for a direct `from()` independently of `null()` so an invalid return type cannot silently select a row overload.

`internal::convert_composite<T>()` passes a named const slice to `result_traits<T>::from()` so overload resolution matches `result_type_for` for both row types.
The [aggregate integration test](../test/integration/aggregate.cpp) covers deleted and competing overloads for query and COPY rows.

Check the component types before using [`internal::composite_result_size`](../include/tao/pq/result_traits.hpp) for both the specialization constraint and its `size` member.
Each component consumes at least one column, so zero signals an empty or overflowing total. A representable total also guarantees that every column offset fits.
The [result type test](../test/unit/result_type.cpp) uses custom widths near `SIZE_MAX` to check that overflow cannot make a composite eligible for single-field conversion.

[`result`](../include/tao/pq/result.hpp) constructs its iterators with a pointer to the shared [`result_data`](../include/tao/pq/internal/result_data.hpp).
This keeps them valid across assignment while another owner retains the original data.
Indexing a result and dereferencing an iterator both construct rows through `result_data::operator[]`.

[`internal::typed_rows<T>()`](../include/tao/pq/internal/typed_rows.hpp) checks the supplied column count once, even for an empty range, then uses `get<T>(0)` on each dereference.
For an lvalue result, pass a `std::ranges::subrange` of result iterators so `base()` returns the unconverted rows without exposing a reference to the storage object.
Forward rvalue results and lvalue COPY readers directly so the transform view owns the former and borrows the latter.
The conversion returns `T` directly, including references and immovable values.

### Result conversion diagnostics

Keep the [original field and array positions](../doc/Result-Type-Conversion.md#diagnostic-fields) until the public exception is ready.
[`convert_field<T>()`](../include/tao/pq/result_traits.hpp) takes the lightweight row view by value. A custom array element converter can reassign the caller's view before a later element fails.
The copy preserves the original row and slice offset. It still borrows the result or COPY buffer.

Use `internal::result_parser::convert<T>()` for nested direct conversions in fields, wrappers and [array elements](../include/tao/pq/result_traits_array.hpp).
For direct traits that inherit `internal::builtin_result<T>`, the dispatcher calls the private `parse()` function.
The base provides the public `from()` entry point. Declare `self_contained` separately according to what the returned value borrows.
The [array parser](../include/tao/pq/result_traits_array.hpp) checks `uses_builtin_result` before moving text directly into `std::optional<std::string>` so it still calls a [custom specialization](../test/integration/traits.cpp).

Built-in parsers throw [`internal::conversion_failure`](../include/tao/pq/internal/conversion.hpp) at the failure site.
Each array level appends the input index as the exception unwinds. `convert_field<T>()` adds the full column index and, for query results, the row index and column name.
[`conversion_failure::raise()`](../src/lib/pq/result_traits.cpp) restores the outermost-first index order and throws `conversion_error` with the original source location.
Calling the public `from()` directly completes this process without any surrounding field information.

Catch only the internal failure when adding positions. A [custom conversion](../doc/Result-Type-Conversion.md#errors-in-custom-conversions) can throw its own `conversion_error` or call a public `from()`.
The [result integration test](../test/integration/result.cpp) checks that those exceptions propagate unchanged.

## Collecting rows into containers

[`result`](../include/tao/pq/result.hpp) and [`table_reader`](../include/tao/pq/table_reader.hpp) each implement `as_container<C>()`.
[`internal::result_container`](../include/tao/pq/result_traits.hpp) checks construction, conversion of `C::value_type` from the appropriate row type and the insertion operation used by `internal::collect_row()`.
Both paths validate the column count before collecting any rows, even for empty input.

For row collection and [array decoding](../include/tao/pq/result_traits_array.hpp), check insertion with the converted expression itself.
A custom container can consume a prvalue directly, and allocator-aware construction can work for an otherwise immovable element.
Callers are responsible for the [container's insertion requirements](../doc/Result.md#insertion-requirements).

Use `internal::row_push_back` for both the constraint and the choice of operation in `collect_row()`.
Prefer `push_back()` because positional insertion into a vector or deque can require assignment even at the end.
The fallback uses `insert()` with an end hint for rows and without a hint for SQL array elements.
The [aggregate integration test](../test/integration/aggregate.cpp) checks row insertion precedence, the end hint and non-assignable elements.

Ordinary results reserve space when supported. Keep the deleted rvalue overload of `result::as_container()` so borrowed elements, including map keys and values, require an lvalue result.
COPY consumes the remaining rows and requires self-contained elements because each read can replace the buffer. Keep the reader guard active during container construction, conversion and insertion.

## Fixed-width parameter expansion

[SQL submission](../include/tao/pq/internal/query_state.hpp) and [typed COPY inserts](../include/tao/pq/internal/copy_writer_buffer.hpp) use the same C++23 expansion mechanism in all language modes.
[`internal::gen`](../include/tao/pq/internal/gen.hpp) maps each output column to an argument and a column within that argument.
For example, a scalar, a two-column pair and another scalar produce argument indices `0, 1, 1, 2` and column indices `0, 0, 1, 0`.

### Adapter lifetimes

`std::tie()` borrows the temporary traits objects by reference. An owning tuple would require copying or moving traits that can be immovable.
Keep the tuple and any pointers into these objects within the call that constructs the traits.

* SQL collects types, values, lengths and formats in four passes, then validates binary lengths. The traits stay alive through logging and submission to libpq.
* For both COPY writers, `serialize_copy_row()` keeps the callback guard active from traits construction through the `copy_to<I>()` calls in column order and traits destruction. The writer owns the serialized bytes and submits them after the guard leaves scope.

Keep the [conversion](../include/tao/pq/parameter_traits.hpp) and [aggregate](../include/tao/pq/parameter_traits_aggregate.hpp) adapters immovable.
The underlying traits can borrow a stored conversion result or a bit-field copy. A default copy or move would leave those references pointing into the source adapter.
Assigning a tuple of references can also write through to the caller's inputs.
`self_contained` tells dynamic binding whether it can retain the encoded columns and later destroy the adapter independently of the input.
It gives no guarantee about copying or moving the adapter.

The `to_taopq()` adapter stores the converted value before its traits so the value outlives any borrows by the traits.
Even when the traits own the encoding, destroying the stored value can use an allocator tied to the input.
Construct both members in place. The returned type can be immovable and its traits can be `final`.
Preserve static access only for `type<I>()` and `format<I>()`. An empty optional still needs static metadata, and array OID lookup requires a constant expression.

### Forwarding array and COPY operations

The [optional adapter](../include/tao/pq/parameter_traits_optional.hpp) returns the engaged or empty optional directly from separate branches.
Keep the [aggregate test](../test/unit/parameter_traits_aggregate.cpp) building with immovable traits on MSVC and the [array integration test](../test/integration/array.cpp) warning-free with optimization on GCC 15 and 16.
The [array adapter](../include/tao/pq/parameter_traits_array.hpp) uses a named concept for constant OIDs. Inlining the requirement into the variable template's lambda makes MSVC 19.44 select `oid::invalid` for typed arrays.

Keep the array and COPY checks local to the operations that use them. Constrain forwarding members too, since checking a call does not generally instantiate its body.
The [shared conformance checks](../test/utils/parameter_traits.hpp) verify that single-column wrappers preserve array and COPY support independently.
See [binding and serialization tests](Test-Coverage.md#allocation-and-binding) for the corresponding lifetime and rollback checks.

### Single-column parameters that own their text

The [chrono](../include/tao/pq/chrono.hpp), [hexadecimal bytea](../include/tao/pq/parameter_traits.hpp) and [array](../include/tao/pq/parameter_traits_array.hpp) specializations each select the PostgreSQL type OID and borrow their input only during construction.
Chrono validates the value and moves the formatted string into [`internal::owned_text_helper`](../include/tao/pq/internal/parameter_traits_helper.hpp). Arrays build the literal directly in the helper's string using each element's traits.
Byte arrays, vectors and spans share `internal::bytea_helper`, which stores the result of `encode_bytea()`. Deriving one public specialization from another could apply a read-only span customization to mutable spans or instantiate `parameter_traits<binary_view>` before callers can specialize it.
If conversion throws, construction fails and the partial string is discarded.

The helper represents one non-NULL text column. `value<0>()` borrows the current string's `c_str()`. Never cache this pointer across copies or moves, since short strings can live inside the traits object.
SQL uses the text directly, `element<0>()` quotes it as an array element and `copy_to<0>()` escapes it as a COPY field.
Bytea overrides both escaping operations to double the leading backslash.
Keep borrowed storage, SQL NULL handling and binary lengths in their respective traits.

With [explicit text lengths](../doc/Parameter-Type-Conversion.md#explicit-text-lengths) enabled, [`internal::direct_parameter_traits`](../include/tao/pq/internal/direct_parameter_traits.hpp) adapts top-level arguments when the call contains no dynamic parameter list.
The scalar adapters reuse validation and formatting functions. The numeric formatters return the number of bytes written, excluding the terminator.
For owned text, the adapter reads the size of the traits object's string. The private `owned_text_traits` alias names the exact specialization so a custom trait inheriting from it keeps its own binding behavior.
The adapter for `as_array()` borrows the existing literal through the call.

Pass each scalar's temporary traits object to `internal::serialize_array_element()` by const reference so overload resolution matches `internal::has_element`.
Keep construction and serialization in one full-expression. A separate local declaration can destroy an implicit conversion temporary before `element<0>()` reads it.

### Aggregate member counting

[Aggregate decomposition](../include/tao/pq/internal/aggregate.hpp) uses a structured binding pack when the compiler and language mode support it.
The C++23 fallback must select a structured binding with exactly the number of direct members. Apply the 99-member limit to that count.
For example, `struct record { int id; char label[8]; };` has two members, although brace elision allows nine separate initializers.

Try one empty braced initializer per member first. This keeps the probe independent of array bounds for ordinary value members.
Some members, including mutable references, require a value. In that case, try conversion probes and replace one position at a time with `{}`.
Parenthesized aggregate initialization prevents brace elision and can identify the count directly, including for a single large array between references.
Otherwise, find the full initializer count and measure how many positions each `{}` consumes. A required trailing member can make only one initializer count valid, so failed probes cannot discard all shorter or longer counts.
This last search can increase compilation time for aggregates combining multiple large arrays with required references.

### Pair and tuple parameters

The [pair](../include/tao/pq/parameter_traits_pair.hpp) and [tuple](../include/tao/pq/parameter_traits_tuple.hpp) specializations share [`internal::composite_parameter_traits`](../include/tao/pq/internal/composite_parameter_traits.hpp).
Check the combined width in the specialization constraints. Reading `columns` from the composite already instantiates `internal::gen` with the component widths.
Each composite owns a pair or tuple of element traits by value. Keep references in the input type and decay each element type only when selecting its traits.
An element can still borrow input storage. The composite is self-contained only when all its element traits are self-contained, so dynamic binding captures the encoded values if any element borrows.

Construct pairs directly to preserve the converting constructor's exception specification. Some standard libraries give `std::make_from_tuple` a weaker `noexcept` guarantee for pairs.
Use `std::make_from_tuple` for tuples so a single element's traits always receive the element, even if they can also accept the entire tuple.
Standard libraries can construct tuple elements in different orders. Only the [column order](../doc/Parameter-Type-Conversion.md#stdtuple-ts-) is guaranteed.
Return the storage directly from `make()` so copy elision supports immovable element traits.

For bounded character arrays, [`internal::checked_text_view()`](../include/tao/pq/text_type.hpp) uses the length found while validating the terminator. Constructing the view from the pointer alone would scan the array again.
`internal::check_text_parameter()` reuses this view for arrays. It handles pointers separately because a null parameter pointer denotes SQL NULL.

Adding `const` to a mutable `char[N]` changes [which terminators are valid](../doc/Parameter-Type-Conversion.md#zero-bytes-in-text).
For lvalue composites, preserve mutable access along paths to those buffers. Other ordinary value members use const references.
Preserve the qualification of reference members and mutable access to members declared `mutable`.
For registered aggregates, use `internal::composite_parameter_traits` directly so a tuple specialization cannot change the aggregate's eligibility or column mapping.
Check the combined width and require each member's traits to accept the argument supplied by the stored const tuple.
Take buffer references from the original decomposition and read bit-field copies from the tuple stored in the traits.
The [text input test](../test/integration/text_input.cpp) checks these rules through SQL, dynamic binding and COPY.

At each nesting level, `internal::gen` selects an element and the column within it. Forward each operation to that column by reference and derive its exception specification from the selected accessor.
Preserve static `type<I>()` and `format<I>()` independently for each column. A wrapper must not require an instance for metadata that its component supplies statically.
[Empty optionals](../doc/Parameter-Type-Conversion.md#composite-parameter-metadata) use static accessors even when they can throw. [Array OID lookup](../doc/Parameter-Type-Conversion.md#array-parameter-types) requires a constant expression and never invokes runtime metadata functions.
A one-element tuple forwards `element()` for array serialization. Array elements must still expand to exactly one column, even when wrapped in a tuple.

## Dynamic parameter storage

[Forward ordinary arguments](../doc/Parameter-Type-Conversion.md#argument-access-during-dynamic-binding) into their traits just as in direct submission.
Adding a list preserves overload selection for the other arguments and disables the [explicit text length optimization](../doc/Parameter-Type-Conversion.md#explicit-text-lengths) for the call.

Each [`parameter`](../include/tao/pq/parameter.hpp) owns its libpq arrays and shares the captured values with copies and combined lists.
Binding and submission borrow [input lists](../doc/Statement.md#dynamic-parameters), including during checkout and callbacks.
Only move construction and move assignment consume a list.

When submitting multiple lists or mixing lists with ordinary arguments, taoPQ borrows the lists’ encoded values without copying their shared owners.
The temporary arrays of types, value pointers, lengths and formats share one buffer.
The [inline storage limit](Test-Coverage.md#allocation-and-binding) counts SQL positions across all arguments, including each column of a composite value. Empty lists contribute no positions.

In [`query_state::bind_and_send()`](../include/tao/pq/internal/query_state.hpp), the comma fold converts and validates each argument from left to right.
Keep traits construction and the final send in the same full-expression. Otherwise traits or implicit conversion temporaries can expire while the arrays still point into them.

Use the same PostgreSQL position limit for list construction and combined submission. Check the total width before conversion when it is known. Grow the arrays geometrically for incremental binds.
Roll back an in-place append on any failure, including iterator and placeholder exceptions.
Save the column count and the owner count separately because one binding can supply several columns.
Build replacements separately for `reset()` and explicit self-binding so every occurrence of the destination supplies the original values.
Skip formatting for empty appends. At the PostgreSQL limit even a request for zero placeholders starting at position 65,536 would throw.

When binding borrowed columns into a list, pass the temporary traits object to `parameter_storage::capture_values()` by const reference.
Keep construction, `fill()` and the byte copy in one full-expression. An implicit conversion temporary can expire after `fill()` while the arrays still hold pointers into it.
The [parameter type test](../test/unit/parameter_type.cpp) checks the lifetime during `value()`. The [parameter test](../test/integration/parameter.cpp) checks the captured bytes after the temporary is destroyed.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
