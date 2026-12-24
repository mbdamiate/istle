#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and so does macOS */

#include "connection.h"

#include "istle.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if defined(__has_include)
#if !__has_include(<sqlite3.h>)
#error "SQLite not found: install libsqlite3-dev, or give SQLITE_CFLAGS and SQLITE_LIBS to make"
#endif
#endif
#include <sqlite3.h>

#if SQLITE_VERSION_NUMBER < 3037000
#error "SQLite 3.37 or later is needed"
#endif

enum {
    STACK_SIZE = 8 << 20,     /* of the thread, as that of a main thread */
    PIECE_CELLS = 4096,       /* rows are handed over from this many cells on */
    PIECE_BYTES = 256 << 10,  /* or this many bytes */
    PROGRESS_INTERVAL = 1000, /* instructions of SQLite between looks at whether to stop */
    LONGEST_NAP = 50          /* in milliseconds, while another program holds the database */
};

struct connection {
    int owners; /* only for the thread of the context, as the next three */
    bool closing;
    int64_t last_transaction;
    pthread_t thread;

    char *path; /* NULL for a database in memory */
    bool read_only;
    int64_t busy_limit; /* in milliseconds */
    int reader;         /* of a pipe that has a byte while there is a sign */
    int writer;

    pthread_mutex_t lock; /* of all that follows, and of the state of the jobs */
    pthread_cond_t changed;
    struct job *first;
    struct job *running;
    bool signalled;
    bool ended;          /* the thread takes no more jobs */
    atomic_bool dropped; /* nobody has the connection anymore */
    sqlite3 *shared;     /* the database while it can be interrupted, or NULL */

    /* Only for the thread of the connection. */
    sqlite3 *database;
    int64_t active;     /* the transaction in progress, or 0 */
    bool is_internal;   /* the statement is of this file, which can start and end transactions */
    const char *denial; /* why authorize refused the statement, or NULL */
    int64_t busy_since;
    int directory;    /* of the file, only on macOS, or -1: see reach_disk */
    bool has_written; /* since the last time that the disk was reached */
};

/* --- Values between the threads --- */

void cells_add(struct cells *cells, struct cell cell) {
    if (cells->count == cells->capacity) {
        cells->capacity = cells->capacity == 0 ? 16 : cells->capacity * 2;
        cells->items = istle_reallocate(cells->items, cells->capacity * sizeof *cells->items);
    }
    cells->items[cells->count++] = cell;
}

void cells_add_bytes(struct cells *cells, enum cell_type type, const void *bytes, size_t length) {
    if (cells->byte_capacity - cells->byte_count < length) {
        size_t capacity = cells->byte_capacity * 2;
        size_t needed = cells->byte_count + length;
        cells->byte_capacity = capacity < needed ? needed : capacity;
        cells->bytes = istle_reallocate(cells->bytes, cells->byte_capacity);
    }
    if (length > 0) {
        memcpy(cells->bytes + cells->byte_count, bytes, length);
    }
    cells_add(cells, (struct cell){.type = type, .start = cells->byte_count, .length = length});
    cells->byte_count += length;
}

const char *cells_bytes(const struct cells *cells, const struct cell *cell) {
    return cells->bytes == NULL ? "" : cells->bytes + cell->start;
}

void cells_release(struct cells *cells) {
    istle_free(cells->items);
    istle_free(cells->bytes);
    *cells = (struct cells){0};
}

/* --- Jobs --- */

struct job *job_create(enum job_kind kind, int64_t transaction) {
    struct job *job = istle_allocate(sizeof *job);
    *job = (struct job){.kind = kind, .state = JOB_QUEUED, .transaction = transaction};
    atomic_init(&job->abandoned, false);
    return job;
}

void job_free(struct job *job) {
    istle_free(job->source);
    istle_free(job->message);
    cells_release(&job->names);
    cells_release(&job->values);
    cells_release(&job->columns);
    cells_release(&job->rows);
    istle_free(job);
}

