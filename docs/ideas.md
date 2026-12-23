# Istle Ideas

Ideas for later that no phase holds yet. Each one says what it solves and, when it has one, which phase or ADR it depends on. The ideas have no status, priority or date: *Istle Roadmap* decides what comes next. An idea leaves this document in the same commit that drafts it as a phase in the Roadmap.

An idea that another document already describes is only pointed to here.

## Language

### More from pattern matching

Names and patterns inside `or`, symbols as fixed values, a warning about shapes that a `match` leaves out, and finding the pattern without trying each one in order, which P39 left out (ADR-045).

### Patterns by type in the code that exists

Reviewing the prelude, the plugins written in Istle, `projects/` and the examples in the documents, to use the patterns by type of `match` where they make the code clearer than `type-of` with `if` or `where`. It depends on P72 (ADR-075).

### Contracts

Checks of the arguments of a function, written in Istle, that fault when broken. A lighter alternative to typing. A prototype of a macro, `(expects after natural? limit :integer)`, worked without changes to the core, but `assert` already does almost all of it. The macro only adds a message that names what was expected and, in modules, a fault that points to the caller. It waits for code where those two matter. Results are left to `assert`, which already points to the function itself.

### Templates as patterns

Templates (ADR-009) that also recognise forms, so that a macro can take apart the code it is given as it builds code.

### Quasi-quote

A `quasi-quote` form, as a template (ADR-009) that keeps every name as it is, for data that looks like code and for people who know other Lisps. It waits for a use that `template` with `(unquote (quote name))` does not serve well.

### Optional hygienic macros

Macros that cannot capture names by accident, besides the unhygienic macros of ADR-009, for when automatic unique names are not enough.

### Records

Tables with a fixed set of fields and the name of a type, for data with a known shape.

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

### Code points and bytes as sequences

Walking the code points of a string and the bytes of a buffer as sequences (ADR-023).

### Zippers

Moving through a persistent tree and changing it at one place, as zippers do, for code and nested data.

### Equality and hashes of records

Comparing and hashing records by the fields that matter, instead of by all of them.

### More from totals

An average, results by key for the pairs of a table, and an aggregation that the event store runs by itself, which P41 left out.

## Runtime and performance

### Parallelism across CPU cores

Running code on more than one core, beyond the cooperative fibers of a single thread (ADR-008). *Istle ADRs* lists it under *Open questions*.

### Fibers across processes

Channels (ADR-025) that reach fibers in other processes or on other machines, in the spirit of Erlang, so that a program can spread its work. Related to parallelism across CPU cores.

### Compiling to C

Writing C from the bytecode or from the intermediate tree of ADR-034, for programs that need more speed than the machine gives. Only the modules marked for it could be compiled, while the rest of the program, the REPL, macros and `eval` stay with the machine, so that a compiler of C is needed only where speed matters.

### Cycle detector

Finding and freeing the rare cycles that reference counting never frees, such as those that plugins make. ADR-005 leaves it as an option, to decide with real measurements.

### Inferring types

The compiler finding that a value is always an integer or a float, and then giving arithmetic on it without checking its type each time, and without boxing the number. It would help the machine (ADR-033) and *Compiling to C* alike, and loops of arithmetic most.

### Caches at calls

Remembering the function that each place of a call found, so that the next call checks less.

### Direct calls to plugins

Calling a function of a plugin without reading the value of its global name each time, and checking the count of its arguments in `istle check`. Nothing can define a name of a plugin again since ADR-073, so its value can be found when the code is compiled. `make bench` would show whether it is worth it. Related to *Caches at calls*.

A first measure, after P75, in a loop of a million turns: `(text/position-of "abc" "b")` costs about 740 instructions, beyond those of the loop. Handles and their scopes (ADR-010) are among the largest parts, which finding the function sooner would not change. A call of `text/upper-case` costs the same through a global name of the program, `(define up text/upper-case)`.

### Faster dispatch

