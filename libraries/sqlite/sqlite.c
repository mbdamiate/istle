#include "istle.h"

#include "connection.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

/*
 * The sqlite library: databases of SQLite, whose statements run in a thread for each connection
 * while the other fibers go on (ADR-060). connection.c has the thread, and this file turns values
 * into jobs, waits for them, and turns what comes of them into values.
 */

enum { BUSY_LIMIT = 5000 }; /* in milliseconds, unless the program gives another */

struct database {
    struct connection *connection;
    struct job *closing; /* once the program closes it, until it is closed */
};

struct transaction {
    struct connection *connection;
    int64_t number;
    bool ended;
};

/* What a fiber waits for. Programs never see it. */
struct request {
    struct connection *connection;
    struct job *job;
    const char *function; /* for faults */
    char *action;         /* for errors, such as "run the statement" */
    istle_value *rows;    /* pinned, those that came so far */
    size_t row_count;
    size_t row_capacity;
};

/* --- Resources --- */

static void release_database(void *data) {
    struct database *database = data;
    if (database->closing != NULL) {
        connection_abandon(database->connection, database->closing);
    }
    connection_release(database->connection);
    istle_free(database);
}

static istle_status close_database(istle_context *context, void *data, istle_stream_answer *answer);

static const istle_stream_operations database_operations = {.close = close_database};
static const istle_resource_type database_type = {
    .name = "database", .release = release_database, .stream = &database_operations};

/* Undoes the transaction, if the fiber that ran it ended before finishing it. */
static void release_transaction(void *data) {
    struct transaction *transaction = data;
    if (!transaction->ended) {
        struct job *job = job_create(JOB_ROLLBACK, transaction->number);
        atomic_store(&job->abandoned, true); /* nobody waits for it */
        connection_submit(transaction->connection, job);
    }
    connection_release(transaction->connection);
    istle_free(transaction);
}

static const istle_resource_type transaction_type = {.name = "transaction",
                                                     .release = release_transaction};

static void release_request(void *data) {
    struct request *request = data;
    if (request->job != NULL) {
        connection_abandon(request->connection, request->job);
    }
    connection_release(request->connection);
    for (size_t i = 0; i < request->row_count; i++) {
        istle_unpin(request->rows[i]);
    }
    istle_free(request->rows);
    istle_free(request->action);
    istle_free(request);
}

static const istle_resource_type request_type = {.name = "database request",
                                                 .release = release_request};

/* --- Faults and errors --- */

static istle_status fault_in(istle_context *context, const char *function, const char *reason) {
    size_t size = strlen(function) + strlen(reason) + sizeof ": ";
    char *message = istle_allocate(size);
    snprintf(message, size, "%s: %s", function, reason);
    istle_status status = istle_fault(context, message);
    istle_free(message);
    return status;
}

/* The primary code is the low byte of an extended one. */
static const char *error_kind(int code) {
    enum { BUSY = 5, LOCKED = 6, CONSTRAINT = 19 }; /* as in the documentation of SQLite */
    switch (code & 0xff) {
    case BUSY:
    case LOCKED:
        return "database-busy";
    case CONSTRAINT:
        return "constraint-failed";
    default:
        return "database-failed";
    }
}

/* Creates an error such as "cannot run the statement: no such table: people". */
static istle_status create_error(istle_context *context, const char *action, int code,
                                 const char *reason, istle_value *result) {
    size_t size = strlen(action) + strlen(reason) + sizeof "cannot : ";
    char *message = istle_allocate(size);
    snprintf(message, size, "cannot %s: %s", action, reason);
    istle_value pair[2];
    istle_status status = istle_keyword(context, "code", &pair[0]);
    if (status == ISTLE_OK) {
        pair[1] = istle_integer(context, code);
        istle_value details = istle_table(context, 1, pair);
        status = istle_error(context, error_kind(code), message, details, result);
        if (status != ISTLE_OK) { /* names in a damaged file can be anything but UTF-8 */
            status = istle_error(context, error_kind(code), "the database failed", details, result);
        }
    }
    istle_free(message);
    return status;
}

/* --- Rows --- */

