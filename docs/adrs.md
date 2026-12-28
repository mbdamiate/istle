# Istle ADRs

Dec 14, 2026 · Matheus Damiate

## Overview and principles

Istle is a Lisp written in C for network services and command-line tools (ADR-082). The core holds only the evaluator, the basic types and memory management. Everything else is in the standard library, a set of libraries: standard input, output and error, files, networking (TCP, UDP, HTTP) and the event loop itself. The ADRs before ADR-082 were written when Istle was to be embedded in other programs, and keep the words of their time: a *plugin* is now a **library**, an *embedder* the **owner** of a context, `plugins/` is `libraries/`, `istle_plugin_load` and the others like it are `istle_library_load`, `istle_embedder_load` is `istle_owner_load`, and the ABI has no version. The ADRs before ADR-087 also say `projects/` for what is now in `packages/` and, for the language server, in `tools/`.

Principles behind every decision below:

1. **A core without I/O, and a complete standard library.** The core does not know what a file, a terminal or a socket is. The standard library does, and every program has all of it.
2. **Self-explanatory names.** No historical names that say nothing, such as car, cdr and cons, and no abbreviations in the names that the language defines.
3. **Immutable by default.** Values never change; performance comes from the runtime, not from exposed mutation.
4. **Homoiconic.** Code is data, represented as lists, so macros feel natural.
5. **Competitive performance.** Compact, cache-friendly structures for everyday work, without relying on linked lists for everything.

Each ADR has a status, context, decision and consequences. Every ADR in this version is **Accepted**, **Proposed** or **Superseded** by a later one, which says what it keeps.

## ADR-001 — Minimal, pluggable core

**Status:** Superseded by ADR-082, which keeps a core that performs no I/O and never depends on a plugin

**Context.** Embeddable languages usually ship a fixed standard library, with I/O and networking coupled to the runtime. That makes it hard to embed the language in restricted environments, to test with simulated I/O, or to swap implementations per platform.

**Decision.** The core contains only: the reader (parser), the evaluator or bytecode compiler, primitive types, collections, memory management, fibers and the plugin interface. Everything else is a plugin registered through the C API: standard input, output and error, the file system, the clock, randomness, networking, the event loop and even future typing.

**Consequences.**

- The embedder chooses exactly what the language can do, which also works as a sandbox. ADR-055 adds limits of memory, steps and time to it.
- The core stays small and portable; operating-system-specific code lives in plugins.
- The plugin API becomes the project's most important contract and must be stable and versioned.
- A standard distribution with a set of reference plugins is needed for the language to be useful out of the box.

The core talks only to the plugin interface; I/O, networking and the event loop all live outside it.

A plugin may depend on another only through an interface, never directly. The core never depends on a plugin: where something from outside can help it, the core offers an optional entry point and works without it.

## ADR-002 — Names without historical baggage

**Status:** Accepted

**Context.** Names such as car, cdr, cons and lambda come from hardware details and notation of the 1950s and 1960s. To anyone without that background they say nothing, and they get in the way of learning and maintenance.

**Decision.** Descriptive names, without abbreviations.

- **No abbreviations.** This covers the names that the language defines: special forms, and the functions and macros of the core and of the bundled plugins. Established acronyms, such as JSON, HTTP and URL, are accepted. Programs name their parameters and their own definitions as they like.
- **Traditional names.** A name is not rejected for being old, but for saying nothing about what it does. `quote` and `unquote` say it, so they are kept.

| Tradition | Proposal |
| --- | --- |
| car | first |
| cdr | rest |
| cons | prepend |
| lambda | function |
| setq / set! | does not exist; see ADR-004 |
| let | let (kept) |
| quote, unquote, unquote-splicing | kept, as words only (ADR-009) |

**Consequences.**

- Code is readable for people coming from other languages.
- Code from other Lisps does not run without translation; this cost is accepted.
- A naming guide is needed to keep plugins consistent.
- Until P32, abbreviations were accepted when short and universal, and `function` was `fn`. The most used form of a functional language was then the exception to the rule, so the exception was removed.

## ADR-003 — Data structures

**Status:** Accepted

**Context.** Linked lists are essential for representing code in a Lisp, but they are slow for general use: each node is a separate allocation and access is linear, which hurts the cache.

**Decision.** Linked lists exist and represent code (homoiconicity). For everyday work, the language favours compact structures, all first-class in the core:

| Type | Main use |
| --- | --- |
| List | Code, macros, short sequences |
| Vector | Indexed sequence, the default for data |
| Table (hash map) | Key-value association |
| String | Immutable UTF-8 text |
| Buffer | Bytes; the basis for streams and I/O |
| Symbol and keyword | Names and table keys |
| Number | 64-bit integer and floating point |
| Boolean and nil | Truth values and absence |

**Consequences.**

- Competitive performance in common use, without giving up macros.
- Sequence functions (map, filter, reduce) must work uniformly on lists and vectors.
- Static typing stays out of the core and may become a plugin later.

## ADR-004 — Immutable by default

**Status:** Accepted

**Context.** Shared mutable data causes bugs that are hard to trace, especially with concurrency. Immutability usually costs copies, so performance needs care.

**Decision.** All values in the language are immutable. "Update" operations return a new value. Vectors and tables use persistent structures (structural sharing) and benefit from the in-place reuse described in ADR-005.

**Consequences.**

- Values can be passed between fibers without copies or locks.
- Reference cycles are almost impossible, which simplifies memory management.
- State that must change (a counter, a connection) lives in opaque plugin resources or in an explicit cell (ADR-025).

## ADR-005 — Memory: reference counting

**Status:** Accepted

**Context.** The options considered were mark and sweep and reference counting. Reference counting's main weakness is cycles, which barely occur with immutable data (ADR-004).

**Decision.** Reference counting with in-place reuse: when a value has a single reference, the runtime modifies it directly instead of copying, without the program noticing. This is the technique used by Koka and Roc (Perceus).

**Consequences.**

- Predictable memory release, with no collector pauses.
- Immutability is cheap in the common case.
- Reference ownership rules across the C API must be clear (see ADR-010).
- Rare cycles (for example, created by plugins) need an optional detector, to be evaluated with real measurements.

## ADR-006 — Errors as values

**Status:** Accepted

**Context.** Exceptions with try and catch create an invisible control path and fit poorly with fibers and immutability. The alternative is to treat an error as ordinary data.

**Decision.** Functions that can fail return either their value or an error with descriptive data (kind, message and context). A propagation operator, like Rust's question mark, passes the error upward automatically and avoids repeated checks. ADR-014 settles the syntax.

**Consequences.**

- Every possible error is visible in the code and can be inspected like any other data.
- C plugins report failures in the same format, with no longjmp crossing the API.
- Unrecoverable failures (memory exhausted, a defect in the program) still terminate the fiber or the process, separate from ordinary errors.

## ADR-007 — Streams as the single I/O interface

**Status:** Accepted

**Context.** Standard input and output, files, sockets and HTTP connections usually have different APIs. The goal is for the language to see them all the same way and for any of them to be replaceable by a plugin.

**Decision.** The core defines only the stream interface: read, write and close, operating on buffers. Each plugin implements that interface. Operations never block: if data is not ready, the plugin answers "not yet" and says what to watch (for example, a file descriptor).

**Consequences.**

- stdin, stdout and stderr are streams like any other and can be redirected or simulated in tests.
- A new plugin (HTTP, TLS, serial) implements only the interface and works with the rest of the language right away.
- Streams compose: an HTTP stream can read from a TCP stream.

## ADR-008 — Cooperative fibers and a pluggable event loop

**Status:** Accepted

**Context.** Networking and I/O need concurrency without making programmers deal with callbacks. Threads with shared memory are expensive and error-prone.

**Decision.** Concurrency through cooperative fibers on a single thread. A fiber is a function that can pause and resume later. When a stream answers "not yet", the core pauses the fiber and hands the descriptor to the event loop; when the operating system signals that data is available, the fiber resumes where it stopped. The event loop is a plugin, with implementations on epoll (Linux) and kqueue (macOS and BSD).

**Consequences.**

- Code reads sequentially ("read from the socket") and blocks nothing.
- Stream plugins get concurrency with no extra effort.
- A fiber that runs a long computation without pausing stalls the others; this must be documented, and a function to yield control may be offered.
- True parallelism across CPU cores is left for a future decision (for example, several isolated instances exchanging messages).

## ADR-009 — Unhygienic macros with automatic unique names

**Status:** Accepted

**Context.** Unhygienic macros (Common Lisp, Janet) are simple and powerful, but names created inside a macro can collide with the caller's. Hygienic macros (Scheme) solve this, but they are complex to implement and to understand.

**Decision.** Unhygienic macros, with templates that give unique names automatically to the names they create.

- **Definition.** `(define name (macro (parameters) body...))`. A macro is a function from code to code, but not a value: its name can only be called, and `macro` is only allowed there.
- **Expansion.** Each expression at the top level is expanded completely before any of it is evaluated. What a macro gives is expanded in turn. A local name hides a macro with the same name.
- **Templates.** `(template form)` copies a form, where `(unquote expression)` marks a gap and `(unquote-splicing expression)` a gap for all the elements of a sequence. These are words rather than punctuation, and so is `(quote form)`, the only way to give code as data: `'form` is a fault that says so.
- **Unique names.** The names that a template binds with `let` and `function` are replaced by unique ones, different in each copy. What comes through a gap is never renamed, so `(unquote (quote it))` captures a name on purpose. `unique-symbol` creates a unique name explicitly.
- **Positions.** Code of the caller keeps its position. The rest gets the position of the call, and the message of a fault names the macro.
- **Misuse.** A macro that gives an error (ADR-014) was called in the wrong way, which is a fault at the call.

**Consequences.**

- Simple to implement in C, and most collisions are avoided.
- Until P32, the gaps were `fill` and `fill-all`, and `'form` was a short way to write `(quote form)`. `unquote` shows that a gap undoes what quoting does, and the quote was the last piece of punctuation in the syntax of code.
- There is no `quasi-quote`, a template without unique names. Wanting a name that is not protected is rare, and `(unquote (quote it))` marks just that name, while the rest of the macro stays protected. A protection applied by a function afterwards is not possible: once the gaps are filled, the names of the macro and those of the caller cannot be told apart.
- A template cannot see names that another macro, called inside it, will bind. Those can still collide.
- Functions that a template calls can be hidden by the caller's local names.
- Deliberate name capture is still possible, which requires discipline.
- A macro, and the functions it uses, must be defined in an earlier expression at the top level. Defining a macro again does not change the code already expanded.
- Macros cost nothing when the program runs, and any future execution model, bytecode included, receives code without them.
- Unique names live until the context is destroyed, like all symbols (ADR-011).

## ADR-010 — Plugin API: opaque values and core-managed references

**Status:** Accepted. ADR-082 makes the API internal, with no promise to plugins of other people, and ADR-083 lets chosen libraries work on values without handles

**Context.** With reference counting (ADR-005), someone must decide who owns each value that crosses the C API. In Python's model, the plugin increments and decrements by hand; a forgotten decrement leaks memory and one too many crashes the program. In Lua's model, the core controls value lifetimes by scope.

**Decision.** The core manages references by scope: every value received or created during a plugin call lives until that call returns, and the core releases whatever is left. The API has four parts:

1. **Opaque values.** The plugin works only with handles and accessor functions (create a string, read an integer, build a table). Internal structures can change without breaking plugins.
2. **Single entry point.** Each plugin exports one init function that receives the language context and registers its functions and types.
3. **Stream table.** A struct with pointers to read, write, close and report which descriptor to wait on, which is the link to fibers (ADR-007 and ADR-008).
4. **ABI version.** The plugin declares the version it was built for, and the core rejects incompatible versions.

ADR-015 settles the details of the last three parts and of pinning.

An embedder, which runs outside any plugin call, opens and closes scopes explicitly, and so does a plugin call that runs for long. Closing a scope releases the values created inside it.

Escape hatch: when a plugin needs to keep a value beyond the current call (for example, a callback registered in an HTTP server), it asks the core to pin the value and later to unpin it.

**Consequences.**

- Plugin authors rarely think about memory, which removes the main source of bugs in C extensions.
- Values pinned and never unpinned can still leak; in debug mode the core can report them at shutdown.
- Every access goes through an API function, at a small cost; hot paths can get specialised functions later.

## ADR-011 — Value representation

**Status:** Accepted

**Context.** Every value needs a representation in C. NaN-boxing packs a value into 8 bytes, but its payload is too small for the 64-bit integers of ADR-003. Keeping every value on the heap is uniform, but allocates for each integer.

**Decision.** A value is a 16-byte struct: its type and a union of a boolean, a 64-bit integer, a 64-bit float or a pointer to a heap object. Heap objects start with a reference count. Two kinds of value are exceptions:

- **Symbols** belong to the context, are unique per name and are not counted. Each one holds its own global value, so looking up a global needs no table.
- **Keywords** share the object of the symbol with the same name and differ only in the type.
- **The empty list** has no object.

A function does not count a reference to the global environment, which would create a cycle.

**Consequences.**

- Integers, floats, booleans, nil and the empty list are never allocated, and symbols and keywords are compared by address.
- Values take twice the space of NaN-boxing in lists and vectors.
- Symbols live until the context is destroyed, even those no longer used.
- Plugins do not depend on this layout, because they only see handles (ADR-010).

## ADR-012 — Guaranteed tail calls

**Status:** Accepted

**Context.** The language has no loops, so recursion is the only way to repeat. If every call consumed stack, the length of a repetition would be limited by the C stack.

**Decision.** A call in tail position uses no stack. Tail positions are the last expression of a function, of `do` and of `let`, and the branches of `if` that are themselves in tail position. ADR-024 adds the last expression of `loop`. Other calls nest up to a fixed limit, and going past it is a fault (ADR-014), never a crash.

**Consequences.**

- A repetition written as a tail call can run forever.
- Any future execution model, bytecode included, must keep this guarantee.
- Messages of faults cannot list the callers that a tail call replaced.

## ADR-013 — Persistent vectors and tables

**Status:** Accepted

**Context.** Values never change (ADR-004), so an update gives a new vector or table. Copying everything each time is too slow for large ones, and the language needs tables before errors can be values (ADR-006).

**Decision.** Vectors and tables are trees whose nodes have up to 32 branches. An update copies only the nodes from the root to the element and shares the rest.

- **Vectors** follow the position of the element. They grow at the end, and leaving out the first element copies nothing.
- **Tables** follow a 32-bit hash of the key, five bits at a time. ADR-021 says which hash. Keys with the same hash share a list at the last level.

A node with a single reference is changed in place (ADR-005). In practice that reaches temporary values, which no name refers to, and, since ADR-034, the value of a local name at its last use.

**Consequences.**

- Reading, replacing, and adding at the end of a vector take a handful of steps even with millions of elements.
- Adding at the front of a vector copies all of it. Avoiding that takes a much more complex tree.
- The pairs of a table have no guaranteed order.
- A value held by a name is copied along the path even when that was the last use of the name. Reusing it too needs an analysis of last uses, which ADR-034 adds for local names.

## ADR-014 — Errors, faults and `try`

**Status:** Accepted. ADR-084 lets a program go on after the fault of a supervised fiber

**Context.** ADR-006 makes errors values, but leaves open what a success looks like, which failures become errors, how an error is passed upward and what happens to one that nobody looks at. Nothing checks programs before they run, so a forgotten check must not go unnoticed.

**Decision.** There are two kinds of failure:

- An **error** is what can go wrong in a correct program, such as a file that does not exist. It is a value of a type of its own, with a kind (a keyword), a message (a string) and, optionally, a context (a table).
- A **fault** is a defect in the program, such as an argument of the wrong type or an arithmetic overflow. It ends the program, or the current input of the REPL, and the program cannot intercept it. ADR-017 says what it does to fibers.

A function that can fail returns its plain value or an error, with no wrapper around the success. The functions of the core fail only with faults, with two exceptions: `string`, since bytes that are not valid text usually come from outside the program, and the functions that use a stream, which pass on its errors.

The special form `(try expression)` gives the value of the expression. If that is an error, the function being run returns it right away. Outside any function, it is a fault.

Discarding an error is a fault. That covers every expression whose value goes nowhere: those before the last in a body, and those at the top level of a file. Giving the error a name is enough to keep it.

**Consequences.**

- Success costs nothing, in syntax or in memory, and any function can start returning errors without changing its other results.
- An error passed by mistake to a function that expects something else is a fault there, far from its origin at worst, but never silent.
- An error counts as true, because only `nil` and `false` are false, so `if` does not detect it.
- A program cannot recover from an overflow or from a missing index; it has to check first.
- The expression inside `try` is not in tail position (ADR-012), because its value is still to be examined.

## ADR-015 — ABI 1: resources, streams and pins

**Status:** Accepted. ADR-073 moved `print` to the plugin `standard-streams`

**Context.** ADR-010 leaves open how a plugin creates types, what the stream table looks like and how a value is pinned. The first plugins that need them arrive with streams (ADR-007), and from then on plugins need an ABI that does not change under them.

**Decision.** `include/istle.h` becomes ABI 1.

- **Version.** The number grows only when something that exists changes in an incompatible way, and the core accepts only its own version. Additions do not change it. ADR-020 moves it to 2, and ADR-021 to 3.
- **Resources.** There is a single mechanism for the types of plugins. A **resource** is an opaque value made of a pointer that belongs to the plugin and a type, which is a struct with a name, a release function and, optionally, the stream operations. A stream is a resource that has them. A resource is the only value whose state can change, and it is equal only to itself. ADR-025 adds cells and channels to the values that change.
- **Release.** The core calls the release function exactly once, when the last reference goes away or the context is destroyed, whether or not a stream was closed. The function receives no context, so it cannot run programs or create values.
- **Streams.** The operations are read, write and close. Each one answers that it is ready, that the stream ended, that it is not ready or that there was an error. "Not ready" comes with the descriptor to watch, if there is one, whether to wait for reading or writing and, since ADR-020, the longest time to wait. The core keeps track of closed streams: closing again does nothing, using one is a fault, and the plugin is never called for it.
- **"Not ready" in programs.** They never see it: the core pauses the fiber until the stream may be ready (ADR-017).
- **Pins.** Pinning a value gives a new handle, valid until it is unpinned. Unpinning needs no context, so a release function can do it. Destroying the context releases the values still pinned.
- **Printing.** `print` belongs to the core. It formats its arguments and writes them to the stream that the global name `standard-output` refers to, which a plugin or the embedder defines.

**Consequences.**

- A plugin can build one stream on top of another, through the same functions that programs use.
- A program that forgets to close a stream leaks nothing, but does not see an error that closing would have given.
- A resource that pins itself lives until the context is destroyed.
- The core knows the name `standard-output`, but works without it: `print` is then a fault.
- Giving `standard-output` another value redirects `print` in the whole program, not in a part of it.
- Changing the struct of a type or of the operations takes a new ABI version.
- Reading lists and vectors and calling Istle functions from C wait for a plugin that needs them, as additions to ABI 1. Creating vectors, with `istle_vector`, was added for the arguments of the command line, and reading lists and vectors, with `istle_get_elements`, for `join` (ADR-023).

## ADR-016 — Execution model: the code tree, with a stack on the heap

**Status:** Superseded in part by ADR-033, which replaces walking the code tree with bytecode and keeps the rest

**Context.** A fiber pauses in the middle of any expression (ADR-008). An interpreter that recurses on the C stack cannot do that, because its progress is spread over C calls. The options were to keep the tree-walking interpreter but hold its progress in memory, to compile to bytecode, and to give each fiber a C stack of its own.

**Decision.** The evaluator walks the code tree without recursion. What is in progress lives in a stack on the heap, one for each fiber: an entry for each expression, with the values that it has so far. Pausing a fiber is simply not taking its next step.

- **Depth.** Up to 100,000 expressions can nest in a fiber. Going past that is a fault.
- **C stack.** Only reading code, expanding macros and filling templates still recurse in C, with lower limits.
- **Functions in C.** They cannot pause in the middle, only end by naming the function that goes on after a pause (ADR-020). When one runs code, as macro expansion does, the fiber of that code can pause, but the function waits for it.

**Consequences.**

- The evaluator stays small: there is no compiler, and code has a single representation.
- It is as fast as the recursive one was. Bytecode would probably be faster, and remains possible, since plugins do not see the evaluator. It waits for measurements that ask for it: *Istle Benchmarks* records them.
- Nested calls no longer depend on the size of the C stack, and everything is portable C that the sanitizers understand.
- Tail calls (ADR-012) replace an entry instead of adding one.

## ADR-017 — Fibers and the entry point of event loops

**Status:** Accepted. ADR-084 adds fibers whose faults do not end the program

**Context.** ADR-008 decides on cooperative fibers and an event loop in a plugin. It leaves open what programs see, what happens to errors and faults in a fiber, and how the core and an event loop talk.

**Decision.**

- **In programs.** `start` creates a fiber from a function and its arguments, `wait` gives the value of a fiber once it ends, and `pause` lets the others run. A fiber is a value, equal only to itself. Programs do not resume fibers; the core does.
- **Order.** `start` only puts the fiber in a queue, and whoever called it goes on. Fibers run in the order in which they become ready.
- **End.** A program ends when all its fibers have. If those left wait for each other, that is a fault.
- **Errors.** The error that ends a fiber is its value, which `wait` gives. It is a fault if nobody can receive it anymore, or if the program ends and nobody did.
- **Faults.** A fault ends its fiber and whatever was being evaluated, which is the whole program or the current input of the REPL. Other fibers can go on if the embedder wants them to. Waiting for a fiber that faulted is a fault.
- **Streams.** When a stream is not ready, the core pauses the fiber and tries the operation again later. Closing a stream wakes the fibers that wait for it.
- **Event loop.** A plugin gives the context its event loop, a struct with three operations: `watch` sets what to watch about a descriptor, `wait` tells which ones are ready, and `release` ends it. ADR-020 adds a fourth, for the time. It can say that a descriptor never has to wait, as that of a file. It knows nothing about fibers.
- **Without one.** A fiber that waits for a descriptor, or for a stream that gives none, tries again after the others had their turn.
- **In C.** `istle_wait_for` runs the other fibers until a descriptor is ready, and `istle_run` until all have ended. `istle_evaluate` returns as soon as its own code ends. All are additions to ABI 1.

**Consequences.**

- Streams of plugins need nothing new: answering "not ready" is all that they do.
- Trying again without a descriptor works anywhere, but keeps the processor busy.
- A function in C that waits holds back the ones that started waiting before it: they only return after it does. Streams do not have this problem.
- If a stream takes only a part of a line, what another fiber prints can end up in the middle of it.
- An error in a fiber that nobody waits for is noticed, but possibly long after it happened.
- Generators and starting fibers from C wait for a need. Communication between fibers comes with channels (ADR-025), and cancelling a fiber with ADR-035.

## ADR-018 — A prelude written in Istle, as a plugin

**Status:** Accepted

**Context.** Some macros and functions, such as `or` and `map`, are needed by almost every program and can be written in Istle itself. The core reads no files (ADR-001), and an embedder may not want them. Faults inside them would also point to code that the programmer did not write.

**Decision.** The **prelude** is a plugin written in Istle.

- **Source.** `prelude.ist` goes into the binary when it is built, and the init function of the plugin evaluates it. Nothing is read when a program starts.
- **Optional.** An embedder leaves the prelude out by not loading it. The core never depends on it, and a plugin that does says so (ADR-019).
- **Global names.** Its names are like any others, so a program can give them another value. The functions of the prelude that use them then see that value too.
- **Code without a name.** `istle_evaluate` accepts NULL as the name of the source. That code has no positions, so a fault in it points to the nearest caller that has one. This is an addition to ABI 1, and any plugin can use it.

**Consequences.**

- The core stays small, and the prelude uses only what any plugin can.
- A fault caused by a wrong argument points to the line of the program that is wrong, but its message names the function that found it.
- A defect in the prelude itself is harder to locate.
- Each context evaluates the prelude again when it is created.
- Functions in the prelude are slower than in C, but can pause a fiber in the middle, which functions in C cannot (ADR-016).

## ADR-019 — Libraries are plugins, with global names

**Status:** Superseded by ADR-027, and by ADR-073 for the names of plugins

**Context.** The first library beyond the prelude raises three questions: whether its names need a space of their own, whether a plugin can use the names of another, and how plugins reach a program. Istle has few names so far, and a program is a single file.

**Decision.** There is no module system. A library is a plugin, and all names stay global.

- **Names.** A plugin adds global names, like those of a program. When two plugins define the same name, the last one loaded wins.
- **Dependencies.** A plugin can use the names of another if it declares that with `istle_plugin_require`, which faults when the other is not loaded yet. This is an addition to ABI 1.
- **Order.** The embedder loads the plugins, in an order that satisfies the dependencies. Cycles are impossible, since a plugin can only require those loaded before it.
- **Loading.** Plugins are linked with the program that embeds Istle. The core does not load them from files.

Prefixes by convention, as in `sequence/sort`, would add punctuation to every call. A form that brings names in would change the evaluator and the expansion of macros, before anything needs it.

**Consequences.**

- Calls stay short, and the language has nothing new to learn.
- A missing dependency is noticed when the plugin is loaded, not at the first call.
- Nothing warns about two plugins that define the same name, or about a program that gives another value to a name that a library uses.
- A dependency has no version: a plugin that changes its functions can break those that use them.
- Adding a plugin means building the program again.
- Libraries by other people, or programs in several files, reopen the question of modules.

## ADR-020 — Time: clocks and timers

**Status:** Accepted

**Context.** Programs need to wait for time to pass, and networking will need limits on how long it waits. The core reads no clock (ADR-001), an event loop could only sleep until a descriptor was ready, and a function in C could only pause its fiber through a stream.

**Decision.**

- **Event loop.** It reads the clock, with a new operation, `now`, in milliseconds that never go back. Its `wait` receives how long it can sleep, instead of only whether it can.
- **Core.** It keeps the fibers that have a deadline, in order, and tells the event loop how long is left until the first one. It still does not know where the time comes from.
- **Any wait can have a limit.** `istle_wait` gains a timeout, with or without a descriptor. Whichever comes first wakes the fiber, which tries again and finds out by itself what happened. A stream can therefore have a time limit of its own.
- **Functions that pause.** A function in C can end with `istle_pause`, which pauses its fiber and names the function to call after the wait. Connecting and accepting connections will need it too, as they are not operations of a stream.
- **Version.** Two structs that plugins fill in change, so this is ABI 2.
- **In programs.** The `clock` plugin offers `sleep`, `running-time` and `current-time`. They count whole milliseconds, because integers are exact and the language has no division or rounding to deal with fractions.

A timer could have been a stream that ends at a certain time, with no new function in the API. That would have served `sleep` and nothing else.

**Consequences.**

- A wait never ends early because of its timeout. It can end up to a millisecond late, or later when another fiber takes long to pause.
- Tests run on simulated time, with an event loop that has a clock of its own.
- Without an event loop, `sleep` keeps the processor busy, as any other wait does (ADR-017).
- Functions of plugins have no data of their own, so `running-time` counts from when the first context of the process loaded the plugin.
- A program cannot limit how long it waits for a fiber. That needs a decision on what happens to the fiber left behind, which ADR-035 makes.

## ADR-021 — Randomness: the seed of tables and random values

**Status:** Accepted

**Context.** Whoever chooses the keys of a table can pick many with the same hash, which makes the table slow enough to stop a program. Tables will soon hold data from the network, so their hashes must not be predictable. The core has no source of randomness (ADR-001), and programs need random values too.

**Decision.**

- **Hash.** Tables and symbols use SipHash-1-3 with a seed of 128 bits, written in the core. Seeding the previous function, FNV-1a, would not be enough, because some keys collide in it whatever the seed is.
- **Seed.** `istle_context_create` receives it, since symbols exist from the start of a context. Every embedder therefore has to decide. NULL stands for a seed that is always the same, for tests and for programs that receive no data from outside.
- **Version.** An existing function changes, so this is ABI 3. A second function would have kept ABI 2, but would leave unsafe whoever did not know about it.
- **Executable.** `istle` asks the operating system for a seed each time it runs, and does not start without one. Nothing fixes the seed.
- **In programs.** The `randomness` plugin offers `random-integer`, `random-float` and `random-buffer`. Their values come straight from the operating system, so a program cannot pick a weak source for a password by mistake.
- **Without random bytes.** When the operating system gives none, these functions fault. It is no defect in the program, so this is an exception to ADR-014, similar to running out of memory: it practically never happens, and an error would ask for a `try` around every use.

**Consequences.**

- Tables are as fast as before: the difference is within the noise when filling one with a million integers or looking up strings of 25 bytes.
- The order of the pairs of a table changes from one run of `istle` to the next. Programs and tests cannot depend on it.
- A program that shows the order of its tables to others reveals a little about the seed.
- Each random value takes a call to the operating system, which is slow for simulations that need millions.
- A program cannot repeat a sequence of random values. That needs a generator with a state, which would be a resource, and ADR-036 adds one.

## ADR-022 — Networking: TCP connections and listeners

**Status:** Accepted

**Context.** Networking is the first I/O that waits without a stream to wait for: connecting, accepting connections and looking up the name of a host. The other side can also be slow, or disappear at any moment, and the operating system has its own ways to say so: a signal when writing, and a function that blocks while it looks a name up.

**Decision.** The `networking` plugin offers TCP, for clients and servers. UDP, TLS and Unix sockets are left out. ADR-072 adds datagrams and Unix sockets.

