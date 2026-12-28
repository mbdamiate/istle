# Istle

The language and runtime terms of Istle, a Lisp for network services and command-line tools.

## Architecture

**Core**:
The part of Istle that holds the language: **reader**, **evaluator**, **values**, **fibers** and the **library** interface. It performs no I/O.
_Avoid_: Kernel, engine

**Library**:
A part of the **standard library**, such as `text` or `http`, that adds functions and types to the language. Its names start with its own, as in `text/slice`, and a file declares it with `use`.
_Avoid_: Plugin, extension, module. One of the system, such as that of OpenSSL, is a *shared library* or a *system library*

**Module**:
A source file that another one loads with `use` and its path. Its names are private, except those it exports.
_Avoid_: Package, namespace, library, import

**Project**:
A directory with a file `project.ist`, which gives its name, the **modules** that it offers and the **packages** that it uses.
_Avoid_: Workspace, application

**Package**:
A **project** that another one uses, by its name. It comes from a directory or from a repository of Git.
_Avoid_: Dependency, library, module

**Lock file**:
The file `project-lock.ist` of a **project**, which says exactly which **packages** from repositories its programs use.
_Avoid_: Manifest

**Owner**:
The code in C that creates a **context** and runs Istle in it: the `istle` executable, the **library** `isolation` or a test. It is always part of the project.
_Avoid_: Embedder, host, client

**Standard library**:
All the **libraries** together. Every program has them, with the version of the language.
_Avoid_: Standard distribution

**Prelude**:
The **library** with the **macros** and functions of convenience that are written in Istle itself.
_Avoid_: Boot file

**Reader**:
The part of the **core** that turns source text into **values**.
_Avoid_: Parser, lexer

**Evaluator**:
The part of the **core** that computes the result of code given as **values**.
_Avoid_: Virtual machine, executor

## Values

**Value**:
Any piece of data in the language, code included. A value never changes, except for the state inside a **resource** and the progress of a **fiber**.
_Avoid_: Object

**List**:
A linked sequence of **values**, the form in which code is represented.
_Avoid_: Cons cell, pair

**Vector**:
An indexed sequence of **values**, the default sequence for data.
_Avoid_: Array, tuple

**Sequence**:
A **list** or a **vector**, whenever the difference does not matter.
_Avoid_: Collection

**Table**:
An association of keys with **values**.
_Avoid_: Map, dictionary, hash

**Buffer**:
A sequence of bytes, the unit that **streams** read and write.
_Avoid_: Byte string, blob

**Format**:
A **value** that describes how a table is laid out in bytes: the name and the type of each field, in order. It serves to read and to write.
_Avoid_: Schema, struct, layout, template

**Text pattern**:
A **value** that describes the shape of a piece of text: which characters come, in which order and how often, with names for its parts. It serves to find and to replace.
_Avoid_: Regular expression, regex, **pattern** alone, which is what `match` compares values with

**Checksum**:
A number computed from bytes and kept beside them, which shows later whether they were damaged by accident.
_Avoid_: Hash, signature, digest

**Resource**:
A **value** that belongs to a **library** and stands for something with a state of its own, such as an open file. A **stream** is one.
_Avoid_: Handle, userdata, object

**Symbol**:
A name that code uses to refer to something else.
_Avoid_: Identifier, atom

**Keyword**:
A name that stands only for itself, typically a key in a **table**.
_Avoid_: Atom, enum

**Nil**:
The **value** that represents absence.
_Avoid_: Null, none

## Evaluation

**Pattern**:
What a **value** should look like, written the way it is created, with names that stand for its parts. In `match`, it also says which values fit it.
_Avoid_: Destructuring form, binding form

**Special form**:
A form with its own evaluation rule, recognised by its name, such as `if`. It is not a **value**.
_Avoid_: Keyword, statement

**Documentation**:
A text that says what a global name is for, written in its `define`. It belongs to the name, not to its **value**.
_Avoid_: Docstring, comment

**REPL**:
An interactive session that reads an expression, evaluates it, prints its **value** and starts again.
_Avoid_: Shell, console, prompt

