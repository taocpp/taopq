# API reference

[Manual](TOC.md) · [By task](How-To.md)

Look up a public name or header, or [start from a task](How-To.md). Names are in `tao::pq` unless qualified.
Use [`<tao/pq.hpp>`](Headers.md) for all built-in conversions. For an individual header such as `connection.hpp`, include `<tao/pq/connection.hpp>`.

| Area | Common operations | Details |
|---|---|---|
| [Connections](#connections-and-sessions) | [`create`](Connection.md#connection-settings), [`execute`](Connection.md#executing-statements) | [Pool checkout](Connection-Pool.md#borrowing-connections) |
| [Statements and transactions](#statements-and-transactions) | [`prepare`](Prepared-Statements.md#preparing-and-deallocating), [`transaction`](Transaction.md#creating-transactions) | [Savepoints](Transaction.md#creating-a-child-transaction) |
| [Results](#results-and-conversion) | [`as`](Result.md#expected-rows-and-columns), [`iter`](Result.md#typed-iteration) | [Custom conversions](#custom-conversions) |
| [COPY and large objects](#copy-and-large-objects) | [`insert`](Bulk-Transfer.md#row-types-and-column-counts), [`get_row`](Bulk-Transfer.md#reading-rows) | [Binary data](Binary-Data.md) |
| [I/O and time limits](#io-attempts-and-time-limits) | [`poll`](Event-Loop.md#polling-an-attempt), [`set_deadline`](Connection.md#timeouts) | [Cancellation](Cancellation.md) |
| [Messages and diagnostics](#messages-diagnostics-and-versions) | [`notify`](Notifications.md#sending-messages), [`sql_error`](Error-Handling.md#sql-errors) | [SQLSTATE](SQLSTATE.md) |

Jump to a synopsis for [connections](Connection.md#synopsis), [pools](Connection-Pool.md#synopsis), [transactions](Transaction.md#synopsis), [results](Result.md#synopsis) or [COPY](Bulk-Transfer.md#synopsis).
See [reference conventions](#reading-the-reference) for notation, constraints and enum output.

## Connections and sessions

### Opening and using a session

`connection.hpp` · `connection_parameters.hpp`

| Purpose | Public names |
|---|---|
| Open a session | [`connection::create`](Connection.md#connection-settings) · [`connect_start`](Connection.md#nonblocking-connection-establishment) |
| Build settings | [`connection_parameters`](Connection.md#structured-connection-parameters) · [`entry`, `add`, `empty`, `size`](Connection.md#building-a-configuration) |
| Run SQL | [`execute`](Connection.md#executing-statements) · [`quote_identifier`](Connection.md#quoting-identifiers) |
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
| Borrow a session | [`connection`](Connection-Pool.md#borrowing-connections) · [`connection_start`](Connection-Pool.md#nonblocking-checkout) · [`try_borrow`](Connection-Pool.md#application-managed-creation) |
| Maintain idle sessions | [`add_connection`](Connection-Pool.md#adding-an-idle-connection) · [`erase_invalid`](Connection-Pool.md#cleanup) · [`on_change`](Connection-Pool.md#maintenance-notifications) |
| Read counts | [`empty`, `size`, `borrowed`, `statistics`, `total`](Connection-Pool.md#pool-statistics) |
| Inspect slots | [`connection_pool_statistics`, `idle`, `creating`, `processing`](Connection-Pool.md#pool-statistics) |
| Check ages | [`connection_pool_snapshot`, `idle_created_at`, `snapshot`](Connection-Pool.md#idle-connection-ages) |

### Inspecting session state

`connection_status.hpp` · `transaction_status.hpp` · `pipeline_status.hpp` · `connection.hpp`

| Purpose | Public names |
|---|---|
| Check readiness | [`status`, `is_open`, `is_idle`, `is_busy`](Session.md#checking-status) |
| Inspect state | [`connection_status`, `transaction_status`, `pipeline_status`](Session.md#checking-status) |
| Identify the server | [`backend_pid`, `server_version`, `protocol_version`](Session.md#connection-and-server-metadata) |
| Inspect settings | [`database`, `user`, `host`, `host_address`, `port`, `parameter_status`](Session.md#connection-and-server-metadata) |
| Inspect TLS | [`ssl_in_use`, `ssl_attribute`, `ssl_attribute_names`](Session.md#ssl-and-tls-attributes) |
| Access libpq | [`underlying_raw_ptr`](Session.md#underlying-connection-pointer) |

## Statements and transactions

### Preparing statements

`statement_type.hpp` · `text_type.hpp` · `prepared.hpp` · `prepared_attempt.hpp`

| Purpose | Public names |
|---|---|
| Choose input | [`statement_type`](Statement.md#statement-types), [`text_type`](Statement.md#text-arguments) |
| Name a statement | [`prepared::name`, `prepared_literal::name`, `literals::operator""_prepared`](Statement.md#prepared-statements) |
| Manage statements | [`prepare`, `deallocate`](Prepared-Statements.md#preparing-and-deallocating) · [`describe`](Prepared-Statements.md#describing-prepared-statements) |
| Start without waiting | [`prepare_start`, `describe_start`, `deallocate_start`](Prepared-Statements.md#nonblocking-prepared-statement-management) |
| Track completion | [`prepare_attempt`, `describe_attempt`, `deallocate_attempt`](Prepared-Statements.md#nonblocking-prepared-statement-management) |

### Binding parameters

`parameter.hpp` · `placeholder.hpp`

| Purpose | Public names |
|---|---|
| Build a list | [`parameter<Max = 16>`, `capacity`, `empty`, `size`, `bind`, `reset`](Statement.md#dynamic-parameters) |
| Bind a range | [`bind_range`](Statement.md#binding-a-range) |
| Generate placeholders | [`placeholder(position)`, `placeholders(count, first = 1)`](Statement.md#generating-placeholders) |
| Bind and number | [`bind_placeholder`, `bind_placeholders`, `placeholders`](Statement.md#binding-and-generating-placeholders) |
| Check support | [`parameter_type`, `parameter_type_dynamic`](Parameter-Type-Conversion.md#checking-parameter-support) |

### Managing transactions

`transaction.hpp` · `access_mode.hpp` · `isolation_level.hpp`

| Purpose | Public names |
|---|---|
| Start work | [`transaction`](Transaction.md#creating-transactions) · [`direct`](Transaction.md#direct-transactions) |
| Choose options | [`access_mode`, `isolation_level`](Connection.md#creating-a-database-transaction) |
| Run SQL | [`execute`](Transaction.md#statement-execution) |
| Create a child | [`subtransaction`](Transaction.md#creating-a-child-transaction) |
| Finish work | [`commit`](Transaction.md#committing-a-transaction) · [`rollback`](Transaction.md#aborting-a-transaction) · [destruction](Transaction.md#transaction-destruction) |

### Retrying transactions

`transaction_retry_options.hpp`

| Purpose | Public names |
|---|---|
| Retry on a connection or pool | [`retry_transaction`](Transaction.md#retrying-transactions) |
| Set limits | [`transaction_retry_options`, `max_attempts`, `isolation`, `access`](Transaction.md#options-and-ownership) · [`deadline`](Transaction.md#one-deadline-across-attempts) |
| Observe retries | [`on_retry`](Transaction.md#retry-callback) |

### Sending and receiving results

`transaction_base.hpp` · `pipeline.hpp`

| Purpose | Public names |
|---|---|
| Share ownership | [`shared_from_this`](Transaction.md#shared-ownership) · [`connection`](Transaction.md#accessing-the-connection) |
| Submit and read | [`transaction_base::send`, `get_result`](Transaction.md#sending-and-receiving-separately) · [`try_get_result`](Transaction.md#nonblocking-result-retrieval) |
| Stream rows | [`set_single_row_mode`, `set_chunk_mode`](Transaction.md#streaming-query-results) |
| Manage a pipeline | [`pipeline`](Pipeline.md#pipeline-ownership) · [`finish`](Pipeline.md#finishing-a-pipeline) |
| Synchronize commands | [`sync`, `consume_sync`](Pipeline.md#consuming-synchronization-markers) · [`send_flush_request`](Pipeline.md#pipeline-flush-requests) |
| Control pipeline mode | [`enter_pipeline_mode`, `exit_pipeline_mode`](Pipeline.md#pipeline-ownership) · [`pipeline_sync`, `consume_pipeline_sync`](Pipeline.md#consuming-synchronization-markers) |

## Results and conversion

### Reading results

`result.hpp` · `result_status.hpp`

| Purpose | Public names |
|---|---|
| Inspect a command | [`result`, `result_status`, `status`](Result.md#result-status) · [`command_tag`](Result.md#non-query-results) |
| Count changes | [`has_rows_affected`, `rows_affected`](Result.md#non-query-results) |
| Check expectations | [`expect_rows`, `expect_columns`, `expect_rows_affected`](Result.md#explicit-result-assertions) |
| Inspect rows | [`size`, `empty`, `columns`, `name`, `index`, `get`, `is_null`](Result.md#basics) |
| Select a row | [`at`, `operator[]`](Result.md#row-access) |
| Convert a result | [`as`, `optional`, `pair`, `tuple`](Result.md#expected-rows-and-columns) · [`iter`](Result.md#typed-iteration) |
| Collect rows | [`as_container`, `vector`, `map`](Result.md#container-conversions) |
| Iterate | [`begin`, `end`, `cbegin`, `cend`, `rbegin`, `rend`, `crbegin`, `crend`](Result.md#row-and-field-iterators) |
| Inspect metadata | [`parameters`, `parameter_type`](Result.md#prepared-statement-parameters) · [`type`, `type_modifier`, `table`, `table_column`](Result.md#column-metadata) |
| Access libpq | [`underlying_raw_ptr`](Result.md#temporary-results-and-borrowing) |

### Selecting rows and fields

`row.hpp` · `field.hpp` · `null.hpp`

| Purpose | Public names |
|---|---|
| Select columns | [`row`, `at`, `operator[]`, `slice`](Result.md#field-access) |
| Inspect a field | [`field`, `name`, `index`, `size`](Result.md#fields) |
| Read a field | [`view`, `get`, `is_null`](Result.md#fields) |
| Convert a row | [`as`, `optional`, `pair`, `tuple`](Result.md#row-data-conversion) |
| Handle SQL NULL | [`null`, `null_t`](Parameter-Type-Conversion.md#null), [NULL comparisons](Result.md#fields) |

### PostgreSQL and C++ types

`oid.hpp` · `binary.hpp` · `parameter_traits.hpp` · `chrono.hpp`

| Purpose | Public names |
|---|---|
| Identify types | [`oid`, `builtin_type_name`, `builtin_array_type`, `builtin_element_type`](Result.md#postgresql-type-oids) |
| Work with bytes | [`binary`, `binary_view`, `to_binary`, `to_binary_view`](Binary-Data.md) · [`binary_parameter`](Binary-Data.md#binary-wire-format) |
| Convert dates and times | [Calendar, time point, time of day and duration conversions](Chrono.md) |

### Custom conversions

`bind.hpp` · `parameter_traits.hpp` · `result_traits.hpp`

| Purpose | Public names |
|---|---|
| Adapt a type | [`bind<T>` and `to_taopq`](Parameter-Type-Conversion.md#binding-a-third-party-type), [`from_taopq`](Result-Type-Conversion.md#from_taopq) |
| Encode parameters | [`parameter_traits`, `parameter_type_direct`](Parameter-Type-Conversion.md#taopqparameter_traits-t-) · [custom arguments](Parameter-Type-Conversion.md#to_taopq) |
| Describe columns | [`columns`, `type`, `value`, `format`, `length`](Parameter-Type-Conversion.md#taopqparameter_traits-t-) |
| Encode arrays and COPY | [`element` and `copy_to`](Parameter-Type-Conversion.md#array-and-copy-serialization) |
| Decode results | [`result_traits`, `from`, `null`, `result_traits_size`](Result-Type-Conversion.md#taopqresult_traits-t-) |
| Check result support | [`result_type`, `result_type_direct`, `result_type_composite`](Result-Type-Conversion.md#checking-conversion-support) |
| Check ownership | [`self_contained_result_type`, `result_traits_self_contained`](Result-Type-Conversion.md#self-contained-and-borrowed-results) |

### Aggregates and arrays

`is_aggregate.hpp` · `parameter_traits_aggregate.hpp` · `result_traits_aggregate.hpp` · `is_array.hpp` · `parameter_traits_array.hpp` · `result_traits_array.hpp`

| Purpose | Public names |
|---|---|
| Register aggregates | [`is_aggregate`, `is_aggregate_parameter`, `is_aggregate_result`](Aggregate-Support.md#registration) |
| Bind arrays | [`is_array`, `is_array_parameter`, `as_array`, `array_parameter`](Parameter-Type-Conversion.md#array-parameter-types) |
| Read arrays | [`is_array_result`, `array_delimiter`](Result-Type-Conversion.md#array-delimiters) |

### Optional values, pairs and tuples

`parameter_traits_optional.hpp` · `result_traits_optional.hpp` · `parameter_traits_pair.hpp` · `parameter_traits_tuple.hpp` · `result_traits_pair.hpp` · `result_traits_tuple.hpp`

| Purpose | Public names |
|---|---|
| Handle absence | [Nullable parameters](Parameter-Type-Conversion.md#stdoptional-t-), [optional result requirements](Result-Type-Conversion.md#optional-result-requirements) |
| Combine columns | [Composite parameter metadata](Parameter-Type-Conversion.md#composite-parameter-metadata), [pair](Result-Type-Conversion.md#stdpair-t-u-) and [tuple](Result-Type-Conversion.md#stdtuple-ts-) results |

## COPY and large objects

### Transferring rows

`table_reader.hpp` · `table_writer.hpp` · `table_row.hpp` · `table_field.hpp`

| Purpose | Public names |
|---|---|
| Start COPY | [`table_writer`](Bulk-Transfer.md#writing-rows) · [`table_reader`](Bulk-Transfer.md#reading-rows) |
| Write rows | [`insert`](Bulk-Transfer.md#row-types-and-column-counts) · [`insert_raw`](Bulk-Transfer.md#writing-raw-data) |
| Finish writing | [`commit`](Bulk-Transfer.md#checking-the-final-response) · [`abort`](Bulk-Transfer.md#aborting-copy-and-handling-errors) |
| Read rows | [`get_row`](Bulk-Transfer.md#reading-rows) · [`row`](Bulk-Transfer.md#row-access-and-bounds) · [`iter`](Bulk-Transfer.md#typed-copy-iteration) · [`cancel`](Bulk-Transfer.md#stopping-a-reader-early) |
| Collect remaining rows | [`as_container`, `vector`, `map`](Bulk-Transfer.md#collecting-rows) |
| Decode a line | [`get_raw_data`, `parse_row`, `has_row`, `fields`](Bulk-Transfer.md#accessing-copy-fields-directly) |
| Select fields | [`table_row`, `table_field`, slicing and bounds](Bulk-Transfer.md#row-access-and-bounds) · [nullable field access](Bulk-Transfer.md#sql-null-and-field-text) |
| Convert rows | [`as`, `get`, `optional`, `pair`, `tuple`](Bulk-Transfer.md#converting-rows-and-slices) |

### Nonblocking COPY

`nonblocking_copy.hpp` · `copy_read_status.hpp`

| Purpose | Public names |
|---|---|
| Start a transfer | [`start`, `nonblocking_table_reader`, `nonblocking_table_writer`](Nonblocking-COPY.md#operations) |
| Read and drain | [`copy_read_status`, `try_get_row`, `try_get_raw_data`, `try_drain`](Nonblocking-COPY.md#reading-without-waiting) |
| Finish writing | [`try_commit`, `try_abort`](Nonblocking-COPY.md#writing-without-waiting) |

### Large objects

`large_object.hpp`

| Purpose | Public names |
|---|---|
| Manage objects | [`large_object`](Large-Object.md#synopsis) · [`create`](Large-Object.md#creating-a-large-object) · [`remove`](Large-Object.md#removing-a-large-object) |
| Transfer files | [`import_file`](Large-Object.md#importing-a-large-object) · [`export_file`](Large-Object.md#exporting-a-large-object) |
| Check and close | [`is_open`, `close`](Large-Object.md#closing-a-large-object) |
| Transfer bytes | [`write`](Large-Object.md#writing-data-to-a-large-object) · [`read`](Large-Object.md#reading-data-from-a-large-object) · [`resize`](Large-Object.md#truncating-a-large-object) |
| Position the cursor | [`seek`](Large-Object.md#seeking-in-a-large-object) · [`tell`](Large-Object.md#obtaining-the-seek-position-of-a-large-object) |

## I/O, attempts and time limits

### Waiting for I/O

`connection.hpp` · `socket_interest.hpp` · `poll.hpp`

| Purpose | Public names |
|---|---|
| Limit waits | [`timeout`, `set_timeout`, `reset_timeout`](Connection.md#timeouts) |
| Share a deadline | [`deadline`, `set_deadline`, `reset_deadline`](Connection.md#sharing-a-deadline) |
| Drive a query | [`socket`, `try_flush`, `consume_input`](Event-Loop.md#driving-a-query) |
| Poll an attempt | [`socket_interest`, `interest`, `poll`](Event-Loop.md#polling-an-attempt) |
| Choose a poller | [`poll::callback`, `poll::status`](Callbacks.md#customizable-poll-callback) |
| Configure polling | [`poll_callback`, `set_poll_callback`, `reset_poll_callback`](Callbacks.md#customizable-poll-callback) |

### Connection and transaction attempts

`connection_attempt.hpp` · `connection_pool_attempt.hpp` · `transaction_attempt.hpp` · `cancel_handle.hpp` · `cancel_attempt.hpp`

| Purpose | Public names |
|---|---|
| Connect or borrow | [`connection_attempt`](Connection.md#nonblocking-connection-establishment), [`connection_pool_attempt`](Connection-Pool.md#nonblocking-checkout) |
| Start a transaction | [`transaction_start`, `subtransaction_start`, `transaction_attempt`](Transaction.md#nonblocking-transaction-control) |
| Finish a transaction | [`commit_start`, `rollback_start`, `transaction_finish_attempt`](Transaction.md#nonblocking-transaction-control) |
| Cancel work | [`make_cancel_handle`, `cancel_handle::cancel`](Cancellation.md), [`cancel_start`, `cancel_attempt`](Cancellation.md#nonblocking-query-cancellation) |

## Messages, diagnostics and versions

### Notices and notifications

`notice.hpp` · `notification.hpp`

| Purpose | Public names |
|---|---|
| Receive notices | [`notice`, `notice_handler`, `set_notice_handler`, `reset_notice_handler`, `take_notice_exception`](Notifications.md#server-notices-and-warnings) |
| Exchange messages | [`notification`, `channel`, `payload`, `listen`, `unlisten`, `notify`](Notifications.md#notification-framework) |
| Access libpq | [`notification::underlying_raw_ptr`](Notifications.md#notification-framework) |
| Handle notifications | [`notification_handler`, `set_notification_handler`, `reset_notification_handler`](Notifications.md#handling-messages) |
| Dispatch messages | [`dispatch_notifications`, `read_and_dispatch_notifications`, `take_notification_exception`](Notifications.md#asynchronous-notifications) |

### Logging and error messages

`log.hpp` · `error_verbosity.hpp` · `error_context_visibility.hpp`

| Purpose | Public names |
|---|---|
| Configure logging | [`log`, `log_handler`, `set_log_handler`, `reset_log_handler`](Logging.md), [cleanup events](Logging.md#failure-and-cleanup-events) |
| Read messages | [`error_message`](Session.md#error-messages) |
| Set verbosity | [`error_verbosity`, `set_error_verbosity`, `reset_error_verbosity`](Session.md#error-verbosity-and-context) |
| Set context | [`error_context_visibility`, `set_error_context_visibility`, `reset_error_context_visibility`](Session.md#error-verbosity-and-context) |

### Handling failures

`exception.hpp` · `conversion_diagnostics.hpp` · `sql_diagnostics.hpp`

| Purpose | Public names |
|---|---|
| Catch exceptions | [`error`, `network_error`, `timeout_reached`, `pool_exhausted`, `connection_error`, `connection_exception`](Error-Handling.md#choosing-an-exception-handler) |
| Locate errors | [`error::location()`](Error-Handling.md#c-source-locations) |
| Check commit outcomes | [`commit_rolled_back`, `transaction_outcome_unknown`](Error-Handling.md#transaction-outcomes) |
| Check results | [`result_error`, `conversion_error`](Error-Handling.md#result-errors) |
| Inspect conversions | [`conversion_error::diagnostics`](Result-Type-Conversion.md#diagnostic-fields) · [`conversion_diagnostics` and its fields](Result-Type-Conversion.md#diagnostic-fields) |
| Inspect SQL errors | [`sql_error`, `sql_error::sqlstate`](Error-Handling.md#sql-errors) · [all SQLSTATE classes and exception names](SQLSTATE.md) |
| Read SQL diagnostics | [`sql_error::diagnostics`](Error-Handling.md#structured-diagnostics) · [`sql_diagnostics` and its fields](Error-Handling.md#structured-diagnostics) |

### Version macros

`version.hpp` defines [`TAO_PQ_VERSION`, `TAO_PQ_VERSION_MAJOR`, `TAO_PQ_VERSION_MINOR`, `TAO_PQ_VERSION_PATCH`](Headers.md#version-macros).

## Reading the reference

The index groups public names by purpose. Follow a name for call forms, overloads and requirements. `→` identifies a return type. `args...` means zero or more arguments unless a narrower constraint is stated.
For overload selection see [text arguments](Statement.md#text-arguments), [parameter constraints](Parameter-Type-Conversion.md) and [result constraints](Result-Type-Conversion.md#checking-conversion-support).
A shared owner, an active operation and a valid borrow have [different lifetimes](Concepts.md).
Check [error types](Error-Handling.md#choosing-an-exception-handler), [recovery](Error-Handling.md#recovery) and [availability](Requirements.md#database-requirements) alongside the operation.

### Enum output

Use `std::format` with a narrow format string or insert an enum into `std::ostream`.
`taopq_format_as(value)` is a `constexpr`, `noexcept` overload in the enum's namespace, including `tao::pq::poll` for `poll::status`.
It returns a `std::string_view` of the enum label, or `"<unknown>"` for an unknown status or option.
For `oid` it returns the numeric libpq `Oid`. Use [`builtin_type_name`](Result.md#postgresql-type-oids) for a built-in type name.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