- **Connections.** `connect` and `accept` give a stream that reads and writes.
- **Listeners.** `listen` gives a resource that accepts connections. It is a stream that can only be closed, so `close` works on it and the ABI needs nothing new.
- **Stopping a server.** `accept` gives `nil` once the listener is closed, even to a fiber that was already waiting, as `read` does at the end of a stream. A fault, as for a stream that closes while a fiber waits, would leave no way to stop a server without ending the program.
- **Limits of time.** `connect` and `listen` receive an optional one. It covers the whole of connecting, then each wait to read or write, and those of the connections that a listener accepts. `accept` has none, because closing the listener ends it. A function that changes the limit of a stream would change a value, and a stream around another one would be more general, but more complex.
- **Names of hosts.** `getaddrinfo` looks each one up in a thread of its own, which wakes the event loop by closing a pipe. The thread never touches a context or a value. An address given as numbers needs no thread. Accepting only addresses would make `connect` of little use, and a resolver of our own would be a lot of code that ignores how the system is configured.
- **Waking by descriptor.** Closing a stream wakes the fibers that wait for it, but not those that `istle_pause` left waiting for a descriptor. `istle_wake` does that, and a plugin calls it before closing the descriptor. It is an addition to ABI 3.
- **SIGPIPE.** Each write to a connection avoids the signal, so that the program receives an error, whoever embeds Istle. The `istle` executable does not ignore it, so `istle program.ist | head` ends in silence, as other programs do.

**Consequences.**

- A lookup that a program gives up on goes on in its thread until the operating system ends it. Many names at once take as many threads.
- The build and whoever embeds the plugin need POSIX threads. The core still runs on a single thread and knows nothing about them.
- Fibers that read from the same connection at the same time share the limit of the wait, so it can be shorter for the last to arrive. The same goes for writing, and for the first wait after a fault ended a fiber in the middle of one.
- A program cannot say that it has finished writing and still read the answer, because `close` ends both directions. P29 adds `close-writing`, which ends only the writing side.

## ADR-023 — Text: positions in bytes, and what fails how

**Status:** Accepted

**Context.** Programs receive text from the command line, from files and from the network, and need to turn it into numbers, take parts of it and search in it. Text arrives in buffers, which may end in the middle of a character, and strings are UTF-8 (ADR-003), where a character takes from one to four bytes. A position can count characters or bytes, and each way of failing must be either an error or a fault (ADR-014).

**Decision.** The `text` plugin, written in C, offers `number`, `slice`, `position-of`, `split`, `join` and `text-of`.

- **Strings and buffers.** `slice`, `position-of`, `split` and `join` accept both, and give the type that they receive. Mixing them in one call is a fault. `number` accepts only strings: `string` turns a buffer into one, with an error when its bytes are not text.
- **Positions count bytes**, from zero, in strings too, and `length` counts the bytes of a string. Taking a part or reaching a position needs no walk through the text. A position that `position-of` gives, or that adds the length of a string to one, never falls in the middle of a character.
- **Errors.** Text that is not a number, or does not fit in a 64-bit integer or a float, gives an error of the kind `:invalid-number`, because text usually comes from outside the program. `number` accepts the numbers of source code and nothing else, not even spaces around them.
- **Faults.** A position outside the text, a part of a string that starts or ends in the middle of a character and an empty separator for `split` are faults, because the program computed them.
- **Numbers as text.** `text-of` writes any value as `print` does, so that a program can put a number in a message. Letting `string` take numbers would clash with `buffer`, where an integer stands for a byte.
- **Reading sequences in C.** `join` receives its pieces in a list or a vector, so `istle_get_elements` gives a plugin all the elements of one at once. It is an addition to ABI 3. Reading one element at a time by its index would make walking through a list take quadratic time.

Counting characters would match what a person sees a little better, but every position would cost a walk from the start, and parts of buffers, which are not text, would count differently from parts of strings.

**Consequences.**

- `(length "é")` is 2. A program that shows a count of characters to people has to compute it.
- A program can search for the end of the headers in a buffer before knowing whether it is valid text.
- A position written by hand, such as `(slice text 0 3)`, can fall in the middle of a character, which is a fault where the text is not ASCII.
- Upper and lower case, trimming spaces, replacing and regular expressions wait for a need.

## ADR-024 — Repetition: `loop` and `again`

**Status:** Accepted

**Context.** Repeating takes a function that calls itself in tail position (ADR-012). In `let`, a value does not see its own name, so that function has to be global, defined far from where it is used, with every value it needs as a parameter. A recursive `let` would let a local function see itself, but then the function would hold the scope that holds the function: a cycle, which reference counting (ADR-005) never frees.

**Decision.** Two special forms repeat without a function:

- `(loop (name value ...) body...)` binds its names as `let` does, each value seeing the names before it, and evaluates the body.
- `(again value ...)` gives the names of the innermost `loop` around it new values, one for each, and evaluates the body of that loop again. Its values are evaluated before any name changes.

`again` is only allowed in tail position of its loop, as ADR-012 defines it, and never inside a `function` within the loop, whose body runs in a call that `again` cannot leave. When a loop starts, before its body runs, the core checks every `again` in it, even in branches that may never run, and their number of values. Any other `again`, such as one in the body of a function called from a loop, is a fault where it is reached.

**Consequences.**

- A loop uses no stack and allocates only the bindings of each round, so it can repeat forever, and it creates no cycle.
- The checks walk the body each time a loop starts, which costs about as much as evaluating it once.
- Repeating in a way that is not a tail call, as walking a tree, still needs a global function.
- `loop` and `again` are special forms, so no program can give those names to anything else.

## ADR-025 — Mutable state: cells and channels

**Status:** Accepted

**Context.** ADR-004 leaves open where state that changes lives, besides the resources of plugins, and ADR-017 leaves communication between fibers for a need. A program that counts requests, or a fiber that hands work to another, has no way to do it short of a plugin. A resource could hold a value, but it belongs to a plugin, `type-of` would give `:resource`, and it would have to pin what it holds. A channel has to pause and wake fibers, which only the core does.

**Decision.** Two new types of the core, each equal only to itself:

- **Cell.** `(cell value)` creates one, `cell-value` gives what it holds and `set-cell` replaces it, giving the new value. The value that a cell holds is immutable as any other; only the cell changes. There is no update with a function in the core: a pause between reading and writing could lose a change, and a fiber that never pauses does not need one.
- **Channel.** `(channel)` creates one without room, so `send` pauses until a receiver takes the value. `(channel capacity)` holds up to that many values, and `send` pauses only when it is full. There are no channels without a limit, so a fast sender cannot grow memory without end. Values are received in the order in which they were sent, and fibers that wait are served in the order in which they started waiting.
- **Closing.** `close` closes a channel, and closing again does nothing. The values that it already holds can still be received; after them, `receive` gives an error of the kind `:closed`. Sending to a closed channel is a fault, and so is being paused in `send` when the channel closes, with the value not yet taken.
- **Waiting.** A fiber paused in `send` or `receive` waits for no descriptor or time. If every fiber waits and none can go on, that is the fault of ADR-017.
- **Public API.** `istle_type` gains `ISTLE_CELL` and `ISTLE_CHANNEL`, an addition that leaves the ABI at 3. Plugins cannot create, read or change cells and channels until one needs it.

**Consequences.**

- ADR-015 no longer holds that a resource is the only value whose state can change: cells and channels do too, as fibers already did.
- A cell or a channel that holds itself, directly or through other values, is a cycle, which reference counting never frees. The context keeps a list of its cells and channels and empties them when it is destroyed, so a cycle lives until then, as ADR-005 accepts for rare cycles.
- `wait`, `send` and `receive` have no limit of time, and a fiber cannot wait for several channels at once. Both wait for a phase that needs them. ADR-035 gives `wait` a limit, and ADR-039 gives one to `send` and `receive`, and adds `receive-any`.
- `set-cell` reuses nothing in place: the old value is released and the new one kept, as with any name.

## ADR-026 — JSON: how values and JSON correspond

**Status:** Accepted

**Context.** Services on the network speak JSON, and the milestone of P20 is an HTTP service that does. JSON has `null`, booleans, numbers, strings, arrays and objects; Istle has more types, two kinds of numbers and tables without order. JSON usually comes from outside the program, so a document can be invalid, huge or nested without end. To write a table, a plugin must read all its pairs, which the public API does not offer.

**Decision.** The `json` plugin, written in C and always loaded by the `istle` executable, offers `parse-json` and `json-of`.

- **Values.** `null` is `nil`, `true` and `false` are themselves, an array is a vector and an object is a table. Writing also accepts lists, which become arrays, and keywords as values, which become strings with their name.
- **Keys.** The keys of an object become strings, never keywords: a key can be any text, some texts cannot be keywords, and keywords live as long as the context, so a document from outside could grow memory without end. Writing accepts keys that are strings or keywords, a keyword as its name; any other key, or a table where a keyword and a string give the same name, is a fault.
- **Order.** Writing sorts the keys of each object by their bytes, so the same value always gives the same text. Reading keeps the last value of a key that repeats, as `table` does.
- **Numbers.** A number without `.` or `e` becomes an integer, one with either becomes a float. One that does not fit in 64 bits or in a float is invalid JSON, instead of losing precision without notice. Writing gives a float in its shortest form that reads back the same, always with `.` or `e`, so that it stays a float.
- **Strings.** Writing keeps UTF-8 as it is and escapes only `"`, `\` and control characters.
- **Errors and faults.** Invalid JSON gives an error of the kind `:invalid-json`, with the `:position` in bytes in its context: wrong syntax, invalid UTF-8 in a buffer, an escape of half a surrogate pair, text after the value and nesting deeper than 512 levels. Writing a value that JSON cannot represent, such as a symbol, a function, a buffer, a cell, a channel or a resource, or nesting deeper than 512 levels, is a fault, because the program built it.
- **Public API.** `istle_get_pairs` gives a plugin all the pairs of a table at once, each key followed by its value, as `istle_table` receives them. It is an addition to ABI 3.

**Consequences.**

- `(json-of (parse-json text))` gives the same document up to spaces, the order of keys and the form of numbers, and `(parse-json (json-of value))` gives the same value when the value has only types that JSON has, keys that are strings and vectors instead of lists.
- `{"a": null}` gives a table where `get` does not tell the key from a missing one, but `has?` does.
- A program that needs a key as a keyword converts it; a program that needs an integer beyond 64 bits cannot read it from JSON.
- Indented output, reading a document from a stream in pieces, comments and commas at the end wait for a need.

## ADR-027 — Modules: files with private names

**Status:** Accepted. ADR-073 replaces its rule for the names of plugins, and extends that of private names to programs. ADR-090 adds packages

**Context.** ADR-019 left every name global and made each library a plugin, linked with the program. A program in several files, or a library by other people written in Istle, needs to load a `.ist` file from another without the names of one getting in the way of the other. Names with a prefix, such as `geometry/area`, would add punctuation to every call. The core performs no I/O (ADR-001), so it cannot read a file by itself. Globals live in the symbols themselves, so a separate space of names for each file would change how every name is looked up.

**Decision.** A `.ist` file loaded by another is a module. Its names are private, except those it exports, and whoever uses it lists the names it brings in.

- **Using.** `(use "geometry" area perimeter)` loads the module and brings in the names listed, without a prefix. Bringing in a name that is already defined is a fault: a global in the program, a global or a name of its own in a module. There is no form that brings in every name.
- **Exporting.** A module lists the names it offers with `(export area perimeter)`, anywhere at its top level and as many times as it wants. Macros are exported like functions. Exporting a name that the module does not define is a fault when it finishes loading, and asking a module for a name it does not export is a fault too.
- **Private names.** Before its code is expanded, each name of a module that is not a global of the core or of a plugin becomes a unique symbol of that module, which no source text can write; so do the names it defines, even those that are also global. The templates of its macros keep these symbols, so code that a macro of the module made in another file still calls the functions of the module. A module can only define its own names: a `define` of a global, as one that a macro of another module made, is a fault.
- **Paths.** The path is relative to the directory of the file that contains the `use`, without the `.ist` extension, and `.` and `..` in it are resolved as text. In the REPL, and in code without a name, it is relative to the current directory. There is no list of directories to search: libraries by other people are copied into the project.
- **Reading.** The core asks the embedder for the text of a module through a function set with `istle_set_module_reader`. Without one, `use` faults. The `istle` executable gives one that reads files. A module that does not exist or cannot be read is a fault, with the path and the reason, since nothing in the program could handle it. This is an addition to ABI 3.
- **Once.** A module is evaluated once per context, the first time something uses it; later uses share its values. Modules that use each other in a cycle are a fault that shows the cycle.
- **Top level.** `use` and `export` are special forms allowed only at the top level, of a program or of a module. The program itself is not a module: its names stay global, and so do those it brings in.
- **Plugins.** The rules of ADR-019 stay for plugins: their names are global, `istle_plugin_require` declares a dependency and the embedder loads them, linked with the program. The prelude and the sequence library remain plugins.

**Consequences.**

- Calls stay short and the files of a program keep their names apart, without new punctuation.
- A module sees the globals of the core and of the plugins; a module that defines one of them uses its own from that definition on, while earlier code of the module keeps the global.
- Names that a module brings in with `use` are private to it: it cannot export them again.
- A unique symbol of a module shows up in the messages of faults without its number, and so does a value printed with `print` since ADR-041.
- Values are copied when a module is used: redefining a name inside a module after another used it does not change the copy.
- A search path, versions of modules, names with a prefix or another name, reloading a module in the REPL and `use` of plugins wait for a need.

## ADR-028 — HTTP: a plugin in Istle, with handlers of tables

**Status:** Accepted. ADR-085 lets a server go on after the fault of a handler

**Context.** Programs need to serve and call HTTP/1.1, the first protocol above TCP. Since ADR-027, a library written in Istle can be a module, but modules have no search path and `use` does not reach plugins, so a module that comes with Istle would be copied into every project. A server must also hand each request to the program, and HTTP/1.1 is large: much of it is rarely used by programs that speak JSON.

**Decision.** The `http` plugin is written in Istle, over `networking` and `text`, as the prelude is (ADR-018). It offers `serve-http` and `request-http`, and nothing else.

- **A plugin.** Its source goes into the binary, and the `istle` executable always loads it. It requires the prelude, `networking` and `text` with `istle_plugin_require`. Its source gives a vector of its two functions, which the C part of the plugin defines, so that the functions they use stay private.
- **Handlers.** `(serve-http listener handler options)` accepts connections until the listener is closed, each one in a fiber of its own, and calls the handler with a table for each request. The handler gives a table for the response. Requests on a connection are answered in order, so a client may send the next one before the answer to the last.
- **Requests and responses.** A request has `:method`, `:path`, `:query`, `:headers`, `:body`, `:address` and `:port`. A response has `:status`, `:headers` and `:body`. Header names are strings in lower case, and a header that repeats has its values joined with `", "`. The path and the query are as the request wrote them, without decoding. The body of a request is a buffer, since it may not be text, and the body of a response is a string or a buffer.
- **Whole bodies.** A body is read whole before the handler is called, and written whole after it returns, so the plugin reads bodies with `Content-Length` or chunked, and always writes `Content-Length`.
- **Limits.** The head of a request goes up to 64 KiB, or the answer is 431. Its body goes up to 1 MiB, or up to `:body-limit` in the options, or the answer is 413. The limit of time of the listener (ADR-022) covers each wait to read or write.
- **Failures.** A request that is not valid HTTP gets 400 and never reaches the handler; any of these three answers closes the connection. A handler that gives an error gets 500 for the client. A handler that gives a response the plugin cannot write is a defect: the fiber of its connection ends with an error of the kind `:invalid-response`, which nobody receives, and so is a fault.
- **The client.** `(request-http request)` takes a table with `:url`, `:method`, `:headers`, `:body` and `:limit`, opens a connection for each request, sends `Connection: close` and gives a table like that of a response. Status 4xx and 5xx are responses, not errors. A URL other than `http://host:port/path` gives an error of the kind `:invalid-url`, a method or headers that cannot be sent `:invalid-request`, and a response that is not valid HTTP `:invalid-http`.
- **Coverage.** Connections that stay open, requests sent before the last answer, `Expect: 100-continue`, `HEAD` and the responses without a body, 204 and 304. Trailers are read and ignored. Compression, multipart bodies, ranges, `Upgrade`, proxies, following redirects, a pool of client connections and HTTP/2 are left out.
- **The address of the client.** `remote-address` in `networking` gives the address and the port of the other side of a connection, kept from when it was made. Ending only the writing side of a connection waits for a need, since HTTP with `Content-Length` does not use it.

A server that gives the program each connection, or a stream for each body, would serve large uploads and long responses, but every program would then deal with the details of the protocol.

**Consequences.**

- A JSON service is a handler of a few lines, and the plugin uses only what any plugin can.
- A program holds every body whole in memory, up to its limit, and the client has no limit at all.
- A client that sends a request in several pieces holds a fiber, not a thread, while the server waits for it.
- The functions of the plugin are slower than in C, and they use global names such as `split` and `read-all`, so a program that gives those another value changes the plugin too.
- A client opens a connection for each request.
- ADR-029 adds TLS. ADR-058 adds bodies as streams, a limit for the client, redirects and decoding paths and queries. ADR-065 adds `Upgrade`. ADR-076 adds connections that clients use again, multipart bodies and compression. ADR-081 adds several cookies in a response.

## ADR-029 — TLS: OpenSSL, in a plugin of streams over streams

**Status:** Accepted. ADR-079 loads OpenSSL when it is first used, instead of linking it

**Context.** Most of the internet speaks HTTPS, so programs need TLS, both to call others and to serve. Nobody should write TLS of their own, so it brings the first dependency of the runtime beyond the C standard library and the operating system; linenoise only serves the REPL. A stream that encrypts another fits ADR-007, and since ADR-015 a plugin can build one stream on top of another from C.

**Decision.** The `tls` plugin, written in C over OpenSSL, offers `tls-client` and `tls-server`. The `istle` executable always loads it.

- **The dependency.** OpenSSL 3.0 or later, linked from the system and found with `pkg-config`: `libssl-dev` on Linux and Homebrew's `openssl` on macOS. Its license is Apache 2.0. Only the API that OpenSSL 3.0 does not deprecate is used, so that OpenSSL 4 builds it too. Without OpenSSL, `make` fails with a message that says so. mbedTLS, copied into the repository as linenoise is, would build everywhere without anything installed, but it cannot read the certificates that the system trusts, and its sources are some hundred thousand lines that every sanitized build would compile.
- **Memory.** The plugin gives OpenSSL the allocator of the core when it first loads, unless OpenSSL has already allocated, as in a program that embeds Istle and uses OpenSSL itself.
- **Streams over streams.** `(tls-client stream host options)` and `(tls-server stream options)` take a stream that reads and writes, usually a connection, and give a new stream. They pause the fiber until the handshake ends, so that an untrusted certificate is an error of the function, not of the first read. The new stream owns the one below: closing it sends the closing message of TLS, if it can, and closes the one below; a handshake that fails closes it too. Waits, limits of time and errors of the stream below pass through unchanged. The ABI stays at 3.
- **Verification.** A client always checks the certificate of the server against the authorities that the system trusts, and against the host, a name or an address. The option `:trust` names a PEM file of more authorities, for tests and private networks. There is no option to skip the check, since it would reach production sooner or later.
- **Servers.** The options of `tls-server` name a PEM file with the chain of the certificate, `:certificate`, and one with its private key, `:key`. The files are read at each call.
- **Versions.** TLS 1.2 and 1.3. Renegotiation is refused.
- **The end.** A stream that ends without the closing message of TLS ends as any other, since many servers close that way. Whoever needs to know that a message arrived whole counts its bytes, as HTTP does with `Content-Length`.
- **Errors.** `:untrusted-certificate`, with the `:host` and the `:reason` in its context, when the check fails, and `:tls-failure` for anything else of TLS: a handshake or a message that fails, a peer that does not speak TLS, and a certificate or a key that cannot be read, which has the `:file` in its context.
- **HTTP.** `request-http` accepts URLs of `https://`, with port 443 when it is left out, and `:trust` in the request. `serve-http` takes `(table :tls (table :certificate path :key path))` in its options and speaks TLS on each connection that it accepts. A server that cannot read its certificate or its key is a defect, so the fiber of the connection ends with the error, which nobody receives. The other failures of TLS close the connection, as a request that is not HTTP does. The `http` plugin does not require `tls`, so that a program that embeds Istle without it still has HTTP; there, a URL of `https://` is a fault.
- **Left out.** TLS before 1.2, certificates of clients, ALPN, resuming sessions, several certificates chosen by name in a server, reloading a certificate and starting TLS in the middle of a conversation.

**Consequences.**

- Building Istle needs OpenSSL installed, and a program that embeds it and leaves out the `tls` plugin does not.
- A server reads its certificate and its key at each connection.
- A body read until the end of a connection may arrive cut short without an error, as over TCP.

## ADR-030 — Child processes: streams, a status, and asking again

**Status:** Accepted

**Context.** Programs that work with the system need to start other programs, give them input, read what they write and learn how they ended. A child is not a stream: it has three, and an end of its own. The event loop only watches descriptors (ADR-017), and the core performs no I/O (ADR-001). The usual way to learn that a child ended is the signal `SIGCHLD`, which belongs to the whole process and therefore to whoever embeds Istle.

**Decision.** The new `system` plugin, written in C, offers `start-process`, `wait-process`, `stop-process` and `environment-variable`. The `istle` executable always loads it.

- **Starting.** `(start-process program arguments options)` starts the program with `posix_spawnp`, with no shell, so nothing in the arguments is interpreted. A program without `/` is searched in the `PATH` of the process. The arguments are a list or a vector of strings, and the options a table with `:directory`, where the child starts, and `:environment`, a table of strings that replaces the environment of the child; by default it inherits both.
- **Streams.** It gives a table with `:input`, a stream that writes to the child, `:output` and `:error`, streams that read from it, each over a pipe of its own, and `:process`, a resource. Writing to a child that closed its input gives `:write-failed`, never `SIGPIPE`, without changing how the process handles signals.
- **Ending.** `(wait-process process)` pauses the fiber until the child ends and gives its exit status, an integer, or 128 plus the number of the signal that ended it, as shells do. A status other than 0 is not an error. `(stop-process process)` sends `SIGTERM`, and `(stop-process process :force)` sends `SIGKILL`; neither waits. A child that has ended is left alone.
- **Learning that it ended.** `wait-process` asks with `waitpid` and `WNOHANG`, and pauses between tries for times that grow from 1 ms to 50 ms. No handler of `SIGCHLD` is installed, and no descriptor of the child is watched for that, since a child may close its streams or hand them to others.
- **Left behind.** A process that nothing refers to anymore is not stopped: its streams close as any other, and it is reaped when it ends, by the next call to one of these functions, from a list shared by the whole process.
- **Environment.** `(environment-variable name)` gives the value of a variable, or `nil`. A program cannot change the environment of its process, which other threads may read; it gives one to a child instead.
- **Errors.** As in `files`: a program or a directory that does not exist gives `:not-found`, one that cannot be run `:permission-denied`, and anything else that keeps it from starting `:start-failed`. A null byte in a path gives `:invalid-path`, and one in an argument or a variable `:invalid-argument`.
- **Platforms.** POSIX only, on Linux and macOS. The ABI stays at 3.

A handler of `SIGCHLD` that writes to a pipe would wake the fiber at once, but a library must not take a signal of the whole process. A descriptor for the process, `pidfd` on Linux or `kqueue` on macOS, would do the same without signals, at the cost of two ways of doing it and a change to the event loop.

**Consequences.**

- A fiber learns that its child ended up to 50 ms late.
- A child left behind that has not ended stays a zombie until another call to a function of processes, or until the program ends.
- A child receives no terminal of its own, and the output and the errors cannot be joined into one stream.

## ADR-031 — Text case and dates: ASCII, and UTC with fixed offsets

**Status:** Accepted

**Context.** Programs show text and time to people and read them back from people and other programs: headers and keywords in either case, values with spaces around them, timestamps in logs and in JSON. ADR-023 left case, trimming and replacing for a need, and the `clock` plugin gives the time only as milliseconds since 1970 (ADR-020). Case in all of Unicode needs tables of thousands of characters, and the time of a place needs the database of time zones, which the system keeps in files and which changes several times a year.

**Decision.**

- **Text.** The `text` plugin gains `upper-case`, `lower-case`, `trim` and `replace`, in C. They accept strings and buffers and give the type that they receive, as in ADR-023.
- **Case is ASCII only.** `upper-case` and `lower-case` change the letters from `a` to `z` and from `A` to `Z`, and leave every other byte as it is: `(upper-case "é")` is `"é"`. That serves names of headers, keywords and identifiers, and never breaks a character of UTF-8.
- **Trimming.** `trim` takes the ASCII white space, space, tab, line feed, carriage return, form feed and vertical tab, from both ends.
- **Replacing.** `(replace text piece replacement)` replaces every piece, from left to right and without overlaps. The three must be of the same type, and an empty piece is a fault, as an empty separator is in `split`.
- **Dates.** The new `dates` plugin, written in Istle over `prelude` and `text`, offers `date-of`, `time-of` and `date-text`. A time is the integer of milliseconds since the start of 1970, in UTC, that `current-time` gives.
  - `(date-of time offset)` gives a table with `:year`, `:month`, `:day`, `:hour`, `:minute`, `:second`, `:millisecond`, `:weekday`, a keyword from `:monday` to `:sunday`, and `:offset`.
  - `(time-of date)` does the reverse, from such a table or from text in the profile of ISO 8601 of RFC 3339, such as `"2026-12-16T09:07:18.5-03:00"`.
  - `(date-text time offset)` writes that text, always with milliseconds, and with `Z` for an offset of zero.
- **Calendar and offsets.** The Gregorian calendar, extended back before 1582, and years from 0 to 9999, the ones that the text can write. The offset is a fixed number of minutes from UTC, from -1439 to 1439, optional and 0 by default: -180 is the time of Brasília. There are no named time zones, no local time of the system and no leap seconds, as in the time of POSIX.
- **What fails how.** As in ADR-023: text that is not a date, or names a date that does not exist, gives an error of the kind `:invalid-date`, with the `:text` in its context, because text comes from outside the program. A table with a field out of its range, a field that is not an integer, an offset out of range and a time whose date falls outside the years 0 to 9999 are faults, because the program computed them.

Named time zones could come from the files of the system, but they would put I/O in a plugin of pure computation and give different answers on different machines. A plugin in C would be faster, but the dates are a few dozen lines of arithmetic over `quotient` and `remainder`.

**Consequences.**

- `(upper-case "café")` gives `"CAFé"`: a program that shows names to people in another case needs a plugin of Unicode.
- A program that shows the local time asks the user for the offset, and has to change it itself when summer time starts or ends.
- `time-of` keeps milliseconds and drops the digits after them, and refuses a second 60.
- The format of dates of HTTP and email, as `Wed, 16 Dec 2026 12:07:18 GMT`, waits for a need.

## ADR-032 — Local names: frames of slots, resolved once after expansion

**Status:** Accepted

**Context.** The evaluator finds a name by walking the frames of its scope, one frame for each name, and compares the name in each (ADR-016). A global name walks all the local frames before it reaches the symbol. Each call of a function, each `let` and each turn of a `loop` allocates a frame for each of its names. *Istle Benchmarks* names finding local names by their position, decided once, as cheaper than bytecode. Code is data (principle 4) and macros make code before it runs (ADR-009), so the position can only be decided after expansion.

**Decision.**

- **Frames.** A frame holds the values of all the parameters of a call, or of all the names of one turn of a `loop`. Each name of a `let`, and of the start of a `loop`, has a frame of its own, made once its value is known: a function made in that value keeps the frames before it, and would otherwise keep the frame that holds it, a cycle that reference counting never frees (ADR-005). When the names at the start of a `loop` are all bound, they go into a single frame, as each turn gives. A frame's parent is that of the form around it, and a function keeps the frame where it was made, as before.
- **Resolution.** After a whole top-level form is expanded, and before it runs, the core makes a resolved copy of it. Each name that a `function`, `let` or `loop` binds becomes, where it is used, a reference to its place: how many frames out, and which slot. Every other name stays its symbol, which is global, so it is found without walking frames.
- **Programs never see resolved code.** The copy is internal to the evaluator. What `quote` and `template` give, what `expand` gives, and the arguments of macros are the forms as read and expanded, which resolution does not change. A form that resolution does not understand, such as a `let` without a list of names, is copied as it is, and faults when it runs, with the same message as now.
- **Order of `let`.** A name of a `let` sees those before it in the same `let`. A name bound twice in the same form refers to the last binding before the use.
- **Faults.** A name that is neither local nor defined still faults when it runs, as `undefined name`, so a program may use a global that a later top-level form defines.

The evaluator could instead cache the position in each node of the code, but code nodes are values that a program can hold, and a macro can put the same list in code and in data. A pass that resolves every function when `function` runs would repeat the work at each closure.

**Consequences.**

- A call and a turn of a `loop` allocate one frame, whatever the number of names, unless ADR-078 keeps the names on the stack, and a global name costs no walk through local frames. A `let` still allocates a frame for each name.
- Each top-level form is copied once before it runs; code written in a REPL or read from a module is resolved the same way.
- The resolved copy is a first step that bytecode could replace (ADR-016), as it already decides where each name lives.
- The C stack is used by resolution as by expansion, with the same limit of nesting.
- A name is at most 65,534 frames out, and a form binds at most 65,535 names: a `let` with more names than that is a fault, before it runs.

## ADR-033 — Execution: bytecode from the resolved copy, with the code tree as the oracle

**Status:** Accepted

**Context.** After P26, the evaluator takes two thirds or more of the time of code that calls functions, and Istle is six to seven times slower than Janet there (*Istle Benchmarks*). What is left is the cost of walking the code tree itself: an activation pushed and popped for each expression, and the form looked at again each time it runs. ADR-016 left bytecode for when measurements asked for it, and the resolved copy of ADR-032 already decides where each name lives. A tree compiled into closures was the other option, but its closures call each other on the C stack, and a fiber could no longer pause in the middle of an expression.

