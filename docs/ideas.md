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
