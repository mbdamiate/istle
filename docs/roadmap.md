# Istle Roadmap

`make test` passing is a done criterion of every phase, on top of the ones listed here. P02 onwards is a sketch, refined when each phase starts.

Phases before P32 use the names of their time: `fn`, `fill` and `fill-all` are now `function`, `unquote` and `unquote-splicing`, and `'form` is now `(quote form)`.

Before P25, *Istle Reference* was the *Istle Naming Guide*, whose tables had a column with the phase that brought each name. The phases below that cite the names "marked" with a phase refer to that column, which git history keeps.

Phases before P78 say *plugin* and *embedder* for what are now a library and the owner of a context, and cite *Istle Embedding*, which P78 took apart.

Phases before P82 say `projects/` for what is now in `packages/` and, for the language server, in `tools/` (ADR-087).

## Phases

| Phase | Depends on | Status |
| --- | --- | --- |
| P00 Project bootstrap | – | **Done (2026-12-14)** |
| P01 Hello world | P00 | **Done (2026-12-14)** |
| P02 REPL and basic data | P01 | **Done (2026-12-14)** |
| P03 Tables | P02 | **Done (2026-12-14)** |
| P04 Errors as values | P03, an ADR on error syntax | **Done (2026-12-14)** |
| P05 Streams | P04, an ADR on the plugin API and ABI | **Done (2026-12-14)** |
| P06 Macros | P02, ADR-009 accepted | **Done (2026-12-14)** |
| P07 Fibers and event loop | P05, an ADR on the execution model | **Done (2026-12-14)** |
| P08 Prelude | P06 | **Done (2026-12-14)** |
| P09 Sequence library | P08, an ADR on modules | **Done (2026-12-14)** |
| P10 Files | P08, P09 | **Done (2026-12-14)** |
| P11 Clock | P07, an ADR on time | **Done (2026-12-14)** |
| P12 Randomness | P03 | **Done (2026-12-14)** |
| P13 Robustness | P12 | **Done (2026-12-14)** |
| P14 Networking | P11, P12, P13 | **Done (2026-12-14)** |
| P15 Text | P14, an ADR on text | **Done (2026-12-14)** |
| P16 Arithmetic and repetition | P15, an ADR on repetition | **Done (2026-12-14)** |
| P17 State and channels | P16, an ADR on mutable state | **Done (2026-12-14)** |
| P18 JSON | P17, an ADR on JSON | **Done (2026-12-14)** |
| P19 Modules | P18, an ADR replacing ADR-019 | **Done (2026-12-14)** |
| P20 HTTP | P19, an ADR on HTTP | **Done (2026-12-15)** |
| P21 TLS | P20, an ADR on the dependency | **Done (2026-12-15)** |
| P22 System | P19, an ADR on child processes | **Done (2026-12-15)** |
| P23 Text and dates | P22, an ADR on dates | **Done (2026-12-16)** |
| P24 Tooling | P23 | **Done (2026-12-16)** |
| P25 Documentation | P24 | **Done (2026-12-16)** |
| P26 Performance | P25, ADR-032 | **Done (2026-12-16)** |
| P27 Execution | P26, ADR-033 | **Done (2026-12-16)** |
| P28 Memory | P27, ADR-034 | **Done (2026-12-16)** |
| P29 Plugin gaps | P28, ADR-035, ADR-036 | **Done (2026-12-18)** |
| P30 Durable files | P29, ADR-037 | **Done (2026-12-19)** |
| P31 Binary data | P30, ADR-038 | **Done (2026-12-19)** |
| P32 Names in full | P31, ADR-002 and ADR-009 revised | **Done (2026-12-20)** |
| P33 Timers and waiting | P32, ADR-039 | **Done (2026-12-21)** |
| P34 Event store | P33, ADR-040 | **Done (2026-12-21)** |
| P35 Faults and assertions | P34, ADR-041 | **Done (2026-12-21)** |
| P36 Tests in the language | P35, ADR-042 | **Done (2026-12-21)** |
| P37 Event store in segments | P36, ADR-043 | **Done (2026-12-21)** |
| P38 Destructuring | P37, ADR-044 | **Done (2026-12-21)** |
| P39 Pattern matching | P38, ADR-045 | **Done (2026-12-21)** |
| P40 Deleting old events | P37, ADR-046 | **Done (2026-12-21)** |
| P41 Grouping and totals | P40 | **Done (2026-12-21)** |
| P42 Checking programs | P41, ADR-047 | **Done (2026-12-21)** |
| P43 Language server | P42, ADR-048 | **Done (2026-12-21)** |
| P44 Names in the editor | P43, ADR-049 | **Done (2026-12-21)** |
| P45 Documentation in code | P44, ADR-050 | **Done (2026-12-21)** |
| P46 A better REPL | P45, ADR-051 | **Done (2026-12-21)** |
| P47 Nested data and tables | P46, ADR-052 | **Done (2026-12-21)** |
| P48 Formatter | P47, ADR-053 | **Done (2026-12-21)** |
| P49 Linter | P48, ADR-054 | **Done (2026-12-21)** |
| P50 Syntax highlighting | P49 | **Done (2026-12-22)** |
| P51 Limits and sandbox | P50, ADR-055 | **Done (2026-12-22)** |
| P52 Isolated code | P51, ADR-056 | **Done (2026-12-22)** |
| P53 Cryptography | P52, ADR-057 | **Done (2026-12-22)** |
| P54 More from HTTP | P51, ADR-058 | **Done (2026-12-22)** |
| P55 Text patterns | P52, ADR-059 | **Done (2026-12-22)** |
| P56 SQLite | P52, ADR-060 | **Done (2026-12-22)** |
| P57 Command line | P52, ADR-061 | **Done (2026-12-22)** |
| P58 Faster start | P57, ADR-062 | **Done (2026-12-22)** |
| P59 More from tests | P52, ADR-063 | **Done (2026-12-22)** |
| P60 Compression | P52, ADR-064 | **Done (2026-12-22)** |
| P61 WebSockets | P54, ADR-065 | **Done (2026-12-22)** |
| P62 Instructions that do more | P28, ADR-066 | **Done (2026-12-22)** |
| P63 References and rename | P44, ADR-067 | **Done (2026-12-22)** |
| P64 Terminal | P61, ADR-068 | **Done (2026-12-22)** |
| P65 Static site generator | P57, ADR-069 | **Done (2026-12-22)** |
| P66 JSON performance | P62, ADR-070 | **Done (2026-12-22)** |
| P67 Property tests | P59, ADR-071 | **Done (2026-12-22)** |
| P68 More networking | P14, P29, ADR-072 | **Done (2026-12-22)** |
| P69 Web framework | P53, P73, ADR-081 | **Done (2026-12-23)** |
| P70 Names of plugins | P19, ADR-073 | **Done (2026-12-23)** |
| P72 Patterns by type in match | P39, ADR-075 | **Done (2026-12-23)** |
| P73 HTTP uploads and connections | P54, P60, ADR-076 | **Done (2026-12-23)** |
| P75 Cheaper calls | P62, ADR-078 | **Done (2026-12-23)** |
| P76 OpenSSL when it is used | P53, P58, P61, ADR-079 | **Done (2026-12-23)** |
| P77 File trees and links | P30, P65, ADR-080 | **Done (2026-12-23)** |
| P78 Standard library | P77, ADR-082 | **Done (2026-12-24)** |
| P79 Direct calls to the standard library | P78, ADR-083 | **Done (2026-12-24)** |
| P80 Faults that end one fiber | P78, ADR-084 | **Done (2026-12-26)** |
| P81 Servers that survive faults | P80, ADR-085 | **Done (2026-12-26)** |
| P82 Profiler | P78, ADR-086 | **Done (2026-12-27)** |
| P83 Statistics of memory | P78, ADR-088 | **Done (2026-12-27)** |
| P84 Debugger | P80, ADR-089 | **Done (2026-12-27)** |
| P85 Debugger in editors | P84, ADR-091 | **Done (2026-12-28)** |
| P86 Projects and names of packages | P78, ADR-090 | **Done (2026-12-28)** |
| P87 Fetching packages | P86, ADR-092 | **Done (2026-12-28)** |
| P88 Versions and installing | P81, P87, ADR-093 | **Done (2026-12-28)** |
| P89 Release 0.1 | P88, ADR-094 | In progress |
| P90 Workers | P80, an ADR on parallelism | Planned |
| P91 Servers on many cores | P81, P90 | Planned |
| P92 Choosing native code | P79, P82, an ADR with the choice | Planned |
| P93 Native code | P92 | Planned |
| P94 Packages in their own repositories | P87, ADR-087 | **Done (2026-12-28)** |

**First milestone:** P01, a program that prints `hello, world`.

## P00 Project bootstrap

**Goal:** the project's documents and build scaffolding, with no runtime code.

**Done when:** `make`, `make test` and `make format-check` pass in CI on Linux and macOS.

## P01 Hello world

**Goal:** a reader, a tree-walking interpreter and a stdout plugin.

**Scope:**

- Types: nil, boolean, 64-bit integer, string, symbol, list and function.
- The special forms and functions marked P01 in *Istle Reference*.
- The `istle` executable runs a file; with no file it prints its usage.
- `include/istle.h` starts as ABI 0, explicitly unstable.
- Reference counting from the start. A function's reference to the global environment is not counted, which avoids a cycle; `let` does not support local recursive functions.

**Done when:**

- `./build/istle hello.ist` prints `hello, world`.
- A recursive function runs.
- A syntax or runtime error prints a message and exits with a non-zero status.
- Code nested too deeply is reported as an error, not a crash.

**Temporary limits:**

- `print` is a plain function of the stdout plugin that writes synchronously. This departs from ADR-007 until P05.
- Every runtime error ends the program, with the message written to stderr by `cli/`, until P04 tells errors from faults. The C API already reports it as a returned status.
- ABI 0 leaves out the parts of ADR-010 that nothing uses yet: pinning, plugin types, the stream table and access to lists. Each one arrives with the phase that first needs it, at the latest with ABI 1 in P05.

## P02 REPL and basic data

**Goal:** an interactive REPL, plus floats, keywords and vectors.

**Scope:**

- Types: float, keyword and vector.
- The functions marked P02 in *Istle Reference*. Division and adding at the end of a sequence are left out.
- The REPL is the `repl` plugin, with line editing and a history that lasts for the session.
- The public API gains scopes, the core allocator, floats and the status that tells incomplete source from an error. It is still ABI 0.

**Done when:** `istle` with no file starts a REPL that survives errors, and the sequence functions accept lists and vectors alike.

**Temporary limits:**

- The REPL reads its input directly and blocks while it waits. This departs from ADR-007 until P07.
- Plugins see that a value is a keyword or a vector, but cannot read or create one, until a plugin needs it.

## P03 Tables

**Goal:** tables, persistent structures for vectors and tables, and in-place reuse.

**Scope:**

- Tables, with the functions marked P03 in *Istle Reference*.
- The persistent structures of ADR-013, with reuse of temporary values.
- The public API gains only the type of tables. Creating and reading them from a plugin arrives in P04, when errors need it.

**Done when:** no update changes the original value, and C tests show that a value with a single reference is reused.

## P04 Errors as values

**Goal:** errors as values, and `try` to propagate them.

**Scope:**

- The type, the special form and the functions marked P04 in *Istle Reference*, as ADR-014 describes.
- What ends a program is called a fault, in the public API too. Core functions fail only with faults.
- The public API gains keywords, errors, and creating and reading tables. Updating tables and going through their keys wait for a plugin that needs them.
- `print` returns an error when it cannot write.

**Done when:** a program can inspect and propagate an error, and plugins report failures in the same format.

## P05 Streams

**Goal:** buffers and the stream interface, with stdin, stdout and stderr as streams.

**Scope:**

- Buffers and streams, with the functions marked P05 in *Istle Reference*. Taking part of a buffer is left out until something needs it.
- ABI 1, as ADR-015 describes: resources, stream operations, pins, buffers and global names. Reading lists and vectors from a plugin is left out until one needs it.
- The `standard-streams` plugin replaces `stdout`, and `print` moves to the core.
- The REPL writes through streams.

**Done when:** tests run against simulated streams, "not ready" reaches the caller, and `print` writes through a stream.

**Temporary limits:**

- `standard-output` and `standard-error` block while they write. This departs from ADR-007 until P07, when the core can pause a fiber in the middle of a `print`.
- A program can only wait for input by reading again, which keeps the processor busy, until P07.
- The REPL still reads its input directly, without a stream, and blocks while it waits, until P07.

## P06 Macros

**Goal:** macros and templates with automatic unique names.

**Scope:**

- The special forms and functions marked P06 in *Istle Reference*, as ADR-009 describes.
- Parameters that take the remaining arguments, in functions too, so that a macro can receive a body.
- Faults in code that a macro made point to the call and name the macro.
- The public API does not change. Getting a macro through `istle_global_get` is a fault.

**Done when:** a macro's internal names do not collide with the caller's, as shown by a test.

**Temporary limits:**

- A template inside another is a fault, until macros that make macros are needed.
- The language has no macros of its own until P08.
- A form that `fill` brings is located by its first element, one column after its parenthesis, and a name or a number by the call of the macro.

## P07 Fibers and event loop

**Goal:** cooperative fibers and an event loop plugin on kqueue and epoll.

**Scope:**

- The evaluator keeps its stack on the heap, as ADR-016 describes.
- Fibers, with the functions marked P07 in *Istle Reference*, as ADR-017 describes.
- The `event-loop` plugin, with kqueue on macOS and epoll on Linux.
- Reading, writing and printing pause the fiber when the stream is not ready. The standard streams and the REPL no longer block, which ends the temporary limits of P02 and P05.
- The public API gains fibers as a type, event loops and waiting from C. The ABI is still 1.

**Done when:** two fibers alternate I/O without blocking each other, on Linux and macOS.

**Temporary limits:**

- What a fiber prints while a line is being edited in the REPL appears in the middle of it, until the next key draws the line again.
- There are no timers, until P11.

## P08 Prelude

**Goal:** macros and functions of convenience, written in Istle.

**Scope:**

