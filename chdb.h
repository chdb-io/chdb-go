#pragma once

#ifdef __cplusplus
#include <cstddef>
#include <cstdint>
extern "C" {
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

// On Windows, link the import library that comes with libchdb.dll (chdb.lib for MSVC, libchdb.dll.a for
// MinGW) or load the DLL at run time. CHDB_BUILDING_LIBRARY is for chDB's own build, which lists its
// exports in a .def file.
#if defined(_WIN32)
#    if defined(CHDB_BUILDING_LIBRARY)
#        define CHDB_EXPORT
#    else
#        define CHDB_EXPORT __declspec(dllimport)
#    endif
#else
#    define CHDB_EXPORT __attribute__((visibility("default")))
#endif

#define CHDB_VERSION "26.12.1-rc.1"

/**
 * CHDB_VERSION as an integer, major * 10000 + minor * 100 + patch, for compile-time
 * checks such as #if CHDB_VERSION_NUMBER >= 270100. A suffix like -rc.2 is left out.
 * Headers up to v26.12.0 do not define it, and #if reads an undefined macro as 0.
 */
#define CHDB_VERSION_NUMBER 261201

/**
 * Returns the version of the linked chDB library.
 * @return Null-terminated version string, e.g. "26.12.0"
 */
CHDB_EXPORT const char * chdb_version(void);

/**
 * Returns the version of the embedded ClickHouse engine without starting it.
 * @return Null-terminated engine version string, e.g. "26.11.1.1"
 */
CHDB_EXPORT const char * chdb_engine_version(void);

#ifndef CHDB_NO_DEPRECATED
// WARNING: The following structs are deprecated and will be removed in a future version.
struct local_result
{
    /// buf is NOT NUL-terminated: len is the only length. Treating buf as a C string
    /// (printf("%s"), strlen) reads past the end of the buffer.
    char * buf;
    size_t len;
    void * _vec; // std::vector<char> *, for freeing
    double elapsed;
    uint64_t rows_read;
    uint64_t bytes_read;
};

#ifdef __cplusplus
struct local_result_v2
{
    char * buf = nullptr;
    size_t len = 0;
    void * _vec = nullptr; // std::vector<char> *, for freeing
    double elapsed = 0.0;
    uint64_t rows_read = 0;
    uint64_t bytes_read = 0;
    char * error_message = nullptr;
};
#else
struct local_result_v2
{
    char * buf;
    size_t len;
    void * _vec; // std::vector<char> *, for freeing
    double elapsed;
    uint64_t rows_read;
    uint64_t bytes_read;
    char * error_message;
};
#endif

/**
 * Connection structure for chDB
 * Contains EmbeddedSession instance and connection state
 */
struct chdb_conn
{
    void * server; /* EmbeddedSession instance */
    bool connected; /* Connection state flag */
};

typedef struct
{
	void * internal_data;
} chdb_streaming_result;

#endif

// Return state enumeration for chDB API functions
typedef enum chdb_state
{
    CHDBSuccess = 0,
    CHDBError = 1
} chdb_state;

// What a statement does to state that outlives it, as decided by the
// ClickHouse parser -- see chdb_classify_query_n().
//
// The classes answer two questions a caller replaying statements has to keep
// apart: does this change anything that outlives the statement, and would
// `BACKUP DATABASE <db>` carry the change?
//
//                            outlives it?   `BACKUP DATABASE` carries it?
//   READ_ONLY                     no              --
//   MUTATING                      yes             yes
//   MUTATING_GLOBAL               yes             NO
//   CONTROL                    session only, or not replayable at all
//
// MUTATING_GLOBAL is the class that catches people out. `CREATE FUNCTION`,
// `CREATE USER` and a named collection all change something real and are
// worth replaying, but they live beside the databases rather than inside one,
// so a checkpoint of the database does not hold them. A caller that files
// them with the MUTATING statements and later checkpoints loses them without
// an error -- the failure surfaces much later, somewhere else. Keep them
// where a checkpoint cannot truncate them.
//
// Values ascend by how restricted the statement is, so a batch of statements
// classifies as the maximum over its members.
typedef enum chdb_query_class
{
    // SELECT, SHOW, DESCRIBE, EXPLAIN, EXISTS, CHECK: leaves no trace.
    CHDB_QUERY_READ_ONLY = 0,
    // INSERT, CREATE, ALTER, DROP, TRUNCATE, RENAME, UPDATE, DELETE, OPTIMIZE:
    // changes a database, and `BACKUP DATABASE` captures the change.
    CHDB_QUERY_MUTATING = 1,
    // Global UDFs, named collections, workloads, resources, access management,
    // and writes into the `system` database: persistent, replayable, and
    // outside every database a checkpoint could capture.
    CHDB_QUERY_MUTATING_GLOBAL = 2,
    // USE, SET, ATTACH, DETACH, SYSTEM, BACKUP, RESTORE, KILL, transaction
    // control, and statements writing outside the engine altogether
    // (INTO OUTFILE, INSERT INTO FUNCTION): either session-scoped, so
    // replaying makes no sense, or not something a caller should be issuing
    // through a managed connection at all.
    CHDB_QUERY_CONTROL = 3,
    // Did not parse, or parsed into a statement this version does not classify.
    // Callers gating writes on the class must treat it as a refusal.
    CHDB_QUERY_UNKNOWN = 4
} chdb_query_class;

// Facts about a statement beyond its class -- see chdb_classify_query_n().
typedef enum chdb_query_analysis_flag
{
    // The text carries a credential: a named collection's key, a password, an
    // access key handed to a table function. Never set when the class is
    // UNKNOWN, since nothing was proven about text that did not parse.
    CHDB_QUERY_HAS_SECRETS = 1u << 0,
    // Every persistent write the statement performs lands in the database the
    // caller named. Set only when that can be proven: an unqualified name is
    // resolved through the connection's current database first, and any write
    // to another database, to `system`, to a table function, or to a file
    // clears it. A statement that writes nothing sets it vacuously.
    CHDB_QUERY_WRITES_ONLY_TARGET_DATABASE = 1u << 1,
    // The statement creates, drops or renames a database rather than acting
    // inside one. That is a change to the container, which a caller managing
    // an object per database has to handle itself rather than log.
    CHDB_QUERY_CHANGES_DATABASE_LIFECYCLE = 1u << 2
} chdb_query_analysis_flag;

// What chdb_classify_query_n() reports. Versioned by size: set struct_size to
// sizeof the struct you compiled against, and a newer engine will fill only
// the fields you have room for.
typedef struct chdb_query_analysis_v1
{
    uint32_t struct_size;      // caller sets to sizeof(chdb_query_analysis_v1)
    uint32_t statement_count;  // executable statements; PARALLEL WITH arms count
    uint32_t flags;            // chdb_query_analysis_flag, OR-ed
    uint32_t query_class;      // chdb_query_class, as a fixed-width ABI field
} chdb_query_analysis_v1;

// Opaque handle for query results.
// Internal data structure managed by chDB implementation.
// Users should only interact through API functions.
typedef struct chdb_result_
{
	void * internal_data;
} chdb_result;

// Database instance handle owning an isolated `:memory:` namespace or a
// mounted persistent directory path on the process-wide embedded engine.
// Internal data structure managed by chDB implementation.
// Users should only interact through API functions.
typedef struct chdb_database_
{
	void * internal_data;
} * chdb_database;

// Connection handle wrapping database session state.
// Internal data structure managed by chDB implementation.
// Users should only interact through API functions.
typedef struct chdb_connection_
{
	void * internal_data;
} * chdb_connection;

// Options for opening a `chdb_database` via `chdb_open()`.
// Pass NULL for defaults. Set `struct_size` to `sizeof(chdb_open_options)` (0 is
// also accepted as `sizeof(chdb_open_options)` for zero-initialized structs).
typedef struct chdb_open_options
{
	uint32_t struct_size;
	int read_only;             // non-zero makes every connection on this handle read-only (readonly=2)
	int argc;                  // optional startup/config options count
	const char * const * argv; // optional CLI-style "--key=value" arguments
} chdb_open_options;

// Options for opening a `chdb_connection` on an open `chdb_database` via
// `chdb_connect_database()`. Pass NULL for defaults.
typedef struct chdb_connect_options
{
	uint32_t struct_size;
	int read_only;             // non-zero sets readonly=2 on this connection; argv cannot lift it
	int argc;                  // optional per-connection query-setting options count
	const char * const * argv; // optional CLI-style "--<setting>=<value>" arguments
} chdb_connect_options;

// Holds an arrow array stream.
typedef struct chdb_arrow_stream_
{
	void * internal_data;
} * chdb_arrow_stream;

// Holds an arrow schema.
typedef struct chdb_arrow_schema_
{
	void * internal_data;
} * chdb_arrow_schema;

// Holds an arrow array.
typedef struct chdb_arrow_array_
{
	void * internal_data;
} * chdb_arrow_array;

// Opaque handle for a streaming INSERT (chdb_stream_insert family).
// Internal data structure managed by chDB implementation.
// Users should only interact through API functions.
typedef struct chdb_insert_stream_
{
	void * internal_data;
} * chdb_insert_stream;

#ifndef CHDB_NO_DEPRECATED
// WARNING: The following interfaces are deprecated and will be removed in a future version.
CHDB_EXPORT struct local_result * query_stable(int argc, char ** argv);
CHDB_EXPORT void free_result(struct local_result * result);

CHDB_EXPORT struct local_result_v2 * query_stable_v2(int argc, char ** argv);
CHDB_EXPORT void free_result_v2(struct local_result_v2 * result);

/**
 * Creates a new chDB connection.
 *
 * The engine uses one storage path per process: multiple connections to that
 * same path may be open at once. Connecting with a different path requires
 * closing all existing connections first, which shuts the engine down and
 * boots a new one.
 *
 * Keep at least one connection open for as long as the host needs chDB. The
 * engine is meant to start once per process: repeatedly closing the last
 * connection and reconnecting puts it through a full shutdown and boot each
 * time, and doing that many times in one process is known to corrupt the
 * process allocator on macOS and abort -- either in the engine's own teardown
 * or at some unrelated allocation afterwards. A host that pools connections
 * should hold one outside the pool rather than let the pool empty and
 * reconnect on the next request: an idle timeout or a maximum-lifetime policy
 * that retires the last connection puts it on that path with no indication.
 *
 * Arguments naming a ClickHouse query-level setting (--<setting>=<value>,
 * e.g. --max_threads=4 or --output_format_json_quote_denormals=1) apply to
 * this connection only, exactly as if it had executed SET <setting> = <value>:
 * concurrent connections to the same path each keep their own settings.
 * An invalid value for a known setting fails the connection. Server-level
 * options (--path=..., --user_scripts_path=..., logging options, ...) are consumed by
 * the connection that boots the engine and ignored afterwards.
 *
 * @param argc Number of command-line arguments
 * @param argv Command-line arguments array (--path=<db_path> to specify database location)
 * @return Pointer to connection pointer, or NULL on failure
 * @note Default path is ":memory:" if not specified
 */
CHDB_EXPORT struct chdb_conn ** connect_chdb(int argc, char ** argv);

/**
 * Closes an existing chDB connection and cleans up resources.
 * Thread-safe function that handles connection shutdown and cleanup.
 *
 * Closing the last open connection shuts the engine down. See chdb_connect()
 * for why a host should not do that until it is finished with chDB.
 *
 * @param conn Pointer to connection pointer to close
 */
CHDB_EXPORT void close_conn(struct chdb_conn ** conn);

/**
 * Executes a query on the given connection.
 * Thread-safe function that handles query execution in a separate thread.
 *
 * @param conn Connection to execute query on
 * @param query SQL query string to execute
 * @param format Output format string (e.g., "CSV", default format)
 * @return Query result structure containing output or error message
 * @note Returns error result if connection is invalid or closed
 */
CHDB_EXPORT struct local_result_v2 * query_conn(struct chdb_conn * conn, const char * query, const char * format);

/**
 * Executes a query on the given connection with explicit length parameters.
 * @brief Thread-safe query execution with binary-safe string handling
 * @param conn Connection to execute query on
 * @param query SQL query string to execute (may contain null bytes)
 * @param query_len Length of query string in bytes
 * @param format Output format string (e.g., "CSV", default format)
 * @param format_len Length of format string in bytes
 * @return Query result structure containing output or error message
 * @note Returns error result if connection is invalid or closed
 * @note This function is binary-safe and can handle queries containing null bytes
 */
CHDB_EXPORT struct local_result_v2 *
query_conn_n(struct chdb_conn * conn, const char * query, size_t query_len, const char * format, size_t format_len);

/**
 * Executes a streaming query on the given connection.
 * @brief Initializes streaming query execution and returns result handle
 * @param conn Connection to execute query on
 * @param query SQL query string to execute
 * @param format Output format string (e.g. "CSV", default format)
 * @return Streaming result handle containing query state or error message
 * @note Returns error result if connection is invalid or closed
 */
CHDB_EXPORT chdb_streaming_result * query_conn_streaming(struct chdb_conn * conn, const char * query, const char * format);

/**
 * Executes a streaming query on the given connection with explicit length parameters.
 * @brief Initializes streaming query execution with binary-safe string handling
 * @param conn Connection to execute query on
 * @param query SQL query string to execute (may contain null bytes)
 * @param query_len Length of query string in bytes
 * @param format Output format string (e.g., "CSV", default format)
 * @param format_len Length of format string in bytes
 * @return Streaming result handle containing query state or error message
 * @note Returns error result if connection is invalid or closed
 * @note This function is binary-safe and can handle queries containing null bytes
 * @note Use chdb_streaming_fetch_result() to retrieve data chunks from the streaming query
 */
CHDB_EXPORT chdb_streaming_result *
query_conn_streaming_n(struct chdb_conn * conn, const char * query, size_t query_len, const char * format, size_t format_len);

/**
 * Retrieves error message from streaming result.
 * @brief Gets error message associated with streaming query execution
 * @param result Streaming result handle from query_conn_streaming()
 * @return Null-terminated error message string, or NULL if no error occurred
 */
CHDB_EXPORT const char * chdb_streaming_result_error(chdb_streaming_result * result);

/**
 * Fetches next chunk of streaming results.
 * @brief Iterates through streaming query results
 * @param conn Active connection handle
 * @param result Streaming result handle from query_conn_streaming()
 * @return Materialized result chunk with data
 * @note Returns empty result when stream ends
 * @note Fetching past the natural end of the stream is safe and idempotent:
 *       every further call returns a fresh empty, non-error result. Fetching
 *       after chdb_streaming_cancel_query() or after a mid-stream error still
 *       returns an error result.
 * @note Multiple streaming handles and read queries may coexist on one
 *       connection, but fetches (and cancel) on any single streaming handle
 *       must be serialized by the caller — do not fetch the same stream from
 *       multiple threads concurrently.
 */
CHDB_EXPORT struct local_result_v2 * chdb_streaming_fetch_result(struct chdb_conn * conn, chdb_streaming_result * result);

/**
 * Cancels ongoing streaming query.
 * @brief Aborts streaming query execution and cleans up resources
 * @param conn Active connection handle
 * @param result Streaming result handle to cancel
 */
CHDB_EXPORT void chdb_streaming_cancel_query(struct chdb_conn * conn, chdb_streaming_result * result);

/**
 * Releases resources associated with streaming result.
 * @brief Destroys streaming result handle and frees allocated memory
 * @param result Streaming result handle to destroy
 * @warning Must be called even if query was finished or canceled
 */
 CHDB_EXPORT void chdb_destroy_result(chdb_streaming_result * result);

#endif

/**
 * Opens a chDB database instance handle (`chdb_database`).
 *
 * Multiple `chdb_database` instances — including independent `:memory:`
 * databases and distinct persistent directory paths (`/dir/A`, `/dir/B`, ...) —
 * may coexist simultaneously in the same process on top of a single shared
 * embedded ClickHouse engine and `DatabaseCatalog`:
 *
 * - Passing `NULL`, `""`, or `":memory:"` for `path` creates a private,
 *   zero-disk `DatabaseMemory` namespace (`__chdb_ns_<id>__`). Multiple
 *   connections opened from that `chdb_database` via `chdb_connect_database()`
 *   share its in-memory databases, while separate `chdb_open(":memory:", ...)`
 *   handles are completely isolated and drop all tables on close.
 * - Passing a filesystem directory path mounts (or joins an already-mounted
 *   in-process) persistent database directory backed by its own `StatusFile`
 *   lock (`<path>/status`), `DiskLocal`, and `DatabaseAtomic` catalog namespace.
 *
 * @param path Database path (`NULL`, `""`, `":memory:"`, or directory path)
 * @param opts Optional open options (`read_only`, CLI `--key=value` args), or NULL
 * @param out_db Out-parameter receiving the opened handle (`NULL` on failure)
 * @return CHDBSuccess on success, CHDBError on invalid arguments, lock conflict,
 *         or engine initialization failure
 */
CHDB_EXPORT chdb_state chdb_open(const char * path, const chdb_open_options * opts, chdb_database * out_db);

/**
 * Closes a `chdb_database` handle and sets `*db = NULL`.
 *
 * Safe and idempotent on `NULL` or an already-closed handle. If connections
 * created from this database are still open, the underlying catalog namespace
 * and `<path>/status` lock stay alive until the last connection closes.
 *
 * @param db Address of the `chdb_database` handle to close
 */
CHDB_EXPORT void chdb_close_database(chdb_database * db);

/**
 * Creates a lightweight session connection (`chdb_connection`) attached to an
 * open `chdb_database`.
 *
 * Close the returned connection with `chdb_close_conn(&conn)`. Connections on
 * the same `chdb_database` share its database namespace while keeping isolated
 * session settings (`SET`), `USE` current database, temporary tables, Arrow
 * stream registrations, and `chdb_interrupt()` cancellation state.
 *
 * @param db Open `chdb_database` handle
 * @param opts Optional per-connection options (`read_only`, `--<setting>=<val>`,
 *             `--restrict_local_filesystem_access[=1]`), or NULL
 * @param out_conn Out-parameter receiving the new `chdb_connection` (`NULL` on failure)
 * @return CHDBSuccess on success, CHDBError if `db` is NULL/closed or options are invalid
 */
CHDB_EXPORT chdb_state chdb_connect_database(chdb_database db, const chdb_connect_options * opts, chdb_connection * out_conn);

/**
 * Creates a new chDB connection.
 *
 * Multiple persistent paths (`--path=/dir/A`, `--path=/dir/B`) and `:memory:`
 * connections may be open simultaneously in the same process, sharing a single
 * embedded engine. Legacy `chdb_connect` calls without `--path` (or with
 * `--path=:memory:`) share the process's default `:memory:` namespace while at
 * least one such connection remains open (pass `--shared=0` or use `chdb_open`
 * for an isolated `:memory:` namespace).
 *
 * Keep at least one database or connection open for as long as the host needs
 * chDB. The engine is meant to start once per process: repeatedly closing the last
 * handle and reconnecting puts it through a full shutdown and boot each
 * time, and doing that many times in one process is known to corrupt the
 * process allocator on macOS and abort -- either in the engine's own teardown
 * or at some unrelated allocation afterwards. A host that pools connections
 * should hold a `chdb_database` (or spare connection) outside the pool rather
 * than let the engine empty and reboot on the next request.
 *
 * The engine does not survive fork(). Once it has started in a process, a
 * child that process forks cannot use chDB: in the child chdb_connect returns
 * NULL and every call that would reach the engine fails at once, with an error
 * that names fork where the call reports one, without touching the engine's
 * locks or threads; closing or destroying inherited handles abandons them so
 * that the child can exit. Fork before the first connection, or start a fresh
 * process (posix_spawn, or Python's "spawn" or "forkserver" start methods) and
 * connect there.
 *
 * Arguments naming a ClickHouse query-level setting (--<setting>=<value>,
 * e.g. --max_threads=4 or --output_format_json_quote_denormals=1) apply to
 * this connection only, exactly as if it had executed SET <setting> = <value>:
 * concurrent connections to the same path each keep their own settings.
 * An invalid value for a known setting fails the connection. Server-level
 * options (--path=..., --user_scripts_path=..., logging options, ...) are consumed by
 * the connection that boots the engine and ignored afterwards.
 *
 * --restrict_local_filesystem_access[=1] denies this connection's SQL the
 * local files and programs it reaches through: file(), url('file://...'),
 * filesystem(), INTO OUTFILE, FROM INFILE, file descriptors, SQLite, ODBC,
 * JDBC and local data lakes, schema and template files outside
 * format_schema_path, executable functions and engines, dictionaries with a
 * FILE, EXECUTABLE, EXECUTABLE_POOL, LIBRARY, ODBC, JDBC or YAMLREGEXPTREE
 * source or an SSD_CACHE layout, custom disks, BACKUP and RESTORE on File or
 * Disk, Backup databases, restoring tables on such engines, and SYSTEM
 * SHUTDOWN and KILL. The engine's own files (metadata, temporary data,
 * caches), the credential files cloud clients load, and BACKUP and RESTORE on
 * object storage keep working. Queries run as the user
 * chdb_restricted_local_filesystem, a copy of default with the grants of its
 * roles and its row policies and quotas; a CLICKHOUSE dictionary source runs
 * as that user too. The option is fixed for the connection's lifetime and
 * covers every query function on it; no SET, SETTINGS or chdb_set() lifts it.
 *
 * It is not a sandbox. Tables and SQL SECURITY DEFINER views that another
 * connection created keep the access they were created with, and client
 * libraries of network sources read the local files their own options name
 * (e.g. TLS certificates). chdb_get(conn, "restrict_local_filesystem_access")
 * returns "1" when the option is in force; versions without the option
 * return NULL. An invalid value, or an engine that cannot set up the
 * restriction, fails the connection.
 *
 * --user=<name> and --password=<password> log the connection in as that user
 * of the users file (default when only --password is given). An unknown user
 * or a wrong password fails the connection rather than falling back to
 * default, and query-level settings among the arguments must satisfy the
 * user's settings constraints. Without either argument the connection runs as
 * default. Neither can be combined with --restrict_local_filesystem_access.
 * Versions without these arguments ignore them; SELECT currentUser() returns
 * the connection's user.
 *
 * @param argc Number of command-line arguments
 * @param argv Command-line arguments array (--path=<db_path> to specify database location)
 * @return Pointer to connection pointer, or NULL on failure
 * @note Default path is ":memory:" if not specified
 */
CHDB_EXPORT chdb_connection * chdb_connect(int argc, char ** argv);

/**
 * Closes an existing chDB connection and cleans up resources.
 * Thread-safe function that handles connection shutdown and cleanup.
 *
 * Closing the last open connection shuts the engine down. See chdb_connect()
 * for why a host should not do that until it is finished with chDB.
 *
 * @param conn Pointer to connection pointer to close
 */
 CHDB_EXPORT void chdb_close_conn(chdb_connection * conn);

/**
 * Interrupts any in-flight queries or active streams on the given connection.
 *
 * Non-blocking and safe to call from any thread (including watchdog timers or
 * signal-relay threads) without acquiring the connection's query execution
 * locks: active queries observe cancellation via `QueryStatus::cancelQuery`
 * and finish with `QUERY_WAS_CANCELLED` (code 394).
 *
 * Calling `chdb_interrupt` on a NULL, idle, or already-closed connection is a
 * safe no-op.
 *
 * @param conn Connection whose active operations should be interrupted
 */
CHDB_EXPORT void chdb_interrupt(chdb_connection conn);

/**
 * Executes a query on the given connection.
 * Thread-safe function that handles query execution in a separate thread.
 *
 * @param conn Connection to execute query on
 * @param query SQL query string to execute
 * @param format Output format string (e.g., "CSV", default format)
 * @return Query result structure containing output or error message
 * @note Returns error result if connection is invalid or closed
 */
CHDB_EXPORT chdb_result * chdb_query(chdb_connection conn, const char * query, const char * format);

/**
 * Executes a query on the given connection with explicit length parameters.
 * @brief Thread-safe query execution with binary-safe string handling
 * @param conn Connection to execute query on
 * @param query SQL query string to execute (may contain null bytes)
 * @param query_len Length of query string in bytes
 * @param format Output format string (e.g., "CSV", default format)
 * @param format_len Length of format string in bytes
 * @return Query result structure containing output or error message
 * @note Returns error result if connection is invalid or closed
 * @note This function is binary-safe and can handle queries containing null bytes
 * @note Use chdb_result_* functions to access result data and metadata
 */
CHDB_EXPORT chdb_result * chdb_query_n(chdb_connection conn, const char * query, size_t query_len, const char * format, size_t format_len);

/**
 * @brief Execute a query with command-line interface
 * @param argc Argument count (same as main()'s argc)
 * @param argv Argument vector (same as main()'s argv)
 * @return Query result structure containing output or error message
 */
CHDB_EXPORT chdb_result * chdb_query_cmdline(int argc, char ** argv);

/**
 * Executes a streaming query on the given connection.
 * @brief Initializes streaming query execution and returns result handle
 * @param conn Connection to execute query on
 * @param query SQL query string to execute
 * @param format Output format string (e.g. "CSV", default format)
 * @return Streaming result handle containing query state or error message
 * @note Returns error result if connection is invalid or closed
 */
CHDB_EXPORT chdb_result * chdb_stream_query(chdb_connection conn, const char * query, const char * format);

/**
 * Executes a streaming query with explicit string lengths (binary-safe).
 * @brief Initializes streaming query execution with specified buffer lengths
 * @param conn Connection to execute query on
 * @param query SQL query buffer (may contain null bytes)
 * @param query_len Length of query buffer in bytes
 * @param format Output format buffer (may contain null bytes)
 * @param format_len Length of format buffer in bytes
 * @return Streaming result handle containing query state or error message
 * @note Strings do not need to be null-terminated
 * @note Use this function when dealing with queries/formats containing null bytes
 */
CHDB_EXPORT chdb_result *
chdb_stream_query_n(chdb_connection conn, const char * query, size_t query_len, const char * format, size_t format_len);

/**
 * Executes a query with server-side named parameter binding.
 * @brief Binds {name:Type} placeholders before query execution; values are NOT interpolated into SQL.
 * @param conn Connection to execute query on
 * @param query SQL query string (NUL-terminated, e.g. "SELECT {x:Int64} AS v")
 * @param format Output format string (e.g. "CSV", "JSON")
 * @param param_names Array of param_count NUL-terminated parameter names (must match {name:Type} placeholders)
 * @param param_values Array of param_count NUL-terminated parameter values
 * @param param_count Number of name/value pairs in the arrays
 * @return Query result structure containing output or error message
 * @note Parameter values are passed to the engine as strings; the engine resolves the type from the
 *       {name:Type} placeholder. This avoids SQL injection (no string interpolation) and enables
 *       server-side query-plan caching.
 * @note On duplicate parameter names, the last value wins (NameToNameMap semantics).
 * @note Parameters are scoped to this single call and cleared on return (RAII).
 * @note Use chdb_query_with_params_n for binary-safe values containing NUL bytes.
 */
CHDB_EXPORT chdb_result * chdb_query_with_params(
    chdb_connection conn,
    const char * query,
    const char * format,
    const char * const * param_names,
    const char * const * param_values,
    size_t param_count);

/**
 * Executes a query with server-side named parameter binding and explicit string lengths.
 * @brief Binary-safe variant of chdb_query_with_params() — values may contain NUL bytes.
 * @param conn Connection to execute query on
 * @param query SQL query buffer (may contain NUL bytes)
 * @param query_len Length of query buffer in bytes
 * @param format Output format buffer (may contain NUL bytes)
 * @param format_len Length of format buffer in bytes
 * @param param_names Array of param_count parameter names (each name_lens[i] bytes long)
 * @param param_name_lens Array of param_count byte lengths for param_names
 * @param param_values Array of param_count parameter value buffers (each value_lens[i] bytes long)
 * @param param_value_lens Array of param_count byte lengths for param_values
 * @param param_count Number of name/value pairs
 * @return Query result structure containing output or error message
 * @note Strings do not need to be NUL-terminated.
 */
CHDB_EXPORT chdb_result * chdb_query_with_params_n(
    chdb_connection conn,
    const char * query,
    size_t query_len,
    const char * format,
    size_t format_len,
    const char * const * param_names,
    const size_t * param_name_lens,
    const char * const * param_values,
    const size_t * param_value_lens,
    size_t param_count);

/**
 * Executes a streaming query with server-side named parameter binding.
 * @brief Initializes streaming query execution with parameter binding.
 * @param conn Connection to execute query on
 * @param query SQL query string (NUL-terminated)
 * @param format Output format string (e.g. "CSV", "JSON")
 * @param param_names Array of param_count NUL-terminated parameter names
 * @param param_values Array of param_count NUL-terminated parameter values
 * @param param_count Number of name/value pairs
 * @return Streaming result handle containing query state or error message
 * @note Parameters are bound on the connection before streaming starts and cleared once the
 *       streaming initialization returns (the engine has already captured the parameter values).
 */
CHDB_EXPORT chdb_result * chdb_stream_query_with_params(
    chdb_connection conn,
    const char * query,
    const char * format,
    const char * const * param_names,
    const char * const * param_values,
    size_t param_count);

/**
 * Executes a streaming query with server-side named parameter binding and explicit string lengths.
 * @brief Binary-safe variant of chdb_stream_query_with_params().
 * @param conn Connection to execute query on
 * @param query SQL query buffer (may contain NUL bytes)
 * @param query_len Length of query buffer in bytes
 * @param format Output format buffer (may contain NUL bytes)
 * @param format_len Length of format buffer in bytes
 * @param param_names Array of param_count parameter names
 * @param param_name_lens Array of param_count byte lengths for param_names
 * @param param_values Array of param_count parameter value buffers
 * @param param_value_lens Array of param_count byte lengths for param_values
 * @param param_count Number of name/value pairs
 * @return Streaming result handle containing query state or error message
 */
CHDB_EXPORT chdb_result * chdb_stream_query_with_params_n(
    chdb_connection conn,
    const char * query,
    size_t query_len,
    const char * format,
    size_t format_len,
    const char * const * param_names,
    const size_t * param_name_lens,
    const char * const * param_values,
    const size_t * param_value_lens,
    size_t param_count);

/**
 * Fetches next chunk of streaming results.
 * @brief Iterates through streaming query results
 * @param conn Active connection handle
 * @param result Streaming result handle from query_conn_streaming()
 * @return Materialized result chunk with data
 * @note Returns empty result when stream ends
 * @note The last result before that may have no rows but data: what the format
 *       writes for a query without rows, such as the names of the columns, or
 *       the totals and extremes.
 * @note Fetching past the natural end of the stream is safe and idempotent:
 *       every further call returns a fresh empty, non-error result. Fetching
 *       after chdb_stream_cancel_query() or after a mid-stream error still
 *       returns an error result.
 * @note Multiple streaming handles and read queries may coexist on one
 *       connection, but fetches (and cancel) on any single streaming handle
 *       must be serialized by the caller — do not fetch the same stream from
 *       multiple threads concurrently.
 */
CHDB_EXPORT chdb_result * chdb_stream_fetch_result(chdb_connection conn, chdb_result * result);

/**
 * Cancels ongoing streaming query.
 * @brief Aborts streaming query execution and cleans up resources
 * @param conn Active connection handle
 * @param result Streaming result handle to cancel
 */
CHDB_EXPORT void chdb_stream_cancel_query(chdb_connection conn, chdb_result * result);

/**
 * Destroys a query result and releases all associated resources
 * @param result The result handle to destroy
 */
CHDB_EXPORT void chdb_destroy_query_result(chdb_result * result);

//===--------------------------------------------------------------------===//
// Streaming INSERT (write side)
//===--------------------------------------------------------------------===//

/**
 * Begins a streaming INSERT on the given connection.
 * @brief Write-side counterpart of chdb_stream_query(): send the INSERT, then push data in chunks
 * @param conn Active connection handle
 * @param query INSERT statement without FORMAT clause or inline data (e.g., "INSERT INTO t (a, b)")
 * @param format Input format of the appended data (e.g., "CSV", "JSONEachRow", "Parquet")
 * @return Insert stream handle, never NULL; check chdb_stream_insert_error() for init failure
 * @note The connection accepts no other statement while the stream is open
 */
CHDB_EXPORT chdb_insert_stream chdb_stream_insert(chdb_connection conn, const char * query, const char * format);

/**
 * Begins a streaming INSERT with explicit string lengths (binary-safe).
 * @brief Variant of chdb_stream_insert() with specified buffer lengths
 * @param conn Active connection handle
 * @param query INSERT statement without FORMAT clause or inline data
 * @param query_len Length of the query string in bytes
 * @param format Input format of the appended data
 * @param format_len Length of the format string in bytes
 * @return Insert stream handle, never NULL; check chdb_stream_insert_error() for init failure
 */
CHDB_EXPORT chdb_insert_stream chdb_stream_insert_n(
    chdb_connection conn, const char * query, size_t query_len, const char * format, size_t format_len);

/**
 * Begins a streaming INSERT with server-side named parameter binding.
 * @brief Variant of chdb_stream_insert() for INSERT statements with {name:Type}
 *        placeholders, e.g. "INSERT INTO FUNCTION file({path:String}, {format:String}, {structure:String})"
 * @param conn Active connection handle
 * @param query INSERT statement without FORMAT clause or inline data
 * @param format Input format of the appended data (e.g., "CSV", "JSONEachRow", "Parquet")
 * @param param_names Array of param_count NUL-terminated parameter names
 * @param param_values Array of param_count NUL-terminated parameter values
 * @param param_count Number of name/value pairs
 * @return Insert stream handle, never NULL; check chdb_stream_insert_error() for init failure
 * @note Parameters are bound on the connection for the duration of stream
 *       initialization and cleared once it returns (the engine has already
 *       captured the parameter values).
 */
CHDB_EXPORT chdb_insert_stream chdb_stream_insert_with_params(
    chdb_connection conn,
    const char * query,
    const char * format,
    const char * const * param_names,
    const char * const * param_values,
    size_t param_count);

/**
 * Begins a streaming INSERT with named parameter binding and explicit string lengths.
 * @brief Binary-safe variant of chdb_stream_insert_with_params().
 * @param conn Active connection handle
 * @param query INSERT statement buffer (may contain NUL bytes)
 * @param query_len Length of query buffer in bytes
 * @param format Input format buffer
 * @param format_len Length of format buffer in bytes
 * @param param_names Array of param_count parameter names
 * @param param_name_lens Array of param_count byte lengths for param_names
 * @param param_values Array of param_count parameter value buffers
 * @param param_value_lens Array of param_count byte lengths for param_values
 * @param param_count Number of name/value pairs
 * @return Insert stream handle, never NULL; check chdb_stream_insert_error() for init failure
 */
CHDB_EXPORT chdb_insert_stream chdb_stream_insert_with_params_n(
    chdb_connection conn,
    const char * query,
    size_t query_len,
    const char * format,
    size_t format_len,
    const char * const * param_names,
    const size_t * param_name_lens,
    const char * const * param_values,
    const size_t * param_value_lens,
    size_t param_count);

/**
 * Appends one chunk of raw format-encoded data to the insert stream.
 * @brief Pushes data to the streaming INSERT (binary-safe, may block for backpressure)
 * @param stream Insert stream handle from chdb_stream_insert()
 * @param data Chunk bytes in the stream's input format; copied, the caller retains ownership
 * @param len Length of the chunk in bytes
 * @return CHDBSuccess on success, CHDBError if the stream already failed or was finalized
 */
CHDB_EXPORT chdb_state chdb_stream_append(chdb_insert_stream stream, const void * data, size_t len);

/**
 * Finalizes the streaming INSERT and commits the data.
 * @brief Signals end-of-input and returns write statistics
 * @param stream Insert stream handle from chdb_stream_insert()
 * @return Result with rows/bytes written, or an error; free with chdb_destroy_query_result()
 * @note Does not free the stream handle; call chdb_destroy_insert_stream() as well
 */
CHDB_EXPORT chdb_result * chdb_stream_done(chdb_insert_stream stream);

/**
 * Cancels ongoing streaming INSERT.
 * @brief Aborts the insert stream without committing (ClickHouse-default semantics, no rollback)
 * @param stream Insert stream handle to cancel
 * @note The handle is freed by chdb_destroy_insert_stream(), not here
 */
CHDB_EXPORT void chdb_stream_cancel_insert(chdb_insert_stream stream);

/**
 * Retrieves error message from the insert stream.
 * @param stream The insert stream handle
 * @return Null-terminated error description, NULL if no error
 */
CHDB_EXPORT const char * chdb_stream_insert_error(chdb_insert_stream stream);

/**
 * Destroys an insert stream handle and releases all associated resources.
 * @param stream The insert stream handle to destroy
 * @note Required for every handle, even on error paths; cancels first if not finalized
 */
CHDB_EXPORT void chdb_destroy_insert_stream(chdb_insert_stream stream);

/**
 * Gets pointer to the result data buffer
 * @param result The query result handle
 * @return Read-only pointer to the result data
 * @note NOT NUL-terminated. The buffer is exactly chdb_result_length() bytes and the byte
 *       after it belongs to no one -- printf("%s"), strlen() and strcpy() read out of bounds.
 *       Use the length: fwrite(chdb_result_buffer(r), 1, chdb_result_length(r), stdout).
 */
CHDB_EXPORT char * chdb_result_buffer(chdb_result * result);

/**
 * Gets the length of the result data
 * @param result The query result handle
 * @return Size of result data in bytes
 */
CHDB_EXPORT size_t chdb_result_length(chdb_result * result);

/**
 * Gets query execution time
 * @param result The query result handle
 * @return Elapsed time in seconds
 */
CHDB_EXPORT double chdb_result_elapsed(chdb_result * result);

/**
 * Gets total rows in query result
 * @param result The query result handle
 * @return Number of rows contained in the result set
 */
CHDB_EXPORT uint64_t chdb_result_rows_read(chdb_result * result);

/**
 * Gets the total bytes occupied by the result set in internal binary format
 * @param result The query result handle
 * @return Number of bytes occupied by the result set in internal binary representation
 */
CHDB_EXPORT uint64_t chdb_result_bytes_read(chdb_result * result);

/**
 * Gets rows read from storage engine
 * @param result The query result handle
 * @return Number of rows read from storage
 */
CHDB_EXPORT uint64_t chdb_result_storage_rows_read(chdb_result * result);

/**
 * Gets bytes read from storage engine
 * @param result The query result handle
 * @return Number of bytes read from storage engine
 */
CHDB_EXPORT uint64_t chdb_result_storage_bytes_read(chdb_result * result);

/**
 * Gets rows written by the query (INSERT write progress)
 * Note: includes rows written by cascaded materialized views, same semantics
 * as X-ClickHouse-Summary.written_rows on the HTTP interface — not just the
 * input rows accepted by the target table.
 * @param result The query result handle
 * @return Number of rows written, 0 for read-only queries
 */
CHDB_EXPORT uint64_t chdb_result_rows_written(chdb_result * result);

/**
 * Gets bytes written by the query (INSERT write progress)
 * Note: includes bytes written by cascaded materialized views, same semantics
 * as X-ClickHouse-Summary.written_bytes on the HTTP interface.
 * @param result The query result handle
 * @return Number of bytes written, 0 for read-only queries
 */
CHDB_EXPORT uint64_t chdb_result_bytes_written(chdb_result * result);

/**
 * Retrieves error message from query execution
 * @param result The query result handle
 * @return Null-terminated error description, NULL if no error
 */
CHDB_EXPORT const char * chdb_result_error(chdb_result * result);

/**
 * Retrieves the ClickHouse integer error code (`DB::ErrorCodes`) from query execution.
 * @param result The query result handle
 * @return 0 when `result` is NULL or succeeded without error; non-zero ClickHouse
 *         error code when `chdb_result_error(result)` is non-NULL
 */
CHDB_EXPORT int chdb_result_error_code(chdb_result * result);

/**
 * Gets the number of columns in the result set, the same for every output
 * format and for chdb_query_arrow. With several statements, counts the last
 * result set; for a stream, each fetched result carries it, and an Arrow
 * stream handle carries it after its first chdb_stream_fetch_arrow.
 * @param result The query result handle
 * @return Column count; 0 for DDL, INSERT, a failed query or NULL
 */
CHDB_EXPORT int chdb_result_column_count(chdb_result * result);

/**
 * Gets the name of a result column
 * @param result The query result handle
 * @param col 0-based column index
 * @return Column name owned by the result, or NULL if col is out of range
 */
CHDB_EXPORT const char * chdb_result_column_name(chdb_result * result, int col);

/**
 * Gets the ClickHouse type of a result column, e.g. "Nullable(String)"
 * @param result The query result handle
 * @param col 0-based column index
 * @return Type name owned by the result, or NULL if col is out of range
 */
CHDB_EXPORT const char * chdb_result_column_type(chdb_result * result, int col);

//===--------------------------------------------------------------------===//
// Arrow Integration
//===--------------------------------------------------------------------===//

/**
 * Options controlling Arrow C Data Interface output (chdb_query_arrow family).
 * Pass NULL to any chdb_query_arrow / chdb_stream_query_arrow variant for
 * the default contract (unsupported_as_binary=0,
 * low_cardinality_as_dictionary=0, string_as_string=1).
 *
 * Type mapping note: DateTime columns export as Arrow uint32 (Unix
 * seconds), matching ClickHouse's format="ArrowStream" behavior — the
 * timezone is not carried on the Arrow type. Callers that want a
 * timezone-tagged Arrow timestamp should request DateTime64 in SQL,
 * e.g. `SELECT toDateTime64(col, 0, 'UTC')`, which the kernel maps to
 * arrow::timestamp(SECOND, 'UTC').
 *
 * - unsupported_as_binary: 0 (default) throws UNKNOWN_TYPE for types with
 *   no faithful Arrow mapping (JSON/Object, Dynamic, AggregateFunction).
 *   1 silently degrades them to arrow::binary() like the engine default.
 * - low_cardinality_as_dictionary: 0 (default) materializes LowCardinality
 *   columns to their base type T. 1 emits an Arrow dictionary array
 *   (requires consumer to handle cross-batch dictionary stability).
 * - string_as_string: 1 (default) emits Arrow utf8 for String columns.
 *   0 emits Arrow binary.
 */
typedef struct chdb_arrow_options
{
    int unsupported_as_binary;
    int low_cardinality_as_dictionary;
    int string_as_string;
} chdb_arrow_options;

/**
 * Executes a query and exports the entire result as an Arrow C Data
 * Interface stream into the caller-allocated out_stream. Zero-copy where
 * possible (no IPC serialization, no lz4 round-trip).
 *
 * Ownership: out_stream is filled and ownership of its release() callback
 * transfers to the caller. The underlying ClickHouse buffers are kept
 * alive by the stream's private_data and are released atomically when the
 * caller invokes out_stream->release(out_stream).
 *
 * A statement without a result set (DDL, INSERT, SET) gives an empty stream
 * with no columns. With several statements, the stream holds the last
 * result set.
 *
 * @param conn Active connection
 * @param query Null-terminated SQL query
 * @param out_stream Caller-allocated ArrowArrayStream (struct from arrow/c/abi.h)
 * @param options Knobs controlling type mapping; pass NULL for defaults
 * The returned chdb_result also reports the result columns through
 * chdb_result_column_*. Their ClickHouse types tell what the Arrow types
 * cannot, such as a DateTime column (exported as uint32) or an Enum8 column
 * (exported as int8).
 *
 * @return chdb_result with elapsed/rows_read/bytes_read/storage_* metrics and
 *         the result columns, or an error (buffer/length are NULL/0 — the data
 *         is in out_stream)
 */
CHDB_EXPORT chdb_result * chdb_query_arrow(
    chdb_connection conn, const char * query,
    chdb_arrow_stream out_stream, const chdb_arrow_options * options);

/**
 * Binary-safe variant of chdb_query_arrow with explicit query length.
 */
CHDB_EXPORT chdb_result * chdb_query_arrow_n(
    chdb_connection conn, const char * query, size_t query_len,
    chdb_arrow_stream out_stream, const chdb_arrow_options * options);

/**
 * Initializes a streaming Arrow query and returns a stream handle. Each
 * subsequent chdb_stream_fetch_arrow() call pulls one record batch with a
 * stable schema across the lifetime of the stream. Cancel/destroy via the
 * shared chdb_stream_cancel_query / chdb_destroy_query_result functions.
 */
CHDB_EXPORT chdb_result * chdb_stream_query_arrow(
    chdb_connection conn, const char * query,
    const chdb_arrow_options * options);

/**
 * Binary-safe variant of chdb_stream_query_arrow with explicit query length.
 */
CHDB_EXPORT chdb_result * chdb_stream_query_arrow_n(
    chdb_connection conn, const char * query, size_t query_len,
    const chdb_arrow_options * options);

/**
 * chdb_stream_query_arrow() with server-side {name:Type} parameter binding
 * (chdb_query_with_params semantics, no SQL interpolation). Parameters are
 * bound before streaming init and cleared once it returns; fetch, cancel
 * and destroy work exactly like chdb_stream_query_arrow().
 */
CHDB_EXPORT chdb_result * chdb_stream_query_arrow_with_params(
    chdb_connection conn, const char * query,
    const chdb_arrow_options * options,
    const char * const * param_names,
    const char * const * param_values,
    size_t param_count);

/**
 * Binary-safe variant of chdb_stream_query_arrow_with_params.
 */
CHDB_EXPORT chdb_result * chdb_stream_query_arrow_with_params_n(
    chdb_connection conn, const char * query, size_t query_len,
    const chdb_arrow_options * options,
    const char * const * param_names,
    const size_t * param_name_lens,
    const char * const * param_values,
    const size_t * param_value_lens,
    size_t param_count);

/**
 * Pulls the next record batch from a streaming Arrow query into the
 * caller-allocated out_batch (a single-batch ArrowArrayStream). When the
 * stream is exhausted out_batch->get_next() will return a released array
 * on first call. Schema and (if enabled) LowCardinality dictionaries stay
 * stable across all fetches because the converter and cached dictionary
 * values are persisted on the stream handle. After the first fetch, the
 * stream handle reports the result columns through chdb_result_column_*,
 * as chdb_query_arrow's result does.
 *
 * @param conn Active connection
 * @param stream_result Stream handle from chdb_stream_query_arrow{,_n}
 * @param out_batch Caller-allocated ArrowArrayStream filled with one batch
 * @return CHDBSuccess on success, CHDBError on protocol error
 */
CHDB_EXPORT chdb_state chdb_stream_fetch_arrow(
    chdb_connection conn, chdb_result * stream_result,
    chdb_arrow_stream out_batch);

/**
 * Registers an Arrow stream as an arrow stream table function with the given name.
 * chDB borrows the stream and never releases it; keep it valid until it is
 * unregistered and no query is reading it.
 *
 * Every registration (this one, chdb_arrow_array_scan and
 * chdb_arrow_register_table) belongs to the connection: only its queries see
 * the name, other connections may register the same name, and closing the
 * connection unregisters it.
 *
 * A stream only reads forward, so it serves one scan at a time: a query that
 * names it twice (a self-join, two subqueries), or a second query while another
 * is still reading it, fails instead of splitting the batches between the two
 * scans. Between queries the caller may rewind the stream and query it again.
 * Use chdb_arrow_register_table for in-memory data that is read more than once.
 * @param conn The connection on which to execute the registration
 * @param table_name Name to register for the arrow stream table function
 * @param arrow_stream chdb Arrow stream handle
 * @return CHDBSuccess on success, CHDBError on failure
 */
CHDB_EXPORT chdb_state chdb_arrow_scan(
    chdb_connection conn, const char * table_name,
    chdb_arrow_stream arrow_stream);

/**
 * Registers an Arrow array as an arrow stream table function with the given name.
 * The same as chdb_arrow_register_table with a single batch and no destroy
 * callback: it can be read any number of times, and chDB borrows the schema and
 * array, so keep them valid until they are unregistered and no query is reading
 * them.
 * @param conn The connection on which to execute the registration
 * @param table_name Name to register for the arrow stream table function
 * @param arrow_schema chdb Arrow schema handle
 * @param arrow_array chdb Arrow array handle
 * @return CHDBSuccess on success, CHDBError on failure
 */
CHDB_EXPORT chdb_state chdb_arrow_array_scan(
    chdb_connection conn, const char * table_name,
    chdb_arrow_schema arrow_schema, chdb_arrow_array arrow_array);

/**
 * Registers an in-memory Arrow table, held as record batches, as
 * `arrowstream('table_name')`. Unlike a stream, the table can be read any number
 * of times: every scan (each query, and each place a query names the table)
 * reads all batches from the first, and a scan spreads the batches over its
 * reading threads, so split a large table into several batches.
 *
 * chDB borrows the schema, the arrays in batches[0, n_batches) and their
 * buffers, and never calls their release callbacks; it copies the batches array
 * itself. Every batch must have the schema's columns. Keep the data valid and
 * unchanged until chDB calls destroy(user_data): exactly once, after
 * chdb_arrow_unregister_table or chdb_close_conn has removed the name and every
 * scan that was reading the table has finished. destroy may run on an engine
 * thread, and it must not call into chDB. destroy may be NULL. chDB does not
 * call destroy at process exit for a table whose connection is still open.
 *
 * On failure (invalid connection, NULL or already registered name, NULL or
 * released schema, a NULL or released batch, a batch whose column count differs
 * from the schema's, or batches == NULL with n_batches > 0) nothing is
 * registered and destroy is not called: the inputs stay with the caller.
 * @param conn The connection on which to execute the registration
 * @param table_name Name to register for the arrow stream table function
 * @param arrow_schema chdb Arrow schema handle (a struct schema, one child per column)
 * @param batches Arrow array handles, one per record batch
 * @param n_batches Number of batches; 0 registers an empty table
 * @param user_data Passed to destroy
 * @param destroy Called once chDB no longer reads the data, or NULL
 * @return CHDBSuccess on success, CHDBError on failure
 */
CHDB_EXPORT chdb_state chdb_arrow_register_table(
    chdb_connection conn, const char * table_name,
    chdb_arrow_schema arrow_schema, const chdb_arrow_array * batches, size_t n_batches,
    void * user_data, void (*destroy)(void * user_data));

/**
 * Unregisters an arrow stream table function registered with chdb_arrow_scan,
 * chdb_arrow_array_scan or chdb_arrow_register_table. Queries that are already
 * reading it keep reading; chdb_arrow_register_table's destroy runs when the
 * last of them finishes.
 * @param conn The connection on which to execute the unregister operation
 * @param table_name Name of the arrow stream table function to unregister
 * @return CHDBSuccess on success, CHDBError on failure
 */
CHDB_EXPORT chdb_state chdb_arrow_unregister_table(chdb_connection conn, const char * table_name);

/**
 * Options for direct Arrow insert APIs.
 */
typedef struct chdb_arrow_insert_options
{
    /// Optional INSERT SETTINGS clause body, e.g. "max_threads=4,min_insert_block_size_rows=65536".
    /// Pass NULL for engine defaults.
    const char * settings;
} chdb_arrow_insert_options;

/**
 * Insert rows from an Arrow C Data Interface schema+array directly into a
 * MergeTree (or compatible) table. Combines register, INSERT … SELECT, and
 * unregister in one call. Destination columns are matched by name from the
 * Arrow schema (not by position), so ALTER TABLE ADD COLUMN is safe.
 *
 * @param conn Active connection
 * @param dest_table Destination table identifier (bare name or already-quoted)
 * @param arrow_schema Arrow schema pointer
 * @param arrow_array Arrow array pointer
 * @param options Optional insert settings; pass NULL for defaults
 * @return chdb_result with metrics or error (no result buffer on success)
 */
CHDB_EXPORT chdb_result * chdb_insert_arrow_array(
    chdb_connection conn, const char * dest_table,
    chdb_arrow_schema arrow_schema, chdb_arrow_array arrow_array,
    const chdb_arrow_insert_options * options);

/**
 * Insert rows from an Arrow C Data Interface stream directly into a destination table.
 * See chdb_insert_arrow_array for semantics.
 */
CHDB_EXPORT chdb_result * chdb_insert_arrow_stream(
    chdb_connection conn, const char * dest_table,
    chdb_arrow_stream arrow_stream,
    const chdb_arrow_insert_options * options);

//===--------------------------------------------------------------------===//
// Host Columns
//===--------------------------------------------------------------------===//

// Plain column memory in both directions, without Arrow: chdb_register_table()
// reads a table whose columns are in the caller's memory, described as they
// are, and chdb_query_columns_n() keeps a result as ClickHouse columns that
// chdb_column views expose. docs/HOST_COLUMNS_ABI.md has the design and the
// mappings for R and Julia.

// How values lie in memory. Append-only: values are never renumbered.
typedef enum chdb_layout
{
    CHDB_LAYOUT_UNSUPPORTED = 0,
    CHDB_LAYOUT_INT8 = 1,
    CHDB_LAYOUT_INT16 = 2,
    CHDB_LAYOUT_INT32 = 3,
    CHDB_LAYOUT_INT64 = 4,
    CHDB_LAYOUT_UINT8 = 5,
    CHDB_LAYOUT_UINT16 = 6,
    CHDB_LAYOUT_UINT32 = 7,
    CHDB_LAYOUT_UINT64 = 8,
    CHDB_LAYOUT_FLOAT32 = 9,
    CHDB_LAYOUT_FLOAT64 = 10,
    // One byte per value: 0 is false, anything else true.
    CHDB_LAYOUT_BOOL8 = 11,
    // One bit per value, least significant bit first. Input only.
    CHDB_LAYOUT_BITS = 12,
    // value_width bytes per value, back to back.
    CHDB_LAYOUT_FIXED_BYTES = 13,
    // The bytes of all strings back to back; string i is [offsets[i], offsets[i + 1]).
    CHDB_LAYOUT_STRING_OFFSETS = 14,
    // Input only: one pointer and one byte length per string, anywhere in memory.
    CHDB_LAYOUT_STRING_VIEWS = 15,
    // Input only: integer codes into a dictionary column.
    CHDB_LAYOUT_DICTIONARY = 16,
    // Output only: offsets delimit each row's elements in child 0 (Array, Map).
    CHDB_LAYOUT_LIST = 17,
    // Output only: one child per element and no values (Tuple).
    CHDB_LAYOUT_STRUCT = 18
} chdb_layout;

// How a host column marks NULLs.
typedef enum chdb_null_encoding
{
    // The column holds no NULLs.
    CHDB_NULLS_NONE = 0,
    // nulls: one byte per row, nonzero is NULL. ClickHouse's own null map.
    CHDB_NULLS_NULL_BYTES = 1,
    // nulls: one bit per row from bit null_bit_offset, least significant bit
    // first, 1 is a value and 0 NULL. Arrow's validity bitmap.
    CHDB_NULLS_VALIDITY_BITS = 2,
    // An integer value, or a dictionary code, equal to null_sentinel is NULL:
    // INT32_MIN for R's integer, logical and factor NA, INT64_MIN for
    // bit64::integer64 NA.
    CHDB_NULLS_SENTINEL = 3,
    // A NaN float value is NULL.
    CHDB_NULLS_NAN = 4,
    // A NULL string pointer in a STRING_VIEWS column is NULL.
    CHDB_NULLS_NULL_POINTER = 5
} chdb_null_encoding;

// What a host column counts, for a date or time type.
typedef enum chdb_time_unit
{
    CHDB_TIME_NONE = 0,
    CHDB_TIME_DAYS = 1,
    CHDB_TIME_SECONDS = 2,
    CHDB_TIME_MILLISECONDS = 3,
    CHDB_TIME_MICROSECONDS = 4,
    CHDB_TIME_NANOSECONDS = 5
} chdb_time_unit;

// One column of a table in the caller's memory, for chdb_register_table().
// Versioned by size: set struct_size to sizeof the struct you compiled
// against. Fields a newer engine adds after it read as zero.
//
// type names the ClickHouse type the column gets. NULL picks the layout's
// own: Int8 ... UInt64, Float32 and Float64 for the numbers, Bool for BOOL8
// and BITS, FixedString(value_width) for FIXED_BYTES, String for strings and
// LowCardinality(String) for DICTIONARY, made Nullable when the column has a
// null encoding. A type given with a null encoding must be Nullable too.
//
// Values convert to type as CAST does, except that a value which does not fit
// is an error rather than a wrapped value, with four exceptions:
// - A date or time type (Date, Date32, DateTime, DateTime64, Time, Time64)
//   needs a time_unit, and takes numbers: a value counts time_units since
//   epoch_offset, which is 1970-01-01 00:00:00 UTC. A float value rounds to
//   the nearest unit of the type, and down to the day for Date and Date32; an
//   integer in a finer unit than the type's rounds down. The time zone comes
//   from the type, e.g. DateTime64(6, 'Asia/Shanghai').
// - Bool takes any number: 0 is false, anything else true.
// - Nullable(Nothing) takes any layout whose rows are all NULL.
// - DICTIONARY: code c is dictionary entry c - code_base; a code outside the
//   dictionary is an error. The column then converts from String.
//
// chDB never interprets a value under a NULL: it may hold any bits, also a
// dangling pointer in a STRING_VIEWS column. Strings are bytes; ClickHouse
// functions expect UTF-8.
typedef struct chdb_column_source
{
    size_t struct_size;            // sizeof(chdb_column_source)
    const char * name;             // UTF-8, NUL-terminated, unique in the table
    const char * type;             // ClickHouse type name, or NULL for the layout's own
    const void * values;           // row_count values in layout; codes for DICTIONARY; const char * [row_count] for STRING_VIEWS
    const int64_t * offsets;       // STRING_OFFSETS: row_count + 1 non-decreasing byte offsets into values
    const int64_t * lengths;       // STRING_VIEWS: row_count byte lengths
    const uint8_t * nulls;         // NULL_BYTES and VALIDITY_BITS
    const struct chdb_column_source * dictionary; // DICTIONARY: the entries, a string column without NULLs, versioned the same way
    int64_t null_bit_offset;       // VALIDITY_BITS: the bit that holds row 0
    int64_t null_sentinel;         // SENTINEL
    int64_t epoch_offset;          // the value, in time_unit, of 1970-01-01 00:00:00 UTC
    int64_t code_base;             // DICTIONARY: the code of the dictionary's first entry
    uint64_t dictionary_size;      // DICTIONARY: entries in the dictionary
    uint32_t layout;               // chdb_layout
    uint32_t value_width;          // FIXED_BYTES: bytes per value
    uint32_t null_encoding;        // chdb_null_encoding
    uint32_t time_unit;            // chdb_time_unit; required for a date or time type
    uint32_t code_layout;          // DICTIONARY: the layout of the codes, INT8 to UINT64
    uint32_t reserved;             // 0
} chdb_column_source;

/**
 * Registers a table whose columns are in the caller's memory, so that SQL on
 * this connection reads it by name, like a temporary table:
 * SELECT ... FROM table_name. Other connections do not see it. The table
 * can be read any number of times, also several times in one query; a scan
 * reads ranges of rows on several threads, and only the columns the query
 * uses. Like a temporary table, it hides a table of the current database with
 * the same name from unqualified references, and rows come back in no
 * particular order without ORDER BY.
 *
 * Every column has row_count rows. chDB checks the descriptors here and fails
 * with a message naming the column: a layout that does not suit the type, a
 * null encoding that does not suit the layout, a missing pointer, values not
 * aligned for their layout, and so on. What it cannot check without reading
 * every row fails the query reading it: decreasing offsets, a dictionary code
 * out of range, a date out of its type's range.
 *
 * Ownership: chDB borrows every buffer the descriptors point to and never
 * writes or frees them. Keep them valid and unchanged until chDB calls
 * destroy(user_data): exactly once, after the table is gone and every scan
 * that was reading it has finished. The table goes with
 * chdb_unregister_table(), DROP TABLE, or the connection closing. destroy may
 * run on an engine thread and must not call into chDB. It may be NULL when the
 * caller knows by other means that no query reads the table anymore, e.g.
 * after unregistering it between queries it runs one at a time. chDB does not
 * call destroy at process exit for a table still registered. The descriptors,
 * the name and the type strings are only read during the call.
 *
 * On failure nothing is registered and destroy is not called.
 *
 * @param conn Active connection
 * @param table_name Name to register; it must not name a temporary table of
 *                   the connection
 * @param columns column_count pointers to column descriptors
 * @param column_count Number of columns; at least 1
 * @param row_count Rows of every column; 0 registers an empty table
 * @param user_data Passed to destroy
 * @param destroy Called once chDB no longer reads the columns, or NULL
 * @return chdb_result carrying only an error, if any; destroy it with
 *         chdb_destroy_query_result()
 */
CHDB_EXPORT chdb_result * chdb_register_table(
    chdb_connection conn, const char * table_name,
    const chdb_column_source * const * columns, size_t column_count,
    uint64_t row_count,
    void * user_data, void (*destroy)(void * user_data));

/**
 * Drops a table registered with chdb_register_table(). Queries already
 * reading it finish; destroy runs when the last of them does, or before this
 * returns if none is.
 * @param conn The connection the table was registered on
 * @param table_name Name of the table
 * @return chdb_result carrying only an error, if any (a name that is not a
 *         table registered on this connection is one); destroy it with
 *         chdb_destroy_query_result()
 */
CHDB_EXPORT chdb_result * chdb_unregister_table(chdb_connection conn, const char * table_name);

// A column of a result in memory. A view owned by its result: valid until the
// result is destroyed, read-only, and safe to read from several threads.
typedef struct chdb_column_
{
	void * internal_data;
} * chdb_column;

/**
 * Runs a query and keeps its result in memory as ClickHouse columns, read
 * through chdb_result_column() instead of chdb_result_buffer(), which is NULL.
 * The columns come in chunks of rows, in result order, and
 * chdb_result_column_count/name/type describe them as for every result.
 *
 * Each column has a layout, see chdb_column_layout(). Numbers, dates and
 * times, Bool, Enum (its codes) and IPv4 are fixed-width values; Decimal is
 * its integer (scaled by 10^S), 32 or 64 bits wide, or FIXED_BYTES of 16 or 32
 * little-endian bytes, like Int128 and wider integers. Date counts days as a
 * UINT16, Date32 days as an INT32, DateTime seconds as a UINT32 and
 * DateTime64(P) units of 10^-P seconds as an INT64, all since 1970-01-01
 * 00:00:00 UTC. UUID is 16 bytes in the byte order of its text, IPv6 16 bytes
 * in network order, FixedString(N) N bytes. String is STRING_OFFSETS. Array
 * and Map are LIST, with a Map's child a STRUCT of its keys and values; Tuple
 * is STRUCT. Nullable adds a null map; LowCardinality is materialized and
 * BFloat16 widened to FLOAT32. A type without a layout of its own (JSON,
 * Dynamic, Variant, AggregateFunction and others) comes as STRING_OFFSETS
 * holding each value's text, while chdb_column_type keeps the real type.
 *
 * A statement without a result set gives no columns and no chunks. With
 * several statements, the result holds the last result set.
 *
 * @param conn Active connection
 * @param query SQL query buffer (may contain NUL bytes)
 * @param query_len Length of query in bytes
 * @return chdb_result with the columns and the metrics, or an error; destroy
 *         it with chdb_destroy_query_result()
 */
CHDB_EXPORT chdb_result * chdb_query_columns_n(chdb_connection conn, const char * query, size_t query_len);

/**
 * chdb_query_columns_n() with named parameters, which bind as for
 * chdb_query_with_params_n().
 */
CHDB_EXPORT chdb_result * chdb_query_columns_with_params_n(
    chdb_connection conn,
    const char * query,
    size_t query_len,
    const char * const * param_names,
    const size_t * param_name_lens,
    const char * const * param_values,
    const size_t * param_value_lens,
    size_t param_count);

/**
 * Rows in all chunks of a result from chdb_query_columns_n(), so that a
 * binding can allocate its vectors once.
 * @return Row count; 0 for any other result
 */
CHDB_EXPORT uint64_t chdb_result_row_count(chdb_result * result);

/**
 * Chunks of rows in a result from chdb_query_columns_n().
 * @return Chunk count; 0 for an empty result or any other result
 */
CHDB_EXPORT uint64_t chdb_result_chunk_count(chdb_result * result);

/**
 * A column of one chunk of a result from chdb_query_columns_n().
 * @return The column view, or NULL if chunk or col is out of range
 */
CHDB_EXPORT chdb_column chdb_result_column(chdb_result * result, uint64_t chunk, int col);

// Column view accessors. None fails on a valid view; on NULL they return NULL
// or 0. Pointers stay valid while the result lives.

// The layout: a chdb_layout value.
CHDB_EXPORT uint32_t chdb_column_layout(chdb_column column);
// The ClickHouse type, e.g. "Nullable(DateTime64(3, 'UTC'))"; for a child, the element type.
CHDB_EXPORT const char * chdb_column_type(chdb_column column);
CHDB_EXPORT uint64_t chdb_column_row_count(chdb_column column);
// Bytes per value of a fixed-width layout; 0 for the others.
CHDB_EXPORT uint32_t chdb_column_value_width(chdb_column column);
// The fixed-width values, or the bytes of STRING_OFFSETS strings; NULL for LIST and STRUCT.
CHDB_EXPORT const void * chdb_column_values(chdb_column column);
// STRING_OFFSETS and LIST: row_count + 1 offsets, the first 0; NULL for other layouts.
CHDB_EXPORT const uint64_t * chdb_column_offsets(chdb_column column);
// NULL unless the type is Nullable; else one byte per row, 1 for NULL. Values
// under a NULL are unspecified but well-formed.
CHDB_EXPORT const uint8_t * chdb_column_null_map(chdb_column column);
CHDB_EXPORT size_t chdb_column_child_count(chdb_column column);
// LIST: child 0 holds the elements; STRUCT: one child per element. NULL if index is out of range.
CHDB_EXPORT chdb_column chdb_column_child(chdb_column column, size_t index);
// A STRUCT child's name: the element name of a named Tuple, "keys" and "values" for a Map; NULL otherwise.
CHDB_EXPORT const char * chdb_column_child_name(chdb_column column, size_t index);

//===--------------------------------------------------------------------===//
// Scalar User-Defined Functions
//===--------------------------------------------------------------------===//

/**
 * Evaluates a scalar function registered with chdb_create_scalar_function()
 * on one batch of rows. chDB calls it once per block of rows, not per row,
 * and only for the rows it needs (see CHDB_SCALAR_FUNCTION_SPECIAL_NULL_HANDLING).
 *
 * Data travels through the Arrow C Data Interface (struct ArrowSchema and
 * struct ArrowArray from arrow/c/abi.h, behind the chdb_arrow_* handles):
 *
 * - argument_schema / arguments: a struct array with one child per argument,
 *   in declaration order, holding arguments->length rows. A function without
 *   arguments still gets a struct array, with no children. Each argument has
 *   the Arrow type its declared ClickHouse type maps to, as for
 *   chdb_query_arrow() with the default options, except that DateTime is an
 *   Arrow timestamp("s", tz), Enum and 128/256-bit integers are strings, and
 *   BFloat16 is float32. The callback owns both structs during the call: it
 *   may release them, or move their contents out to keep the data longer,
 *   following the C Data Interface's move semantics. chDB releases whatever
 *   is left in them when the callback returns; the structs themselves are not
 *   valid after it returns.
 *
 * - result_schema / result: zeroed by chDB. On success the callback fills both
 *   with an array of exactly arguments->length values, of any Arrow type chDB
 *   can read: chDB converts it to the declared return type like CAST does,
 *   except that a value which does not fit (an integer out of range, a
 *   fraction for an integer type) is an error rather than a wrapped value.
 *   Precision lost on the way to a float type is not an error. chDB takes
 *   ownership of both structs and releases them. On failure chDB releases
 *   whatever the callback left in them.
 *
 * - error / error_size: a buffer of error_size bytes, empty on entry. On
 *   failure the callback may write a NUL-terminated message into it, which
 *   becomes the query's error.
 *
 * The callback may run on any thread, concurrently with itself, including
 * threads the host did not create. It must not call back into chDB.
 *
 * @return 0 on success; any other value fails the query
 */
typedef int (*chdb_scalar_function_callback)(
    void * user_data,
    chdb_arrow_schema argument_schema,
    chdb_arrow_array arguments,
    chdb_arrow_schema result_schema,
    chdb_arrow_array result,
    char * error,
    size_t error_size);

typedef enum chdb_scalar_function_flag
{
    // The function may return different results for the same arguments, like
    // rand(): chDB evaluates it for every row instead of folding a call with
    // constant arguments into one value. Without it the function is assumed
    // to return the same result for the same arguments within a query. chDB
    // never reuses a result across queries, since a function can be replaced.
    CHDB_SCALAR_FUNCTION_VOLATILE = 1u << 0,
    // Pass NULL arguments to the callback, as Arrow nulls, and return the
    // declared type unchanged; an argument that can be NULL is then rejected
    // for a declared type that cannot hold one, e.g. Array. Without it, a row
    // with any NULL argument never reaches the callback and yields NULL, and
    // the return type becomes Nullable when an argument can be NULL (unless
    // the type cannot be inside Nullable, e.g. Array, in which case such a row
    // yields the type's default).
    CHDB_SCALAR_FUNCTION_SPECIAL_NULL_HANDLING = 1u << 1,
    // Pass every String value, at any depth, as Arrow binary, and so the text
    // of Enum and 128/256-bit integer arguments too. Without it they are Arrow
    // UTF-8 strings, and a value that is not valid UTF-8 fails the query.
    CHDB_SCALAR_FUNCTION_BINARY_STRINGS = 1u << 2
} chdb_scalar_function_flag;

// What chdb_create_scalar_function() registers. Versioned by size: set
// struct_size to sizeof the struct you compiled against, so that a newer
// engine knows which fields it has.
typedef struct chdb_scalar_function_options
{
    size_t struct_size;                   // sizeof(chdb_scalar_function_options)
    const char * const * argument_types;  // ClickHouse type names, e.g. "Int64", "Array(String)"
    size_t argument_count;
    const char * return_type;             // ClickHouse type name, e.g. "Nullable(Float64)"
    uint32_t flags;                       // chdb_scalar_function_flag, OR-ed
    chdb_scalar_function_callback callback;
    void * user_data;                     // passed to callback and destroy
    void (*destroy)(void * user_data);    // optional
} chdb_scalar_function_options;

/**
 * Registers a scalar function implemented by the host, callable from SQL by
 * name in every connection of this process, including connections opened
 * later. It stays registered until chdb_drop_scalar_function(), across engine
 * restarts too.
 *
 * Argument types are checked when a query is analyzed: an argument must be of
 * the declared type or of one that converts to it without loss, e.g. Int32
 * for an Int64 parameter; it reaches the callback converted. A declared
 * Nullable or LowCardinality argument type means the same as its base type,
 * and so does a LowCardinality return type.
 *
 * The name must not be taken by a built-in or aggregate function, a SQL or
 * executable user-defined function, a Python UDF, or another function
 * registered here. A later SQL `CREATE FUNCTION` with the name fails, and a
 * later executable UDF with it makes calls to that name fail as ambiguous.
 *
 * Ownership: on success chDB owns options->user_data and calls
 * options->destroy(user_data) exactly once, after the function is dropped and
 * nothing uses it anymore: no running query, and no table whose definition
 * calls it. destroy may then run on any thread, also inside another chDB
 * call, so like the callback it must not call into chDB. chDB does not
 * destroy registered functions at process exit. On failure the caller keeps
 * ownership and destroy is not called. The options struct and the strings it
 * points to are only read during the call.
 *
 * @param conn Active connection
 * @param name Function name; case-sensitive
 * @param options What to register
 * @return chdb_result carrying only an error, if any; destroy it with
 *         chdb_destroy_query_result()
 */
CHDB_EXPORT chdb_result * chdb_create_scalar_function(
    chdb_connection conn, const char * name,
    const chdb_scalar_function_options * options);

/**
 * Unregisters a function registered with chdb_create_scalar_function(). A
 * query that already uses it finishes with it.
 *
 * @param conn Not needed: may be NULL or closed, e.g. after chdb_shutdown(),
 *             since registrations outlive the engine
 * @param name Function name
 * @return chdb_result carrying only an error, if any (a name that is not
 *         registered is one); destroy it with chdb_destroy_query_result()
 */
CHDB_EXPORT chdb_result * chdb_drop_scalar_function(chdb_connection conn, const char * name);

//===--------------------------------------------------------------------===//
// Backup, Restore and Statement Classification
//===--------------------------------------------------------------------===//

/**
 * Backs a database up into a single archive file.
 *
 * The database name and the destination path are separate arguments and chDB
 * quotes each one for the position it goes in, so a caller never builds
 * `BACKUP ...` text and a name holding a backtick, a quote or a path holding
 * an apostrophe cannot change what runs.
 *
 * The destination is subject to the `backups.allowed_path` configuration
 * parameter, exactly as a hand-written `BACKUP ... TO File(...)` is; a
 * connection that never set it cannot write a backup anywhere. Set it when
 * connecting, e.g. `--backups.allowed_path=/var/lib/chdb/backups`.
 *
 * file_path must be absolute and its directory must already exist. Both are
 * checked here rather than left to the engine: `backups.allowed_path`
 * resolves a relative value against the data directory and a relative
 * file_path then resolves against that, so a relative path lands somewhere no
 * caller intended, and the engine reports a missing directory by naming the
 * allow-list rather than the directory.
 *
 * An existing destination is never overwritten -- the call fails instead. Give
 * every backup its own name and delete the ones you no longer want.
 *
 * Passing base_file_path makes the backup incremental against that archive:
 * only what changed since it is written, and the new archive records the base
 * it needs. Note that the recorded reference is the base's path as given here,
 * so a caller that moves its archives between machines or into object storage
 * has to keep that path reachable, or stay with full backups. NULL, or a
 * length of zero, means a full backup.
 *
 * @param conn Connection whose engine performs the backup
 * @param database Database name, unquoted (e.g. `my-db`, not `` `my-db` ``)
 * @param database_len Length of database in bytes
 * @param file_path Destination archive path, unquoted and absolute
 * @param file_path_len Length of file_path in bytes
 * @param base_file_path Existing archive to make this backup incremental
 *                       against, unquoted and absolute; NULL for a full backup
 * @param base_file_path_len Length of base_file_path in bytes; 0 for a full backup
 * @return Query result; check chdb_result_error() and destroy it with
 *         chdb_destroy_query_result() as for any other result
 */
CHDB_EXPORT chdb_result * chdb_backup_database_n(
    chdb_connection conn,
    const char * database,
    size_t database_len,
    const char * file_path,
    size_t file_path_len,
    const char * base_file_path,
    size_t base_file_path_len);

/**
 * Restores a database from an archive written by chdb_backup_database_n().
 *
 * Quoting, the absolute-path requirement, the `backups.allowed_path`
 * constraint and the result lifecycle match chdb_backup_database_n(); the
 * archive itself must exist. The current database of the session is left
 * alone: restoring into `mem` does not make `mem` current, so a caller that
 * wants to query the restored database has to say so.
 *
 * An incremental archive names its base internally, so there is no base
 * argument here -- but that name is the path the backup was written against,
 * and the restore fails if nothing is there.
 *
 * RESTORE appends to an existing table rather than replacing it, so restore
 * into a database that does not already hold the tables in the archive.
 *
 * @param conn Connection whose engine performs the restore
 * @param database Database name, unquoted
 * @param database_len Length of database in bytes
 * @param file_path Source archive path, unquoted
 * @param file_path_len Length of file_path in bytes
 * @return Query result; check chdb_result_error() and destroy it with
 *         chdb_destroy_query_result()
 */
CHDB_EXPORT chdb_result * chdb_restore_database_n(
    chdb_connection conn,
    const char * database,
    size_t database_len,
    const char * file_path,
    size_t file_path_len);

/**
 * Says what a statement would do, without running it.
 *
 * Parses the SQL with the connection's own parser and settings -- the same
 * parser that would execute it -- and reports what it found. Nothing is
 * executed and the session is left untouched: no current database change, no
 * settings change, no query log entry.
 *
 * The report answers the questions a caller has to settle before it decides
 * whether to run a statement and whether to record it:
 *
 *   statement_count  How many executable statements the text holds. Zero for
 *                    empty input or text that did not parse. A batch is more
 *                    than one, and so is `a PARALLEL WITH b`, because both
 *                    arms execute. A caller that logs statements one at a
 *                    time needs this: only a count of one is a statement it
 *                    can replay on its own.
 *   query_class      What the statement does to state that outlives it; see
 *                    chdb_query_class. A batch takes the maximum over its
 *                    members.
 *   flags            See chdb_query_analysis_flag.
 *
 * target_database names the database the caller considers its own, and is
 * what CHDB_QUERY_WRITES_ONLY_TARGET_DATABASE is judged against. Pass NULL to
 * skip that judgement, in which case the flag is never set.
 *
 * SQL that does not parse reports CHDB_QUERY_UNKNOWN with no flags and a count
 * of zero, and still returns CHDBSuccess -- what it is, is the answer, not an
 * error.
 *
 * @param conn Connection supplying the parser dialect, parser settings, and
 *             the current database used to resolve unqualified names
 * @param sql SQL text to analyse (may contain null bytes)
 * @param sql_len Length of sql in bytes
 * @param target_database The caller's own database, unquoted; may be NULL
 * @param target_database_len Length of target_database in bytes
 * @param out_analysis Receives the report. Set out_analysis->struct_size to
 *                     sizeof(chdb_query_analysis_v1) before the call; every
 *                     field that fits is written on success
 * @return CHDBSuccess, or CHDBError if conn or out_analysis is null, the
 *         connection is closed, or struct_size is smaller than this engine's
 *         minimum
 */
CHDB_EXPORT chdb_state chdb_classify_query_n(
    chdb_connection conn,
    const char * sql,
    size_t sql_len,
    const char * target_database,
    size_t target_database_len,
    chdb_query_analysis_v1 * out_analysis);

//===--------------------------------------------------------------------===//
// Connection Settings
//===--------------------------------------------------------------------===//

/**
 * Does what `SET key = value` would on this connection only, without SQL.
 *
 * Prefer one connection per thread; calls sharing a connection run one at a
 * time, and per-call parameters never leak between them.
 *
 * A setting key goes through SET's constraint checks; NULL resets it.
 * A param_<name> key stores query parameter <name> for every later query to
 * use as {name:Type}; NULL removes it. chdb_query_with_params() overrides it
 * for one call. Credentials passed this way never appear in the SQL text:
 *
 *   chdb_set(conn, "param_s3_key", "AKIA...");
 *   chdb_set(conn, "param_s3_secret", "wJal...");
 *   chdb_query(conn, "SELECT * FROM s3('https://b.s3.amazonaws.com/f.parquet',"
 *                    " {s3_key:String}, {s3_secret:String})", "Arrow");
 *
 * @param conn Connection to change
 * @param key Setting name, or param_<name>
 * @param value Value, or NULL to reset or remove
 * @return CHDBError on a NULL argument, a closed connection, an unknown
 *         setting, a rejected value, or an active streaming insert; the
 *         connection is then unchanged
 */
CHDB_EXPORT chdb_state chdb_set(chdb_connection conn, const char * key, const char * value);

/**
 * Gets a setting's current value as getSetting() returns it, or the value of
 * param_<name>.
 * @param conn Connection to read
 * @param key Setting name, or param_<name>
 * @return Value valid until the next chdb_get() on this thread; NULL on a NULL
 *         argument, a closed connection, an unknown setting or an unset
 *         parameter
 */
CHDB_EXPORT const char * chdb_get(chdb_connection conn, const char * key);

//===--------------------------------------------------------------------===//
// Signal Handler Control
//===--------------------------------------------------------------------===//

/**
 * Controls whether chDB installs process-wide signal handlers.
 * Call BEFORE chdb_connect() or query_stable() to prevent chDB
 * from installing process-wide signal handlers.
 *
 * While disabled, no chDB entry point changes the disposition of any signal,
 * so a host that handles deadly signals itself -- a JVM recovering from SIGSEGV
 * as a NullPointerException, for instance -- keeps its handlers across every
 * call. Switching to 0 also takes back the handlers chDB installed while it was
 * enabled, as chdb_reset_signal_handlers() does.
 *
 * The flag is process-wide and sticky; one call per process is enough.
 *
 * @param enabled 1 to enable signal handlers (default), 0 to disable them
 */
CHDB_EXPORT void chdb_set_signal_handlers_enabled(int enabled);

/**
 * Resets the signal handlers installed by chDB back to SIG_DFL.
 * Useful when signal handlers were already installed and need to be removed,
 * e.g. to let the embedding process manage its own signal handling.
 *
 * Only signals chDB installed a handler for are touched; a handler owned by the
 * embedding process is left in place. When chDB installed nothing, this is a
 * no-op.
 */
CHDB_EXPORT void chdb_reset_signal_handlers(void);

//===--------------------------------------------------------------------===//
// Engine Shutdown
//===--------------------------------------------------------------------===//

/**
 * Stops the engine: joins every thread chDB started, so that no chDB thread is
 * alive once this returns. Call it before the host runs a teardown sequence of
 * its own — global destructors, a finalizing language runtime, a sanitizer exit
 * handler — which would otherwise race the still-running engine threads.
 *
 * Close every connection and destroy every result first. While a connection is
 * still open this does nothing and returns CHDBError, because tearing the engine
 * down under a live connection would leave it dangling.
 *
 * Once it starts, the library is closed for business for the rest of the process,
 * whether or not it manages to stop every thread: chdb_connect() then fails and
 * query_stable() must not be called. Calling this again is harmless -- it returns
 * CHDBSuccess if the engine is already stopped, and otherwise retries.
 *
 * Safe to call from any thread and concurrently with itself and with
 * chdb_connect(): callers are serialized, and a connect racing a shutdown either
 * gets in first and is counted, or arrives later and is refused.
 *
 * A C/C++/Go host must call this before its own runtime teardown or unloading
 * the library. OS thread reaping is not a substitute for Context/catalog
 * cleanup: C++ static destructors can run while those resources are still
 * referenced. CHDBError also means embedded cleanup was incomplete; do not
 * treat a zero connection count as proof that the engine stopped cleanly.
 *
 * @return CHDBSuccess once no chDB thread is left running, CHDBError if a
 *         connection is still open or some thread could not be stopped
 */
CHDB_EXPORT chdb_state chdb_shutdown(void);

#ifdef __cplusplus
}
#endif