**Decision.**

- **Bytecode.** After a top-level form is expanded and resolved (ADR-032), the core compiles it, with every `function` and `macro` inside it, into bytecode, once. Code written in a REPL or read from a module is compiled the same way. A function made by `function` shares the bytecode of its form, and keeps its parameters and body as before.
- **The machine.** A virtual machine with a stack of operands runs it. Each fiber keeps, on the heap, a frame for each call in progress, with its place in the bytecode, and the values of the expressions in progress on one stack. Pausing a fiber is still not taking its next step. The frames of names are those of ADR-032.
- **Internal.** Bytecode lives only in memory: there is no format in files and no cache on disk, and neither programs nor plugins see it, so `include/istle.h` does not change and the format can change freely. What `quote`, `template` and `expand` give, and the arguments of macros, are the forms as before.
- **Nothing visible changes.** Faults have the same messages and positions. A form that the tree walker faulted on when it ran, such as an `if` with four operands, compiles into an instruction that faults with the same message when it runs, so code that never runs never faults.
- **Depth.** Up to 100,000 calls nest in a fiber, unless the embedder sets another limit (ADR-055); going past that is a fault, as before. The expressions inside a call no longer count, since they take no frame.
- **The oracle.** The tree walker of ADR-016 stays in the core as the reference for the machine. It is compiled only into the builds of `make test`, `make stress` and `make fuzz`, with `CORE_ORACLE`, and there `ISTLE_EVALUATOR=tree` makes a context use it. The `istle` of `make` has only the machine, and programs and plugins never choose. The tests run on both, and the fuzzer compares them.
- **Kept from ADR-016.** The stack of each fiber is on the heap, tail calls replace the frame of the caller (ADR-012), and functions in C can only pause by naming the function that goes on.

**Consequences.**

- A call takes one frame instead of an activation for each expression, and a form is looked at once, when it is compiled.
- The core has a compiler, and code has two representations: the forms, which programs see, and the bytecode, which only the machine sees.
- The compiler separates looking at a form from writing its instructions, so that an intermediate representation with optimizations, such as moving a local value at its last use, can go between them in the phase on memory, which the oracle checks too.
- Each special form exists twice, in the compiler and in the tree walker, as long as the oracle stays. A later ADR can take the oracle out.
- The environment is read by the core only in the builds with the oracle.

## ADR-034 — Memory: an intermediate tree with last uses, and pools kept by the context

**Status:** Accepted

**Context.** After P27, allocation is the largest part of the time that the machine does not take, in every benchmark, and in `calls`, `loop` and `fibers` most of it is the frame of each call and each turn of a loop (*Istle Benchmarks*). In `collections`, an update in a loop never finds a single reference, since the name still holds the value while the update runs, so ADR-005 and ADR-013 copy the path every time. ADR-033 left room for an intermediate representation between looking at a form and writing its instructions. Freeing an object does not reach the context, so nothing that the context keeps can take it back.

**Decision.**

- **An intermediate tree.** The compiler looks at each top-level form, expanded and resolved (ADR-032), and makes a tree with a node for each expression, whose special forms are already recognised and whose local names already know which binding they refer to. Passes go through the tree, and only then are the instructions written. Each `function` and `macro` is written as soon as it has been looked at, and its tree freed, so only the trees of the codes around the one being looked at are kept. A linear form, or one of single assignments, is left out: the tree is the least change from the compiler of P27, and enough for what this phase does.
- **Last uses.** A pass finds, for each local name, the uses after which nothing in the same call reads its binding again, and there the machine takes the value out of its frame instead of copying it, leaving nil. A name read by a `function` made in its scope is never taken, since the function may read it later; nor is a name bound outside a `loop` and read in its body, which runs again. An update in a loop then finds a single reference, and reuses its nodes in place (ADR-005).
- **Direct calls to the functions of the core.** A call whose name was, when the form was compiled, a global that holds a function of the core keeps that function in its code. Each time it runs, it checks that the global still holds it, and then calls it without putting it on the stack or checking its arguments. A program that defines the name again is called the usual way, so nothing changes for it. Folding constants is left out: no benchmark gains from it, and names can be defined again.
- **Pools.** Each context keeps a pool for each size of small object of the core, in steps of 16 bytes up to 256: frames, nodes of lists, functions, strings, vectors, tables and their nodes. An object freed in that context goes back to its pool, and one of its size comes from there first. Each pool keeps at most 256 objects, and frees the others, so that the pools add little to the peak of memory. Ending the context frees them all. What plugins allocate through `istle_allocate` is not pooled. ADR-070 raises both limits.
- **The context reaches release.** Releasing a value takes the context, so that the object goes back to the pool of the context it lives in. Code that has no context at hand gives none, and the object is freed as before. `include/istle.h` does not change.
- **Nothing visible changes.** Taking a value at its last use, the direct calls and the pools give the same output, messages and positions as before. The tree walker does none of them, and stays the oracle (ADR-033).

**Consequences.**

- A frame, a function or a node of a list that a call or a turn of a loop makes usually comes from a pool, without `malloc`.
- Updating a vector or a table held by a name in a loop no longer copies the path to the element.
- A context keeps up to 256 freed objects of each size until it ends.
- With AddressSanitizer, an object in a pool is marked as unusable, so that using it after it was freed is still found.
- The compiler is two steps instead of one, and the tree is one more representation of code, which only the compiler sees.

## ADR-035 — Fibers: a limit for waiting, and cancelling

**Status:** Accepted

**Context.** A fiber that reads from a stream without a limit of its own, such as standard input or a pipe, or that waits for a channel, can wait forever, and so can whoever waits for it. ADR-020 left out a limit for `wait`, because it needed a decision on the fiber left behind, and ADR-017 left out cancelling a fiber. Fibers run on a single thread (ADR-008), so the fiber to cancel is never running while another one asks: it is ready, paused, or inside a function in C that runs the others.

**Decision.**

- **A limit for `wait`.** `(wait fiber limit)` receives an optional limit in milliseconds, an integer from 0 on. If the fiber has not ended when it runs out, `wait` gives an error of the kind `:timed-out`, and the fiber goes on: the program decides whether to cancel it. A limit of 0 only checks, without pausing. A negative limit is a fault.
- **Time.** The core counts the limit with the clock of the event loop (ADR-020), as it does for any other wait. Without an event loop it has no clock, so a limit other than 0 is then a fault.
- **Cancelling.** `(cancel fiber)` ends the fiber and gives `nil`. Its value is an error of the kind `:cancelled`, which `wait` gives to whoever waits for it, and which is never a fault for having nobody to receive it: whoever cancelled already knows. Cancelling a fiber that has ended does nothing. A fiber that cancels itself is a fault: it can return instead.
- **What it frees.** The fiber leaves whatever it waits for: a stream, a descriptor, a time, a channel or another fiber. A value that it was sending and nobody took leaves the channel, without a fault. What it was evaluating is dropped, so a resource that only it referred to is released as any other. The fibers it started go on, since fibers have no parent.
- **Functions in C.** A fiber paused by `istle_pause` never calls its `next`, and the arguments kept for it are released. A fiber inside a function in C that runs the others with `istle_wait_for` is cancelled when that function returns, as soon as the fiber pauses or its turn ends. The ABI stays at 3, with no new status.
- **In the core.** `cancel` and the limit of `wait` are functions of the core, next to `start`, `wait` and `pause`.

A limit for every function that pauses, or a `within` that runs any code with a limit, would serve more programs at once. Waiting for a fiber with a limit and cancelling it does the same from two functions, and leaves each wait as it is.

**Consequences.**

- `send` and `receive` have limits of their own since ADR-039.
- A program can stop a read that stalls by reading in a fiber of its own, waiting for it with a limit, and cancelling it.
- Code that is cancelled runs nothing more: a stream it was writing to can keep half of what it wrote, and what it held is closed only when nothing else refers to it. Code that runs when a fiber is cancelled waits for a need.
- An error left in a fiber that was waiting for a cancelled one is still a fault if nobody else can receive it.
- A fiber inside a function in C that waits goes on until that function returns, however long that takes.

## ADR-036 — Randomness: generators that repeat a sequence

**Status:** Accepted

**Context.** Tests and simulations need random values that they can repeat, and programs need to shuffle a sequence. ADR-021 gives values only from the operating system, which nobody can predict or repeat, and each one takes a call to it.

**Decision.**

- **Generators.** `(random-generator seed)` gives a resource whose state changes with each value it gives (ADR-015), written `<random-generator>`. The seed is any integer.
- **Algorithm.** xoshiro256\*\*, whose state of 256 bits is filled from the seed by SplitMix64. Both are small, in the public domain, and written in C with no dependency.
- **A fixed sequence.** A seed gives the same sequence of values on every platform and in every version, so that tests can depend on it. Only an ADR changes it. Bytes are taken from each number in little-endian order, whatever the machine.
- **Where it goes.** `random-integer`, `random-float` and `random-buffer` receive a generator as an optional last argument. Without one, their values still come from the operating system. A generator is never good enough for passwords and keys, and *Istle Reference* says so.
- **Shuffling.** `(shuffle sequence)` gives the elements in a random order, with Fisher–Yates, and also receives a generator as an optional last argument. It gives a sequence of the same type it receives, as `sort` does. It is written in Istle on `random-integer`, as the plugin API cannot make lists.

**Consequences.**

- A program tests code that uses random values by giving it a generator with a known seed.
- A generator gives millions of values without calling the operating system.
- Changing the algorithm breaks the tests of programs that depend on a sequence, so it needs a new ADR.
- Fibers that share a generator take values from the same sequence in the order in which they run.

## ADR-037 — Files: reaching the disk, positions and locks

**Status:** Accepted

**Context.** A program that accepts data, such as a database or a log, must know when what it wrote survives a loss of power, read and write at any place of a file, drop a record that was cut short, and keep a second program from writing to the same file. Streams (ADR-007) only go forward. Waiting for the disk blocks the thread for milliseconds, and no descriptor says when it is over.

**Decision.** The `files` plugin gains `persist-file`, `persist-directory`, `read-at`, `write-at`, `resize-file` and `lock-file`, and `open-file` gains the modes `:create` and `:update`.

- **Reaching the disk.** `(persist-file file)` pauses the fiber until everything written to the file so far is on the disk, and gives `nil`. `(persist-directory path)` does the same for the names in a directory, which creating, renaming and deleting change. Each trip to the disk runs in a thread of its own, which wakes the fiber by closing a pipe, as the lookup of names does (ADR-022). The thread never touches a context or a value.
- **How much it promises.** On macOS `fsync` only hands the data to the disk, which can still lose it, so the plugin asks for `F_FULLFSYNC`, which is slower, and uses `fsync` only where the file system does not know it. On Linux it is `fsync`.
- **Many fibers.** An open file has at most one trip in progress. Fibers that ask meanwhile share the next one, which starts after all of their writes. A trip already in progress may have missed them, so it does not count.
- **Failures last.** When a trip fails, every later `persist-file` of that open file gives the same `:persist-failed`, until the program opens it again. The system may drop what it could not write and then report success, so trying again proves nothing. Failing to start a trip, as without descriptors left, does not last.
- **Modes.** `:create` creates a file to write, and gives `:already-exists` if there is one. `:update` opens a file that exists to read and write, and removes nothing.
- **Positions.** `(read-at file position count)` gives up to that many bytes, fewer only at the end of the file, and `nil` when there are none. `(write-at file position buffer)` writes the whole buffer. Both take the position as an argument and leave that of the stream alone, so fibers that share a file do not disturb each other. `write-at` on a file open with `:append` is a fault, since Linux ignores the position there.
- **Size.** `(resize-file file size)` cuts the file, or fills it with zeros up to the size.
- **Locks.** `(lock-file file)` takes an exclusive lock with `flock`, and gives `nil`, or `:already-locked` at once. The lock ends when the file is closed or the program ends. It only holds between programs that ask for it.
- **Platforms.** Linux and macOS. The ABI stays at 3.

A function that moves the position of a stream would need fewer names, but fibers that share the file would read from the wrong place. A lock with `fcntl` belongs to the process, which loses it when it closes any other descriptor of the same file.

**Consequences.**

- Many small writes, each one persisted by its own fiber, cost a few trips to the disk instead of one each.
- Closing a file while a fiber waits for `persist-file` is a fault in that fiber, as with any stream, unless the trip had already ended.
- A fiber that is cancelled leaves its trip to end in its thread, which keeps a descriptor until then.
- Reading and writing files still run on the main thread, so a slow disk holds back the other fibers. Only waiting for the disk leaves it.
- A new file survives a loss of power only after both `persist-file` and `persist-directory` on its directory.
- Some network file systems do not support locks, or keep them only within one machine.

## ADR-038 — Binary data: formats as values, and checksums

**Status:** Accepted

**Context.** Protocols, file formats and logs keep numbers and text in bytes at fixed places. Istle reads one byte of a buffer at a time and has no operations on bits, so a program can neither write an integer of 32 bits nor read a float, nor notice that a record was damaged. The bytes come from outside the program, and may be cut short, corrupted or made to do harm.

**Decision.** The `binary` plugin, written in C and always loaded by the `istle` executable, offers `parse-binary`, `binary-of`, `binary-size` and `checksum`.

- **Formats are data.** A format is a vector of names, which are keywords, each followed by its type, such as `[:count :unsigned-16 :name [:string 8]]`. The same format reads a table from a buffer and writes a buffer from a table. It needs no new syntax, and a program can build one. It is checked at each call.
- **Numbers.** Integers with and without sign of 8, 16, 32 and 64 bits, and floats of 32 and 64, in big-endian order. The suffix `-little` gives the other order to those of more than a byte, so that a format can mix both. Big-endian is the order of network protocols, and the bytes of unsigned integers then sort as their values do, which helps indexes.
- **Compound types.** `[:buffer size]`, `[:string size]`, with the size in bytes, `[:repeat count type]`, which gives a vector, and `[:record format]`, which gives a table. A size or a count is an integer or the name of an earlier field of the same format that holds an integer.
- **Sizes fill themselves in.** `binary-of` writes the fields that others use as their size from the real ones. A table that has another value there is a fault, so a table that was read can be written back as it is.
- **The end of a value.** `parse-binary` starts at an optional position and ignores what follows the value. `binary-size` gives how many bytes a value takes, which leads to the next one, or how many any value takes when the format has a fixed size. Giving the value and its end together would complicate every use.
- **Errors.** Bytes that end too soon give `:incomplete-binary`, so that a program can read more or cut a log back. Bytes that stand for no value of Istle give `:invalid-binary`: text that is not UTF-8, an unsigned integer beyond 64 bits with sign, a float that is infinite or not a number, and a negative size. Both have the `:position` in their context.
- **Faults.** A malformed format, a missing field and a value that its type cannot hold are faults, because the program made them (ADR-014).
- **Sizes from outside.** A size is compared with the bytes left before anything is allocated. `:repeat` refuses a type that can take no bytes at all, since then the bytes would not limit how many elements a count asks for.
- **Checksum.** `(checksum buffer previous)` gives the CRC-32C of a buffer as an integer, and goes on from the one of earlier pieces. It is kept apart from formats, so that the program decides which bytes it covers. It is made for finding damage in storage, and needs little code. The CRC-32 of gzip and PNG finds somewhat fewer errors, and xxHash is faster but promises nothing about short bursts of errors.

One function for each type and position would be simpler in C, but each program would compute positions by hand, twice: to read and to write.

**Consequences.**

- The name of a field that holds a size appears twice in a format, and the size must come before what it measures.
- Fields of less than a byte, optional fields, variants chosen by another field, integers of variable length and alignment wait for a need.
- A matrix whose rows have a size read from the bytes cannot be a `:repeat` inside another; a program reads its elements as one `:repeat`.
- Writing a float in 32 bits rounds it, so it may not read back as the same one.
- A checksum protects from accidents, not from someone who changes the bytes on purpose, who can compute it again.
- If measurements show that checking the format at each call costs too much, a prepared format can come later without changing programs.

## ADR-039 — Waiting: timers that repeat, limits for channels and many channels at once

**Status:** Accepted

**Context.** A program that does something every so often had to write its own loop over `sleep` (ADR-020), and one that adds the interval after each round drifts. ADR-025 left `send` and `receive` without a limit of time, and a fiber could wait for only one channel. ADR-035 gave a way around it, a fiber for each wait that another one cancels, but a value can arrive just before it is cancelled. An event store needs all three: a fiber that waits for work, for the time to write to the disk and for the order to stop.

**Decision.**

- **Repeating.** `(every milliseconds action)`, in the `clock` plugin and written in Istle, calls the action, a function without arguments, again and again in the fiber that calls it. `start` puts it in a fiber of its own, and `cancel` ends that one. It ends with the first error that the action gives, and gives that error. An interval below 1 is a fault.
- **Its times.** The first call comes after one interval. The times are counted from the start, so they never drift, and those that pass while the action runs are skipped, so a slow action does not cause a burst of calls.
- **Limits.** `(send channel value limit)` and `(receive channel limit)` receive an optional limit in milliseconds, with the rules of `wait` (ADR-035): when it runs out, they give an error of the kind `:timed-out`; 0 only tries, without pausing; a negative one is a fault, and so is one above 0 that would have to wait without an event loop. A value that `send` gave up on leaves the channel. With 0, `send` to a channel without room works only if a fiber already waits to receive.
- **Many channels.** `(receive-any channels limit)`, in the core, receives from the first channel of a list or a vector that has something, or waits for all of them at once. It gives a vector with the channel and the value. The limit is optional, and gives the error itself, not in a vector. An empty sequence is a fault.
- **Closed channels.** In `receive-any`, a channel that is closed and empty counts as having something: the error of the kind `:closed`. Closing a channel can therefore tell any number of fibers to stop.
- **Order.** When several channels have something, the first in the sequence wins, always. A program gives priority by the order.
- **Handing over.** `send` gives the value straight to the fiber that has waited the longest, which goes on at its next turn, and `send` does not pause then. Before, the value stayed in the channel until that fiber ran, so another one could take it first, or it could be left there with others still waiting if that fiber was cancelled. A fiber that is cancelled before it goes on gives the value back, to the next one that waits or to the front of the channel, even above the capacity.
- **ABI.** It stays at 3, and plugins still cannot use channels.

A timer could have been a channel of ticks or a resource of its own. An action that sends makes the first out of `every`, and the second could not be waited for along with channels. Choosing at random between channels, as Go does, starves none of them, but makes programs harder to test and gives no priority.

**Consequences.**

- A channel that always has values keeps `receive-any` from reaching those after it. A program that needs fairness changes the order by itself.
- `try` does not see an error inside the vector of `receive-any`, so a program checks the value with `error?`.
- An action that takes longer than its interval runs at most once for each interval that ends after it, and other fibers always run in between.
- Waiting to send to several channels, and waiting for fibers or streams along with channels, wait for a need. A fiber that waits for one of those and sends what it gets to a channel does the same.
- Values given back by several fibers cancelled at once can change places among themselves.

## ADR-040 — Event store: one log, and events that are on the disk before anybody sees them

**Status:** Superseded in part by ADR-043, which replaces opening a store and finding damage before the end of the log, and by ADR-046, which lets old events be deleted. The rest holds

**Context.** A program with event sourcing keeps what happened to each entity, in order, instead of its last state. It must know that an event it accepted survives a loss of power, that two fibers did not decide on the same state, and it must hear of new events without missing any. ADR-037, ADR-038 and ADR-039 gave the parts. The format on disk outlives any version of the code, so it is the choice that is hardest to reverse.

**Decision.** `projects/event-store/` holds a module written in Istle (ADR-027), which programs copy and load with `use`. It is neither a plugin nor part of `istle`, and its tests run in `make test`.

- **Names.** The events of one entity are a *history*, not a stream, which in Istle is always input and output (ADR-007). The `:version` of an event is its place in the history, and its `:position` the one in the whole log, both from 1 on. So 0 stands for nothing yet, both when reading after an event and when expecting a version.
- **Expected version.** `append-events` receives the version that the history must have, or `:any`. Another version gives `:wrong-version`, and nothing is written. That error waits until the events that made it wrong are on the disk, so that whoever tries again reads them.
- **All or none.** Each call writes one record with all of its events, so a loss of power never leaves half of them.
- **On the disk first.** `append-events` gives its answer only once its events are on the disk, and nobody reads an event before that. There is no faster and less safe mode. One fiber makes the trips to the disk, one at a time, and the events written during one share the next.
- **A disk that fails.** After a failure, the store refuses new events until it is opened again, since what the disk has is not known (ADR-037). What was confirmed can still be read.
- **The file.** A store is a directory with one log, named after the position of its first event in twenty digits, so that a log in several segments can come later without changing the format. All numbers are big-endian (ADR-038).
  - The header has 24 bytes: `ISTLELOG`, the version of the format in 32 bits, now 1, the first position in 64, and the CRC-32C of these 20 bytes.
  - A record starts with the bytes 245, `I`, `S`, `T`. The CRC-32C of the rest comes next, then the size of the body in 32 bits, and the body: the position and the version of its first event in 64 bits each, the time in 64, the history with its size in 16, the count of events in 32, and for each event its type, with its size in 16, and its data, with its size in 32.
  - The byte 245 never appears in UTF-8, so a search for the next record rarely stops inside text.
- **Opening.** The store locks the file, reads every record, and builds its index in memory. A damaged record with no whole one after it is what a loss of power leaves, and is cut off. With a whole one after it, or with a position or a version out of order, it gives `:damaged-log` and changes nothing.
- **Following.** `follow-events` calls an action with each event, in the fiber that calls it, as `every` does with time (ADR-039). It reads from the log, never from a queue in memory.

A server would let programs in other languages use the store, but can be written over the module. A channel for each follower would either grow without limit or let a slow follower hold back those that write.

**Consequences.**

- Opening takes as long as reading the whole log, and the index takes memory for every event.
- A last record that was confirmed and damaged later is cut off without a word, because it cannot be told from one that was never complete.
- A loss of power can write records that were on their way out of order, and leave a damaged one before a whole one. None of them was confirmed, but the store cannot know, and refuses to open until a person looks.
- One fiber that appends one event at a time waits for the disk at each one. Programs write fast with many fibers, or with many events in a call.
- An event of a fiber that was cancelled while it waited is still in the store.
- A program that stops between an event and its confirmation does not know whether it was kept. The expected version makes trying again safe.
- The store sees only its own program: the lock keeps any other one out, even to read.

## ADR-041 — Faults on purpose: `fault`, and assertions

**Status:** Accepted

**Context.** ADR-014 separates errors from faults, but only code in C could give a fault. A function in Istle that received a wrong argument discarded an error on purpose, so the message said `uncaught error` and pointed to the line of the module that refused, not to the program that was wrong. Programs also had no way to state what they take for granted.

**Decision.**

- **`fault`.** `(fault message)`, a function of the core, ends the program with a fault that has this message, a string. Nothing can intercept it, as any other fault, so it has no kind and no context, which nobody could read.
- **Where it points.** When a module calls it, the fault points to the innermost call in progress that came from outside that module, and the calls inside the module are left out of the list, as those of plugins are (ADR-018). In a program, or when no such call is in progress, it points to itself. Only modules have an outside: a function of the program that a module calls is still the program.
- **`:here`.** `(fault message :here)` points to itself and lists every call, for a module that finds a defect of its own.
- **`assert`.** `(assert condition message)` is a macro of the prelude that faults with `:here` when the condition gives `false`, `nil` or an error. An error counts as true (ADR-014), so an assertion that let it pass would lose it without a word. The message is optional, and defaults to the code of the condition, followed since ADR-042 by the values that a comparison compared. No option turns assertions off.
- **Names in text.** The private names of a module (ADR-027) are written without their number, by `print` and `text-of` too, so that the code in an assertion reads as its source does.
- **Uses.** The event store (ADR-040) and the plugins `dates` and `http` use `fault` where they discarded an error.

Pointing always to the `fault` itself would need no rule, but would show the user of a module the code that is right first. A form with a kind and a context, like an error, would suggest that something can read them.

**Consequences.**

- A fault that a module gives by mistake, blaming its caller for a defect of its own, hides where the module is wrong. `:here` and `assert` are for those.
- A tail call replaces its caller (ADR-012). Each call in progress remembers the latest call from another source that it replaced, so the place in the program is not lost, at the cost of a comparison in each tail call.
- Two private names of different modules can look the same when printed, and are still different.
- `assert` needs `text-of`, of the `text` plugin. An embedder that loads the prelude without it can use everything else.
- The ABI does not change: code in C already had `istle_fault`.

## ADR-042 — Tests: a command, and a fresh context for each test

**Status:** Accepted

**Context.** ADR-041 gave programs `assert`, but a failed assertion is a fault, which ends the program: a file of assertions stops at the first one that fails, and nothing in Istle can go on after it, or check that a fault happens. The tests of the event store (ADR-040) printed values, for a shell script to compare with a file written by hand.

**Decision.** The `istle` executable runs tests: `istle test file.ist ...`. The word `test` as the first argument is taken; a program in a file with that name runs as `./test`.

- **Writing.** `(test name body...)` and `(test-fault name text body...)` are macros that define a test each. They exist only under `istle test`, so programs have no new names, and a file of tests is not a program.
- **Isolation.** The file is evaluated once to learn the names of its tests, then once more for each test, in a new context that runs only that one. A fault ends a context, not the command, and no test sees what another did.
- **Passing.** A test passes when its body ends with any value but an error, and the fibers left end too. An error, a fault, in any fiber, and `exit` make it fail.
- **Faults.** `test-fault` passes only when the test ends in a fault whose message, as a program would show it, contains the text. The message has the place, so a test can check that a module blames its caller.
- **Names.** Two tests of a file cannot have the same name, which is a fault. The name and the body are ordinary code, so a function can define tests in a loop.
- **Output.** Only the failures show, then a line with the counts. The status is 0 when nothing failed, 1 when something did and 2 for a wrong command line. A file that cannot be read, that faults when evaluated or that has no tests is a failure, and the command goes on with the next file.
- **Values in `assert`.** Without a message, an assertion on `=`, `<`, `>`, `<=` or `>=` with two arguments shows what each one gave: `assertion failed: (= (add 1 2) 4): got 3 and 4`. This holds in every program.

A module of tests in Istle would need a process for each test, as nothing in Istle can intercept a fault, and would not know which `istle` runs it. An `assert-equal` would show the values too, but adds a name that says what `assert` already does.

**Consequences.**

- The top level of a file runs once more than it has tests, so slow work there costs more than in a test.
- A test that never ends, such as one that leaves a server open, stops the command there.
- A test that faults does not reach the code that would clean up after it, and files stay behind.
- What a test prints shows among the failures.
- A comparison in `assert` is evaluated by the code of the macro, so a fault in the comparison itself, such as one between a string and a number, points to the `assert`.
- The two macros call a function, `register-test`, which is a global under `istle test` too. It belongs to the command, and programs do not use it.
- `core/` and the ABI do not change: the command uses what any embedder has.

## ADR-043 — Event store in segments: indexes that can always be made again

**Status:** Superseded in part by ADR-046, which moves the lock of the store when its first segment is deleted, and lets the log start after position 1. The rest holds

**Context.** Opening a store of ADR-040 reads its whole log, about six seconds for each million of small events, and its index takes memory for every event. Both grow for as long as the store lives. ADR-040 named the log after the position of its first event so that it could be split later.

**Decision.** The log is split into segments, and each one that is closed has an index on disk. This replaces what ADR-040 says about opening a store, and about damage before the end of the log. Everything else there holds.

- **Segments.** The active segment, the last one, takes the new events. Once it has 16 MB or more, the next append opens another. A record is never split, so a segment can be larger. `(open-store path (table :segment-size bytes))` chooses another size for the segments to come. The format of the log does not change, and a store of ADR-040 is one with a single segment.
- **Changing segment.** Those that append wait until the active segment is whole on the disk, and then until the next one is there with its header. So only the last segment can end in a record cut short by a loss of power. Damage in any other is always `:damaged-log`.
- **The log is the truth.** An index only saves reading its segment. One that is missing, damaged or of another version is made again, without an error. It is written after the change of segment, by a fiber that lets others run, and nothing waits for it to reach the disk. If it cannot be written, its places stay in memory and the store goes on.
- **The index file.** It has the name of its segment, with `.index`. All numbers are big-endian (ADR-038).
  - The header has 56 bytes: `ISTLEIDX`, the version of the format in 32 bits, now 1, the first position, the count of events and the size of the log in 64 each, the count of histories in 32, the size of the entries in 64 and their CRC-32C in 32, and the CRC-32C of these 52 bytes. It is written last.
  - An entry for each history comes next: its name, with its size in 16 bits, how many events it had before the segment and how many it has there, in 64 bits each.
  - Then the place in the log of each event, in 64 bits: first in the order of the log, and once more history by history, in the order of the entries.
- **Places without a checksum.** A record has a checksum, its position, its history and its version, so a wrong place never gives a wrong event. It makes the store read the segment, and make the index again.
- **In memory.** For the closed segments, only the entries: which segments a history is in, from which version and how many events. The places are read from the index when events are.
- **Opening.** The store reads the entries of each index and the whole last segment. It checks that the segments follow each other and have their sizes, and that none is missing, but not the records of the closed ones.
- **Verifying.** `(verify-store store)` reads every event that is on the disk, lets other fibers run, and gives `nil` or `:damaged-log`. It changes nothing.
- **The lock** of the store is still that of its first segment.

Checking every record when opening would give up what the indexes gain. A checksum for the places would have to be computed over all of them to read one.

**Consequences.**

- Damage in a closed segment shows only when its events are read or the store is verified. Until then, the store takes new events after it.
- Opening takes as long as the last segment, and as the count of histories in each of the others. A store whose histories have one or two events each gains little, in time and in memory.
- Every 16 MB, those that append wait a few more trips to the disk.
- Making an index again reads its segment without letting other fibers run, for less than a second with the default size.
- An index takes 16 bytes for each event, besides the entries.
- The module of P34 knows only the first segment. If it opens a store with more, it appends events with repeated positions there, which this one then refuses as damage. It must not be used on them.