- The `prelude` plugin, as ADR-018 describes, with the macros and functions marked P08 in *Istle Reference*. The `istle` executable always loads it.
- `type-of` in the core, so that `map` and `filter` can give a sequence of the type that they receive.
- `istle_evaluate` accepts code without a name, whose faults point to the caller. The ABI is still 1.

**Done when:** a program uses the prelude without defining anything itself, and a context without the prelude works.

**Temporary limits:**

- The message of a fault names the core function that found it, not that of the prelude: `(map f 5)` says `rest: expected a list or a vector`.

## P09 Sequence library

**Goal:** more functions on sequences, in a plugin of their own.

**Scope:**

- The `sequences` plugin, written in Istle, with the functions marked P09 in *Istle Reference*. The `istle` executable always loads it. `map`, `filter`, `reduce` and `each` stay in the prelude.
- Plugins that need other plugins, as ADR-019 describes, with `istle_plugin_require` in the public API. The ABI is still 1.
- `<` compares strings too, so that they can be sorted.

**Done when:** a program sorts numbers and strings without defining anything itself, and loading `sequences` without the prelude is a fault that says what is missing.

**Temporary limits:**

- As in the prelude, the message of a fault names the core function that found it: `(take 1.5 names)` says `get: expected an integer`.

## P10 Files

**Goal:** files as streams, and programs that receive their paths from the command line.

**Scope:**

- The `files` plugin, with the functions marked P10 in *Istle Reference*. Directories, renaming, permissions, metadata and moving the position in a file are left out.
- `read-all` and `write-all` in the prelude, for any stream.
- `program-arguments`, which the `istle` executable defines with what comes after the file. A first argument that starts with `-` is kept for options.
- The public API gains creating vectors. The ABI is still 1.

**Done when:** a program copies a file whose path comes from the command line, a missing file gives an error that the program can handle, and a file that nothing refers to anymore is closed.

**Temporary limits:**

- The operating system always says that a regular file is ready, so a slow disk holds back the other fibers.
- Paths are strings, so a file whose name is not valid UTF-8 cannot be opened. An argument that is not valid UTF-8 keeps the program from starting.
- `write-all` copies what is left after each part that the stream takes. The standard streams take up to 4 KiB at a time, or less, so writing many megabytes to them in one buffer is slow. Regular files usually take everything at once.

## P11 Clock

**Goal:** programs that wait for time to pass and that measure it.

**Scope:**

- The `clock` plugin, with the functions marked P11 in *Istle Reference*, in whole milliseconds. Dates, time zones, formatting, repeating timers, a limit for `wait` and cancelling fibers are left out.
- Deadlines in the interface of event loops and in any wait, as ADR-020 describes.
- The public API gains `istle_pause`, for functions in C that pause their fiber. The ABI becomes 2.

**Done when:** fibers that sleep at the same time wake in the order of their deadlines and take as long as the longest one, a sleeping fiber delays no stream and leaves the processor idle, and C tests with a simulated event loop cover a deadline alone, a deadline with a descriptor and `istle_pause`.

**Temporary limits:**

- `running-time` counts from when the plugin was first loaded in the process, even in a context created later.

## P12 Randomness

**Goal:** random numbers for programs, and tables that hold data from outside safely.

**Scope:**

- The `randomness` plugin, with the functions marked P12 in *Istle Reference*. Shuffling, other distributions and repeating a sequence from a seed are left out.
- A hash with a seed for tables and symbols, as ADR-021 describes. The `istle` executable uses a random one each time it runs.
- In the public API, `istle_context_create` receives the seed. The ABI becomes 3.

**Done when:** random integers stay within their limits, even in the largest range of 64 bits, keys that collide with one seed do not with another, tables with different seeds are equal when their contents are, and the language tests pass with the random seed of the executable.

## P13 Robustness

**Goal:** tests that go beyond the cases that someone thought of, before networking relies on the same paths.

**Scope:**

- Tests for the failures of I/O that the operating system can provoke: broken and full pipes, files that cannot grow, too many open descriptors, and standard streams that are not ready.
- A fuzzer, in `make test` and `make fuzz`, stress tests in `make stress` and a report in `make coverage`, as *Istle Tech Stack* describes.
- The language and the public API do not change.

**Done when:** `make test`, `make stress` and `make fuzz` pass on macOS and Linux, the failures of the I/O plugins that can be provoked have tests, any failure of the fuzzer can be repeated from its seed, and each bug found has a test.

## P14 Networking

**Goal:** programs that talk over the network, starting with TCP.

**Scope:**

- The `networking` plugin, with the functions marked P14 in *Istle Reference*, as ADR-022 describes. UDP, TLS, Unix sockets, the address of who connected and ending only the writing side of a connection are left out.
- The public API gains `istle_wake`, for plugins that close a descriptor that fibers wait for. The ABI is still 3.

**Done when:** a server and several clients talk in the same program without a slow connection delaying the others, closing the listener stops the server, looking up a name does not hold back other fibers, and a refused connection, a port in use, a host that does not exist, a limit of time and a connection that goes away give errors that the program can handle.

**Temporary limits:**

- Writing to a named pipe, opened with `open-file`, that nobody reads anymore still ends the process with SIGPIPE, as does writing to the standard streams. Only connections give an error instead.
- Each lookup of a name that is in progress takes a thread.

## P15 Text

**Goal:** programs that turn text into numbers, take parts of it and search in it, as a server needs to read its port and the requests that it receives.

**Scope:**

- The `text` plugin, written in C, with the functions marked P15 in *Istle Reference*, as ADR-023 describes. The `istle` executable always loads it. Upper and lower case, trimming spaces, replacing and regular expressions are left out.
- `length` and `empty?` accept strings, and count their bytes.
- The public API gains `istle_get_elements`, which reads lists and vectors. The ABI is still 3.

**Done when:** a minimal HTTP server written in Istle reads its port from `program-arguments`, reads a request that arrives in pieces and answers it, and an invalid port gives an error that the program handles.

## P16 Arithmetic and repetition

**Goal:** calculations and repetitions without workarounds.

**Scope:**

- Division, rounding and conversion between integers and floats in the core, with the functions marked P16 in *Istle Reference*. Dividing by zero is a fault, as overflow is. Minimum, maximum, absolute value, powers, roots and other mathematical functions are left out.
- The special forms `loop` and `again`, as ADR-024 describes, instead of a recursive `let`, which would create cycles of references.
- The public API does not change. Linking needs `-lm` on Linux.

**Done when:** a program adds the integers up to a million with `loop` without growing the stack, `again` outside the tail position of its loop or inside a `fn` is a fault with a clear message, even in a branch that never runs, dividing by zero and `(quotient -9223372036854775808 -1)` are faults, and rounding a float beyond 64 bits is a fault.

## P17 State and channels

**Goal:** state that changes, and fibers that talk to each other.

**Scope:**

- Cells and channels as types of the core, as ADR-025 describes, with the functions marked P17 in *Istle Reference*. `close` also closes channels.
- `istle_type` gains `ISTLE_CELL` and `ISTLE_CHANNEL`. The ABI stays at 3.
- Left out: a limit of time for `wait`, `send` and `receive`, waiting for several channels at once, and updating a cell with a function.

**Done when:** fibers share a counter in a cell; a producer and a consumer talk through a channel without room and through one with room, in the order sent; receiving from a closed channel gives its remaining values and then an error of the kind `:closed`; sending to a closed channel is a fault; fibers that all wait for channels are a fault; a stress test passes thousands of values between fibers; `make stress` and `make fuzz` pass.

## P18 JSON

**Goal:** reading and writing JSON.

**Scope:**

- The `json` plugin, written in C, with the functions marked P18 in *Istle Reference*, as ADR-026 describes. The `istle` executable always loads it.
- The public API gains `istle_get_pairs`, which reads all the pairs of a table. The ABI stays at 3.
- Left out: indented output, reading a document from a stream in pieces, comments and commas at the end, and keys as keywords.

**Done when:** a nested document goes from text to values and back unchanged; cases of acceptance and refusal, written from RFC 8259 without a new dependency, pass; a program handles an error of the kind `:invalid-json` and reads its `:position`; writing a function is a fault with a clear message; 100,000 levels of nesting give an error, not a crash; `make stress` reads and writes a document of several megabytes; `make fuzz` covers `parse-json`; `make stress` and `make fuzz` pass.

## P19 Modules

**Goal:** programs in several files, and libraries by other people.

**Scope:**

- Modules, as ADR-027 describes: the special forms `use` and `export`, marked P19 in *Istle Reference*, private names in each module, paths relative to the file that uses one, and each module evaluated once per context.
- The public API gains `istle_set_module_reader`, which the `istle` executable gives with a reader of files. The ABI stays at 3.
- Left out: a search path and environment variables, versions of modules, names with a prefix or another name, bringing in every name, exporting again a name brought in, reloading a module in the REPL, and `use` of plugins.

**Done when:** a program in three files, the program, `a` and `b`, which `a` uses, runs with paths relative to each file; a private name is not visible to whoever uses its module; an exported macro that calls a private function works in the file that uses it; a cycle, a name that is already defined, a module that does not exist and an invalid export are faults with clear messages; a module used by two files is evaluated once; `make stress` loads a chain of a thousand modules; `make fuzz` covers `use`; `make stress` and `make fuzz` pass.

## P20 HTTP

**Goal:** HTTP/1.1 clients and servers that programs can rely on.

**Scope:**

- The `http` plugin, written in Istle over `networking` and `text`, with the functions marked P20 in *Istle Reference*, as ADR-028 describes. The `istle` executable always loads it.
- Servers call a handler with a table for each request and write the table that it gives. Connections stay open, requests sent before the last answer wait their turn, `Expect: 100-continue`, `HEAD`, 204 and 304 work, and bodies are read with `Content-Length` or chunked and written with `Content-Length`.
- Clients open a connection for each request, to URLs of `http://`.
- `remote-address` in `networking` gives the address of the other side of a connection.
- The public API does not change. The ABI stays at 3.
- Left out: a stream for each body, writing chunked bodies, trailers, compression, multipart bodies, ranges, `Upgrade`, proxies, following redirects, a pool of client connections, decoding paths and queries, HTTP/2, and ending only the writing side of a connection.

**Done when:** a JSON service and the client of the plugin talk in the same program; two requests in a row, and two sent together, are answered on one connection; a chunked body that arrives in pieces is read whole; `Expect: 100-continue`, `HEAD` and 204 work; a malformed request, a head too large and a body too large get 400, 431 and 413; a handler that gives an error gets 500, and a program handles `:invalid-http` and `:invalid-url`; `remote-address` gives the address of the client; closing the listener stops the server; `make stress` sends thousands of requests over connections that stay open; `make fuzz` covers the reading of requests; `make stress` and `make fuzz` pass.

**Temporary limits:**

- `listen` uses the backlog of the system, 128 on macOS, so many clients that connect at once can be refused before the server accepts them.

## P21 TLS

**Goal:** talking to the internet as it is.

**Scope:**

- The `tls` plugin, written in C over OpenSSL 3.0 or later, with the functions marked P21 in *Istle Reference*, as ADR-029 describes. The `istle` executable always loads it.
- Clients check the certificate of the server against the authorities of the system, or more of them in a PEM file. Servers read their certificate and key from PEM files.
- `request-http` accepts URLs of `https://`, and `serve-http` speaks TLS with the option `:tls`.
- `make` finds OpenSSL with `pkg-config`, or in Homebrew, and CI installs it.
- The public API does not change. The ABI stays at 3.
- Left out: TLS before 1.2, certificates of clients, ALPN, resuming sessions, several certificates chosen by name in a server, reloading a certificate and starting TLS in the middle of a conversation.

**Done when:** a TLS client and a TLS server exchange data in the same program, with no access to the network; `request-http` talks to `serve-http` over `https://`; a certificate that no authority of `:trust` signed, or that was made for another host, gives `:untrusted-certificate`; an invalid PEM file and a peer that does not speak TLS give `:tls-failure`; closing a TLS stream closes its connection; `make stress` runs hundreds of TLS connections at once; `make fuzz` covers random bytes received by a TLS server; `make stress` and `make fuzz` pass.

## P22 System

**Goal:** programs that work with the system around them: its files and directories, its environment and other programs.

**Scope:**

- The `files` plugin gains the functions marked P22 in *Istle Reference*: listing, creating and deleting directories, renaming, and the details of a file.
- The new `system` plugin, written in C, with child processes as streams and the environment variables of the process, as ADR-030 describes. The `istle` executable always loads it.
- `exit`, which the `istle` executable defines, ends the program with a status.
- Linux and macOS only.
- The public API does not change. The ABI stays at 3.
- Left out: changing the environment of the process, creating parent directories and deleting whole trees, links, permissions, owners and times other than the last change, a shell, a terminal for the child, sending signals other than the two of `stop-process`, joining the output and the errors of a child into one stream, and Windows.

**Done when:** a program lists a directory, creates and deletes one, renames a file and reads its size, kind and time of change; a child process receives input, gives output and errors on separate streams and its exit status; a program that does not exist gives `:not-found`; `stop-process` ends a child that runs forever, with and without `:force`; a child whose input is closed early does not end the parent; a child that nothing refers to anymore leaves no descriptor open; `environment-variable` reads a variable and gives `nil` for one that is not set; `:directory` and `:environment` reach the child; `exit` ends a program with its status, from any fiber; `make stress` runs hundreds of child processes at once; `make fuzz` covers the new functions with random arguments; `make stress` and `make fuzz` pass.

**Temporary limits:**

- A fiber that waits for a child finds out that it ended by asking the system again, after waits that grow up to 50 ms, so it can learn up to 50 ms late.
- A child that nothing refers to anymore and that has not ended is reaped by the next call to a function of processes, or stays a zombie until the program ends.

## P23 Text and dates

**Goal:** text and time in the forms that people read and write.

**Scope:**

- The `text` plugin gains `upper-case`, `lower-case`, `trim` and `replace`, marked P23 in *Istle Reference*, as ADR-031 describes. Case covers ASCII only.
- The new `dates` plugin, written in Istle, with `date-of`, `time-of` and `date-text`, as ADR-031 describes. The `istle` executable always loads it.
- Dates in the Gregorian calendar, from year 0 to 9999, in UTC or at a fixed offset in minutes, written as text in the profile of ISO 8601 of RFC 3339.
- The `http` plugin uses `lower-case` instead of a copy of its own.
- The public API does not change. The ABI stays at 3.
- Left out: case and white space beyond ASCII, regular expressions, named time zones and the local time of the system, leap seconds, other calendars, the format of dates of HTTP and email, and durations.