**Tail call**:
A call that is the last thing a function does. It uses no stack, so it can repeat without limit.
_Avoid_: Tail recursion

**Loop**:
A repetition written with `loop`, whose names `again` gives new values before its body runs once more. It uses no stack.
_Avoid_: Recur, iteration

**Step**:
The unit of work that a **limit** of steps counts: a call, a turn of a **loop**, or an element that a function walks through.
_Avoid_: Instruction, tick, gas

**Limit**:
How much memory, how many **steps**, how much time or how many nested calls the **owner** of a context lets it spend. Going past one is a **fault**.
_Avoid_: Quota, budget

**Isolated code**:
Code that a program evaluates apart from itself, with **limits**, which reaches nothing outside and exchanges only copies of data.
_Avoid_: Sandboxed code, guest

## Errors

**Error**:
A **value** that says what went wrong in a correct program. It has a kind, a message and perhaps a context.
_Avoid_: Exception, failure, result

**Fault**:
A defect in the program, such as a **value** of the wrong type. It ends the program or, in the **REPL**, the current input and the **fiber** where it happened. In a **supervised fiber**, it ends only that fiber.
_Avoid_: Error, panic, crash

**Assertion**:
A condition that a program states to be true at some point. One that is not is a **fault**.

**Test**:
A piece of code with a name that checks a program, and passes when it ends without a **fault** or an **error**. Each one runs alone.
_Avoid_: Case, spec, suite

**Propagate**:
To return an **error** received from a call to one's own caller, as `try` does.
_Avoid_: Throw, raise

**Discard**:
To leave the **value** of an expression without a name or a receiver. Discarding an **error** is a **fault**.
_Avoid_: Ignore, swallow

## I/O and concurrency

**Stream**:
Anything that can be read, written or closed in terms of **buffers**. Every form of I/O is one.
_Avoid_: Port, file handle

**Connection**:
A **stream** to another program, over the network or over a **Unix socket**, that both reads and writes.
_Avoid_: Socket, session, link

**Listener**:
A **resource** that receives **connections** at a port of this machine, or at the path of a **Unix socket**, for a program to accept.
_Avoid_: Server, server socket, acceptor

**Unix socket**:
A way for programs of the same machine to connect, at the path of a file in place of a host and a port.
_Avoid_: Local socket, domain socket, named pipe

**Symbolic link**:
A file that holds the path of another, which the system reads in its place.
_Avoid_: Link, which is of HTML, symlink, shortcut

**Tree**:
A directory with everything inside it, at any depth.
_Avoid_: Folder, hierarchy

**Datagram**:
A **buffer** sent by itself over UDP, which arrives whole, more than once or never, and possibly after a later one.
_Avoid_: Packet, message, frame

**Datagram socket**:
A **resource** that sends and receives **datagrams**. It is no **connection**, even when it is connected, which only limits it to one address.
_Avoid_: UDP connection, UDP stream

**Handler**:
A function that an HTTP server calls with each request, as a **table**, and that gives the response, as another one.
_Avoid_: Route, callback, controller

**WebSocket**:
A conversation of **messages** in both directions over a **connection** that started as a request of HTTP. As a **value**, `websocket`, it is a **resource**.
_Avoid_: Socket, channel, session

**Message**:
A string or a **buffer** that one side of a **WebSocket** sends whole and the other receives whole.
_Avoid_: Frame, packet, event

**Child process**:
Another program that this one starts, with a **stream** for its input, one for its output and one for its errors, and an exit status once it ends.
_Avoid_: Subprocess, command, spawn

**Exit status**:
The integer with which a program ends: 0 when it went well. A child ended by a signal has 128 plus the number of the signal.
_Avoid_: Return code, exit code

**Not ready**:
The answer of a **stream** that cannot proceed yet, saying what to wait on.
_Avoid_: Would block, pending

**Fiber**:
A function in progress that can pause and later resume where it stopped. Fibers cooperate: one runs until it pauses. It is a **value** too, which others use to wait for its result.
_Avoid_: Thread, coroutine, task

