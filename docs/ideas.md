# Istle Ideas

Ideas for later that no phase holds yet. Each one says what it solves and, when it has one, which phase or ADR it depends on. The ideas have no status, priority or date: *Istle Roadmap* decides what comes next. An idea leaves this document in the same commit that drafts it as a phase in the Roadmap.

An idea that another document already describes is only pointed to here.

## Language

### Pattern matching

A `match` form that picks a branch by the shape of a value, such as a list, a vector or a table, and gives names to its parts. It could be a macro (ADR-009), and needs syntax for patterns, decided with words over punctuation.

### Contracts

Checks of the arguments and results of a function, written in Istle, that fault when broken. A lighter alternative to typing.

### Destructuring

Giving names to the parts of a vector or a table at once, in `let`, `function` and `loop`, instead of one `get` at a time. It needs syntax, decided with words over punctuation.

### Templates as patterns

Templates (ADR-009) that also recognise forms, so that a macro can take apart the code it is given as it builds code.

### Quasi-quote

A `quasi-quote` form, as a template (ADR-009) that keeps every name as it is, for data that looks like code and for people who know other Lisps. It waits for a use that `template` with `(unquote (quote name))` does not serve well.

### Optional hygienic macros

Macros that cannot capture names by accident, besides the unhygienic macros of ADR-009, for when automatic unique names are not enough.

### Records

Tables with a fixed set of fields and the name of a type, for data with a known shape.

### Documentation in code

Strings that document a definition, which the REPL and the language server show.

### Faults from Istle code

A form that ends the program with a message, for a function that receives a wrong argument. Today a module discards an error on purpose, and the message of the fault says `uncaught error` and points to the module first, as in the event store of ADR-040. Related to assertions and contracts.

### Assertions

An `assert` form that faults with the form that was false, so that a program states what it expects.

### Lazy sequences

Sequences whose elements are computed when they are read, for large or endless data.

### Sets

A persistent set, besides vectors and tables (ADR-013).

### Persistent queues and deques

Adding and taking at both ends without copying, besides vectors, which only grow at the end (ADR-013).

### Transient collections

Building a vector or a table in a batch, changing it in place where no program can see it (ADR-004, ADR-005), like the transients of Clojure.

### Reading data only

Reading Istle values from text without evaluating them, for files of configuration that cannot run code.

### Functions over tables

`map`, `filter` and `reduce` over the pairs of a table, besides sequences.

### Sorting by a key

Sorting by a function that gives the key of each element, in a stable order.

### Grouping and counting

Grouping the elements of a sequence by a key, and counting how often each one appears.

### Code points and bytes as sequences

Walking the code points of a string and the bytes of a buffer as sequences (ADR-023).

### Zippers

Moving through a persistent tree and changing it at one place, as zippers do, for code and nested data.

### Equality and hashes of records

Comparing and hashing records by the fields that matter, instead of by all of them.

### Updating nested paths

Changing a value inside nested tables and vectors with one call, as `update-in` does in Clojure.

## Runtime and performance

### Parallelism across CPU cores

Running code on more than one core, beyond the cooperative fibers of a single thread (ADR-008). *Istle ADRs* lists it under *Open questions*.

### Fibers across processes

Channels (ADR-025) that reach fibers in other processes or on other machines, in the spirit of Erlang, so that a program can spread its work. Related to parallelism across CPU cores.

### Compiling to C

Writing C from the bytecode or from the intermediate tree of ADR-034, for programs that need more speed than the machine gives. Only the modules marked for it could be compiled, while the rest of the program, the REPL, macros and `eval` stay with the machine, so that a compiler of C is needed only where speed matters.

### Cycle detector

Finding and freeing the rare cycles that reference counting never frees, such as those that plugins make. ADR-005 leaves it as an option, to decide with real measurements.

### Instructions that do more

Single instructions for sequences that come often, such as calling a function of the core with arguments held by local names, so that the machine chooses fewer instructions (ADR-033). *Istle Benchmarks* names it among the next targets.

### Inferring types

The compiler finding that a value is always an integer or a float, and then giving arithmetic on it without checking its type each time, and without boxing the number. It would help the machine (ADR-033) and *Compiling to C* alike, and loops of arithmetic most.

### Caches at calls

Remembering the function that each place of a call found, so that the next call checks less.

### Faster dispatch

Choosing the next instruction with computed goto where the compiler offers it, as Lua and CPython do, with plain C11 as the fallback.

### Short strings in the value

Keeping small strings inside the value itself, without allocating.