**Done when:** `upper-case`, `lower-case`, `trim` and `replace` work on strings and buffers and leave the bytes that are not ASCII as they are; a time goes through `date-of`, `date-text` and `time-of` and comes back the same, in leap years, before 1970, at the edges of the years 0 and 9999 and at negative and positive offsets; text that is not a date, or a date that does not exist, gives `:invalid-date`; a field or an offset out of range is a fault; `make fuzz` covers the new functions with random arguments; `make stress` and `make fuzz` pass.

## P24 Tooling

**Goal:** a runtime that others can trust: faults that say how the program got there, measurements of its speed, static analysis and a license.

**Scope:**

- The message of a fault lists the calls of functions still in progress, as *Istle Reference* describes, without those that a tail call replaced (ADR-012). A list of more than 20 calls keeps its 10 innermost and 10 outermost.
- Six benchmarks in `tests/bench/`: calls, `loop` with arithmetic, vectors and tables, strings and buffers, JSON, and fibers with a channel. `make bench` runs each one five times without the sanitizers and shows the median time. It does not run in CI.
- *Istle Benchmarks* records the results, where the time goes, and a comparison with Lua 5.4 and Janet when they are installed. ADR-016 points to it. The decision on bytecode is not taken in this phase.
- clang-tidy 22, configured in `.clang-tidy`, over `core/`, `plugins/` without linenoise, and `cli/`. `make tidy` runs it, and CI runs it in the Linux job with clang.
- The MIT license, in `LICENSE`. Making the repository public stays a decision of the user.
- The public API does not change. The ABI stays at 3.
- Left out: the tutorial and the reference (P25), bytecode, and Windows.

**Done when:** a fault in nested calls lists them, without those that a tail call replaced, and a list longer than 20 calls is cut in the middle; `make bench` runs the six benchmarks and *Istle Benchmarks* records their results; `make tidy` passes in CI; `LICENSE` exists; `make stress` and `make fuzz` pass.

## P25 Documentation

**Goal:** a language that others can learn.

**Scope:**

- *Istle Naming Guide* becomes *Istle Reference* (`docs/reference.md`), with the rules of names as its first section and without the column of phases.
- A new *Istle Tutorial* (`docs/tutorial.md`) teaches the language in twelve chapters: running programs and the REPL; values and expressions; names and functions; conditions, recursion and `loop`; sequences and the prelude; tables and immutability; errors as values; macros and templates; modules; buffers, streams and files; fibers and channels; and a complete program that counts the words of a file.
- A block of code marked `lisp` followed at once by a block marked `output` is an example that runs: `tests/docs.sh` takes them from `README.md`, *Istle Reference* and *Istle Tutorial*, runs each one alone and compares what it prints. Other blocks only illustrate.
- `tests/reference_test.c` checks that every global name of the core and of the bundled plugins appears in *Istle Reference*.
- The public API does not change. The ABI stays at 3.
- Left out: networking, HTTP and TLS in the tutorial, a guide to the C API and to embedding, and the findings of *Istle Benchmarks* (P26).

**Done when:** every example runs in `make test` with the output written after it; *Istle Tutorial* has its twelve chapters; `tests/reference_test.c` passes.

## P26 Performance

**Goal:** a faster runtime without bytecode, from what *Istle Benchmarks* found.

**Scope,** in this order, one commit each, with `make bench` after each:

1. Buffers share a storage that grows at its end: joining to a buffer that ends where its storage ends writes there, without copying, so that a buffer built one piece at a time is no longer quadratic. No value ever sees its bytes change (ADR-004, ADR-005).
2. Floats are written by an algorithm of the core, in C11 with no dependency, that finds the shortest text that reads back as the same number, instead of trying each precision with `snprintf`. The text written does not change.
3. The functions of the core are called without the handles and scopes of the plugin API (ADR-010). Plugins still use them.
4. Local names are found by their position in the frame, decided once, instead of by walking the frames each time, as ADR-032 decides.

- On the way, to reach the targets below: a function knows its number of parameters when it is made, retaining and releasing a value inline in the common case, and `send` and `receive` work on values, which may now pause a fiber.
- `include/istle.h` does not change.
- Reference counting and allocation, which take about a third of the time of most benchmarks, are left out, and so is moving a local value at its last use, so that an update in a loop reuses it. *Istle Benchmarks* names them as the next targets.
- Bytecode is left out. The phase ends with a recommendation on it in *Istle Benchmarks*, not a decision.

**Done when:**

- `text.ist` grows linearly: 100,000 lines take at most about 2.2 times as long as 50,000.
- `json.ist`, `calls.ist`, `loop.ist` and `fibers.ist` are at least 25% faster than before the phase, measured side by side on the same machine. No benchmark is slower.
- *Istle Benchmarks* records the new results, where the time goes now, and the recommendation on bytecode.

## P27 Execution

**Goal:** run code as bytecode, compiled from the resolved copy of ADR-032, with the tree walker kept as the oracle (ADR-033).

**Scope:**

1. The tree walker becomes the oracle: compiled only into the builds of `make test`, `make stress` and `make fuzz`, and chosen with `ISTLE_EVALUATOR=tree`.
2. A compiler turns each top-level form, after expansion and resolution, into bytecode, with every `fn` and `macro` inside it, once.
3. A virtual machine with a stack of operands runs it, with a frame for each call, and takes the place of the tree walker in `istle`.
4. `make test` runs the C tests, `tests/lang/` and the examples of the documents on both, with the same expected output, and `make fuzz` runs each changed program on both and fails when they differ.

- Nothing visible changes: messages and positions of faults, errors, `expand`, `quote`, macros and the REPL are as before, and `include/istle.h` does not change.
- The limit of 100,000 nested calls counts calls only (ADR-033).
- Left out: an intermediate representation and its optimizations, pools for allocation, and moving a local value at its last use, which are for P28.

**Done when:**

- `loop.ist` is at least twice as fast as after P26, `calls.ist` at least 1.8 times, and `fibers.ist` at least 25% faster, measured side by side on the same machine. No benchmark is slower. `calls.ist` was to be twice as fast too, but a fifth of its time is allocating the frame of each call, which the pools of P28 take on.
- `make test` passes on both evaluators, and a minute of `make fuzz` finds no difference between them.
- *Istle Benchmarks* records the new results, where the time goes now, and the next targets.

## P28 Memory

**Goal:** cut the time that allocation and reference counting take, from what *Istle Benchmarks* found after P27 (ADR-034).

**Scope,** in this order, one commit each, with `make bench` after each:

1. Pools for the small objects of the core, kept by the context, which releasing a value reaches.
2. An intermediate tree between the resolved copy and the bytecode, from which the instructions are written, with nothing else changed.
3. Taking a local value out of its frame at its last use, so that an update in a loop finds a single reference and reuses its nodes in place (ADR-005).
4. Direct calls to the functions of the core, which check that the global still holds the function.

- Nothing visible changes, and `include/istle.h` does not change. The oracle checks the machine, as in P27 (ADR-033).
- `make bench` also shows the peak of memory of each program.
- Left out: folding constants, a linear intermediate representation, and pools for what plugins allocate.

**Done when:**

- `calls.ist` is at least 2.4 times and `loop.ist` at least 2.5 times as fast as after P26; `collections.ist` is at least 1.5 times and `json.ist` at least 10% faster than after P27. Each is measured side by side on the same machine, and no benchmark is slower than after P27.
- The peak of memory of each benchmark is at most 10% above that after P27.
- `make test` passes on both evaluators, and a minute of `make fuzz` finds no difference between them.
- *Istle Benchmarks* records the new results, where the time goes now, and the next targets.

`json.ist` was to be 15% faster, and was 13%: what is left of its time is mostly the JSON plugin and the handles of the plugin API, not the allocation of the core.

## P29 Plugin gaps

**Goal:** close the gaps that earlier phases left out of the bundled plugins and that real programs run into.

**Scope:**

- **Fibers** (ADR-035): `wait` receives an optional limit of time and gives `:timed-out` when it runs out, and `cancel` ends a fiber, which leaves what it waits for and gives `:cancelled` to whoever waits for it. Both in the core. P11 left them out.
- **Connections:** `close-writing` in `networking` ends only the writing side of a TCP connection, so that the other side reads the end while it can still answer. P14 left it out. `remote-address`, which P14 also left out, came with P20.
- **Randomness** (ADR-036): `random-generator` gives a generator that repeats a sequence from a seed, which `random-integer`, `random-float`, `random-buffer` and the new `shuffle` receive as an optional last argument. P12 left both out.
- Each new function goes into *Istle Reference*, with tests, and with a case of the fuzzer where it can fail.
- `include/istle.h` does not change, and the ABI stays at 3.
- Left out: a limit of time for `send` and `receive`, waiting for several channels at once, code that runs when a fiber is cancelled, ending the writing side of a TLS connection or of other streams, and generators of other algorithms.

**Done when:**

- A fiber that reads from a stream that never answers is waited for with a limit, gets `:timed-out` and is cancelled, and its stream is released once nothing refers to it.
- Cancelling a fiber that waits for a stream, a descriptor, a time, a channel, another fiber or a lookup of a name frees what it held, under AddressSanitizer, and whoever waits for it receives `:cancelled`.
- A client that calls `close-writing` still reads the whole answer of a server that reads until the end.
- A seed gives the same values of `random-integer`, `random-float`, `random-buffer` and `shuffle`, checked against fixed values in the tests, and `shuffle` gives every order of three elements.
- `make stress` and `make fuzz` pass, the fuzzer with cases for `wait`, `cancel`, `close-writing`, `shuffle` and `random-generator`.

## P30 Durable files

**Goal:** files that a database or a log can trust, as the ideas of an event store and a vault need (ADR-037).

**Scope,** all in the `files` plugin:

- `persist-file` and `persist-directory` wait, without holding back the other fibers, until what was written and the names of a directory are on the disk.
- `read-at` and `write-at` read and write at a position, and `resize-file` cuts or extends a file.
- `open-file` gains the modes `:create` and `:update`.
- `lock-file` takes an exclusive lock, without waiting.
- `include/istle.h` does not change, and the ABI stays at 3.
- Left out: files mapped in memory, permissions and owners, links, creating parent directories, deleting whole trees, shared locks and waiting for a lock, binary formats and checksums.

**Done when:**

- Another fiber goes on while one waits for `persist-file`.
- Many fibers that ask at once are answered with fewer trips to the disk than requests.
- Cancelling a fiber that waits, or closing the file meanwhile, leaks no memory and no descriptor.
- A failure to persist repeats until the file is opened again.
- A log whose last record was cut short is cut back and goes on receiving records.
- A second process gets `:already-locked`, and gets the lock once the first one closes the file or ends.
- `:create`, `:update`, `read-at`, `write-at` and `resize-file` work, and give the errors and faults that *Istle Reference* describes.
- `make stress`, `make fuzz` and `make tidy` pass, the fuzzer with cases for the new functions.

No test cuts the power: they check that the system is asked, and what happens when it fails.

## P31 Binary data

**Goal:** read and write binary structures, and notice when they are damaged, as the idea of an event store needs (ADR-038).

**Scope,** all in a new plugin, `binary`:

- `parse-binary` and `binary-of` read and write a table as a format describes it: integers and floats in both orders of bytes, buffers, strings, repeated values and records inside records.
- `binary-size` gives how many bytes a value takes.
- `checksum` gives the CRC-32C of a buffer, whole or in pieces.
- `include/istle.h` does not change, and the ABI stays at 3.
- Left out: UUIDs, hashes for tables, fields of less than a byte, optional fields, variants, integers of variable length, alignment, and the event store itself.

**Done when:**

- Every type is read and written in both orders, checked against fixed bytes, and what is written reads back as itself.
- `checksum` gives the published values, whole and in pieces.
- A log whose last record was cut short, or has a byte changed, is noticed when it is opened again, cut back, and goes on receiving records.
- Random bytes never cause a fault in a valid format, and a huge size allocates nothing.
- `make stress`, `make fuzz` and `make tidy` pass, the fuzzer with cases for the new functions.

## P32 Names in full

**Goal:** no name of the language is an abbreviation, and no punctuation is left where a word can be (ADR-002, ADR-009).

**Scope:**

- `fn` becomes `function`, `fill` becomes `unquote` and `fill-all` becomes `unquote-splicing`. The old names are not kept.
- `'form` is no longer read: `(quote form)` is the only way, and the fault says so.
- Plugins written in Istle, tests and documents use the new names.
- `include/istle.h` does not change, and the ABI stays at 3.
- Left out: `quasi-quote`, which is in *Istle Ideas*.

**Done when:**

- `fn`, `fill` and `fill-all` are ordinary names, and `'` is a fault that suggests `(quote ...)`.
- No code or example uses the old names.
- `make stress`, `make fuzz` and `make tidy` pass.

## P33 Timers and waiting

**Goal:** wait for time, work and the order to stop, all at once, as the idea of an event store needs (ADR-039).

**Scope:**

- `every`, in the `clock` plugin, calls a function again and again, at times that do not drift.
- `send` and `receive` receive an optional limit of time.
- `receive-any`, in the core, receives from the first of several channels that has something.
- A value goes straight to the fiber that has waited the longest for it. This mends two defects: a value could be left in a channel with fibers waiting for it, when the one it woke was cancelled, and cancelling a fiber whose channel had just closed ended `istle` with a crash.
- `include/istle.h` does not change, and the ABI stays at 3.
- Left out: waiting to send to several channels, waiting for fibers or streams along with channels, and updating a cell with a function.

**Done when:**

- `every` skips the times that pass while its action runs, ends with the first error, and ends when its fiber is cancelled.
- A limit that runs out, a cancelled fiber and a channel that closes during a wait lose no value and leak no memory, under AddressSanitizer, and leave no timer behind.
- A fiber waits for work and for a channel that closes to stop it, with `receive-any`.
- `make stress`, `make fuzz` and `make tidy` pass, the fuzzer with cases for the limits and `receive-any`.
- `fibers.ist` is not slower in `make bench`.