static void set_outcome(struct job *job, enum job_outcome outcome, int code, const char *message) {
    size_t size = strlen(message) + 1;
    istle_free(job->message);
    job->message = istle_allocate(size);
    memcpy(job->message, message, size);
    job->outcome = outcome;
    job->code = code;
}

static void fault(struct job *job, const char *message) {
    set_outcome(job, JOB_FAULTED, 0, message);
}

/* Takes the message from the database, so it comes before anything else is asked of it. */
static void fail(struct connection *connection, struct job *job) {
    set_outcome(job, JOB_FAILED, sqlite3_extended_errcode(connection->database),
                sqlite3_errmsg(connection->database));
}

/* --- The allocator of the core, for SQLite --- */

/* SQLite asks for the size of what it allocated, which is kept before it. */
union header {
    size_t size;
    max_align_t alignment;
};

static void *allocate(int size) {
    union header *header = istle_allocate(sizeof *header + (size_t)size);
    header->size = (size_t)size;
    return header + 1;
}

static void release(void *memory) {
    if (memory != NULL) {
        istle_free((union header *)memory - 1);
    }
}

static void *reallocate(void *memory, int size) {
    union header *header = memory == NULL ? NULL : (union header *)memory - 1;
    header = istle_reallocate(header, sizeof *header + (size_t)size);
    header->size = (size_t)size;
    return header + 1;
}

static int size_of(void *memory) {
    return memory == NULL ? 0 : (int)((const union header *)memory - 1)->size;
}

static int round_up(int size) { return (size + 7) & ~7; }

static int start_allocator(void *data) {
    (void)data;
    return SQLITE_OK;
}

static void stop_allocator(void *data) { (void)data; }

/* If something else in the process already uses SQLite, this fails and its allocator stays. */
static void configure(void) {
    static const sqlite3_mem_methods methods = {allocate, release,         reallocate,     size_of,
                                                round_up, start_allocator, stop_allocator, NULL};
    sqlite3_config(SQLITE_CONFIG_MALLOC, &methods);
}

/* --- What SQLite calls while a statement runs --- */

static bool should_stop(const struct connection *connection) {
    const struct job *job = connection->running; /* only this thread changes it */
    return atomic_load(&connection->dropped) || (job != NULL && atomic_load(&job->abandoned));
}

static int check_progress(void *data) { return should_stop(data) ? 1 : 0; }