/* Gives the value of a cell, or an error in *error if the language has no such value. */
static istle_status cell_value(istle_context *context, const struct cells *cells,
                               const struct cell *cell, istle_value *value, istle_value *error) {
    enum { MISMATCH = 20 }; /* SQLITE_MISMATCH */
    switch (cell->type) {
    case CELL_INTEGER:
        *value = istle_integer(context, cell->integer);
        return ISTLE_OK;
    case CELL_FLOAT:
        if (istle_float(context, cell->number, value) != ISTLE_OK) {
            return create_error(context, "read a row", MISMATCH, "a number is infinite", error);
        }
        return ISTLE_OK;
    case CELL_TEXT:
        if (istle_string(context, cells_bytes(cells, cell), cell->length, value) != ISTLE_OK) {
            return create_error(context, "read a row", MISMATCH, "a text is not valid UTF-8",
                                error);
        }
        return ISTLE_OK;
    case CELL_BYTES:
        *value = istle_buffer(context, cells_bytes(cells, cell), cell->length);
        return ISTLE_OK;
    case CELL_NIL:
        break;
    }
    *value = istle_nil(context);
    return ISTLE_OK;
}

static void keep_row(istle_context *context, struct request *request, istle_value row) {
    if (request->row_count == request->row_capacity) {
        request->row_capacity = request->row_capacity == 0 ? 16 : request->row_capacity * 2;
        request->rows =
            istle_reallocate(request->rows, request->row_capacity * sizeof(istle_value));
    }
    request->rows[request->row_count++] = istle_pin(context, row);
}

/* Fills in the pairs, two for each column, with the names of the columns. */
static istle_status name_pairs(istle_context *context, const struct cells *columns,
                               istle_value *pairs, istle_value *error) {
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < columns->count && status == ISTLE_OK && *error == NULL; i++) {
        status = cell_value(context, columns, &columns->items[i], &pairs[2 * i], error);
    }
    return status;
}