`fibers.ist` was to be no slower, and is 4% slower, with 3% in a run six times as long. Programs without channels lost up to 3% as well, but only from where the compiler placed the code: with functions and loops aligned to 64 bytes, they take the same time as before, and `fibers.ist` is still 4% slower.

## P34 Event store

**Goal:** a database of events that a program can trust, as the first large program written in Istle (ADR-040).

**Scope,** all in a module, `projects/event-store/`:

- `open-store`, `close-store`, `append-events`, `read-history`, `read-events` and `follow-events`.
- *Istle Event Store* teaches how to use it, with examples that run in `make test`.
- `make bench` has a program that writes, opens and reads a store.
- `core/`, the plugins and `include/istle.h` do not change, except for defects. What the language lacks goes to *Istle Ideas*.
- Left out: projections, snapshots, several segments, deleting events, an index on disk, compression, a server, followers on other machines and Raft.

**Done when:**

- A log cut at any byte of its last record opens with every event before it, and goes on receiving events.
- A byte changed before the last record gives `:damaged-log`, and the file stays as it was.
- Of many fibers that append to a history with the same expected version, only one succeeds.
- Fibers that append at once need fewer trips to the disk than calls.
- A follower that starts from the past receives each event once, in order, while others write.
- A second program gets `:already-locked`.

No test cuts the power: they cut and change the file, and replace the function that reaches the disk by one that waits or fails.

## P35 Faults and assertions

**Goal:** code in Istle can end the program with a message that points to who is wrong, and state what it takes for granted (ADR-041).

**Scope:**

- `fault`, in the core, which in a module points to the code that called the module, or to itself with `:here`.
- `assert`, a macro of the prelude.
- The event store and the plugins `dates` and `http` use `fault` where they discarded an error on purpose.
- Private names of modules are written without their number.
- `include/istle.h` does not change, and the ABI stays at 3.
- Windows leaves the documents: Istle supports Linux, WSL included, and macOS.
- Left out: contracts, a way to run tests, and intercepting faults.

**Done when:**

- A wrong argument given to the event store points to the program, and says nothing of the module.
- The place in the program is right when the calls in between are tail calls, on both evaluators.
- An assertion fails with an error, evaluates its condition once, and is not confused by the names of the caller.
- `make stress`, `make fuzz` and `make tidy` pass, the fuzzer with cases for `fault` and `assert`.
- No program in `make bench` is slower.

`fibers.ist` is 1% slower, and the others take the same time.

## P36 Tests in the language

**Goal:** tests of code in Istle, written in Istle, where one that fails does not stop the others (ADR-042).

**Scope:**

- `istle test file.ist ...`, with the macros `test` and `test-fault`.
- `assert` shows the values of a comparison that does not hold.
- The tests of the event store use them, and live in `projects/event-store/`. Only those that need a second program stay in `tests/lang/`.
- `tests/docs.sh` runs examples of tests, and *Istle Tutorial* has a chapter on them.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: directories, choosing tests by name, a limit of time and running tests in parallel.

**Done when:**

- A test that fails does not keep the next ones from running, and no test sees the state of another.
- Each way to fail has a test, and so has each exit status.
- `assert` evaluates each side of a comparison once.
- The tests of the event store check what they checked before, on both evaluators.
- `make stress`, `make fuzz` and `make tidy` pass.
- No program in `make bench` is slower.

Every program takes the same time as before.

## P37 Event store in segments

**Goal:** an event store that opens quickly and takes little memory, however long its log is (ADR-043).

**Scope,** all in `projects/event-store/`:

- The log is split into segments, and each closed one has an index on disk, which is made again when it is missing or damaged.
- `open-store` takes a `:segment-size`, and `verify-store` reads every event to find damage.
- A store of P34 opens as it is, and goes on in new segments.
- `core/`, the plugins and `include/istle.h` do not change, except for defects.
- Left out: deleting or moving away old events, projections, snapshots, compression, a server and followers on other machines.

**Done when:**

- A store with a single log, as P34 makes, opens and goes on in new segments.
- A change of segment cut at any point opens with every event that was confirmed.
- Deleting or damaging any index loses no event and gives no error.
- Damage in a closed segment is found when its event is read and by `verify-store`.
- Reading and following go through the segments without missing or repeating an event.
- Opening a million events takes less than a second.

Opening a million events takes 0.58 s and 12 MB, where it took 5.9 s and 48 MB. Writing with many fibers is about a quarter slower. As in P34, no test cuts the power.

## P38 Destructuring

**Goal:** names for the parts of a vector or a table at once, instead of one `get` at a time (ADR-044).

**Scope:**

- Patterns of vectors and tables in `let`, `loop`, `function` and `macro`, taken out during macro expansion.
- Templates give unique names to the names in patterns.
- The event store, the `http` plugin and the `dates` plugin use patterns where they read better.
- *Istle Reference* and *Istle Tutorial* describe them.
- `core/compile.c`, `core/machine.c`, `core/tree.c` and `include/istle.h` do not change, except for defects.
- Left out: patterns in `define`, values for parts that are missing, keys that are expressions, and choosing by shape, which is *Pattern matching* in *Istle Ideas*.

**Done when:**

- Each form with patterns, each fault and patterns in macros and templates have tests, on both evaluators.
- The fuzzer makes programs with patterns.
- The tests of the event store and of the plugins check what they checked before.
- `make stress`, `make fuzz` and `make tidy` pass.
- No program in `make bench` is slower.

No program is slower. The first measurements said that `loop.ist` was 9% slower, though the code of the machine was the same: it had only moved in the executable. The build now aligns it (*Istle Tech Stack*), and every program takes within 2% of the time it took before, which is as much as the measurements vary.

## P39 Pattern matching

**Goal:** choosing what to do by the shape of a value, and naming its parts at once (ADR-045).

**Scope:**

- `match`, with patterns of vectors, tables, errors and fixed values, `or` and `where`, taken out during macro expansion.
- Templates give unique names to the names in its patterns.
- The event store, the `http` plugin and the `dates` plugin use it where it reads better.
- *Istle Reference* and *Istle Tutorial* describe it.
- `core/machine.c` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: patterns for types, symbols as fixed values, names inside `or`, a warning about shapes left out, and choosing faster than one pattern at a time.

**Done when:**

- Each pattern, each fault, and `match` in macros, templates, modules and loops have tests, on both evaluators.
- The fuzzer makes programs with `match`.
- The tests of the event store and of the plugins check what they checked before.
- `make stress`, `make fuzz` and `make tidy` pass.
- No program in `make bench` is slower.

No program is slower: in runs that alternated the versions before and after the phase, every median was within 1% of the one before, except that of `event-store.ist`, which was 2.5% faster.

## P40 Deleting old events

**Goal:** an event store that does not grow forever (ADR-046).

**Scope,** all in `projects/event-store/`:

- `delete-events` deletes the closed segments up to a position.
- The versions of histories go on, even of those without events left.
- Reading or following from a deleted event gives `:deleted-events`, which says from where there still are events.
- A file on disk says where the log starts, and the lock moves to the first segment left.
- *Istle Event Store* shows how to keep a summary before deleting.
- `core/`, the plugins and `include/istle.h` do not change.
- Left out: moving segments to an archive, deleting a single history, deleting by date, and deleting by itself by age or size.

**Done when:**

- A deletion that stops at any step opens with every event that should stay, and opening finishes it.
- A history without events left goes on from its version, also after opening again.
- Going on from the `:after` of the error neither misses nor repeats an event.
- Deleting while other fibers write, read, follow, verify and index loses nothing.
- A second program gets `:already-locked` before and after deleting.
- Indexes are made again in a store with deleted events.
- A damaged or missing `start` gives `:damaged-log`, and nothing changes.
- `make stress`, `make fuzz` and `make tidy` pass.
- No program in `make bench` is slower.

As in P34, no test cuts the power: they make each step of a deletion fail.

`event-store.ist` takes the same time as before, 0.646 s where it took 0.644 s, as the median of thirty runs that alternated the versions. No other program uses the code that changed. Deleting a segment with 222,000 events of 1,000 histories took 13 ms.

## P41 Grouping and totals

**Goal:** grouping, counting and adding up many values quickly, from any source.

**Scope:**

- `reduce-by`, `group-by`, `count-by`, `sum`, `minimum` and `maximum`, in the `sequences` plugin, written in Istle.
- The functions by key go on from the results of an earlier batch.
- *Istle Event Store* shows how to add up a store in batches, and `make bench` has `grouping.ist`.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: averages, sorting by a key, functions over tables, and an aggregation inside the event store.

**Done when:**

- Each function works on lists and vectors, empty or not, on both evaluators.
- Batches of any size give the same as a single one.
- `nil` and `false` work as keys and as results.
- The first error of a function stops everything and is given.
- A wrong argument is a fault that points to the call in the program.
- The time for each element does not grow with their number, and `reduce-by` and `count-by` keep only the results in memory.
- The fuzzer makes programs with the new functions.
- `make stress`, `make fuzz` and `make tidy` pass.
- No program in `make bench` is slower.

No program is slower: the medians of fifteen runs that alternated the versions are within 1% of those before. `reduce-by` takes 0.4 µs for each element, with 200,000 and with 2,000,000 of them (*Istle Benchmarks*).

## P42 Checking programs

**Goal:** finding what would fault in a program without running it (ADR-047).

**Scope:**

- `istle_check` in `include/istle.h` and `core/check.c`, over the reader, macro expansion and the compiler.
- It finds what they refuse, undefined names, special forms and macros used as values, a `use` that would fault, and calls of functions written in Istle with a wrong count of arguments.
- It evaluates only the `define` forms of macros, functions and fixed values, and says which forms it could not check.
- `istle check file.ist ...`, with `test` and `test-fault` in files that end in `-test.ist`.
- *Istle Reference* describes it, and `CLAUDE.md` lists the command.
- The ABI stays at 3.
- Left out: warnings of style (*A linter* in *Istle Ideas*), the language server, types, and checking code that a program evaluates by itself.

**Done when:**

- Each kind of problem, each form not checked, modules and files of tests have tests, on both evaluators.
- The programs of the tests that run without a fault, the files of the projects, the plugins in Istle and the examples of the documents give no problem, which `make test` checks.
- The fuzzer checks changed programs, and the check never faults or breaks.
- `make stress`, `make fuzz` and `make tidy` pass.
- No program in `make bench` is slower.

The machine is the same code, byte for byte, and only the check, the reading of a module and the fault of an undefined name changed. In runs that alternated the versions before and after the phase, `loop.ist` took 0.126 s where it took 0.124 s, and `event-store.ist` 0.644 s where it took 0.632 s, within 2%, as much as the measurements vary when code only moves in the executable (P38). The others took the same time.

## P43 Language server

**Goal:** editors that show what `istle check` finds as code is written, through a server of the Language Server Protocol written in Istle (ADR-048).

**Scope:**

- `check-source` in the `istle` executable: `(check-source name source)` checks a source in a context of its own, as `istle check` does, and gives what it finds as a vector of tables.
- `projects/language-server/`: a module that reads and writes messages of JSON-RPC framed by `Content-Length`, and answers `initialize`, `shutdown` and `exit`, keeps the text of each open document from `didOpen`, `didChange` with the whole text and `didClose`, and publishes its diagnostics; and a program that runs it on the standard streams.
- A diagnostic goes from the place that the check gives to the end of that line.
- *Istle Language Server* says how to run it and how to set up Neovim and VS Code; *Istle Reference* describes `check-source`, and `CLAUDE.md` lists the document.
- The ABI stays at 3.
- Left out: completing names, going to a definition, hover, formatting, changes sent in pieces, and an extension for an editor (*More from the language server* and *Modes for editors* in *Istle Ideas*).

**Done when:**

- `check-source` has tests for problems, forms not checked, modules, files of tests and a source that cannot be read, on both evaluators.
- The module has tests for the framing of messages, each request and notification it handles, and diagnostics of text with characters beyond ASCII.
- A whole session sent to the program on its standard input gives the expected messages, which `make test` checks.
- `make tidy` passes, and no program in `make bench` is slower.

Only the `istle` executable changed in C, and the machine is the same code. `loop.ist` took 0.123 s where it took 0.124 s, and `event-store.ist` 0.637 s where it took 0.644 s; the others took the same time. VS Code has no client of the protocol without an extension, so *Istle Language Server* sets up Neovim and Helix, which need none.

## P44 Names in the editor

**Goal:** completing names, going to a definition and showing what a name is, in editors, from definitions and uses that the check reports (ADR-049).

**Scope:**

- `istle_check_names` in `include/istle.h` and `core/check.c`, with the compiler: the built-ins, each definition of a global, a parameter or a local name with its place, the end of where each local name is seen and the parameters of each function, whether a module exports each global, and each use of a name with the definition it refers to, in the source and in the modules that it uses.
- `names-in-source` in the `istle` executable: `(names-in-source name source)` gives a table with `:definitions` and `:uses`.
- The language server answers `textDocument/definition`, `textDocument/completion` and `textDocument/hover`. The hover shows the kind of the name, its parameters and where it is defined, without documentation in code.
- While a document cannot be read, the server uses the names of the last text of it that could.
- *Istle Reference* describes `names-in-source`, and *Istle Language Server* the new features.
- The ABI stays at 3.
- Left out: documentation in code, formatting, changes sent in pieces, finding references and renaming (*Documentation in code* and *More from the language server* in *Istle Ideas*).

**Done when:**

- `tests/check_test.c` has tests for each kind of definition, uses of locals, of globals, of built-ins and of names brought in by `use`, the end of where a local name is seen, names made by macros and patterns, and a source that cannot be read.
- `names-in-source` has tests for the same, on both evaluators.
- The module of the server has tests for each new request, at names inside a function, at globals, at names of modules and at built-ins, with characters beyond ASCII, and for a text that cannot be read.
- A whole session sent to the program on its standard input, with the new requests, gives the expected messages, which `make test` checks.
- The fuzzer gets the names of changed programs, and that never faults or breaks.
- `make stress`, `make fuzz` and `make tidy` pass.
- No program in `make bench` is slower.

