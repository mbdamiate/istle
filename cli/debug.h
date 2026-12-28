#ifndef CLI_DEBUG_H
#define CLI_DEBUG_H

#include "cli.h"

/* What istle debug shares between the commands of a terminal and those of a connection. */

struct cli_stop_line {
    char *source;
    uint32_t line;
};

struct cli_stop_lines {
    struct cli_stop_line *items;
    size_t count;
};

/* Takes file.ist:12 apart, in place. Gives false if it is something else. */
bool cli_read_place(char *text, const char **source, uint32_t *line);

/* Reads a whole number in digits. */
bool cli_read_number(const char *text, uint64_t *number);

/* What a line can do. A file that cannot be read may still be the end of the path of a module. */
enum cli_line_kind { CLI_LINE_HAS_CODE, CLI_LINE_HAS_NO_CODE, CLI_LINE_OF_NO_FILE };
enum cli_line_kind cli_line_kind(const char *source, uint32_t line);

/* The position of a stop, or the count when there is none. */
size_t cli_stops_find(const struct cli_stop_lines *stops, const char *source, uint32_t line);
void cli_stops_add(struct cli_stop_lines *stops, const char *source, uint32_t line);
void cli_stops_remove(struct cli_stop_lines *stops, size_t position);
void cli_stops_free(struct cli_stop_lines *stops);

/* Whether to stop at a line of a source, whose path can end in that of a stop. */
bool cli_stops_have(const struct cli_stop_lines *stops, const char *source, uint32_t line);

/* What a fiber does, in words. After ISTLE_FIBER_WAITS_FIBER comes the number of the other one. */
const char *cli_fiber_state(istle_debug_state state);

/* How many bytes of the name of a function to show: up to the dot of those that are unique. */
int cli_shown_length(const char *name);

/*
 * istle debug --connect (ADR-091): connects to the Unix socket at the path, receives commands there
 * until one starts the program, and debugs it until cli_connection_stop. Gives false, after saying
 * why, if it cannot connect.
 */
bool cli_connection_start(istle_context *context, const char *path);

/* To call before the context is destroyed. Does nothing without a connection. */
void cli_connection_stop(void);

#endif
