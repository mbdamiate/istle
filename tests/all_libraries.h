#ifndef TESTS_ALL_LIBRARIES_H
#define TESTS_ALL_LIBRARIES_H

#include "internal.h"
#include "test.h"

/* For tests about what every library of the standard library has. */

istle_init istle_event_loop_init;
istle_init istle_standard_streams_init;
istle_init istle_files_init;
istle_init istle_system_init;
istle_init istle_clock_init;
istle_init istle_randomness_init;
istle_init istle_networking_init;
istle_init istle_tls_init;
istle_init istle_text_init;
istle_init istle_json_init;
istle_init istle_binary_init;
istle_init istle_text_patterns_init;
istle_init istle_cryptography_init;
istle_init istle_prelude_init;
istle_init istle_sequences_init;
istle_init istle_http_init;
istle_init istle_websockets_init;
istle_init istle_dates_init;
istle_init istle_command_line_init;
istle_init istle_isolation_init;
istle_init istle_sqlite_init;
istle_init istle_compression_init;
istle_init istle_terminal_init;
istle_init istle_repl_init;
istle_init istle_memory_init;

/* Loads every library, and defines the names that they left for later (ADR-062). */
static void load_all_libraries(istle_context *context) {
    istle_init *libraries[] = {
        istle_event_loop_init,    istle_standard_streams_init,
        istle_files_init,         istle_system_init,
        istle_clock_init,         istle_randomness_init,
        istle_networking_init,    istle_tls_init,
        istle_text_init,          istle_json_init,
        istle_binary_init,        istle_cryptography_init,
        istle_text_patterns_init, istle_prelude_init,
        istle_sequences_init,     istle_http_init,
        istle_dates_init,         istle_command_line_init,
        istle_isolation_init,     istle_sqlite_init,
        istle_websockets_init,    istle_compression_init,
        istle_terminal_init,      istle_repl_init,
        istle_memory_init,
    };
    for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
        CHECK(istle_library_load(context, libraries[i]) == ISTLE_OK);
    }
    CHECK(core_define_all_pending(context) == ISTLE_OK);
}

#endif