The machine is the same code, byte for byte; only the check, the compiler while it checks, `use` while it checks, and the executable changed. In six rounds that alternated the versions, `loop.ist` took 0.127 s where it took 0.123 s, `calls.ist` 0.152 s where it took 0.149 s and `fibers.ist` 0.214 s where it took 0.210 s; the others were within 1.3%. An unused function added to `main`, which only moves the code of the machine, gives the same times, 0.126 s and 0.152 s, so they come from where the code lands in the executable, as in P38 and P42. Completion offers the names that a module exports, so `istle_name` says whether a global of a module is exported, and `names-in-source` whether the source could be read, beyond what was planned.

## P45 Documentation in code

**Goal:** texts that say what a name is for, written where it is defined, which programs, the REPL and editors show (ADR-050).

**Scope:**

- `(define name "text" value)` documents functions, macros and values, and `(documentation name)` gives the text, or `nil`.
- `use` brings the text along with the name, and `istle check` finds a text that is not a string and a `documentation` of a name not defined.
- `istle_documentation_set` in `include/istle.h`, for plugins and embedders, and the text of each definition in `istle_check_names` and `names-in-source`.
- A short text for each special form and each name of the core, the plugins and the `istle` executable.
- The language server shows the texts in hover and completion.
- The names that the event store and the language server export have texts, in place of the comments that said the same.
- *Istle Reference*, *Istle Tutorial* and *Istle Language Server* describe it.
- The ABI stays at 3.
- Left out: a generator of pages, texts for parameters and local names, a warning about definitions without a text, and searching the texts.

**Done when:**

- Each rule has tests on both evaluators, with macros, modules and the check.
- A test fails if a built-in name has no text.
- A whole session sent to the language server shows texts in hover and completion.
- The fuzzer makes programs with documented definitions.
- `make stress`, `make fuzz` and `make tidy` pass.
- No program in `make bench` is slower.

No program is slower: in runs that alternated the versions, every median is within 2% of the one before, and `hello.ist` starts in the same 5.9 ms with the texts of the built-in names. The new instructions first made `loop.ist` 5% slower, as they left fewer registers for the others in the loop of the machine, so they run in a function of their own.

## P46 A better REPL

**Goal:** a REPL that completes names, keeps its history between sessions and shows what a name is for (ADR-051).

**Scope:**

- `istle_global_names` in `include/istle.h`: the special forms and the global names of a context, those that the session defined included.
- `(describe name)`, in the `repl` plugin, writes how a name is called and its documentation.
- Tab completes the name at the end of the line, one candidate at a time.
- `(repl (table :history path))` keeps the history in a file, and the `istle` executable uses `~/.istle-history`, or what `ISTLE_HISTORY` says.
- *Istle Reference* and *Istle Tutorial* describe it.
- linenoise stays as it is, and the ABI stays at 3.
- Left out: *More from the REPL* in *Istle Ideas*.

**Done when:**

- `istle_global_names` has tests for special forms, built-ins, definitions of the session, names that `use` brings in and private names.
- `describe` has tests on both evaluators, for functions, macros, values, special forms, names without a text and names not defined, which `istle check` finds too.
- Tests in a pseudo-terminal cover Tab, also inside strings and comments, a pasted text with tabs, and the history: kept, turned off, not readable, private, cut to 1,000 entries and shared by two sessions. None of them touches the history of who runs them.
- `make stress`, `make fuzz` and `make tidy` pass.
- No program in `make bench` is slower.

The machine is the same code, byte for byte. In eighteen rounds that alternated clean builds of both versions, every median is within 2% of the one before, and `loop.ist` took 0.125 s where it took 0.126 s. A build over an older one first made `loop.ist` 5% slower, only because `ar` kept the order of the files in the old library, so `make` now makes it from nothing. `describe` needs a function in C, `name-description`, which is one more global name than planned.

## P47 Nested data and tables

**Goal:** reading and changing values inside nested collections with one call, and going through tables as sequences (ADR-052).

**Scope:**

- `get-in`, `put-in`, `update-in` and `update`, for values at a path of keys and indexes.
- `pairs`, `table-from-pairs` and `map-values`, for tables.
- `sort-by`, which sorts by a key.
- All in the `sequences` plugin, written in Istle, with their documentation in code.
- The event store and the language server use them where the code reads better.
- *Istle Reference* and *Istle Tutorial* describe them.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: removing at a path, and `map`, `filter` and `reduce` directly over tables.

**Done when:**

- Each function has tests on both evaluators, with tables, vectors and lists, empty or not.
- Paths that are empty, missing in the middle, through `nil` and 1,000 levels deep work.
- The first error of a function stops everything and is given, and errors can be values, elements and keys.
- A wrong argument is a fault that points to the call in the program.
- The time grows with the number of elements only, and `sort-by` calls the function of the key once for each one.
- The fuzzer makes programs with the new functions.
- `make stress`, `make fuzz` and `make tidy` pass.
- No program in `make bench` is slower.

No program is slower: in nine rounds that alternated the versions, and fifteen for `event-store.ist`, every median is within 4% of the one before, and none above it. With `get-in` where it reads each event, `event-store.ist` first took 0.66 s where it took 0.64 s, so it keeps plain `get` there. From 20,000 to 200,000 elements, the time of each function grows about ten times, and `sort-by` takes 1.17 s where `sort` takes 1.03 s. The language server keeps its `value-at`, which accepts anything on the way, since clients can send it.

## P48 Formatter

**Goal:** one layout for all code in Istle, which a command writes and checks (ADR-053).

**Scope:**

- `istle format`, which rewrites files, and `istle format --check`, which only shows those that would change.
- `format-source`, which gives the layout of a source to a program, and formatting of a whole document in the language server.
- All the code in Istle of the project in the layout, which `make format-check` checks.
- *Istle Reference* and *Istle Language Server* describe it.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: breaking long lines, formatting only a part of a document, options, and the examples in documents (*More from the formatter* in *Istle Ideas*).

**Done when:**

- The layout of a layout is the same, and a program says the same before and after it, for all the code of the project and the random programs of the fuzzer.
- The fuzzer finds no program that the reader accepts and the layout refuses, nor one that the layout makes readable.
- Comments, strings of many lines, text beyond ASCII and each problem have tests, and a file with a problem does not change.
- The language server gives one edit for a document, none when nothing changes, and `nil` when it cannot be read.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.

Eighteen of the 125 files changed, in about 130 of their 5,900 lines of code. Their tokens are the same as before.

## P49 Linter

**Goal:** warning about code that runs, but likely not as meant, in the terminal and in editors (ADR-054).

**Scope:**

- `istle_lint` in `include/istle.h` and `core/lint.c`, over the check, with the new kind of finding `ISTLE_WARNING`.
- It warns about names of `let` and `loop`, globals and names brought in by `use` that nothing reads, and about a `try` around a fixed value, a value dropped in a body, an `if` with a fixed condition and a key written twice in a `table`.
- A name that starts with `unused-` gives no warning.
- `istle lint file.ist ...`, and `lint-source`, whose warnings the language server shows.
- The files of the projects and the plugins in Istle give no warning, which `make test` checks.
- *Istle Reference* and *Istle Language Server* describe it, and `CLAUDE.md` lists the command.
- `istle_check` and `istle check` do not change, and the ABI stays at 3.
- Left out: parameters, names in patterns, names that hide others, and options (*More from the linter* in *Istle Ideas*).

**Done when:**

- `tests/lint_test.c` has tests for each warning, for names used only through macros, templates, quoted data and modules, and for sources with problems.
- The command, `lint-source` and the diagnostics of the language server have tests.
- The fuzzer lints changed programs, and that never faults or breaks.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- No program in `make bench` is slower.

The linter found 19 names in the 17 files of the projects and the plugins: a function and a name of a `use` that were left behind, and 17 names of a `let` kept only for the effect of their value, which now start with `unused-`. No warning was wrong. In nine rounds that alternated the versions, every median is within 1.3% of the one before. The values dropped give a warning in every body, that of a `function`, a `let` or a `loop` as well as a `do`, since they are the same defect.

## P50 Syntax highlighting

**Goal:** code in Istle with colors in the editors that people use.

**Scope:**

- `editors/vscode/`: an extension with a TextMate grammar, in plain JavaScript, which also starts the language server when `istle.languageServer` says where it is.
- `editors/vim/`: colors and indentation for Vim and Neovim, which take `.ist` for a style of MakeIndex without it.
- `editors/tree-sitter/`: a grammar with its queries for colors and indentation, for Helix. The parser that it generates is committed, so using it needs no `tree-sitter` command.
- `editors/emacs/`: a major mode.
- Each one colors comments, strings and their escapes, numbers, keywords, constants, special forms, the macros of the prelude and the name that a `define` gives, and has indentation and matching of parentheses.
- A special form or a macro has its color only right after an opening parenthesis, inside `quote` too.
- `make test` compares the names in each grammar with those of the core and the prelude, and `make editors-test`, which CI does not run, tests the colors and the indentation with the editors themselves.
- *Istle Language Server* says how to install each one, and *Istle Tech Stack* records the tools.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: Zed (*Colors in Zed* in *Istle Ideas*), colors by meaning from the language server (*More from the language server* there), and publishing in the stores of the editors.

**Done when:**

- A sample file with each kind of token has the expected colors in each grammar.
- The Tree-sitter grammar reads all the code in Istle of the project without an error.
- `make test` fails when a grammar lacks a special form or a macro of the prelude.
- Each one was tried in its editor, with the language server working in VS Code.

One list of expected colors, `editors/test/sample.expected`, fits the four grammars. Vim, Neovim and Emacs indent the 6,000 lines of the project exactly as `istle format` lays them out. The indentation for Lisp that Vim has moved a fifth of them, so `editors/vim/` has its own. The language server was tried in VSCodium, the free build of VS Code, with diagnostics, hover, definitions and formatting, and in Neovim, Helix and Emacs with diagnostics; Vim has no client of its own.

## P51 Limits and sandbox

**Goal:** a program that embeds Istle can run code that it does not trust, and decide how much it spends and what it reaches (ADR-055).

**Scope:**

- `include/istle.h`: `istle_limit_set` for memory, steps, time and nesting, `istle_limit_reached`, and `istle_limit_spend` for plugins. The ABI stays at 3.
- `core/limits.c`, and a count of the memory of each context. The machine and the tree walker take the same steps, and so do the functions that walk through nested values.
- The plugins of the project spend steps and ask for memory where a program decides how much work there is.
- *Istle Embedding*: embedding, the limits, what each plugin reaches, and what the limits do not promise. `make test` compiles and runs its example.
- Left out, in *Istle Ideas*: options of the `istle` command, running isolated code from Istle, interrupting from another thread and permissions finer than whole plugins.

**Done when:**

- Endless repetition, recursion, growing memory, shared values that are written or compared, and fibers that sleep each stop at the right limit.
- The memory counted returns to zero when a context is destroyed.
- The fuzzer finds the same steps on both evaluators, and also runs programs with small limits.
- A context with only the plugins that calculate reaches no files, networks, processes, clock or randomness.
- No program of `make bench` is more than 2% slower.

No program of `make bench` is more than 1.5% slower, and most are faster, by up to a fifth: a loop reuses the frame of its last turn when nothing else holds it, and everything small that the core allocates now comes from the pools of ADR-034.

## P52 Isolated code

**Goal:** a program in Istle can run code that it does not trust, and whoever runs a program can limit what it spends (ADR-056).

**Scope:**

- `evaluate-isolated`, in the new `isolation` plugin: a source evaluated in a context of its own, which has only the plugins that calculate, always with limits of steps and memory.
- Data copied in, as global names, and out, as the value.
- An error for each way in which the code can fail, which the code cannot imitate.
- `istle [--memory bytes] [--steps count] [--time milliseconds] file.ist`.
- *Istle Reference* and *Istle Embedding* describe them.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out, in *Istle Ideas*: a limit of time for isolated code, and spending only the steps that it took.

**Done when:**

- Each type of data, limit, kind of error and wrong call has tests on both evaluators.
- Isolated code reaches no files, networks, processes, clock, randomness or modules, nor the names of its caller.
- Values that share their parts, and code that never ends, stop at a limit.
- The fuzzer runs changed programs isolated, and that never faults or lasts beyond the limits.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- No program in `make bench` is slower.

No program is slower: in fifteen rounds that alternated the versions, every median is within 0.6% of the one before or below it, and `hello.ist` starts in the same 6.2 ms. The fuzzer ran about 1,500 cases without a failure. The error for a limit of nesting, and the limit of 512 levels in what is copied, were not planned.

## P53 Cryptography

**Goal:** programs can keep secrets, check passwords and sign what they give, without choices that are easy to get wrong (ADR-057).

**Scope:**

- The `cryptography` plugin, over OpenSSL: `digest`, `authentication-code`, `derive-key`, `encrypt`, `decrypt`, `hash-password`, `password-matches?` and `same-bytes?`.
- Hexadecimal, base64 and the base64 of URLs in the `binary` plugin.
- Hashes of passwords run in threads, while the other fibers go on.
- The functions respect the limits of ADR-055.
- *Istle Reference*, *Istle Embedding* and *Istle Tech Stack* describe them.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: *More from cryptography* in *Istle Ideas*.

**Done when:**

- Each algorithm and each way to write bytes as text gives the results that its standard publishes.
- No message with a byte changed, in it or in what is associated with it, can be decrypted.
- A fiber goes on while another hashes a password, and one cancelled in the middle leaves nothing behind.
- The fuzzer encrypts random bytes, writes them as text and reads them as each of these.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- No program in `make bench` is slower.

A hash of a password takes about 0.2 s on the machine of *Istle Benchmarks*. No program is slower: in thirteen rounds that alternated the versions, every median is within 1.2% of the one before, but for `json.ist`, whose code did not change: it took 3.0% longer there, and 4.8% less in forty rounds of its own.

## P54 More from HTTP

**Goal:** serving and calling HTTP without holding bodies in memory, and reading URLs without decoding them by hand (ADR-058).

**Scope:**

- `parse-url-path`, `url-path-of`, `parse-query`, `query-pairs` and `query-of`.
- Streams as the `:body` of responses and requests, sent in chunks as they are read.
- `:stream true` in `serve-http` and `request-http`, which gives the body as a stream, made in C inside the plugin.
- `:body-limit` in `request-http`, 64 MiB unless given.
- `:redirects` in `request-http`, and the `:url` of each response.
- *Istle Reference* describes them.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: the size of a stream, a pool of connections, `Upgrade`, multipart bodies, ranges, proxies and compression (*More from HTTP* in *Istle Ideas*).

