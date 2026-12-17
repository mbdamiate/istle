# Istle Ideas

Ideas for later that no phase holds yet. Each one says what it solves and, when it has one, which phase or ADR it depends on. The ideas have no status, priority or date: *Istle Roadmap* decides what comes next. An idea leaves this document in the same commit that drafts it as a phase in the Roadmap.

An idea that another document already describes is only pointed to here.

## Parallelism across CPU cores

Running code on more than one core, beyond the cooperative fibers of a single thread (ADR-008). *Istle ADRs* lists it under *Open questions*.

## SQLite

A `sqlite` plugin that opens databases and runs statements from fibers, without blocking the event loop (ADR-007). A database would be a resource (ADR-015), with `database-open`, `query`, which gives a vector of tables, and `execute`, which gives the count of rows changed. Parameters would be bound to values, never joined into the text. Each connection would run its statements on a thread of its own, waking the fiber through a pipe, as name lookups do in the `networking` plugin. Failures of SQLite would be errors (ADR-006), and SQLite would allocate through the core allocator. It adds a dependency on the SQLite of the system, which an ADR and *Istle Tech Stack* would record, as with OpenSSL (ADR-029).

## Language server

A server of the Language Server Protocol for `.ist` files, so that editors can show faults as code is written, go to where a name is defined, complete names and format code. It could reuse the reader, macro expansion and the resolution of local names (ADR-032), and the tooling of P24.

## An editor extended in Istle

A text editor in the spirit of Emacs, whose commands, keys and modes are written in Istle and can be changed while it runs. A small core in C would draw text and read keys, as a plugin, and everything else would be code in Istle, with fibers for work that waits. It would show how Istle embeds in a program, and could use the language server above.

## Debugger

Stopping a program at a line or when a fault happens, going on one step at a time, and looking at the names of each frame and at each fiber. The machine already keeps the instruction in progress of each call and its position (ADR-033).

## Profiler

Showing where a program spends its time and what it allocates, by function and by line, the way *Istle Benchmarks* looks at the runtime, for programs of users.

## Tests in the language

A way to write tests in Istle, such as a `test` form or a module of tests, with a command that runs the tests of a project and reports what failed. Examples in documents already run in `make test`.

## Package manager

Fetching modules and plugins by name and version, and keeping the versions that a project uses. It depends on the open question of versions of interfaces between plugins and modules (*Istle ADRs*), and on modules (ADR-027).

## Fibers across processes

Channels (ADR-025) that reach fibers in other processes or on other machines, in the spirit of Erlang, so that a program can spread its work. Related to parallelism across CPU cores.

## Regular expressions

Matching, searching and replacing text with patterns, as a plugin, with positions in bytes as ADR-023 has them.

## Compression

Compressing and decompressing, such as gzip and zstd, as streams over streams, the way TLS is (ADR-029).

## Cryptography

Hashes, message authentication, signatures and encryption, as a plugin. It could use OpenSSL, which TLS already depends on (ADR-029).

## WebSockets

Connections that stay open for messages in both directions, over the HTTP (ADR-028) and TLS (ADR-029) plugins.

## Pattern matching

A `match` form that picks a branch by the shape of a value, such as a list, a vector or a table, and gives names to its parts. It could be a macro (ADR-009), and needs syntax for patterns, decided with words over punctuation.

## Contracts

Checks of the arguments and results of a function, written in Istle, that fault when broken. A lighter alternative to typing.

## Compiling to C

Writing C from the bytecode or from the intermediate tree of ADR-034, for programs that need more speed than the machine gives.

## Cycle detector

Finding and freeing the rare cycles that reference counting never frees, such as those that plugins make. ADR-005 leaves it as an option, to decide with real measurements.

## Limits of resources

A limit of memory, of instructions and of time for each context, so that an embedder can run code it does not trust.

## Sandbox of capabilities

A context that only has the plugins it is given, such as one without files or networking, so that code can only do what it was allowed to.

## Reloading while running

Replacing a module while the program runs, for the editor and for servers that should not stop. It depends on modules (ADR-027).

## Bindings for other languages

Using Istle from Python, Go or Rust, over the API of `include/istle.h` (ADR-010), as Lua is embedded.

## WebAssembly

Compiling the core to WebAssembly, so that Istle runs in a browser, with plugins for what the browser offers.

## A single executable

Putting a program, its modules and its plugins into one file that runs by itself.

## Snapshots

Saving the state of a context and resuming it later, so that a program with a large prelude starts at once.

## Terminal

Colors, keys and the whole screen of a terminal, as a plugin. The editor would draw with it.

## Time zones

Dates in the time zones of the system, beyond UTC with fixed offsets (ADR-031).

## Big numbers and decimals

Integers without a limit, beyond 64 bits, and exact decimals, for money.

## Full Unicode

Case, normalization and graphemes for all of Unicode, beyond the ASCII of ADR-031.

## CSV and TOML

Reading and writing CSV and TOML, as JSON is (ADR-026).

## More networking

DNS queries, UDP and Unix sockets, which the `networking` plugin does not have.

## Records

Tables with a fixed set of fields and the name of a type, for data with a known shape.

## Documentation in code

Strings that document a definition, which the REPL and the language server show.

## Optional hygienic macros

Macros that cannot capture names by accident, besides the unhygienic macros of ADR-009, for when automatic unique names are not enough.

## Lazy sequences

Sequences whose elements are computed when they are read, for large or endless data.

## Playground on the web

A page where people try Istle without installing it. It depends on WebAssembly.

## Cookbook

Short examples for common tasks, besides *Istle Tutorial* and *Istle Reference*.

## Parts of buffers

Taking part of a buffer, which P05 left out until something needed it.

## Lists and vectors from plugins

Reading lists and vectors through the API of plugins, which P05 left out. It changes the ABI (ADR-010).

## More arithmetic

Minimum, maximum, absolute value, powers and the like, which P16 left out.

## More from channels and cells

Waiting for several channels at once, a limit of time for `send` and `receive`, and updating a cell with a function, which P17 left out (ADR-025).

## More from modules

A search path, names with a prefix or another name, exporting again a name brought in, bringing in every name, and reloading a module in the REPL, which P19 left out (ADR-027).

## Taking out the oracle

Removing the tree walker once the machine no longer needs it as a reference, so that each special form exists once (ADR-033).

## More from files

Directories, renaming, permissions, metadata and moving the position in a file, which P10 left out.

## More from processes

Changing the environment of the process, creating parent directories, deleting whole trees, links, sending signals and a terminal for a child, which P22 left out (ADR-030).

## More from HTTP

Bodies as streams and chunked bodies, following redirects, a pool of client connections, `Upgrade`, multipart bodies, ranges, proxies, and decoding paths and queries, which P20 left out (ADR-028).

## More from TLS

Certificates of clients, ALPN, resuming sessions, several certificates chosen by name in a server, and reloading a certificate, which P21 left out (ADR-029).

## More from JSON

Indented output, reading a document from a stream in pieces, and keys as keywords, which P18 left out (ADR-026).

## More from text and dates

Trimming and replacing text, which P15 left out, and the format of dates of HTTP and email and durations, which P23 left out.

## Repeating timers

Timers that fire again and again, which P11 left out.

## A guide to embedding

A guide to the C API and to embedding Istle in a program, which P25 left out.

## Networking in the tutorial

Chapters of *Istle Tutorial* on networking, HTTP and TLS, which P25 left out.

## Checking plugins

Finding a plugin that keeps a value beyond its call without pinning it (ADR-010).