/* In milliseconds. Never goes back. */
static int64_t read_clock(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

/* Sleeps for a moment while another connection holds the database. Gives 0 to stop trying. */
static int wait_while_busy(void *data, int count) {
    struct connection *connection = data;
    int64_t now = read_clock();
    if (count == 0) {
        connection->busy_since = now;
    }
    int64_t left = connection->busy_limit - (now - connection->busy_since);
    if (left <= 0 || should_stop(connection)) {
        return 0;
    }
    int64_t nap = count < LONGEST_NAP ? count + 1 : LONGEST_NAP;
    nap = nap < left ? nap : left;
    nanosleep(&(struct timespec){.tv_nsec = (long)nap * 1000000}, NULL);
    return 1;
}

/*
 * Only this file starts and ends transactions: one that a statement left open would take in what
 * other fibers do. A savepoint outside of a transaction starts one too. A database opened to read
 * stays that way.
 */
static int authorize(void *data, int action, const char *first, const char *second,
                     const char *database, const char *trigger) {
    (void)second;
    (void)database;
    (void)trigger;
    struct connection *connection = data;
    if (connection->is_internal) {
        return SQLITE_OK;
    }
    if (action == SQLITE_TRANSACTION || (action == SQLITE_SAVEPOINT && connection->active == 0)) {
        connection->denial = "transactions start and end with sqlite/run-transaction";
        return SQLITE_DENY;
    }
    if (action == SQLITE_PRAGMA && connection->read_only &&
        sqlite3_stricmp(first, "query_only") == 0) {
        connection->denial = "the database was opened only to read";
        return SQLITE_DENY;
    }
    return SQLITE_OK;
}

/* --- Running jobs, in the thread of the connection --- */

static bool run_internal(struct connection *connection, const char *source) {
    connection->is_internal = true;
    int code = sqlite3_exec(connection->database, source, NULL, NULL, NULL);
    connection->is_internal = false;
    return code == SQLITE_OK;
}

/* SQLite does not call wait_while_busy for every lock that a change to WAL needs. */
static bool use_write_ahead_log(struct connection *connection) {
    for (int count = 0; !run_internal(connection, "pragma journal_mode = wal"); count++) {
        if (sqlite3_errcode(connection->database) != SQLITE_BUSY ||
            wait_while_busy(connection, count) == 0) {
            return false;
        }
    }
    return true;
}

/*
 * The SQLite of macOS never uses F_FULLFSYNC, whatever fullfsync says: it only keeps the order in
 * which the disk writes, so a loss of power can take away the last transactions that it confirmed.
 * F_FULLFSYNC empties the cache of the whole disk, so any descriptor there does. That of the
 * directory is used because closing one of the file itself would let go of the locks of SQLite.
 */
static void open_directory(struct connection *connection) {
#ifdef F_FULLFSYNC
    const char *file = sqlite3_db_filename(connection->database, "main"); /* a full path */
    const char *end = file == NULL ? NULL : strrchr(file, '/');
    if (end == NULL || connection->path == NULL || connection->read_only) {
        return;
    }
    size_t length = end == file ? 1 : (size_t)(end - file);
    char *directory = istle_allocate(length + 1);
    memcpy(directory, file, length);
    directory[length] = '\0';
    connection->directory = open(directory, O_RDONLY | O_CLOEXEC);
    istle_free(directory);
#else
    (void)connection;
#endif
}

/* After a success that ended a transaction. Fails the job if what it wrote may not be on the disk.
 */
static void reach_disk(struct connection *connection, struct job *job) {
#ifdef F_FULLFSYNC
    if (!connection->has_written || connection->directory < 0) {
        return;
    }
    int outcome;
    do {
        outcome = fcntl(connection->directory, F_FULLFSYNC);
    } while (outcome < 0 && errno == EINTR);
    if (outcome < 0 && errno != ENOTSUP && errno != EOPNOTSUPP && errno != ENOTTY &&
        errno != EINVAL) {
        set_outcome(job, JOB_FAILED, SQLITE_IOERR_FSYNC,
                    "what it changed is there, but may not survive a loss of power");
    }
#else
    (void)job;
#endif
    connection->has_written = false;
}

static void share(struct connection *connection, sqlite3 *database) {
    pthread_mutex_lock(&connection->lock);
    connection->shared = database;
    pthread_mutex_unlock(&connection->lock);
}

static void close_database(struct connection *connection) {
    share(connection, NULL);
    sqlite3_close(connection->database); /* no statement is left, so it cannot fail */
    connection->database = NULL;
    if (connection->directory >= 0) {
        close(connection->directory);
        connection->directory = -1;
    }
}

static bool prepare_database(struct connection *connection) {
    sqlite3 *database = connection->database;
    sqlite3_extended_result_codes(database, 1);
    sqlite3_busy_handler(database, wait_while_busy, connection);
    sqlite3_progress_handler(database, PROGRESS_INTERVAL, check_progress, connection);
    sqlite3_set_authorizer(database, authorize, connection);
    if (!run_internal(connection, "pragma foreign_keys = on;"
                                  "pragma synchronous = full;"
                                  "pragma fullfsync = on;"
                                  "pragma checkpoint_fullfsync = on") ||
        (connection->read_only && !run_internal(connection, "pragma query_only = on"))) {
        return false;
    }
    if (connection->path == NULL) {
        return true;
    }
    int keep = 0; /* macOS keeps the files of the log after closing, unless told not to */
    sqlite3_file_control(database, "main", SQLITE_FCNTL_PERSIST_WAL, &keep);
    /* Reading the version finds out whether the file is a database at all. */
    return run_internal(connection, "pragma schema_version") &&
           (connection->read_only || use_write_ahead_log(connection));
}

static void open_database(struct connection *connection, struct job *job) {
    /* SQLite gives a meaning of its own to "", to ":memory:" and to what starts with "file:". */
    const char *path = connection->path == NULL ? ":memory:" : connection->path;
    const char *prefix = connection->path == NULL || path[0] == '/' ? "" : "./";
    size_t size = strlen(prefix) + strlen(path) + 1;
    char *name = istle_allocate(size);
    snprintf(name, size, "%s%s", prefix, path);
    /*
     * SQLITE_OPEN_READONLY could not read a database whose log nobody has open, as it cannot make
     * the files of the log. query_only stops the statements that write instead.
     */
    int flags = connection->read_only && connection->path != NULL
                    ? SQLITE_OPEN_READWRITE
                    : SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE;
    int code = sqlite3_open_v2(name, &connection->database, flags | SQLITE_OPEN_NOMUTEX, NULL);
    istle_free(name);
    if (code == SQLITE_OK) {
        share(connection, connection->database);
        if (prepare_database(connection)) {
            open_directory(connection);
            return;
        }
    }
    fail(connection, job);
    close_database(connection);
}

static bool bind_value(sqlite3_stmt *statement, int index, const struct cells *values,
                       const struct cell *cell) {
    const char *bytes = cells_bytes(values, cell);
    switch (cell->type) {
    case CELL_INTEGER:
        return sqlite3_bind_int64(statement, index, cell->integer) == SQLITE_OK;
    case CELL_FLOAT:
        return sqlite3_bind_double(statement, index, cell->number) == SQLITE_OK;
    case CELL_TEXT:
        return sqlite3_bind_text64(statement, index, bytes, cell->length, SQLITE_STATIC,
                                   SQLITE_UTF8) == SQLITE_OK;
    case CELL_BYTES:
        return sqlite3_bind_blob64(statement, index, bytes, cell->length, SQLITE_STATIC) ==
               SQLITE_OK;
    case CELL_NIL:
        break;
    }
    return sqlite3_bind_null(statement, index) == SQLITE_OK;
}

/* Gives the position of a name among the names of the job, or their count. */
static size_t find_name(const struct job *job, const char *name) {
    size_t length = strlen(name);
    size_t i = 0;
    for (; i < job->names.count; i++) {
        const struct cell *cell = &job->names.items[i];
        if (cell->length == length && memcmp(cells_bytes(&job->names, cell), name, length) == 0) {
            break;
        }
    }
    return i;
}

static void fault_about_name(struct job *job, const char *format, const char *name) {
    char message[160];
    snprintf(message, sizeof message, format, name);
    fault(job, message);
}

/* Faults, giving false, unless the statement has exactly these parameters. */
static bool bind_values(struct connection *connection, struct job *job, sqlite3_stmt *statement) {
    int count = sqlite3_bind_parameter_count(statement);
    if (!job->has_names && (size_t)count != job->values.count) {
        char message[96];
        snprintf(message, sizeof message, "expected %d values for the parameters, got %zu", count,
                 job->values.count);
        fault(job, message);
        return false;
    }
    if (job->has_names) {
        for (size_t i = 0; i < job->names.count; i++) {
            const struct cell *cell = &job->names.items[i];
            const char *name = cells_bytes(&job->names, cell);
            bool found = false;
            for (int index = 1; index <= count && !found; index++) {
                const char *parameter = sqlite3_bind_parameter_name(statement, index);
                found = parameter != NULL && strlen(parameter + 1) == cell->length &&
                        memcmp(parameter + 1, name, cell->length) == 0;
            }
            if (!found) {
                char shown[64];
                snprintf(shown, sizeof shown, "%.*s", (int)(cell->length < 60 ? cell->length : 60),
                         name);
                fault_about_name(job, "the statement has no parameter named %s", shown);
                return false;
            }
        }
    }
    for (int index = 1; index <= count; index++) {
        const char *parameter = sqlite3_bind_parameter_name(statement, index);
        bool by_position = parameter == NULL || parameter[0] == '?';
        if (by_position == job->has_names) {
            fault(job, job->has_names ? "the statement has parameters without a name, which take a "
                                        "vector"
                                      : "the statement has parameters with names, which take a "
                                        "table");
            return false;
        }
        size_t position = job->has_names ? find_name(job, parameter + 1) : (size_t)index - 1;
        if (position >= job->values.count) {
            fault_about_name(job, "there is no value for the parameter %s", parameter);
            return false;
        }
        if (!bind_value(statement, index, &job->values, &job->values.items[position])) {
            fail(connection, job);
            return false;
        }
    }
    return true;
}

/* Prepares the only statement of the job, or gives NULL with the outcome set. */
static sqlite3_stmt *prepare(struct connection *connection, struct job *job) {
    sqlite3_stmt *statement = NULL;
    const char *rest = NULL;
    if (job->source_length > INT32_MAX - 1) {
        set_outcome(job, JOB_FAILED, SQLITE_TOOBIG, sqlite3_errstr(SQLITE_TOOBIG));
        return NULL;
    }
    connection->denial = NULL;
    if (sqlite3_prepare_v2(connection->database, job->source, (int)job->source_length + 1,
                           &statement, &rest) != SQLITE_OK) {
        if (connection->denial != NULL) {
            fault(job, connection->denial);
        } else {
            fail(connection, job);
        }
        return NULL;
    }
    if (statement == NULL) {
        fault(job, "expected a statement, got none");
        return NULL;
    }
    sqlite3_stmt *another = NULL;
    int code = sqlite3_prepare_v2(connection->database, rest, -1, &another, NULL);
    sqlite3_finalize(another);
    if (code != SQLITE_OK || another != NULL) { /* only spaces and comments can follow */
        sqlite3_finalize(statement);
        fault(job, "expected a single statement");
        return NULL;
    }
    return statement;
}

/* Faults, giving false, if the rows are not what the function gives or if a name repeats. */
static bool describe_columns(struct job *job, sqlite3_stmt *statement) {
    int count = sqlite3_column_count(statement);
    if (job->wants_rows != (count > 0)) {
        fault(job, job->wants_rows
                       ? "the statement gives no rows, so it is for sqlite/execute-statement"
                       : "the statement gives rows, so it is for sqlite/query-database");
        return false;
    }
    for (int i = 0; i < count; i++) {
        const char *name = sqlite3_column_name(statement, i);
        size_t length = strlen(name);
        for (size_t j = 0; j < job->columns.count; j++) {
            const struct cell *other = &job->columns.items[j];
            if (other->length == length &&
                memcmp(cells_bytes(&job->columns, other), name, length) == 0) {
                fault_about_name(job, "two columns are named %s: rename one with as", name);
                return false;
            }
        }
        cells_add_bytes(&job->columns, CELL_TEXT, name, length);
    }
    return true;
}

static void read_row(struct job *job, sqlite3_stmt *statement) {
    for (int i = 0; i < (int)job->columns.count; i++) {
        switch (sqlite3_column_type(statement, i)) {
        case SQLITE_INTEGER:
            cells_add(&job->rows, (struct cell){.type = CELL_INTEGER,
                                                .integer = sqlite3_column_int64(statement, i)});
            break;
        case SQLITE_FLOAT:
            cells_add(&job->rows, (struct cell){.type = CELL_FLOAT,
                                                .number = sqlite3_column_double(statement, i)});
            break;
        case SQLITE_TEXT: {
            const void *text = sqlite3_column_text(statement, i); /* before its length */
            cells_add_bytes(&job->rows, CELL_TEXT, text,
                            (size_t)sqlite3_column_bytes(statement, i));
            break;
        }
        case SQLITE_BLOB: {
            const void *bytes = sqlite3_column_blob(statement, i);
            cells_add_bytes(&job->rows, CELL_BYTES, bytes,
                            (size_t)sqlite3_column_bytes(statement, i));
            break;
        }
        default:
            cells_add(&job->rows, (struct cell){.type = CELL_NIL});
        }
    }
}

/* With the lock. */
static void give_sign(struct connection *connection) {
    if (!connection->signalled) {
        while (write(connection->writer, "", 1) < 0 && errno == EINTR) {
        }
        connection->signalled = true;
    }
}

/* Waits until the rows are taken. Gives false if nobody wants them anymore. */
static bool hand_over_rows(struct connection *connection, struct job *job) {
    pthread_mutex_lock(&connection->lock);
    job->state = JOB_HAS_ROWS;
    give_sign(connection);
    while (job->state == JOB_HAS_ROWS && !atomic_load(&job->abandoned)) {
        pthread_cond_wait(&connection->changed, &connection->lock);
    }
    bool wanted = !atomic_load(&job->abandoned);
    pthread_mutex_unlock(&connection->lock);
    return wanted;
}

static void run_prepared(struct connection *connection, struct job *job, sqlite3_stmt *statement) {
    int64_t before = sqlite3_total_changes64(connection->database);
    int code;
    while ((code = sqlite3_step(statement)) == SQLITE_ROW) {
        read_row(job, statement);
        bool is_enough = job->rows.count >= PIECE_CELLS || job->rows.byte_count >= PIECE_BYTES;
        if (is_enough && !hand_over_rows(connection, job)) {
            return;
        }
    }
    if (code != SQLITE_DONE) {
        fail(connection, job);
        return;
    }
    if (sqlite3_total_changes64(connection->database) != before) {
        /* Otherwise this count is still that of an earlier statement. */
        job->changes = sqlite3_changes64(connection->database);
    }
    if (sqlite3_stmt_readonly(statement) == 0) {
        connection->has_written = true;
    }
    if (connection->active == 0) {
        reach_disk(connection, job);
    }
}

/* Some failures, such as a full disk, make SQLite undo the whole transaction by itself. */
static bool is_undone(const struct connection *connection) {
    return sqlite3_get_autocommit(connection->database) != 0;
}

/* Faults or fails, giving false, unless the transaction of the job is in progress. */
static bool check_transaction(struct connection *connection, struct job *job) {
    if (job->transaction != connection->active) {
        fault(job, "the transaction has ended");
        return false;
    }
    if (job->transaction != 0 && is_undone(connection)) {
        set_outcome(job, JOB_FAILED, SQLITE_ABORT, "an earlier failure undid the transaction");
        return false;
    }
    return true;
}

static void run_statement(struct connection *connection, struct job *job) {
    if (!check_transaction(connection, job)) {
        return;
    }
    sqlite3_stmt *statement = prepare(connection, job);
    if (statement == NULL) {
        return;
    }
    if (describe_columns(job, statement) && bind_values(connection, job, statement)) {
        run_prepared(connection, job, statement);
    }
    sqlite3_finalize(statement);
}

static void begin_transaction(struct connection *connection, struct job *job) {
    /* Taking the only place to write at once leaves no later statement to find it taken. */
    if (run_internal(connection, connection->read_only ? "begin" : "begin immediate")) {
        connection->active = job->transaction;
    } else {
        fail(connection, job);
    }
}

/*
 * Whoever gives up the job can interrupt it at any moment, but never its rollback: that would leave
 * the transaction open, with what the next jobs do in it. An interruption from before does not
 * count, since SQLite forgets it when a statement starts and no other is running.
 */
static void undo_transaction(struct connection *connection) {
    if (!is_undone(connection)) {
        share(connection, NULL);
        run_internal(connection, "rollback");
        share(connection, connection->database);
    }
    connection->has_written = false;
    connection->active = 0;
}

static void commit_transaction(struct connection *connection, struct job *job) {
    if (job->transaction != connection->active) {
        fault(job, "the transaction has ended");
        return;
    }
    if (check_transaction(connection, job)) {
        if (run_internal(connection, "commit")) {
            reach_disk(connection, job);
        } else {
            fail(connection, job);
        }
    }
    undo_transaction(connection); /* which does nothing after a success */
}

static void run_job(struct connection *connection, struct job *job) {
    switch (job->kind) {
    case JOB_OPEN:
        open_database(connection, job);
        break;
    case JOB_STATEMENT:
        run_statement(connection, job);
        break;
    case JOB_BEGIN:
        begin_transaction(connection, job);
        break;
    case JOB_COMMIT:
        commit_transaction(connection, job);
        break;
    case JOB_ROLLBACK:
        if (job->transaction == connection->active) {
            undo_transaction(connection);
        }
        break;
    case JOB_CLOSE:
        close_database(connection);
        break;
    }
}

/* Takes out the first job that can run: during a transaction, only its own can. With the lock. */
static struct job *next_job(struct connection *connection) {
    struct job **link = &connection->first;
    while (*link != NULL && connection->active != 0 && (*link)->transaction != connection->active) {
        link = &(*link)->next;
    }
    struct job *job = *link;
    if (job != NULL) {
        *link = job->next;
        job->next = NULL;
    }
    return job;
}

/* With the lock. */
static void end_job(struct connection *connection, struct job *job) {
    if (atomic_load(&job->abandoned)) {
        job_free(job);
        return;
    }
    job->state = JOB_ENDED;
    give_sign(connection);
}

static void *run_thread(void *data) {
    struct connection *connection = data;
    bool is_open = true;
    pthread_mutex_lock(&connection->lock);
    while (is_open) {
        struct job *job = next_job(connection);
        if (job == NULL) {
            if (atomic_load(&connection->dropped)) {
                break;
            }
            pthread_cond_wait(&connection->changed, &connection->lock);
            continue;
        }
        connection->running = job;
        job->state = JOB_RUNNING;
        pthread_mutex_unlock(&connection->lock);
        run_job(connection, job);
        pthread_mutex_lock(&connection->lock);
        connection->running = NULL;
        is_open = connection->database != NULL;
        end_job(connection, job);
    }
    connection->ended = true;
    while (connection->first != NULL) {
        struct job *job = connection->first;
        connection->first = job->next;
        fault(job, "the database is closed");
        end_job(connection, job);
    }
    pthread_mutex_unlock(&connection->lock);
    if (connection->database != NULL) { /* which undoes a transaction left open */
        close_database(connection);
    }
    return NULL;
}

/* --- For the thread of the context --- */

/* Gives 0 or the reason why it failed. Signals stay with the threads of the program. */
static int start_thread(struct connection *connection) {
    pthread_attr_t attributes;
    int failure = pthread_attr_init(&attributes);
    if (failure != 0) {
        return failure;
    }
    pthread_attr_setstacksize(&attributes, STACK_SIZE);
    sigset_t all;
    sigset_t previous;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &previous);
    failure = pthread_create(&connection->thread, &attributes, run_thread, connection);
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    pthread_attr_destroy(&attributes);
    return failure;
}