**Done when:**

- Each function, option and error has tests on both evaluators, and streams and redirects over TLS too.
- A body of hundreds of megabytes goes in each direction without the memory growing with it.
- Other fibers run while a body is slow, and cancelling a transfer in the middle leaves nothing open.
- The fuzzer sends random requests and responses, with bodies as streams or whole, and what the functions of URLs write reads back the same.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- No program of `make bench` is slower.

Bodies of 300 MB go in each direction in a context limited to 32 MiB. Each program of `make bench` executes within 0.8% of the instructions it did before, compared instead of times because the machine was busy. Starting `istle` executes 6% more, about four million instructions, since the plugin has more code to read.

## P55 Text patterns

**Goal:** a program can find, take apart and replace pieces of text by their shape, in a time that no text or pattern makes explode (ADR-059).

**Scope:**

- `match-text`, `find-text`, `find-all-text` and `replace-text`, in the new `text-patterns` plugin, for strings and buffers.
- Patterns as data in words, with classes of characters, sets, choices, repetitions and names for parts.
- An engine of its own, which follows every choice at once and spends the steps of ADR-055.
- Isolated code has the plugin too.
- *Istle Reference* and *Istle Embedding* describe it, and the Glossary defines a text pattern.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out, in *Istle Ideas*: patterns prepared once, ignoring case, ends of words and lines, repetitions that take the least, splitting by a pattern, and the notation of regular expressions.

**Done when:**

- Each piece, preference, kind of text and fault has tests.
- The fuzzer compares the engine with a second one, simple and going back, on random patterns and texts.
- Patterns that take exponential time in engines that go back take steps in proportion to the text.
- `make bench` has a program that searches.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- No other program in `make bench` is slower.

The two engines found the same in 200,000 random patterns, and the fuzzer noticed a defect planted on purpose. In eleven rounds that alternated the versions, on a machine busy with other work, the medians of seven programs of `make bench` are between 3.4% faster and 1.3% slower than before, which is within its noise, and starting takes the same 12 ms. The limits of 10,000 for the size of a pattern and of 64 names were not planned as numbers.

## P56 SQLite

**Goal:** a program in Istle keeps and queries data in a SQLite database, without holding back its other fibers (ADR-060).

**Scope:**

- `open-database`, `query-database`, `execute-statement` and `run-transaction`, in the new `sqlite` plugin, and `close`.
- A thread for each connection, which runs one statement at a time.
- Parameters by position and by name, rows as tables, and the five types of SQLite.
- Transactions that are undone when their action gives an error or their fiber is cancelled.
- Errors for constraints, for a busy database and for the rest.
- SQLite 3.37 or later, the one of the system, in *Istle Tech Stack* and in the container of CI.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out, in *Istle Ideas*: rows one at a time, prepared statements, functions of Istle in SQL, backups and nested transactions.

**Done when:**

- Each function, type and kind of error has tests on both evaluators.
- Other fibers go on while a statement runs or waits for a busy database.
- Cancelling at any moment of a transaction leaves nothing written and the connection free.
- `make test`, `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.

The SQLite of macOS turned out not to empty the cache of the disk after a commit, even when told to, so the plugin does it: a hundred commits ask for it a hundred times, where they asked for none. The tests of the plugin also pass with ThreadSanitizer.

## P57 Command line

**Goal:** a program describes its options and arguments once, and gets their values, its help and messages for whoever calls it (ADR-061).

**Scope:**

- `parse-arguments` and `command-help`, in the new `command-line` plugin, written in Istle. The `istle` executable always loads it.
- Long and short options, arguments, types, choices, defaults, repetition, and values from the environment.
- *Istle Reference*, *Istle Tutorial* and *Istle Embedding* describe it.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: *More from the command line* in *Istle Ideas*.

**Done when:**

- Each form, type, source of a value, message and wrong description has tests on both evaluators.
- A program in `tests/lang/command-line/` reads its real command line and environment.
- The time grows with the number of arguments only.
- The fuzzer reads random arguments with random commands, and the result is always the help, an error or a value for each name.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- No program in `make bench` is slower, but for what the new plugin adds to every start.

Every program starts about a tenth slower and with 0.4 MB more, since the source of the plugin is evaluated each time: in 300 runs that alternated the versions, `hello.ist` took a median of 11.9 ms of processor where it took 10.8 ms. The machine was busy with other work, which makes both numbers high and hides differences of a few percent in `make bench`. In three rounds, the longer programs showed no difference beyond that noise.

## P58 Faster start

**Goal:** a program that does not use the plugins written in Istle does not pay for them when it starts (ADR-062).

**Scope:**

- `istle_names_define_later` in `include/istle.h`, an addition to ABI 3: names that a plugin defines when something first uses one of them.
- `prelude`, `sequences`, `http`, `dates` and `command-line` use it.
- *Istle Embedding*, *Istle Reference* and *Istle Benchmarks* describe what changes.
- The representation of values does not change, and bytecode still has no format in files.
- Left out: *Snapshots*, in *Istle Ideas*, and loading OpenSSL only when it is needed, which P76 does.

**Done when:**

- `hello.ist` executes at least a third fewer instructions.
- `evaluate-isolated` and `istle test` are faster too.
- The expected output of every test stays the same, and nothing that programs see changes but how much memory counts toward its limit.
- The fuzzer compares each program with one whose plugins defined everything from the start.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- No program of `make bench` executes more instructions.

`hello.ist` executes 46 million instructions instead of 74, takes 5.3 ms of processor instead of 8.2 ms, and 1.3 MB instead of 3.2 MB. Evaluating a small isolated source takes a twelfth of the instructions, and a file with 200 small tests half of them. *Istle Benchmarks* has the numbers.

## P59 More from tests

**Goal:** `istle test` serves larger projects: it finds the files, runs only some tests, goes on after one that never ends, and lets tests clean up (ADR-063).

**Scope:**

- Directories as paths, for the files in them that end in `-test.ist`.
- `--name text`, for the tests whose name contains it.
- A limit of 60 seconds for each test, `--time milliseconds` and `limit-test-time` for another.
- `after-test`, for what runs when a test has ended, even by a fault. The tests of the event store delete their stores with it.
- `istle check`, `istle lint` and the language server know the names of tests in `test-*.ist` too.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: running tests in parallel, in *Istle Ideas*.

**Done when:**

- Each option, each way to fail and each wrong command line has a test, on both evaluators.
- A test that never ends, by repeating, waiting or leaving a fiber, fails, and the next ones run.
- What `after-test` receives runs after each way in which a test can end.
- The files of tests that existed run unchanged.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.

## P60 Compression

**Goal:** a program reads and writes gzip and zstd, whole or as streams larger than memory (ADR-064).

**Scope:**

- `compressed-writer`, `compressed-reader`, `compress` and `decompress`, in the new `compression` plugin, written in C over zlib and zstd. The `istle` executable always loads it.
- Levels, limits of size, several members in a row, and errors for damaged data.
- zlib 1.2.11 or later and the static library of zstd 1.4.0 or later, in *Istle Tech Stack* and in the container of CI.
- The functions respect the limits of ADR-055.
- *Istle Reference* and *Istle Embedding* describe them.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: *More from compression* in *Istle Ideas*, and compression in HTTP.

**Done when:**

- Each function, option and kind of error has tests on both evaluators.
- The commands `gzip` and `zstd` read what the plugin writes, and the plugin reads what they write.
- Data cut short at any byte is an error, and data with any byte changed is an error or the same data.
- Data much larger than memory goes through with memory that does not grow with it.
- The fuzzer compresses random bytes, damages the result, and gets the same from buffers and from streams.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- The start of `istle` is measured by the instructions that it takes.

An empty program takes 46.5 million instructions to start where it took 46.0 with P58, about 1% more, and the same memory. 602 MB go into a compressed file and back with a peak of 7 MB for gzip and 12 MB for zstd, the same as for 12 MB of data.

## P61 WebSockets

**Goal:** programs keep a conversation open with a browser or with another program, with messages in both directions (ADR-065).

**Scope:**

- `open-websocket`, `accept-websocket`, `send-message`, `receive-message`, `close-websocket` and `websocket-protocol`, in the new `websockets` plugin, over `ws://` and `wss://`.
- `Upgrade` in `serve-http` and `request-http`, for any protocol.
- Pings, the closing handshake, limits of size and of time, protocols and the check of the origin.
- *Istle Reference*, *Istle Embedding* and *Istle Tech Stack* describe them.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: *More from WebSockets* in *Istle Ideas*.

**Done when:**

- Client and server have tests on both evaluators, with and without TLS, for messages in fragments, each kind of frame that is not valid, closing, limits and cancelling.
- An implementation that is not Istle's agrees with it, as a client and as a server.
- The fuzzer sends random frames to a server and to a client, which receive the messages that were sent.
- A hundred conversations at once go on in `make stress`, and those cancelled in the middle leave nothing open.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- What the plugin adds to every start is measured.

The Autobahn Testsuite, run by hand, ran its 301 cases that are not about compression against the client and against the server, and none failed. In four, about text that is not UTF-8, it calls the answer right but late, since the text is only checked when the message ends. The client of Node 26 also talks to the server. Starting `istle` executes 0.4% more, about 200,000 instructions, since the names of the plugin wait for their first use (ADR-062); instructions are compared instead of times because the machine was busy.

## P62 Instructions that do more

**Goal:** programs that calculate execute fewer instructions of the processor, and behave exactly as before (ADR-066).

**Scope:**

- Three combined instructions, for `+`, `-`, `*`, `/`, `remainder`, `<` and `=` with two arguments: both simple, only the last one simple, or both already on the stack. A name or a constant is simple.
- The machine calculates by itself with integers and floats, and a comparison that an `if` follows jumps at once.
- A pass over the finished bytecode puts them in, and the sequences that they stand for stay, for everything else.
- The functions of the core and the machine share one implementation of the arithmetic.
- `include/istle.h` does not change, and the ABI stays at 3.
- Left out: a combined call of any other function of the core, which saved 1% or less, and *Faster dispatch*, *Caches at calls*, *Inferring types* and *Folding constants*, in *Istle Ideas*.

**Done when:**

- `calls.ist` executes at least 30% fewer instructions, `loop.ist` 40%, and `collections.ist` and `fibers.ist` 15%.
- No program of `make bench`, nor the start of `istle`, executes over 1% more.
- Each combined instruction has tests on both evaluators, with every kind of argument, faults and their places, limits of steps, and names of the core that get another value, even while the arguments run.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.

`calls.ist` executes 34% fewer instructions, `loop.ist` 45%, `collections.ist` 19% and `fibers.ist` 16%, and no program executes more. *Istle Benchmarks* has the numbers.

## P63 References and rename

**Goal:** in an editor, finding every reference of the name under the cursor and renaming it everywhere, without changing what the program means (ADR-067).

**Scope:**

- The language server answers `textDocument/references`, `textDocument/documentHighlight`, `textDocument/prepareRename` and `textDocument/rename`, for globals, macros, parameters, local names, names of patterns and names that modules export, in every file of the folders of the editor.
- The check places names that go through macros and those of patterns, and reports the calls of macros, in `core/expand.c` and `core/pattern.c`.
- `source-files`, and texts in place of files in `names-in-source`, in the `istle` executable.
- *Istle Reference* and *Istle Language Server* describe them.
- `include/istle.h` does not change, and the ABI stays at 3.
- Left out: semantic tokens, formatting a part of a document, changes sent in pieces, and renaming outside an editor (*More from the language server* in *Istle Ideas*).

**Done when:**

- Each kind of name, each refusal, names beyond ASCII and both encodings of positions have tests.
- A program of three files gives the same result after its names change.
- *Istle Language Server* says what references and renaming do not find.
- `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- No program of `make bench` executes more instructions, beyond the noise of the measure.

In the 153 files of Istle of this repository that can be read, the check missed about 240 uses and placed 58 definitions beside their names. Now it sees every use outside templates and quotes, and only what a macro defines is at the call. Each of the 1,099 definitions of four files of the projects was renamed, one after the other: three were refused, since they define a built-in again, and the tests of the event store still pass. Of the language server's, the only two that failed were those whose expected output this phase changes. Renaming an exported name in eight files takes less than a second.

The machine is the same code. Compared by instructions executed, since the machine that ran them was busy, `make bench` is within 1% of before, which a version where only `cli/` changed also shows. Fuzzing took one minute, with 356 programs.

## P64 Terminal

**Goal:** a program reads keys as they are pressed, writes in colors, knows the size of the terminal and draws on the whole screen, and always leaves the terminal as it found it (ADR-068).

**Scope:**

- `take-terminal`, `read-key`, `draw-screen`, `terminal-size`, `styled-text` and `text-width`, in the new `terminal` plugin. The `istle` executable always loads it.
- Keys with Control, Alt and Shift, in the forms of the common terminals of macOS and Linux.
- Colors by name, of the 256 and of 24 bits, `NO_COLOR`, and characters of zero, one and two columns.
- The message of a fault is written once the terminal is given back.
- *Istle Reference*, *Istle Embedding* and *Istle Tech Stack* describe it.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: *More from the terminal* in *Istle Ideas*, Windows, terminfo and ncurses.

**Done when:**

- Each function has tests in a pseudo-terminal, and for when the input or the output is not a terminal, on both evaluators.
- Tests show that the terminal is restored after each way to end that can be caught, and the documents say which cannot.
- Waiting for a key does not stop other fibers, and a fiber that waits can be cancelled.
- The fuzzer gives random bytes as keys, and compares random screens written in full and only where they changed.
- `make test`, `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- What the plugin adds to every start is measured by the instructions that it takes.

An empty program executes 46.8 million instructions to start where it executed 46.4, about 1% more, as medians of 120 runs of each on macOS. The names of the plugin wait for their first use (ADR-062), so this is what loading it costs. The bytes of the keys come from terminfo, and no key was pressed by hand in each terminal.

## P65 Static site generator

**Goal:** a program written in Istle turns the documents of Istle, or any directory of Markdown, into a site of HTML pages (ADR-069).

