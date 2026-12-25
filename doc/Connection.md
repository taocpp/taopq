# Connection

All communication with a database server is handled through a connection, represented by the `tao::pq::connection` type in taoPQ.
A connection object manages [transactions](Transaction.md), handles [error reporting](Error-Handling.md), and provides access to the PostgreSQL session’s prepared statements.

## Synopsis

```c++
namespace tao::pq
{
   class prepared;

   namespace poll
   {
      enum class status
      {
         timeout,
         readable,
         writable,
         again
      };

      using callback = status( const int socket,
                               const bool wait_for_write,
                               const int timeout_ms );
   }

   enum class isolation_level
   {
      default_isolation_level,
      serializable,
      repeatable_read,
      read_committed,
      read_uncommitted
   };

   enum class access_mode
   {
      default_access_mode,
      read_write,
      read_only
   };

   enum class error_verbosity : std::uint8_t
   {
      terse = PQERRORS_TERSE,
      default_verbosity = PQERRORS_DEFAULT,
      verbose = PQERRORS_VERBOSE,
      sqlstate = PQERRORS_SQLSTATE
   };

   enum class error_context_visibility : std::uint8_t
   {
      never = PQSHOW_CONTEXT_NEVER,
      errors = PQSHOW_CONTEXT_ERRORS,
      always = PQSHOW_CONTEXT_ALWAYS
   };

   struct notice
   {
      std::string message;
      std::optional< std::string > sqlstate;
      sql_diagnostics diagnostics;
   };

   class notification final
   {
   public:
      auto channel() const noexcept -> const char*;
      auto payload() const noexcept -> const char*;

      auto underlying_raw_ptr() noexcept -> PGnotify*;
      auto underlying_raw_ptr() const noexcept -> const PGnotify*;
   };

   struct log;
   class pipeline;
   class transaction;

   class connection_parameters final
   {
   public:
      class entry final
      {
      public:
         template< text_type K, text_type V >
         entry( K&& keyword, V&& value );
      };

      connection_parameters() = default;
      connection_parameters( std::initializer_list< entry > entries );

      template< text_type K, text_type V >
      void add( K&& keyword, V&& value );

      bool empty() const noexcept;
      auto size() const noexcept -> std::size_t;
   };

   struct socket_interest
   {
      int socket;
      bool read;
      bool write;
   };

   class cancel_attempt final
   {
   public:
      cancel_attempt( const cancel_attempt& ) = delete;
      cancel_attempt( cancel_attempt&& ) noexcept;
      auto operator=( const cancel_attempt& ) -> cancel_attempt& = delete;
      auto operator=( cancel_attempt&& ) noexcept -> cancel_attempt&;

      auto interest() const -> socket_interest;
      auto poll() -> bool;
   };

   class cancel_handle final
   {
   public:
      cancel_handle( const cancel_handle& ) = delete;
      cancel_handle( cancel_handle&& ) noexcept;
      auto operator=( const cancel_handle& ) -> cancel_handle& = delete;
      auto operator=( cancel_handle&& ) noexcept -> cancel_handle&;
      ~cancel_handle();

      void cancel();
      auto cancel_start() -> cancel_attempt;
   };

   class connection;

   class connection_attempt final
   {
   public:
      connection_attempt( const connection_attempt& ) = delete;
      connection_attempt( connection_attempt&& ) noexcept;
      auto operator=( const connection_attempt& ) -> connection_attempt& = delete;
      auto operator=( connection_attempt&& ) noexcept -> connection_attempt&;

      auto interest() const -> socket_interest;
      auto poll() -> std::shared_ptr< connection >;
   };

   class connection final
      : public std::enable_shared_from_this< connection >
   {
   public:
      // create a new connection
      template< text_type T >
      static auto create( T&& connection_info )
         -> std::shared_ptr< connection >;
      static auto create( const connection_parameters& parameters )
         -> std::shared_ptr< connection >;
      static auto create( std::initializer_list< connection_parameters::entry > entries )
         -> std::shared_ptr< connection >;

      template< text_type T >
      static auto create( T&& connection_info, std::chrono::steady_clock::time_point deadline )
         -> std::shared_ptr< connection >;
      static auto create( const connection_parameters& parameters, std::chrono::steady_clock::time_point deadline )
         -> std::shared_ptr< connection >;
      static auto create( std::initializer_list< connection_parameters::entry > entries, std::chrono::steady_clock::time_point deadline )
         -> std::shared_ptr< connection >;

      template< text_type T >
      static auto connect_start( T&& connection_info )
         -> connection_attempt;
      static auto connect_start( const connection_parameters& parameters )
         -> connection_attempt;
      static auto connect_start( std::initializer_list< connection_parameters::entry > entries )
         -> connection_attempt;

      auto created_at() const noexcept -> std::chrono::steady_clock::time_point;
      void close();
      void discard_on_return() noexcept;

      // non-copyable, non-movable
      connection( const connection& ) = delete;
      connection( connection&& ) = delete;
      void operator=( const connection& ) = delete;
      void operator=( connection&& ) = delete;

      ~connection() = default;

      // connection and query status
      auto status() const noexcept -> tao::pq::connection_status;
      auto transaction_status() const noexcept -> tao::pq::transaction_status;
      auto pipeline_status() const noexcept -> tao::pq::pipeline_status;
      bool is_open() const noexcept;
      bool is_idle() const noexcept;
      bool is_busy() const;

      // connection and server metadata
      auto backend_pid() const noexcept -> int;
      auto server_version() const noexcept -> int;
      auto protocol_version() const noexcept -> int;
      auto ssl_in_use() const noexcept -> bool;
      template< text_type T >
      auto ssl_attribute( T&& name ) const -> std::optional< std::string >;
      auto ssl_attribute_names() const -> std::vector< std::string >;

      auto database() const -> std::string;
      auto user() const -> std::string;
      auto host() const -> std::string;
      auto host_address() const -> std::string;
      auto port() const -> std::string;

      template< text_type T >
      auto parameter_status( T&& name ) const -> std::optional< std::string >;

      // create transactions
      auto direct()
         -> std::shared_ptr< pq::transaction >;

      auto transaction()
         -> std::shared_ptr< pq::transaction >;

      auto transaction( const access_mode am,
                        const isolation_level il = isolation_level::default_isolation_level )
         -> std::shared_ptr< pq::transaction >;

      auto transaction( const isolation_level il,
                        const access_mode am = access_mode::default_access_mode )
         -> std::shared_ptr< pq::transaction >;

      auto transaction_start() -> transaction_attempt;
      auto transaction_start( access_mode am, isolation_level il = isolation_level::default_isolation_level )
         -> transaction_attempt;
      auto transaction_start( isolation_level il, access_mode am = access_mode::default_access_mode )
         -> transaction_attempt;

      template< typename F >
      auto retry_transaction( F&& f, transaction_retry_options options = {} );

      auto pipeline() -> std::shared_ptr< pq::pipeline >;
      void enter_pipeline_mode();
      void exit_pipeline_mode();
      void send_flush_request();
      void pipeline_sync();
      auto try_flush() -> bool;

      [[nodiscard]] auto make_cancel_handle() -> cancel_handle;

      // timeout handling
      auto timeout() const noexcept
         -> std::optional< std::chrono::milliseconds >;

      void set_timeout( const std::chrono::milliseconds timeout ) noexcept;
      void reset_timeout() noexcept;

      auto deadline() const noexcept
         -> std::optional< std::chrono::steady_clock::time_point >;
      void set_deadline( std::chrono::steady_clock::time_point deadline ) noexcept;
      void reset_deadline() noexcept;

      template< text_type T, text_type... Ts >
      [[nodiscard]] auto quote_identifier( T&& first, Ts&&... rest ) const -> std::string;

      // prepared statements
      template< text_type N, text_type T >
      auto prepare( N&& name, T&& statement ) -> prepared;

      template< text_type T >
      [[nodiscard]] auto describe( T&& name ) -> result;

      [[nodiscard]] auto describe( const prepared& id ) -> result;

      template< text_type T >
      void deallocate( T&& name );

      void deallocate( const prepared& id );

      template< text_type N, text_type T >
      [[nodiscard]] auto prepare_start( N&& name, T&& statement ) -> prepare_attempt;

      template< text_type T >
      [[nodiscard]] auto describe_start( T&& name ) -> describe_attempt;

      [[nodiscard]] auto describe_start( const prepared& id ) -> describe_attempt;

      template< text_type T >
      [[nodiscard]] auto deallocate_start( T&& name ) -> deallocate_attempt;

      [[nodiscard]] auto deallocate_start( const prepared& id ) -> deallocate_attempt;

      // direct statement execution
      template< statement_type S, typename... As >
         requires internal::statement_parameters< As... >
      auto execute( S&& statement, As&&... as ) -> result;

      // listen/notify support
      template< text_type C >
      void listen( C&& channel );

      template< text_type C >
      void unlisten( C&& channel );

      template< text_type C >
      void notify( C&& channel );

      template< text_type C, text_type P >
      void notify( C&& channel, P&& payload );

      auto notice_handler() const noexcept
         -> std::shared_ptr< const std::function< void( const notice& ) > >;
      void set_notice_handler( std::function< void( const notice& ) > handler );
      void reset_notice_handler() noexcept;
      auto take_notice_exception() noexcept -> std::exception_ptr;

      auto notification_handler() const noexcept
         -> std::shared_ptr< const std::function< void( const notification& ) > >;

      void set_notification_handler( std::function< void( const notification& ) > handler );
      void reset_notification_handler() noexcept;

      template< text_type C >
      auto notification_handler( C&& channel ) const noexcept
         -> std::shared_ptr< const std::function< void( const char* ) > >;

      template< text_type C >
      void set_notification_handler( C&& channel, std::function< void( const char* ) > handler );

      template< text_type C >
      void reset_notification_handler( C&& channel ) noexcept;

      auto take_notification_exception() noexcept -> std::exception_ptr;
      void dispatch_notifications();
      void read_and_dispatch_notifications();

      // customizable poll()-callback
      auto poll_callback() const noexcept
         -> const std::function< tao::pq::poll::callback >&;

      void set_poll_callback( std::function< tao::pq::poll::callback > poll_cb );
      void reset_poll_callback();

      auto log_handler() const noexcept -> std::shared_ptr< const tao::pq::log >;
      void set_log_handler( std::shared_ptr< const tao::pq::log > log ) noexcept;
      void reset_log_handler() noexcept;

      template< text_type P, text_type U, text_type A = const char* >
      auto password( P&& passwd, U&& user, A&& algorithm = "scram-sha-256" ) -> std::string;

      // access underlying connection pointer from libpq
      auto underlying_raw_ptr() noexcept -> PGconn*;
      auto underlying_raw_ptr() const noexcept -> const PGconn*;

      // access the socket used by libpq
      auto socket() const -> int;

      // error message
      auto error_message() const -> std::string;
      auto error_verbosity() const noexcept -> pq::error_verbosity;
      void set_error_verbosity( pq::error_verbosity value );
      void reset_error_verbosity() noexcept;
      auto error_context_visibility() const noexcept -> pq::error_context_visibility;
      void set_error_context_visibility( pq::error_context_visibility value );
      void reset_error_context_visibility() noexcept;
   };
}
```

