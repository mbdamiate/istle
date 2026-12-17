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