**Scope,** all in `projects/static-site-generator/`:

- A module that reads Markdown as data and writes it as HTML, and another that colors code in Istle.
- A generator of pages with a list of the others, an index, links between the documents, titles in italics as links, and a check of the links.
- A program with its command line, and a style for light and dark.
- *Istle Static Site Generator* describes them.
- `core/`, the plugins and `include/istle.h` do not change, and the ABI stays at 3. What the language lacks goes to *Istle Ideas*.
- Left out: publishing the site, and *More from the static site generator* in *Istle Ideas*.

**Done when:**

- `make test` makes the site of `docs/`, and a program that sees only its HTML finds no broken link.
- Each form of Markdown has tests, malformed text and escaping included.
- Repetitions and random mixes of marks never make the reader fault.
- The time to read a document grows linearly with its size, shown by instructions executed.
- The generator never deletes a file, and refuses to replace one that it did not write.
- `make test` and `make format-check` pass, with `istle check` and `istle lint` clean on the project.

Reading `docs/adrs.md`, of 189 KB, and writing its HTML takes 1.80 billion instructions, about 0.1 s, of which 0.05 are the start of `istle`. Twice the text takes 3.56 and four times 7.11. Thirty-four hostile texts, such as thousands of brackets, of marks never closed or of rows without cells, also take at most twice as much for twice the size. The whole site of `docs/` takes 5.9 billion, about 0.4 s, and 14 MB of memory.

## P66 JSON performance

**Goal:** reading and writing JSON executes fewer instructions of the processor, for large documents and for the small ones of a web API, with the same results and errors (ADR-070).

**Scope:**

- Pools that keep up to 8 MB more in each context, and objects of up to 640 bytes.
- Strings and buffers that keep their hash, and vectors and tables that plugins make at once.
- The paths of the `json` plugin that run most, when reading and when writing. The parser stays, instead of yyjson.
- `json-messages.ist` in `make bench`, with small documents.
- `include/istle.h` and what programs see do not change, and the ABI stays at 3.
- Left out: fewer handles, which need a change of the public API, *Giving back the pools* and *More from JSON*, in *Istle Ideas*.

**Done when:**

- Reading executes at least 55% fewer instructions for a large document, 45% for an answer of an API and 25% for a request; writing, 30% for each; and `json.ist`, 40%.
- No program of `make bench`, nor the start of `istle`, executes over 1% more.
- Tests cover each place where the end of a run of plain text can fall, the edges of numbers, repeated keys, limits, malformed documents and the pools after a peak, and the fuzzer compares numbers with `strtod`.
- `make test`, `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.

Reading executes 61% fewer instructions for a large document, 52% for an answer and 31% for a request; writing, 35%, 36% and 38%. `json.ist` executes 48% fewer, and no program over 0.6% more. *Istle Benchmarks* has the numbers.

## P67 Property tests

**Goal:** under `istle test`, a program says what holds for any input of some shape, and a failure comes with a small input and with what repeats it (ADR-071).

**Scope:**

- `property`, and generators of integers, floats, booleans, strings, keywords, buffers, vectors, tables and choices, which functions of a program combine.
- A search for a smaller input among the choices that the generators took.
- `--runs count` and `--seed number`, with a new seed each time unless given.
- `istle check`, `istle lint`, `istle format`, the language server and the indentation of the editors know the new names.
- Properties of the plugins `binary` and `json`: what they write, they read back.
- `core/` and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: *More from properties* in *Istle Ideas*.

**Done when:**

- Each generator, option, way to fail and wrong command line has a test, on both evaluators.
- Tests show that a failure gives a small input, that its seed repeats it, and that a property that holds passes.
- Fibers, `after-test`, `--name` and the limits of time work as in other tests.
- `make editors-test` finds nothing new, and `make tidy` and `make format-check` pass.

A hundred runs of a property over vectors of integers execute 35 million instructions more than one run, less than the 59 million that `istle test` takes with one. A failure of the same property whose search takes 88 runs executes 654 million, since each attempt that fails evaluates the file again. The names wait for their first use (ADR-062), so a file without properties executes as much as before, within 1%. `make editors-test` finds one line whose indentation is wrong in Vim, as it did before this phase: line 51 of `tests/lang/command-line/rename.ist`, after a string of many lines that has code in it.

## P68 More networking

**Goal:** programs send and receive UDP datagrams and talk over Unix sockets, with fibers that wait as they do for TCP (ADR-072).

**Scope,** all in the `networking` plugin:

- `open-datagram-socket`, `connect-datagram-socket`, `send-datagram` and `receive-datagram`. `listening-port` and `close` also work on their sockets.
- `connect-unix` and `listen-unix`, with the connections and the listeners of TCP, so TLS and `serve-http` work over them as they are.
- `host-addresses`, which gives the addresses of a name.
- *Istle Reference* and *Istle Embedding* describe them.
- `core/`, the `event-loop` plugin and `include/istle.h` do not change, and the ABI stays at 3.
- Left out: *More networking* in *Istle Ideas*.

**Done when:**

- Each function has tests on both evaluators, on macOS and Linux: waiting, cancelling, closing, IPv4 and IPv6, datagrams at the limits of size, and paths that are too long, taken or left behind.
- Tests stay inside the machine, with no fixed ports.
- The tests of TCP pass unchanged.
- The fuzzer sends random datagrams to random addresses, and gives random paths.
- `make test`, `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- What the plugin adds to every start is measured by the instructions that it takes.

An empty program executes 47.1 million instructions to start where it executed 46.5, about 1% more, as medians of 100 runs of each on macOS, taken in turns. Twenty thousand writes and reads over TCP take as many as before, 1.20 billion. The names could not wait for their first use (ADR-062), which is only for those written in Istle.

## P69 Web framework

**Goal:** services and pages written in Istle over the `http` plugin, with routes, HTML that is safe by default, and cookies (ADR-081).

**Scope:**

- `projects/web-framework/`, with three modules: `web-framework.ist` for routes, forms, pages and redirects, `html.ist` for HTML as data, and `cookies.ist` for cookies, signed or not.
- `:set-cookies` in the responses of `http/serve` and `http/request`, the only change in `plugins/http`.
- *Istle Web Framework* describes the modules, and *Istle Reference* `:set-cookies`.
- `core/` and `include/istle.h` do not change, and the ABI stays at 4. There is no new syntax and no new dependency.
- Left out: what *More from the web framework* in *Istle Ideas* lists.

**Done when:**

- An example service with routes, a form, cookies and pages runs in the tests, over real connections and without fixed ports.
- Hostile text in every place where the framework puts it, in HTML, headers, cookies, paths and redirects, has tests, and none of it is a fault.
- The tests of `http` that were there pass unchanged.
- Requests under many connections leave nothing open.
- `istle check`, `istle lint` and `istle format` are clean on the project.
- `make test`, `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- A request of `http` without the additions, the start and each program of `make bench` execute at most 1% more instructions.

Against P75, an empty program executes as many instructions as before, 19.8 million, and a request and its answer 0.7% more. The programs of `make bench` stay within what they vary from one run to the next. The source of `http` is longer, so a program that uses it executes 1.6% more until its first request, 45.1 million where it executed 44.4. In the framework, choosing among ten routes that start alike takes 138,000 instructions, a row of a table with three cells and a link 191,000, and signing or checking a cookie from 105,000 to 133,000. These are measured on macOS.

## P70 Names of plugins

**Goal:** names of plugins cannot clash with each other or with those of a program, and each file says which plugins it uses (ADR-073).

**Scope:**

- Names with the prefix of their plugin, such as `text/slice`, and `use` with the name of a plugin, with or without names to bring in.
- What a program defines under a name of the core or of the prelude is private to it.
- `print` in the plugin `standard-streams`.
- ABI 4, with `istle_embedder_load`.
- `istle check`, `istle lint`, `names-in-source`, the language server and the REPL know plugins and the names that come from them.
- Every plugin, project, test, benchmark and document written with the new names. The event store has a cell, `disk`, with the functions that change files, since tests can no longer replace them by defining their names again.
- Left out: *Direct calls to plugins* in *Istle Ideas*.

**Done when:**

- Each rule of ADR-073 has a test, on both evaluators, with the message of its fault.
- A program that defines `reduce` does not change `sequences/sum`.
- The examples of the documents run with the new names.
- `make test`, `make stress`, `make fuzz`, `make tidy` and `make format-check` pass, and `make editors-test` finds nothing new.
- No program of `make bench` executes over 1% more instructions.

An empty program executes 47.2 million instructions to start where it executed 46.8, 0.9% more, and checking the event store takes 1.8% more. The programs of `make bench` execute the same, within 1%. `make editors-test` still finds only the line of `rename.ist` that P67 describes, now line 55.

## P72 Patterns by type in match

**Goal:** a `match` chooses by the type of a value and gives it a name (ADR-075).

**Scope:**

- `(type :integer pattern)` and `(type (or :string :buffer) pattern)` in the patterns of `match`, with any pattern inside or none.
- Faults for types that do not exist, which `istle check` finds too.
- Unique names in templates, and places of the names for the language server.
- The fuzzer writes the new pattern.
- *Istle Reference* and *Istle Tutorial* describe it.
- `include/istle.h` does not change, and the ABI stays at 4.
- Left out: *More from pattern matching* in *Istle Ideas*, and rewriting existing code with the new pattern.

**Done when:**

- Each rule of ADR-075 has a test, on both evaluators, with the message of its fault, and in templates too.
- The names that the pattern binds have their places, and renaming them works.
- `make test`, `make stress`, `make fuzz`, `make tidy` and `make format-check` pass, and `make editors-test` finds nothing new.
- No program of `make bench` executes over 1% more instructions, and the start of an empty program is measured.

An empty program executes 47.2 million instructions to start where it executed 47.0, 0.4% more, as the smallest of five runs of each on macOS, taken in turns. The programs of `make bench` execute the same, within 1%. In a loop that chooses between an integer and a string, the new pattern executes 48% fewer instructions than `where` with `type-of`, and 28% fewer than a chain of `if`. `make editors-test` still finds only the line of `rename.ist` that P67 describes.

## P73 HTTP uploads and connections

**Goal:** programs receive and send forms with files, use the connections of a client again and exchange compressed responses (ADR-076).

**Scope,** all in the `http` plugin:

- `http/connections`, and `:connections` in requests, which keep connections for the next ones and send again what was lost, when that is safe.
- `http/parse-multipart`, `http/receive-parts` and `http/multipart-of`, for `multipart/form-data`, with limits, and the answers 400 and 413 for forms that are not accepted.
- `:compress` in responses and `:decompress` in requests, over the `compression` plugin, which `http` does not require.
- *Istle Reference* and *Istle Embedding* describe them.
- `core/` and `include/istle.h` do not change, and the ABI stays at 4.
- Left out: what *More from HTTP* in *Istle Ideas* lists.

**Done when:**

- Each rule of ADR-076 has a test on both evaluators, with malformed and hostile input, limits, servers that close idle connections, and TLS.
- The tests of HTTP and of WebSockets that were there pass unchanged.
- Thousands of requests share a few connections and leave nothing open, and a file of 300 MB in a form goes through a context limited to 32 MiB.
- The fuzzer reads random forms, whole and in pieces, with the same result, and random responses over connections that are used again.
- `make test`, `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- A request without the additions, and an empty program, execute at most 1% more instructions.

A request and its answer, with the client and the server in the same program, execute 768,000 instructions where they executed 881,000, since names of headers are now checked with a table of bytes. With `:connections` they execute 503,000. Over TLS they take 79.7 million, and 0.56 million over a connection that is used again. For a response of 7.3 KB, 801,000 become 1.17 million when it is compressed with zstd, 1.29 million with gzip, and 1.30 million when the client also decompresses it. An empty program executes 47.2 million instructions to start where it executed 47.0, 0.3% more. These are medians on macOS, with the versions taken in turns.

## P75 Cheaper calls

**Goal:** calls of functions written in Istle execute fewer instructions of the processor, and programs behave exactly as before (ADR-078).

**Scope:**

- The names of a function that makes no other function, and of a top-level form like that, stay on the stack of the fiber, without a frame. The others keep their frames.
- A call in progress no longer counts a reference to its code, sets only the fields that the machine reads, and checks the number of its arguments with one comparison.
- What few calls need is out of the loop of the machine.
- `include/istle.h` does not change, and the ABI stays at 4.
- Left out: frames with only the names that a function keeps, allocating frames faster, calls of functions of plugins, *Inferring types* and *Faster dispatch*, in *Istle Ideas*.

**Done when:**