Choosing the next instruction with computed goto where the compiler offers it, as Lua and CPython do, with plain C11 as the fallback.

### Short strings in the value

Keeping small strings inside the value itself, without allocating.

### Hashes kept by strings

Keeping the hash of a string as a key, so that tables do not compute it again (ADR-021).

### Tail calls from plugins

Letting a function in C go on in a function in Istle without growing the stack (ADR-012).

### Many fibers on one descriptor

A fiber that waits for a descriptor walks through all the others that wait for it, so a thousand fibers that call `files/persist` on one file take a million steps. The event store of ADR-040 avoids it with a single fiber that reaches the disk.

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

Saving the state of a context and resuming it later, so that a program with a large prelude starts at once. P58 left it out (ADR-062): the plugins in Istle are now evaluated only when a program uses them, so a snapshot, or compiled code inside the executable, would help only the programs that do. Using `http` still takes 14 million instructions, on top of the 20 million of a start on macOS.

### Starting plugins only when they are used

Running the init function of a plugin only when a file declares that it uses it, which needs the `use` of plugins that ADR-027 left out. ADR-062 already puts off evaluating the sources in Istle, so what is left to save is registering the functions in C, probably little and not measured yet.

### Reloading while running

Replacing a module while the program runs, for the editor and for servers that should not stop. It depends on modules (ADR-027).

### Escape analysis

Values that never leave a call kept on the stack of the fiber, without allocating them. ADR-078 does it for the names of functions that make no other function. The others keep all their names in a frame, and could keep there only those that the inner function reads. They were about 4% of the calls measured in P75, or fewer.

### Folding constants

Computing at compile time the calls of functions of the core whose arguments are all constants, which P28 left out (ADR-034).

### A linear intermediate representation

Instructions in a flat list, after the intermediate tree of ADR-034, so that optimizations across a whole function become possible. P28 left it out.

### Giving back the pools

Returning to the system the memory of pools that stay unused after a peak (ADR-034), of which a context keeps up to 8 MB (ADR-070).

### Measuring the plugin API

How long each call through the API of plugins takes (ADR-010), to know which paths to make faster. After P66, handles and the calls that read a value are among the largest parts of JSON, and fewer of them would need functions that the API does not have, such as one that walks through a table without a handle for each pair (ADR-070).

## Embedding

### Bindings for other languages

Using Istle from Python, Go or Rust, over the API of `include/istle.h` (ADR-010), as Lua is embedded.

### WebAssembly

Compiling the core to WebAssembly, so that Istle runs in a browser, with plugins for what the browser offers.

### A single executable

Putting a program, its modules and its plugins into one file that runs by itself.

### More from isolated code

A limit of time for the code of `isolation/evaluate`, spending only the steps that it took, which needs a function in `include/istle.h` that says how many are left, and keeping a context for several calls, which P52 left out (ADR-056).

### Interrupting from outside

A function that another thread or a handler of signals can call to stop the evaluation of a context, which P51 left out: a limit of time needs an event loop and is set before (ADR-055).

### Finer permissions

Plugins that open only part of what they reach, such as the files of one directory or the connections to one host, for what choosing whole plugins (ADR-055) does not separate.

### Hooks for embedders

Letting the program that embeds Istle know of each fault, allocation or switch between fibers, through the API of `include/istle.h` (ADR-010).

## Plugins

### Libraries for plugins

The core depends on nothing but the C standard library (ADR-001), but a plugin may use a library that does a job better than code of its own, as TLS uses OpenSSL (ADR-029). A library fits when it takes the core allocator, never blocks the event loop or runs on a thread of its own that wakes a fiber through a pipe (ADR-007), reports failures without `longjmp` (ADR-006), is small, and comes from the package managers of Linux and macOS. Each one would need an ADR and a line in *Istle Tech Stack*. The ideas below name the libraries that fit. Others that would not fit: libuv, whose loop and streams repeat those of Istle (ADR-008); interpreters of other languages, too large to embed; and libcurl, whose loop is hard to join to that of Istle, unless a client of HTTP needs more than *More from HTTP* gives.

