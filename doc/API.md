# API reference

[Manual](TOC.md) · [By task](How-To.md)

Find a public name on this page or [start from a task](How-To.md). Names are in `tao::pq` unless qualified.
Use [`<tao/pq.hpp>`](Headers.md) for all built-in conversions. For an individual header such as `connection.hpp`, include `<tao/pq/connection.hpp>`.

## Reading the reference

Operation tables use call forms. `→` identifies a return type. `args...` means zero or more arguments unless a narrower constraint is stated.
For overload selection see [text arguments](Statement.md#text-arguments), [parameter constraints](Parameter-Type-Conversion.md) and [result constraints](Result-Type-Conversion.md#checking-conversion-support).
A shared owner, an active operation and a valid borrow have [different lifetimes](Concepts.md).
Check [error types](Error-Handling.md#choosing-an-exception-handler), [recovery](Error-Handling.md#recovery) and [availability](Requirements.md#database-requirements) alongside the operation.

### Enum output

Use `std::format` with a narrow format string or insert an enum into `std::ostream`.
`taopq_format_as(value)` is a `constexpr`, `noexcept` overload in the enum's namespace, including `tao::pq::poll` for `poll::status`.
It returns a `std::string_view` of the enum label, or `"<unknown>"` for an unknown status or option.
For `oid` it returns the numeric libpq `Oid`. Use [`builtin_type_name`](Result.md#postgresql-type-oids) for a built-in type name.

## Connections and sessions

| Header | Public names and operations |
|---|---|
| `connection.hpp` | [`connection::create`, `connect_start`](Connection.md#creating-a-connection), [`created_at`](Connection.md#connection-age), [`close`](Connection.md#closing-a-connection), [`discard_on_return`](Connection.md#discard-on-return), [`execute`](Statement.md#execute), [`quote_identifier`](Connection.md#quoting-identifiers), [`password`](Session.md#password-encoding) |
| `connection_parameters.hpp` | [`connection_parameters`, `entry`, `add`, `empty`, `size`](Connection.md#structured-connection-parameters) |
| `connection_status.hpp`, `transaction_status.hpp`, `pipeline_status.hpp` | [`connection_status`, `transaction_status`, `pipeline_status`, `status`, `is_open`, `is_idle`, `is_busy`](Session.md#checking-status) |
| `connection.hpp` | [`backend_pid`, `server_version`, `protocol_version`, `database`, `user`, `host`, `host_address`, `port`, `parameter_status`](Session.md#connection-and-server-metadata), [`ssl_in_use`, `ssl_attribute`, `ssl_attribute_names`](Session.md#ssl-and-tls-attributes), [`underlying_raw_ptr`](Session.md#underlying-connection-pointer) |
| `connection_pool.hpp` | [`connection_pool::create`, `connection_pool_options`, `validate`, `initialize`, `max_connections`, `max_idle_connections`, `on_change`, `reset`](Connection-Pool.md#synopsis), [`connection`](Connection-Pool.md#borrowing-connections), [`connection_start`](Connection-Pool.md#nonblocking-checkout), [`try_borrow`, `add_connection`](Connection-Pool.md#application-managed-creation), [`execute`](Connection-Pool.md#executing-statements), [`erase_invalid`](Connection-Pool.md#cleanup) |
| `connection_pool.hpp` | [`connection_pool_statistics`, `statistics`, `total`, `empty`, `size`, `borrowed`, `idle`, `creating`, `processing`](Connection-Pool.md#pool-statistics), [`connection_pool_snapshot`, `idle_created_at`, `snapshot`](Connection-Pool.md#idle-connection-ages) |
| `session_reset.hpp` | [`session_reset::preserve`, `discard_all`](Connection-Pool.md#resetting-sessions-on-checkout) |

## I/O, attempts and time limits

| Header | Public names and operations |
|---|---|
| `connection.hpp` | [`timeout`, `set_timeout`, `reset_timeout`, `deadline`, `set_deadline`, `reset_deadline`](Connection.md#timeouts), [`socket`, `try_flush`, `consume_input`](Event-Loop.md#driving-a-query) |
| `socket_interest.hpp` | [`socket_interest`, `interest`, `poll`](Event-Loop.md#polling-an-attempt) for each kind of pending work |
| `connection_attempt.hpp`, `connection_pool_attempt.hpp` | [`connection_attempt`](Connection.md#nonblocking-connection-establishment), [`connection_pool_attempt`](Connection-Pool.md#nonblocking-checkout) |
| `cancel_handle.hpp`, `cancel_attempt.hpp` | [`make_cancel_handle`, `cancel_handle::cancel`](Cancellation.md), [`cancel_start`, `cancel_attempt`](Cancellation.md#nonblocking-query-cancellation) |
| `poll.hpp` | [`poll::callback`, `poll::status`, `poll_callback`, `set_poll_callback`, `reset_poll_callback`](Callbacks.md#customizable-poll-callback) |

## Statements and transactions

| Header | Public names and operations |
|---|---|
| `statement_type.hpp`, `text_type.hpp` | [`statement_type`](Statement.md#statement-types), [`text_type`](Statement.md#text-arguments) |
| `prepared.hpp` | [`prepared::name`, `prepared_literal::name`, `literals::operator""_prepared`](Statement.md#prepared-statements), [`prepare`, `describe`, `deallocate`](Prepared-Statements.md) |
| `prepared_attempt.hpp` | [`prepare_start`, `describe_start`, `deallocate_start`, `prepare_attempt`, `describe_attempt`, `deallocate_attempt`](Prepared-Statements.md#nonblocking-prepared-statement-management) |
| `parameter.hpp` | [`parameter<Max = 16>`, `capacity`, `empty`, `size`, `bind`, `reset`](Statement.md#dynamic-parameters), [`bind_range`](Statement.md#binding-a-range), [`bind_placeholder`, `bind_placeholders`, `placeholders`](Statement.md#binding-and-generating-placeholders), [`parameter_type`, `parameter_type_dynamic`](Parameter-Type-Conversion.md#checking-parameter-support) |
| `placeholder.hpp` | [`placeholder(position)`, `placeholders(count, first = 1)`](Statement.md#generating-placeholders) |
| `access_mode.hpp`, `isolation_level.hpp` | [`access_mode`, `isolation_level`, `direct`, `transaction`](Connection.md#creating-transactions) |
| `transaction.hpp` | [`transaction`, `subtransaction`, `execute`](Transaction.md#synopsis), [`commit`, `rollback`](Transaction.md#terminating-a-transaction), [destruction](Transaction.md#transaction-destruction) |
| `transaction_base.hpp` | [`shared_from_this`](Transaction.md#synopsis), [`transaction_base::send`, `get_result`](Transaction.md#statement-execution), [`try_get_result`](Transaction.md#nonblocking-result-retrieval), [`set_single_row_mode`, `set_chunk_mode`](Transaction.md#streaming-query-results), [`connection`](Transaction.md#accessing-the-connection) |
| `transaction_attempt.hpp` | [`transaction_start`, `subtransaction_start`, `commit_start`, `rollback_start`, `transaction_attempt`, `transaction_finish_attempt`](Transaction.md#nonblocking-transaction-control) |
| `transaction_retry_options.hpp` | [`retry_transaction`, `transaction_retry_options`, `max_attempts`, `isolation`, `access`, `deadline`, `on_retry`](Transaction.md#retrying-transactions) on a connection or pool |
| `pipeline.hpp` | [`pipeline`, `sync`, `send_flush_request`, `consume_sync`, `finish`](Pipeline.md), [`enter_pipeline_mode`, `exit_pipeline_mode`](Pipeline.md#pipeline-ownership), [`pipeline_sync`, `consume_pipeline_sync`](Pipeline.md#consuming-synchronization-markers) |

## Results and conversion

| Header | Public names and operations |
|---|---|
| `result.hpp`, `result_status.hpp` | [`result`, `result_status`, `status`, `command_tag`, `has_rows_affected`, `rows_affected`](Result.md#non-query-results), [`expect_rows`, `expect_columns`, `expect_rows_affected`](Result.md#explicit-result-assertions) |
| `result.hpp` | [`size`, `empty`, `columns`, `name`, `index`, `get`, `is_null`](Result.md#basics), [`parameters`, `parameter_type`](Result.md#prepared-statement-parameters), [`type`, `type_modifier`, `table`, `table_column`](Result.md#column-metadata), [`underlying_raw_ptr`](Result.md#temporary-results-and-borrowing) |
| `result.hpp` | [`as`, `optional`](Result.md#expected-rows-and-columns), [`iter`](Result.md#typed-iteration), [`begin`, `end`, `cbegin`, `cend`, `rbegin`, `rend`, `crbegin`, `crend`](Result.md#row-and-field-iterators), [`as_container`, `vector`, `map`](Result.md#container-conversions) |
| `row.hpp`, `field.hpp` | [`row`, `at`, `operator[]`, `slice`](Result.md#field-access), [`field`, `view`, `get`, `is_null`](Result.md#fields), [`as`, `optional`, `pair`, `tuple`](Result.md#row-data-conversion) |
| `null.hpp` | [`null`, `null_t`](Parameter-Type-Conversion.md#null), [NULL comparisons](Result.md#fields) |
| `oid.hpp` | [`oid`, `builtin_type_name`, `builtin_array_type`, `builtin_element_type`](Result.md#postgresql-type-oids) |
| `binary.hpp` | [`binary`, `binary_view`, `to_binary`, `to_binary_view`](Binary-Data.md) |
| `parameter_traits.hpp` | [`binary_parameter`](Binary-Data.md#binary-wire-format) |
| `chrono.hpp` | [Calendar, time point, time of day and duration conversions](Chrono.md) |
| `bind.hpp` | [`bind<T>` and `to_taopq`](Parameter-Type-Conversion.md#binding-a-third-party-type), [`from_taopq`](Result-Type-Conversion.md#from_taopq) |
| `parameter_traits.hpp` | [`parameter_traits`, `parameter_type_direct`, `columns`, `type`, `value`, `format`, `length`](Parameter-Type-Conversion.md#taopqparameter_traits-t-), [`element` and `copy_to`](Parameter-Type-Conversion.md#array-and-copy-serialization), [custom arguments](Parameter-Type-Conversion.md#to_taopq) |
| `result_traits.hpp` | [`result_traits`, `from`, `null`, `result_traits_size`](Result-Type-Conversion.md#taopqresult_traits-t-), [`result_type`, `result_type_direct`, `result_type_composite`](Result-Type-Conversion.md#checking-conversion-support), [`self_contained_result_type`, `result_traits_self_contained`](Result-Type-Conversion.md#self-contained-and-borrowed-results) |
| `is_aggregate.hpp`, `parameter_traits_aggregate.hpp`, `result_traits_aggregate.hpp` | [`is_aggregate`, `is_aggregate_parameter`, `is_aggregate_result`](Aggregate-Support.md#registration) |
| `is_array.hpp`, `parameter_traits_array.hpp`, `result_traits_array.hpp` | [`is_array`, `is_array_parameter`, `as_array`, `array_parameter`](Parameter-Type-Conversion.md#array-parameter-types), [`is_array_result`, `array_delimiter`](Result-Type-Conversion.md#array-delimiters) |
| `parameter_traits_optional.hpp`, `result_traits_optional.hpp` | [Nullable parameters](Parameter-Type-Conversion.md#stdoptional-t-), [optional result requirements](Result-Type-Conversion.md#optional-result-requirements) |
| `parameter_traits_pair.hpp`, `parameter_traits_tuple.hpp`, `result_traits_pair.hpp`, `result_traits_tuple.hpp` | [Composite parameter metadata](Parameter-Type-Conversion.md#composite-parameter-metadata), [pair](Result-Type-Conversion.md#stdpair-t-u-) and [tuple](Result-Type-Conversion.md#stdtuple-ts-) results |

## COPY and large objects

| Header | Public names and operations |
|---|---|
| `table_reader.hpp`, `table_writer.hpp` | [`table_reader`, `table_writer`](Bulk-Transfer.md#synopsis), [`get_row`, `get_raw_data`, `parse_row`, `has_row`, `row`, `fields`](Bulk-Transfer.md#accessing-copy-fields-directly), [`cancel`](Bulk-Transfer.md#finishing-a-transfer), [`insert`, `insert_raw`, `commit`, `abort`](Bulk-Transfer.md#writing-rows) |
| `table_row.hpp`, `table_field.hpp` | [`table_row`, `table_field`, slicing and bounds](Bulk-Transfer.md#row-access-and-bounds), [nullable field access](Bulk-Transfer.md#sql-null-and-field-text) |
| `nonblocking_copy.hpp`, `copy_read_status.hpp` | [`start`, `nonblocking_table_reader`, `copy_read_status`, `try_get_row`, `try_get_raw_data`, `try_drain`, `nonblocking_table_writer`, `try_commit`, `try_abort`](Nonblocking-COPY.md#operations) |
| `large_object.hpp` | [`large_object`, `create`, `remove`, `import_file`, `export_file`, `is_open`, `close`, `write`, `read`, `resize`, `seek`, `tell`](Large-Object.md#synopsis) |

## Messages, diagnostics and versions

| Header | Public names and operations |
|---|---|
| `notice.hpp` | [`notice`, `notice_handler`, `set_notice_handler`, `reset_notice_handler`, `take_notice_exception`](Notifications.md#server-notices-and-warnings) |
| `notification.hpp` | [`notification`, `channel`, `payload`, `listen`, `unlisten`, `notify`](Notifications.md#notification-framework), [`notification_handler`, `set_notification_handler`, `reset_notification_handler`](Notifications.md#handling-messages), [`dispatch_notifications`, `read_and_dispatch_notifications`, `take_notification_exception`](Notifications.md#asynchronous-notifications) |
| `log.hpp` | [`log`, `log_handler`, `set_log_handler`, `reset_log_handler`](Logging.md), [cleanup events](Logging.md#failure-and-cleanup-events) |
| `error_verbosity.hpp`, `error_context_visibility.hpp` | [`error_message`](Session.md#error-messages), [`error_verbosity`, `set_error_verbosity`, `reset_error_verbosity`, `error_context_visibility`, `set_error_context_visibility`, `reset_error_context_visibility`](Session.md#error-verbosity-and-context) |
| `exception.hpp` | [`error`, `network_error`, `timeout_reached`, `pool_exhausted`, `connection_error`, `connection_exception`](Error-Handling.md#choosing-an-exception-handler), [`error::location()`](Error-Handling.md#c-source-locations), [`commit_rolled_back`, `transaction_outcome_unknown`](Error-Handling.md#transaction-outcomes) |
| `exception.hpp` | [`result_error`, `conversion_error`](Error-Handling.md#result-errors), [`conversion_error::diagnostics`](Result-Type-Conversion.md#diagnostic-fields), [`sql_error`, `sql_error::sqlstate`](Error-Handling.md#sql-errors), [`sql_error::diagnostics`](Error-Handling.md#structured-diagnostics), [all SQLSTATE classes and exception names](SQLSTATE.md) |
| `conversion_diagnostics.hpp` | [`conversion_diagnostics` and its fields](Result-Type-Conversion.md#diagnostic-fields) |
| `sql_diagnostics.hpp` | [`sql_diagnostics` and its fields](Error-Handling.md#structured-diagnostics) |
| `version.hpp` | [`TAO_PQ_VERSION`, `TAO_PQ_VERSION_MAJOR`, `TAO_PQ_VERSION_MINOR`, `TAO_PQ_VERSION_PATCH`](Headers.md#version-macros) |

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