static void free_connection(struct connection *connection) {
    close(connection->reader);
    close(connection->writer);
    pthread_cond_destroy(&connection->changed);
    pthread_mutex_destroy(&connection->lock);
    istle_free(connection->path);
    istle_free(connection);
}

struct connection *connection_create(const char *path, bool read_only, int64_t busy_limit) {
    static pthread_once_t configured = PTHREAD_ONCE_INIT;
    pthread_once(&configured, configure);
    int ends[2];
    if (pipe(ends) != 0) {
        return NULL;
    }
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    struct connection *connection = istle_allocate(sizeof *connection);
    *connection = (struct connection){.owners = 1,
                                      .read_only = read_only,
                                      .busy_limit = busy_limit,
                                      .reader = ends[0],
                                      .writer = ends[1],
                                      .directory = -1};
    if (path != NULL) {
        size_t size = strlen(path) + 1;
        connection->path = istle_allocate(size);
        memcpy(connection->path, path, size);
    }
    atomic_init(&connection->dropped, false);
    pthread_mutex_init(&connection->lock, NULL);
    pthread_cond_init(&connection->changed, NULL);
    int failure = start_thread(connection);
    if (failure != 0) {
        free_connection(connection);
        errno = failure;
        return NULL;
    }
    return connection;
}

