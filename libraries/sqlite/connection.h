#ifndef ISTLE_SQLITE_CONNECTION_H
#define ISTLE_SQLITE_CONNECTION_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * A connection to a database of SQLite, with a thread of its own that runs one job at a time
 * (ADR-060). Every function here is for the thread of the context, and none of them waits for a
 * job, but for connection_release. The thread knows nothing of the context or its values.
 */

/* --- Values between the threads --- */

enum cell_type { CELL_NIL, CELL_INTEGER, CELL_FLOAT, CELL_TEXT, CELL_BYTES };

struct cell {
    enum cell_type type;
    int64_t integer;
    double number;
    size_t start; /* of a text or of bytes, in those of its cells */
    size_t length;
};

struct cells {
    struct cell *items;
    size_t count;
    size_t capacity;
    char *bytes;
    size_t byte_count;
    size_t byte_capacity;
};

void cells_add(struct cells *cells, struct cell cell);
void cells_add_bytes(struct cells *cells, enum cell_type type, const void *bytes, size_t length);
const char *cells_bytes(const struct cells *cells, const struct cell *cell); /* never NULL */
void cells_release(struct cells *cells);

/* --- Jobs --- */

enum job_kind {
    JOB_OPEN,
    JOB_STATEMENT,
    JOB_BEGIN,
    JOB_COMMIT,
    JOB_ROLLBACK, /* does nothing once the transaction has ended */
    JOB_CLOSE
};

enum job_state {
    JOB_QUEUED,
    JOB_RUNNING,
    JOB_HAS_ROWS, /* the thread waits until they are taken */
    JOB_ENDED
};

enum job_outcome {
    JOB_SUCCEEDED,
    JOB_FAILED, /* an error, with a code of SQLite */
    JOB_FAULTED /* a defect in the program */
};

struct job {
    struct job *next; /* in the queue */
    enum job_kind kind;
    enum job_state state;
    atomic_bool abandoned; /* nobody waits for it, and the thread frees it */
    int64_t transaction;   /* that it belongs to, or 0 */

    /* A statement. The names are empty when the values go by position. */
    char *source;
    size_t source_length;
    bool wants_rows;
    bool has_names;
    struct cells names;
    struct cells values;

    /* What came of it. The rows come in pieces, one cell for each column of each row. */
    enum job_outcome outcome;
    int code;
    char *message;
    int64_t changes;
    struct cells columns;
    struct cells rows;
};

struct job *job_create(enum job_kind kind, int64_t transaction);

/* For a job that was not submitted, or that has ended. */
void job_free(struct job *job);

/* --- Connections --- */

struct connection;

/*
 * Starts the thread, whose first job is to open the database, which the caller submits. The path is
 * NULL for a database in memory. Gives NULL, with errno, if there can be no thread.
 */
struct connection *connection_create(const char *path, bool read_only, int64_t busy_limit);
void connection_retain(struct connection *connection);

/* The last one ends the thread, undoing a transaction left open, and waits for it. */
void connection_release(struct connection *connection);

/* Hands a job over to the thread. */
void connection_submit(struct connection *connection, struct job *job);

/* Gives up a submitted job, which is interrupted if it is running, and whose memory is gone. */
void connection_abandon(struct connection *connection, struct job *job);

/*
 * The state of a submitted job. With rows, they go to *rows, which must be empty, and the thread
 * goes on. The last ones come with JOB_ENDED. Everything else about the job is only valid then, but
 * for the columns, which are there with the first rows.
 */
enum job_state connection_check(struct connection *connection, struct job *job, struct cells *rows);

/* What to watch for a change of state. */
int connection_descriptor(const struct connection *connection);

/* Whether there was a sign on the descriptor, now gone: whoever else waits for it must be woken. */
bool connection_clear_sign(struct connection *connection);

int64_t connection_new_transaction(struct connection *connection);

/* After this, only the jobs of a transaction in progress can be submitted. */
void connection_start_closing(struct connection *connection);
bool connection_is_closing(const struct connection *connection);

#endif