Both arguments to `prepare()` and the password, user and algorithm arguments to `password()` follow the
[text argument rules](Statement.md#text-arguments). Each argument can use a different supported text type.
Omitting the algorithm selects `"scram-sha-256"`. Password argument validation errors omit the supplied values.

## Creating a Connection

Call `tao::pq::connection::create()` with a connection string, URI or [structured connection parameters](#structured-connection-parameters).

```c++
template< tao::pq::text_type T >
auto tao::pq::connection::create( T&& connection_info )
    -> std::shared_ptr< tao::pq::connection >;
```

The string overload passes the [connection string➚](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-CONNSTRING) to libpq.
The connection string contains parameters and options, such as the server address or database name.
An empty string uses libpq defaults. Connection strings and URIs follow the [text argument rules](Statement.md#text-arguments).
Both `create()` and `connect_start()` borrow strings, arrays and pointers only for the call. Keep that storage alive and unchanged until the call returns.
A `std::string_view` supplies exactly its specified range. taoPQ copies it for NUL termination.
Invalid text, including an embedded NUL in a literal, throws `std::invalid_argument` before connecting. The validation message omits the connection string.
A raw pointer supplies only the prefix up to the first NUL. Pass the original array to preserve its bound.

Connection parameters that are not specified in the connection string can also be set via [environment variables➚](https://www.postgresql.org/docs/current/libpq-envars.html).

taoPQ requires [UTF-8](Requirements.md#text-encoding) for both the database (`server_encoding`) and the connection (`client_encoding`).
After libpq connects, taoPQ checks the reported settings without issuing SQL or changing the configuration.
If either setting is missing or differs from `UTF8`, taoPQ closes the connection and throws `tao::pq::connection_error` identifying the setting.

If your client defaults to another encoding, override it in the connection string.

```c++
const auto connection = tao::pq::connection::create( "dbname=example client_encoding=UTF8" );
```

This setting cannot change the database encoding. Keep the client encoding at `UTF8` for the lifetime of the connection.

To configure polling on an open connection, call [`set_poll_callback()`](#customizable-poll-callback).

The method returns a `std::shared_ptr<tao::pq::connection>` or, in case of an error, throws an exception.
When the last reference to a connection is deleted, i.e. the last shared pointer referencing it is deleted or reset, the connection is closed via its destructor which takes care of freeing underlying resources.
The shared pointer may also be stored internally by other taoPQ objects, e.g. a transaction.
This ensures that the connection is kept alive as long as dependent objects exist, as described below.

### Structured connection parameters

Pass one pair per connection option. Supply the original values, including any spaces, quotes or backslashes. libpq receives each value separately through [`PQconnectdbParams()` or `PQconnectStartParams()`](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-PQCONNECTDBPARAMS).

```c++
const auto connection = tao::pq::connection::create( {
   { "host", host },
   { "port", "5432" },
   { "dbname", database },
   { "user", user },
   { "password", password }
} );
```

For conditional settings or reuse, build a `tao::pq::connection_parameters` object. Include `<tao/pq/connection_parameters.hpp>` or `<tao/pq.hpp>`.

```c++
tao::pq::connection_parameters params = {
   { "dbname", database },
   { "application_name", "report worker" }
};
if( require_ssl ) {
   params.add( "sslmode", "require" );
}
const auto connection = tao::pq::connection::create( params );
```

* Keywords and values follow the [text argument rules](Statement.md#text-arguments). Use text even for numbers. Each entry copies both arguments, including rvalue strings. A view contributes exactly its supplied range.
* An empty keyword or invalid text throws `std::invalid_argument`. Validation messages omit the supplied text. If `add()` throws, all previous entries remain unchanged.
* `add()` appends a pair. `size()` counts every pair, including duplicates and empty values. `empty()` tests whether there are any pairs.
* libpq processes pairs in order and ignores empty values. The last nonempty value for a keyword wins. An empty value cannot clear an earlier setting or suppress a default. Both `create( {} )` and `create( "" )` use libpq defaults, including applicable environment variables.
* `dbname` is always a literal database name, even if it contains `=` or starts with `postgresql://`. To supply a URI or connection string, pass it directly to the string overload.
* libpq checks option names and settings when opening a connection. A rejected option raises `tao::pq::connection_error`. Diagnostics from libpq may include configuration details.

Configurations can be copied and moved. Copies are independent. If copy assignment fails, the destination keeps its original settings.
`connection::create()` borrows the configuration for the call. After it returns, you may change or destroy the configuration.
A [connection pool](Connection-Pool.md#creating-connection-pools) stores its own copy. Both configurations and pools can retain credentials in ordinary strings with no guarantee of secure erasure.

The factory functions are now overloaded. Code taking the address of `create` needs a target function pointer type or a lambda selecting the desired overload.

### Connection establishment with a deadline

Pass a `std::chrono::steady_clock::time_point` as the second argument to any `create()` overload.
The call borrows the connection settings and copies the deadline. The returned connection retains that [absolute deadline](#timeouts).

```c++
using namespace std::chrono_literals;

const auto deadline = std::chrono::steady_clock::now() + 5s;
const auto c = tao::pq::connection::create( connection_info, deadline );
c->execute( "SELECT 42" );
```

For a limit on establishment alone, call `c->reset_deadline()` after creation.
An already expired deadline throws `tao::pq::timeout_reached` before the factory validates the connection string or starts connecting. Expiry during establishment releases the unfinished connection and throws the same exception.
Connection and encoding errors still raise `tao::pq::connection_error`.

This synchronous overload drives [nonblocking establishment](#nonblocking-connection-establishment) internally.
One budget covers every host, address and socket wait. libpq ignores `connect_timeout` on this path. Calling `create()` without a deadline keeps libpq's usual synchronous behaviour.
Checks are cooperative. DNS resolution and other blocking work in libpq can delay the return beyond the deadline. Consider supplying `hostaddr` alongside `host` to avoid a DNS lookup.
For pooled connections use [checkout with a deadline](Connection-Pool.md#checkout-with-a-deadline).

### Nonblocking connection establishment

Use `connection::connect_start()` to drive connection setup from an event loop.
It accepts the same connection strings, URIs and structured parameters as `create()`, including the same NUL checks and literal treatment of a structured `dbname`.
It borrows the inputs only for the call. You can change or destroy them as soon as it returns.

The returned `tao::pq::connection_attempt` owns the unfinished connection.
[Call `poll()` immediately](#polling-an-attempt). The first call returns `nullptr` and requests a writable socket.
After each incomplete poll, read `interest()` again. The descriptor can change and the direction can switch between writing and reading.
Follow the [readiness and rearming rules](#readiness-and-event-triggering) even when the descriptor stays the same.
The descriptor is borrowed. Never close it yourself or keep it registered after a polling step or abandonment.

This example uses libpq's `PQsocketPoll()` to wait with a single five-second deadline.
In an event loop, replace that blocking wait with your readiness and timer callbacks.

```c++
auto open_connection( const std::string& info ) -> std::shared_ptr< tao::pq::connection >
{
   const auto deadline = PQgetCurrentTimeUSec() + 5'000'000;
   auto attempt = tao::pq::connection::connect_start( info );
   while( true ) {
      if( auto connection = attempt.poll() ) {
         return connection;
      }
      const auto [ socket, read, write ] = attempt.interest();
      const auto ready = PQsocketPoll( socket, read, write, deadline );
      if( ready < 0 ) {
         throw std::runtime_error( "socket wait failed" );
      }
      if( ready == 0 || PQgetCurrentTimeUSec() >= deadline ) {
         throw std::runtime_error( "connection timed out" );
      }
   }
}
```

On success, `poll()` returns a fully initialized connection after the same UTF-8 checks as `create()`.
Connection failures throw `tao::pq::connection_error` either immediately from `connect_start()` or later from `poll()`.
If libpq has no valid socket, `interest()` throws `tao::pq::connection_error`.

* A successful or throwing `poll()` consumes the attempt. An exception during initialization releases the native connection.
* Moving an attempt transfers ownership. Destroying it or assigning another attempt over it abandons any pending connection.
* Calling `interest()` or `poll()` on a consumed or moved-from attempt throws `std::logic_error`. Serialize access to each attempt.

[libpq's asynchronous connection functions➚](https://www.postgresql.org/docs/current/libpq-connect.html#LIBPQ-PQCONNECTSTART) ignore `connect_timeout`. Manage the deadline yourself.
DNS lookups can still block. Supply `hostaddr` to avoid resolving a server name and retain `host` when needed for authentication or certificate verification.
A deadline cannot interrupt blocking work inside libpq. For a pooled connection, use [nonblocking checkout](Connection-Pool.md#nonblocking-checkout) and call `poll()` before the first wait.

### Connection age

```c++
auto tao::pq::connection::created_at() const noexcept -> std::chrono::steady_clock::time_point;
```

Both `create()` and `connect_start()` record this timestamp before asking libpq to open the connection.
Its age includes connection establishment and all time spent idle or borrowed. Returning it to a pool leaves the timestamp unchanged.
Use `std::chrono::steady_clock::now() - conn->created_at()` to measure elapsed time.
See [custom pool validation](Connection-Pool.md#custom-validation) for a connection lifetime example.

### Closing a connection

```c++
void tao::pq::connection::close();
```

Call `close()` to abandon the session immediately. It releases the native connection without draining responses, waiting for rollback or dispatching a cancellation request.
The operation affects every shared owner. Repeated calls have no further effect.
Remove event registrations first. The borrowed socket and native connection pointer become invalid. Results already returned remain usable.

Outstanding transactions, pipelines and COPY transfers can be destroyed safely. They cannot continue on the closed connection.
A pool discards the connection when the last owner releases it. To keep using the current checkout but prevent its reuse, use [`discard_on_return()`](#discard-on-return).
Calling `close()` from a prohibited [callback](#callback-reentrancy) throws `std::logic_error` and leaves the connection unchanged.
An autocommit statement may already have taken effect. See [Recovery](Error-Handling.md#recovery) before deciding whether to repeat it.

### Discard on return

```c++
void tao::pq::connection::discard_on_return() noexcept;
```

Call this method on a borrowed connection to [prevent its reuse](Connection-Pool.md#discard-on-return).
The connection stays usable until its last shared owner releases it.
The mark applies to all shared owners, cannot be undone and is safe to set repeatedly.
For a connection opened directly with `connection::create()`, the call has no effect on its lifetime.

## Creating Transactions

You can create [transactions](Transaction.md) by calling either the `direct()`-method or the `transaction()`-method.
Both methods register the newly created transaction as the active transaction of a connection.
A connection can only have one active transaction at any given time.
Further details on how to use transactions are discussed in the [Transaction](Transaction.md) chapter.

### Creating a "Direct" Transaction

The `direct()`-method creates an auto-commit transaction proxy, i.e. all statements executed on this transaction are immediately committed to the database.

```c++
auto tao::pq::connection::direct()
    -> std::shared_ptr< tao::pq::transaction >;
```

:point_up: This is not a real transaction from the database's point of view, therefore calling the `commit()`- or `rollback()`-method on the transaction has no immediate effect on the database.
However, calling either the `commit()`- or `rollback()`-method will end the transaction's logical lifetime and it will unregister itself from the connection.

### Creating a Database Transaction

For [nonblocking transaction control](Transaction.md#nonblocking-transaction-control), use `transaction_start()` with the same options.

The `transaction()`-method begins a real [database transaction➚](https://www.postgresql.org/docs/current/tutorial-transactions.html).

```c++
auto tao::pq::connection::transaction()
    -> std::shared_ptr< tao::pq::transaction >;

auto tao::pq::connection::transaction( const tao::pq::isolation_level il,
                                       const tao::pq::access_mode am = tao::pq::access_mode::default_access_mode )
    -> std::shared_ptr< tao::pq::transaction >;

auto tao::pq::connection::transaction( const tao::pq::access_mode am,
                                       const tao::pq::isolation_level il = tao::pq::isolation_level::default_isolation_level )
    -> std::shared_ptr< tao::pq::transaction >;
```

You may specify two optional parameters, the [isolation level➚](https://www.postgresql.org/docs/current/transaction-iso.html) and the [access mode➚](https://www.postgresql.org/docs/current/sql-set-transaction.html).

When `tao::pq::isolation_level::default_isolation_level` or `tao::pq::access_mode::default_access_mode` are used the transaction inherits its isolation level or access mode from the session, as described in the [PostgreSQL documentation➚](https://www.postgresql.org/docs/current/sql-set-transaction.html).
On an idle connection, `transaction()` and `transaction_start()` reject an unknown isolation level or access mode with `std::invalid_argument` before sending `START TRANSACTION`.
The connection remains usable.

Use [`retry_transaction()`](Transaction.md#retrying-transactions) to run a callable in a new transaction and retry serialization failures or deadlocks on this same connection.
An optional [retry deadline](Transaction.md#one-deadline-across-attempts) can temporarily shorten the connection deadline for all attempts, including rollback and backoff.

## Executing Statements

You can [execute statements](Statement.md) on a connection object directly, which is equivalent to creating a temporary direct transaction (as if calling the `direct()`-method) and executing the statement on that [transaction](Transaction.md).

## Quoting Identifiers

Use `quote_identifier()` for a table, column or other SQL name that is only known at runtime.
Pass each part of a qualified name separately. Continue to bind [values as parameters](Statement.md#positional-parameters).

```c++
const auto table = connection->quote_identifier( schema_name, table_name );
const auto column = connection->quote_identifier( column_name );
const auto result = connection->execute(
   std::format( "SELECT {} FROM {} WHERE id = $1", column, table ), id );
```

Each argument is one original name. taoPQ preserves case, doubles embedded double quotes, surrounds each name with double quotes and joins the parts with dots.

| Call | SQL text returned |
|---|---|
| `quote_identifier( "select" )` | `"select"` |
| `quote_identifier( "public", "My Table" )` | `"public"."My Table"` |
| `quote_identifier( "public.My Table" )` | `"public.My Table"` |
| `quote_identifier( R"(Some "Name")" )` | `"Some ""Name"""` |
| `quote_identifier( "t", "*" )` | `"t"."*"` |

For a wildcard, write `std::format( "{}.*", connection->quote_identifier( alias ) )`.
If callers may access only certain objects, check the names against the permitted set before quoting.

Supply at least one [text argument](Statement.md#text-arguments). Each component must contain **1 to 63 UTF-8 bytes** before quoting.
The limit matches PostgreSQL's [default identifier limit](https://www.postgresql.org/docs/current/sql-syntax-lexical.html#SQL-SYNTAX-IDENTIFIERS). On custom builds, stay within both this limit and the server's `max_identifier_length`.
taoPQ checks all text arguments and lengths before quoting. Invalid arguments, including embedded NULs in string views, throw `std::invalid_argument` without including the supplied names in the message.

The method borrows each input until it returns, including rvalue strings. The returned `std::string` owns its contents and survives the connection.
Quoting uses libpq locally, requires no transaction and sends no SQL. A closed connection raises `tao::pq::connection_error`, and a failure of `PQescapeIdentifier()` raises `tao::pq::error`.
If quoting fails, taoPQ releases all intermediate buffers and leaves the inputs unchanged.

## Prepared Statements

Prepared statements only last for the duration of a connection, and are bound to a connection, i.e. the set of prepared statements is independent for each connection.

You can [prepare➚](https://www.postgresql.org/docs/current/sql-prepare.html) a statement by calling the `prepare()`-method.

```c++
template< tao::pq::text_type N, tao::pq::text_type T >
auto tao::pq::connection::prepare( N&& name, T&& statement ) -> tao::pq::prepared;
```

Pass the name and SQL text. On success, `prepare()` returns an owning [prepared statement identifier](Statement.md#prepared-statements).
Both `prepare()` and `prepare_start()` borrow SQL for the call, copying a [string view](Statement.md#string-views) for NUL termination.
Both copy the name even when passed an rvalue `std::string`. This keeps the SQL valid if it uses the same string or a pointer into it.
The [standalone identifier constructor](Statement.md#prepared-statements) can still move from an rvalue string.
You may ignore the return value and later use `tao::pq::prepared( "name" )` or `"name"_prepared` with `using namespace tao::pq::literals;`.
Prepare, describe and deallocate statements before entering pipeline mode or after leaving it.
In pipeline mode, calling any of these methods throws `std::logic_error` without sending a command or reading queued results.
taoPQ limits the name to classic C-style identifiers, i.e. a non-empty sequence of digits, underscores, and lowercase and uppercase Latin letters.
A valid identifier must begin with a non-digit character.
Identifiers are case-sensitive (lowercase and uppercase letters are distinct).
The `prepared` constructor, `prepare()`, `describe()` and `deallocate()` validate names before sending any command.
For example, `deallocate( "lookup\0suffix" )` throws `std::invalid_argument` and leaves `lookup` available.
As with other [text arguments](Statement.md#text-arguments), a raw pointer supplies only the text up to its first NUL.

Use `deallocate()` to release a prepared statement before the session ends.

```c++
template< tao::pq::text_type T >
void tao::pq::connection::deallocate( T&& name );

void tao::pq::connection::deallocate( const tao::pq::prepared& id );
```

For a `std::string_view`, `prepare()`, `describe()` and `deallocate()` use exactly the supplied range.
For example, `deallocate( std::string_view( "lookup_suffix", 6 ) )` closes `lookup`.
An embedded NUL within the range is invalid. Types that only convert implicitly to a view must supply the view explicitly.

`describe()` and `deallocate()` now borrow a `prepared` identifier for the call. Keep it alive and unchanged, including during logging callbacks.
When given text instead, both functions validate and copy the name. Neither overload consumes its argument, even when passed an rvalue.
Passing a moved-from identifier with an empty name throws `std::invalid_argument`.
As with `prepare()`, copying a text name can throw an allocation exception before the pipeline mode check.

Both overloads send a PostgreSQL [Close message➚](https://www.postgresql.org/docs/current/protocol-flow.html#PROTOCOL-FLOW-EXT-QUERY) using `PQsendClosePrepared` and wait for completion.
Closing a valid name that is already absent succeeds, even inside a transaction.
You can safely repeat the call as long as the name has not been reused. If it has, the same identifier closes the newly prepared statement.
Executing a missing statement still throws `tao::pq::invalid_sql_statement_name` (SQLSTATE `26000`).

**Migration** — Code that relies on an error for a missing name can explicitly execute SQL [`DEALLOCATE`➚](https://www.postgresql.org/docs/current/sql-deallocate.html).
Logging handlers now receive `send_close_prepared` instead of `send_query` for `deallocate()`.

### Describing Prepared Statements

Call `describe()` on the connection that owns the statement to inspect its input types and output columns without executing it.
Pass a prepared identifier or the exact statement name. As with [`deallocate()`](#prepared-statements), taoPQ borrows an identifier and copies a text name.

```c++
const auto id = connection->prepare( "lookup", "SELECT $1::integer AS id, $2::text AS label" );
const auto description = connection->describe( id );

assert( description.parameters() == 2 );
assert( description.parameter_type( 0 ) == tao::pq::oid::int4 );  // $1
assert( description.parameter_type( 1 ) == tao::pq::oid::text );  // $2
assert( description.columns() == 2 );
assert( description.name( 1 ) == "label" );
assert( description.type( 1 ) == tao::pq::oid::text );
```

The returned [result](Result.md#prepared-statement-parameters) owns a snapshot of the description. It has no rows, even for a query that would return data.
An `INSERT`, `UPDATE` or `DELETE` without `RETURNING` has zero output columns.
After deallocation, reuse of the name, pool return or connection destruction, the snapshot remains valid.

Each call sends one [Describe request](https://www.postgresql.org/docs/17/libpq-async.html) using `PQsendDescribePrepared` and waits for its response with the usual [timeout](#timeouts) and polling callback.
taoPQ does not cache descriptions or issue implicit requests during preparation or execution.
Finish any pending command before calling `describe()`. A missing statement raises `tao::pq::invalid_sql_statement_name` (SQLSTATE `26000`).
As with other server errors, this can leave an explicit transaction in need of rollback.

### Nonblocking Prepared Statement Management

For an [event loop](#event-loop), start an operation on the connection and drive the returned move-only attempt.
The arguments follow the same text and identifier rules as the synchronous methods above.
Each attempt follows the [common polling protocol](#polling-an-attempt) and [readiness rules](#readiness-and-event-triggering). Include `<tao/pq.hpp>` for all three types.

| Start on the connection | Attempt | Return type of `poll()` |
| --- | --- | --- |
| `prepare_start(name, sql)` | `prepare_attempt` | `std::optional<tao::pq::prepared>` |
| `describe_start(name_or_id)` | `describe_attempt` | `std::optional<tao::pq::result>` |
| `deallocate_start(name_or_id)` | `deallocate_attempt` | `bool` |

Call `poll()` immediately. An empty optional or `false` means the operation is incomplete.
Use `interest()` to watch for reading and, when requested, writing. Poll again on either event.
The attempt flushes output and consumes input internally. It waits for the complete response before returning the identifier, description or `true`.

```c++
auto attempt = connection->prepare_start( "lookup", "SELECT $1::integer AS id" );
std::optional< tao::pq::prepared > id;
while( !( id = attempt.poll() ) ) {
   wait_for_socket( attempt.interest(), deadline );
}

auto inspect = connection->describe_start( *id );
std::optional< tao::pq::result > description;
while( !( description = inspect.poll() ) ) {
   wait_for_socket( inspect.interest(), deadline );
}
description->expect_columns( 1 );

// Execute on this session with tr->send( *id, 42 ) and tr->try_get_result().

auto close = connection->deallocate_start( *id );
while( !close.poll() ) {
   wait_for_socket( close.interest(), deadline );
}
```

The [runnable example](../example/event_loop/main.cpp) uses the [shared wait helper](../example/attempt.hpp), checks the description and executes the statement in a transaction.
The application supplies the deadline. The attempts never wait for socket readiness or use the connection timeout or polling callback.
Logging, notice and notification callbacks still run synchronously.

**Ownership.** The start methods copy the name, including from an rvalue or a `prepared` identifier.
`prepare_start()` now follows the [usual SQL borrowing rules](Statement.md#text-arguments). Keep borrowed SQL unchanged during callbacks, even when it shares storage with the name.
The start method submits the command before returning. You can reuse the original name and SQL buffers immediately afterwards, before the first `poll()`.
The attempt keeps the connection, pool checkout and current transaction or savepoint alive until completion.
Keep your own connection or transaction reference to execute the statement afterwards. The returned identifier owns only its name.
The returned description owns an independent metadata snapshot.

**Exclusive access.** These operations work inside transactions and savepoints. Finish pending results and exit pipeline mode first.
While an attempt is active, other protocol operations on the same connection throw `std::logic_error`. This includes transaction control, manual I/O and explicit notification processing.
You can inspect metadata, change handlers or timeouts, use an existing cancellation handle or call `close()` outside callbacks.
Recursive polling from a callback throws `std::logic_error` and leaves the outer poll in progress. Native libpq access bypasses these checks.

**Callback lifetime.** Moving an attempt transfers ownership. A running `poll()` retains the original operation even if a callback moves, overwrites or destroys the handle.
If the operation remains pending, resume it through the handle that now owns it. If no handle remains, taoPQ abandons the pending operation as `poll()` returns.

**Completion and failure.** Success and terminal exceptions consume the attempt.
Using a moved-from or consumed attempt throws `std::logic_error`.

* Invalid arguments, pipeline mode and local allocation failures before submission leave existing work untouched. A closed connection raises `connection_error`. Pending query results raise `std::logic_error`. You can still read a pending query through its original owner.
* A fully consumed server error raises the usual [SQLSTATE exception](Error-Handling.md). The connection remains usable, subject to rollback of an aborted transaction. Describing a missing statement fails and deallocating a missing statement succeeds.
* A communication failure, missing result or malformed response closes the connection.
* Outside `poll()`, destroying or overwriting an unfinished attempt abandons it immediately. Abandonment closes the connection without waiting, even if the server may have completed the command.
* If completion releases the last owner of a database transaction or savepoint, taoPQ closes the connection to avoid a blocking automatic rollback. Keep the transaction alive and [finish it explicitly](Transaction.md#nonblocking-transaction-control).

### Manually Prepared Statements

PostgreSQL tracks prepared statements for the session. taoPQ keeps no registry.
Names created with SQL [`PREPARE`➚](https://www.postgresql.org/docs/current/sql-prepare.html) can be used with the same execution, description and deallocation APIs, subject to the identifier rules above.
Use the exact server-side spelling. PostgreSQL folds unquoted SQL names to lower case.

```c++
connection->execute( "PREPARE answer(int) AS SELECT $1 + 1" );
const tao::pq::prepared answer( "answer" );
const int value = connection->execute( answer, 41 ).as< int >();
connection->deallocate( answer );
```

## Checking Status

Choose the check that answers your question. These calls use local libpq state. None sends a probe to the server or guarantees that the next command will succeed.

| Method | Meaning |
|---|---|
| `status()` | libpq's last known connection state, `connection_status::ok` or `bad` |
| `is_open()` | Equivalent to `status() == connection_status::ok` |
| `transaction_status()` | Current command or database transaction state |
| `is_idle()` | Equivalent to `transaction_status() == transaction_status::idle` |
| `pipeline_status()` | Whether pipeline mode is off, on or recovering from an error |
| `is_busy()` | Whether the next native `PQgetResult()` would block waiting for input |

[libpq's transaction states](https://www.postgresql.org/docs/17/libpq-status.html) describe the server session as observed by the client.

* `idle` means the session is outside a database transaction with no active command reported by libpq.
* `active` means a command is in progress. This includes a result ready for retrieval.
* `in_transaction` means the session is between commands in a valid database transaction.
* `error` means a database transaction has failed. Roll back the current savepoint or transaction.
* `unknown` means libpq cannot establish the state, for example after taoPQ closes the connection.

In [pipeline mode](Transaction.md#pipeline-mode), `pipeline_status::on` means the pipeline is active. After a command fails, `aborted` indicates that PostgreSQL skips subsequent commands up to the synchronization point. Consume the remaining results and sync marker to return to `on`. Exiting pipeline mode returns the status to `off`.
Both `on` and `aborted` require the same [pipeline owner](Transaction.md#pipeline-ownership) to finish the pipeline.

An idle connection can still retain single-row or chunked mode from a query outside a pipeline.
In that state, `pipeline()` and `enter_pipeline_mode()` throw `std::logic_error` before invoking the native pipeline-entry logging callbacks. [Finish a regular query](Transaction.md#opening-a-pipeline-after-streaming) on the same connection before retrying.

| Example | `is_open()` | `is_idle()` | `is_busy()` | Next step |
|---|---|---|---|---|
| Fresh connection | true | true | false | Start work |
| Query waiting for input | true | false | true | Wait for input and call `consume_input()`, or let `get_result()` wait |
| Complete result buffered, still unread | true | false | false | Retrieve the result |
| Between statements in a database transaction | true | false | false | Continue through the current transaction |
| SQL error consumed in a database transaction | true | false | false | Roll back |
| Empty pipeline just opened | true | true | false | Queue commands with `send()` |
| Connection invalidated | false | false | — | Obtain another connection |

[Checking readiness](https://www.postgresql.org/docs/17/libpq-async.html) with `is_busy()` can parse buffered data and deliver notices. It does not read the socket. It can throw under the [callback reentrancy rules](#callback-reentrancy).
A false return can also mean there is no query. Even with a result ready, taoPQ's `get_result()` may need further input to finish reading the response.

These status methods describe libpq's state. For example, `is_busy()` can parse the end of a response after [`try_get_result()`](Transaction.md#nonblocking-result-retrieval) has saved a provisional result.
At that point `transaction_status()` can report `idle` or `in_transaction` while taoPQ still holds the result. Resume retrieval before submitting another command.

An idle session can still have a [direct transaction](Transaction.md#direct-transactions) registered with taoPQ.
Use that object or finish it before starting another transaction on the connection.
The pool applies additional [reuse checks](Connection-Pool.md#reuse-checks). For failure handling, see [Recovery](Error-Handling.md#recovery).

## Thread Safety

Use one thread at a time for each connection. This includes status and metadata queries, callback configuration and access through the native pointer.
You can transfer a connection between threads after synchronizing the handoff. A copied `std::shared_ptr` extends the lifetime of the same connection. It provides no synchronization for database operations.

| Object | Access rule |
|---|---|
| Independent connections | Different threads can execute commands concurrently. |
| Transaction, savepoint, pipeline, COPY reader or writer, large object | Share the underlying connection's exclusive access requirement. |
| [Connection pool](Connection-Pool.md#thread-safety) | Concurrent checkouts and returns are supported. Each checkout still needs exclusive access. |
| [Cancellation handle](#query-cancellation) | Create it while you have exclusive access to the connection. Another thread can dispatch it while the database thread waits. |
| Connection or cancellation attempt | Synchronize transfers between threads and access each attempt from one thread at a time. |

Coordinate the whole operation, including the interval between `send()` and the final `get_result()`. Locking each call separately can allow another thread to consume your result.
[Callback guards](#callback-reentrancy) detect recursive use within a call. They do not synchronize threads.
For concurrent commands use separate connections, as required by [libpq](https://www.postgresql.org/docs/17/libpq-threading.html). Protect any mutable state shared by their callbacks.

## Connection and Server Metadata

These accessors read [libpq's connection state](https://www.postgresql.org/docs/17/libpq-status.html) without sending SQL or consuming input.
You can inspect a connection while a result is pending. The usual requirement for exclusive access to the connection still applies.

```c++
const auto pid = connection->backend_pid();
const auto database = connection->database();
const bool supports_merge = connection->server_version() >= 150000;

if( const auto zone = connection->parameter_status( "TimeZone" ) ) {
   std::cout << *zone << '\n';
}
```

| Accessor | Value on an open connection |
|---|---|
| `backend_pid()` | Process ID of the PostgreSQL backend serving this session |
| `server_version()` | Numeric server version as returned by `PQserverVersion`, for example `170002` for PostgreSQL 17.2 |
| `protocol_version()` | Major version of the negotiated wire protocol, for example `3` |
| `ssl_in_use()` | Whether libpq is using SSL/TLS for this connection |
| `database()` | Database name |
| `user()` | Connection user name, unchanged by `SET ROLE` |
| `host()` | Host selected by libpq, which can be a host name, address or Unix socket directory |
| `host_address()` | Numeric address of the connected host, empty when unavailable, including for Unix sockets |
| `port()` | Port of the selected endpoint as text, preserving libpq's representation |
| `parameter_status(name)` | Last value reported by the server for this parameter, or `std::nullopt` if unknown |

`parameter_status()` accepts a [text argument](Statement.md#text-arguments). It borrows the name only for the call and copies a string view to obtain a terminating NUL.
Invalid text throws `std::invalid_argument`. Use the spelling reported by PostgreSQL, for example `TimeZone`, `client_encoding` or `application_name`.
Only some settings are reported automatically. Use `SHOW` or `current_setting()` to query other settings.
An engaged optional containing an empty string represents a reported empty value.

All returned strings are owned copies. They remain valid after settings change, the connection closes or a pool checkout ends.
Copying text can throw an allocation exception. If `is_open()` is false, integer accessors return zero, `ssl_in_use()` returns false, string accessors return empty strings and `parameter_status()` returns `std::nullopt` for a valid name.

### SSL and TLS Attributes

Use `ssl_in_use()` to check whether the connection uses TLS.
Use `ssl_attribute(name)` for a single value or `ssl_attribute_names()` to discover the names libpq reports for this connection.

```c++
for( const auto& name : connection->ssl_attribute_names() ) {
   if( const auto value = connection->ssl_attribute( name ) ) {
      std::cout << name << " = " << *value << '\n';
   }
}
```

Names such as `protocol`, `cipher`, `key_bits` and `library` depend on the [SSL implementation and libpq version](https://www.postgresql.org/docs/17/libpq-status.html#LIBPQ-PQSSLATTRIBUTE).
An unavailable attribute returns `std::nullopt`. The list preserves libpq's order. A closed connection returns an empty list and no values.
The name follows the [text argument rules](Statement.md#text-arguments) and is borrowed only for the call. A string view is copied for NUL termination.
The returned strings own their contents, even after pool return. Invalid text throws `std::invalid_argument` and copying can throw an allocation exception.

## Query Cancellation

Use a `tao::pq::cancel_handle` to request cancellation while another thread waits for a query.
Create the handle on the connection's owning thread before starting a blocking operation, or between `send()` and `get_result()`.
Creating a handle prepares an independent libpq cancellation object without sending a request.

For example, the database thread can hand the handle to a controller through a `std::promise< tao::pq::cancel_handle >` named `ready`.

```c++
ready.set_value( connection->make_cancel_handle() );
try {
   connection->execute( "SELECT pg_sleep(30)" );
}
catch( const tao::pq::query_canceled& e ) {
   // PostgreSQL reported SQLSTATE 57014.
}
```

The controller obtains the handle through the corresponding future. Choose either blocking dispatch or [nonblocking dispatch](#nonblocking-query-cancellation). For blocking dispatch, call `cancel()` once during the query.

```c++
auto handle = future.get();
// On a cancellation request while the query is running:
handle.cancel();
```

**Coordinate the request with the query's lifetime.** Receiving the handle does not mean the query has started.
PostgreSQL targets the command currently running on that backend. An early request can have no effect and a late request can interrupt a subsequent command.
Retire the handle and wait for any cancellation attempt to finish before starting unrelated work or returning the checkout.
The [integration test](../test/integration/cancel_handle.cpp) shows how a second connection can observe a running query.

* The handle is move-only. Moving transfers ownership. Destroying an unused handle or overwriting it by move assignment releases its resources without sending a request.
* Both `cancel()` and `cancel_start()` consume the handle even if dispatch fails. Calling either on a moved-from, consumed or expired handle throws `std::logic_error`.
* The handle holds a weak reference to its original connection or [pool checkout](Connection-Pool.md#callback-ownership). Dispatch temporarily keeps that owner alive. Use only one thread at a time for each handle. The original connection still requires exclusive access by its owning thread.
* Creating a handle on a closed connection throws `tao::pq::connection_error`. Creation during notice or notification delivery on that connection throws `std::logic_error`. Native creation or dispatch failures throw `tao::pq::error` on the calling thread.
* `cancel()` blocks while [libpq sends the request](https://www.postgresql.org/docs/17/libpq-cancel.html). It uses the original connection's encryption requirements and runs independently of taoPQ's [operation timeout](#timeouts), polling callback and cancellation logger.

A successful return from `cancel()` means libpq dispatched the request. The database thread must still process the original result, even if dispatch threw.
A command that already finished can succeed normally. When PostgreSQL reports cancellation, `execute()`, `get_result()` or `try_get_result()` throws `tao::pq::query_canceled`.
Other causes, such as a server-side [`statement_timeout`](Timeouts.md#errors-and-recovery), can produce the same SQLSTATE.

In an explicit transaction, roll back the failed transaction or its current savepoint before continuing.
In a [pipeline](Transaction.md#pipeline-mode), the request can affect whichever command is running. Consume skipped results and the synchronization marker as usual.
For an active synchronous COPY transfer, use the reader's `cancel()` or the writer's `abort()` on the owning thread to perform protocol cleanup.
[Writer abort](Bulk-Transfer.md#aborting-copy-and-handling-errors) treats SQLSTATE `57014` as completed cleanup, even when a separate cancellation or server timeout caused it. This also applies to nonblocking `try_abort()`.

### Nonblocking query cancellation

Call `cancel_start()` on a fresh handle to start dispatch from an event loop.
The returned `tao::pq::cancel_attempt` owns a separate cancellation socket. [Call `poll()` immediately](#polling-an-attempt). The first call returns `false` and requests a writable socket.
After each incomplete poll, retrieve a fresh `interest()`. The descriptor can change and the direction can switch between writing and reading.
Apply the [readiness and rearming rules](#readiness-and-event-triggering) independently to the cancellation socket and the original connection.
The descriptor is borrowed. Never close it yourself, and remove any event registration before polling or abandoning the attempt.

This example takes ownership of a handle and uses a blocking socket wait with a five-second deadline.
In an event loop, use readiness and timer callbacks in place of `PQsocketPoll()`.

```c++
void request_cancel( tao::pq::cancel_handle handle )
{
   const auto deadline = PQgetCurrentTimeUSec() + 5'000'000;
   auto attempt = handle.cancel_start();
   while( !attempt.poll() ) {
      const auto [ socket, read, write ] = attempt.interest();
      const auto ready = PQsocketPoll( socket, read, write, deadline );
      if( ready < 0 ) {
         throw std::runtime_error( "cancellation socket wait failed" );
      }
      if( ready == 0 || PQgetCurrentTimeUSec() >= deadline ) {
         throw std::runtime_error( "cancellation dispatch timed out" );
      }
   }
}
```

**A `true` result confirms dispatch only.** Always process the original query result on the database thread.
Abandoning an attempt or encountering an error cannot retract a request that has already reached the server.
Coordinate any further use of that backend with the original query's completion.

* The move-only attempt keeps the original connection or pool checkout alive while dispatch is pending. A successful or throwing `poll()` consumes the attempt and releases that reference immediately.
* Moving transfers ownership. Destruction or move assignment over a pending attempt abandons it, closes the cancellation socket and releases the checkout reference.
* Calling `poll()` or `interest()` on a moved-from or consumed attempt throws `std::logic_error`. Native failures during startup, socket lookup or polling throw `tao::pq::error`.
* You can transfer the attempt to another thread. Serialize access to it. Dispatch uses the original encryption requirements and runs independently of the connection's logger, polling callback and operation timeout.
* [libpq ignores `connect_timeout` during cancellation polling➚](https://www.postgresql.org/docs/17/libpq-cancel.html). The caller manages the deadline.

## Server Notices and Warnings

PostgreSQL can send informational messages and warnings even when a command succeeds.
For example, `DROP TABLE IF EXISTS` can report that it skipped a missing table.
Use a connection's notice handler to collect these messages independently of query results and `LISTEN`/`NOTIFY` channels.

```c++
std::vector< tao::pq::notice > messages;
connection->set_notice_handler( [&]( const tao::pq::notice& n ) {
   messages.push_back( n );
} );
connection->execute( "DO $$ BEGIN RAISE WARNING 'check input' USING HINT = 'verify units'; END $$" );
connection->reset_notice_handler();
if( auto failure = connection->take_notice_exception() ) {
   std::rethrow_exception( failure );
}
```

The callback borrows the notice for the duration of the call. A copy owns all its data and survives connection destruction or pool reuse.

* `message` contains libpq's formatted message, including any trailing newline.
* `sqlstate` contains the SQLSTATE when supplied.
* `diagnostics` uses the same [diagnostic fields](Error-Handling.md) as `sql_error`. Use `severity` for the nonlocalized level, `message_primary` for the main text and `detail` and `hint` for additional information. Individual fields can be absent.

The connection takes the handler by value. If registration fails, the previous handler remains installed.
`notice_handler()` returns a shared snapshot of the callable, or an empty pointer. A snapshot shares mutable captures and survives replacement.
`reset_notice_handler()` and `set_notice_handler( {} )` remove the registration. Keep referenced captures alive through the last invocation.
Avoid ownership cycles through callbacks or saved exceptions that hold the connection.

With no handler or notice logger, [libpq processes notices normally](https://www.postgresql.org/docs/current/libpq-notice-processing.html), writing to standard error by default.
Either registration replaces that output during taoPQ input processing. PostgreSQL's `client_min_messages` setting still applies.
taoPQ copies each notice while libpq processes input and delivers the batch in order as soon as the native call returns.
This can happen during polling, result retrieval, COPY, pipeline processing or commit. There is no separate queue to drain or guaranteed association with a particular result.

For each notice taoPQ selects the handler, calls `log->connection.notice` if installed, then calls the selected handler.
Registration changes affect the next notice. If both listeners are removed, remaining notices already captured in that batch go to standard error.
The [same connection restrictions](#using-a-connection-during-notification-delivery) as for notification handlers apply.
Keep active objects and borrowed buffers alive and unchanged through the operation. Use another connection for SQL in a callback.

If copying a notice fails, taoPQ skips that notice. If a handler throws, delivery continues with subsequent notices.
The connection saves the first such exception until `take_notice_exception()` returns it and clears the slot.
An empty pointer means no failure is pending. Resetting the handler leaves this slot intact.
Logger exceptions are ignored. These failures do not change the command or commit outcome, mask a SQL error or affect `take_notification_exception()`.

Capture covers taoPQ's SQL and COPY input processing after connection establishment.
Startup messages, direct libpq calls and native large object operations use libpq's own processing.
A custom receiver installed through `PQsetNoticeReceiver` takes precedence over taoPQ.
Native results can inherit the temporary receiver without retaining a connection or handler. A diagnostic generated later by accessing such a result through libpq goes to standard error.
Avoid reentering libpq from native hooks while it is processing input.

## Notification Framework

PostgreSQL provides a simple [interprocess communication mechanism➚](https://www.postgresql.org/docs/current/sql-notify.html) for a collection of applications accessing the same database.

### Channel names

Pass the channel name as text without SQL quoting. Names are case sensitive and may include spaces, punctuation, double quotes and non-ASCII characters.
Use the same spelling for registration, subscription and sending. For example, `"select"` and `"SELECT"` are distinct channels, even though both spell a SQL keyword.
taoPQ quotes the identifier for `listen()` and `unlisten()`. Pass embedded double quotes as part of the name without doubling them for SQL.

```c++
constexpr std::string_view channel = R"(Order "Updates")";
listener->set_notification_handler( channel, handler );
listener->listen( channel );
sender->notify( channel, "ready" );
```

The global handler sees `Order "Updates"` in `notification::channel()`. The matching channel handler receives `ready` when the listener processes the notification.
Similarly, `unlisten( "*" )` unsubscribes only from the channel named `*`. Use `execute( "UNLISTEN *" )` to unsubscribe from every channel.

taoPQ accepts **1 to 63 UTF-8 bytes** before SQL quoting, with no embedded NUL. A single character can occupy several bytes.
`listen()`, `unlisten()`, `notify()` and `set_notification_handler(channel, handler)` throw `std::invalid_argument` for invalid names before sending SQL or changing a registration.
This also applies when the setter receives an empty handler. For an invalid name, `notification_handler(channel)` returns an empty snapshot and `reset_notification_handler(channel)` does nothing.

Channel names and payloads follow the [`text_type` input rules](Statement.md#text-arguments). Pass strings, views, character arrays or C-string pointers directly.
The methods borrow both arguments for the call. Keep their storage alive and unchanged until the call returns, including during callbacks. Registration stores a copy of the channel name.

A literal such as `"events\0ignored"` is rejected. A mutable character buffer may have unused space after its first NUL. Arrays without a terminator are rejected.
A pointer must refer to a terminated C string. Its array bound is lost, so only the prefix before the first NUL is visible.
A literal `nullptr` fails at compile time. A null pointer variable is invalid text, so channel lookup returns an empty snapshot, reset does nothing and the other methods throw `std::invalid_argument`.

These methods are now constrained templates. For a type with a user-defined string conversion, pass an explicit `std::string` or `std::string_view`.

The fixed limit matches PostgreSQL's [default identifier limit➚](https://www.postgresql.org/docs/current/sql-syntax-lexical.html#SQL-SYNTAX-IDENTIFIERS). PostgreSQL can truncate longer identifiers, causing a subscription to differ from its local handler name.
taoPQ does not query the server limit. On custom PostgreSQL builds, keep names within both the server's `max_identifier_length` and taoPQ's 63-byte limit.

### Sending Messages

You can send events with `notify()`, providing a channel name and optionally a payload as the second parameter.
Both overloads call `pg_catalog.pg_notify` with the channel and payload as separate query parameters.
Omitting the payload sends an empty string, so `notify( channel )` and `notify( channel, "" )` are equivalent.
Use `""` or `std::string_view{}` for an explicit empty payload. A bare `{}` cannot deduce a text type.
Invalid text inputs such as payloads with embedded NUL throw `std::invalid_argument` before sending SQL.
PostgreSQL checks both parameters for valid UTF-8. An incomplete UTF-8 sequence in the channel or payload raises `tao::pq::character_not_in_repertoire`.

The 63-byte channel limit does not apply to payloads. PostgreSQL enforces its own [payload size limit➚](https://www.postgresql.org/docs/current/sql-notify.html).
With the default server configuration, a UTF-8 payload must be **shorter than 8,000 bytes**.
If the server rejects an oversized payload, `notify()` throws `tao::pq::invalid_parameter_value` (SQLSTATE `22023`).

```c++
template< tao::pq::text_type C >
void tao::pq::connection::notify( C&& channel );

template< tao::pq::text_type C, tao::pq::text_type P >
void tao::pq::connection::notify( C&& channel, P&& payload );
```

### Receiving Messages

You can subscribe to channels to receive messages using the `listen()`-method, or unsubscribe by calling the `unlisten()`-method.

```c++
template< tao::pq::text_type C >
void tao::pq::connection::listen( C&& channel );

template< tao::pq::text_type C >
void tao::pq::connection::unlisten( C&& channel );
```

PostgreSQL subscriptions belong to a single connection.
Calling `listen(channel)` or `unlisten(channel)` leaves the local handler registration unchanged, even if the command fails.
Use `reset_notification_handler(channel)` to release the registration when you no longer need it.

### Handling Messages

A connection owns one optional global handler and one optional handler per channel.
Both setters take the handler by value. Passing an lvalue `std::function` copies it. Pass an rvalue to move it into registration.
Passing an empty function removes the registration, just like calling the corresponding reset method.
Registration can allocate. If allocation or copying a handler fails, the previous registration remains unchanged.

Both getters return an owning snapshot of the current registration, or an empty `std::shared_ptr` if no handler is registered.
They are `noexcept` and share the callable without copying it. Calling a snapshot and receiving a notification therefore update the same mutable state.
A snapshot keeps the callable alive after replacement, reset, return to a pool or connection destruction.
It does not itself keep the connection alive or extend the lifetime of objects captured by reference.

Previously the global getter returned a borrowed reference and the channel getter returned a function copy.
Check the pointer before dereferencing it. For example, to invoke a channel handler directly, use

```c++
if( const auto handler = connection->notification_handler( "events" ) ) {
   ( *handler )( "payload" );
}
```

Direct invocation propagates exceptions to the caller. Use `handler->target<T>()` to inspect the target or copy `*handler` if you need a separate function object. Copying can throw.

```c++
auto tao::pq::connection::notification_handler() const noexcept
   -> std::shared_ptr< const std::function< void( const tao::pq::notification& ) > >;

void tao::pq::connection::set_notification_handler( std::function< void( const tao::pq::notification& ) > handler );
void tao::pq::connection::reset_notification_handler() noexcept;
```

### Per Channel Handlers

Channel handlers receive only the payload.
Registering or resetting a handler alone leaves the PostgreSQL subscription unchanged.

```c++
template< tao::pq::text_type C >
auto tao::pq::connection::notification_handler( C&& channel ) const noexcept
   -> std::shared_ptr< const std::function< void( const char* ) > >;

template< tao::pq::text_type C >
void tao::pq::connection::set_notification_handler( C&& channel,
                                                    std::function< void( const char* ) > handler );

template< tao::pq::text_type C >
void tao::pq::connection::reset_notification_handler( C&& channel ) noexcept;
```

Replace calls to the former `listen(channel, handler)` overload with two explicit calls.
Register the handler first so it is available if the connection delivers notifications during `listen()`.

```c++
connection->set_notification_handler( "events", handler );
connection->listen( "events" );
```

If registration throws, the subscription command never runs.
If `listen()` throws, the handler stays registered. You can retry the subscription or reset the handler.
Keep the channel name alive across both calls, especially if replacing a handler releases its storage.

To stop listening and release the local handler, use

```c++
connection->unlisten( "events" );
connection->reset_notification_handler( "events" );
```

### Notification delivery order

For each notification, taoPQ selects the global and matching channel handler before invoking any callback.
It calls the notification logger first, then the global handler, then the channel handler.
Dispatch keeps the selected handlers alive without copying their callables, so mutable captures retain their state across invocations.

A handler can remove or replace itself or another handler. The getters reflect the change immediately.
The current notification keeps its original selection. The next notification uses the updated registrations, even during the same commit.
This rule also applies to changes made by the notification logger.

For example, a one-shot handler can unregister itself before processing its payload.

```c++
connection->set_notification_handler(
   "events",
   [ weak = std::weak_ptr( connection ), prefix = std::string( "Event " ) ]( const char* payload ) {
      if( const auto c = weak.lock() ) {
         c->reset_notification_handler( "events" );
         std::cout << prefix << payload << '\n';
      }
   } );
```

The notification, channel name and payload are borrowed for the callback. Copy any bytes you need to retain, including data stored in an exception.
Keep objects captured by reference alive for every invocation. Resetting a handler does not cancel an invocation already selected for delivery.
An application that retains a handler snapshot can still invoke it later.

Capturing the connection by shared ownership can create a cycle and prevent its return to a pool. Use a weak pointer as in the example above.
taoPQ keeps the connection alive during delivery, even if a callback releases the last external owner.
For a pooled connection this also delays its return until delivery has finished.

### Using a connection during notification delivery

Calling `dispatch_notifications()` or `read_and_dispatch_notifications()` recursively on the same connection throws `std::logic_error` before reading input or removing another notification.
This applies during both automatic and explicit delivery, including the notification logger.

While taoPQ delivers notifications, operations that could interfere with the same connection's database protocol throw `std::logic_error`.
This restriction also covers the input step of `read_and_dispatch_notifications()` and applies through existing transactions and pipelines.

* You cannot execute, prepare, describe or deallocate statements, start or finish transactions, send commands or retrieve results.
* You cannot change result or pipeline modes, request a pipeline flush, synchronize a pipeline, perform COPY transfers or operate on large objects.
* `listen()`, `unlisten()` and `notify()` are commands.
* `quote_identifier()` is also restricted during delivery on the same connection.
* `consume_input()`, `try_flush()` and `is_busy()` are also restricted. Because libpq can process buffered input when checking readiness, `is_busy()` is no longer `noexcept`.

You can inspect connection status, change notification handlers and retrieve a saved handler exception.
Use another connection for database work or defer it until delivery returns.
Direct libpq calls through `underlying_raw_ptr()` bypass these checks.

Keep transactions, pipelines and COPY objects alive until their operations return.
During delivery, including the input step of `read_and_dispatch_notifications()`, avoid releasing the last owner of any such active object on the same connection.
If its destructor needs to roll back, exit pipeline mode or finish COPY, taoPQ closes the connection to avoid recursive protocol operations.
Delivery stops immediately, skipping any remaining handlers. Explicit delivery reports `tao::pq::connection_error` unless a handler exception is already propagating.
The pool discards a closed connection.

### Asynchronous Notifications

taoPQ delivers notifications automatically while processing database responses, including during commit. If a global or channel handler throws during automatic delivery, taoPQ continues with the remaining handlers and notifications and finishes processing the database response. The connection saves the first exception until you retrieve it. Further failures during this interval are discarded.

`take_notification_exception()` returns the saved exception and clears it, or returns an empty `std::exception_ptr` if no failure is pending. Check it separately from the transaction outcome. A handler failure alone is never a reason to retry a successful commit.

```c++
tr->commit();
if( auto failure = connection->take_notification_exception() ) {
   std::rethrow_exception( failure );  // The transaction has already committed.
}
```

The saved exception belongs to the connection. It survives later commands, SQL errors and handler replacement until you take it.
For example, if a handler throws while you read pipeline results, continue processing results and sync markers as usual. A later SQL error still reaches the caller separately.
After you take the saved exception, the next automatic handler failure can be saved again.

For pooled connections, retrieve the exception before returning the connection to the pool. [Returning it](Connection-Pool.md#callback-ownership) clears any pending failure.

Explicit calls to `dispatch_notifications()` and `read_and_dispatch_notifications()` propagate handler exceptions immediately and leave any previously saved exception untouched. If the global handler throws during explicit delivery, the channel handler is skipped for that notification.
The failed notification has already been removed from the queue. Calling either method again resumes with the next available notification using the current handlers.
For example, if a handler replaces itself and then throws, the replacement receives the next matching notification. It never receives a replay of the failed one.
These exception rules also apply when a handler lets a `std::logic_error` from a prohibited operation escape.

```c++
void tao::pq::connection::dispatch_notifications();
void tao::pq::connection::read_and_dispatch_notifications();
```

Both methods invoke callbacks synchronously. When migrating existing code, replace the previous names as follows.

| Previous name | Current name | Input processing |
|---|---|---|
| `handle_notifications()` | `dispatch_notifications()` | Deliver notifications already buffered by libpq without reading the socket. |
| `get_notifications()` | `read_and_dispatch_notifications()` | Read available input first, then deliver buffered notifications. |

### Ownership of saved notification exceptions

During automatic delivery the connection owns the saved exception through a `std::exception_ptr`.
If that exception owns a `std::shared_ptr` to the connection, the two keep each other alive.
The same cycle can arise indirectly through a transaction that still owns the connection, even if the handler captured only a weak pointer.
Removing the handler leaves the saved exception in place.

Prefer exceptions that own just the diagnostic data they need. For example, copy the payload into a `std::string` instead of storing a pointer or view into the notification.
If the exception needs to refer back to the connection, store a `std::weak_ptr` and check the result of `lock()` before use.

`take_notification_exception()` breaks the cycle by clearing the connection's copy.
If the exception owns the connection, the pool must still wait until all copies of the exception pointer are released and any active exception handling has finished.

## Event Loop

The [runnable example](../example/event_loop/main.cpp) opens and reuses a pooled connection, prepares and describes a statement, then executes it in a transaction. It uses [one deadline](#notifications-and-deadlines) for the entire sequence, including commit, rollback on failure and optional statement deallocation.
It uses `PQsocketPoll()` as the external wait. In an application, register the socket interests and timer with your event loop instead.
The socket is borrowed. Never close it yourself. Remove registrations before closing or releasing the connection.

Keep an owning reference to each transaction until you explicitly finish it. A pipeline or COPY operation can temporarily keep its parent alive.
If a nonblocking operation releases the last owner of a transaction that needs rollback, taoPQ [closes the connection](Transaction.md#transaction-destruction) and reports `transaction.abandoned` instead of waiting for rollback.
Callbacks and parameter conversions run synchronously on the calling thread. Blocking work in either can stall the event loop.

### Polling an attempt

Use the same protocol for every attempt and for COPY startup. Include `<tao/pq.hpp>` or the individual attempt header.
The value returned by `interest() const` is defined in `<tao/pq/socket_interest.hpp>`.

```c++
namespace tao::pq
{
   struct socket_interest
   {
      int socket;
      bool read;
      bool write;
   };
}
```

1. Call `poll()` **immediately** after starting. A nonempty pointer, an engaged optional or `true` means success.
2. On an incomplete result, call `interest()`. This returns a snapshot by value without advancing the operation or performing network I/O.
3. Register the borrowed socket for the requested events. At least one flag is set. When both are set, **either event** is enough to resume.
4. Remove or disable the registration before polling again. Retrieve a fresh interest after every incomplete step. Both the descriptor and the flags can change. [Recheck readiness](#readiness-and-event-triggering) even when neither changes.

| Operation | Requested events |
| --- | --- |
| [Connection](#nonblocking-connection-establishment), [pool checkout](Connection-Pool.md#nonblocking-checkout), [cancellation](#nonblocking-query-cancellation) | Write initially, then read or write for establishment and cancellation. An idle checkout completes immediately unless [reset](Connection-Pool.md#resetting-sessions-on-checkout) is required. Reset requests read, plus write while output needs flushing. |
| [Transaction control](Transaction.md#nonblocking-transaction-control), [prepared statements](#nonblocking-prepared-statement-management), [COPY](Bulk-Transfer.md#nonblocking-copy) | Read, plus write while output needs flushing. |

This helper borrows an ordinary attempt and returns its original completion type. The [runnable version](../example/attempt.hpp) defines `check_deadline()` and `wait_for_socket()` and also unwraps the optional values returned by prepared statement operations.
Use [separate handling for an in-flight commit](Transaction.md#ownership-and-recovery) to preserve its outcome.

```c++
auto complete( auto&& attempt, const pg_usec_time_t deadline )
{
   while( true ) {
      check_deadline( deadline );
      if( auto value = attempt.poll() ) {
         return value;
      }
      wait_for_socket( attempt.interest(), deadline );
   }
}
```

Only the example's `wait_for_socket()` waits for readiness. In an event loop, retain the attempt and resume from a readiness callback. Manage your own deadline.
Never close the borrowed descriptor yourself. Remove registrations before abandonment or closing the connection.
Serialize access to each attempt. Moving transfers ownership. Success and terminal failures consume single-operation attempts.
Calling `poll()` or `interest()` on a moved-from or consumed attempt throws `std::logic_error`.
For COPY, successful startup leaves the handle ready for transfer. When a later step needs I/O, use `interest()` and repeat that step.
Keeping a completed prepared statement attempt, transaction attempt or COPY handle alive does not retain a pool checkout. A transaction returned by a successful start still owns its connection.
See each operation's documentation for abandonment and recovery, especially [commit outcomes](Transaction.md#ownership-and-recovery).

**Migration.** Replace attempt-level `socket()` and `wait_for_write()` with `interest()`. For connection and cancellation attempts, move the first `poll()` ahead of the first wait.
Manual queries and pipelines still use `connection::socket()`, `try_flush()`, `consume_input()` and `try_get_result()`.
`connection::socket()` returns a borrowed descriptor owned by libpq. It throws `tao::pq::connection_error` if no descriptor is available, including after closure.

### Readiness and event triggering

**Prefer level-triggered readiness.** After an incomplete step, your adapter must resume the operation if any requested event is already ready or becomes ready later.
An incomplete `poll()` does not guarantee that the socket reached `EAGAIN`. For example, [libpq can return from an input read](https://github.com/postgres/postgres/blob/REL_17_STABLE/src/interfaces/libpq/fe-misc.c#L675-L695) while more bytes remain readable. A persistent edge-triggered watch may then see no further transition.

| Mechanism | After an incomplete step |
|---|---|
| `select()`, `poll()`, `PQsocketPoll()` or level-triggered `epoll` | Wait again with the current descriptor and flags. The wait checks existing readiness. |
| One-shot registration | Rearm after each delivery, even for unchanged interests. |
| Edge-triggered registration | Use a registration that reevaluates current readiness, or arm first and then recheck readiness. If ready, queue a continuation and coalesce duplicate notifications. |

One-shot controls how many notifications a registration delivers. Edge triggering controls when it delivers them. If both apply, satisfy both rules.
On Linux, [`epoll`](https://man7.org/linux/man-pages/man7/epoll.7.html) reevaluates readiness when you rearm an existing `EPOLLONESHOT` watch with `EPOLL_CTL_MOD`. Register a replacement socket separately.
Never read the borrowed socket directly. [`PQconsumeInput()`](https://www.postgresql.org/docs/17/libpq-async.html#LIBPQ-PQCONSUMEINPUT) reports success or failure, so looping until it returns zero would wait for an error.

#### One-shot adapter

This pseudocode assumes a one-shot watch that checks current readiness and queues callbacks for later dispatch. Call `advance()` once immediately. Keep the attempt and a deadline timer in the operation's state.

```text
advance():
    disable_previous_watch()
    try:
        value = attempt.poll()
        if complete(value):
            finish(value)
            return
        interest = attempt.interest()
        watch_once(interest.socket, interest.read, interest.write, advance)
    catch error:
        fail(error)
```

Resume on either requested event. On hangup or socket error, let the operation observe the connection state.
Serialize callbacks for each operation. On completion, failure or abandonment, cancel the watch and timer before releasing the attempt.
Queued callbacks can outlive a registration. Use a weak reference to the operation and a registration generation number to ignore stale callbacks, including after descriptor reuse.

#### Buffered data and fairness

**Nonblocking operations avoid waiting for socket readiness. They have no fixed work or execution-time bound.**
One call can process a large amount of data when the socket stays ready or libpq has buffered input. Allocations, conversions and application callbacks run on the calling thread.

| Operation | Work in one call | How to limit the work |
|---|---|---|
| `send()` | Convert and submit all parameters | Bound parameter sizes |
| `try_get_result()` | Process a large result and deliver notifications | [Stream rows or chunks](Transaction.md#streaming-query-results) and limit the number processed per turn |
| COPY `insert()`, `insert_raw()` and writer `poll()` | Serialize or copy an insertion and send multiple chunks | [Bound row and buffer sizes](Bulk-Transfer.md#writing-without-waiting) and pause the producer during backpressure |
| COPY `try_drain()` | Discard all available COPY data | [Discard raw chunks incrementally](Bulk-Transfer.md#reading-in-batches) |
| Rollback attempt `poll()` | Drain buffered results before sending rollback SQL | When practical, consume pending results in batches before starting [rollback](Transaction.md#nonblocking-transaction-control) |
| Notification delivery | Invoke handlers for all available notifications | Keep handlers short and queue expensive work separately |
| [Pool checkout](Connection-Pool.md#nonblocking-checkout) | Inspect and discard multiple idle connections | Limit the idle pool size and keep validation cheap |

An application budget controls when to yield **between calls**. It cannot interrupt a single large conversion, a rollback poll or a batch of callbacks inside taoPQ.

Socket readiness only describes the operating system's buffers. libpq may already hold more rows, pipeline results, COPY data or notifications even when the socket is quiet.
After processing an item, try the next expected item before waiting. Respect [per-query streaming mode selection](Transaction.md#pipeline-mode) before parsing the next pipeline response.
For example, a callback can process up to 64 rows. If it reaches that budget, post a continuation to the event loop so other work gets a turn. If the consumer pauses, post it when the consumer is ready again.
The continuation should try buffered work immediately. Register socket interest only when the step needs I/O. Repeatedly polling an incomplete operation without checking readiness can spin.

### Multiple concurrent operations

The [multiplexed example](../example/multiplexed/main.cpp) opens three connections concurrently on one thread.
Connection B holds a transaction-level advisory lock. A requests the same lock while B streams a query in chunks and C reads COPY rows.
After both streams finish, B rolls back its read-only work. The loop continues to drive both the rollback and A's query until both complete.
Waiting for A alone would prevent B from releasing the lock.

The [polling helper](../example/multiplexed/poll.hpp) uses `poll()` on POSIX and `WSAPoll()` on Windows. It belongs to the example and is not installed with taoPQ.
Each operation starts ready. Give every ready operation one turn, then rebuild the list of sockets.

| Outcome of one step | Next turn |
|---|---|
| An attempt is pending | Copy its current `interest()`, including the descriptor. Resume on either requested event, error or hangup. |
| A manual query needs I/O | Watch for input and, if `try_flush()` returns `false`, also for writable space. Call `consume_input()` on delivery. |
| The processing budget is exhausted | Keep the operation ready. Check the other sockets with a zero timeout before continuing locally. |
| Work completes or fails | Remove the registration before releasing the operation and its owners. |

The example processes at most one query chunk and 128 COPY rows per turn. Its [query helper](../example/multiplexed/query.hpp) handles individual `SELECT` statements, including streamed results.
The loop borrows the operation records for one call to `next_turn()`. Each record stores a copy of the requested events and a borrowed descriptor. Keep the corresponding attempt, connection and transaction alive.
The loop dispatches readiness to the original records before running any application code. It retains no descriptor list across turns, so an old event cannot be delivered to a new owner of the same descriptor.

Check the earliest active deadline on every turn, even during continuous progress. With no local work, wait only until that deadline. Recompute the remaining time after an interrupted wait.
The example gives the whole sequence ten seconds and exits on failure. For independent operations, give each its own deadline and handle expiry or failure for the affected operation. Remove its watch, then [recover or close its connection](Error-Handling.md) and continue servicing the others.
An expired application deadline does not cancel server work automatically.

[Nonblocking cancellation](#query-cancellation) needs a separate registration for the cancellation attempt. Keep driving the original query as well.
Either can finish first. Settle both before reusing the connection and roll back a failed transaction.
A [pool checkout](Connection-Pool.md#nonblocking-checkout) can complete on the first poll without any socket registration.

### Driving a query

`connection::try_flush()` tries to write buffered client output without waiting for socket readiness.
It returns `true` when the output buffer is empty, including when it was already empty. It returns `false` while output remains buffered.
An empty buffer does not confirm that PostgreSQL received, executed or committed a command.

1. Obtain a connection, optionally through [nonblocking connection establishment](#nonblocking-connection-establishment). Keep the connection and transaction alive for the entire query.
2. Call `tr->send(...)` once. Advance immediately, before waiting for a socket event.
3. Call `connection->try_flush()`. Try [`tr->try_get_result()`](Transaction.md#nonblocking-result-retrieval) even if no socket event has fired.
4. If more input is needed, watch for **reading at all times** and **writing only while output remains**. When readable, call `consume_input()` before advancing again. When writable, advance again to retry the flush.
5. Process each result. Stop when you have consumed the full response or all expected pipeline groups. If you expect more results, try the buffered input again before waiting.

PostgreSQL may need to send data before it can read the rest of a query. Watching exclusively for writing can stall both ends.
Remove write interest once the output buffer is empty to avoid a busy loop. See [libpq's asynchronous command interface](https://www.postgresql.org/docs/17/libpq-async.html).

If libpq reports a [transport failure](Error-Handling.md#transport-failures) during `try_flush()` or `consume_input()`, taoPQ invalidates the connection before the exception reaches you.
Remove socket registrations and release the failed connection. Its `underlying_raw_ptr()` is now null. Calling either method on a closed connection throws `tao::pq::connection_error` without invoking libpq.

For an ordinary, non-streaming query, a readiness callback can use a function like this. Pass `readable = false` for the initial call and for write-only events.
The caller registers the next interests only when the function returns `std::nullopt`.

```c++
auto advance( tao::pq::transaction& tr, bool readable, bool& watch_write )
   -> std::optional< tao::pq::result >
{
   const auto& c = tr.connection();
   if( readable ) {
      c->consume_input();
   }
   watch_write = !c->try_flush();
   return tr.try_get_result();
}
```

For a [stream](Transaction.md#streaming-query-results) or [pipeline](Transaction.md#pipeline-mode), follow the [buffered data and fairness rules](#buffered-data-and-fairness) after each result.

**Migration.** `try_flush()` replaces `flush()` and reverses its return value. Change `watch_write = c->flush();` to `watch_write = !c->try_flush();`. Renaming alone reverses when the event loop watches for writes.

### Notifications and deadlines

For an idle listening connection, process any buffered notifications with `dispatch_notifications()` before waiting.
On read readiness, call `read_and_dispatch_notifications()`, or call `consume_input()` followed by `dispatch_notifications()`.
These explicit delivery calls propagate handler exceptions. During queries, `try_get_result()` uses [automatic delivery](#asynchronous-notifications) and saves handler failures separately.
Callbacks, including logging and notice handlers, run synchronously. Keep them short and avoid blocking I/O.

Use your own timer. A zero [connection timeout](#timeouts) can still close the connection on a blocking operation.
Decide what expiry means for your application. The [event-loop example](../example/event_loop/main.cpp) and [COPY example](../example/nonblocking_copy/main.cpp) use one absolute deadline for all three decisions, with no extra time for cleanup.

| Policy | What the examples do |
|---|---|
| Wait deadline | Check the time before and after each socket wait. Pass the original deadline to every wait. |
| Submission deadline | Check before starting each operation, including `commit_start()`. Skip optional cleanup when time has run out. |
| Hard deadline | Stop advancing ordinary work, abandon unfinished attempts and close the connection when needed. For a submitted commit, close and poll once more to report the outcome. |

Check **before** calling a start function. C++ evaluates the arguments to `complete()` before entering it, so the command may already be on its way to PostgreSQL by the time the helper checks the clock.

```c++
check_deadline( deadline );
const auto tr = complete( connection->transaction_start(), deadline );
```

Check the deadline during [buffered processing](#buffered-data-and-fairness) too. A series of immediately successful calls can run without a single socket wait.
These checks are cooperative. They cannot interrupt a libpq call, conversion or callback already executing.

For graceful cancellation, drive a [nonblocking cancellation attempt](#nonblocking-query-cancellation) on its own socket while continuing to read the original response.
For a hard deadline, [close the connection](#closing-a-connection). Closing it cannot establish whether a write took effect.

For [nonblocking transaction control](Transaction.md#nonblocking-transaction-control), use `transaction_start()`, `subtransaction_start()`, `commit_start()` and `rollback_start()`.
For [nonblocking prepared statement management](#nonblocking-prepared-statement-management), use `prepare_start()`, `describe_start()` and `deallocate_start()`.
Both groups of attempts handle socket I/O internally. Call their `poll()` immediately and on each readiness event.
For [nonblocking COPY](Bulk-Transfer.md#nonblocking-copy), use `table_reader::start()` or `table_writer::start()`. After startup, resume the pending read, write or finish step on each readiness event.
Synchronous pool checkout, synchronous transaction and prepared statement methods, synchronous COPY and automatic rollback of synchronously created transactions can still wait.
[Transactions and savepoints started nonblockingly](Transaction.md#transaction-destruction) close the connection if abandoned.
For an event-driven autocommit query, use a direct transaction and keep it alive until the response is complete.
If a callback releases the last owner of a database transaction during `try_get_result()`, taoPQ closes the connection to avoid a blocking destructor rollback.

## Timeouts

See [Timeouts and deadlines](Timeouts.md) for how to combine client waits with PostgreSQL statement and lock timeouts.

Both `connection::timeout()` and `connection_pool::timeout()` return a copy of the relative timeout in milliseconds, or `std::nullopt` when unset.
By default, taoPQ waits indefinitely for socket readiness. Use `set_timeout()` to limit waits per operation and `set_deadline()` to share an absolute limit across synchronous operations.

```c++
connection->set_timeout( std::chrono::seconds( 5 ) );
connection->execute( "SELECT 42" );
connection->reset_timeout();
```

`set_deadline()` copies a `std::chrono::steady_clock::time_point`. The setting persists across statements and transaction boundaries, even after expiry.
`deadline()` returns a copy of the configured limit or `std::nullopt` by default. It excludes the relative timeout.
`reset_deadline()` clears only the absolute limit. `reset_timeout()` clears only the relative limit. These accessors and setters never throw.
During [timed pool initialization](Connection-Pool.md#checkout-with-a-deadline) and [timed retries](Transaction.md#one-deadline-across-attempts), the shared deadline limits what a callback can set or reset.

Each synchronous operation snapshots both settings. All socket waits and retries for that operation use the earlier of the absolute deadline and the operation start plus the timeout.
Each blocking result retrieval and each pipeline synchronization marker read starts a new operation. Use [one deadline for a request](Timeouts.md#one-deadline-for-a-request) to limit the entire sequence.
A change from a logger, conversion, notification handler or polling callback is immediately visible through the getters and applies to subsequent operations.
An expired absolute limit prevents [synchronous submission](Timeouts.md#one-deadline-for-a-request), including after parameter conversion. Expiry with work outstanding can close the connection.

Manual `send()`, [nonblocking result retrieval](Transaction.md#nonblocking-result-retrieval) and nonblocking attempts ignore both settings.

Zero and negative relative durations request a nonblocking check for each wait in a blocking operation. An operation can still succeed if the socket is ready.
Finite waits use a fixed `std::chrono::steady_clock` deadline. Deadlines beyond the clock's range saturate at `time_point::max()`.
If polling times out on the final interval, taoPQ closes the connection and throws `tao::pq::timeout_reached`.

## Interrupted synchronous operations

After successfully submitting a command, `execute()`, `prepare()`, `describe()` and `deallocate()` take responsibility for reading its complete response.
If the wait throws or the response cannot be fully consumed, taoPQ closes the connection and propagates the original exception.
This applies to `execute()` through a pool, a connection, a transaction or a savepoint. Any surrounding transaction loses its connection and the pool discards the checkout.

A failure before submission, such as a parameter conversion exception, leaves any earlier pending command alone.
A fully consumed SQL error or a subsequent result conversion failure does not by itself close the connection.
An SQL error in a database transaction can still require a rollback.

Closing the connection cannot tell you whether an autocommit statement took effect. Avoid blindly retrying a write after an interrupted wait.
For a wait you can resume after a polling callback throws, use [separate submission and retrieval](Transaction.md#statement-execution).

## Callback getter ownership

| Getter | What the caller receives | After replacement or reset |
|---|---|---|
| [`poll_callback()`](#customizable-poll-callback) on a connection or pool | A const reference to the stored `std::function` | The reference observes the new callback. Reset selects the built-in poller. |
| [`notice_handler()`](#server-notices-and-warnings) | A shared pointer to the registered callable | A retained snapshot keeps the original callable alive. |
| [`notification_handler()` and `notification_handler(channel)`](#notification-framework) | A shared pointer to the registered callable | A retained snapshot keeps the original callable alive. |
| [`log_handler()`](#logging) on a connection or pool | A shared pointer to the installed logger | A retained snapshot keeps the original logger alive. |

The getters are `noexcept`. A shared pointer is empty when no handler or logger is installed.
The way you store the result of `poll_callback()` determines whether you borrow or copy the function.

```c++
const auto& current = connection->poll_callback();  // Borrow the registration.
auto saved = connection->poll_callback();           // Copy the current callable.
auto notice = connection->notice_handler();         // Share the registered callable, if any.
```

Copying a `std::function` can allocate or throw. If a mutable lambda captures a counter by value, `saved` has its own copy of that counter.
Invoking a notice or notification snapshot updates the same callable state as delivery through the connection.
Neither copying a function nor sharing a handler extends the lifetime of objects captured by reference.
Shared ownership does not synchronize access to mutable state.

Keep the connection or pool alive while using a polling reference. For a pooled connection, keep the checkout alive.
Replacement or reset can invalidate pointers obtained from `std::function::target<T>()`. Obtain a fresh pointer before inspecting the new target.
See [pool callback ownership](Connection-Pool.md#callback-ownership) for checkout and return.

## Callback reentrancy

While taoPQ invokes a logging, polling, notice or notification callback, a protocol operation on the **same connection** throws `std::logic_error`.
This also applies during parameter conversion for a statement or COPY write and to the connection supplied to a pool lifecycle logger.
The restriction follows the connection through its transactions, pipelines, COPY transfers and large objects.

* You can inspect status, metadata and the socket, change timeouts, replace log or message handlers, retrieve saved exceptions and mark a checkout for discard.
* You cannot send commands, retrieve results, finish or start a transaction, change result or pipeline modes, perform COPY or large object transfers, or process input or notifications.
  This includes `close()`, `try_get_result()`, `is_busy()`, `try_flush()`, `quote_identifier()` and `make_cancel_handle()`. You can still dispatch a previously created [cancellation handle](#query-cancellation).
* Use another connection for independent database work. The guard applies even when a callback on that second connection calls back into the first.
  Pool initialization can still run SQL on the new connection. Follow the [pool callback ownership rules](Connection-Pool.md#callback-ownership).

A rejected operation sends no command. The [callback's exception policy](Error-Handling.md) still applies.
For example, calling `tr->rollback()` inside `send_query.before` throws before rollback can run. If the logger lets the exception escape, taoPQ suppresses it and submits the statement in the original transaction.

taoPQ retains the active shared connection, transaction or pipeline across callbacks during its operation.
Releasing the last external owner can cause cleanup as soon as the operation finishes, including during exception unwinding.
Do not release the last owner of a separate active object on the same connection. If its destructor would have to roll back, exit pipeline mode or finish COPY inside a callback, taoPQ closes the connection.
Keep COPY readers, writers, large objects and [borrowed statement data](Statement.md#statement-types) alive throughout the call.
Move or replace a [nonblocking COPY handle](Bulk-Transfer.md#copy-ownership-and-recovery) only between calls, after any callbacks and conversions of borrowed rows or fields have returned.

These checks do not synchronize threads. Direct calls through [the native pointer](#underlying-connection-pointer) bypass them.

## Logging

Install a shared `tao::pq::log` with `set_log_handler()` or use the [pool-wide logger](Connection-Pool.md#pool-wide-logging). The connection calls each configured callback synchronously. Call `reset_log_handler()` to disable logging on that connection.

Connections and pools take and return `std::shared_ptr<const tao::pq::log>` by value. Passing an lvalue to `set_log_handler()` shares ownership. Passing `std::move(log)` transfers that pointer's ownership and leaves `log` empty. A pointer returned by `log_handler()` keeps the logger alive even after replacement or reset.

Configure callbacks before installation. You can pass a `std::shared_ptr<tao::pq::log>` directly, but installation shares the object without copying it. Do not edit an installed logger through a retained mutable pointer or reference. To change callbacks, configure a new logger and replace the old one.

Logging callbacks receive const references to the objects they observe. Use `const tao::pq::connection&` or `const auto&` for the connection parameter. The `get_result.result` callback receives a borrowed `const PGresult*` that can be null. Inspect it only during the callback, for example with `PQresultStatus()` or `PQntuples()`. For affected row counts, use [`result::rows_affected()`](Result.md) on the returned result.

Paired operations have two independent callbacks, `.before` and `.result`. If you previously assigned a callback directly to an operation, change `log->connection.flush = handler` to `log->connection.flush.before = handler`. Standalone callbacks such as `log->connection.wait` keep their existing syntax.

```cpp
tao::pq::log config;
auto& flush = config.connection.flush;
flush.before = []( const tao::pq::connection& ) { /* about to flush */ };
flush.result = []( const tao::pq::connection&, int status ) { /* inspect status */ };
connection->set_log_handler( std::make_shared< const tao::pq::log >( config ) );
```

In the configuration, assign `nullptr` to either member to clear just that callback. Copying an operation copies both callbacks, and `flush = {};` clears both. The example installs a const copy, so further edits to `config` leave the installed callbacks unchanged.

Each operation keeps a shared pointer to the logger it started with. Replacing or resetting the logger inside a callback leaves the matching `.result` callback on the original logger. Nested operations and individual retries each use the logger installed when they start. For example, replacing the logger during `send_query.before` affects the subsequent `get_result` call while `send_query.result` still uses the original logger.

taoPQ catches and discards any exception thrown by an individual logging callback. The database operation continues, later callbacks still run, and database errors reach the caller as usual. This also applies during destructor cleanup. If your application needs to report logging failures, handle them inside the callback.

**Migration.** Recursive `is_busy()` and `try_flush()` calls on the observed connection now throw `std::logic_error` under the [callback reentrancy rules](#callback-reentrancy).
Use the result supplied to `is_busy.result` or `flush.result` instead.
A shared logger can still observe the same event on a different connection. taoPQ skips recursive invocation of the same logging callback on the same object and thread. For pool lifecycle callbacks the observed object is the pool.

### Avoiding ownership cycles

A connection owns its installed logger, and the logger owns its callbacks. If a callback captures the connection's `std::shared_ptr` by value, the connection and logger keep each other alive after the application releases its last reference. For a pooled connection, this also prevents its return to the pool. Capturing the logger's own shared pointer creates a cycle even after the logger is uninstalled.

Use the connection reference supplied to the callback. This also ensures a shared logger reports the connection that triggered the event.

```cpp
auto log = std::make_shared< tao::pq::log >();
log->connection.timeout = []( const tao::pq::connection& c ) {
   std::clog << "Timeout on connection " << &c << '\n';
};
connection->set_log_handler( std::move( log ) );
```

Keep the reference local to the callback. If you need another object that owns the logger, [capture a weak pointer](Connection-Pool.md#pool-wide-logging) and check whether it still exists. Capturing a local shared pointer by reference can leave a dangling reference when the callback outlives that variable.

### Incomplete callback pairs

Even when both callbacks are installed, `.before` does not guarantee a matching `.result`. The result callback reports a returned value, including an error code or a null result. If the operation throws before returning a value, taoPQ skips that result callback.

For `try_get_result()`, a busy check alone produces no `get_result` events. Each native result retrieval, including a response separator, uses the usual callbacks and reports the current time instead of a timeout deadline.

For blocking retrieval, `get_result.before` runs before taoPQ waits for input. If the final polling interval times out, `poll.result` receives that status, then `connection.timeout` and `connection.invalidated` run. The wait throws `timeout_reached` without calling `get_result.result`. If the polling function itself throws, neither `poll.result` nor `get_result.result` runs. An interrupted synchronous command then emits `connection.invalidated` before the exception reaches the caller.

If you use these callbacks for tracing or counting outstanding operations, handle unfinished work when the enclosing call throws. A logging callback that throws does not interrupt the operation.

### Connection Events

`get_result.before` and `wait` receive the effective deadline for a finite wait and the operation start time for an unlimited wait.
If the absolute deadline expires during a submission's `before` callback, taoPQ skips the native send and its `result` callback.
`poll.before` reports an unlimited interval as `-1`. A finite timeout can produce a zero interval if the deadline has already passed.

`poll.before` receives the next polling interval in milliseconds at callback entry. After the callback returns, taoPQ recalculates the interval from the original deadline before polling. Each retry uses that same deadline.

`log->connection.is_busy.before` receives the connection just before each `PQisBusy` call, including checks while waiting for a query result. `is_busy.result` receives the connection and the raw integer returned by libpq. Zero means the next native result retrieval would not block. See [Checking Status](#checking-status) for the distinction between readiness and a pending result.

The following `.before` callbacks on `log->connection` run just before the corresponding libpq call. Each receives a `const tao::pq::connection&` first. The matching `.result` callback receives the connection and the integer returned by libpq, including a zero on failure. When taoPQ rejects an operation before calling libpq, neither callback runs.

| Operation | libpq call | Additional arguments |
| --- | --- | --- |
| `send_prepare` | `PQsendPrepare` | Statement name and SQL text as `const char*` |
| `send_describe_prepared` | `PQsendDescribePrepared` | Statement name as `const char*` |
| `send_close_prepared` | `PQsendClosePrepared` | Statement name as `const char*` |
| `cancel` | `PQcancelBlocking` during COPY cleanup | None |
| `send_flush_request` | `PQsendFlushRequest` | None |
| `enter_pipeline_mode` | `PQenterPipelineMode` | None |
| `set_single_row_mode` | `PQsetSingleRowMode` | None |
| `set_chunk_mode` | `PQsetChunkedRowsMode` | Requested row count as `int` |

Public `cancel_handle::cancel()` does not invoke the connection's cancellation callbacks from the dispatching thread.

A successful `send_flush_request.result` means libpq queued a [server flush request](Transaction.md#pipeline-flush-requests). There is no corresponding result or synchronization marker.
Repeated manual entry or exit that has no effect, conflicting ownership changes and premature [sync consumption](Transaction.md#consuming-synchronization-markers) produce no native-operation log events.

When a pending response prevents query submission, prepared statement management or pipeline entry, taoPQ rejects the operation before invoking the corresponding libpq logging callbacks.

`connection.flush.result` receives the native `PQflush` status. A status of `0` means the output buffer is empty, `1` means output remains and `-1` indicates failure.
On a native I/O failure, `flush.result` receives `-1` or `consume_input.result` receives `0` before `connection.invalidated` runs. Repeated cleanup does not emit another invalidation.

A successful `send_prepare.result`, `send_describe_prepared.result`, `send_close_prepared.result` or `cancel.result` means libpq sent the request. The server's response arrives separately through `get_result.result`. Executing a prepared statement triggers `send_query_prepared`.

The SQL text and prepared names passed to `.before` callbacks are borrowed. Copy them into a `std::string` to retain them.
Leave [borrowed statement storage](Statement.md#statement-types) unchanged, even if the callback has a mutable reference to it.

### Logging Query Parameters

The `send_query.before` and `send_query_prepared.before` callbacks receive parameter buffers that are valid only during the callback. Check `values[i]` first. A null pointer represents SQL `NULL` in either format.
The send retains a [snapshot](Statement.md#dynamic-parameters) of dynamic bindings. Resetting the caller's list in a callback cannot change the pending query.

For a non-null value, `formats[i] == 0` indicates a zero-terminated text string. Ignore `lengths[i]` in this case.
This includes [string parameters](Parameter-Type-Conversion.md#string-parameters) supplied as character arrays, `char*`, `const char*`, `std::string` or `std::string_view`.
[Byte vectors and spans](Binary-Data.md#binary-parameters) also use text format. Their values contain the complete hexadecimal representation, including the `\x` prefix.
Custom binary-format values use exactly `lengths[i]` bytes and may contain embedded zeros or lack a terminator.

The [logging example](../test/integration/log.cpp) quotes text-format values and reports only byte counts for binary-format values.
Loggers following this pattern now print the contents of C++ strings, string views, byte vectors and byte spans where they previously printed byte counts. Omit or redact sensitive values before writing application logs.

### Server Notice Logging

Set `log->connection.notice` to observe [server notices and warnings](#server-notices-and-warnings) on one connection or across a pool.
The logger borrows both arguments and runs before the notice handler.

```c++
void( const tao::pq::connection&, const tao::pq::notice& )
```

### Received Notifications

Set `log->connection.notification` to observe each notification that libpq delivers to the connection. The callback has the following signature.

```c++
void( const tao::pq::connection&, const tao::pq::notification& )
```

taoPQ calls the logger once per notification, before the global and per-channel handlers, even when neither handler is registered. An exception from the logger leaves application dispatch unaffected. Copy any channel or payload data you need to keep beyond the callback.

### COPY Events

The COPY `.before` callbacks on `log->connection` receive the connection and the metadata below. They expose no row contents. Each `.result` callback receives the connection and the raw `int` return code from libpq.

| Operation | Additional `.before` argument | `.result` value |
| --- | --- | --- |
| `get_copy_data` | None | Positive byte count, `0` to retry, `-1` at end of data, `-2` on error |
| `put_copy_data` | Requested byte count for this chunk as `std::size_t` | `1` accepted, `0` to retry, `-1` on error |
| `put_copy_end` | A `bool` that is true for abort and false for normal completion | `1` accepted, `0` to retry, `-1` on error |

Each chunk and each retry produces a pair of callbacks. A large write can produce several pairs, while an empty `insert_raw()` produces none. Count bytes written only when `put_copy_data.result` reports `1`. Read counts include rows drained during cleanup. The server's final COPY status is available through `get_result.result`, even when libpq accepted the end marker successfully.

During a [COPY reader callback](Bulk-Transfer.md#reader-callbacks), trying to read, parse or cancel the same reader recursively throws `std::logic_error`.
The same applies to inserting, committing or aborting recursively during a [COPY writer callback](Bulk-Transfer.md#writer-callbacks).
Catch the exception inside the callback if you need to observe it.

### Failure and Cleanup Events

Each callback receives a const reference to the object named by its group. For example, `log->pipeline.destructor_finish_failed` receives a `const tao::pq::pipeline&`. Only use the reference during the callback.

| Callback | When it runs |
| --- | --- |
| `connection.timeout` | A wait times out or taoPQ detects absolute expiry during pending work, just before closing the connection. Submission checks emit no timeout event. |
| `connection.invalidated` | taoPQ has closed the connection after an explicit `close()`, transport failure, timeout, interrupted synchronous command, abandoned direct query or database transaction, unfinished attempt or abandoned nonblocking COPY transfer, unexpected nonblocking COPY response, uncertain commit or failed cleanup. |
| `transaction.commit_rolled_back` | PostgreSQL returns a `ROLLBACK` command tag for `COMMIT`, before `commit()` throws `tao::pq::commit_rolled_back`. |
| `transaction.commit_outcome_unknown` | taoPQ cannot determine the outcome of `COMMIT`, including when an unfinished commit attempt is abandoned before confirmation. |
| `transaction.commit_cleanup_failed` | The outcome is known, but draining the response failed or the connection did not return to idle. |
| `transaction.abandoned` | A transaction or savepoint destructor closes the connection to avoid a blocking rollback. |
| `transaction.destructor_rollback_failed` | An automatic rollback fails. |
| `pipeline.destructor_finish_failed` | The destructor cannot exit pipeline mode. |
| `table_reader.destructor_cleanup_failed` | Draining unread rows fails or the final COPY response reports a server error. |
| `table_writer.destructor_cleanup_failed` | Automatic COPY abort fails during destruction or while handling a write failure. The original write exception still propagates. |
| `large_object.destructor_close_failed` | The destructor cannot close a [large object descriptor](Large-Object.md#logging). |

Use `std::current_exception()` inside a destructor failure callback to inspect the cleanup exception. If the destructor runs during stack unwinding, the original application exception continues to propagate.

For [transaction abandonment](Transaction.md#transaction-destruction), taoPQ calls `transaction.abandoned` after `connection.invalidated` and before releasing the transaction's connection.
It uses the logger selected before invalidation, even if the invalidation callback replaces it. There is no cleanup exception or `destructor_rollback_failed` event for a skipped rollback.
An unfinished start or finish attempt has its own [cleanup rules](Transaction.md#ownership-and-recovery).

For a [top-level commit](Transaction.md#committing-a-transaction), `transaction.commit_outcome_unknown` and `transaction.commit_cleanup_failed` are mutually exclusive.
Both receive a `const tao::pq::transaction&` after `connection.invalidated` and before the transaction releases its connection.
When an unfinished attempt is abandoned, the log event reports abandonment and there may be no associated exception.
For an exception during commit, `std::current_exception()` inside `commit_outcome_unknown` gives you the original cause that taoPQ will nest in `transaction_outcome_unknown`.
Inside `commit_cleanup_failed`, it gives you the cleanup exception. The confirmed outcome still determines what the caller sees.
For example, a confirmed commit returns normally. A confirmed rollback triggers `transaction.commit_rolled_back` after `transaction.commit_cleanup_failed`, then throws `tao::pq::commit_rolled_back`.

Invalidation is reported once per connection. A timeout during automatic writer abort emits `connection.timeout`, `connection.invalidated`, then `table_writer.destructor_cleanup_failed`. An explicit [`writer.abort()`](Bulk-Transfer.md#aborting-copy-and-handling-errors) emits the first two events and propagates the timeout to the caller.
A reader or writer that consumes a complete error response can report a cleanup failure while leaving the connection open. Normal connection destruction and pool eviction do not emit `connection.invalidated`.

## Customizable `poll()`-callback

The default implementation for polling uses `poll()` or `WSAPoll()`, depending on your system.
This callback can be customized to support other I/O frameworks, e.g. Boost.Asio.

The callback receives `-1` for unlimited waiting and `0` for a nonblocking check.
taoPQ rounds positive remaining durations up to whole milliseconds and caps each polling interval at `INT_MAX` milliseconds.
If a capped interval returns `poll::status::timeout` while time remains, taoPQ polls again. Each attempt produces its own `poll.before` and `poll.result` events.
Otherwise, returning `poll::status::timeout` ends the wait, including when a custom callback reports a timeout during an unlimited wait.
Return `poll::status::again` to retry an interrupted poll.
If the callback returns an unknown `poll::status`, taoPQ throws `std::invalid_argument` and skips the `poll.result` log event.
The same recovery rules apply as when the callback throws. For example, after an interrupted `get_result()` on a manually sent query, you can reset the callback and call `get_result()` again on the same transaction.

`poll_callback()` returns a const reference to the polling callback. [Copy the function](#callback-getter-ownership) to keep the current callback after replacement, reset or destruction of the connection.

```c++
auto poll_callback() const noexcept
   -> const std::function< tao::pq::poll::callback >&;
```

Use `set_poll_callback()` to replace the callback.

```c++
void set_poll_callback( std::function< tao::pq::poll::callback > poll_cb );
void reset_poll_callback();
```

An empty `std::function` restores the built-in poller. These calls are equivalent, including on a connection borrowed from a pool with a custom default.

```c++
connection->reset_poll_callback();
connection->set_poll_callback( {} );
connection->set_poll_callback( nullptr );
```

The connection stores the supplied function by value and calls the same object on each poll, preserving mutable state.
While taoPQ is calling it, any attempt to replace or reset it on that connection throws `std::logic_error` without changing the registration. This includes passing an empty callback.
Replacement is allowed again after the callback returns or throws. Changes on a borrowed connection leave the [pool default](Connection-Pool.md#customizable-poll-callback) unchanged.
Calling a function borrowed from `poll_callback()` yourself bypasses taoPQ's invocation guards. Keep the connection alive and the registration unchanged during that call or invoke a copy.

**Migration.** Previously an empty registration could cause `std::bad_function_call` on a later socket wait. A reset now allows normal blocking waits. Use the [nonblocking APIs](#event-loop) when the application must control all waiting.

## Underlying Connection Pointer

If you need to access the underlying raw connection pointer from `libpq`, you can call the `underlying_raw_ptr()`-method.

```c++
auto tao::pq::connection::underlying_raw_ptr() noexcept -> PGconn*;
auto tao::pq::connection::underlying_raw_ptr() const noexcept -> const PGconn*;
```

The pointer is borrowed. Keep the connection alive and open while using it, and never call `PQfinish()` on it.
Use taoPQ throughout a [pipeline](Transaction.md#pipeline-mode). Changing mode, submitting commands or syncs, or reading results directly through libpq bypasses taoPQ's tracking and can leave the two out of sync.
taoPQ enables libpq's nonblocking mode on every connection and relies on it even for synchronous operations.
If native code disables it, restore it with `PQsetnonblocking(ptr, 1)` and check for a zero return value before resuming taoPQ operations.
If restoration fails, close the connection. In blocking mode, libpq can wait for output without invoking taoPQ's polling callback.

taoPQ does not check the mode before each operation. The [connection pool](Connection-Pool.md#reuse-checks) discards connections left in blocking mode on return.

### Native protocol tracing

For low-level protocol debugging, call [libpq's tracing functions](https://www.postgresql.org/docs/17/libpq-control.html#LIBPQ-PQTRACE) directly.
This example uses a dedicated connection and a stream that outlives it. If execution throws, unwinding destroys the connection while the stream is still valid.

```c++
#include <cstdio>
#include <string>

#include <tao/pq.hpp>

void trace_example( const std::string& info )
{
   const auto conn = tao::pq::connection::create( info );
   PQtrace( conn->underlying_raw_ptr(), stderr );
   PQsetTraceFlags( conn->underlying_raw_ptr(), PQTRACE_SUPPRESS_TIMESTAMPS );
   conn->execute( "SELECT 42" );
   PQuntrace( conn->underlying_raw_ptr() );
}
```

* libpq borrows the `FILE*`. Keep it open until tracing stops or the native connection is destroyed. Reacquire the native pointer after any operation that could close the connection and check for null before calling `PQuntrace()` on cleanup.
* Prefer a dedicated connection. Native tracing can persist across pool checkouts. If tracing a borrowed connection, disable it before returning the checkout on every exit path, including exceptions.
* Set flags after `PQtrace()`. `PQTRACE_REGRESS_MODE` hides some variable fields for test comparisons. Traces can still include SQL, parameters and returned data. Limit access and retention.
* Trace output can block even when the connection uses nonblocking I/O. Use [taoPQ logging](#logging) for application-level events.
* **Windows** — libpq and the application must use compatible C runtimes and build flags, including debug/release, threading and static/dynamic linkage. Passing an incompatible `FILE*` can crash the process. Avoid native tracing if compatibility is uncertain.

## Error Messages

`error_message()` copies the current libpq diagnostic, preserving its formatting and any trailing newline.

```c++
auto tao::pq::connection::error_message() const -> std::string;
```

The returned string remains valid across further commands, pool return and connection destruction. Copying can throw an allocation exception.
An existing native connection can still supply a diagnostic when `is_open()` is false. If no diagnostic is available or taoPQ has released the native connection, the result is empty.
After a transport failure, use the exception's `what()` message. The exception owns its diagnostic independently of the closed connection.

**Migration.** Rebuild dependent code for the new return type. Replace a saved `const char*` with `const auto message = connection->error_message();`.
Use `message.c_str()` while that string is alive when passing the text to a C API. A pointer or view into a temporary string expires at the end of the expression.
For direct access to libpq's borrowed buffer, use `PQerrorMessage()` with a valid `underlying_raw_ptr()` and copy the text before any further connection operation.

### Error verbosity and context

Configure how libpq formats future SQL errors and [server notices](#server-notices-and-warnings) on this connection.

```c++
connection->set_error_verbosity( tao::pq::error_verbosity::verbose );
connection->set_error_context_visibility( tao::pq::error_context_visibility::always );
```

| `error_verbosity` | Formatted message |
|---|---|
| `terse` | Severity, primary text and position when available |
| `default_verbosity` (default) | Also includes available detail, hint and visible context |
| `verbose` | Includes additional diagnostics such as SQLSTATE and source location |
| `sqlstate` | Severity and SQLSTATE, falling back to terse output if no code is available |

`error_context_visibility::errors` (default) shows available context for errors. Use `always` to include notices and warnings, or `never` to omit context.
Both `terse` and `sqlstate` omit context regardless of this setting.

The settings affect formatted messages such as `sql_error::what()` and `notice::message`. SQLSTATE mapping and structured diagnostics are independent of these settings.
Existing exceptions and notices keep their messages. An invalid enum value throws `std::invalid_argument` and leaves the previous setting intact.

`error_verbosity()` and `error_context_visibility()` report the settings tracked by taoPQ, including after the connection closes.
Calling native libpq setters directly bypasses this tracking.
Use `reset_error_verbosity()` and `reset_error_context_visibility()` to restore the defaults independently.
The [connection pool](Connection-Pool.md#callback-ownership) restores both defaults before the first checkout and on return.

---

This document is part of [taoPQ](https://github.com/taocpp/taopq).

Copyright (c) 2021-2026 Daniel Frey and Dr. Colin Hirsch<br>
Distributed under the Boost Software License, Version 1.0<br>
See accompanying file [LICENSE_1_0.txt](../LICENSE_1_0.txt) or copy at https://www.boost.org/LICENSE_1_0.txt