## ADR-044 — Patterns: names for the parts of a value

**Status:** Accepted

**Context.** Code that receives a vector or a table starts by naming its parts, with one `get` for each. The event store and the `http` plugin did it in dozens of places, often through a name such as `head` or `entry` that serves for nothing else. New syntax follows words over punctuation (ADR-002).

**Decision.** Where `let`, `loop`, `function` and `macro` take a name, they also take a pattern, written the way the value is created:

- **Vectors.** `[a b]` names the elements of a list or a vector. `(rest name)`, at the end, names the elements left, in a sequence of the same type.
- **Tables.** `(table :key name ...)` names the values of keys. A key is a keyword, a string, an integer or a boolean, never an expression.
- **Nesting.** A pattern can be wherever a name can, inside patterns too, except in `(rest name)`.
- **What is missing.** A part that the value does not have is `nil`, as `get` gives, and parts that the pattern does not name are ignored. The value itself must be of the right type: anything else, `nil` and errors included, is a fault.
- **Mistakes.** A pattern without names, or with the same name twice, is a fault when the form runs, and so is a parameter repeated in a pattern of the same function.
- **Loops.** `again` gives one value for each pattern, which is taken apart again at each turn.
- **Not in `define`,** which makes one global at a time.

Macro expansion takes the patterns out: the value gets a unique name, and a `let` names each part with a call of an internal function. So the resolution of names, the compiler, the machine and its oracle see only names, and `expand` shows the code without patterns. The names of the internal functions have a dot, which no source can write, so a program that hides `get` does not change what patterns do. Templates (ADR-009) give unique names to the names in their patterns.

A word of its own for tables, as in `(fields status body)`, would be shorter when names and keys are the same, but it would need another rule for the rest of the cases. A value for parts that are missing would be more syntax for what `or` does.

**Consequences.**

- Whoever can create a value can take it apart, with no new words.
- A vector shorter than its pattern goes on as `nil`. Asking for an exact shape is left to pattern matching.
- In a pattern, `table` and `rest` are words and not the functions, even where a program gives those names to something else.
- `(rest name)` copies the elements left of a vector, so a loop that takes one element of a long vector at a time copies it at each turn. On a list it costs nothing.
- A pattern costs what the `let` with a `get` for each part did.

## ADR-045 — Choosing by shape: `match`

**Status:** Accepted. ADR-075 adds patterns by type

**Context.** Code that receives values of several shapes chose between them with nested `if`, `type-of`, `error?` and `get`, and only then named the parts. The patterns of ADR-044 name parts but choose nothing: a part that is missing is `nil`, and a value of another type is a fault.

**Decision.** `(match value pattern result ...)` is a special form that evaluates the value once, tries the patterns in order, and gives the result of the first one that fits, with its names. The pairs are written one after the other, as in `let` and `table`.

- **Exact shapes.** `[a b]` fits only two elements, in a list or a vector, and `[a (rest others)]` one or more. `(table :key name)` needs the key, even if its value is `nil`, and ignores the others. `[]` fits an empty sequence and `(table)` any table.
- **Fixed values.** Keywords, strings, numbers, booleans and `nil` in a pattern fit what is equal to them (ADR-003), and `(or 4 6 9)` fits any of several. A symbol is always a new name, never a comparison.
- **Errors.** `(error kind message data)` takes an error apart, and the last two can be left out. A name alone fits errors too, as in `let`.
- **Conditions.** `(where pattern condition)`, only around the whole pattern, adds a condition that sees the names inside.
- **Mistakes.** A value that fits no pattern is a fault that shows it. So is a name alone before the last pattern, which is how someone who expects a comparison with a name would write it. As in ADR-044, a pattern written wrongly is a fault when the form runs.
- **Only in `match`.** `let`, `loop`, `function` and `macro` keep the patterns of ADR-044.

Macro expansion takes the form out. The value gets a unique name, and each pattern becomes an `if` that asks an internal function whether the value fits the pattern, given as data, and then a `let` that names the parts as ADR-044 does. The machine knows nothing of it, and the compiler and its oracle only report a `match` that was written wrongly.

A macro of the prelude could not make the names unique in templates (ADR-009), which must know what binds a name. Lists for the pairs, as in `(pattern result...)`, would allow several expressions in a result, but `do` does that already. Patterns as loose as those of `let` could not tell `[a]` from `[a b]`. `when`, for conditions, is already a macro with another meaning. Giving `nil` when nothing fits would hide a shape that nobody thought of.

**Consequences.**

- `match` can no longer be the name of anything else.
- The same pattern is stricter in `match` than in `let`.
- `error`, `or` and `where` are words in the patterns of `match`, even where a program gives those names to something else.
- Results are in tail position, so `again` and tail calls work in them.
- Patterns are tried one by one, and a pattern with `where` takes the value apart twice, once for the condition and once for the result.
- Nothing says which shapes a `match` leaves out until a value of one arrives.

## ADR-046 — Deleting old events: whole segments, and a start of the log on disk

**Status:** Accepted

**Context.** The log of an event store only grew. ADR-043 split it into files that can go away one at a time, but the versions of a history, its expected version and the lock of the store all depended on the first events being there.

**Decision.** `(delete-events store position)` deletes the closed segments whose events all have that position or an earlier one, and gives the position of the last event deleted so far, or 0. The active segment always stays.

- **Versions stay.** The events left keep their versions and positions, and a history without any goes on from its version. Starting again from 0 would let `append-events` accept a decision made on an old state.
- **Reading what was deleted.** `read-history`, `read-events` and `follow-events` give `:deleted-events` when the next event was deleted, with the `:after` from which there still are events. Starting from the first one left would give a wrong state without a word.
- **The start of the log.** A file named `start` says what was deleted. All numbers are big-endian (ADR-038).
  - The header has 40 bytes: `ISTLECUT`, the version of the format in 32 bits, now 1, the position of the last deleted event in 64, the count of histories in 32, the size of the entries in 64 and their CRC-32C in 32, and the CRC-32C of these 36 bytes.
  - An entry for each history with deleted events comes next: its name, with its size in 16 bits, and the version of its last deleted event in 64.
- **Order.** The file is written as `start.new`, reaches the disk and is renamed. Once the directory is on the disk too, the segments leave the store and their files are deleted, the oldest first. A loss of power leaves either the store as it was, or segments before the start, which the next opening deletes.
- **It cannot be made again.** Unlike an index, a `start` that is damaged, or missing when the first segment is not that of position 1, is `:damaged-log`, and nothing changes. A store that never deleted anything has no such file.
- **The lock** is that of the first segment left. It is taken before the change, and the one of a deleted segment is kept until its file is gone. Whoever opens a store looks again, once it has a lock, whether that segment is still the first.
- **Fibers.** Deleting waits for the indexes being written, and runs in a fiber of its own, so cancelling who asked leaves nothing half done. Others read and write meanwhile.

A file only for the lock would never move, but the module of P37 does not know it, and could open the same store at the same time. Deleting to the exact event would mean writing a segment again.

**Consequences.**

- Up to a segment of events before the position stays, and data in the active segment cannot be deleted. This frees space, and is no way to remove the data of one person.
- The name and the version of every history with deleted events stay forever, on the disk and in memory, and each deletion writes them all again.
- What the deleted events said is for the program to keep before it deletes them, since the store does not look into data.
- When deleting gives an error, the events may already be out of the store. Files that could not be deleted are tried again at the next `delete-events` or opening.
- The module of P37 refuses a store without its first segment, as damage.

## ADR-047 — Checking a program without running it: `istle check`

**Status:** Accepted. ADR-083 adds the counts of arguments of functions in C of the libraries

**Context.** A name written wrong, or an `if` without a branch, inside a function only faults when the function is called, maybe in production. The compiler already finds each malformed form before the code runs (ADR-033), and turns it into an instruction that faults when reached; undefined names are found only when they are read (ADR-032). A language server needs the same findings, as the code is written.

**Decision.** `istle check file.ist ...` reads, expands and compiles each file without running it, and shows what would fault if it ran.

- **What it finds.** What reading, macro expansion and the compiler refuse, a name that is not defined, a special form or a macro used as a value, a `use` that would fault, and a call of a function written in Istle with a count of arguments that it does not take. Warnings of style are not its work.
- **What runs.** Expanding a macro runs its code, so the `define` of a macro, of a `function` and of a fixed value (a number, a string, a keyword, a boolean, `nil`, a `quote` and a vector of those), alone or in a `do` of such, is evaluated: making a function runs nothing. No other code runs; the names that other `define` forms give are only known. A macro that needs the value of such a name makes its form *not checked*, which is said, and does not count as a problem.
- **Order of names.** Code at the top level must find a name already defined, as when it runs. Code inside a function finds any name that the file defines.
- **Arguments.** A call at the top level is checked against the function the name holds at that point. A call inside a function is checked only when the name is defined once: by a single `define` in the code checked, or by the core or a plugin and never in that code. Functions in C check their own arguments, and the core does not know how many they take.
- **All of them.** Each problem shows, with its place, and the check goes on with the next form. A form that fails to expand makes the name it defines known, so it does not show again as undefined. A source that cannot be read stops there.
- **Modules.** `use` checks each module once, in the same way, and whether it exports the names asked for. The problems of a module show once, with its own places. A file given to the check with an `export` at its top level is checked as a module, as `use` would load it.
- **API.** `istle_check(context, name, source, length, report, data)` in `include/istle.h` calls the report for each problem and each form not checked, with its message and its kind. The context keeps the macros, functions and fixed values that the check evaluated, so a context is best used for one check only. It is an addition to ABI 3, which stays.
- **Command.** `istle check` checks each file in a context of its own, shows the problems on the standard output, one for each place, then a line with the counts. A file whose name ends in `-test.ist` has `test` and `test-fault` as `istle test` has. The status is 0 without problems, 1 with any, 2 for a wrong command line. The word `check` as the first argument is taken; a program in a file with that name runs as `./check`.

Checking in a separate pass over the forms as read would have to know every special form and macro again, and could not see what macros make. Running the whole program with its effects turned off is not possible, as plugins do the effects.

**Consequences.**

- A program that `istle check` accepts can still fault: a value of a wrong type, a name that only `define` forms in code not taken give, and anything that depends on what running computes.
- The macros of the program run during the check, with whatever they do.
- A name used in a branch that never runs is still a problem when it is not defined.
- A language server and an editor can call `istle_check` on code that is being written.

## ADR-048 — A language server written in Istle

**Status:** Accepted

**Context.** `istle check` finds what would fault in a file (ADR-047), but only when it is run. Editors show such problems as code is written through the Language Server Protocol: JSON-RPC messages on the standard streams of a process, each after a header with its `Content-Length`. The `json` plugin, the standard streams and the text functions already do most of that work in Istle.

**Decision.** The language server is a program written in Istle, in `projects/language-server/`, and its only feature is diagnostics.

- **Checking from Istle.** The `istle` executable defines `check-source`: `(check-source name source)` checks the source, a string or a buffer, as `istle check` checks a file with that name, in a context of its own that it then destroys, so nothing of one check stays for the next. It gives a vector with a table for each finding: its `:kind` (`:problem` or `:not-checked`), its `:message` without the place, and the `:source`, `:line` and `:column` of the place, or `nil` for those three when the message has none, which is then whole. The place is read from the start of the message, as `istle_check` gives it.
- **Messages.** The server reads a header up to an empty line, takes the `Content-Length`, reads that many bytes as JSON, and writes each answer with the same framing. It answers `initialize` with full synchronization of text and `shutdown` with `nil`, ends at `exit` with status 0 after a `shutdown` and 1 without one, answers other requests with the error `MethodNotFound`, and ignores other notifications.
- **Documents.** It keeps the whole text of each open document, from `didOpen` and from the last change of `didChange`, checks it at once with the path of its `file:` URI as the name, and publishes its diagnostics; `didClose` forgets it and publishes none.
- **Diagnostics.** A finding in the document becomes a diagnostic from its place to the end of its line, an error for a problem and information for a form not checked. A finding without a place, or with that of another file, such as a module that the document uses, goes at the start of the document. Positions count UTF-16 code units, as the protocol asks, unless the client offers to count code points (`utf-32`), which the check counts too.
- **Running.** `istle projects/language-server/main.ist` starts the server; editors are told the command in *Istle Language Server*, with no extension of their own.

A server in C inside the executable would need a parser of JSON in C again and a loop of its own, while one in Istle uses what programs use, and shows what is missing there.

**Consequences.**

- Each change checks the whole document again, with every module that it uses. That is fast for the files of today, and could check less later.
- Macros of the document run at each check (ADR-047), in the process of the server.
- `check-source` reads the place from the text of the message, so the form of messages of the check must keep its place first.
- Completing names, going to a definition and hover need more from the core than `istle_check` gives.

## ADR-049 — Names for editors: definitions and uses from the check

**Status:** Accepted

**Context.** The language server shows what `istle check` finds (ADR-048), but cannot complete a name, go to where a name is defined or show what a name is, as the core gives it no places of definitions and no names in scope. The compiler already knows, for each local name, the binding it refers to, and the check already reads, expands and compiles every form of a source and of the modules that it uses (ADR-047).

**Decision.** `istle_check_names` runs the same check as `istle_check`, and also reports each definition and each use of a name that it saw.

- **Definitions.** Each `define` of a global (`ISTLE_NAME_FUNCTION`, `ISTLE_NAME_MACRO` or `ISTLE_NAME_VALUE`, by its value as written), each parameter of a function or a macro (`ISTLE_NAME_PARAMETER`), and each name of a `let`, a `loop` or a pattern (`ISTLE_NAME_LOCAL`), with its name as the source writes it and the place of the name. Names that a template or a pattern makes unique are left out.
- **Visibility.** A local name gives the end of where it is seen: the last place inside the form that binds it, which the check finds as it compiles. The reader and the nodes do not change. A global name has none, as the whole source sees it.
- **Exports.** A global of a module says whether the module exports it, so that an editor can offer the names that a `use` could bring in.
- **Parameters.** A function or a macro gives its list of parameters as text, as the source writes it, for a define written in the source, and as its code has them otherwise, unless a pattern took the place of one there.
- **Built-ins.** Before the source, each global that the core, a plugin or the embedder defined, and each special form, as `ISTLE_NAME_BUILT_IN`, without a place, in the order of their names, with the parameters of those written in Istle.
- **Uses.** Each name that the source writes and code reads or calls, with its place and the definition that it refers to, counted from 1 in the order reported, or 0 for a built-in or a name not defined. A local name refers to its binding; a global name to its first definition in the sources checked, through the names that a `use` brings in to those of the module. The names of `use` and `export` are uses too. A use at the place of a definition, which a pattern writes as it takes a value apart, is left out. A name that a macro made is not a use; a definition that a macro made has the place of the macro call.
- **Modules.** The definitions and uses of each module that the source uses come with the place in the module, once, as its problems do.
- **Order.** The built-ins, then each definition, then each use, after the problems, which go to the report of `istle_check` when it is not NULL. A source that cannot be read gives no names at all, not even the built-ins, so that an editor can tell it from one without names.
- **API.** `istle_check_names(context, name, source, length, report, names, data)` in `include/istle.h`, with `istle_name` and `istle_name_kind`. It is an addition to ABI 3, which stays. `istle_check` does not change.
- **From Istle.** The `istle` executable defines `names-in-source`: `(names-in-source name source)` gives a table with `:definitions` and `:uses`, vectors of tables, and `:readable`, in a context of its own, as `check-source` does (ADR-048).

Finding names in the forms as read, apart from the compiler, would have to know every special form and macro again, and could not see the names that macros bind. A field for the end of each list in the nodes would cost memory in every program, for the editor alone.

**Consequences.**

- The language server completes names, goes to a definition and shows what a name is, with places that follow the expansion of macros.
- The end of where a local name is seen is the start of the last element of its form, not its closing parenthesis; the server extends it to the end of that line.
- A source that cannot be read gives no names, so the server keeps those of the last text that could be.
- A name that a macro writes as the argument of another form is not a use, and has no place of its own. Since ADR-067, one that the source writes among the operands of the macro keeps its place there, and the name of a macro is a use where it is called.

## ADR-050 — Documentation in code: a text in `define`

**Status:** Accepted

**Context.** Hover shows how a function is called, but not what it does (ADR-049), and the REPL has no way to ask. What a name is for is written in comments, which the reader drops, and in *Istle Reference*, which a program cannot read.

**Decision.** `define` takes an optional text between the name and the value: `(define area "The area of a rectangle." (function (width height) ...))`.

- **Where it is.** The text belongs to the global name and not to its value, so functions, macros and other values are documented alike. `(define name "text")` still gives the name a string.
- **What it is.** A string literal once macros are expanded, so that a macro can write it and the check can read it without running anything. Anything else there is a fault. The text is Markdown, and its first sentence should be enough as a summary; parameters and results have no notation of their own.
- **Indentation.** The spaces that every line after the first starts with, blank lines apart, are taken out, so that the text can follow the indentation of the code.
- **Defining again.** A `define` without a text leaves the name without one, as the old text would be about another value.
- **Reading it.** `(documentation name)` is a special form that gives the text, or `nil` when the name has none. It takes macros and special forms too, which are not values. A name that is not defined is a fault, which `istle check` finds, and so is a local name, which has no documentation. A function that takes a symbol would not reach the private names of a module (ADR-027), which `quote` does not give.
- **Modules.** `use` copies the text with the value.
- **API.** `istle_documentation_set(context, name, text)` gives a text to a global name that has a value, and faults without one. `istle_name` has the text of each definition as `documentation`, its last field. Both are additions to ABI 3, which stays. `names-in-source` gives it as `:documentation`.
- **Built-in names.** Each special form and each name of the core, the plugins and the executable has a short text, which a test requires. *Istle Reference* stays as the full description.
- **Editors.** The language server shows the text in hover, under how the name is called, and in each item of completion.

A text as the first expression of a function, as in Python, would not document other values, and would be taken for the result of a function with nothing else.

**Consequences.**

- `documentation` is a special form, so no program can define a name like that.
- The short texts can come to disagree with *Istle Reference*, which nothing checks.
- The texts of the built-in names take memory in every context, and time as it starts.

## ADR-051 — The REPL: names, descriptions and a history on disk

**Status:** Accepted

**Context.** The REPL edits lines and remembers those of the session, but forgets them as it ends, and completes nothing. `(documentation name)` gives a string (ADR-050), which the REPL writes as source code, with its line breaks as `\n`. No function of the API lists the names of a context: `istle_check_names` gives the built-ins and those of a source (ADR-049), and not what a session defined.

**Decision.**

- **Names of a context.** `istle_global_names(context, report, data)` reports each special form and each global name that has a value, in the order of their names, as `istle_name`. Those of the core, of plugins and of the embedder are `ISTLE_NAME_BUILT_IN`, also after a program defines them again; the others are `ISTLE_NAME_FUNCTION`, `ISTLE_NAME_MACRO` or `ISTLE_NAME_VALUE`, by their value. None has a place, which the core does not keep. The private names of modules, and names that a template made unique, are left out. It is an addition to ABI 3, which stays.
- **Describing.** `(describe name)` writes to `standard-output` how the name is called, when that is known, and its documentation, and gives `nil`. It is a macro of the `repl` plugin over `documentation`, so it takes macros and special forms, works in any program, and a name that is not defined is a fault that `istle check` finds. `name-description` gives the same text as a string.
- **Completing.** Tab completes the name at the end of the line with the global names and the special forms that start like it, one for each Tab, in order, as linenoise does. Inside a string or a comment, and without the start of a name, there is nothing to complete. A pasted text keeps its tabs.
- **History.** `repl` takes an optional table, whose `:history` is the path of a file. Without it nothing is written, so a program that embeds Istle never makes a file by surprise. The file is used only when lines are edited in a terminal.
- **The file.** Each entry is added as it is typed, so that a crash loses nothing and two sessions keep the lines of both. An entry is a line, whose own line breaks are kept as carriage returns, as linenoise does. Only its owner can read it. Opening it cuts it to the latest 1,000 entries, if it has more. When the file cannot be used, the REPL says so once and goes on without it.
- **The executable.** `istle` uses `~/.istle-history`. The environment variable `ISTLE_HISTORY` gives another path, and turns the history off when it is empty.

A command such as `?map` would be a notation of its own (ADR-002), and a list of all candidates on the screen would need a change in linenoise.

**Consequences.**

- What is typed in the REPL stays on disk as plain text, passwords included.
- An entry that one session adds while another one opens the file and cuts it can be lost.
- `describe` finds parameters by the name alone, so the private names of a module are shown without them.
- `describe` and `name-description` are global names, so a module that exports one of them can no longer be used with it.
- `istle_name_kind` says less of a built-in name than of others.

## ADR-052 — Nested data: paths, and tables as pairs

**Status:** Accepted

**Context.** Values never change (ADR-004), so a new value inside nested tables needs a `put` for each level, with the way there written twice: `(put state :names (put (get state :names) uri names))`. `map`, `filter` and `reduce` take sequences only, so going through a table starts from `keys` and a `get` for each one.

**Decision.** The `sequences` plugin gains `get-in`, `put-in`, `update-in`, `update`, `pairs`, `table-from-pairs`, `map-values` and `sort-by`, written in Istle.

- **Paths.** A path is a list or a vector of keys and indexes, one for each level. It is a value like any other, which a program can build. An empty one stands for the collection itself.
- **What is missing.** `nil` counts as an empty table, on the way and at the start: `get-in` gives `nil`, and the others make a table. A path never makes a vector, even for an integer, which can be the key of a table too. Any other value that does not take the key is a fault, as in `get` and `put`, since it shows a defect and not data that is absent.
- **Errors.** An error from the function of `update`, `update-in`, `map-values` or `sort-by` stops everything and is given, as in `reduce`. `put-in` keeps the value that it receives, whatever it is, as `put` does.
- **Tables as pairs.** `pairs` gives a vector of `[key value]`, which the patterns of ADR-044 take apart, and `table-from-pairs` goes back. A pair that does not have two elements is a fault.
- **Sorting.** `(sort-by key function sequence)` has the key first, as `reduce-by` does, calls it once for each element, and keeps the order of elements with equal keys.

Had `map` and `filter` accepted tables, they would have to say what each gives, a table or a sequence, and what happens when two results have the same key. With pairs, the program says it. Removing at a path was left out, as `update-in` with `remove` does it.

**Consequences.**

- `get-in` takes about three times as long as a `get` inside another, since it makes the path and goes through it. The event store keeps plain `get` where it reads each event.
- A wrong key on the way of `put-in` makes a table instead of a fault.
- The new names are global, so a module that exports one of them, such as `update` or `pairs`, can no longer be used.

## ADR-053 — Layout of code: one style, which keeps the lines

**Status:** Accepted

**Context.** The code in Istle was laid out by hand, by habits that nobody wrote down and nothing checked: measured before this decision, about 97% of its lines already followed one rule. Editors ask a language server to format (ADR-048). The reader (ADR-003) drops comments and lines, so code cannot be written back from what it reads.

**Decision.** `istle format` writes files in one layout, without options.

- **Lines stay.** Which forms start a line is the choice of who writes. The layout changes only the space between forms: the indentation, one space between forms on a line, no space inside the ends of a list, no closing parenthesis alone on a line unless a comment comes before it, at most one empty line in a row, and a line break at the end of the file. It never breaks a long line nor joins short ones.
- **Text stays.** The text of comments and strings does not change, but for spaces at the end of a comment. The lines of a string that has many do not move.
- **Indentation.** A form that starts a line goes:
  - two columns inside the list, after `define`, `function`, `macro`, `let`, `loop`, `if`, `match`, `when`, `unless`, `use`, `export`, `test`, `test-fault` and any name that starts with `with-`, which by convention gives something to a function;
  - under the first argument, in any other call, or two columns inside when that argument starts a line too;
  - under the first element, in vectors, parameters, the names of `let` and `loop`, and lists that start with a number, a string, a keyword or a vector.
- **What cannot be read.** Text whose lists, vectors and strings do not match, that is not UTF-8 or that has a character no form can have is refused with its place, and its file does not change. What only the reader refuses, such as `12ab`, passes through.
- **Command.** `istle format file.ist ...` rewrites the files that change and shows their paths. `istle format --check file.ist ...` writes nothing, shows those that would change, and ends with status 1 if there are any. The word `format` as the first argument is taken; a program in a file with that name runs as `./format`.
- **From Istle.** The `istle` executable defines `(format-source source)`, which gives the text in the layout or an error of the kind `:invalid-source`, with the `:line` and the `:column`. The language server answers `textDocument/formatting` with it, as one edit for the whole document.
- **Where it lives.** It is C in `cli/layout.c`, with a scanner of its own that goes over the bytes once. The core, `include/istle.h` and the ABI do not change.

Choosing the lines too, as `gofmt` does not and other formatters do, would give a single layout for each program, but needs rules for every form about when to break, and would undo what groups related things on a line. Options would bring back the choice that the layout ends.

**Consequences.**

- Two layouts of the same program can both be right, if their lines break in different places.
- A macro of a program that takes a body is laid out as a call, unless its name starts with `with-`.
- A new special form with a body, or a new character in names, has to be added to `cli/layout.c` as well. The fuzzer compares the layout with the reader, so it finds a difference in what each accepts.
- `make format-check` checks all the code in Istle of the project, and needs `istle` built.

## ADR-054 — Warnings about code: `istle lint`, over the check

**Status:** Accepted

**Context.** `istle check` shows only what would fault (ADR-047), and leaves warnings of style out. Code that runs can still be wrong: a name that nothing reads is often a name written wrong or code left behind. The names that the check reports for editors (ADR-049) leave out the uses that macros write, so a name that only reaches code through a macro would look unused.

**Decision.** `istle lint file.ist ...` runs the check of ADR-047 and shows only warnings.

- **Names.** It warns about a name of a `let` or a `loop`, a global and a name brought in by `use` that nothing reads. What code reads is noted as the compiler looks at the expanded forms, whoever wrote them, together with the macros that expansion calls and every name in templates and quoted data. A function that only calls itself is not read.
- **Left out of the names.** Parameters and names in patterns, which are often there for the shape; globals that a module exports; and globals that the core or a plugin defines too, as modules may read them (ADR-027), which also covers the plugins written in Istle.
- **Forms.** It warns about a `try` around a fixed value, a fixed value or a name that is dropped in a body, an `if` with a fixed condition, and a fixed key written twice in a `table`. Fixed values are those of ADR-047.
- **Whose code.** Only what the source given writes: not what a macro makes, nor the modules that it uses. A warning in code that a macro copies shows once.
- **On purpose.** A name that starts with `unused-` gives no warning. There are no options and no comments that turn a warning off.
- **Problems.** Those of `istle check` do not show, but for that of a source that cannot be read. A malformed form hides the names in it, so a source with one gives no warnings about names.
- **Command.** The output has the form of that of `istle check`. The status is 0 without warnings, 1 with any or with a file that cannot be read, 2 for a wrong command line. The word `lint` as the first argument is taken; a program in a file with that name runs as `./lint`.
- **API.** `istle_lint(context, name, source, length, report, data)` in `include/istle.h` calls the report with `ISTLE_WARNING`, a new kind of `istle_finding` that `istle_check` never gives. It is an addition to ABI 3, which stays.
- **From Istle.** The `istle` executable defines `(lint-source name source)`, as `check-source` (ADR-048). The language server shows its warnings after what the check finds.

Showing the warnings in `istle check` would mix what faults with what is only suspicious. A name that starts with `_`, as in other languages, would be a notation where words serve.

**Consequences.**

- `istle check` and `istle lint` are both needed to see everything, and the language server checks a document twice.
- Names in data count as read, so an unused global can go without a warning when a quoted form or a template has its name.
- Two functions that only call each other are unused, and give no warning.
- A `let` that runs something only for its effect names what it leaves out, as `unused-closed`.

## ADR-055 — Limits for code that is not trusted

**Status:** Accepted. ADR-082 keeps the limits, for `istle` and `isolation`, and no longer promises them to embedders, and ADR-084 lets the limit of nesting end only a supervised fiber

**Context.** An embedder chooses what a context reaches by loading only some plugins (ADR-001), but any code could still run forever or take all the memory of the machine, which aborts the process (ADR-006). The only limit was that of 100,000 nested calls (ADR-033). Values are immutable and share their parts (ADR-004), so a small one can stand for more elements than anyone could ever write or compare.

**Decision.** `istle_limit_set(context, limit, value)` in `include/istle.h` sets a limit of memory, steps, time or nesting for a context. Nothing changes in a context without them.

- **Reaching one** is a fault, so no program intercepts it (ADR-014). The process and its other contexts go on. The message says which one it was, as `the limit of memory was reached`, and `istle_limit_reached(context, &limit)` tells the embedder. That of nesting keeps its message.
- **Steps.** Each call of a function and each turn of a `loop` takes one, not each instruction of the bytecode, which can change (ADR-033). The machine and the tree walker take the same ones. Functions that walk through nested values, such as comparing, hashing and writing as text, take one for each element, and so does expanding the code that a macro gives.
- **Memory.** Each context counts the bytes that the core allocates for its values, code, names and stacks. The check comes with each step, and before the few allocations that can be large at once. What plugins allocate for themselves, and what the reader and the compiler use while they work, is not counted.
- **Time.** Milliseconds of real time from when the limit is set, by the clock of the event loop, waiting included. Without an event loop, which the core needs to know the time, setting it is a fault.
- **Nesting.** The number of nested calls, 100,000 unless set. The limits that protect the C stack stay fixed.
- **Afterwards.** Steps and time that are over stay over: every evaluation faults until the embedder sets the limit again, which restarts its count. With memory, the context works again as soon as less is in use. The value 0 takes a limit away, or gives nesting its usual one.
- **Plugins.** `istle_limit_spend(context, steps, bytes)` lets a function in C spend steps, and ask before it allocates much. The plugins of the project call it where a program decides how much work there is.
- **Sandbox.** It stays the choice of plugins (ADR-001), without permissions. *Istle Reference* says what each plugin reaches.
- **API.** The three functions and `istle_limit` are additions to ABI 3, which stays.