### Hashes kept by strings

Keeping the hash of a string as a key, so that tables do not compute it again (ADR-021).

### Tail calls from plugins

Letting a function in C go on in a function in Istle without growing the stack (ADR-012).

### Many fibers on one descriptor

A fiber that waits for a descriptor walks through all the others that wait for it, so a thousand fibers that call `persist-file` on one file take a million steps. The event store of ADR-040 avoids it with a single fiber that reaches the disk.

### Priorities of fibers

Fibers that run before others in the queue of the ready ones (ADR-008).

### Names of fibers

Names given to fibers, shown in faults and in tracing.

### Cleaning up when cancelled

Code that runs when a fiber ends or is cancelled, to close what it holds. It builds on cancelling fibers (ADR-035).

### Better messages of faults

Suggesting the right name when a name is not defined, and similar help in other faults.

### Statistics of memory

A function that shows the objects alive by type, and what the pools hold (ADR-034), to find what a program keeps.

### Snapshots

Saving the state of a context and resuming it later, so that a program with a large prelude starts at once.

### Reloading while running

Replacing a module while the program runs, for the editor and for servers that should not stop. It depends on modules (ADR-027).

### Escape analysis

Frames and values that never leave a call kept on the stack of the fiber, without allocating them.

### Folding constants

Computing at compile time the calls of functions of the core whose arguments are all constants, which P28 left out (ADR-034).

### A linear intermediate representation

Instructions in a flat list, after the intermediate tree of ADR-034, so that optimizations across a whole function become possible. P28 left it out.

### Pools for plugins

Allocations of plugins that come from the pools of the context too (ADR-034), as the values that the JSON plugin makes, which P28 left out. *Istle Benchmarks* shows them as most of the time of `json.ist`.

### Giving back the pools

Returning to the system the memory of pools that stay unused after a peak (ADR-034).

### Measuring the plugin API

How long each call through the API of plugins takes (ADR-010), to know which paths to make faster.

## Embedding

### Bindings for other languages

Using Istle from Python, Go or Rust, over the API of `include/istle.h` (ADR-010), as Lua is embedded.

### WebAssembly

Compiling the core to WebAssembly, so that Istle runs in a browser, with plugins for what the browser offers.

### A single executable

Putting a program, its modules and its plugins into one file that runs by itself.

### Limits of resources

A limit of memory, of instructions and of time for each context, so that an embedder can run code it does not trust.

### Sandbox of capabilities

A context that only has the plugins it is given, such as one without files or networking, so that code can only do what it was allowed to.

### Hooks for embedders

Letting the program that embeds Istle know of each fault, allocation or switch between fibers, through the API of `include/istle.h` (ADR-010).

### A limit of nesting chosen by the embedder

Letting the program that embeds Istle choose the limit of 100,000 nested calls (ADR-033).

## Plugins

### Libraries for plugins

The core depends on nothing but the C standard library (ADR-001), but a plugin may use a library that does a job better than code of its own, as TLS uses OpenSSL (ADR-029). A library fits when it takes the core allocator, never blocks the event loop or runs on a thread of its own that wakes a fiber through a pipe (ADR-007), reports failures without `longjmp` (ADR-006), is small, and comes from the package managers of Linux and macOS. Each one would need an ADR and a line in *Istle Tech Stack*. The ideas below name the libraries that fit. Others that would not fit: libuv, whose loop and streams repeat those of Istle (ADR-008); interpreters of other languages, too large to embed; and libcurl, whose loop is hard to join to that of Istle, unless a client of HTTP needs more than *More from HTTP* gives.

### Faster JSON

Reading and writing JSON with yyjson, which takes an allocator of its own, instead of the parser of ADR-026. Most of the time of `json.ist` is the values that the plugin makes, so it would help most together with pools for plugins.

### SQLite

A `sqlite` plugin that opens databases and runs statements from fibers, without blocking the event loop (ADR-007). A database would be a resource (ADR-015), with `database-open`, `query`, which gives a vector of tables, and `execute`, which gives the count of rows changed. Parameters would be bound to values, never joined into the text. Each connection would run its statements on a thread of its own, waking the fiber through a pipe, as name lookups do in the `networking` plugin. Failures of SQLite would be errors (ADR-006), and SQLite would allocate through the core allocator. It adds a dependency on the SQLite of the system, which an ADR and *Istle Tech Stack* would record, as with OpenSSL (ADR-029).

### Regular expressions

