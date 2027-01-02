# API reference

[Manual](TOC.md) · [By task](How-To.md)

Look up a public name or header, or [start from a task](How-To.md). Names are in `tao::pq` unless qualified.

| Area | Common lookups | Details |
|---|---|---|
| [Connections](#connections-and-sessions) | [`create`](Connection.md#opening-a-session), [`execute`](Statement.md#execute) | [Pool checkout](Connection-Pool.md#borrowing-connections) |
| [Statements and transactions](#statements-and-transactions) | [`prepare`](Prepared-Statements.md#preparing-a-statement), [`transaction`](Transaction.md#creating-transactions) | [Savepoints](Transaction.md#creating-a-child-transaction) |
| [Results](#results) | [`as`](Result.md#expected-rows-and-columns), [`iter`](Result.md#typed-iteration) | [Rows and fields](#selecting-rows-and-fields) |
| [Type conversion](#type-conversion) | [Parameters](#parameter-conversion), [results](#result-conversion) | [Aggregates and arrays](#aggregates-and-arrays) |
| [COPY and large objects](#copy-and-large-objects) | [`insert`](Bulk-Transfer.md#row-types-and-column-counts), [`get_row`](Bulk-Transfer.md#reading-the-next-row) | [Large object I/O](Large-Object.md#transferring-bytes) |
| [I/O, cancellation and time limits](#io-cancellation-and-time-limits) | [`poll`](Event-Loop.md#polling-an-attempt), [`set_deadline`](Connection.md#sharing-a-deadline) | [Cancellation](Cancellation.md) |
| [Messages and diagnostics](#messages-and-diagnostics) | [`notify`](Notifications.md#sending-messages), [`sql_error`](Error-Handling.md#sql-errors) | [SQLSTATE](SQLSTATE.md) |

Jump to a synopsis for [connections](Connection.md#synopsis), [pools](Connection-Pool.md#choosing-a-checkout-method), [transactions](Transaction.md#synopsis), [results](Result.md#synopsis) or [COPY](Bulk-Transfer.md#synopsis).

[Headers and versions](#headers-and-versions) · [Reference conventions](#reading-the-reference) · [Enum output](#enum-output)

## Connections and sessions

### Opening and using a session

`connection.hpp` · `connection_parameters.hpp`

| Purpose | Public names |
|---|---|
| Open a session | [`connection::create`](Connection.md#opening-a-session) · [`connect_start`](Connection.md#nonblocking-connection-establishment) |
| Build settings | [`connection_parameters`](Connection.md#structured-connection-parameters) · [`entry`, `add`, `empty`, `size`](Connection.md#building-a-configuration) |
| Run SQL | [`execute`](Statement.md#execute) · [`execute_start`](Event-Loop.md#running-one-statement) · [`stream_start`](Event-Loop.md#streaming-a-query) |
| Quote identifiers | [`quote_identifier`](Connection.md#quoting-identifiers) |
| Check age | [`created_at`](Connection.md#connection-age) |
| End or retire a session | [`close`](Connection.md#closing-a-connection) · [`discard_on_return`](Connection.md#discard-on-return) |
| Encode a password | [`password`](Session.md#password-encoding) |

### Pooling connections

`connection_pool.hpp` · `session_reset.hpp`

| Purpose | Public names |
|---|---|
| Create a pool | [`connection_pool::create`](Connection-Pool.md#creating-connection-pools) · [`connection_pool_options`](Connection-Pool.md#pool-options) |
| Limit capacity | [`max_connections`, `max_idle_connections`](Connection-Pool.md#connection-limits) |
| Configure reuse | [`initialize`](Connection-Pool.md#initializing-new-connections) · [`validate`](Connection-Pool.md#custom-validation) · [`reset`, `session_reset::preserve`, `discard_all`](Connection-Pool.md#resetting-sessions-on-checkout) |
| Run SQL | [`execute`](Connection-Pool.md#executing-statements) · [`retry_transaction`](Connection-Pool.md#retrying-a-transaction) |
| Configure checkout defaults | [Timeout](Connection-Pool.md#operation-timeout) · [Polling callback](Connection-Pool.md#customizable-poll-callback) · [Logging](Connection-Pool.md#pool-wide-logging) |
| Borrow a session | [`connection`](Connection-Pool.md#borrowing-connections) · [`connection_start`](Connection-Pool.md#nonblocking-checkout) · [`try_borrow_idle`](Connection-Pool.md#application-managed-creation) |
| Maintain idle sessions | [`add_connection`](Connection-Pool.md#adding-an-idle-connection) · [`erase_invalid`](Connection-Pool.md#cleanup) · [`on_change`](Connection-Pool.md#maintenance-notifications) |
| Read counts | [`statistics`, `connection_pool_statistics`, `total`](Connection-Pool.md#pool-statistics) |
| Inspect slots | [`idle`, `borrowed`, `creating`, `processing`](Connection-Pool.md#pool-statistics) |
| Check ages | [`connection_pool_snapshot`, `idle_created_at`, `snapshot`](Connection-Pool.md#idle-connection-ages) |

### Inspecting session state

`connection_status.hpp` · `transaction_status.hpp` · `pipeline_status.hpp` · `connection.hpp`

| Purpose | Public names |
|---|---|
| Check readiness | [`status`, `is_open`, `is_idle`, `is_busy`](Session.md#checking-status) |
| Inspect state | [`connection_status`, `transaction_status`, `pipeline_status`](Session.md#checking-status) |
| Identify the server | [`backend_pid`, `server_version`, `protocol_version`](Session.md#backend-and-protocol) |
| Inspect settings | [`database`, `user`, `host`, `host_address`, `port`, `parameter_status`](Session.md#database-endpoint-and-settings) |
| Inspect TLS | [`ssl_in_use`](Session.md#backend-and-protocol) · [`ssl_attribute`, `ssl_attribute_names`](Session.md#ssl-and-tls-attributes) |
| Access libpq | [`underlying_raw_ptr`](Session.md#underlying-connection-pointer) |

## Statements and transactions

### Executing statements

`statement_type.hpp` · `text_type.hpp`

| Purpose | Public names |
|---|---|
| Choose SQL text or a prepared statement | [`statement_type`](Statement.md#statement-types), [`text_type`](Statement.md#text-arguments) |
| Run SQL | [`execute`](Statement.md#execute) · [`execute_start`](Event-Loop.md#running-one-statement) · [`stream_start`](Event-Loop.md#streaming-a-query) · [positional parameters](Statement.md#positional-parameters) |

### Preparing statements

`prepared.hpp` · `prepared_attempt.hpp`

| Purpose | Public names |
|---|---|
| Name a statement | [`prepared::name`, `prepared_literal::name`, `literals::operator""_prepared`](Statement.md#prepared-statements) |
| Manage statements | [`prepare`](Prepared-Statements.md#preparing-a-statement) · [`deallocate`](Prepared-Statements.md#deallocating-a-statement) · [`describe`](Prepared-Statements.md#describing-prepared-statements) |
| Start without waiting | [`prepare_start`, `describe_start`, `deallocate_start`](Prepared-Statements.md#nonblocking-prepared-statement-management) |
| Track completion | [`prepare_attempt`, `describe_attempt`, `deallocate_attempt`](Prepared-Statements.md#nonblocking-prepared-statement-management) |

### Binding parameters

`parameter.hpp` · `placeholder.hpp`

| Purpose | Public names |
|---|---|
| Build a dynamic parameter list | [`parameter`](Statement.md#constructing-a-list) · [`max_size`, `empty`, `size`](Statement.md#inspecting-a-parameter-list) · [`bind`, `reset`](Statement.md#appending-and-replacing-values) |
| Bind a range | [`bind_range`](Statement.md#binding-a-range) · [`bind_rows` for `VALUES`](Statement.md#inserting-several-rows) |
| Generate placeholders | [`placeholder(position)`, `placeholders(count)`, `placeholders(placeholder_range)`](Statement.md#generating-placeholders) |
| Bind values and generate placeholders | [`bind_placeholder`, `bind_placeholders`, `placeholders`](Statement.md#binding-and-generating-placeholders) |
| Convert values | [Parameter conversion](#parameter-conversion) · [supported arguments](Parameter-Type-Conversion.md#checking-parameter-support) · [SQL NULL](Parameter-Type-Conversion.md#null) |

### Managing transactions

`transaction.hpp` · `pipeline.hpp` · `transaction_options.hpp` · `access_mode.hpp` · `isolation_level.hpp`

| Purpose | Public names |
|---|---|
| [Choose a transaction type](Transaction.md#choosing-a-transaction-type) | [`transaction`](Transaction.md#creating-transactions) · [`direct`](Transaction.md#direct-transactions) |
| Require a database transaction | [`require_database_transaction`](Transaction.md#requiring-a-database-transaction) |
| Choose transaction settings | [`transaction_options`, `isolation`, `access`, `deferrable`, `isolation_level`, `access_mode`](Connection.md#creating-a-database-transaction) |
| Run SQL | [`execute`](Transaction.md#statement-execution) · [`execute_start`](Event-Loop.md#running-one-statement) · [`stream_start`](Event-Loop.md#streaming-a-query) |
| [Share a transaction or pipeline](Transaction.md#ownership-and-lifetimes) | [`shared_from_this`, `weak_from_this`](Transaction.md#shared-ownership) |
| Access the session | [`connection`](Transaction.md#accessing-the-connection) |
| Create a subtransaction or [use a savepoint](Transaction.md#using-savepoints) | [`subtransaction`](Transaction.md#creating-a-child-transaction) |
| Finish work | [`commit`](Transaction.md#committing-a-transaction) · [`rollback`](Transaction.md#aborting-a-transaction) · [destruction](Transaction.md#transaction-destruction) |
| Check the outcome | [Commit](Transaction.md#top-level-commit-outcomes) · [Rollback](Transaction.md#rollback-outcomes) |

### Retrying transactions

`transaction_retry_options.hpp`

| Purpose | Public names |
|---|---|
| Retry on a connection or pool | [`retry_transaction`](Transaction.md#retrying-transactions) |
| Configure retries | [`transaction_retry_options`, `max_attempts`, `transaction`](Transaction.md#options-and-ownership) · [`deadline`](Transaction.md#retry-deadline) |
| Observe retries | [`on_retry`](Transaction.md#retry-callback) |

<a id="sending-and-receiving-results"></a>

### Query and pipeline I/O

`transaction.hpp` · `query_attempt.hpp` · `query_stream.hpp` · `pipeline.hpp`

| Purpose | Public names |
|---|---|
| Submit and read | [`send`, `get_result`](Transaction.md#sending-and-receiving-separately) |
| Check for pending responses | [`has_pending_result`](Transaction.md#pending-results) |
| Poll one statement | [`execute_start`, `query_attempt`](Event-Loop.md#running-one-statement) |
| Check buffered input | [`try_get_result`](Transaction.md#nonblocking-result-retrieval) · [Driving a query](Event-Loop.md#driving-a-query) |
| Stream without blocking | [`stream_start`, `stream_options::rows_per_chunk`, `query_stream::poll_next`, `interest`](Event-Loop.md#streaming-a-query) · [`query_stream::co_next`](Event-Loop.md#awaiting-stream-results) |
| Stream rows manually | [`set_chunk_mode`, `stream_options::rows_per_chunk`](Transaction.md#streaming-query-results) |
| Manage a pipeline | [`pipeline`](Pipeline.md#pipeline-ownership) · [`finish`](Pipeline.md#finishing-a-pipeline) |
| Synchronize commands | [`needs_sync`, `sync`, `consume_sync`](Pipeline.md#consuming-synchronization-markers) |
| Request buffered results | [`send_flush_request`](Pipeline.md#pipeline-flush-requests) |

<a id="results-and-conversion"></a>

## Results

### Reading results

`result.hpp` · `result_status.hpp` · `exact_name.hpp`

| Purpose | Public names |
|---|---|
| Inspect a command | [`result`, `result_status`, `status`](Result.md#result-status) · [`command_tag`](Result.md#non-query-results) |
| Count changes | [`has_rows_affected`, `rows_affected`](Result.md#non-query-results) |
| Check row and column counts | [`expect_rows`, `expect_columns`, `expect_rows_affected`](Result.md#explicit-result-assertions) |
| Inspect rows | [`size`, `empty`, `columns`](Result.md#basics) · [`get`, `is_null`](Result.md#null-and-text-access) |
| Look up a column | [`name`, `index`, `find_column`, `exact_name`](Result.md#column-names) |
| Convert a result | [`as`, `optional`](Result.md#expected-rows-and-columns) · [`iter`](Result.md#typed-iteration) |
| Collect rows | [`as_container`](Result.md#collecting-into-a-container) |
| Stream rows in chunks | [Select chunk mode after `send()`](Transaction.md#streaming-query-results) |
| Iterate | [`begin`, `end`, `cbegin`, `cend`, `rbegin`, `rend`, `crbegin`, `crend`](Result.md#row-and-field-iterators) |
| Inspect metadata | [`parameters`, `result::parameter_type`](Result.md#prepared-statement-parameters) · [`type`, `type_modifier`, `table`, `table_column`](Result.md#column-metadata) |
| Access libpq | [`underlying_raw_ptr`](Result.md#native-result-access) |

### Selecting rows and fields

`row.hpp` · `field.hpp`

| Purpose | Public names |
|---|---|
| Select a row | [`result::at`, `result::operator[]`](Result.md#row-access) |
| Look up a column | [`row::name`, `row::index`, `row::find_column`, `exact_name`](Result.md#column-names) |
| Select columns | [`row::at`, `row::operator[]`](Result.md#selecting-a-field) · [`row::slice`](Result.md#slicing-a-row) |
| Inspect a field | [`field`, `name`, `index`, `size`](Result.md#fields) |
| Read a field | [`view`, `get`](Result.md#fields) |
| Convert a field | [`as`, `optional`](Result.md#field-data-conversion) |
| Convert a row | [`as`, `get`](Result.md#row-data-conversion) · [`optional`](Result.md#optional-values-in-a-row) · [Composite values](Result.md#composite-values) |
| Check for SQL NULL | [`is_null` and comparisons with `null`](Result.md#fields) |

<a id="custom-conversions"></a>

## Type conversion

[Parameter conversion](#parameter-conversion) encodes C++ values for PostgreSQL. [Result conversion](#result-conversion) reads PostgreSQL values into C++ types.

### PostgreSQL and C++ types

`oid.hpp` · `binary.hpp` · `chrono.hpp`

| Purpose | Public names |
|---|---|
| Identify types | [`oid`](Result.md#postgresql-type-oids) · [`builtin_type_name`](Result.md#built-in-type-names) · [`builtin_array_type`, `builtin_element_type`](Result.md#built-in-array-and-element-types) |
| Work with bytes | [`binary`, `binary_view`](Binary-Data.md#c-binary-data) · [`to_binary`, `to_binary_view`](Binary-Data.md#passing-binary-data) |
| Convert dates and times | [Calendar, time point, time of day and duration conversions](Chrono.md) |

### Parameter conversion

`parameter_traits.hpp` · `parameter.hpp` · `bind.hpp` · `null.hpp`

| Purpose | Public names |
|---|---|
| Bind a value | [Built-in parameter types](Parameter-Type-Conversion.md#built-in-types) · [`null`, `null_t`](Parameter-Type-Conversion.md#null) · [`binary_parameter`](Binary-Data.md#binary-wire-format) |
| Check parameter support | [`parameter_type`, `parameter_type_direct`, `parameter_type_dynamic`](Parameter-Type-Conversion.md#checking-parameter-support) |
| Adapt a type | [`to_taopq`](Parameter-Type-Conversion.md#to_taopq) · [`bind<T>`](Parameter-Type-Conversion.md#binding-a-third-party-type) |
| Encode parameters | [`parameter_traits`](Parameter-Type-Conversion.md#taopqparameter_traits-t-) |
| Describe columns | [`columns`, `type`, `value`, `format`, `length`](Parameter-Type-Conversion.md#taopqparameter_traits-t-) |
| Encode arrays and COPY | [`element` and `copy_to`](Parameter-Type-Conversion.md#array-and-copy-serialization) |

### Result conversion

`result_traits.hpp` · `bind.hpp`

| Purpose | Public names |
|---|---|
| Read a value | [Built-in result types](Result-Type-Conversion.md#built-in-types) · [conversion errors](Result-Type-Conversion.md#conversion-errors) |
| Adapt a type | [`from_taopq`](Result-Type-Conversion.md#from_taopq) · [`bind<T>`](Result-Type-Conversion.md#non-intrusive-placement) |
| Decode results | [`result_traits`, `from`, `null`, `result_traits_size`](Result-Type-Conversion.md#taopqresult_traits-t-) |
| Check result support | [`result_type`, `result_type_direct`, `result_type_composite`](Result-Type-Conversion.md#checking-conversion-support) |
| Check whether converted values borrow storage | [`self_contained_result_type`](Result-Type-Conversion.md#checking-conversion-support) · [`result_traits_self_contained`](Result-Type-Conversion.md#ownership-of-custom-conversions) · [borrowing rules](Result-Type-Conversion.md#self-contained-and-borrowed-results) |

### Aggregates and arrays

`is_aggregate.hpp` · `parameter_traits_aggregate.hpp` · `result_traits_aggregate.hpp` · `is_array.hpp` · `parameter_traits_array.hpp` · `result_traits_array.hpp`

| Purpose | Public names |
|---|---|
| Register aggregates | [`is_aggregate`, `is_aggregate_parameter`, `is_aggregate_result`](Aggregate-Support.md#registration) |
| Configure arrays | [`is_array`](Parameter-Type-Conversion.md#using-a-container-as-a-scalar) · [`array_delimiter`](Parameter-Type-Conversion.md#array-delimiters) |
| Bind arrays | [`is_array_parameter`](Parameter-Type-Conversion.md#using-a-container-as-a-scalar) · [`as_array`](Parameter-Type-Conversion.md#explicit-array-conversion) |
| Read arrays | [`is_array_result`](Result-Type-Conversion.md#array-result-containers) |

### Optional values, pairs and tuples

`parameter_traits_optional.hpp` · `result_traits_optional.hpp` · `parameter_traits_pair.hpp` · `parameter_traits_tuple.hpp` · `result_traits_pair.hpp` · `result_traits_tuple.hpp`

| Purpose | Public names |
|---|---|
| Convert SQL NULL and optional values | [Nullable parameters](Parameter-Type-Conversion.md#stdoptional-t-), [optional result requirements](Result-Type-Conversion.md#optional-result-requirements) |
| Bind multiple columns | [`std::pair`](Parameter-Type-Conversion.md#stdpair-t-u-) · [`std::tuple`](Parameter-Type-Conversion.md#stdtuple-ts-) · [composite parameter metadata](Parameter-Type-Conversion.md#composite-parameter-metadata) |
| Read multiple columns | [`std::pair`](Result-Type-Conversion.md#stdpair-t-u-) · [`std::tuple`](Result-Type-Conversion.md#stdtuple-ts-) |

## COPY and large objects

### Transferring rows

`table_reader.hpp` · `table_writer.hpp` · `table_row.hpp` · `table_field.hpp`

| Purpose | Public names |
|---|---|
| Start COPY | [`table_writer`, `table_reader`](Bulk-Transfer.md#starting-a-transfer) |
| Write rows | [`insert`](Bulk-Transfer.md#row-types-and-column-counts) · [`insert_raw`](Bulk-Transfer.md#writing-raw-data) |
| Finish writing | [`finish`](Bulk-Transfer.md#checking-the-final-response) · [`abort`](Bulk-Transfer.md#aborting-copy-and-handling-errors) |
| Read rows | [`get_row`, `row`, `has_row`](Bulk-Transfer.md#reading-the-next-row) · [`iter`](Bulk-Transfer.md#typed-copy-iteration) |
| Finish reading | [`drain`, `cancel`](Bulk-Transfer.md#stopping-a-reader-early) |
| Collect remaining rows | [`as_container`](Bulk-Transfer.md#collecting-rows) |
| Decode a line | [`get_raw_data`, `parse_row`, `has_row`](Bulk-Transfer.md#accessing-copy-fields-directly) |
| Select fields | [`table_row::fields`](Bulk-Transfer.md#accessing-copy-fields-directly) · [`table_row`, `table_field`, slicing and bounds](Bulk-Transfer.md#row-access-and-bounds) · [nullable field access](Bulk-Transfer.md#sql-null-and-field-text) |
| Convert rows | [`as`, `get`, `optional`](Bulk-Transfer.md#converting-rows-and-slices) |

### Nonblocking COPY

`nonblocking_copy.hpp` · `copy_read_status.hpp` · `task.hpp`

| Purpose | Public names |
|---|---|
| Start a transfer | [`start`, `nonblocking_table_reader`, `nonblocking_table_writer`](Nonblocking-COPY.md#starting-a-transfer) |
| Check readiness | [`poll`, `interest`](Nonblocking-COPY.md#starting-a-transfer) |
| Prepare cancellation | [`make_cancel_handle`](Cancellation.md#creating-a-cancellation-handle) |
| Write rows | [`insert`, `insert_raw`](Nonblocking-COPY.md#writing-without-waiting) |
| Read and drain | [`copy_read_status`, `try_get_row`, `try_get_raw_data`, `try_drain`](Nonblocking-COPY.md#reading-without-waiting) |
| Finish writing | [`try_finish`, `try_abort`](Nonblocking-COPY.md#writing-without-waiting) |
| Await reader operations | [`co_ready`, `co_get_row`, `co_get_raw_data`, `co_drain`](Nonblocking-COPY.md#copy-await-expressions) |
| Await writer operations | [`co_ready`, `co_finish`, `co_abort`](Nonblocking-COPY.md#copy-await-expressions) |

### Large objects

`large_object.hpp`

| Purpose | Public names |
|---|---|
| Manage objects | [`large_object`](Large-Object.md#synopsis) · [`create`](Large-Object.md#creating-a-large-object) · [`remove`](Large-Object.md#removing-a-large-object) |
| Transfer files | [`import_file`](Large-Object.md#importing-a-large-object) · [`export_file`](Large-Object.md#exporting-a-large-object) |
| Check and close | [`is_open`, `close`](Large-Object.md#closing-a-large-object) |
| Transfer bytes | [`write`](Large-Object.md#writing-data-to-a-large-object) · [`read`](Large-Object.md#reading-data-from-a-large-object) · [`resize`](Large-Object.md#truncating-a-large-object) |
| Position the cursor | [`seek`](Large-Object.md#seeking-in-a-large-object) · [`tell`](Large-Object.md#obtaining-the-seek-position-of-a-large-object) |

<a id="io-attempts-and-time-limits"></a>

## I/O, cancellation and time limits

### Waiting for I/O

`connection.hpp` · `socket_interest.hpp` · `poll.hpp` · `task.hpp`

| Purpose | Public names |
|---|---|
| Limit waits | [`timeout`, `set_timeout`, `reset_timeout`](Connection.md#timeouts) |
| Share a deadline | [`deadline`, `set_deadline`, `reset_deadline`](Connection.md#sharing-a-deadline) |
| Stream a query | [`stream_start`, `stream_options`, `query_stream`](Event-Loop.md#streaming-a-query) · [`co_await stream.co_next()`](Event-Loop.md#awaiting-stream-results) |
| Run a query without blocking | [`execute_start`, `query_attempt`](Event-Loop.md#running-one-statement) |
| Drive query I/O manually | [`socket`, `try_flush`, `consume_input`](Event-Loop.md#manual-socket-operations) · [`try_get_result`](Transaction.md#nonblocking-result-retrieval) |
| Poll an attempt | [`socket_interest`, `interest`](Event-Loop.md#socket-interest) · [`poll`](Event-Loop.md#polling-an-attempt) |
| Compose attempts with coroutines | [`task<T>`, `task<void>`](Event-Loop.md#composing-attempts-with-coroutines) |
| Yield to the event loop | [`yield`, `task::poll( stop_on_yield )`, `stop_on_yield_t`, `task_step<T>`](Event-Loop.md#yielding-to-the-event-loop) |
| Await a task in Asio (experimental) | [`co_await` in Boost.Asio or standalone Asio](Integrations.md#awaiting-tasks-in-asio) |
| Run tasks on callback frameworks (experimental) | [`glib::task_group`, `libevent::task_group`, `libuv::task_group`, `qt::task_group`](Task-Groups.md#choose-a-framework) · [`submit`](Task-Groups.md#submit-a-task) |
| Route task failures (experimental) | [`with_error_handler`, `on_completion_error`](Task-Groups.md#share-error-handling) |
| Inspect or abandon submitted tasks (experimental) | [`request_handle`, `done`, `empty`, `abandon`](Task-Groups.md#abandonment-and-shutdown) |
| Choose a poller | [`poll::callback`, `poll::status`](Callbacks.md#customizable-poll-callback) |
| Configure polling | [`poll_callback`, `set_poll_callback`, `reset_poll_callback`](Callbacks.md#customizable-poll-callback) |

### Connection and transaction attempts

`connection_attempt.hpp` · `connection_pool_attempt.hpp` · `transaction_attempt.hpp`

| Purpose | Public names |
|---|---|
| Connect or borrow | [`connection_attempt`](Connection.md#nonblocking-connection-establishment), [`connection_pool_attempt`](Connection-Pool.md#nonblocking-checkout) |
| Start a transaction | [`transaction_start`, `subtransaction_start`, `transaction_attempt`](Transaction.md#nonblocking-control) |
| Finish a transaction | [`commit_start`, `rollback_start`, `transaction_finish_attempt`](Transaction.md#nonblocking-control) |

### Query cancellation

`query_attempt.hpp` · `query_stream.hpp` · `nonblocking_copy.hpp` · `cancel_handle.hpp` · `cancel_attempt.hpp`

| Purpose | Public names |
|---|---|
| Manage handle lifetime | [`cancel_handle`](Cancellation.md#handle-ownership-and-lifetime) |
| Prepare cancellation during a query | [`query_attempt::make_cancel_handle`, `query_stream::make_cancel_handle`](Cancellation.md#creating-a-cancellation-handle) |
| Prepare cancellation during COPY | [`nonblocking_table_reader::make_cancel_handle`, `nonblocking_table_writer::make_cancel_handle`](Cancellation.md#creating-a-cancellation-handle) |
| Prepare cancellation on a connection | [`connection::make_cancel_handle`](Cancellation.md#cancelling-a-blocking-operation) |
| Dispatch synchronously | [`cancel_handle::cancel`](Cancellation.md#cancelling-a-blocking-operation) |
| Dispatch without waiting | [`cancel_handle::cancel_start`, `cancel_attempt`](Cancellation.md#nonblocking-cancellation-dispatch) |

<a id="messages-diagnostics-and-versions"></a>

## Messages and diagnostics

### Notices and notifications

`notice.hpp` · `notification.hpp`

| Purpose | Public names |
|---|---|
| Receive notices | [`notice`, `notice_handler`, `set_notice_handler`, `reset_notice_handler`, `take_notice_exception`](Notifications.md#server-notices-and-warnings) |
| Exchange messages | [`notification`, `channel`, `payload`](Notifications.md#notification-framework) · [`listen`, `unlisten`](Notifications.md#channel-names) · [`notify`](Notifications.md#sending-messages) |
| Access libpq | [`notification::underlying_raw_ptr`](Notifications.md#notification-framework) |
| Handle notifications | [`notification_handler`, `set_notification_handler`, `reset_notification_handler`](Notifications.md#global-handler) · [per channel](Notifications.md#per-channel-handlers) |
| Dispatch messages | [`dispatch_notifications`, `read_and_dispatch_notifications`, `take_notification_exception`](Notifications.md#asynchronous-notifications) |

### Logging and error messages

`log.hpp` · `error_verbosity.hpp` · `error_context_visibility.hpp`

| Purpose | Public names |
|---|---|
| Configure logging | [`log`, `log_handler`, `set_log_handler`, `reset_log_handler`](Logging.md#installing-a-logger) |
| Trace operations | [Waits](Logging.md#waiting-for-results) · [Native calls](Logging.md#native-operations) · [COPY](Logging.md#copy-events) · [Cleanup](Logging.md#failure-and-cleanup-events) |
| Read messages | [`error_message`](Session.md#error-messages) |
| Set verbosity | [`error_verbosity`, `set_error_verbosity`, `reset_error_verbosity`](Session.md#error-verbosity-and-context) |
| Set context | [`error_context_visibility`, `set_error_context_visibility`, `reset_error_context_visibility`](Session.md#error-verbosity-and-context) |

### Handling failures

`exception.hpp` · `conversion_diagnostics.hpp` · `sql_diagnostics.hpp`

| Purpose | Public names |
|---|---|
| Catch exceptions | [`error`, `network_error`, `timeout_reached`, `pool_exhausted`, `connection_error`, `connection_exception`](Error-Handling.md#choosing-an-exception-handler) |
| Locate errors | [`error::location()`](Error-Handling.md#c-source-locations) |
| [Handle commit exceptions](Error-Handling.md#transaction-outcomes) | [`commit_rolled_back`](Error-Handling.md#taopqcommit_rolled_back) · [`transaction_outcome_unknown`](Error-Handling.md#taopqtransaction_outcome_unknown) |
| Inspect a failed rollback during `retry_transaction()` | [`rollback_failed`, `original_exception`, `rollback_exception`](Error-Handling.md#taopqrollback_failed) |
| Check results | [`result_error`, `conversion_error`](Error-Handling.md#result-errors) |
| Inspect conversions | [`conversion_error::diagnostics`](Result-Type-Conversion.md#diagnostic-fields) · [`conversion_diagnostics` and its fields](Result-Type-Conversion.md#diagnostic-fields) |
| Inspect SQL errors | [`sql_error`, `sql_error::sqlstate`](Error-Handling.md#sql-errors) · [all SQLSTATE classes and exception names](SQLSTATE.md) |
| Read SQL diagnostics | [`sql_error::diagnostics`](Error-Handling.md#structured-diagnostics) · [`sql_diagnostics` and its fields](Error-Handling.md#structured-diagnostics) |

<a id="version-macros"></a>

## Headers and versions

Use `<tao/pq.hpp>` for all built-in conversions. For an [individual header](Headers.md#choosing-headers) such as `connection.hpp`, include `<tao/pq/connection.hpp>`.

`version.hpp` defines [`TAO_PQ_VERSION`, `TAO_PQ_VERSION_MAJOR`, `TAO_PQ_VERSION_MINOR`, `TAO_PQ_VERSION_PATCH`](Headers.md#version-macros).

## Reading the reference

`→` identifies a return type. `args...` means zero or more arguments unless a narrower constraint is stated.
Expand a call summary for the exact declarations. Names in `internal::` describe implementation details. Use the public requirements alongside each declaration to check your arguments.
For overload selection see [text arguments](Statement.md#text-arguments), [parameter constraints](Parameter-Type-Conversion.md#checking-parameter-support) and [result constraints](Result-Type-Conversion.md#checking-conversion-support).
A shared owner, an active operation and a valid borrow have [different lifetimes](Concepts.md).
Check [error types](Error-Handling.md#choosing-an-exception-handler), [recovery](Error-Handling.md#recovery) and [availability](Requirements.md#database-requirements) alongside the operation.

### Enum output

Use `std::format` with a narrow format string or insert an enum into `std::ostream`.
`taopq_format_as(value)` is a `constexpr`, `noexcept` overload in the enum's namespace, including `tao::pq::poll` for `poll::status`.
It returns a `std::string_view` of the enum label, or `"<unknown>"` for an unknown status or option.
For `oid` it returns the numeric libpq `Oid`. Use [`builtin_type_name`](Result.md#built-in-type-names) for a built-in type name.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2027 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