Counting instructions would make the limit depend on the compiler. A callback before each step would leave the policy to the embedder, but would cost a call each time. An error in place of the fault would let the code that is being stopped catch it and go on.

**Consequences.**

- A function in C is not interrupted: one that blocks holds the limit of time until it returns.
- The use of memory can go beyond the limit by what a single function allocates before the next check.
- The limits do not contain a defect in the core or in a plugin. Hostile code also needs a process of its own, as *Istle Reference* says.
- A new function that walks through nested values, or that allocates by a size that a program gives, has to spend steps or ask for the memory. Two evaluators that spend different steps make the fuzzer fail.
- Every memory of a context has to be given back with the size it was counted with. The builds of the tests abort when the count of a context that is destroyed is not zero.

## ADR-056 — Isolated code from Istle

**Status:** Accepted

**Context.** An embedder in C can run code that it does not trust, in a context with few plugins and with limits (ADR-055). A program in Istle could not: rules or extensions written by others ran in its own context, with all that it reaches.

**Decision.** `(evaluate-isolated source options)`, in the `isolation` plugin, evaluates a source in a context of its own and gives its value or an error.

- **Reach.** The code has the plugins that reach nothing outside of their context: `text`, `prelude`, `sequences`, `json`, `binary` and `dates`, and since ADR-059 `text-patterns`. `:plugins` chooses fewer, never more. There is no `use`, no event loop, and no `evaluate-isolated` inside.
- **Data.** `:values` gives global names to the code. Values go in and come out as copies, since each context has its own symbols and counts of references (ADR-005), and only data can: `nil`, booleans, numbers, strings, buffers, keywords, vectors and tables, up to 512 levels deep. Lists and symbols are left out, as `include/istle.h` cannot make them.
- **Limits.** There are always two: `:steps`, 10 million unless given, and `:memory`, 64 MiB unless given, with what the plugins take. No value takes them away. Copying takes a step for each element, and cannot take more bytes than the limit of memory, because a small value that shares its parts can stand for an endless copy.
- **The limits of the caller.** All the steps given to the code are spent by its caller before it starts, and the memory has to fit in what the caller has left. Otherwise code with limits would go beyond them in other contexts.
- **Waiting.** The call returns when all the fibers of the code have ended. The other fibers of the caller wait meanwhile. The context is destroyed at the end.
- **Errors.** `:isolated-fault` when the code faults or cannot be read, `:limit-reached` with the `:limit`, `:isolated-error` when its value is an error, whose data goes in the context, and `:invalid-result` when its value is not data. An error of the code goes inside another so that it cannot pass for one of the function. A wrong call is a fault, an option that does not exist included, as it could be a limit written wrong.
- **Command.** `istle` takes `--memory`, `--steps` and `--time` before the file of a program, which set the limits of ADR-055 once the plugins are loaded.
- **API.** Neither `core/` nor `include/istle.h` changes.

Copying through text, writing a value and reading it back, would let lists through, but would read them as code. Spending only the steps that the code took would be fairer to the caller, but needs a new function in `include/istle.h`. A limit of time needs an event loop inside, and would not make an evaluation that blocks its caller any better than one of steps does.

**Consequences.**

- Code can keep its caller busy for as long as its steps last, and a step can be a long function in C, as in ADR-055. A server should give few steps.
- A caller with limits has to give smaller ones than the usual, which may not fit in its own.
- A caller with a limit of time sees it only when the call returns.
- Making a context takes most of a millisecond, for each call.
- An embedder that links the `isolation` plugin links the others too.
- Two contexts can be in the middle of macro expansions on the same C stack, so the deepest use of it is twice the one in *Istle Tech Stack*.
- It is no stronger than ADR-055: a defect in the core or in a plugin is not contained.

## ADR-057 — Cryptography: a few safe functions over OpenSSL

**Status:** Accepted. ADR-079 loads OpenSSL when it is first used, instead of linking it

**Context.** Programs that keep secrets, check passwords or give tokens need cryptography, and nobody should write their own in Istle. Most mistakes with it are of use, not of algorithm: a nonce used twice, a password used as a key, encryption that does not notice changes, a comparison that tells where it stopped. OpenSSL already serves TLS (ADR-029).

**Decision.** The `cryptography` plugin, written in C, offers `digest`, `authentication-code`, `derive-key`, `encrypt`, `decrypt`, `hash-password`, `password-matches?` and `same-bytes?`. The `istle` executable always loads it.

- **OpenSSL, 3.0 or later.** libsodium has a simpler interface, but would be a second dependency for the same work.
- **Few algorithms.** SHA-256 and SHA-512, HMAC with them, HKDF with SHA-256, AES-256-GCM and scrypt. Only digests and codes let the program choose, since they often have to agree with other programs.
- **Encryption.** Always authenticated. The plugin takes the nonce from the operating system and puts it before the message, and no program can choose it. It cannot read messages of other programs that keep the nonce elsewhere, unless the program puts it there.
- **Keys** of encryption are buffers of 32 bytes, and those that make others are buffers too, so that a password never becomes a key by mistake. The key of a code can be a string, as those that other services give are.
- **Passwords.** scrypt with N of 2^15, r of 8 and p of 3, which takes 32 MiB. An N of 2^17 with p of 1 is about as strong, but takes 128 MiB for each login at once. Argon2 is only in OpenSSL since 3.2, and Ubuntu 24.04 has 3.0. The result is a text with the algorithm, the cost and the salt, in the format that other libraries use, so that another algorithm can come later without losing old passwords. The cost has a ceiling when a text is read, so that a forged one cannot take all the memory.
- **Threads.** Each hash of a password runs in a thread of its own that wakes the fiber through a pipe, as name lookups do (ADR-022). A process that ends waits for those still at work, since OpenSSL frees what they use. The other functions take as long as their data and run in place.
- **Errors.** What comes from outside gives errors: `:cannot-decrypt`, which does not say what was wrong, and `:invalid-password-hash`. A wrong password is `false`. A key of the wrong size or an unknown algorithm is a fault, and so is an operating system without random bytes, as in ADR-021.
- **Limits.** Each function spends steps for its bytes, and those of passwords also spend steps for their cost and ask for their memory before they start (ADR-055).
- **Bytes as text.** Hexadecimal and base64 go into the `binary` plugin, as they serve more than cryptography, with the names of `binary-of` and `parse-binary` (ADR-038). They are strict: a text gives an error, `:invalid-hexadecimal` or `:invalid-base64`, unless it is the one that Istle would write, but for uppercase hexadecimal. Two texts for the same bytes would let someone change a token that is still accepted.
- **Left out.** Signatures and any other use of public keys, encrypting streams, Argon2, MD5 and SHA-1.

**Consequences.**

- Programs that embed Istle need OpenSSL if they load this plugin.
- Random nonces repeat by chance after billions of messages, so a key serves about four billion.
- Secrets stay in the memory of values until something else takes their place: values are immutable and shared, and nothing wipes them. Only the copies that the plugin makes are wiped.
- A program that is not trusted, without a limit of memory, can start many hashes of passwords at once.
- A hash in progress goes on until it ends, even if its fiber is cancelled.

## ADR-058 — More from HTTP: bodies as streams, redirects and URLs

**Status:** Accepted

**Context.** The `http` plugin (ADR-028) held every body whole in memory, and its client had no limit for them. A program could not send a large file, answer little by little, or safely call a server that it does not trust. It also gave paths and queries undecoded, so each program had to decode them, and a redirect was up to the program.

**Decision.** `serve-http` and `request-http` keep what they do, with options that add to it, and five functions deal with URLs.

- **Sending streams.** The `:body` of a response or of a request can be any stream (ADR-007). Its size is not known, so it goes in chunks, one for each read, written at once. To a client on HTTP/1.0 it goes until the connection closes. The plugin closes the stream in every case.
- **Receiving streams.** With `:stream true`, for a whole server or for a request, the `:body` is a stream. Only C can make a stream, so the plugin has one in C that reads a body with a size, in chunks or until the end of the connection. Whole bodies are read through it too.
- **The end of a body.** A server goes on with the next request only if the handler read the body to its end; otherwise the connection closes after the response. In a client, closing the body closes the connection.
- **Limits.** The client takes `:body-limit`, 64 MiB unless given, and gives `:body-too-large` beyond it. A body that is a stream only has the limit that the program gives, and reading beyond it is the error.
- **Failures.** When a stream fails while it is sent, the status has already gone, so the server closes the connection without the last chunk, and the client gives the error of the stream.
- **Redirects.** The client follows them only with `:redirects`, the most that it follows, and then gives `:too-many-redirects`. 303 becomes `GET`, and so do 301 and 302 after `POST`, as browsers do. Headers with credentials do not go to another origin. A redirect from `https` to `http`, with a location that is not valid, or that needs a stream again is given as a response. Each response has its `:url`.
- **URLs.** `parse-url-path`, `url-path-of`, `parse-query`, `query-pairs` and `query-of` decode and encode. The path is split before it is decoded, so that `%2F` does not separate. `:path` and `:query` stay as they came. What is malformed is `:invalid-url-encoding`.
- **API.** Neither `core/` nor `include/istle.h` changes.

Reading and dropping what a handler left of a body would keep the connection, but could cost gigabytes for an upload that was refused. Following redirects unless told otherwise would send requests where the program did not say. A function that gives each piece, in place of a stream, would need no C, but would not work with `read`, `read-all` or a body that is passed on.

**Consequences.**

- A response larger than 64 MiB, which `request-http` used to accept, is now an error unless the request says otherwise.
- A server that receives streams closes more connections, one for each body that is not read. A client that is still sending then may lose the response.
- The client reads the response only after it sent the request, so a server that sends back a large body as it comes waits forever for such a client, or until a limit of time.
- A part of a path can be `..` or have a `/`, and a program that uses it in the name of a file has to check it.
- Saying the size of a stream, so that it goes with `Content-Length`, is left out, as are a pool of connections, `Upgrade`, multipart bodies, ranges, proxies and compression. ADR-065 adds `Upgrade`, and ADR-076 connections that are used again, multipart bodies and compression.

## ADR-059 — Text patterns: data in words, and a search that never goes back

**Status:** Accepted

**Context.** The `text` plugin finds, splits and replaces only fixed pieces (ADR-023, ADR-031). Finding a date, a number or a name in a text took a loop over positions. Other languages use regular expressions, whose notation is punctuation, against the rule of words of ADR-002, and most of their engines go back when a choice fails, which takes exponential time for some patterns. A text from outside, or a pattern from code that is not trusted, could then stop a program.

**Decision.** The `text-patterns` plugin, written in C and always loaded by the `istle` executable, offers `match-text`, `find-text`, `find-all-text` and `replace-text`.

- **Patterns are data.** As a format of ADR-038, a pattern is a value that a program can build, name and put inside others. A string stands for itself, a keyword for a class of characters or an end of the text, and a vector for its pieces one after the other, unless it starts with one of the words `:or`, `:one-of`, `:none-of`, `:optional`, `:zero-or-more`, `:one-or-more`, `:repeat` and `:name`. A keyword that is none of the words known is a fault, so a mistake never becomes a pattern that finds nothing.
- **Characters.** `:digit`, `:letter` and `:space` are those of ASCII, as in ADR-031. In a string, `:any` and the sets take whole characters of UTF-8, and in a buffer, bytes. Positions count bytes (ADR-023). A pattern of strings serves both, and one for a buffer can also have buffers.
- **Result.** A match is a table with `:start`, `:end`, `:text` and `:parts`, a table with the text of each name. A name that took no part is not there, so a `match` can tell. In a repetition, the last turn counts. No match gives `nil`, as in `position-of`.
- **Which match.** The one that starts first. From there, repetitions take as much as they can, and `:or` prefers the first piece with which the rest works, as in Perl and Python. A turn of `:zero-or-more` or `:one-or-more` after the first needed ones that would take nothing does not count.
- **Engine.** The pattern becomes a small program, and the search follows all its choices at once, one character at a time (the simulation of Thompson, with the positions of names as Pike added them). A search takes at most the time of each character through each instruction. It spends steps for its work, so the limits of ADR-055 stop it in the middle.
- **Replacing.** The replacement is a text, taken as it is, without marks such as `$1`, or a function that receives the match and gives the text. An error that it gives is the result. That part is written in Istle, since a plugin in C cannot call functions (ADR-010).
- **Faults.** A malformed pattern, one of more than 10,000 instructions, pieces and members of sets with its repetitions written out, one of more than 64 names and one that nests deeper than 512 levels. In `find-all-text` and `replace-text`, also one that can accept an empty text, as an empty piece is in `replace`.
- **Each call prepares the pattern.** There is no value for a prepared one, and no cache.
- **API.** Neither `core/` nor `include/istle.h` changes.

PCRE2 has more, such as references to earlier parts and conditions about what comes before and after, but those are what makes the time of a search exponential, and it would be another dependency. Taking the notation of regular expressions would let people copy patterns, but as text inside text, with escapes of both. Preferring the longest match, as POSIX does, would make the order in `:or` mean nothing.

**Consequences.**

- A pattern is longer than a regular expression, and one from another language has to be translated.
- There are no references to earlier parts, and there cannot be with this engine.
- Finding every match can take time proportional to the square of the text, when each search reads far beyond the match that it gives. The limits stop it too.
- A loop that searches many short texts prepares the pattern each time. Searching one long text with `find-all-text` prepares it once.
- The C part of the plugin is a second small compiler and machine to maintain, which the fuzzer compares with an engine that goes back.

## ADR-060 — SQLite: a thread for each connection, and transactions as functions

**Status:** Accepted

**Context.** Programs kept data in files of their own or in the event store (ADR-040), without queries, indexes or a format that other programs read. SQLite gives them in a library, but its functions block: a statement can take long, and each commit waits for the disk. Fibers share a single thread (ADR-008), and plugins must not block it (ADR-007).

**Decision.** The `sqlite` plugin, always loaded by the `istle` executable, offers `open-database`, `query-database`, `execute-statement` and `run-transaction`, and `close` closes a database.

- **Dependency.** SQLite 3.37 or later, the one of the system, as OpenSSL is (ADR-029). It uses the allocator of the core, unless the program that embeds Istle already started it.
- **Threads.** Each connection has a thread, which opens the database, runs one statement at a time and closes it. The fiber waits on a pipe meanwhile, and rows come to it in pieces. Fibers that share a connection take turns, in order. A program that wants to read in parallel opens more connections.
- **Opening.** `(open-database path options)` creates the file unless `:mode` is `:read`, and `:memory` in place of the path gives a database in memory. A path is only a path: the names with a meaning for SQLite, such as `:memory:` in a string, have none here.
- **Settings.** Foreign keys are enforced, a file that can be written uses the write-ahead log, and a commit returns once it is on the disk. The SQLite of macOS only keeps the order of what it writes, even with `fullfsync`, so the plugin empties the cache of the disk itself after each commit, as ADR-037 does for files.
- **Statements.** One in each call. Values go as parameters: a vector by position, or a table by name. A count or a name that does not match is a fault. `query-database` gives rows and `execute-statement` the count of those changed, and using one for the other is a fault.
- **Rows.** A vector of tables, whose keys are strings, as in JSON (ADR-026): names such as `count(*)` cannot be keywords. Two columns with the same name are a fault, since one would be lost.
- **Types.** NULL, INTEGER, REAL, TEXT and BLOB are `nil`, an integer, a float, a string and a buffer. `true` and `false` go in as 1 and 0, and come out as integers, as SQLite has no booleans. An infinite number, or text that is not UTF-8, is an error.
- **Transactions.** `(run-transaction database action)` calls the action with a transaction, which takes the place of the database, and commits. If the action gives an error, everything is undone. The transaction takes the right to write from its start, so it never finds later that another program has it. The other fibers wait until it ends. SQL cannot start or end one.
- **Errors.** `:constraint-failed`, `:database-busy` and `:database-failed`, with the message of SQLite and its extended `:code`. Wrong SQL is an error, not a fault, because it can depend on the tables of the file.
- **Busy databases.** While another program holds the database, a statement tries for 5 seconds, or for `:busy-limit`.
- **Cancelling.** It interrupts the statement of the fiber and undoes its transaction. A statement that had already ended stays.
- **Limits.** Rows spend steps and memory (ADR-055), and reaching a limit stops the statement.

A copy of SQLite in the repository would fix its version, but adds a file of over 250,000 lines to every build with the sanitizers. A pool of threads would let statements of one connection move between them, for no gain, as SQLite runs one at a time. Keeping `begin` and `commit` as statements would let the work of another fiber into a transaction, on the same connection.

**Consequences.**

- `core/` and `include/istle.h` do not change.
- Using the database, instead of the transaction, inside the action of that transaction waits forever, unless the wait has a limit. So does closing it there. The plugin cannot tell which fiber calls it.
- The write-ahead log needs two files next to the database while it is open, and does not work over a network.
- A result is all in memory at once. `limit` in SQL keeps it small.
- Letting go of a database without closing it, or destroying the context, waits for its thread, which interrupts what it was doing, undoes a transaction left open and closes the file.
- A program that reads the file of an open database by other means, as with `read-file`, can take away the locks that SQLite has on it, because of how POSIX defines them.

## ADR-061 — The command line: a description as data

**Status:** Accepted

**Context.** A program received its arguments as a vector of strings, `program-arguments`, and had to find options in it, turn text into numbers, write its help and explain mistakes by itself.

**Decision.** The new `command-line` plugin, written in Istle over `prelude`, `sequences` and `text`, offers `(parse-arguments command arguments environment)` and `(command-help command)`. The `istle` executable always loads it.

- **Description.** A command is a table with its options and arguments, each a table too. There is no macro and no new syntax, and the same description gives the values and the help.
- **Forms.** `--name value`, `--name=value`, `-n value`, and `--` before what are only arguments. Options and arguments can mix. An option that needs a value takes the next text whatever it is, so that a negative number needs nothing special. Letters do not join, as in `-xvf`.
- **Types.** `:string`, `:integer`, `:float` and `:boolean`, and `:choices` among values of the type. A boolean is only for options, and never takes the next text.
- **Result.** A table with every name, so that a program never tells a missing key from a missing value. `--help` and `-h` give only `(table :help true)`, since asking for help is not an error and has to work when the rest is wrong.
- **Repetition.** Giving an option twice is an error, unless it has `:many`: letting the last one win would hide mistakes.
- **Environment.** An option can name a variable that gives its value when the command line does not. The function that reads it is an argument, so that the plugin does not need `system`, which also starts processes, and tests can give an environment of their own. Leaving it out when an option needs it is a fault.
- **Errors.** What the user got wrong is the error `:invalid-arguments`, with a message to show. A mistake in the description is a fault, found at each call and not only when an argument reaches it.
- **Effects.** Neither function writes or ends the program.
- **Isolated code** (ADR-056) does not have the plugin, as nobody gives it a command line.
- **API.** Neither `core/` nor `include/istle.h` changes. The names that the executable adds to a program are now declared as `executable`, since the new plugin is `command-line`.

A macro that defines a name for each option would read well, but could not be passed around, kept in a module or built by a function. Printing the help and ending the program inside `parse-arguments`, as other languages do, would leave tests and embedders out.

**Consequences.**

- The description is checked again at each call, which costs little for something that runs once.
- Every program evaluates the source of one more plugin when it starts, which makes `hello.ist` about a tenth slower. *Snapshots*, in *Istle Ideas*, would take that away for all the plugins in Istle.
- An argument that starts with `-` needs `--` before it.
- The help aligns by bytes, so names beyond ASCII move its columns.

## ADR-062 — A faster start: names that plugins define when they are first used

**Status:** Accepted

**Context.** Every context read, expanded, compiled and ran the source of each plugin written in Istle, although most programs use few of their names. In a start of `hello.ist`, that took 28 of 74 million instructions, 21 of them for `http`, `command-line` and `dates`, which few programs use (*Istle Benchmarks*). Tests and isolated code make a context each time (ADR-042, ADR-056), so they paid for it again and again.

**Decision.** A plugin can list names that it defines later. The core runs the function that defines them, which evaluates the source, when something first uses one of them.

- **API.** `istle_names_define_later(context, count, names, define)`, called by the init function of a plugin, is an addition to ABI 3, which stays. The list is written by hand in the C part of the plugin, and a test compares it with what the source defines.
- **Which plugins.** `prelude`, `sequences`, `http`, `dates` and `command-line`. What the others evaluate is small, and most of their names are functions in C.
- **First use.** The names in a form get their values while it is expanded (ADR-009), before any of it runs, as they can be macros. Code compiled before the plugin was loaded gives them their values when it runs. Local names and quoted ones are not uses.
- **Definitions by others.** Before a name gets another value, the plugins loaded after it was defined define what they still have pending. Otherwise the source of a plugin could find a macro of the program under a name of the core or of the prelude.
- **Lists of names.** `istle_global_names` and `istle_check_names`, which the REPL and the language server use, define everything first.
- **Limits** (ADR-055). Defining the names spends no steps and no time of the program, and ignores its limit of nesting. The memory counts from that moment.
- **Faults.** A plugin that faults meanwhile, as when it reaches the limit of memory, makes what used the name fault. The names that it had defined go away, and the next use runs the function again.
- **What does not change.** The representation of values, and bytecode, which still has no format in files (ADR-033).

Compiled code inside the executable would help programs that use `http` too, but needs a format for bytecode and an `istle` that compiles the plugins while building. A snapshot of a context would have to be made again for each process, since the places of symbols and tables depend on a random seed (ADR-021), and its pointers corrected. Defining only the names that are used, one by one, would save less than a tenth of what is left of a start.

**Consequences.**

- A program pays for a plugin only if it uses it, and then as much as before.
- A program that redefines a name of the core pays for all of them.
- With a limit of memory, a program that does not use these plugins has more left, up to about a megabyte, and one that does can reach the limit where it first uses a name.
- A name added to the source of one of these plugins has to be added to its list too. The test fails without it.
- The numbers of the unique names that `expand` shows depend on which plugins were used before.
- Making a context for isolated code no longer takes most of a millisecond, as ADR-056 says, but less than a tenth of one.
- The largest part of a start is now loading OpenSSL, which ADR-079 puts off.

## ADR-063 — Tests of larger projects: directories, names, time and cleaning up

**Status:** Accepted

**Context.** `istle test` (ADR-042) took only files and ran all their tests. A test that never ended stopped the command, and one that faulted left its files behind, since nothing after a fault runs.

**Decision.** `istle test [--name text] [--time milliseconds] path ...`, and two functions that exist only where `test` does.

- **Directories.** A path to a directory stands for the files in it, and in those inside it, whose names end in `-test.ist`, which `istle check` already took for tests. They run in the order of their names. Names that start with a dot and links to directories are left out. A directory without such files is a failure, as is one that cannot be read. A file given by its own path runs whatever its name, and `istle test` alone stays a wrong command line.
- **Names.** With `--name`, only the tests whose name contains the text run. It can be repeated, and one of the texts is enough. The last line counts the tests left out, and choosing none is a failure, so that a name written wrong does not look like success.
- **Time.** Each test has 60 seconds, or what `--time` says, by the limit of ADR-055. It includes evaluating the file for that test, and finding the names has as much. Going past it is always a failure, even for `test-fault`, and the next tests still run.
- **Another time.** `(limit-test-time milliseconds)` gives a test this much from then on, whatever `--time` says. At the top level it is for every test of the file.
- **Cleaning up.** `(after-test function)` keeps a function to call when the test has ended, in any way. They run from the last one to the first, in the context of the test, each with the whole limit of time. One that fails makes the test fail, also under `test-fault`, and the others still run. At the top level it is for each evaluation of the file, the one that finds the names included.
- **Shared modules.** `istle check`, `istle lint` and the functions of ADR-048 know the names of tests in files called `test-*.ist` too, where modules that tests share can use them. `istle test` does not look for those.
- **API.** Neither `core/` nor `include/istle.h` changes.

A form around the body, with a part that always runs, would need new syntax, and could not be used by a function that makes what has to be cleaned up. An option in `test` itself for its time would change what its body is. Running tests in parallel is left out: the tests of a project share files and ports, and what they print would mix.

**Consequences.**

- A test that took more than a minute now fails, until it or the command line asks for more.
- A function in C that blocks holds the limit of time until it returns (ADR-055).
- Fibers that a test left behind still exist while it is cleaned up. They run when a function given to `after-test` waits, and a fault in one of them ends that function.
- Ctrl-C ends the command without cleaning up.
- `after-test` is not a name in programs, so a module that uses it only works under `istle test`.
- `istle test` on a directory also runs files of tests that are there to fail, such as those in `tests/lang/command-line/`.

## ADR-064 — Compression: gzip and zstd, as streams over streams

**Status:** Accepted

**Context.** Programs exchange compressed files and messages with others, and keep logs that would be many times smaller. Compressing in Istle would be slow, and compressed data can be larger than memory once it is open. A stream over another fits ADR-007, as TLS showed (ADR-029).

**Decision.** The `compression` plugin, written in C, offers `compressed-writer` and `compressed-reader` for streams, and `compress` and `decompress` for buffers. The `istle` executable always loads it.

- **Dependencies.** zlib 1.2.11 or later, the one of the system, for gzip, which everything reads. zstd 1.4.0 or later, the first with its present API of streams, for what is faster and smaller.
- **A static zstd.** `make` links `libzstd.a`. The functions of zstd that take an allocator are meant only for its static library, and loading a dynamic one adds some 4.5 million instructions to every start of `istle`, about 10% after ADR-062, while the static one adds half a million. zlib is linked as the system has it, which costs nothing that can be measured. `ZSTD_LIBS` replaces the choice.
- **One function for each way.** A file or a pipe mostly goes one way, and using the wrong one is then a fault. A single stream that compresses what is written and decompresses what is read would hide the mistake.
- **The format is always given**, when decompressing too. Data from outside does not choose which decoder runs. zstd can be built to read formats older than its first stable one, and the plugin refuses them.
- **Closing** a writer ends the data, waits for it to go and closes the stream below, which belongs to the new one, as in TLS. An error on the way is given once the stream below is closed.
- **Levels** are those of the commands, 1 to 9 and 1 to 19, 6 and 3 unless given. Those of zstd from 20 on take from 200 to 850 MiB.
- **Results** depend only on the data, the format, the level and the version of the library: the header of gzip has no name or time, and always the same system. zstd writes its checksum, as its command does.
- **Size limits.** `:size-limit` holds back data that expands without end: 64 MiB for `decompress` unless given, as for the bodies of HTTP (ADR-058), and none for a stream, whose program sees each piece.
- **Members in a row** are one, as in the commands. Anything else after them is an error, where `gzip` warns and goes on.
- **Errors.** `:invalid-compressed-data`, with the `:format`, for all that is wrong with the data, and `:decompressed-too-large`. The errors of the stream below pass through.
- **Fibers.** Each operation goes through 64 KiB at most, and the functions for buffers let the others run between pieces. There are no threads.
- **Limits (ADR-055).** Compressing takes a step for each 8 bytes, and decompressing one for each 64. Each allocation of the libraries is asked of the limit of memory first, so the window that the data of zstd asks for is too. That window goes up to 128 MiB, as in the command.
- **Isolated code** (ADR-056) does not have the plugin. Whoever calls it can decompress first, and hostile code does not reach two more libraries.
- **API.** Neither `core/` nor `include/istle.h` changes.

Threads, as those of SQLite (ADR-060), would keep every piece away from the other fibers, but only the highest levels take more than a few milliseconds. Guessing the format from the first bytes would be convenient, but would let whoever sends the data choose.

**Consequences.**

- Building Istle needs zlib and zstd installed, and some distributions keep the static library of zstd in a package of its own.
- A correction to zstd reaches `istle` only when it is built again, and the executable is about 0.7 MB larger.
- A writer that is never closed leaves its data cut short, since letting go of a stream cannot write.
- What was written stays in the writer until there is enough of it. A log that has to be readable at any moment needs a way to push it out, which is left out.
- A piece at the highest levels of zstd can hold the other fibers for tens of milliseconds.
- Left out: pushing out what was written, dictionaries, deflate without gzip, the levels of zstd from 20 on, and compression in HTTP, which ADR-076 adds.

## ADR-065 — WebSockets: a plugin over an Upgrade of HTTP

**Status:** Accepted. ADR-079 loads OpenSSL when it is first used, instead of linking it, and ADR-085 closes a conversation whose action faults, without ending the server

**Context.** With HTTP, only the client starts. A program that has news for a browser, or two programs that talk for long, need a connection that stays open for messages in both directions, which is what WebSocket (RFC 6455) gives. It starts as a request of HTTP that asks for `Upgrade`, which ADR-028 left out, and its handshake needs SHA-1, which ADR-057 left out on purpose.

**Decision.** The `websockets` plugin offers `open-websocket`, `accept-websocket`, `send-message`, `receive-message`, `close-websocket` and `websocket-protocol`. The `istle` executable always loads it.