Matching, searching and replacing text with patterns, as a plugin, with positions in bytes as ADR-023 has them. PCRE2 fits: it takes an allocator and limits of matching, and knows UTF-8.

### Compression

Compressing and decompressing, such as gzip and zstd, as streams over streams, the way TLS is (ADR-029). zlib and zstd both take an allocator and work in pieces.

### Cryptography

Hashes, message authentication, signatures and encryption, as a plugin. It could use OpenSSL, which TLS already depends on (ADR-029), or libsodium, whose interface is much simpler, for hashing passwords and signatures. Servers that keep secrets need authenticated encryption (AEAD), HMAC, hashing of passwords with Argon2 or scrypt, keys derived from a password or another key (HKDF), and comparisons that take the same time whatever the bytes; random keys and nonces come from the `randomness` plugin (ADR-021).

### WebSockets

Connections that stay open for messages in both directions, over the HTTP (ADR-028) and TLS (ADR-029) plugins.

### Terminal

Colors, keys and the whole screen of a terminal, as a plugin. The editor would draw with it.

### Time zones

Dates in the time zones of the system, beyond UTC with fixed offsets (ADR-031).

### Big numbers and decimals

Integers without a limit, beyond 64 bits, and exact decimals, for money.

### Full Unicode

Case, normalization and graphemes for all of Unicode, beyond the ASCII of ADR-031. utf8proc fits: it is small and does no I/O.

### CSV, TOML and YAML

Reading and writing CSV, TOML and YAML, as JSON is (ADR-026), for files of configuration. tomlc99 and libyaml would spare writing the parsers.

### More networking

DNS queries, UDP and Unix sockets, which the `networking` plugin does not have.

### Identifiers and fast hashes

UUIDs, and hashes that are fast but not for cryptography, such as xxHash, as a plugin. The checksum of ADR-038 finds damage in a record, but is no good as a hash.

### Arguments and the environment

Parsing the options and arguments of a command line, with help and defaults, besides reading the environment (ADR-030).

### Structured logging

Logging with levels, fields and destinations, written as text or as JSON (ADR-026).

### A scheduler

Running tasks at times written as cron writes them, over the clock plugin.

### Sending email

Sending email with SMTP, over the networking and TLS plugins (ADR-029).

### Watching files

Knowing when a file or a directory changes, with kqueue and inotify, as a stream that a fiber waits on (ADR-007).

### Archives

Reading and writing tar and zip files.

### Clients of databases

Clients of PostgreSQL or Redis, over the networking plugin.

### Windows and graphics

A window with simple drawing in 2D.

### Sound

Playing and making sound.

## Gaps left by earlier phases

### More arithmetic

Minimum, maximum, absolute value, powers and the like, which P16 left out.

### More from channels and cells

Updating a cell with a function, which P17 left out (ADR-025), and waiting to send to several channels, or for fibers and streams along with channels, which P33 left out (ADR-039).

### More from modules

A search path, names with a prefix or another name, exporting again a name brought in, bringing in every name, and reloading a module in the REPL, which P19 left out (ADR-027).

### More from files

Permissions, owners, the times of a file other than its last change, locks that several programs share and waiting for a lock, which P10, P22 and P30 left out.

### More from binary data

Fields of less than a byte, optional fields, variants chosen by another field, integers of variable length, alignment, a format prepared once for many calls, and the CRC-32 of gzip and PNG, which P31 left out (ADR-038).

### Files mapped in memory

Reading a large file through `mmap`, as a buffer that the system fills when it is read, for logs and indexes that are read far more than written. A file that changes under the mapping must not break values that programs hold (ADR-004).

### More from processes

Changing the environment of the process, creating parent directories, deleting whole trees, links, sending signals and a terminal for a child, which P22 left out (ADR-030).

### More from HTTP

Bodies as streams and chunked bodies, following redirects, a pool of client connections, `Upgrade`, multipart bodies, ranges, proxies, and decoding paths and queries, which P20 left out (ADR-028).

### More from TLS

Certificates of clients, ALPN, resuming sessions, several certificates chosen by name in a server, and reloading a certificate, which P21 left out (ADR-029).

### More from JSON

Indented output, reading a document from a stream in pieces, and keys as keywords, which P18 left out (ADR-026).

### More from text and dates

Trimming and replacing text, which P15 left out, and the format of dates of HTTP and email and durations, which P23 left out.

### Checking plugins

Finding a plugin that keeps a value beyond its call without pinning it (ADR-010).

## Tools

### Language server