/* Turns the cells into rows, which the request keeps, or gives an error in *error. */
static istle_status add_rows(istle_context *context, struct request *request,
                             const struct cells *cells, istle_value *error) {
    const struct cells *columns = &request->job->columns;
    if (cells->count == 0) {
        return ISTLE_OK;
    }
    if (istle_limit_spend(context, cells->count,
                          cells->count * sizeof(struct cell) + cells->byte_count) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_value *pairs = istle_allocate(2 * columns->count * sizeof *pairs);
    istle_status status = name_pairs(context, columns, pairs, error);
    for (size_t i = 0; i < cells->count && status == ISTLE_OK && *error == NULL;) {
        istle_scope scope = istle_scope_open(context);
        for (size_t j = 0; j < columns->count && status == ISTLE_OK && *error == NULL; j++, i++) {
            status = cell_value(context, cells, &cells->items[i], &pairs[2 * j + 1], error);
        }
        if (status == ISTLE_OK && *error == NULL) {
            keep_row(context, request, istle_table(context, columns->count, pairs));
            istle_scope_close(context, scope);
        } /* otherwise the scope closes with the function, after the error is used */
    }
    istle_free(pairs);
    return status;
}

/* --- Waiting for jobs --- */

/* If the sign is there, it may be for others too, and it goes away here. */
static istle_status spread_sign(istle_context *context, struct connection *connection) {
    return connection_clear_sign(connection)
               ? istle_wake(context, connection_descriptor(connection))
               : ISTLE_OK;
}

/* Gives what came of a job that ended. The first argument is what the function gives, or nil. */
static istle_status finish(istle_context *context, const struct request *request,
                           istle_value success, istle_value *result) {
    const struct job *job = request->job;
    if (job->outcome == JOB_FAULTED) {
        return fault_in(context, request->function, job->message);
    }
    if (job->outcome == JOB_FAILED) {
        return create_error(context, request->action, job->code, job->message, result);
    }
    if (job->kind != JOB_STATEMENT) {
        *result = success;
    } else if (job->wants_rows) {
        *result = istle_vector(context, request->row_count, request->rows);
    } else {
        *result = istle_integer(context, job->changes);
    }
    return ISTLE_OK;
}

/*
 * Waits for the job of a request, the second argument. The first one is what to give if it succeeds
 * and, whatever the job is, what must not be released before it ends.
 */
static istle_status await_job(istle_context *context, size_t count, const istle_value *arguments,
                              istle_value *result) {
    void *data;
    if (istle_get_resource(context, arguments[1], &request_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct request *request = data;
    if (spread_sign(context, request->connection) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct cells rows = {0};
    enum job_state state = connection_check(request->connection, request->job, &rows);
    istle_value error = NULL;
    istle_status status = add_rows(context, request, &rows, &error);
    cells_release(&rows);
    if (status != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (error != NULL) { /* releasing the request gives up the rest */
        *result = error;
        return ISTLE_OK;
    }
    if (state == JOB_ENDED) {
        return finish(context, request, arguments[0], result);
    }
    istle_wait wait = {.descriptor = connection_descriptor(request->connection)};
    return istle_pause(context, &wait, await_job, count, arguments);
}

/* Submits the job, which it takes over, and waits for it. */
static istle_status run_job(istle_context *context, struct connection *connection, struct job *job,
                            const char *function, const char *action, istle_value success,
                            istle_value *result) {
    struct request *request = istle_allocate(sizeof *request);
    size_t size = strlen(action) + 1;
    *request = (struct request){
        .connection = connection, .job = job, .function = function, .action = istle_allocate(size)};
    memcpy(request->action, action, size);
    connection_retain(connection);
    connection_submit(connection, job);
    const istle_value arguments[] = {success, istle_resource(context, &request_type, request)};
    return await_job(context, 2, arguments, result);
}

/* --- sqlite/open-database and close --- */

struct options {
    bool read_only;
    int64_t busy_limit;
};

static istle_status read_option(istle_context *context, istle_value key, istle_value value,
                                struct options *options) {
    const char *name = "";
    if (istle_type_of(key) == ISTLE_KEYWORD && istle_get_keyword(context, key, &name) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (strcmp(name, "mode") == 0) {
        const char *mode = "";
        if (istle_type_of(value) == ISTLE_KEYWORD &&
            istle_get_keyword(context, value, &mode) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        options->read_only = strcmp(mode, "read") == 0;
        return options->read_only || strcmp(mode, "write") == 0
                   ? ISTLE_OK
                   : istle_fault(context, "sqlite/open-database: the mode is :read or :write");
    }
    if (strcmp(name, "busy-limit") == 0) {
        if (istle_type_of(value) != ISTLE_INTEGER ||
            istle_get_integer(context, value, &options->busy_limit) != ISTLE_OK ||
            options->busy_limit < 0) {
            return istle_fault(
                context, "sqlite/open-database: expected milliseconds, 0 or more, as :busy-limit");
        }
        return ISTLE_OK;
    }
    return istle_fault(context, "sqlite/open-database: the options are :mode and :busy-limit");
}

static istle_status read_options(istle_context *context, istle_value table,
                                 struct options *options) {
    size_t count;
    istle_value *pairs;
    if (istle_type_of(table) != ISTLE_TABLE) {
        return istle_fault(context, "sqlite/open-database: expected a table of options");
    }
    if (istle_get_pairs(context, table, &count, &pairs) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    istle_status status = ISTLE_OK;
    for (size_t i = 0; i < count && status == ISTLE_OK; i++) {
        status = read_option(context, pairs[2 * i], pairs[2 * i + 1], options);
    }
    istle_free(pairs);
    return status;
}

/* Gives the path, or NULL for a database in memory. */
static istle_status read_path(istle_context *context, istle_value value, const char **path) {
    static const char expected[] = "sqlite/open-database: expected a path, a string, or :memory";
    if (istle_type_of(value) == ISTLE_KEYWORD) {
        const char *name;
        if (istle_get_keyword(context, value, &name) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        *path = NULL;
        return strcmp(name, "memory") == 0 ? ISTLE_OK : istle_fault(context, expected);
    }
    size_t length;
    if (istle_type_of(value) != ISTLE_STRING) {
        return istle_fault(context, expected);
    }
    if (istle_get_string(context, value, path, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    return strlen(*path) == length
               ? ISTLE_OK
               : istle_fault(context, "sqlite/open-database: a path cannot have a null byte");
}

static istle_status open_database(istle_context *context, size_t count,
                                  const istle_value *arguments, istle_value *result) {
    enum { CANNOT_OPEN = 14 }; /* SQLITE_CANTOPEN */
    struct options options = {.read_only = false, .busy_limit = BUSY_LIMIT};
    const char *path = NULL;
    if (count != 1 && count != 2) {
        return istle_fault(context, "sqlite/open-database: expected a path and maybe options");
    }
    if (read_path(context, arguments[0], &path) != ISTLE_OK ||
        (count == 2 && read_options(context, arguments[1], &options) != ISTLE_OK)) {
        return ISTLE_FAULT;
    }
    const char *shown = path == NULL ? "a database in memory" : path;
    size_t size = strlen(shown) + sizeof "open ";
    char *action = istle_allocate(size);
    snprintf(action, size, "open %s", shown);
    struct connection *connection = connection_create(path, options.read_only, options.busy_limit);
    istle_status status;
    if (connection == NULL) {
        status = create_error(context, action, CANNOT_OPEN, strerror(errno), result);
    } else {
        struct database *database = istle_allocate(sizeof *database);
        *database = (struct database){.connection = connection};
        status = run_job(context, connection, job_create(JOB_OPEN, 0), "sqlite/open-database",
                         action, istle_resource(context, &database_type, database), result);
    }
    istle_free(action);
    return status;
}

/* Closes the database after what was asked of it before, a whole transaction included. */
static istle_status close_database(istle_context *context, void *data,
                                   istle_stream_answer *answer) {
    struct database *database = data;
    struct connection *connection = database->connection;
    if (database->closing == NULL) {
        connection_start_closing(connection);
        database->closing = job_create(JOB_CLOSE, 0);
        connection_submit(connection, database->closing);
    }
    if (spread_sign(context, connection) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct cells rows = {0};
    if (connection_check(connection, database->closing, &rows) == JOB_ENDED) {
        job_free(database->closing);
        database->closing = NULL;
    } else {
        answer->state = ISTLE_STREAM_NOT_READY;
        answer->wait.descriptor = connection_descriptor(connection);
    }
    return ISTLE_OK;
}

/* --- Statements --- */

static istle_status add_value(istle_context *context, const char *function, struct cells *cells,
                              istle_value value) {
    struct cell cell = {.type = CELL_NIL};
    const char *bytes;
    size_t length;
    bool truth;
    istle_status status = ISTLE_OK;
    switch (istle_type_of(value)) {
    case ISTLE_NIL:
        break;
    case ISTLE_BOOLEAN:
        cell.type = CELL_INTEGER;
        status = istle_get_boolean(context, value, &truth);
        cell.integer = status == ISTLE_OK && truth;
        break;
    case ISTLE_INTEGER:
        cell.type = CELL_INTEGER;
        status = istle_get_integer(context, value, &cell.integer);
        break;
    case ISTLE_FLOAT:
        cell.type = CELL_FLOAT;
        status = istle_get_float(context, value, &cell.number);
        break;
    case ISTLE_STRING:
        status = istle_get_string(context, value, &bytes, &length);
        if (status == ISTLE_OK) {
            cells_add_bytes(cells, CELL_TEXT, bytes, length);
        }
        return status;
    case ISTLE_BUFFER:
        status = istle_get_buffer(context, value, &bytes, &length);
        if (status == ISTLE_OK) {
            cells_add_bytes(cells, CELL_BYTES, bytes, length);
        }
        return status;
    default:
        return fault_in(context, function,
                        "a parameter is nil, a boolean, a number, a string or a buffer");
    }
    if (status == ISTLE_OK) {
        cells_add(cells, cell);
    }
    return status;
}

static istle_status add_name(istle_context *context, const char *function, struct cells *cells,
                             istle_value key) {
    const char *name;
    size_t length;
    if (istle_type_of(key) == ISTLE_KEYWORD) {
        if (istle_get_keyword(context, key, &name) != ISTLE_OK) {
            return ISTLE_FAULT;
        }
        length = strlen(name);
    } else if (istle_type_of(key) != ISTLE_STRING) {
        return fault_in(context, function, "the name of a parameter is a keyword or a string");
    } else if (istle_get_string(context, key, &name, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    cells_add_bytes(cells, CELL_TEXT, name, length);
    return ISTLE_OK;
}

/* Copies the parameters, a list or a vector by position or a table by name, into the job. */
static istle_status add_parameters(istle_context *context, const char *function, struct job *job,
                                   istle_value parameters) {
    istle_type type = istle_type_of(parameters);
    size_t count = 0;
    istle_value *values = NULL;
    istle_status status;
    if (type == ISTLE_TABLE) {
        job->has_names = true;
        status = istle_get_pairs(context, parameters, &count, &values);
    } else if (type == ISTLE_VECTOR || type == ISTLE_LIST) {
        status = istle_get_elements(context, parameters, &count, &values);
    } else {
        return fault_in(context, function, "expected a vector or a table of parameters");
    }
    if (status == ISTLE_OK) {
        status = istle_limit_spend(context, count, 0);
    }
    size_t step = job->has_names ? 2 : 1;
    for (size_t i = 0; i < count && status == ISTLE_OK; i++) {
        if (job->has_names) {
            status = add_name(context, function, &job->names, values[step * i]);
        }
        if (status == ISTLE_OK) {
            status = add_value(context, function, &job->values, values[step * i + step - 1]);
        }
    }
    istle_free(values);
    return status;
}

/* Finds the connection of a database or a transaction, and the number of the transaction. */
static istle_status find_connection(istle_context *context, const char *function, istle_value value,
                                    struct connection **connection, int64_t *transaction) {
    void *data;
    *transaction = 0;
    if (istle_get_resource(context, value, &database_type, &data) == ISTLE_OK) {
        *connection = ((const struct database *)data)->connection;
        return connection_is_closing(*connection)
                   ? fault_in(context, function, "the database is closed")
                   : ISTLE_OK;
    }
    if (istle_get_resource(context, value, &transaction_type, &data) != ISTLE_OK) {
        return fault_in(context, function, "expected a database or a transaction");
    }
    const struct transaction *found = data;
    *connection = found->connection;
    *transaction = found->number;
    return found->ended ? fault_in(context, function, "the transaction has ended") : ISTLE_OK;
}

static istle_status run_statement(istle_context *context, const char *function, bool wants_rows,
                                  size_t count, const istle_value *arguments, istle_value *result) {
    struct connection *connection = NULL;
    int64_t transaction;
    const char *source;
    size_t length;
    if (count != 2 && count != 3) {
        return fault_in(context, function, "expected a database, a statement and maybe parameters");
    }
    if (find_connection(context, function, arguments[0], &connection, &transaction) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (istle_type_of(arguments[1]) != ISTLE_STRING) {
        return fault_in(context, function, "expected a statement, a string");
    }
    if (istle_get_string(context, arguments[1], &source, &length) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    if (strlen(source) != length) {
        return fault_in(context, function, "a statement cannot have a null byte");
    }
    struct job *job = job_create(JOB_STATEMENT, transaction);
    job->wants_rows = wants_rows;
    job->source = istle_allocate(length + 1);
    memcpy(job->source, source, length + 1);
    job->source_length = length;
    if (count == 3 && add_parameters(context, function, job, arguments[2]) != ISTLE_OK) {
        job_free(job);
        return ISTLE_FAULT;
    }
    return run_job(context, connection, job, function, "run the statement", arguments[0], result);
}

static istle_status query_database(istle_context *context, size_t count,
                                   const istle_value *arguments, istle_value *result) {
    return run_statement(context, "sqlite/query-database", true, count, arguments, result);
}

static istle_status execute_statement(istle_context *context, size_t count,
                                      const istle_value *arguments, istle_value *result) {
    return run_statement(context, "sqlite/execute-statement", false, count, arguments, result);
}

/* --- Transactions --- */

static istle_status begin_transaction(istle_context *context, istle_value value, istle_value action,
                                      istle_value *result) {
    static const char function[] = "sqlite/run-transaction";
    void *data;
    if (istle_get_resource(context, value, &database_type, &data) != ISTLE_OK) {
        return fault_in(context, function, "expected a database");
    }
    if (istle_type_of(action) != ISTLE_FUNCTION) {
        return fault_in(context, function, "expected a function that receives the transaction");
    }
    struct connection *connection = ((const struct database *)data)->connection;
    if (connection_is_closing(connection)) {
        return fault_in(context, function, "the database is closed");
    }
    struct transaction *transaction = istle_allocate(sizeof *transaction);
    *transaction = (struct transaction){.connection = connection,
                                        .number = connection_new_transaction(connection)};
    connection_retain(connection);
    /* If the fiber is cancelled from here on, releasing it undoes whatever was started. */
    istle_value resource = istle_resource(context, &transaction_type, transaction);
    return run_job(context, connection, job_create(JOB_BEGIN, transaction->number), function,
                   "start a transaction", resource, result);
}

/*
 * What sqlite.ist needs: (step :begin database action) gives the transaction, and
 * (step :commit transaction) and (step :undo transaction) end it and give nil.
 */
static istle_status step_transaction(istle_context *context, size_t count,
                                     const istle_value *arguments, istle_value *result) {
    const char *step = "";
    void *data;
    if (count < 2 || istle_get_keyword(context, arguments[0], &step) != ISTLE_OK) {
        return istle_fault(context, "sqlite/run-transaction: expected a database and a function");
    }
    if (count == 3) {
        return begin_transaction(context, arguments[1], arguments[2], result);
    }
    if (istle_get_resource(context, arguments[1], &transaction_type, &data) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    struct transaction *transaction = data;
    transaction->ended = true; /* for whoever still has it, even while it commits */
    bool commits = strcmp(step, "commit") == 0;
    struct job *job = job_create(commits ? JOB_COMMIT : JOB_ROLLBACK, transaction->number);
    return run_job(context, transaction->connection, job, "sqlite/run-transaction",
                   "commit the transaction", istle_nil(context), result);
}

/* --- The library --- */

static const unsigned char source[] = {
#include "sqlite_source.inc"
};

istle_init istle_sqlite_init;

/* The source gives sqlite/run-transaction. It has no name, so that faults point to the program. */
istle_status istle_sqlite_init(istle_context *context) {
    static const char *const documentation[][2] = {
        {"open-database",
         "`(sqlite/open-database path options)`: opens the database in a file, which it creates if "
         "there "
         "is none, or a new one in memory if the path is `:memory`. Of the options, `:mode` can be "
         "`:read`, and `:busy-limit` is how long to wait for other programs, in milliseconds."},
        {"query-database",
         "`(sqlite/query-database database statement parameters)`: runs a statement of SQL that "
         "gives "
         "rows, and gives a vector of tables whose keys are the names of the columns."},
        {"execute-statement", "`(sqlite/execute-statement database statement parameters)`: runs a "
                              "statement of SQL that gives "
                              "no rows, and gives how many rows it inserted, changed or deleted."},
        {"run-transaction",
         "`(sqlite/run-transaction database action)`: calls the action with a transaction, to use "
         "in "
         "place of the database, and gives its value. Everything is kept, or nothing if that value "
         "is an error."},
    };
    istle_value run_transaction;
    if (istle_library_declare(context, "sqlite", ISTLE_ABI_VERSION) != ISTLE_OK ||
        istle_function_register(context, "open-database", open_database) != ISTLE_OK ||
        istle_function_register(context, "query-database", query_database) != ISTLE_OK ||
        istle_function_register(context, "execute-statement", execute_statement) != ISTLE_OK ||
        istle_function_register(context, "run-transaction", step_transaction) != ISTLE_OK ||
        istle_evaluate(context, NULL, (const char *)source, sizeof source, &run_transaction) !=
            ISTLE_OK ||
        istle_global_define(context, "run-transaction", run_transaction) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    for (size_t i = 0; i < sizeof documentation / sizeof documentation[0]; i++) {
        if (istle_documentation_set(context, documentation[i][0], documentation[i][1]) !=
            ISTLE_OK) {
            return ISTLE_FAULT;
        }
    }
    return ISTLE_OK;
}