- **A plugin of its own**, which requires `http`, so that a program that embeds only HTTP does not carry it. The handshake is in Istle, and the frames, the masks and the state of the conversation in C, since masks go byte by byte and code in Istle is read at every start.
- **`Upgrade` in HTTP**, for any protocol. A handler gives a response with the `:status` 101 and `:upgrade`, a function that receives the connection as a stream. `request-http` takes `:upgrade` with the name of a protocol, and the `:body` of a response of 101 is a stream that reads and writes. `websockets` uses only this.
- **SHA-1** comes from OpenSSL, inside the plugin, and no program can reach it. There it only shows that the server speaks WebSocket, and protects nothing. The random bytes of masks and keys come from the operating system.
- **Accepting.** `accept-websocket` gives the response for a handler of `serve-http`, and its action receives the websocket, in the fiber of the connection. The websocket closes when the action ends, with the code 1000, or 1011 if it gave an error.
- **Messages.** A string goes as text and a buffer as binary. A message is received whole, however many frames it came in, and sent in one.
- **The end.** `receive-message` gives `nil` when the other side closes with 1000, 1001 or no code. Any other end is the error `:websocket-closed` with its `:code` and `:reason`, and 1006 when the connection ended without closing, as in browsers. After any end, receiving gives the same again, and sending gives an error, never a fault, since the other side can close at any moment.
- **Closing.** `close-websocket` waits up to 5 seconds for the answer of the other side. `close` does not wait, as with TLS (ADR-029).
- **What is not valid** closes with 1002, or 1007 for text that is not UTF-8, and is the error `:invalid-websocket`. A message above `:message-limit`, 1 MiB in a server and 64 MiB in a client, closes with 1009 and is `:message-too-large`. Memory grows with what arrives, not with what a frame announces.
- **Presence.** The plugin answers pings while a fiber receives. When the limit of time of the connection passes in silence, it sends a ping, and when it passes again, the end is `:timed-out`. So the limit of `listen` finds clients that are gone without closing those that are only quiet.
- **Several fibers.** Messages never mix. One waits for those before it to leave, so a slow reader holds back whoever sends, and memory does not grow. The state is in the websocket and not in the fiber, so cancelling one in the middle of a frame leaves the conversation whole.
- **Origins.** A server refuses, with 403, a page of another host or port than those of the request, unless `:origins` allows it. Browsers let any page open a WebSocket to any server, with the cookies of that server. Programs that are not browsers send no origin, and pass.
- **Refused handshakes.** In the client, any status but 101 is the error `:websocket-refused`, and redirects are not followed. The server answers 426 to what is not a WebSocket of version 13 and 400 to a malformed one, without calling the action.
- **API.** Neither `core/` nor `include/istle.h` changes.

Writing SHA-1 here would spare OpenSSL to who embeds the plugin, but puts an algorithm of our own where a library already is. Giving a websocket as two channels would let `receive-any` wait for several, but loses the errors of sending, and a fiber that moves messages to a channel does the same. Making a private way from `http` to `websockets` would hide something that serves other protocols.

**Consequences.**

- Programs that embed Istle need OpenSSL if they load this plugin.
- Pings are only answered, and silence only noticed, while some fiber receives. A program that only sends needs one that receives too.
- Two sides that both send large messages and never receive wait for each other, as over TCP.
- After a frame that is too large, the plugin drops what comes for up to 5 seconds, so that the other side can read why.
- The check of the origin compares with the `Host` of the request, so a proxy that changes it needs `:origins`.
- Compressing messages and streams of messages are left out (*More from WebSockets* in *Istle Ideas*).

## ADR-066 — Combined instructions: the machine calculates with two numbers by itself

**Status:** Accepted

**Context.** Most of the time of code that calls functions goes to the machine (*Istle Benchmarks*). The sequence that runs most, in most of the programs of `make bench`, is a call of a function of the core with names and constants as arguments, which takes four instructions of the bytecode. Measured on prototypes, one instruction that did all four and still called the function saved 3% of the instructions of the processor at most. Doing the arithmetic in the machine, without the call, saved over a third in `calls.ist`.

**Decision.**

- **What is combined.** A direct call (ADR-034) of `+`, `-`, `*`, `/`, `remainder`, `<` or `=` with two arguments becomes one instruction when both arguments are simple, that is, a name or a constant; when only the last one is, it goes with the call; and when both are on the stack, the call alone changes. A comparison that an `if` follows jumps at once.
- **The usual case.** The machine calculates if the name still holds the function of the core, both arguments are numbers, the result fits and the limits need no look. The types are checked each time it runs, and nothing is inferred.
- **Everything else** goes through the original sequence. A pass over the finished bytecode changes only the operation of the first instruction of a sequence, and the others stay after it. So faults, their places, pauses and jumps into the middle come from the instructions that already existed, and a combined instruction never faults.
- **One implementation.** The functions of the core and the machine calculate with the same code, in `core/arithmetic.h`.
- **Steps.** A combined instruction takes the step of the call that it stands for (ADR-055), so limits stop programs where they did.
- **Reading code.** `istle check` reads the bytecode (ADR-047), so it compiles without combining.
- **More of them** need a measured gain, in instructions executed by the programs of `make bench`, that pays for the code they add to the machine. A combined call of any other function of the core did not have it.

Choosing the instructions while the tree is written would leave out the original sequence, and the combined instructions would have to repeat its faults and pauses. An instruction for each function and kind of argument would save a few comparisons, but there would be dozens.

**Consequences.**

- Calls with arguments that are not numbers, such as `=` between keywords, check their types once more before the usual call.
- The tree walker calls the functions of the core and so shares their arithmetic, which the oracle does not check. Their own tests do.
- The code of a program takes the same memory, as no instruction is added or taken out.
- A new instruction between a callee and its call has to keep the order that the pass looks for.

## ADR-067 — References and renaming: what a name means in every file

**Status:** Accepted

**Context.** The language server goes to definitions with the uses that `names-in-source` gives (ADR-049). Finding every use of a name, and renaming it without changing what the program means, asks for more. Some uses were missing: a name alone among the operands of a macro, as in `(or found 1)`, and the name of a macro where it is called. The names of a `match` and those after `rest` were placed beside where they are written. The check also reports a source and the modules that it uses, but not the files that use that source.

**Decision.** The check places those names, and the server joins what it reports of each file with the places where the text writes the name. Renaming refuses whatever it cannot be sure of.

- **Names through macros.** Under `istle_check_names`, a name in the code that a macro gave, and that has no place of its own, takes that of the same name in the operands of the call, or else inside the lists and vectors among them. One written twice gives each place in turn. The name of a macro is a use where it is called. A name that is a whole pattern, or that comes after `rest`, has its own place. What a macro defines with `define` keeps the place of the call, and `istle lint` warns as before.
- **What a name means.** A global is its file and its name, since the names of a file are its own (ADR-027), and a local name is its place. A name in a template, outside its gaps, is taken for the global of that file.
- **Files.** A local name, and a global that its module does not export, are only in their document. One that is exported is looked for in all the `.ist` files of the folders of the editor and in the open documents. Only those that write the name are checked.
- **`source-files`.** The executable defines `(source-files directory)`, which finds files as `istle test` does (ADR-063), without following links to directories. A program in Istle cannot tell such a link, which can lead back to where it is.
- **Texts not saved.** `names-in-source` takes a third argument, a table of texts by path that take the place of the files of modules. The server passes its open documents, so a second renaming works before the first is saved.
- **Refusals.** Renaming answers an error, with the reason and the place, for a built-in; a name that is not defined, that a macro defines or that is outside the folders; a new name that is not a name, that is a built-in, or that is already written in an affected file or, for a local name, in the same form at the top level; a place that means more than one thing, as a macro can copy it; a place whose meaning the check does not see, in a `quote` or in code that it could not check; and an affected file that cannot be read.
- **Checking the result.** Before it answers, the server checks each changed text again, with the others in place of their files, and refuses unless every definition and every use is as before, but for the name.
- **API.** `include/istle.h` does not change, and the ABI stays at 3.

Finding the scopes in the server, from the forms as read, would have left the core alone, but it would repeat the rules of every special form and guess those of each macro. Refusing only new names that are really captured would refuse less, but the code that macros make can capture names that no text shows.

**Consequences.**

- Going to a definition and hover also work at those names.
- Renaming refuses some changes that would be safe, as when an unrelated function of an affected file already has the new name.
- Renaming an exported name checks each file that writes it twice. The most common names of this repository are in 28 of its 155 files, which take about 0.2 seconds to check once.
- Comments, strings and other kinds of files, such as Markdown, are never changed.
- A macro that shows the text of a name, without deciding anything by it, shows the new one, which the check does not see.

## ADR-068 — Terminal: taken for an action, keys as tables and whole screens

**Status:** Accepted

**Context.** A terminal gives a program whole lines, and a program that wants keys, colors or the whole screen has to change its mode. If it ends without changing it back, the terminal is left useless. An editor, games and monitors need this, and only the REPL had it, inside linenoise.

**Decision.** The `terminal` plugin offers `take-terminal`, `read-key`, `draw-screen`, `terminal-size`, `styled-text` and `text-width`. The `istle` executable always loads it.

- **Taken for an action.** `(take-terminal action options)` calls the action with the terminal and gives it back when the action ends, as `run-transaction` does. The fiber that called it keeps a hold that the action never sees. When the fiber is cancelled or faults, the hold is released and the terminal is given back, even if other fibers still refer to the terminal.
- **Every way to end.** What releases the hold also covers the end of the context. `atexit` covers `exit`, and handlers cover the signals that end a process, which then end it as they would have. A signal that the process already ignores or handles is left alone, but for those of defects and those of `istle profile`, whose handlers end the process afterwards (ADR-086). The handlers exist only while the terminal is taken. `SIGKILL` cannot be handled.
- **Ctrl-C and Ctrl-Z** keep their meaning unless `:interrupt` is false, so that no program holds its user by oversight. After a stop, the terminal is taken again.
- **Keys are tables** that always have `:key`, `:control`, `:alt` and `:shift`, so that `match` can choose by shape. A character is a string and any other key a keyword.
- **Escape** is a key when nothing follows it for 50 ms, since the sequences of other keys start with the same byte.
- **A new size is a key,** `:resized`, so a program waits in a single place. The signal writes to a pipe, and the keys and the pipe are watched through a queue of their own, `kqueue` or `epoll`, because a fiber waits for one descriptor.
- **Whole screens.** `draw-screen` receives all the lines each time, and the plugin writes the cells that changed. That fits values that never change, and nothing flickers. Rows with characters that terminals measure in different ways are written whole.
- **Lines are data,** strings and tables with a `:text` and its style, and never sequences of the terminal. Control characters are left out, so a text from outside cannot command the terminal.
- **Colors** are names, one of 256 or any of 24 bits, which become the closest of the 256 unless `COLORTERM` says that the terminal has them. `NO_COLOR` takes the colors away. `styled-text` writes no styles when the output is not a terminal.
- **Widths** come from a table made from the data of Unicode, one character at a time.
- **Who has it.** One in the process. A terminal that is already without lines belongs to something else, such as the REPL while it edits, which is how the plugin knows without knowing the REPL.
- **In C,** but for the function that calls the action. All of its names wait for their first use (ADR-062).
- **The executable** destroys the context before it writes the message of a fault, which would otherwise go to a screen that is about to go away.
- **API.** Neither `core/` nor `include/istle.h` changes, and there is no new dependency.

A resource that a program opens and closes would be left open by a fault in the middle, and a program could keep it for too long. Commands to move, clear and write would be closer to the terminal, but each program would have to remember what the screen has. ncurses and terminfo describe hundreds of old terminals, and the common sequences are enough for those in use.

**Consequences.**

- What a program prints while the whole screen is taken spoils it, and is lost.
- A terminal that some other program left without lines cannot be taken until it is reset.
- An arrow can arrive in pieces over a connection with gaps of more than 50 ms.
- Emoji made of several characters can take fewer columns than the plugin counts, which moves what comes after them in their row.
- In the REPL, Ctrl-C ends the session while a program has the terminal, as it does for any program that runs there.
- A program that embeds Istle has handlers that it did not install while code has the terminal.
- Isolated code (ADR-056) does not have the plugin.
- Left out: the mouse, a pasted text as one key, `/dev/tty`, Windows, and a terminal for child processes.

## ADR-069 — Static site generator: Markdown as data, and pages with no markup of others

**Status:** Accepted

**Context.** The documents of Istle are in Markdown and can only be read as pages on GitHub. A program that makes a site of them also shows how the language serves for work on text and files. It needs a reader of Markdown, whose specification, CommonMark, is long because of cases that these documents never have, and which lets HTML through as it is.

**Decision.** The generator is a program written in Istle, in `projects/static-site-generator/`, whose reader is a module that other programs can use.

- **Which Markdown.** What the documents of Istle use and what is common elsewhere: headings with `#`, lists, tasks, tables, quotes, rules, blocks of code, strong text, emphasis, code, links, images and line breaks. *Istle Static Site Generator* lists it. It follows CommonMark and the tables of GitHub in what it reads, without aiming to conform.
- **The rest is text.** What the reader does not know shows as it was written. No text is an error or a fault, so quotes and lists go down to 32 levels, as do strong text and emphasis.
- **HTML is text.** There is no option to let it through. Every text is escaped, and only relative addresses and those of `http`, `https` and `mailto` become links. The writer of HTML checks the addresses again, for data that a program made.
- **Documents are data.** `read-markdown` gives vectors that start with their kind, such as `[:heading 1 "start" ["Start"]]`, which `match` takes apart, and `html-of` writes them. A program can change a document in between, as the generator does with links.
- **Time.** It grows linearly with the text, for any text. The pieces of a text come from a single search with a pattern (ADR-059), which takes about a fifth of what a loop over the bytes does.
- **The page** is a function in Istle, which another program can replace, and not a file with gaps, which would need a notation of its own.
- **Ids** of headings are those that GitHub gives, so that links to them work in both places.
- **Files.** The generator never deletes, and replaces only what is in the list that it keeps in the directory of the site. Anything else in the way stops it before it writes.
- **Links** inside the site are checked at each run. A broken one does not stop the site, but the exit status is 1.
- **Titles in italics**, as these documents cite each other, become links only with an option.
- **API.** Neither `core/` nor `include/istle.h` changes.

Conforming to CommonMark would bring headings underlined, code by indentation, links by reference and lines that go on without a mark, which make the reader several times larger. Letting HTML through would let a document from outside put a script in a page. A library in C, such as cmark, would be a dependency, and would show nothing about the language.

**Consequences.**

- A document written for CommonMark can come out different, with its marks showing as text.
- What is not in the Markdown that the reader knows, such as a video, needs a layout or a program of its own.
- The shape of the data is an interface: a new kind of block or of inline breaks the programs that go through all of them.
- Pages of documents that are gone stay until somebody deletes them, though each run names them.
- The style is a string in a module, since a program cannot tell the directory of its source. Since ADR-090 it is a CSS file next to the module.

## ADR-070 — JSON performance: a parser of our own, pools that keep more, and strings that keep their hash

**Status:** Accepted

**Context.** Programs that serve a web API read and write JSON at each request. In a large document, most of the time was allocating: a pool kept 256 objects (ADR-034), and a document frees many thousands at once. In a small one the pools were already enough, and the time went to what the plugin and the core did for each value: a vector and a table grew one element at a time, each array had memory of its own while it was read, each string was copied twice, and the same keys were made and hashed again in every object.

**Decision.**

- **The pools keep more.** Besides 256 objects of each size, the pools of a context keep up to 8 MB more, together. They take objects of up to 640 bytes instead of 256, so that a full node of a vector and a table of 15 keys fit. Without a limit, a context would keep the size of its largest peak for as long as it lives. With 16 MB, reading a document of 1.7 MB took about 15% fewer instructions than with 8, for 7 MB more kept at rest.
- **A string keeps its hash,** and a buffer too, once something asks for it. They never change (ADR-004), and the hash takes the place that an object only uses while it is being freed, so nothing grows. A string that serves as a key many times, such as one written in a program, is hashed once.
- **Made at once.** `istle_vector` and `istle_table` give their memory its final size, for up to 32 elements or pairs.
- **The parser stays ours.** It looks at eight bytes at a time, makes a string straight from the document when it has no escapes, uses again the string of a key that it saw before, and reads a float of up to 18 digits without `strtod` when dividing two exact numbers rounds the same.
- **Not yyjson.** Reading the text, without making values, is at most 44% of what is left of reading a small answer, and that is all that it could save. It would not keep the messages and the positions of the errors (ADR-026), which would need this parser too. When writing, the program would still have to go through the values and sort the keys. It was not measured itself.
- **Nothing visible changes:** values, texts, errors, faults, steps and `include/istle.h` are the same (ADR-026, ADR-055).

Fewer handles, or a string that the core does not check again, would save more, but need functions that the public API does not have.

**Consequences.**

- A context keeps up to 8 MB of freed objects until it ends, besides 256 of each size, and these do not count in its limit of memory (ADR-055). After a document of 17 MB, a process at rest takes 94 MB where it took 66.
- A plugin or a part of the core that writes to the bytes of a string or a buffer after it was hashed would leave a wrong hash. `core_string_shorten` forgets it.
- A string belongs to one context, since its hash depends on the seed (ADR-021).

## ADR-071 — Properties: random inputs made of choices, and small failures

**Status:** Accepted

**Context.** A test (ADR-042) checks the inputs that its author thought of. The fuzzer of the project finds others, but only for the core. Checking what holds for any input needs values of a given shape and, when one fails, a smaller one, since a random input is hard to read. That takes running the code again after a fault, which nothing in Istle can do, but the command can.

**Decision.** `(property name (input generator ...) body...)` is a test that runs its body with many random inputs. It exists only where `test` does.

- **Inputs** have names in a list, as in `let`, so that a failure shows each one with its name. One can use those before it.
- **Generators are functions** without arguments, called while the inputs are made: `any-integer`, `any-float`, `any-boolean`, `any-string`, `any-keyword`, `any-buffer`, `any-vector`, `any-table`, `any-element` and `any-of`. A function of the program that calls them is one too. Calling one in the body is a fault, as what it gave would not show.
- **Choices.** Each generator takes numbers, the choices, which are random and are written down. The command looks for a smaller input by leaving out choices or lowering them, and running the generators with what is left. The choice 0 is always the simplest, and choices that run out are 0.
- **The same failure.** A smaller input counts only if it fails in the same place, or with an error of the same kind.
- **Contexts.** The runs that pass share one context, and each run waits for its fibers and calls what it gave to `after-test`. One that fails ends its context. The first failure has to happen again in a new context before the search, and so does the smallest one after it. If the first does not, the failure shows as it was, and says so.
- **Seeds.** Each run has the seed after that of the run before, and a failure shows that of its run, which `--seed` repeats at once. Without it, the seed is new each time. There are 100 runs, or what `--runs` says.
- **Time.** The limit of ADR-063 is for all the runs of a property and the search. During the search, an attempt has a second more than ten times what the first failure took, `limit-test-time` changes nothing, and there are 5,000 attempts at most.
- **API.** Neither `core/` nor `include/istle.h` changes. The generators are in `cli/`, as only `istle test` runs them.

Making the values smaller, instead of the choices, would give inputs that the generator never makes, such as an end before its start, unless each generator came with a function for it. Generators as data would need a second language to combine them. A new context for each run would keep the runs apart, but takes about 7 million instructions even in a small file, where a run over a vector of integers takes about 350,000. A fixed seed would never fail by surprise, and would try the same 100 inputs forever.

**Consequences.**

- `make test` and CI can fail for a defect that was there before, when a run finds it for the first time. The seed says how to see it again.
- State at the top level of a file goes from one run to the next.
- A body that gives `false` passes, as in `test`.
- The input shown is small, not always the smallest: two choices that have to change together, in ways other than being equal, stay as they are.
- Changing how a generator uses its choices changes what a seed gives. Seeds are for repeating a failure now, not for keeping: the input goes into a test of its own.
- The names of the generators are taken in files of tests, though a file can define them again.
- A macro cannot keep functions of its own, so `property` calls `property-code`, a global that programs have no use for, as `register-test` is.

## ADR-072 — More networking: datagrams, Unix sockets and the addresses of a host

**Status:** Accepted

**Context.** ADR-022 left out UDP and Unix sockets. A datagram is not a piece of a stream: it has a sender and a largest size, and it can be lost. A Unix socket of the stream kind is the same as a connection of TCP once it is made, but it has a file, with permissions, that stays on the disk when its program is killed. macOS and Linux also differ in ways that a program should not see.

**Decision.** The `networking` plugin gets seven functions, and `core/`, the event loop and `include/istle.h` do not change.

- **Datagram sockets.** `(open-datagram-socket host port)` gives a resource, not a stream that reads: `read-all` and `write-all` would lose the limits between datagrams and who sent each one. As a listener, it is a stream that can only be closed. `(send-datagram socket bytes host port)` sends, and `(receive-datagram socket limit)` gives a table with `:bytes`, `:address` and `:port`, or `nil` once the socket is closed. The limit follows the rules of `receive` (ADR-039).
- **Connected ones.** `(connect-datagram-socket host port)` only talks to one address, so the system drops what others send, and tells when nothing receives there. A client of DNS needs the first.
- **Addresses.** `send-datagram` takes them only as numbers. A name would take a thread for each datagram (ADR-022), and could give another address each time. `(host-addresses host)` looks a name up once, with the lookup that `connect` already had.
- **IPv4 over IPv6.** A socket at `"::"` receives both, and addresses of IPv4 look the same as in any other socket, so an answer can go back to the `:address` that came.
- **Sizes.** Up to 65,507 bytes over IPv4 and 65,527 over IPv6 on every system, though macOS takes 9,216 unless asked for more; what is larger gives an error of the kind `:too-large`. Receiving has room for the largest, so no datagram is cut.
- **Unix sockets.** `(connect-unix path limit)` and `(listen-unix path options)` give the connections and listeners of TCP, so `accept`, `close-writing`, TLS (ADR-029) and `serve-http` (ADR-028) work over them. They are functions of their own because a path in place of a host would leave the port without a meaning. `remote-address` gives a table with the `:path`, and an empty one for a client without a path, as most are.
- **The file.** The listener deletes it when it closes or is released, if it is still the one that it made. A path that is taken gives `:address-in-use`, and nothing is ever deleted to make room. A program can find out whether somebody listens by connecting, but on macOS a server that is alive and has no room refuses as a file left behind does, so doing it by itself could take the path of a live server.
- **Permissions.** Only the owner can connect, unless the option `:access` is `:group` or `:everyone`. They are set between `bind` and `listen`, when nobody can connect yet, whatever the process gives to new files.
- **Waiting without a descriptor.** Two waits have no end that the system tells: that of a full queue of the network, and on Linux that of a listener without room. The fiber tries again after 1 and 10 milliseconds.

A plugin of its own for Unix sockets would let an embedder give one without the other, but the types of connection and listener would then have to be shared between plugins.

**Consequences.**

- A program that needs a datagram to arrive has to ask for an answer and send it again.
- An embedder that already gives `networking` to code now also gives the services of the machine that listen at paths, and files of sockets, without the `files` plugin. *Istle Reference* says so.
- A server that was killed, even with Control and C, leaves its file, and the program has to delete it before listening again.
- A handler of `serve-http` receives `nil` as the `:address` and the `:port` of a client over a Unix socket.
- A socket that receives datagrams faster than its fiber takes them loses the rest without a sign.
- Broadcast, multicast, datagrams over Unix sockets, which macOS limits to 2,048 bytes and cannot wait for, names without a file, which only Linux has and which have no permissions, and other records of DNS are left out.

## ADR-073 — Names of plugins: a prefix, and a use in each file

**Status:** Accepted. It replaces the rules of ADR-019 and ADR-027 for the names of plugins, and the one of ADR-015 for `print`

**Context.** Every plugin put its names in one space, shared with the core and with the program. With more than 20 plugins, names began to carry the plugin inside them to stay apart, as `open-file` and `open-websocket` did, and nothing warned when two plugins took the same one. A program that gave another value to a name also changed the plugins that call it: after `(define reduce ...)`, `sum` faulted with a message about `reduce`, and neither `istle check` nor `istle lint` said anything. Reading a file did not tell which plugins it needs.

**Decision.** The names of a plugin start with its name and a slash, and each file declares the plugins that it uses.

- **Prefix.** `slice` of the plugin `text` is `text/slice`, and has no other name. The core adds the prefix when the plugin registers the name, so two plugins cannot take the same one.
- **Declaring.** `(use text)` declares a plugin, for the program, the module or the session of the REPL that has it. Writing one of its names without that is a fault when the expression is prepared, before any of it runs. `istle check` reports the first for each plugin, and `istle lint` a plugin that is declared and never called.
- **Short names.** `(use text slice)` also brings in `slice`, as `use` does with the names of a module. It is a fault if the name is already defined, unless it already has that same value. There is no form that brings in every name. A symbol after `use` is a plugin and a string is the path of a module, so neither hides the other.
- **Without a prefix.** Only the core and the plugin `prelude` have names without a prefix, and nothing declares them. `sequences` is a plugin as the others are.
- **Shorter names.** A name no longer repeats its plugin: `parse-json` is `json/parse`. The table below has all of them.
- **What a program defines is its own.** A `define` of a name of the core or of the prelude, in a program, makes a private name for the code after it, as it already did in a module. Plugins and other files keep the original. A name with the prefix of a plugin cannot be defined outside it.
- **The embedder.** `istle_embedder_load` runs an init function whose names have no prefix. `istle` defines `exit`, `program-arguments`, `test` and the others with it.
- **`print`** moves from the core to `standard-streams`, whose output it writes to. `print-to`, which takes the stream, stays in the core.
- **Plugins.** One written in Istle declares those that it calls, and defines names only at the top level of its source. A plugin that is not loaded can be declared there, so that `http` works without `tls` until something asks for `https://`.
- **ABI 4.** `istle_function_register` and the functions like it take the name without the prefix, and those that read a name take the whole one. Plugins built for ABI 3 are refused, since their names would change without a warning.

Bringing in the names without a prefix by default would keep the calls short, but the first conflict would come back in each file, and a new function in a plugin could break a program. Prefixes by convention, which ADR-019 refused for the punctuation, would leave each plugin to follow it. A dot, as in `text.slice`, already marks the unique symbols.

**Names.** Those without an arrow only got the prefix.

| Plugin | New names | Only the prefix |
| --- | --- | --- |
| `binary` | `parse-binary` → `binary/parse`, `binary-of` → `binary/of`, `binary-size` → `binary/size` | `checksum`, `hexadecimal-of`, `parse-hexadecimal`, `base64-of`, `parse-base64`, `base64-url-of`, `parse-base64-url` |
| `clock` | None | `sleep`, `running-time`, `current-time`, `every` |
| `command-line` | `command-help` → `command-line/help` | `parse-arguments` |
| `compression` | `compressed-writer` → `compression/writer`, `compressed-reader` → `compression/reader` | `compress`, `decompress` |
| `cryptography` | None | `digest`, `authentication-code`, `derive-key`, `encrypt`, `decrypt`, `hash-password`, `password-matches?`, `same-bytes?` |
| `dates` | `date-of` → `dates/of`, `date-text` → `dates/text` | `time-of` |
| `files` | `open-file` → `files/open`, `delete-file` → `files/delete`, `file-exists?` → `files/exists?`, `rename-file` → `files/rename`, `file-details` → `files/details`, `resize-file` → `files/resize`, `lock-file` → `files/lock`, `persist-file` → `files/persist` | `list-directory`, `create-directory`, `delete-directory`, `read-at`, `write-at`, `persist-directory` |
| `http` | `serve-http` → `http/serve`, `request-http` → `http/request` | `parse-url-path`, `url-path-of`, `parse-query`, `query-pairs`, `query-of` |
| `isolation` | `evaluate-isolated` → `isolation/evaluate` | None |
| `json` | `parse-json` → `json/parse`, `json-of` → `json/of` | None |
| `networking` | None | `connect`, `listen`, `accept`, `listening-port`, `remote-address`, `close-writing`, `connect-unix`, `listen-unix`, `open-datagram-socket`, `connect-datagram-socket`, `send-datagram`, `receive-datagram`, `host-addresses` |
| `randomness` | `random-integer` → `randomness/integer`, `random-float` → `randomness/float`, `random-buffer` → `randomness/buffer`, `random-generator` → `randomness/generator` | `shuffle` |
| `repl` | `repl` → `repl/start` | `name-description`, `describe` |
| `sequences` | None | `concatenate`, `reverse`, `range`, `take`, `drop`, `sort`, `sort-by`, `sum`, `minimum`, `maximum`, `reduce-by`, `group-by`, `count-by`, `pairs`, `table-from-pairs`, `map-values`, `update`, `get-in`, `put-in`, `update-in` |
| `sqlite` | None | `open-database`, `query-database`, `execute-statement`, `run-transaction` |
| `standard-streams` | `standard-input` → `standard-streams/input`, `standard-output` → `standard-streams/output`, `standard-error` → `standard-streams/error` | `print` |
| `system` | None | `start-process`, `wait-process`, `stop-process`, `environment-variable` |
| `terminal` | `take-terminal` → `terminal/take`, `terminal-size` → `terminal/size` | `read-key`, `draw-screen`, `styled-text`, `text-width` |
| `text` | `text-of` → `text/of` | `number`, `slice`, `position-of`, `split`, `join`, `upper-case`, `lower-case`, `trim`, `replace` |
| `text-patterns` | `match-text` → `text-patterns/match`, `find-text` → `text-patterns/find`, `find-all-text` → `text-patterns/find-all`, `replace-text` → `text-patterns/replace` | None |
| `tls` | `tls-client` → `tls/client`, `tls-server` → `tls/server` | None |
| `websockets` | `open-websocket` → `websockets/open`, `accept-websocket` → `websockets/accept`, `close-websocket` → `websockets/close`, `websocket-protocol` → `websockets/protocol` | `send-message`, `receive-message` |

**Consequences.**