- `calls.ist` executes at least 25% fewer instructions, `grouping.ist` 15% and `event-store.ist` 8%.
- No other program of `make bench`, nor the start of an empty program, executes over 1% more.
- Tests on both evaluators cover functions that keep names, fibers that pause and are cancelled inside a call, faults and their places, tail calls between functions with and without frames, rest parameters, nested `let` and `loop`, and limits.
- `make test`, `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.

`calls.ist` executes 29% fewer instructions, `grouping.ist` 19% and `event-store.ist` 11%, and no program executes over 1% more. *Istle Benchmarks* has the numbers.

## P76 OpenSSL when it is used

**Goal:** a program that uses neither TLS nor cryptography does not pay for loading the libraries of OpenSSL when it starts (ADR-079).

**Scope:**

- `plugins/openssl/`, which is not a plugin: it opens OpenSSL at the first use, for `tls`, `cryptography` and `websockets`.
- `make` finds the names of the libraries, and links nothing with them.
- A fault that says why, in the functions that need OpenSSL, when it is missing or is not of the version of the build.
- *Istle Tech Stack*, *Istle Embedding*, *Istle Reference* and *Istle Benchmarks* describe what changes.
- `core/` and `include/istle.h` do not change, and the ABI stays at 4.
- Left out: new functions of TLS or cryptography, linking OpenSSL statically, and putting off SQLite or zstd.

**Done when:**

- A program of one expression executes at least 25 million instructions fewer on macOS, and 0.6 million fewer on Linux, outside the kernel.
- A program that uses TLS or cryptography executes at most 1% more, and so does each program of `make bench`.
- Programs that use them give the same results, errors and faults.
- The first use at once from several fibers and from several threads, a missing library, one that is too old, one that is too new and one without some function have tests.
- `make test`, `make stress`, `make fuzz`, `make tidy` and `make format-check` pass on macOS and Linux.

A program of one expression executes 19.9 million instructions on macOS where it executed 47.1, and 1.74 million on Linux, outside the kernel, where it executed 2.46. One digest takes 44.0 million instead of 53.4, and a server of TLS whose certificate is missing 59.9 instead of 59.5, 0.6% more. *Istle Benchmarks* has the numbers.

## P77 File trees and links

**Goal:** programs create a directory with the parents it lacks, delete a whole tree safely, and tell a symbolic link from what it points to (ADR-080).

**Scope:**

- `files/create-directories`, `files/delete-tree` and the option `:itself` of `files/details`, in the `files` plugin.
- The static site generator and the tests of the projects use them, and their own versions are gone. The generator no longer goes into symbolic links to directories, which made it fail when they went in circles.
- `core/` and `include/istle.h` do not change, and the ABI stays at 4.
- Left out: permissions, owners, times other than the last change, other kinds of lock, creating and reading symbolic links, copying trees, watching files and temporary files.

**Done when:**

- No test finds a way for deleting a tree to reach outside it: through symbolic links at any depth and at the root, through directories replaced after each step of the deletion, and with another process that exchanges them all the time.
- Failures, trees of 600 levels and paths longer than the system takes, names that are not UTF-8, limits and cancelling have tests on both evaluators, on macOS and Linux.
- Other fibers run while a large tree is deleted, and no descriptor stays open.
- Tests delete only inside directories that they made.
- `make test`, `make stress`, `make fuzz`, `make tidy` and `make format-check` pass.
- An empty program and each program of `make bench` execute at most 1% more instructions.

An empty program executes 19.8 million instructions to start where it executed 19.7, 0.5% more, and each program of `make bench` at most 0.9% more. These are medians on macOS, with the versions taken in turns. Each function of the system that the executable did not use before adds up to 0.1 million to its start there, so the plugin does without two that it could use. Deleting 50,000 files takes about 2 s on macOS, 40 µs for each, almost all of it in the system. A disk image mounted inside a tree, which no test does, was tried by hand on macOS: the deletion stopped before it.

## Package: Istle for services (P78 to P94)

**Goal:** Istle competes with Node.js and Java for network services and command-line tools. Graphical interfaces, Android and numeric computing stay out of the target.

**How to use it:** the package is not one delivery. Each phase has its own branch and pull request, can wait, and can be split again when it starts. Only the dependencies in the table fix the order; the numbers give the suggested one.

**What it decides.** The package wins over earlier phases, ADRs and ideas that say otherwise. ADR-082 holds the decisions below. The phases that are done stay as they were written, and the other ADRs change in the phases that the table names.

- **Embedding is no longer a goal.** `include/istle.h` becomes internal, with no promise to programs in C. Separate contexts stay inside the runtime, since tests, `isolation` and workers need them.
- **The plugins become the libraries of the standard library,** always present and with the version of the language. `(use text)` and `text/slice` stay as they are (ADR-073).
- **Packages hold only Istle code** at first. Code in C from other people, through an interface to foreign functions, waits until after 0.1.
- **Packages come from Git,** with no central registry and no scripts that run when they are installed.
- **Parallelism is workers,** each with a context and a thread of its own, that exchange copies of messages. Memory is not shared, so counting references stays without atomic operations.

| Part | Phases |
| --- | --- |
| Standard library | P78, P79 |
| Faults | P80, P81 |
| Seeing what a program does | P82, P83, P84, P85 |
| Packages | P86, P87, P94 |
| Release | P88, P89 |
| Many cores | P90, P91 |
| Native code | P92, P93 |

## P78 Standard library

**Goal:** what were plugins are the libraries of one standard library that every program has, in the code and in the documents (ADR-082).

**Scope:**

- A plugin is called a library, and an embedder the owner of a context, in the code, the messages, the documents and the names of `include/istle.h`. The option `:plugins` of `isolation/evaluate` is `:libraries`.
- `plugins/` is `libraries/`.
- The version of the ABI leaves, since the core and the libraries are always built together.
- *Istle Reference*, *Istle Tutorial* and the comments of `include/istle.h` present the standard library as always there.
- *Istle Embedding* leaves, with its example in `make test`. What it says about limits and about what each part reaches moves to *Istle Reference*.
- `isolation/evaluate` still chooses what the code reaches.
- Left out: changing how the libraries call the core (P79).

**Done when:**

- Every program and test in Istle passes, unchanged but for `:libraries` and the messages that said plugin.
- No document tells a reader to embed Istle or to bring code in C of their own.

## P79 Direct calls to the standard library

**Goal:** calling a function of the standard library costs close to calling one of the core.

**Scope:**

- Measuring what each call through the API takes. After P75, `(text/position-of "abc" "b")` took about 740 instructions, with handles and scopes among the largest parts.
- An internal API without handles where the measures justify it: `include/istle_values.h`, used by `text` and `json`. Their functions are called as those of the core are.
- Every function in C of a library declares how many arguments it takes, and `istle check` reports a wrong count.
- `library-calls.ist` in `make bench`.
- Left out: finding the function when the code is compiled, which the measures did not justify, and moving the other libraries.

**Done when:**

- The ADR sets a target from the first measures, and `make bench` reaches it with no program over 1% slower.
- Both evaluators give the same results and faults as before.

## P80 Faults that end one fiber

**Goal:** a program can go on after a fault in one of its fibers.

**Scope:**

- A boundary, chosen by the program, that turns the fault of a fiber into a value for whoever supervises it, with its message and the calls that led to it: `start-supervised`, whose fiber ends with an error of the kind `:faulted`.
- Without that boundary, a fault still ends the program.
- Going past a limit of memory, steps or time (ADR-055) still cannot be intercepted. That of nesting, which each fiber has for itself, ends only a supervised fiber.
- What a fiber held is released when it faults.

**Done when:**

- Tests on both evaluators cover faults while waiting, inside a transaction, in fibers that others wait for, and at limits.
- The stress test makes many fibers fault and leaves no memory or descriptor behind.

## P81 Servers that survive faults

**Goal:** a defect in the handler of one request does not end the server.

**Scope:**

- `http/serve` answers 500, reports the fault, in the standard error or to the function in `:report`, and goes on. The same holds for conversations over WebSocket, which close with the code 1011.
- *Istle Web Framework*, which said that a fault ends the whole server, with a middleware that answers with a page after one.

**Done when:**

- A server under load, with handlers that fault, answers the other requests and keeps its memory level.

## P82 Profiler

**Goal:** a program shows where its time goes, by function and by line.

**Scope:**

- `istle profile`, a command that runs a program and writes a report, for people and, with `--output`, in the format of pprof, which existing viewers read.
- What each function allocates.
- Servers: the report comes after a signal too.
- Left out: recording each call and switch of fibers (*Tracing* in *Istle Ideas*).

**Done when:**

- The report finds the known slow part of the programs of `make bench`.
- A program that is not being profiled executes at most 1% more instructions.

## P83 Statistics of memory

**Goal:** a program that runs for long can show what it keeps.

**Scope:**

- Living objects by type, and what the pools hold (ADR-034), as a table that a program reads and in the report of P82: `memory/statistics`, in the new `memory` library.
- What the cells made by each line keep, which tells the one that grows: `memory/cells`.
- Left out: bytes by type, what channels hold, and the library in isolated code.

**Done when:**

- A test finds a cell that keeps growing from the statistics alone.
- A program that does not ask for them executes at most 1% more instructions.

## P84 Debugger

**Goal:** stopping a program and looking inside it, in the terminal.

**Scope:**

- `istle debug`, a command that stops a program at a line, at a fault or with Ctrl-C while it runs or waits.
- Going on one step at a time, and showing the calls, the local names and the fibers.
- Names on the stack (ADR-078) stay visible, but for the values that nothing else will use.
- The functions of `include/istle.h` that P85 will use too.
- Left out: evaluating code at a stop, changing values, stops with a condition, debugging `istle test` and reaching a process that already runs (*Istle Ideas*).

**Done when:**

- Tests drive a session over programs with several fibers, tail calls and macros.
- A program that is not being debugged executes at most 1% more instructions.

## P85 Debugger in editors

**Goal:** the debugger of P84 from an editor, through the Debug Adapter Protocol.

**Scope:**

- An adapter written in Istle, as the language server is, and the extension of VS Code using it.
- `istle debug --connect`, which the adapter starts in a process of its own: in a terminal of the editor, or with its output in the editor.
- Values that open one level at a time, and faults that can pass without stopping.
- *Istle Debug Adapter* says how to set it up.
- Left out: what P84 left out, and trying it in other editors.

**Done when:**

- `make editors-test` stops at a line, reads a name and goes on.

## P86 Projects and names of packages

**Goal:** a project says what it is and what it uses, and modules of a package have names that do not depend on where it is.

**Scope:**

- A project file, `project.ist`, read as data and never evaluated.
- `use` for modules of a package, without a path to its directory: `(use (package web-framework "html") html-of)`.
- A way for a module to find files that its package brings: `source-path`.
- `istle check`, `istle test`, `istle lint` and the language server understand projects. The commands take the whole project when they get no files.
- Packages from a local directory only; the network comes in P87.

**Done when:**

- The programs in `packages/` use each other as packages, without being copied.

## P87 Fetching packages

**Goal:** one command gets the packages of a project, always the same ones.

**Scope:**

- Packages from Git repositories, by tag, with those that they need in turn.
- A lock file with the exact commit and a digest of the content of each package.
- The rule that chooses a version when two packages ask for different ones, which answers the open question of ADR-027 on versions.
- Commands to add, update and remove a package, and to work without a network.
- Left out: a central registry, code in C and scripts of installation.

**Done when:**

- Two machines get the same content from the same lock file, and content that changed is refused.
- Hostile packages, with paths and links that leave their directory, have tests.

## P88 Versions and installing

**Goal:** people know what an update can break, and install Istle without knowing its source.

**Scope:**

- `istle --version`, a changelog, and the rules for what may change between versions and how a name is deprecated.
- `make install` and `make uninstall`.
- Built programs for the four systems of *Istle Tech Stack*, and what they need from the system.
- `istle doctor`, which says what is missing in the system and how to install it.
- The lowest version of Istle that a project needs, in its `project.ist`.

**Done when:**

- On a clean machine of each system, the built program runs the examples of the README.

## P89 Release 0.1

**Goal:** the first version that other people can depend on.

**Scope:**

- The tag, the notes and the built programs, with digests, published once the user approves.
- An installer (ADR-094), a script for `sh` that one command with `curl` in `README.md` runs: it gets the built program of the machine from the release, checks its SHA-256, installs it without `sudo`, and refuses a system that no built program serves, saying why. `README.md` also has the steps to do the same by hand.
- *Istle Services*, which takes a service from an empty directory to a machine that keeps it running.
- A CI for each package of ADR-087, with the published `istle`, on Linux x86_64 and macOS arm64, and `:istle "0.1.0"` in version 0.1.1 of each (ADR-093).
- A service of the project's own that runs on the release, to find what the tests do not: a URL shortener, `istle-url-shortener`, in a repository of its own, with the web framework and the event store. It runs on a Mac, with `launchd`.
- Two pull requests, since the packages need the published release: one prepares it, and the other has the new versions of the packages and ends the phase.

**Done when:**

- Someone who did not write Istle installs it and runs a service from the documents alone.
- The service of the project has been in use for seven days, and what it found is corrected or an issue.
- The installer is tested on the same clean systems as the built programs.

## P90 Workers

**Goal:** a program uses more than one core.

**Scope:**

- Starting a worker from a module, and exchanging messages with it as copies, waiting as with channels.
- What a fault, a limit or the end of a worker means to the others, following P80, and stopping a worker from outside.
- The parts that exist once in a process, such as the terminal and OpenSSL.
- Left out: shared memory, and workers on other machines (*Fibers across processes* in *Istle Ideas*).

**Done when:**

- Work of the processor alone on four workers takes at most a third of the time of one, on a machine with four equal cores or more.
- The tests pass with ThreadSanitizer, and a program without workers executes at most 1% more instructions.

## P91 Servers on many cores

**Goal:** an HTTP server spreads its connections over workers.

**Scope:**

- Workers that share a port, and stopping them without losing requests in progress.
- A load test with requests per second and latency, against the same service in Node.js and Java, in *Istle Benchmarks*.

**Done when:**

- Requests per second grow with the workers, and the comparison is published whatever it says.

## P92 Choosing native code

**Goal:** a decision, from measures, on how Istle code becomes code of the processor.

**Scope:**

- Programs of `make bench` in Node.js and Java, to know the distance.
- Prototypes of compiling while the program runs and of compiling ahead, through C, from the bytecode or the intermediate tree of ADR-034. Either could serve only the modules marked for it, while the rest stays with the machine.
- What each one costs in start, memory, size, dependencies, debugging and systems supported.

**Done when:**

- The ADR chooses one, or none, with its numbers, and P93 is rewritten or removed.

## P93 Native code

**Goal:** the choice of P92 in the runtime. Its scope is written when P92 ends.

**Done when:**

- Native code gives the same results, faults and limits as the two evaluators, which the fuzzer compares.
- `make bench` reaches the target of the ADR.

## P94 Packages in their own repositories

**Goal:** the repository of the language holds only what must change together with it, and its packages are used as those of anybody else (ADR-087). It can start as soon as P87 ends, before P88.

**Scope:**

- A repository for each of the event store, the web framework and the static site generator, with its document, its tests and its history.
- A command, separate from `make test`, that fetches the packages at fixed commits and runs their tests with the `istle` just built, on both evaluators. CI runs it.
- The test that the colors of the static site generator know every name of the language, in that command.
- The site of `docs/` made with the package of the static site generator, in that command too.
- A fixed copy of the event store for `make bench`.
- The tests in `tests/lang/command-line/` that use a package go with it, or use something else.
- Creating the repositories, and what they are called, is decided with the user.

**Done when:**

- `packages/` is gone, and `make test` passes without a network.
- A program uses each package from its repository, as *Istle Event Store*, *Istle Web Framework* and *Istle Static Site Generator* say in their new places.
- A change of the language that breaks a package makes CI fail.