### More from SQLite

Reading rows one at a time, for results that do not fit in memory, statements prepared once for many calls, functions of Istle that SQL can call, copying a database while it is in use, transactions inside transactions, and a fault when a program uses the database inside the action of its own transaction, instead of waiting forever, which P56 left out (ADR-060).

### More from compression

Pushing out what a `compression/writer` still keeps, for logs and long connections, dictionaries of zstd for many small messages, deflate without gzip, as other formats have inside, the levels of zstd from 20 on, reading compressed what a stream gives, and compressing in threads, which P60 left out (ADR-064).

### More from cryptography

Signatures, such as Ed25519, exchanging keys, encrypting a stream in pieces, digests computed in pieces, messages encrypted by other programs whose nonce is kept elsewhere, hashes of passwords with Argon2, once every system has OpenSSL 3.2, a cost of `cryptography/hash-password` that programs choose, and the old MD5 and SHA-1 that some protocols still ask for, which P53 left out (ADR-057).

### More from WebSockets

Compressed messages (`permessage-deflate`), sending and receiving a message as a stream, in pieces, and refusing text that is not UTF-8 before the message ends, which P61 left out (ADR-065).

### More from the terminal

The mouse, a pasted text as a single key, taking `/dev/tty` when the input or the output is something else, the width of emoji made of several characters, the kinds of cursor, and writing on a part of the screen without taking all of it, which P64 left out (ADR-068).

### Time zones

Dates in the time zones of the system, beyond UTC with fixed offsets (ADR-031).

### Big numbers and decimals

Integers without a limit, beyond 64 bits, and exact decimals, for money.

### Full Unicode

Case, normalization and graphemes for all of Unicode, beyond the ASCII of ADR-031. utf8proc fits: it is small and does no I/O.

### CSV, TOML and YAML

Reading and writing CSV, TOML and YAML, as JSON is (ADR-026), for files of configuration. tomlc99 and libyaml would spare writing the parsers.

### More networking

What P68 left out (ADR-072): broadcast and multicast, datagrams over Unix sockets, names of Unix sockets without a file, on Linux, handing descriptors to other processes, and `http/request` and `websockets/open` over a Unix socket. Asking DNS for other records than addresses, such as MX and TXT, can be a module in Istle over datagrams.

### Identifiers and fast hashes

UUIDs, and hashes that are fast but not for cryptography, such as xxHash, as a plugin. The checksum of ADR-038 finds damage in a record, but is no good as a hash.

### More from the command line

Commands inside commands, such as `git commit`, letters that join, as in `-xvf`, and suggesting the right name for an unknown option, which P57 left out (ADR-061).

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

Absolute value, powers and the like, which P16 left out.

### More from channels and cells

Updating a cell with a function, which P17 left out (ADR-025), and waiting to send to several channels, or for fibers and streams along with channels, which P33 left out (ADR-039).

### More from modules

A search path, names of modules with a prefix or another name, exporting again a name brought in, bringing in every name, and reloading a module in the REPL, which P19 left out (ADR-027). A way for a program or a module to know the directory of its own source would let it bring files along, such as the style of the static site generator, which has to be a string in a module (ADR-069).

### More from files

Permissions, owners, the times of a file other than its last change, locks that several programs share and waiting for a lock, which P10, P22 and P30 left out. Creating symbolic links and reading where they lead, copying trees, watching files and temporary files, which P77 left out (ADR-080).

### More from binary data

Fields of less than a byte, optional fields, variants chosen by another field, integers of variable length, alignment, a format prepared once for many calls, and the CRC-32 of gzip and PNG, which P31 left out (ADR-038).

### Files mapped in memory

Reading a large file through `mmap`, as a buffer that the system fills when it is read, for logs and indexes that are read far more than written. A file that changes under the mapping must not break values that programs hold (ADR-004).

### More from processes

