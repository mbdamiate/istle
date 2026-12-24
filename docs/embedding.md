# Istle Embedding

How to run Istle inside a program in C, how to run code that nobody can trust, and how far that goes. `include/istle.h` describes each function; ADR-010 has the reasons of the API and ADR-055 those of the limits. The example runs in `make test`.

> Embedding is no longer a goal of Istle (ADR-082). This document describes what still works today, with no promise that it will go on, until P78 of *Istle Roadmap* moves the parts on limits and on what each plugin reaches to *Istle Reference*.

## Building

`make` gives `build/libistle.a`, which is the core, and one or more object files for each plugin, in `build/obj/plugins/<name>/`. A program links the core with the plugins that it loads, with `build/obj/plugins/openssl/openssl.o` only if it loads `tls`, `cryptography` or `websockets`, with SQLite only if it loads `sqlite`, and with zlib and zstd only if it loads `compression`:

```sh
cc -std=c11 -Iinclude host.c build/libistle.a build/obj/plugins/text/text.o \
    build/obj/plugins/prelude/prelude.o build/obj/plugins/sequences/sequences.o \
    build/obj/plugins/json/json.o -lm -o host
```

`openssl.o` is not a plugin: it opens the shared libraries of OpenSSL when code first calls a function that needs them (ADR-079), so the program does not link with OpenSSL. A C library older than glibc 2.34 also needs `-ldl`. What to know about it:

- **Which libraries.** Those that `make` found, by the path that they declare on macOS, and by their name with its version on Linux, such as `libssl.so.3`, wherever the system looks for the libraries of the program.
- **When they cannot be loaded,** because they are missing or are not of the major version of the build, the functions that need them are faults that say why, in every context and until the process ends. The others work.
- **A program that uses OpenSSL itself** shares it with Istle when it is the same shared library. Istle gives OpenSSL the allocator of the core only if nothing has used it before. A copy linked statically stays apart from the one that Istle opens.
- **Loading** happens once for the process, in the thread that comes first, and the libraries are never closed.

## A program that runs code

This one gives code only what it needs to calculate, and limits what it can spend:

```c
#include <istle.h>
#include <stdio.h>
#include <string.h>

istle_init istle_text_init, istle_prelude_init, istle_sequences_init, istle_json_init;

static istle_context *create(void) {
    static istle_init *const plugins[] = {istle_text_init, istle_prelude_init,
                                          istle_sequences_init, istle_json_init};
    istle_context *context = istle_context_create(NULL); /* real programs give random bytes */
    for (size_t i = 0; i < sizeof plugins / sizeof plugins[0]; i++) {
        if (istle_plugin_load(context, plugins[i]) != ISTLE_OK) {
            fprintf(stderr, "%s\n", istle_fault_message(context));
            istle_context_destroy(context);
            return NULL;
        }
    }
    return context;
}

static void run(istle_context *context, const char *source) {
    istle_limit_set(context, ISTLE_LIMIT_MEMORY, 16 << 20); /* bytes, with what is in use */
    istle_limit_set(context, ISTLE_LIMIT_STEPS, 1000000);   /* from now on */
    istle_scope scope = istle_scope_open(context);
    istle_value value;
    istle_limit limit;
    const char *text;
    size_t length;
    if (istle_evaluate(context, "code", source, strlen(source), &value) == ISTLE_OK &&
        istle_get_string(context, istle_to_text(context, value), &text, &length) == ISTLE_OK) {
        printf("value: %.*s\n", (int)length, text);
    } else if (istle_limit_reached(context, &limit)) {
        printf("stopped by a limit: %s\n", istle_fault_message(context));
    } else {
        printf("fault: %s\n", istle_fault_message(context));
    }
    istle_scope_close(context, scope);
}

int main(void) {
    istle_context *context = create();
    if (context == NULL) {
        return 1;
    }
    run(context, "(use json) (json/of (map (function (x) (* x x)) [1 2 3]))");
    run(context, "(loop () (again))");
    run(context, "(loop (all []) (again (append all all)))");
    run(context, "(use files) (files/open \"/etc/passwd\")");
    run(context, "(+ 1 2)");
    istle_context_destroy(context);
    return 0;
}
```

```output
value: "[1,4,9]"
stopped by a limit: code:1:10: the limit of steps was reached
stopped by a limit: code:1:23: the limit of memory was reached
fault: code:1:1: use: there is no plugin files
value: 3
```

- **Values.** A value stays valid until the scope that it was made in closes, so a program that evaluates many times opens a scope for each one, as `run` does. `istle_pin` keeps a value for longer.
- **Seed.** `istle_context_create` takes `ISTLE_SEED_SIZE` random bytes, which keep who writes the keys of a table from choosing ones that make it slow (ADR-021). Code that is not trusted needs them.
- **Fibers.** With an event loop loaded, `istle_run` runs the fibers that code left behind, until all of them end. It can fault more than once, for a different fiber each time. After a limit of steps or of time it always faults, so a program that calls it again after a fault stops when `istle_limit_reached` is true.
- **Names.** The names of a plugin start with its name (ADR-073), so the code writes `(use json)` before `json/of`. A `use` stays in the context, for what it evaluates later. What a program defines is for its own code, and changes nothing in the plugins.
- **Functions of the program.** An init function of its own that is loaded with `istle_embedder_load`, in place of `istle_plugin_load`, defines names without a prefix, which code calls without a `use`. This is how `istle` defines `exit`.
- **Plugins in Istle.** The init function of a plugin can leave names for later with `istle_names_define_later`, whose function evaluates the source when something first uses one of them. A context that does not use them starts sooner.
- **Modules.** `use` works only after `istle_set_module_reader`, whose function decides which paths can be read.