- Every program and every plugin written before has to change. There is no period with both names.
- Calls are longer, and each one tells where its function comes from. *Istle Reference* suggests bringing in `print` and writing the others whole.
- A program can no longer redirect `print` by giving `standard-output` another value; it calls `print-to`.
- A definition of a name of the core or the prelude no longer reaches functions of the program that came before it.
- Such a definition means itself where it writes its own name, as in a module, so one that wraps the original gives it another name first: `(define whole-map map)`.
- Isolated code (ADR-056) declares its plugins too, besides receiving them in `:plugins`.
- A name such as `text/slice` always has the same value, which leaves room for direct calls (P79 in *Istle Roadmap*).
- An empty program executes 47.2 million instructions to start where it executed 46.8, and a program that calls plugins as many as before.

## ADR-075 — Patterns by type in `match`

**Status:** Accepted

**Context.** The patterns of ADR-045 choose by the shape of a value and by fixed values, but not by its type. Code that takes a string or a buffer, or a list or a vector, wrote chains of `if` with `type-of`, a `match` on the type that could not name parts, or a `where` that asked for the type of a name. A keyword in a pattern is already a fixed value, so a type needs a word around it.

**Decision.** `(type :integer pattern)` fits a value of that type that also fits the pattern inside, most often a name.

- **Types.** They are the keywords that `type-of` gives, all of them, written in the pattern. An expression or a name cannot stand for one.
- **Several types.** `(type (or :string :buffer) text)`, with the `or` that patterns already have. No word stands for a group of types, such as numbers.
- **The pattern inside.** Any pattern of `match`, as in `(type :vector [a b])`, which no list fits. Without one, as in `(type :nil)`, the pattern only asks for the type.
- **Nesting.** It can be wherever another pattern can: in a vector, as the value of a key, in an error or in another pattern by type. `where` still goes only around the whole pattern.
- **Mistakes.** A type that does not exist is a fault when the form runs, as other mistakes in patterns, even if another pattern would fit. `istle check` finds it before.
- **Only in `match`.** `let`, `loop`, `function` and `macro` choose nothing, so there it would only check arguments, which `assert` does.

Macro expansion takes it out as it does the others: the function that compares the value with the pattern also asks for the type, and a name inside stands for the value itself, with nothing more to run. The machine, the compiler and `include/istle.h` do not change.

The name of the type as the word, as in `(integer number)`, would be shorter, but `(table ...)` and `(error ...)` already mean something else. `of-type` says no more than `type`. The name before the type would put the short part after a pattern that can be long. Types one after the other, as in `(type :string :buffer text)`, would leave in doubt whether the last keyword is a type or the pattern inside. Names and patterns inside `or` stay in *Istle Ideas*: several types need none.

**Consequences.**

- `type` is one more word of the patterns of `match`, even where a program gives that name to something else. It was a fault there before, so no program changes.
- A pattern by type can come before others, as `match` never takes it for one that accepts everything, even with every type in it.
- A new type of the runtime is known to these patterns as soon as `type-of` gives it.
- Choosing by type with a pattern executes about half of the instructions that `where` with `type-of` does, and fewer than a chain of `if`.

## ADR-076 — HTTP uploads and connections: connections kept, forms with files and compressed responses

**Status:** Accepted

**Context.** The client of the `http` plugin (ADR-028, ADR-058) opens a connection for each request. Over TLS, the handshake then costs over a hundred times what the request does. A form with files, which every browser sends as `multipart/form-data`, had to be taken apart by each program, and a mistake there is a hole in its security. Responses went as they were, although text compresses to a tenth and `compression` was already there (ADR-064).

**Decision.** Three additions to the plugin, each of which a program asks for. What `http/serve` and `http/request` did without them stays the same.

*Connections.*

- **A value holds them.** `(http/connections options)` gives a value that goes in the `:connections` of requests, and `close` closes those that wait. A request with a closed one is a fault, as with a stream.
- **What makes two requests share one:** the scheme, the host, the port, `:trust` and `:limit`, since a connection keeps those that it was opened with. A request with `:upgrade` always opens its own.
- **When it is kept:** once the body of the response is closed after it was read to its end, unless the server is on HTTP/1.0, asked to close it, ended the body by closing or sent more than the response.
- **How long:** `:idle-limit`, 30 seconds unless given, and `:count-limit`, 32 in all unless given, where a new one takes the place of the oldest. No fiber watches them, so they never keep a program from ending, and those that expired close when the value is next used.
- **Before using one again,** the plugin looks whether it has something to read. A server has nothing to say before a request, so its end, an error or any byte means that it cannot serve.
- **Sending again.** A server can still close it while the request is on its way. When a connection that was used before ends without a byte of the answer, the request goes once more, over a new connection, if its method is `GET`, `HEAD`, `OPTIONS`, `PUT` or `DELETE`, which count once however many times they arrive, and its body is not a stream. Any other gives the error to the program, as the server may have done what it asked. A limit of time that runs out is never a reason to send again.

*Forms with files.*

- **Reading.** `(http/parse-multipart request options)` gives a vector of parts with `:name`, `:headers`, `:body` and maybe `:file-name`. `(http/receive-parts request action options)` calls the action with each part, whose `:body` is a stream until it returns, skips what it did not read, and gives the results. Both take a whole body or a stream.
- **Limits.** 100 parts unless `:count-limit` says otherwise, 8 KiB for the headers of each, and `:part-limit` for its body, without one unless given, since `:body-limit` already covers the whole.
- **Strict.** Only `multipart/form-data`, with a boundary of up to 70 bytes. A part without a name, a parameter that repeats, a header that is not valid or a body without its last delimiter is `:invalid-multipart`. Two programs that read the same form in two ways are how files get past a check.
- **Names** are as the client wrote them. Between quotes, a backslash means itself, as in what browsers send, and `filename*` is ignored, as RFC 7578 asks.
- **In a server,** a handler that gives `:invalid-multipart` answers with 400, and one that gives `:too-many-parts` or `:part-too-large` with 413, as they are failures of the client. Other errors are still 500.
- **Writing.** `(http/multipart-of parts)` takes the same parts, with whole bodies, and gives a table with the `:headers` and the `:body` of a request. The boundary has 128 random bits, so whoever chooses the contents of a part cannot write it there. Quotes and line breaks in names go as browsers write them, so a name cannot add a header.

*Compressed responses.*

- **The handler asks,** with `:compress true` in a response. Over TLS, the size of a compressed response that mixes a secret with text from outside reveals the secret little by little (the attack called BREACH), and only the handler knows when it does. An option for the whole server would hide that choice.
- **When it happens:** if the client accepts zstd or gzip, the body is whole and has at least 1 KiB, the status is not 206, there is no `content-encoding` yet, and the result is smaller. Between formats that the client likes the same, zstd goes first. The levels are 3 for zstd and 1 for gzip, whose level 6 takes almost twice the instructions for 2% less.
- **Headers.** Each response that asked has `vary: accept-encoding`, and a strong `etag` becomes a weak one, since the bytes are others.
- **The client asks,** with `:decompress true`. The response comes without `content-encoding` and `content-length`, `:body-limit` holds for the bytes that arrive and for those that come out, and the errors are those of `compression`. A format that the plugin does not know stays as it came.
- **`compression` is not required.** As with `tls`, a program that embeds HTTP alone does not carry zlib and zstd, and asking for either of these without it is a fault.

*The parts in C.* The connections that wait and the reader of parts are in C, since only C can make streams. Neither `core/` nor `include/istle.h` changes, and the ABI stays at 4.

Keeping connections by default, in a state that nobody sees, would be faster for programs that do not ask, but would change when each server sees a connection close, and leave nothing to close them with. A limit for each origin would not hold for a program that visits thousands of them. Always compressing by the type of the content would need a list of types, and would leave the secrets to chance.

**Consequences.**

- With `:connections`, a request that is not repeatable can fail because the server closed the connection at that moment, which a new connection would not. It is rare, as the connection is checked first.
- A program that stops making requests can leave up to 32 connections open until it closes the value or lets go of it.
- A redirect whose body has something closes its connection, since the plugin does not read it.
- A `:file-name` can be `../` or empty, and a program that uses it as the name of a file has to check it.
- A form that is sent has to fit in memory.
- The `http` plugin now takes random bytes from the operating system, for boundaries.
- Compressing holds the other fibers back for each 64 KiB at most, as in `compression`.
- Left out: parts that are streams when sending, compressing bodies that are streams, which needs a way to push out what was written (ADR-064), and compressed requests.

## ADR-078 — Names on the stack: frames only for functions that make others

**Status:** Accepted

**Context.** After ADR-066, most of the time of code that calls functions is the call itself (*Istle Benchmarks*). Each call moves its arguments from the stack of the fiber to a frame of names (ADR-032), which it allocates and frees, and each name of a `let` takes one more frame. A frame is only needed after the call when a function made inside it keeps it. In the programs measured, about 96% or more of the calls in Istle are of functions that make none.

**Decision.**

- **Which code.** The compiler puts the names of a code on the stack of the fiber when no `function` or `macro` is inside it. That holds for functions, macros and top-level forms, and is decided once for each. Any other code keeps the frames of ADR-032 for all its names.
- **Where they are.** The function and its arguments stay where the call left them. The value of a `let` or of the start of a `loop` stays where it was calculated, and that place, which the compiler knows, is its slot. `again` moves the next values down to the slots of its loop. Four instructions do this: two read a name, one of them at its last use (ADR-034), one leaves names, and one is `again`.
- **Names from around the function** are still found in the frames that it keeps.
- **References.** The function on the stack keeps its code and its scope, so a call counts neither. In a call with frames, the function keeps the code as well.
- **Pauses and faults.** The stack belongs to the fiber, so a pause leaves the names there, and a fault or cancelling the fiber drops them with its other values. Positions and callers come from the activations, as before.
- **Tail calls** (ADR-012) drop the names of the call that ends and move the new function and its arguments to their place, between code of either kind.
- **Rare work stays out of the loop of the machine:** calls with frames, and the end of a fiber. In the loop, it takes registers from the instructions that run often, and prototypes changed by up to 5% with it.
- **Kept as they are.** The tree walker keeps its frames and stays the oracle (ADR-033). `istle check` reads the bytecode with frames (ADR-047).

Frames with only the names that a function keeps, and the others on the stack, would reach the 4% or fewer that are left, but each name would have two possible places. Allocating frames without leaving the machine saved 12% in `calls.ist` by itself, and nothing that matters once the frames are gone.

**Consequences.**

- Nothing visible changes but one thing: a limit of memory (ADR-055) can stop a program a little earlier or later, as names count in the stack of the fiber and not in frames. The limits of steps and nesting stop it at the same place.
- Adding a `function` inside a function makes its calls more expensive, as they were before.
- The compiler has to know how many values are on the stack at each point, also after an expression that always faults. A mistake there would read another name, and the oracle and the fuzzer look for it.
- An instruction that reads or binds names exists in two forms, for the stack and for frames.

## ADR-079 — OpenSSL when it is used: opened at the first use, not linked

**Status:** Accepted

**Context.** `istle` always has the plugins `tls`, `cryptography` and `websockets`, so every start loaded the libraries of OpenSSL (ADR-029), though few programs use them. On macOS that took 27 of the 47 million instructions of a program of one expression, more than all the rest, and on Linux 0.7 of the 2.5 million outside the kernel.

**Decision.** The plugins open OpenSSL with `dlopen` the first time that a program calls a function that needs it. Nothing links with it.

- **Shared code.** `plugins/openssl/` is not a plugin. It has the list of the functions of OpenSSL that the three plugins call, a table with their addresses, and what gives OpenSSL the allocator of the core, which each plugin repeated. The plugins still call each function by its name. One that is missing from the list does not compile or does not link.
- **Two libraries.** `cryptography` and `websockets` open only `libcrypto`, and `tls` opens `libssl` too, which takes longer.
- **Which library.** The one that linking would have recorded: on macOS the path that the library declares as its own, and on Linux its name with its version, such as `libssl.so.3`, in the directories of the system. `make` links a small program with OpenSSL, which never runs, and reads the names from it. No option or variable of Istle changes them, so another library can take its place only where it already could.
- **Version.** The major version has to be that of the headers of the build, whose macros and types hold only for it, and every function of the list has to be there.
- **When it cannot be loaded,** `istle` starts, and each function that needs it is a fault that says why, such as `cryptography/digest: cannot load OpenSSL: ...`. It is not an error, since nothing that a program receives causes it, as with an operating system without random bytes (ADR-021), and functions such as `cryptography/digest` never give errors. The process does not try again. Wrong arguments give the faults that they gave before.
- **Once for the process,** whatever the fiber, the context or the thread that comes first, and never closed. So the threads of `cryptography/hash-password`, and the wait for them when the process ends, work as ADR-057 says.
- **Embedding.** This is the only way: a program that embeds one of the three plugins links `build/obj/plugins/openssl/openssl.o` with it, and no longer needs `-lssl -lcrypto`. If the program uses the same shared library itself, both share it, with the allocator that it already has.

Linking OpenSSL statically would save most of the same instructions, but make the executable 5 MB larger, and each fix of its security would need a new build of Istle. Letting the linker of macOS load it later saved little, and Linux has no such thing. Moving the three plugins to a library of their own, linked with OpenSSL, would need no table, but `istle` would no longer be a single file. Keeping linking as an option would be a second way to build and to test, for programs that nobody has written yet.

**Consequences.**

- A program that does not use OpenSSL executes less than half of the instructions to start on macOS, and about 30% fewer on Linux.
- A program that uses `cryptography` or `websockets` without TLS also starts with fewer, since it never loads `libssl`. One that uses TLS executes less than 1% more.
- Fixes of security of the OpenSSL of the system still reach Istle without a new build.
- A system without OpenSSL, or with another major version, runs every program that does not need it. The problem shows only when a program does.
- A program that links OpenSSL statically for itself does not share it with the plugins, which open that of the system.
- A new function of OpenSSL in a plugin has to go into the list in `plugins/openssl/openssl.h`.

## ADR-080 — Trees of directories: deleting by descriptors, and symbolic links as themselves

**Status:** Accepted

**Context.** Deleting a directory with what it has inside was left to programs, which walked it with `files/list-directory` and `files/details`. Those follow symbolic links, so the version in the tests of the static site generator deleted files outside its tree through one, and no function told that a path was a symbolic link. Checking first would not be enough: another program can put a symbolic link in the place of a directory between the check and the deletion, which is how programs that delete temporary files have been led to delete others.

**Decision.** Two functions and an option in the `files` plugin.

- **Creating.** `(files/create-directories path)` creates a directory and those above it that are missing. One that is already there is no error, unlike in `files/create-directory`, since the program only asks that it exists.
- **Deleting.** `(files/delete-tree path)` is a function, not an option of `files/delete-directory`, so that whoever reads the code sees that everything goes.
- **By descriptors.** Each entry is deleted or opened by its name in a directory that is already open, with `unlinkat`, and with `openat` and `O_NOFOLLOW`, never by a path. Going back up is through `..`, after checking that it is the directory that the deletion came from, by its device and number. So a symbolic link leads nowhere, whenever it is put there, and three descriptors are enough for any depth.
- **The root.** A symbolic link, or a file, as the path gives `:not-directory`, also with `/` after it. The kind is new, for these two functions, since the others give `:not-found` there, which programs read as something already deleted. The directories above the root can be symbolic links, as in any path.
- **Refused paths.** Empty, `/`, and those that end in `.` or `..`, whose directory a reader of the code cannot see.
- **Other file systems.** The deletion stops at a directory of another one, before going into it. A disk mounted in the tree could not be deleted anyway, and would only lose what it has.
- **Failures.** The first one stops the deletion, with the path of what failed. An entry that is no longer there is no failure. Names that are not UTF-8 are deleted too. A path with one cannot be a string, so the error has that of the closest directory above.
- **The other fibers.** The deletion runs in the thread of the program, for 5 ms at a time, and takes a step of ADR-055 for each entry. When its fiber is cancelled, it deletes nothing more.
- **Symbolic links.** `(files/details path :itself)` describes one, as `:symbolic-link`. Without the option nothing changes, since programs count on following them.
- **The static site generator** no longer goes into symbolic links to directories, which could lead it in circles, and still reads those to files, as `istle test` does. It counts one that leads nowhere, where a page would go, as a file that it did not write.
- **API.** Neither `core/` nor `include/istle.h` changes, and the ABI stays at 4.

A thread would not hold back the other fibers at all, but it would go on deleting after its fiber is cancelled, and outside of the limits. Going on after a failure, as `rm` does, would leave less behind, but needs a list of errors for a result that is a failure anyway. A descriptor kept for each level would make `..` unnecessary, and a deep tree would run out of them.

**Consequences.**

- A directory that another program moves out of the tree while the deletion is inside it still loses what it has. No call of the system prevents that. The deletion then stops, as it cannot go back up.
- A directory of the same file system mounted inside the tree, which Linux calls a bind mount, looks like any other, and what it has is deleted.
- A single call of the system still holds back the other fibers, as in the rest of the plugin (ADR-037).
- A site whose documents were gathered with symbolic links to directories loses those pages.
- Creating and reading symbolic links wait in *Istle Ideas*.

## ADR-081 — Web framework: routes and HTML as data, and safe answers to what comes from outside

**Status:** Accepted. ADR-085 lets a server go on after the fault of a handler

**Context.** `http/serve` gives every request to one handler (ADR-028). Each program chose by itself what to do with a method and a path, joined HTML as text, and wrote cookies by hand, which is where holes in security come from. A response could not even set two cookies: headers are a table of strings, and `set-cookie` is the one header whose values cannot be joined with a comma. A fault ends the whole program (ADR-014), so a value from outside that reaches one, such as a line break in a `location`, stops a server.

**Decision.** Three small modules in `projects/web-framework/`, and one key more in the responses of `http`.

*Cookies in `http`.*

- **`:set-cookies`,** a vector of strings, in the responses of `http/serve` and of `http/request`. Each one is a header of its own. The server faults if the headers have `set-cookie` as well. The client always gives it, and still joins the values in the headers.
- `:headers` stays a table of strings. Letting a value be a vector would have made every program that reads headers expect both.

*Routes.*

- **A route is data:** `["GET" ["users" :name] show-user]`. The path is a vector as `http/parse-url-path` gives it, with keywords as parameters, so there is no notation inside strings and nothing to parse.
- **The first route that fits wins,** as in `match`. One that could never be reached is a fault when the handler is made, so that the order cannot hide a mistake.
- **By itself** it answers 404, 405 with `allow`, and 400 for a path that is not valid. `HEAD` uses the route of `GET`.
- **A middleware is a function** from a handler to a handler. The framework has nothing for it, since a call already joins them.
- **Errors** of a handler pass as they are, for a middleware or for `http/serve`, except that of a form that is not valid, which is 400.
- **Requests from other sites** that may change something receive 403, by what browsers say in `sec-fetch-site` or `origin`, with `:origins` for exceptions. It is on unless the program says otherwise, needs no token in the forms, and follows `websockets/accept` (ADR-065).

*HTML.*

- **Only data,** without templates in text. A vector that starts with a keyword is an element, so what comes from JSON, which has no keywords, never becomes one.
- **Every text is escaped.** `[:raw text]` is the only way around it, easy to find in a program.
- **An address** with a scheme other than `http`, `https` and `mailto` is left out with its attribute, and not a fault, as it may come from outside.
- **Code,** in `script`, `style` and attributes such as `onclick`, cannot be made safe by escaping, so text there is a fault, which the program that wrote it sees at once.

*Cookies.*

- **`HttpOnly`, `Secure`, `SameSite=Lax` and `Path=/`** unless the options say otherwise. The value is encoded, so it can be any text.
- **Signed** with `:key`: HMAC with SHA-256 over the name, the value and, with `:max-age`, when it ends. A value that does not hold is read as `nil`.

*Redirects.* `redirect-to` receives the parts of a path, and not an address, so what comes from outside cannot lead to another site, nor break a header.

*Errors and faults.* In all of the framework, what a request can cause is an error or an answer, never a fault. Faults are left for what only the source of the program can write: names, routes and options.

Paths such as `"/users/:id"` would be shorter, but are a notation of their own. Letting text win over parameters whatever the order would be one more rule to remember. Tokens in forms work in browsers too old to say the origin, but every form has to carry one, and a program can forget it.

**Consequences.**

- Two modules that use the framework agree only on tables and functions, so any of the three modules can be replaced.
- A route for `GET` that changes something is not protected from other sites, and neither are browsers that say no origin at all.
- A signed cookie that was copied counts until it ends, even after signing out, since the server keeps nothing.
- Images in `data:` need `[:raw text]`.
- In development without `https`, Safari needs `:secure false`.
- The modules are copied into each program, as modules have no search path (ADR-027), and the framework escapes HTML with a function of its own, as the static site generator does. Since ADR-090 they are a package, whose `html` writes the pages of the generator too.
- A program that compares or prints a whole response of `http/request` sees one key more.

## ADR-082 — Istle for services: a standard library, and embedding no longer a goal

**Status:** Accepted. It supersedes ADR-001 and revises ADR-010 and ADR-055

**Context.** Istle began as a small language to embed in programs in C, as Lua and Janet are, so everything but the core was a plugin that an embedder could leave out (ADR-001). What it grew into is something else: HTTP, TLS, SQLite, cryptography, a web framework, tests and a language server, all in one executable that always has every plugin. Being embeddable still costs: an API with a promise to code of other people, handles in each call (ADR-010), and choices made for hosts that do not exist.

**Decision.** Istle aims at network services and command-line tools, where it competes with Node.js and Java. Embedding it in other programs is no longer a goal.

- **Out of the target.** Graphical interfaces, Android and numeric computing.
- **Standard library.** What were plugins are the **libraries** that it is made of, in `libraries/`. Every program has all of them, with the version of the language. A file still declares those it uses, and names keep their prefixes (ADR-073).
- **The core** still performs no I/O and never depends on a library. That keeps it easy to test and to fuzz, not open to be embedded.
- **The API is internal.** `include/istle.h` can change whenever the project needs it, with nothing promised to code of other people. It has no version of the ABI, since the core and the libraries are always built together. The code that creates a context is its **owner**: `istle`, `isolation` or a test.
- **Contexts stay separate.** Tests, `isolation/evaluate` and workers need them, and so do the limits of ADR-055. Isolated code still gets only some libraries, which the option `:libraries` chooses.
- **Packages** hold only Istle code at first, and come from Git with no central registry and no scripts of installation.
- **Parallelism** will be workers, each with a context and a thread of its own, that exchange copies. Sharing memory between threads, as Java does, would make every count of references atomic (ADR-005).

Keeping both goals would leave each choice between speed and a stable API open again. Letting packages bring code in C now would freeze an ABI before the calls to the standard library get faster.

**Consequences.**

- Existing programs in Istle change only if they give `:plugins` to `isolation/evaluate`, which is now `:libraries`, or read the messages that said plugin. There is no period with both names.
- *Istle Embedding* is gone. *Istle Reference* has what it said about limits and about what each library reaches.
- The word library also names those of the system, such as that of OpenSSL, which the documents call shared or system libraries.
- Programs in C that embed Istle can break with any version.
- The project can replace handles by direct calls where measures justify it (P79 in *Istle Roadmap*).
- Without packages in C, what needs a library of the system has to enter the standard library, with an ADR.
- Copying large messages between workers has a cost that shared memory would not have.
- Competing with Node.js and Java takes more than this decision: the phases P78 to P93 hold the rest.

## ADR-083 — Direct calls to the standard library: values without handles, and counts declared

**Status:** Accepted. It revises ADR-010 and extends ADR-034 and ADR-047

**Context.** A call of a function of a library took more than twice as long as one of the core. `(text/of "abc")`, which gives back its argument, took 386 instructions, against 166 of `(length "abc")`, and `(text/position-of "abc" "b")` 687. Most of the difference went to opening a scope, making a handle for each argument and each result, and closing it (ADR-010). The functions of the core skip all of that, since they work on the values of the fiber (ADR-034). Since ADR-082, the core and the libraries are always built together, so hiding the layout of values from every library protects nobody outside the project. And `istle check` could not tell that `(text/slice x)` is wrong, as functions in C counted their arguments only when they ran.

**Decision.** The libraries that measures justify work on values directly, called as the functions of the core are, and every function in C of a library declares how many arguments it takes.

- **Target.** `text/of` of a string costs at most 10% more than `length`, and `text/position-of` at most 350 instructions. `json.ist` and `json-messages.ist` execute at least 20% fewer instructions, `text.ist` at least 10% fewer, and no program of `make bench` over 1% more.
- **A second header.** `include/istle_values.h` shows the layout of values, counts references, and makes and reads strings, vectors, tables and errors. Its names start with `core_`, as they are those that the core uses. `include/istle.h` stays as it is for everything else, and the other libraries include only that one.
- **Who owns what.** The caller owns the arguments, and the function owns what it gives back. A library that uses this header counts references by hand, also on the way to a fault or an error. Destroying a context aborts if something was not given back, so the tests find what leaks.
- **Which libraries.** `text` and `json`, whose functions are short and called often. The rest mostly wait for the system or do long work, where the call costs little. Another one moves when a measure shows that its calls matter.
- **The same path.** The compiler and the machine treat these functions as those of the core, with nothing new. A call still checks that the name holds a function when it runs.
- **Counts.** `istle_functions_register` takes a table with the name, the function, the least and the most arguments, the message of a wrong count and the documentation. The evaluators compare the count before calling, and the function no longer does. `istle check` reports a wrong count with that same message.
- **The core** keeps counting inside its functions, and `istle check` does not report wrong counts of them.

Finding the function when the code is compiled, without checking the name at run time, was measured too: it saves 1% of a call and needs new instructions. Making handles cheaper for every library saved only 5 to 10% of a call, and made `fibers.ist`, `grouping.ist` and `collections.ist` 0.3 to 0.4% slower. Hiding the layout behind functions, as `istle.h` does, would cost up to 23% of some calls. Moving every library at once would spread counting by hand over code where it gains nothing.

**Consequences.**

- `text` and `json` can break the count of references, which handles made impossible. The sanitizers and the check at the end of each context are what protects them.
- Changing the layout of values means changing these two libraries with the core.
- A wrong count faults with the same message, after the arguments are evaluated, as before. Only `terminal/read-key` and `terminal/draw-screen` change: a wrong count that used to say `expected a terminal` now says how they are called.
- A function that takes two counts but not the one between them, as `networking/send-datagram`, declares the whole range and checks the rest itself, so `istle check` does not find that case.

## ADR-084 — Supervised fibers: faults that end one fiber

**Status:** Accepted. It revises ADR-014, ADR-017 and ADR-055

**Context.** A fault ends the whole program (ADR-014, ADR-017). That suits a command, whose defect is better seen at once, but not a service: a defect in what one request does ends the work of all the others. Fibers share only cells, channels and resources, since values are immutable (ADR-004), so most of what a fiber was doing can be dropped without leaving the others in the middle of anything, as cancelling already does (ADR-035).

**Decision.** `(start-supervised function argument ...)` starts a fiber as `start` does. If that fiber faults, it ends with an error as its value, and the program goes on.

- **The value.** An error of the kind `:faulted`. Its message is that of the fault, with its place, and its context has the `:report`: the whole text that the program would have ended with, with the calls that led to the fault. `wait` gives it, and `try`, `error?` and `error-data` work on it as on any other.
- **What it held** is released, as when a fiber is cancelled: it leaves what it waits for, and a stream, a file or a transaction that only it referred to is closed or undone.
- **Nobody to receive it.** The rule of errors holds (ADR-017): an error that nobody can receive anymore, or that nobody did when the program ends, is a fault, which ends the program. No defect goes unnoticed.
- **Only its own faults.** Supervision is not inherited, since fibers have no parent: the fault of a fiber that a supervised one started with `start` ends the program. So does the fault of another fiber that runs while a supervised one is inside a function in C or a macro that runs the others.
- **What is of no fiber** still ends the program: fibers that all wait for each other, and a failure of the event loop.
- **Limits.** Going past the limits of memory, steps and time still ends the program, as they belong to all of it. That of nested calls belongs to each fiber, so it ends a supervised one like any other fault. Recursion without an end is a common defect, and ending the fiber gives back all that it took.
- **Without `start-supervised`,** nothing changes.

A form that catches a fault inside the fiber where it happens, as `try` and `catch` do in other languages, would bring back the exceptions that ADR-006 refused, and code would go on beside what the defect left half done. An option of `wait` would come too late, since a fault has to know whether to end the program when it happens. Letting the fibers that a supervised one starts inherit its supervision would make the meaning of `start` depend on who called the function.

**Consequences.**

- A program chooses, for each fiber, whether a defect in it is worth ending everything.
- What the fiber changed before the fault stays: cells, values sent to channels, files. A cell that two changes have to keep in step can be left with only one of them.
- A handler that starts fibers of its own has to use `start-supervised` for them too, with `(try (wait fiber))`, or their faults end the program.
- A fault that a library uses to refuse a wrong argument reaches the supervisor too, with the same message.
- An error of the kind `:faulted` can also be made by hand, with `error`. Isolated code is what tells the errors of others apart (ADR-056).
- The calls come as text, for people and for logs. Reading them as data waits for a need.
- ADR-085 uses it in `http/serve`.

## ADR-085 — Servers that survive faults: connections supervised, and faults reported

**Status:** Accepted. It revises ADR-028, ADR-065 and ADR-081, and uses ADR-084

**Context.** A defect in the handler of one request ended the server, and with it the requests of everybody else. ADR-084 lets a program choose which fibers survive their faults, but `http/serve` starts the fibers of its connections itself, so a program could only protect each handler by hand, and not what the library does with the response. A server that hides faults is no better: a defect that nobody sees is never fixed.

**Decision.** `http/serve` answers 500 after a fault of a handler, reports it and goes on.