void connection_retain(struct connection *connection) { connection->owners++; }

void connection_release(struct connection *connection) {
    if (--connection->owners > 0) {
        return;
    }
    pthread_mutex_lock(&connection->lock);
    atomic_store(&connection->dropped, true);
    pthread_cond_signal(&connection->changed);
    pthread_mutex_unlock(&connection->lock);
    pthread_join(connection->thread, NULL);
    free_connection(connection);
}

void connection_submit(struct connection *connection, struct job *job) {
    pthread_mutex_lock(&connection->lock);
    if (connection->ended) {
        fault(job, "the database is closed");
        end_job(connection, job);
    } else {
        struct job **link = &connection->first;
        while (*link != NULL) {
            link = &(*link)->next;
        }
        *link = job;
        pthread_cond_signal(&connection->changed);
    }
    pthread_mutex_unlock(&connection->lock);
}

void connection_abandon(struct connection *connection, struct job *job) {
    pthread_mutex_lock(&connection->lock);
    if (job->state == JOB_RUNNING || job->state == JOB_HAS_ROWS) {
        atomic_store(&job->abandoned, true);
        if (connection->shared != NULL) {
            sqlite3_interrupt(connection->shared);
        }
        pthread_cond_signal(&connection->changed);
    } else if (job->state == JOB_QUEUED && (job->kind == JOB_COMMIT || job->kind == JOB_ROLLBACK)) {
        job->kind = JOB_ROLLBACK; /* the transaction still has to end, for the others to go on */
        atomic_store(&job->abandoned, true);
    } else {
        for (struct job **link = &connection->first; *link != NULL; link = &(*link)->next) {
            if (*link == job) {
                *link = job->next;
                break;
            }
        }
        job_free(job);
    }
    pthread_mutex_unlock(&connection->lock);
}