## Limits

`istle_limit_set(context, limit, value)` sets one, and 0 takes it away. A new context has only that of nesting.

| Limit | Counts | Once it is reached |
| --- | --- | --- |
| `ISTLE_LIMIT_MEMORY` | The bytes that the core allocated for the values, the code and the stacks of the context, with those of the plugins | What the evaluation held is free again, and the context works as soon as less is in use |
| `ISTLE_LIMIT_STEPS` | A step for each call of a function and each turn of a loop, and for each element that some functions walk through, such as comparing, writing as text and reading JSON | Every evaluation faults until the limit is set again |
| `ISTLE_LIMIT_TIME` | Milliseconds of real time from when it is set, by the clock of the event loop, even while every fiber waits | The same |
| `ISTLE_LIMIT_NESTING` | Calls in progress at once in a fiber; 0 gives back the 100,000 of ADR-033 | The next evaluation starts from none |

- Going past a limit is a fault: it ends the evaluation, and no program can intercept it. The process and its other contexts go on.
- The same code takes the same steps each time, so a limit of steps stops it at the same place on every machine. One of time does not.
- A limit of time needs an event loop, and without one setting it is a fault.
- The names of `prelude`, `sequences`, `http`, `websockets`, `dates`, `command-line` and `terminal` take memory only once something uses one of them (ADR-062), so the limit can be reached there. Defining them spends no steps and no time.
- Setting a limit starts its count again. `run` above gives a million steps to each piece of code, while the memory is what all of them share.
- Isolated code (`isolation/evaluate`) counts too: the steps given to it are spent before it starts, and the memory has to fit in what is left.
- A plugin whose functions can take long, or allocate much for what a program gives them, calls `istle_limit_spend` as it goes. Those of the project do.

## Choosing plugins

A context reaches only what the plugins loaded in it reach, and there is no other permission to give or to take. Leave out the plugins that code must not use, and look here for what each one opens:

| Plugin | Reaches |
| --- | --- |
| `text`, `sequences`, `prelude`, `json`, `binary`, `text-patterns`, `dates`, `command-line` | Nothing outside the context |
| `compression` | Nothing but the streams that code already has |
| `isolation` | Nothing outside: it runs code in other contexts that have the first seven plugins above, which it needs to be linked with |
| `randomness` | Random bytes of the operating system |
| `cryptography` | Random bytes of the operating system, and a thread for each password while it is hashed |
| `event-loop` | Nothing by itself: it lets fibers wait, and has the clock of the limits |
| `clock` | The date, the running time, and waiting for as long as code asks |
| `standard-streams` | The standard input, output and error of the process |
| `files` | Every file and directory that the process can read, write or delete |
| `networking` | Every address that the process can connect to or send datagrams to, listening on its ports, and every Unix socket that the process can open, which includes services of the machine such as that of Docker. It also creates the files of the Unix sockets where it listens, wherever the process can, and deletes those that it created |
| `tls` | The certificates and the files of certificates and keys that code names |
| `http` | What the streams of `networking` and `tls` reach, and random bytes of the operating system. It needs `networking`, and uses `tls` and `compression` only if they are loaded: without them, a URL of `https://`, or asking to compress or to decompress, is a fault |
| `websockets` | What `http` reaches, which it needs, and random bytes of the operating system |
| `sqlite` | Every file that the process can read or write, as a database, since SQL can also open others, and threads |
| `system` | Starting any program and stopping those that it started, and the variables of the environment |
| `terminal` | The terminal of the process: its keys, its screen and its size, and the signals that end the process while it is taken |
| `repl` | The terminal, and the file of its history |

The `terminal` plugin changes the process while code has the terminal (ADR-068), and puts everything back after it:

- **Faults.** The terminal is given back when the evaluation that took it unwinds, or when the context is destroyed, if a fiber still has it. A message written before that is lost with the screen, so copy it, destroy the context and then show it, as `istle` does.
- **Signals.** It handles those that end a process, `SIGTSTP`, `SIGCONT` and `SIGWINCH`. A signal that the program already ignores or handles stays with it, but for those of defects, such as `SIGSEGV`, and for `SIGCONT` and `SIGWINCH`, whose handlers are called after the ones of the plugin. A program that ends in a handler of its own, without `exit`, has to give the terminal back by destroying the context first. Do not change these handlers while code can have the terminal.
- **One for the process.** Only one context can have it at a time, whatever the thread.

A program can also register functions of its own that do one thing that code needs, such as reading one file, in place of a whole plugin.

## What the limits do not promise

- **Functions in C are not interrupted.** One that blocks or takes long, in a plugin or in the core, stops only when it returns, and the fault comes then. Searching in a long text, for example, is a single step.
- **The memory of plugins is not counted.** The core counts what it allocates for a context, not what a plugin takes for itself, such as the buffers of a connection, nor what reading, compiling and checking code take while they run. Use can go past the limit by one allocation before the fault.
- **Running out of memory ends the process.** The limit has to be below what the machine has, for all the contexts together.
- **A defect in the core or in a plugin is not contained.** Everything runs in the same process, with the same memory.

For code that someone may have written to attack the program, the limits are the first barrier and not the only one: run it in a process of its own, with the limits and the permissions of the operating system, and end that process if it does not answer.