- **What is supervised** is the whole of a connection, in a fiber that another one waits for. This covers the handler, a response that is not valid and what fails while a response is sent, such as a stream that was already closed.
- **The client** receives 500 without a body, and the connection closes, as after an error of the handler. When the response had started, the connection only closes, since a second one would be read as part of the first.
- **The report** goes to the standard error: the method and the path of the request, and the fault with the calls that led to it. The query is left out, as it may have secrets, and the bytes that a URL cannot have are encoded, so that no client can forge a line of a log.
- **`:report`,** an option, is a function that takes the place of the standard error. It receives the error of the kind `:faulted` and the whole request. When it faults or gives an error, both reports go to the standard error and the server goes on: a defect in a log should not stop a service.
- **Errors of the kind `:faulted`** that a handler gives count as faults of its own, since `(try (wait fiber))` is how it passes on those of its fibers. Other errors are still answered with 500 and not reported.
- **WebSocket.** The action of `websockets/accept` runs in a supervised fiber of its own, and the conversation closes with 1011 when it faults. The function of any other `:upgrade` is covered by the fiber of the connection.
- **What still ends the program:** a certificate or a key that cannot be read, which is a defect of the server and not of a request, going past a limit of the program, and the faults of fibers that a handler starts with `start`.
- **The web framework** has nothing new. A middleware of one line turns a fault into an error for those around it, and *Istle Web Framework* shows it.

A supervised fiber for each request would keep the connection open after a fault and take no memory while a connection waits, but small requests took about 50% longer in a prototype, against about 1% with one for each connection. Giving the fault to the program only through an option, with nothing written without it, would let a new server fail in silence. Letting the option choose the response too would make two ways of writing a page of error, since a middleware already does it.

**Consequences.**

- Each open connection takes one more fiber, about 4 KB, and each conversation over WebSocket another.
- An `assert` in a handler no longer ends a test by itself: the test sees a response of 500.
- What a handler changed before it faulted stays, as ADR-084 says.
- A program that wants to end at the first fault, to be started again by something else, calls `exit` in `:report`.
- A client that finds a request that faults can fill the log with reports. Limiting them is left to `:report`.

## ADR-086 — Measuring programs: samples in a second copy of the machine

**Status:** Accepted

**Context.** Finding what makes a program slow took a profiler of the operating system, which sees the functions of the runtime in C and not those of the program. A service needs to know which of its functions and lines take the time and the memory. Programs that are not measured cannot pay for it: the phase allows 1% more instructions, and what comes with each step already takes a part of every call (ADR-055).

**Decision.** `istle profile` runs a program and takes samples of the calls in progress. When the program ends, it writes a report, and a file for viewers with `--output`.

- **Asking.** A thread of the executable asks for a sample about each millisecond, only while the thread of the program is on a processor. The machine gives it at its next step.
- **Time** is that of the processor. Each sample counts for what the thread of the program took since the one before, so a function in C that runs for long gets all of its time in one sample. Waiting is of no function, and the title of the report has the real time too.
- **Memory.** The context counts every byte that it allocates, always. A sample comes each 32 KiB or so, by a number that varies, or a loop that always allocates the same would have them all in the same function.
- **A second copy of the machine.** `core/machine_profiled.c` compiles `core/machine.c` again, with places that look for a request before and after each function in C, at each step and at the end of each call. A program that is not profiled runs the first copy, where those places are empty.
- **What a sample has.** Up to 512 calls, from the innermost one outwards, each with its function and its line. Functions in C have their names. A tail call replaces its caller, as in faults (ADR-012), a fiber starts at its own function, and isolated code is all in `isolation/evaluate`.
- **The core** still has no clock and no threads. `include/istle.h` lets the owner of a context ask for a sample and receive it, and `cli/profile.c` does the rest.
- **The report** goes to the standard error: the 20 functions and the 20 lines that took the most time, with what they allocated.
- **The file** is in the format of pprof, compressed with gzip, with the time and the memory together.
- **The end.** The report comes after `exit`, a fault or a limit too. After `SIGINT` or `SIGTERM`, the thread writes it even while the program waits, and then lets the signal end the process, since that is how servers end.

Looking for a request in the only machine took 1.6% more instructions in `calls.ist` and 1.8% in `loop.ist`. Stopping at each step through the limits of ADR-055 would cost nothing to the others, but the profiled program executed up to 2.7 times as many instructions, most of them in calls, which would seem slower than they are. A signal of the system in place of the thread would interrupt calls of the system in every library. Folded stacks hold a single value and no lines, and the format of Chrome has no memory.

**Consequences.**

- The machine is in the executable twice, which with the profiler takes about 18 KB more. A change to `core/machine.c` has to keep the places of the samples right. The debugger has a copy of its own (ADR-089).
- A profiled program executes from 1% to 9% more instructions, the most where calls are short.
- Shares are estimates: a function with a few samples may have more or less than it shows. What the program does between two samples of memory is not seen at all.
- What libraries allocate for themselves is not counted, as with the limits, and neither is the time of other threads, as those of `sqlite`.
- Freeing a large value counts for the code that comes right after it.
- Only the machine takes samples, not the tree walker of the tests.

## ADR-087 — What belongs in the repository of the language: tools stay, packages leave

**Status:** Accepted. It revises where ADR-040, ADR-048, ADR-069 and ADR-081 keep their code

**Context.** `projects/` held two different things: the language server, which is part of what the language offers, and an event store, a web framework and a static site generator, which were written to prove and to test the language. Nothing said which was which, nor what a new program had to be to enter the repository. The programs cannot leave yet: without packages (P86, P87), another repository could only be used by copying it or by submodules of Git. They also find regressions, since `make test` runs their tests on both evaluators, and a change of the language often changes them in the same commit.

**Decision.** The repository holds what must change together with the language. Everything else written in Istle is a package, with a repository of its own.

- **What stays:** the core, the standard library, the `istle` executable, the tools of the language, the support for editors, and their tests and documents. The language server is a tool, since it shows what `check-source`, `lint-source` and the others like them in the executable find.
- **What leaves:** the event store, the web framework and the static site generator.
- **Now,** `projects/` is split into `tools/`, with the language server, and `packages/`, with the other three. `make test` runs the tests of both, as before.
- **Repositories.** P94 took each package to one of its own, with its document as `README.md`, its tests and its history: [istle-event-store](https://github.com/mbdamiate/istle-event-store), [istle-web-framework](https://github.com/mbdamiate/istle-web-framework) and [istle-static-site-generator](https://github.com/mbdamiate/istle-static-site-generator). The names of the packages have no `istle-`. The ADRs about them stay here, in the single file.
- **Regressions after that:** CI runs the tests of the packages at fixed commits, with a command separate from `make test`, which never needs a network. The benchmark of the event store keeps a fixed copy of it, so that its results can still be compared.

Taking the packages out now would trade one inconsistency for copies of code. Keeping them for ever would tie their versions to those of the language, and leave the packages of P87 without a real use. Moving the language server out too would let its version differ from that of the executable that it depends on.

**Consequences.**

- An editor that was set up with the path of the language server in `projects/` needs the new one, in `tools/`.
- Programs that copied a package do not change.
- A change of the language that breaks a package takes two steps: a new version of the package, and then that version in `tests/packages/`, whose lock file has the commits that CI uses.
- The repositories of the packages have no CI of their own until P89 publishes an `istle` to install (ADR-093). Until then, that of Istle tests the versions in `tests/packages/`, and a change in a package is tested by hand.
- CI needs GitHub to be reachable, to get the packages. `make test` does not.
- The colors of Istle in the static site generator leave with it. The test that they know every special form and built-in name goes to the command that tests the packages.

## ADR-088 — Statistics of memory: living objects counted always, and cells walked through when asked

**Status:** Accepted. It extends ADR-034, ADR-055 and ADR-086

**Context.** A service that runs for long and grows gives no hint of why. The context knows how many bytes it uses (ADR-055) and `istle profile` tells who allocated them (ADR-086), but neither tells what is still there. Values never change, so what grows in a program is what a cell or a channel holds, or a name bound again.

**Decision.** The context counts its living objects by type, always. A new library, `memory`, gives the counts, and finds how much each cell keeps when it is asked.

- **Counts.** Making an object adds one to its type, and freeing it takes one away. Only the number is counted: counting the bytes of each type as well took up to 2.2% more instructions in a prototype, over the 1% that a program that asks for nothing may pay.
- **`memory/statistics`** gives the bytes in use, the living objects by type, and the objects and bytes in the pools. It only reads counters, so a service can call it often.
- **Types** are the words of `type-of`, with `:frame` for the names of calls and `:code` for bytecode. A buffer counts as a string, and each element of a list, or part of an error, as a list, since the objects are the same. The nodes inside vectors and tables are left out: they say nothing that a program can act on.
- **`memory/cells`** gives a table for each line that made cells that still exist, with their number and the bytes of what they keep, the largest first. Each cell remembers the place of its call to `cell`, which is what tells one from another, as most have no name.
- **What a cell keeps** is found by walking through its value, each object once for each line, so what cells of different lines share counts in both. Another cell, a channel, a fiber and the code of a function are not part of it. What a function keeps from around it is.
- **Cost of the walk.** It takes a step for each object, and nothing else runs meanwhile. Only the objects with more than one reference have to be remembered, as the others can be reached only once.
- **The report of `istle profile`** ends with the same numbers. After a signal it has the counts of the last sample and no cells, because the thread that writes it cannot walk through values that the program may be changing.

Walking through the whole memory in place of counting would cost nothing to the others, but would stop a service for as long as it has objects, and could not be done after a signal. Counts by type alone would show that tables grow, and not where they are.

**Consequences.**

- Programs execute up to 0.7% more instructions, the most where many small objects come and go, and a cell takes 24 bytes more.
- Every place in the core that makes or frees an object has to count it. The builds of the tests abort when a context that is destroyed has any left.
- Channels appear only in the counts, and not with what they hold.
- Isolated code does not have the library, which `isolation/evaluate` can offer later.
- What libraries allocate for themselves is not there, as with the limits.

## ADR-089 — Debugging: a third copy of the machine, and lines marked by the compiler

**Status:** Accepted. It extends ADR-033, ADR-034, ADR-078 and ADR-086

**Context.** Finding why a program does the wrong thing took prints. A debugger has to stop a program at a line, at a fault or while it runs, and to show the calls, the names and the fibers of that moment. Names lose their place as the program is compiled (ADR-032, ADR-078), and nothing could interrupt the evaluation from outside. A program that is not being debugged can pay at most 1% more instructions.

**Decision.** `istle debug` runs a program and reads commands each time it stops.

- **A third copy of the machine.** `core/machine_debugged.c` compiles `core/machine.c` again, with the places where it can stop, as `core/machine_profiled.c` does with samples. That copy could have served here too, as ADR-086 expected, but looking for a stop at each instruction would have made its profiles less true.
- **Lines.** When there is a debugger, the compiler marks where each line of a function starts to run, with an instruction that does nothing else. Arguments that are only a name or a constant start no line. Each branch of an `if` has lines of its own, and each turn of a loop starts its first line again.
- **Names.** The compiler also keeps which names each instruction sees and where their values are. Without a debugger it does neither.
- **Values after their last use.** The machine still takes a value out of its name at the last use (ADR-034), or code that builds a collection in a loop would copy it at each turn, only in the debugger. The name then shows `(no longer kept)`. Numbers, booleans, keywords, symbols and `nil`, which have nothing to use again, stay.
- **Steps** follow the fiber that was running. `step` goes to the next line, also in the functions it calls; `next` to the next line of the same call, or to its caller once it ends; `finish` to the caller. The other fibers run when that one waits, and once it ends, the step ends at the next line of any. A tail call ends the call that makes it (ADR-012), so `next` goes on to the caller, except when a function calls itself, which is how some loops are written.
- **Faults.** The program stops at each fault before anything of the fiber is released, also in supervised fibers (ADR-084) and for what is of no fiber. It cannot go on from there: `continue` lets the fault do what it would have done.
- **On request.** Ctrl-C asks for a stop at the next instruction. While every fiber waits, the event loop wakes every 100 ms in the debugger to look for it. A second Ctrl-C before the stop ends the process, as a function in C is not interrupted.
- **Macros and libraries.** Code that a macro made is at the line of the call of the macro, and steps go over the expansion. The code of the libraries has no lines, so steps go through it and stop only in the functions of the program that it calls.
- **Commands** are whole words, without abbreviations. They come from the terminal itself, `/dev/tty`, and what they show goes to the standard error, so that the program keeps its input and its output. `--commands` reads them from a file, and at its end the program goes on without stopping.
- **Limits.** `--memory` and `--steps` work, and looking at the program spends neither. `--time` is refused, as the clock goes on while the program is stopped.
- **The core** still performs no I/O. `include/istle.h` gives the stops, calls, names and fibers as data, and `cli/debug.c` does the rest. P85 can use the same functions.

Stopping through the limits of ADR-055 would need no other copy, but steps are calls and turns of loops, not lines. Compiling without taking values at their last use would always show them, at the cost of loops that take the square of the time. Reading commands from the standard input would be simpler, and would leave none for the program.

**Consequences.**

- The executable has the machine three times. A change to `core/machine.c` has to keep the places of the debugger right as well.
- The clock goes on while the program is stopped, so timers and deadlines can pass meanwhile.
- A program that takes the terminal with the `terminal` library shares it with the debugger, and both suffer.
- Isolated code (ADR-056) is not debugged: it runs in a context of its own, as a single call.
- A source that cannot be read or expanded faults before it runs, so there is no stop, unless a macro of the program faulted.
- The fuzzer runs each program in the debugger too, looks at every name and compares what the program did.
- Left in *Istle Ideas*: evaluating code at a stop, changing values, stops with a condition, debugging tests and reaching a process that already runs.

## ADR-090 — Projects and packages: a file of data, and modules by the name of their package

**Status:** Accepted. It extends ADR-027. ADR-092 adds packages from repositories

**Context.** A module is found by its path from the file that uses it (ADR-027), so code of other people had to be copied into each program. A path to a directory outside the program would change with the place of each file, and nothing said what a directory of modules offers or needs. A module also could not find a file that comes with it, such as a style, since a path is from the directory where the program runs.

**Decision.** A directory with a file `project.ist` is a project, and a project that another one uses is a package.

- **The file** is a single form, `(table :name "blog" :modules [...] :packages (table ...))`, read as data and never evaluated. A key that it does not know is a fault, so a mistake never goes unseen. Only `:name` is required.
- **Packages** are a table by name, whose values are tables with a `:directory`. P87 adds other keys there for those that come from Git.
- **Using.** `(use (package web-framework) handler-of)` loads the main module, which has the name of the package, and `(use (package web-framework "html") html-of)` another one. The name is a symbol, as that of a library, and the module a string, as a path.
- **What a package offers** is its main module and those in its `:modules`. Asking for any other is a fault. Opening a module later breaks nobody, and closing one would.
- **Which project.** That of the nearest `project.ist`, in the directory of the file that has the `use` or above. Each package sees only the packages of its own project.
- **One name, one directory.** The name that a project gives to a package is the one that the package gives to itself, and a program with two directories for the same name is a fault. The directory is compared without its symbolic links, so a module runs once whatever path led to it.
- **Files of a package.** `(source-path "style.css")` is a new special form that gives a path from the directory of the source that writes it, as `use` does. It becomes a string before macros expand, so in a template it is from the source of the template. It needs no project and does not look for the file.
- **Commands.** `istle check`, `istle lint` and `istle test` without files take those of the project of the current directory, without the projects inside it. `istle check` also checks `project.ist`, and so does the language server.
- **The core** performs no I/O. It knows the form of `use` and asks its owner for the path of the module, with `istle_set_package_finder`. `istle_read` reads a source as data for the owner, and `istle_fault_at` faults with the place of something in it. `cli/project.c` does the rest.

JSON would let other tools read the file, but has no comments and no place in the layout of `istle format`. `(use "web-framework/html" html-of)` would be shorter, but could mean a directory of the program. Letting a project give a package another name would leave P87 without a name to choose versions by.

**Consequences.**

- `project.ist` no longer serves as the name of a module: `istle check`, `source-files` and the editors take it for a project.
- `source-path` is no longer free as a name in programs. The word `package` stays free, as it means something only inside `use`.
- Two versions of a package cannot live in the same program. Relaxing that later breaks nobody.
- Code that a macro puts together with `list` cannot have a `source-path`, as no source writes it.
- Isolated code (ADR-056) has no packages.
- The static site generator writes its pages with the module `html` of the web framework, and its style is a CSS file. It no longer has a second function that writes the elements of a page, but its reader of Markdown keeps its own.
- A package can still use a file outside its directory by its path. P87, which brings packages from other people, decides whether to refuse that.

## ADR-091 — Debugging in editors: an adapter in Istle, and the program in a process of its own

**Status:** Accepted. It extends ADR-048 and ADR-089

**Context.** `istle debug` reads commands in a terminal (ADR-089). Editors speak the Debug Adapter Protocol with an adapter, a process that they start and that speaks JSON on its standard streams, with the framing of the language server (ADR-048). While a program is stopped, its thread does nothing else, so whoever talks to the editor cannot be in the same thread. The program needs its own standard streams too.

**Decision.** The adapter is a program in Istle, in `tools/debug-adapter/`. It starts `istle debug --connect path`, another process, which connects to a Unix socket of the adapter and is told there what to do.

- **The connection.** Each line sent to it is a command, in the words that the terminal has, and gets one line of JSON as its answer. When the program stops, it sends a line with an event. `calls`, `names` and `show` take the fiber and the call as numbers, `parts` gives the parts of a value, `faults pass` and `faults stop` say whether to stop at faults, and `pause` asks for a stop.
- **A thread** of the process reads the commands, as the program may be running. It answers those that only change where to stop, and hands the others to the thread of the program, which runs them while it is stopped. It never touches a value.
- **The socket** is in the directory of temporary files, with a random name, open only to the user, and deleted once the program connects.
- **Where the program runs.** In a terminal of the editor by default, since Istle is for command-line tools too, and there it has an input and can use `terminal`. The other choice is a child of the adapter, whose output goes to the editor as events, with an empty input.
- **Values** open one level at a time, some parts at a time. They stay reachable until the program goes on.
- **Faults that pass.** `ISTLE_WAY_AS_BEFORE` lets the owner answer a stop as if it had not happened, so that a step in progress goes on over the fault of another fiber.
- **Order.** The adapter sends the event of a stop only after its answer to the request that let the program go on, or an editor would think that the program still runs.
- **The end.** The program ends with `SIGTERM` when the connection closes, so none is left behind by an editor that goes away, and a terminal that it took is given back.
- **Messages.** Reading and writing them is in `tools/messages/`, which the language server uses too.
- **Tests.** The adapter has tests that speak the protocol, in `make test`. `make editors-test` debugs a program in VS Code itself, with `@vscode/test-electron`.

Giving the functions of the debugger to programs in Istle would need the debugged program in the same process, whose stops would stop the adapter as well. An adapter in C inside the executable would need a parser of JSON again. Sending the commands through the standard streams of the program would take them from it, and a TCP port would be open to every user of the machine.

**Consequences.**

- The commands of the connection have no promise to anybody else: the adapter and the executable have the same version.
- A path with the end of a line in it cannot have a stop.
- A program in a terminal ends without telling its exit status to the editor.
- A stop belongs to a path as the editor writes it. A file reached by another path, through a symbolic link, does not stop.
- Steps follow the fiber that was running, although editors let their user choose another thread.
- The adapter waits 30 seconds for the program to connect, and gives up after that.

## ADR-092 — Fetching packages: tags of Git, the highest version asked for, and a lock file

**Status:** Accepted. It extends ADR-090

**Context.** ADR-090 lets a project use packages from directories that are already there. Packages of other people come from Git, with no registry and nothing that runs when they are installed (ADR-082). Two machines have to get the same content, two packages can ask for different versions of a third one, and what comes from a repository can be hostile.

**Decision.** `istle packages` gets the packages of a project from their repositories.

- **What a project writes.** `(table :repository "https://host/path" :version "1.4.2")` in its `:packages`. The version is that of the tag `v1.4.2`, always three numbers, without ranges or branches. A package is a whole repository, with its `project.ist` at the root.
- **Which version.** The highest one that the project or one of its packages asks for, and not the highest one that exists, as in Go. A version published later changes nothing by itself. Two versions are compatible when their first number is the same, or the first two when the first one is 0. Asking for versions that are not compatible, or for the same name from two repositories, is refused.
- **Directories.** A `:directory` in the project of the program takes the place of that package for all those from repositories, to work on both at once. Two directories for the same name are still a fault.
- **Where they go.** In `.packages/<name>/`, in the project of the program, with a `.gitignore` that leaves the directory out of Git.
- **The lock file,** `project-lock.ist`, has the repository, the version, the commit and a digest of each package, those of other packages included. Only that of the program counts. The digest is the SHA-256 of a line for each file, in the order of their paths, with the SHA-256 of its content and its path. A tag that moved, and files with another digest, are refused.
- **Commands.** `fetch` gets what is missing and checks what is there; it completes the lock file, or refuses to with `--locked`. `add`, `update` and `remove` also change `project.ist`, keeping its comments. `update` goes only to compatible versions.
- **Without a network.** Running a program never uses one: `use` faults when `.packages/` does not have what the lock file says, which a copy of the lock file in there tells at once. `fetch` uses one only for what is missing.
- **Git** is the command of the system, which already knows keys, passwords and proxies. The addresses are those of `https`, `ssh` and `file`, and a package that came from a network cannot ask for a `file`.
- **Hostile packages.** The files are read from the objects of Git, without a checkout, so no hook, filter or attribute has a say. A package is refused whole if it has a symbolic link, a submodule, a path with `..`, `.git` or control characters, two paths that differ only in the case of ASCII letters, or a package from a directory.
- **Paths.** In a package, wherever it came from, `use` and `source-path` cannot name what is outside its directory.
- **Its code** is in Istle, in `cli/packages.ist`, and part of the executable, with four functions in C that read projects. The core asks its owner about each path, with `istle_set_path_checker`.

A cache in the home of the user would share the packages between projects, but add a second place to look at, to clean and to trust. Choosing the highest version that exists would make the lock file the only thing that keeps a program as it was. Speaking the protocol of Git in Istle would need its own keys and passwords, for nothing that the command does not do.

**Consequences.**

- `istle packages` needs Git 2.12 or later, which has `protocol.allow`. Nothing else in Istle does.
- `project-lock.ist`, like `project.ist`, no longer serves as the name of a module.
- Each project has its own copy of its packages, and a new clone needs the network, unless the project keeps `.packages/` in Git, without its `.gitignore`.
- A program checks which packages are there, and not their contents, which only the commands do.
- The digest does not cover the permissions of files, and none is executable in `.packages/`.
- This is not a sandbox: a package runs with everything that the program can do, and can open any file with `files`.
- A large repository has no limit: what it takes is what Git gets for one commit.
- Paths that differ only in the case of letters outside ASCII, or in how Unicode writes them, are refused only by a system that takes them for the same one.
- A package in a subdirectory of a repository can come later, as another key.
- Packages that ask for each other in a circle can have no choice of versions that ends, which is refused with the way out: asking for a higher version in the project.

## ADR-093 — Versions: what an update can break, and programs that are already built

**Status:** Accepted. It extends ADR-082, ADR-087 and ADR-090

**Context.** Nobody could say which Istle they had, what a newer one would change, or which one a package needs. Istle ran only from its repository, after being built with the headers of four libraries. Before other people depend on it (P89), a version has to mean something, and installing it cannot ask for its source.

**Decision.** Istle has a version, with a promise, and programs that are already built.

- **The number** has three parts and the rule of packages (ADR-092). While the first one is 0, `0.2.0` can break what `0.1.0` promised, and `0.1.1` only corrects. After `1.0.0`, only a new first number breaks. It is in the file `VERSION`, and `istle --version` shows it. Between versions it is that of the next one with `-development`.
- **What is promised:** the language and the standard library as *Istle Reference* describes them, the commands and the options of `istle`, its exit statuses, and the formats of `project.ist` and `project-lock.ist`.
- **What is not:** the texts of faults and errors, whose kinds are promised, the reports written for people, such as those of `istle profile` and `istle doctor`, what goes through the socket of the debugger (ADR-091), the API in C (ADR-082), speed, and what the reference says that can change.
- **Deprecated names** go on working until at least the next version that can break, and one such version has to come out with them deprecated before they leave. The reference and the changelog mark them and name what takes their place. `istle lint` warns about them from the first one on; there is none yet, so nothing does it now. A hole in security can be closed at once, and the changelog says so.
- **The changelog,** `CHANGELOG.md`, has what programs can notice in each version. The change that brings it writes it there.
- **`:istle "0.1.0"`** in a `project.ist` is the lowest version that the project needs. An older Istle refuses the project, whether a program uses it or `istle packages` gets it, and reads that key before the others, some of which it may not know. A version in development counts as the one that it leads to. Without the key, any Istle serves.
- **`make install`** puts `bin/istle`, the tools for editors in `share/istle/tools/` and the licenses in `share/doc/istle/`, under `PREFIX`, which is `/usr/local`. The core library and its headers are not installed, as embedding is not a goal. `make uninstall` removes those files and nothing else.
- **Built programs** are for Linux and macOS, on x86_64 and arm64, with the same files. `make release` makes the one of the machine, with its SHA-256, and tests it as on a clean one. That for Linux is built on Ubuntu 22.04, needs glibc 2.34 or later and has SQLite, zlib and zstd inside. That for macOS needs macOS 15 or later.
- **OpenSSL** comes from the system, as version 3, also for the built programs, so that who corrects its holes is the system, and not a new version of Istle.
- **`istle doctor`** says what the program uses of the system, which is OpenSSL and `git`, whether each is there in a version that serves, what does not work without it and how to install it. It installs nothing and uses no network. Its exit status is 0 when nothing is missing, and 1 otherwise.
- **The packages** of ADR-087 get a CI of their own in P89, when there is a version to install, and then say `:istle "0.1.0"`.

Having OpenSSL inside the built programs, as Node.js does, would let them run whole on any system, but each hole in OpenSSL would need a new version of Istle, and quickly. Refusing a project that was written for an older Istle, as packages do with versions that are not compatible, would break every package at each `0.x.0`, even those that the change does not touch. A program for Linux without glibc would run on Alpine too, but could not load the OpenSSL of the system with `dlopen`.

**Consequences.**

- On a system with only OpenSSL 4, such as Fedora 45, the built program runs without TLS, cryptography, WebSockets and `istle packages`, and `istle doctor` says to build Istle from its source, which works with either.
- On macOS, those need `brew install openssl@3`. A Mac without the developer tools also has no `git`.
- The built program for Linux has the SQLite and the zlib of Ubuntu 22.04 when it was built, so their corrections come only with a new version of Istle.
- The programs for macOS are not signed with a certificate of Apple, which needs a paid account, so macOS may block one that a browser downloaded. One that `curl` gets runs.
- An Istle older than this ADR takes `:istle` for a key that it does not know. No version was published without it.
- `doctor` is a command, so a program in a file with that name runs as `./doctor`.

## ADR-094 — Publishing and installing: a draft that a person publishes, and an installer in each release

**Status:** Accepted. It extends ADR-093

**Context.** The built programs of ADR-093 were made and tested, but nobody could get them. Publishing cannot be undone for who already installed, and what people run to install has to be as tested as what it installs.

**Decision.** A tag makes a draft of a release, a person publishes it, and each release has its own installer.

- **The tag** `v0.1.0` is of a commit of `main` whose `VERSION` has `0.1.0`. GitHub Actions makes and tests the four built programs from it and leaves them in a draft, with their SHA-256, the installer and the section of `CHANGELOG.md`. Nobody else sees it until a person publishes it. Then its files and its tag cannot change, as the repository has immutable releases.
- **The installer** is a script for `sh` that one command with `curl` runs. It gets the built program of the machine, checks its SHA-256, checks that it runs, and only then installs it.
- **Each release has a copy** that installs that release, so `releases/latest/download/install.sh` installs the newest, without asking any service which one it is, and a change in `main` reaches nobody before it is released.
- **Where:** `~/.local`, with the files of `make install`, without `sudo`. `--prefix` chooses another place.
- **What it put there** is in a list, `share/istle/installed-files`. With it, running it again updates Istle and takes away what the new version no longer has, and `--uninstall` removes those files and nothing else. An `istle` that is there without a list belongs to somebody else, so it is refused.
- **The `PATH`:** when `istle` is not found there, it shows the line to add. It never edits the files of the shell. It ends with `istle doctor`, and what that finds missing is not a failure.
- **Other systems** are refused, with the reason: without glibc 2.34, before macOS 15, or on another architecture.
- **What is promised:** the address of the installer, its options and the names of the files of a release.

A script in `main`, as many projects have, would be shorter to write, but each commit would change what everybody runs. Publishing from the workflow, without a draft, would leave no moment to look. A package for Homebrew, apt or dnf would update with the system, but each one is another place to publish to; they can come later, over the same built programs. A directory of its own, such as `~/.istle`, would need no list, but always a change in the `PATH`.

**Consequences.**

- The SHA-256 comes from the same place as the program. It finds a download that broke, and not a release that somebody with access to the repository made.
- A mistake in a release needs a new version.
- The command needs `curl`, which a clean Debian or Ubuntu does not have. `README.md` also says how to install by hand.
- The version of `main` is that of a release from the pull request that prepares it until the one after the release.

## Open questions

- [ ] The language's name. Decided: Istle, after a plant fibre (a nod to cooperative fibers); source files use the .ist extension and C symbols the istle_ prefix.
- [x] Whether mutable state needs an explicit cell, besides the resources of libraries (ADR-015). Decided in ADR-025.
- [ ] Optional typing as a future library.
- [ ] Parallelism across CPU cores. ADR-082 chooses workers without shared memory; the ADR of P90 decides the rest.
- [x] Versions of the interfaces between libraries and between modules, and who defines each one. Libraries have the version of the language since ADR-082. ADR-093 says what they promise. ADR-092 gives versions to packages, which their authors choose with tags, and none to single modules.