Changing the environment of the process, sending signals and a terminal for a child, which P22 left out (ADR-030).

### More from HTTP

Saying the size of a body that is a stream, a client that reads the response while it still sends, ranges and proxies, which P20 and P54 left out (ADR-028, ADR-058). Sending a form with parts that are streams, compressing responses that are streams, which depends on pushing out what a `compression/writer` keeps (*More from compression*), and compressed requests, which P73 left out (ADR-076).

### More from TLS

Certificates of clients, ALPN, resuming sessions, several certificates chosen by name in a server, and reloading a certificate, which P21 left out (ADR-029).

### More from JSON

Indented output, reading a document from a stream in pieces, and keys as keywords, which P18 left out (ADR-026).

### More from text patterns

A pattern prepared once for many calls, ignoring case, the ends of words and of lines, repetitions that take as little as they can, splitting by a pattern, and reading the notation of regular expressions, which P55 left out (ADR-059).

### More from text and dates

The format of dates of HTTP and email and durations, which P23 left out (ADR-031).

### Checking plugins

Finding a plugin that keeps a value beyond its call without pinning it (ADR-010).

## Tools

### More from the language server

Formatting only a part of a document and changes sent in pieces, which P43, P44 and P48 left out (ADR-048, ADR-049, ADR-053). Renaming from the command line, outside an editor, and references of built-ins, which P63 left out (ADR-067). Also colors by meaning, as semantic tokens that tell a macro, a function, a parameter and a local name apart, which P50 left out.

### Colors in Zed

An extension for Zed with the grammar in `editors/tree-sitter/`, which P50 left out. Zed downloads the grammar from a published commit, and starting the language server takes code in Rust.

### Debugger

Stopping a program at a line or when a fault happens, going on one step at a time, and looking at the names of each frame and at each fiber. The machine already keeps the instruction in progress of each call and its position (ADR-033).

### Profiler

Showing where a program spends its time and what it allocates, by function and by line, the way *Istle Benchmarks* looks at the runtime, for programs of users.

### Tracing

Recording calls and switches between fibers, to see what a concurrent program did.

### More from tests

Running tests in parallel, which P59 left out (ADR-063): the tests of a project share files and ports, and what they print would mix.

### More from properties

What P67 left out (ADR-071): a generator of any nested data, a property that expects a fault, and testing sequences of operations against a simple model of a state, which a vector of operations as an input already does by hand.

### Coverage of programs

Showing which lines of a `.ist` program its tests reach, as `make coverage` does for the core. The 6,064 lines of Istle in `plugins/` and `projects/`, tests left out, have no measure of what their tests reach. It would probably need the compiler or the machine to tell which places ran, and a function in `include/istle.h` for the command to ask.

### More from the formatter

Breaking long lines, laying out the macros of a program that take a body as such, and formatting the examples in documents, which P48 left out (ADR-053).

### More from the linter

Warnings about parameters and names in patterns that are never used, names that hide one of the core or of a plugin, and functions that only call each other, which P49 left out (ADR-054).

### A documentation generator

Pages made from the documentation in code (ADR-050).

### Package manager

Fetching modules and plugins by name and version, and keeping the versions that a project uses. It depends on the open question of versions of interfaces between plugins and modules (*Istle ADRs*), and on modules (ADR-027).

### More from the REPL

Colors, editing an expression of many lines at once, completing local names and the paths of `use`, showing the parameters of a function while its call is typed, and searching the history with Ctrl-R, which P46 left out (ADR-051).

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

Versions in Istle of the programs of the Computer Language Benchmarks Game, written from their descriptions, so that `make bench` can compare Istle with many languages. They reach what `tests/bench/` does not: binary-trees allocates and frees many objects (ADR-034), n-body, spectral-norm and mandelbrot are arithmetic of floats, fannkuch-redux changes vectors (ADR-013), and fasta, k-nucleotide and reverse-complement read and write large text. pidigits depends on big numbers, and regex-redux can use the patterns of ADR-059. As with Lua and Janet in *Istle Benchmarks*, the versions in Istle build new values where others change them in place, which the results would say.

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