enum job_state connection_check(struct connection *connection, struct job *job,
                                struct cells *rows) {
    pthread_mutex_lock(&connection->lock);
    enum job_state state = job->state;
    if (state == JOB_HAS_ROWS || state == JOB_ENDED) {
        *rows = job->rows;
        job->rows = (struct cells){0};
    }
    if (state == JOB_HAS_ROWS) {
        job->state = JOB_RUNNING;
        pthread_cond_signal(&connection->changed);
    }
    pthread_mutex_unlock(&connection->lock);
    return state;
}

int connection_descriptor(const struct connection *connection) { return connection->reader; }

bool connection_clear_sign(struct connection *connection) {
    pthread_mutex_lock(&connection->lock);
    bool signalled = connection->signalled;
    connection->signalled = false;
    pthread_mutex_unlock(&connection->lock);
    if (signalled) { /* its byte is there, even if another sign comes meanwhile */
        char byte;
        while (read(connection->reader, &byte, 1) < 0 && errno == EINTR) {
        }
    }
    return signalled;
}

int64_t connection_new_transaction(struct connection *connection) {
    return ++connection->last_transaction;
}

void connection_start_closing(struct connection *connection) { connection->closing = true; }

bool connection_is_closing(const struct connection *connection) { return connection->closing; }