A server of the Language Server Protocol for `.ist` files, so that editors can show faults as code is written, go to where a name is defined, complete names and format code. It could reuse the reader, macro expansion and the resolution of local names (ADR-032), and the tooling of P24.

### Modes for editors

Highlighting and indentation for VS Code, Vim and Emacs, less than a language server and before it.

### Debugger

Stopping a program at a line or when a fault happens, going on one step at a time, and looking at the names of each frame and at each fiber. The machine already keeps the instruction in progress of each call and its position (ADR-033).

### Profiler

Showing where a program spends its time and what it allocates, by function and by line, the way *Istle Benchmarks* looks at the runtime, for programs of users.

### Tracing

Recording calls and switches between fibers, to see what a concurrent program did.

### Tests in the language

A way to write tests in Istle, such as a `test` form or a module of tests, with a command that runs the tests of a project and reports what failed. Examples in documents already run in `make test`.

### Property tests

Generating random inputs for functions in Istle and shrinking the ones that fail, as QuickCheck does, with what the fuzzer already has.

### Coverage of programs

Showing which lines of a `.ist` program its tests reach, as `make coverage` does for the core.

### A formatter

`istle format`, which formats `.ist` files.

### A linter

Warnings for names that are never used, a `try` that does nothing and other suspicious forms.

### A documentation generator

Pages made from the documentation in code.

### Package manager

Fetching modules and plugins by name and version, and keeping the versions that a project uses. It depends on the open question of versions of interfaces between plugins and modules (*Istle ADRs*), and on modules (ADR-027).

### A better REPL

History, editing of lines, completing names and showing the documentation of a name. linenoise, small enough to copy into the project, would give the first two.

### A remote REPL

Connecting to a program that runs and evaluating code in it, as nREPL does.

### A library in Istle

Utilities written in Istle itself and loaded as modules (ADR-027).

### A bytecode viewer

Showing the intermediate tree and the bytecode of a function (ADR-033, ADR-034), to study and debug them.

### A macro explorer

Showing how a form expands, one step at a time (ADR-009).

### Templates of projects

`istle new`, which makes a project with modules and tests.

### Dependencies between modules

A graph of which modules use which (ADR-027).

## Quality, benchmarks and security

### Benchmarks in CI

Running `make bench` in CI and warning when a program gets slower.

### Programs of the Benchmarks Game

Versions in Istle of the programs of the Computer Language Benchmarks Game, written from their descriptions, so that `make bench` can compare Istle with many languages. They reach what `tests/bench/` does not: binary-trees allocates and frees many objects (ADR-034), n-body, spectral-norm and mandelbrot are arithmetic of floats, fannkuch-redux changes vectors (ADR-013), and fasta, k-nucleotide and reverse-complement read and write large text. pidigits depends on big numbers, and regex-redux on regular expressions. As with Lua and Janet in *Istle Benchmarks*, the versions in Istle build new values where others change them in place, which the results would say.

### A corpus for the fuzzer

Keeping the inputs that found bugs, for the reader and the plugins, and running them in CI every time.

### Long runs for leaks

A server that runs for hours while its memory is measured, to find what grows.

### Sanitizers on both systems

Running the sanitizers in CI on Linux and macOS, and ThreadSanitizer for the threads of plugins.

### Both evaluators in a program

A mode of `istle` that runs a program on the machine and on the tree walker and stops at the first difference, so that users can report bugs (ADR-033).

### Limits of size in parsers

The reader, JSON and HTTP refusing documents that are too large with an error, not a fault (ADR-006).

### Watching dependencies

Following the advisories of security of OpenSSL and of any later dependency.

### A security policy

A `SECURITY.md` that says how to report a vulnerability.

### Tests of the ABI

Checking that a plugin built against an earlier version of the ABI still works (ADR-010).

### Load tests of HTTP

Measuring requests per second and latency under many connections (ADR-028).

## Projects in Istle

### An editor extended in Istle

A text editor in the spirit of Emacs, whose commands, keys and modes are written in Istle and can be changed while it runs. A small core in C would draw text and read keys, as a plugin, and everything else would be code in Istle, with fibers for work that waits. It would show how Istle embeds in a program, and could use the language server above.

### A web framework

Routes, middleware and templates of HTML over the HTTP plugin (ADR-028), which would show how fibers hold up under load.

### A static site generator

Turning Markdown into HTML, which could publish the documents of Istle.

### A shell

An interactive shell in Istle, with pipes and jobs, over the plugin of processes (ADR-030).

### A build tool

A tool like Make written in Istle, whose rules are data and whose dependencies are computed.