**Supervised fiber**:
A **fiber** whose **fault** does not end the program: it becomes an **error**, which whoever waits for the fiber receives.
_Avoid_: Protected fiber, child, worker

**Cell**:
A **value** that holds another one and can be given a new one, the place for state that changes.
_Avoid_: Ref, atom, box, variable

**Channel**:
A **value** through which **fibers** send each other **values**, in order. It may hold a few while nobody receives them, and once closed it gives what it held and then an **error**.
_Avoid_: Queue, pipe, mailbox

**Event loop**:
The **library** that waits for the descriptors and the **deadlines** that paused **fibers** depend on. It says which descriptors are ready and what time it is, and the **core** then resumes the fibers.
_Avoid_: Scheduler, reactor

**Timeout**:
The longest that a wait can take, counted from when it starts.
_Avoid_: Delay, interval

**Deadline**:
The moment when a **timeout** runs out.
_Avoid_: Timer, expiry

## Event store

**Event**:
Something that happened to an entity. Once it is in an event store it never changes, and stays until the program deletes the oldest events. It has a type and data, as a **buffer**.
_Avoid_: Message, change, record

**History**:
The events of one entity in an event store, in the order in which they happened.
_Avoid_: Event stream, aggregate, topic

**Version**:
The place of an event in its **history**, counted from 1. That of a **history** is the one of its last event, or 0 without any.
_Avoid_: Revision, sequence number

**Position**:
The place of an event in the whole event store, counted from 1. In text and **buffers**, it is a place counted in bytes from 0 instead.
_Avoid_: Offset, index

**Segment**:
One of the files that the log of an event store is split into. The active one, the last, takes the new events, and the others are closed. Old events are deleted one closed segment at a time.
_Avoid_: Chunk, partition, shard

**Index**:
What tells an event store where the events of a closed **segment** are. It can always be made again from the segment. For a sequence, it is the place of an element, counted from 0.
_Avoid_: Catalog

## Macros

**Macro**:
A function from code to code, applied before the resulting code is evaluated. It is not a **value**.

**Template**:
A piece of code with **gaps**, which a **macro** fills in.
_Avoid_: Quasiquote, backquote

**Gap**:
A place in a **template** for code that is only known when the template is used, written with `unquote` or `unquote-splicing`.
_Avoid_: Hole, placeholder

**Expansion**:
Replacing the calls of **macros** with the code that they give, before it is evaluated. Also that code.
_Avoid_: Compilation, preprocessing

**Unique name**:
A **symbol** guaranteed not to collide with any other, generated automatically inside a **template**.
_Avoid_: Gensym

## Measuring

**Profile**:
Where the time and the memory of a program went, by function and by line, added up from its **samples**.
_Avoid_: Trace, benchmark

**Sample**:
The calls in progress at one moment, with the time or the memory that they stand for.
_Avoid_: Tick, snapshot, event

**Living object**:
A piece of memory that a **value**, or a call in progress, still uses.
_Avoid_: Allocation, block, reachable object

**Pool**:
Freed objects of one size that a context keeps, so that the next ones do not have to be allocated.
_Avoid_: Cache, arena, free list

## Debugging

**Stop**:
A moment when the debugger holds the whole program still, to look at it: at a line, at a **fault** or on request. Also the line where it was told to do so.
_Avoid_: Breakpoint, pause, which is what a **fiber** does

**Way**:
How a program goes on after a **stop**: to the next one, to the next line, or to the end of a call. The words for the last two are `step`, `next` and `finish`, which have nothing to do with the **step** of a **limit**.
_Avoid_: Mode

## Library API

**Opaque value**:
A **value** as a **library** sees it: usable only through the API, with its structure hidden.
_Avoid_: Raw value, object pointer

**Scope**:
A stretch of a **library** call or of the **owner**'s work that owns the **opaque values** created in it and releases them when it ends.
_Avoid_: Arena, pool

**Pin**:
A **library**'s request to keep a **value** beyond the current call, in force until the matching unpin.
_Avoid_: Retain, reference, root

**Init function**:
The single entry point of a **library**, where it registers its functions and types.
_Avoid_: Constructor, main