A text editor in the spirit of Emacs, whose commands, keys and modes are written in Istle and can be changed while it runs. A small core in C would draw text and read keys, as a plugin, and everything else would be code in Istle, with fibers for work that waits. It would show how Istle embeds in a program, and could use the language server (ADR-048).

### More from the web framework

What P69 left out (ADR-081):

- Serving static files, over what P77 brings for symbolic links, so that a path never leaves its directory. Asking whether the path itself is one, with `(files/details path :itself)`, is not enough: a directory above it can be a symbolic link too, or change after the check.
- One function that escapes HTML for the framework and the static site generator, which each have their own.
- A parameter that takes the rest of a path, routes under a prefix, and an answer to `OPTIONS` by itself.
- Sessions kept on the server, logging in, and cookies whose value is encrypted.
- Headers that protect pages, such as `content-security-policy`, by default.
- Addresses of `tel:` and other schemes that a program allows, and attributes such as `style` from data.
- HTML sent as it is written, in a stream, and WebSockets and events in the routes.
- Forms with files read together with the other fields, and checks of fields that say what is wrong.

### More from the static site generator

What P65 left out (ADR-069): publishing the site, a server that reloads pages as files change, search, feeds, themes, data at the start of a document, such as its date, links to the heading of an ADR cited by its number, the rest of CommonMark, footnotes, and colors for other languages.

### A shell

An interactive shell in Istle, with pipes and jobs, over the plugin of processes (ADR-030).

### A build tool

A tool like Make written in Istle, whose rules are data and whose dependencies are computed.

### A chat client and bots

Clients and bots for IRC or Matrix, with a fiber for each connection.

### A key-value server

A server in the spirit of Redis, with fibers and channels, to measure Istle on a real load.

### More from the event store

What P34, P37 and P40 left out of the event store (ADR-040, ADR-043, ADR-046): moving old segments to an archive that can still be read, deleting a single history, deleting by date or by itself by age or size, projections and snapshots that the store manages, reading a store that another program has open, following only some histories, events with UUIDs, compression, and a tool that looks at a damaged log and mends it. A server over the *Istle Event Store* would let other programs use it. Later, followers would copy the log of a leader, and Raft would choose the leader and confirm each write on most nodes. It could use *Files mapped in memory*, the `compression` plugin (ADR-064), *Identifiers and fast hashes* and *Fibers across processes*.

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

A server that answers DNS queries and keeps the answers. It can be written over the datagrams of ADR-072.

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

A server of secrets in the spirit of HashiCorp Vault, over the HTTP plugin (ADR-028), with a fiber for each connection. Secrets would be encrypted at rest under a master key, which an operator gives to unseal the vault after it starts, and which sealing forgets again. Each secret would keep its versions, could have a time to live after which it is gone, and every read and write would go to an audit log that only grows. It builds on the cryptography of ADR-057 and the durable files of ADR-037, and could keep its log in *Istle Event Store*.

### A manager of scopes and credentials

A server that gives tokens to programs, as the client credentials of OAuth 2 do: each client has an identifier and a secret, kept as a hash of a password, and asks for a token with the scopes it needs, which the server grants only within those the client was allowed. Tokens would be signed, would expire, and could be renewed, checked and revoked; other servers would ask it whether a token holds a scope. It would serve programs only, without users who log in or pages to show. It builds on the cryptography of ADR-057 and on the HTTP plugin (ADR-028), and could keep the secrets of clients in *A vault*.

## Documentation and community

### More on embedding

What *Istle Embedding* leaves out: writing a plugin, with functions, resources and streams, and an event loop of the program's own.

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

A site with the documents, the playground and examples. `projects/static-site-generator/` already makes the pages of the documents (ADR-069).

### Versioned releases

Tags, notes of each release and built programs for each system.

### Lessons

Videos or written lessons that build something in Istle from the start, step by step.