### A chat client and bots

Clients and bots for IRC or Matrix, with a fiber for each connection.

### A key-value server

A server in the spirit of Redis, with fibers and channels, to measure Istle on a real load.

### More from the event store

What P34 left out of the event store (ADR-040): several segments, so that old events can be deleted or moved away, an index on disk, so that a large store opens at once, projections and snapshots that the store manages, reading a store that another program has open, following only some histories, events with UUIDs, compression, and a tool that looks at a damaged log and mends it. A server over the *Istle Event Store* would let other programs use it. Later, followers would copy the log of a leader, and Raft would choose the leader and confirm each write on most nodes. It could use *Files mapped in memory*, *Compression*, *Identifiers and fast hashes* and *Fibers across processes*.

### A queue of jobs

Workers in fibers that take jobs from a queue, with retries and deadlines.

### Small interpreters

Interpreters of Brainfuck, Forth or a small Lisp written in Istle, as examples of a language over a language.

### Parts of Istle in Istle

The reader or the expansion of macros written in Istle, to test how much the language can say.

### Games in the terminal

Games such as Snake and falling blocks, over the plugin of the terminal.

### A log processor

Reading, filtering and adding up large logs as streams, like `awk` in Istle.

### A notebook

A REPL in a web page, with cells whose results are kept.

### A server of MCP

A server of the Model Context Protocol whose tools are written in Istle, over the HTTP plugin.

### A reverse proxy

A proxy of HTTP that balances requests between servers, with a fiber for each connection.

### A system monitor

The processor, the memory and the processes of the system, shown in the terminal.

### A reader of feeds

Fetching RSS and Atom feeds now and then, and joining them.

### A static file server

Serving the files of a directory over HTTP, as `python -m http.server` does.

### A URL shortener

A small web service that keeps its links in a file.

### A small Git reader

Reading the history and the files of a Git repository without running `git`.

### A personal wiki

Pages in Markdown, served and edited on the web.

### A calculator with units

A REPL of calculations that converts between units.

### A caching DNS server

A server that answers DNS queries and keeps the answers. It depends on more networking.

### A diff tool

Comparing two files line by line.

### QR codes

Making a QR code as SVG from text.

### Reading PDF files

Taking the text out of simple PDF files, to test reading binary formats.

### An emulator

An emulator of CHIP-8 in the terminal.

### A collection of examples

Small programs, such as an echo server and a crawler, which `make test` runs.

### A generator of test data

Making realistic data to fill databases and tests.

### Migrations of databases

Applying changes to a database in order, over SQLite.

### A vault

A server of secrets in the spirit of HashiCorp Vault, over the HTTP plugin (ADR-028), with a fiber for each connection. Secrets would be encrypted at rest under a master key, which an operator gives to unseal the vault after it starts, and which sealing forgets again. Each secret would keep its versions, could have a time to live after which it is gone, and every read and write would go to an audit log that only grows. It depends on *Cryptography*, builds on the durable files of ADR-037, and could keep its log in *Istle Event Store*.

### A manager of scopes and credentials

A server that gives tokens to programs, as the client credentials of OAuth 2 do: each client has an identifier and a secret, kept as a hash of a password, and asks for a token with the scopes it needs, which the server grants only within those the client was allowed. Tokens would be signed, would expire, and could be renewed, checked and revoked; other servers would ask it whether a token holds a scope. It would serve programs only, without users who log in or pages to show. It depends on *Cryptography* and on the HTTP plugin (ADR-028), and could keep the secrets of clients in *A vault*.

## Documentation and community

### A guide to embedding

A guide to the C API and to embedding Istle in a program, which P25 left out.

### A guide for each plugin

A guide with examples for each plugin, such as files, time, networking, HTTP, TLS, JSON, dates and binary data. *Istle Tutorial* teaches only the core, with a few functions on sequences and text, and the guides would take over from there. The one on files would also teach buffers and streams.

### Cookbook

Short examples for common tasks, besides *Istle Tutorial* and *Istle Reference*.

### Istle for people from other languages

Pages for people who know Clojure, Janet or Lua, which say what is the same and what differs.

### Notes on the design

A text that explains why Istle is as it is, from the ADRs, for people new to the project.

### Playground on the web

A page where people try Istle without installing it. It depends on WebAssembly.

### A site for Istle

A site with the documents, the playground and examples.

### Versioned releases

Tags, notes of each release and built programs for each system.

### Lessons

Videos or written lessons that build something in Istle from the start, step by step.
