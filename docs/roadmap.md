# Istle Roadmap

`make test` passing is a done criterion of every phase, on top of the ones listed here. P02 onwards is a sketch, refined when each phase starts.

## Phases

| Phase | Depends on | Status |
| --- | --- | --- |
| P00 Project bootstrap | – | **Done (2026-12-14)** |
| P01 Hello world | P00 | **Done (2026-12-14)** |
| P02 REPL and basic data | P01 | Next |
| P03 Tables | P02 | Planned |
| P04 Errors as values | P03, an ADR on error syntax | Planned |
| P05 Streams | P04, an ADR on the plugin API and ABI | Planned |
| P06 Macros | P02, ADR-009 accepted | Planned |
| P07 Fibers and event loop | P05, an ADR on the execution model | Planned |

**First milestone:** P01, a program that prints `hello, world`.

## P00 Project bootstrap

**Goal:** the project's documents and build scaffolding, with no runtime code.

**Done when:** `make`, `make test` and `make format-check` pass in CI on Linux and macOS.

## P01 Hello world

**Goal:** a reader, a tree-walking interpreter and a stdout plugin.

**Scope:**

- Types: nil, boolean, 64-bit integer, string, symbol, list and function.
- The special forms and functions marked P01 in *Istle Naming Guide*.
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
- A runtime error ends the program, with the message written to stderr by `cli/`, until P04. The C API already reports it as a returned status.
- ABI 0 leaves out the parts of ADR-010 that nothing uses yet: pinning, plugin types, the stream table, the core allocator for plugins and access to lists. Each one arrives with the phase that first needs it, at the latest with ABI 1 in P05.

## P02 REPL and basic data

**Goal:** an interactive REPL, plus floats, keywords and vectors.

**Done when:** `istle` with no file starts a REPL that survives errors, and the sequence functions accept lists and vectors alike.

## P03 Tables

**Goal:** tables, persistent structures for vectors and tables, and in-place reuse.

**Done when:** no update changes the original value, and C tests show that a value with a single reference is reused.

## P04 Errors as values

**Goal:** results and the propagation operator.

**Needs first:** an ADR on the syntax of the error result and the propagation operator (an open question in *Istle ADRs*).

**Done when:** a program can inspect and propagate an error, and plugins report failures in the same format.

## P05 Streams

**Goal:** buffers and the stream interface, with stdin, stdout and stderr as streams.

**Needs first:** an ADR on the C plugin API, which fixes ABI 1.

**Done when:** tests run against simulated streams, "not ready" reaches the caller, and `print` writes through a stream.

## P06 Macros

**Goal:** macros and templates with automatic unique names.

**Needs first:** ADR-009 accepted.

**Done when:** a macro's internal names do not collide with the caller's, as shown by a test.

## P07 Fibers and event loop

**Goal:** cooperative fibers and event loop plugins on kqueue and epoll.

**Needs first:** an ADR on the execution model. An interpreter that recurses on the C stack cannot pause a fiber, so the open question "direct interpreter or bytecode" must be settled here.

**Done when:** two fibers alternate I/O without blocking each other, on Linux and macOS.
