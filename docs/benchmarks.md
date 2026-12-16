# Istle Benchmarks

What `make bench` measures, its results, and where the time goes. ADR-016 waits for these measurements before deciding on bytecode. This document informs that decision but does not take it.

## The programs

Each program in `tests/bench/` exercises one part of the runtime and prints a result. The result shows that the program ran to the end.

| Program | Exercises |
| --- | --- |
| `calls.ist` | Calls of functions written in Istle, most of them not in tail position: `fibonacci` of 30, about 2.7 million calls |
| `loop.ist` | `loop` and `again` with integer and float arithmetic, a million times, with no collections |
| `collections.ist` | Building a vector and a table of 200,000 elements one at a time, updating every element of the vector, and reading both back |
| `text.ist` | Joining 50,000 lines into a buffer, one at a time, and splitting the text back into lines and fields |
| `json.ist` | Writing a document of 20,000 tables as JSON and reading it back, ten times |
| `fibers.ist` | 500,000 values that pass through three channels and two fibers, which pause at every one |

## Results

`make bench`, on December 16, 2026, after P26: Apple M2 with 16 GB, macOS 27.0, Apple clang 21, with `-O2`. Each time is the median of five runs, and it includes starting `istle` and loading its plugins.

| Program | Median | Fastest | Per unit of work |
| --- | --- | --- | --- |
| `calls.ist` | 0.577 s | 0.570 s | 0.21 µs per call |
| `collections.ist` | 0.675 s | 0.670 s | 0.56 µs per element added, updated or read |
| `fibers.ist` | 0.590 s | 0.588 s | 0.39 µs per value sent and received |
| `json.ist` | 0.458 s | 0.455 s | 2.3 µs per table written and read |
| `loop.ist` | 0.519 s | 0.516 s | 0.52 µs per repetition, which calls nine functions of the core |
| `text.ist` | 0.089 s | 0.089 s | 1.8 µs per line joined, split and counted; it grows linearly |

## What P26 changed

The same machine ran the runtime before P26 and after it, one program after the other, so that both met the same load. Each time is the median of seven runs.

| Program | Before | After | Faster by |
| --- | --- | --- | --- |
| `calls.ist` | 0.796 s | 0.585 s | 27% |
| `collections.ist` | 0.908 s | 0.673 s | 26% |
| `fibers.ist` | 0.869 s | 0.593 s | 32% |
| `json.ist` | 0.645 s | 0.458 s | 29% |
| `loop.ist` | 0.903 s | 0.514 s | 43% |
| `text.ist` | 0.462 s | 0.092 s | 80% |

- **Buffers** share a storage that grows at its end, so joining a piece to a buffer no longer copies it: `text.ist` with 25,000, 50,000 and 100,000 lines takes 0.047 s, 0.089 s and 0.172 s, where it took 0.16 s, 0.43 s and 1.54 s.
- **Numbers** are written by the core without `snprintf`: a float that is the nearest to a decimal of at most 15 digits is written from that decimal, and any other from its exact digits, computed with integers of up to 1,280 bits. The text is the same as before, which a test checks against `printf` and `strtod`.
- **Functions of the core** that need no plugin API work on the values of the fiber, without handles and scopes, and so do `send` and `receive`, which pause it.
- **Local names** are found by their place in the frames around them, and a call or a turn of a loop allocates a single frame for all its names (ADR-032). Global names are found without walking the local frames.
- **The evaluator** knows the number of parameters of a function when the function is made, and retaining and releasing a value without an object, or with other references left, no longer calls a function.

## Compared with Lua and Janet

`tests/bench/lua/` and `tests/bench/janet/` hold the same programs in Lua and Janet, and `make bench` runs them too when `lua` and `janet` are on the `PATH`. Each prints the same result as its Istle version. Both languages compile to bytecode for a virtual machine written in C, which is what ADR-016 weighs.

The versions in the other languages are written as people write them in those languages, so they do not do the same work:

- In `collections`, Lua tables and Janet arrays and tables change in place. Istle builds a new version of the vector or table at every step (ADR-004, ADR-013).
- In `text`, Lua joins the lines once with `table.concat`, and Janet buffers grow in place.
- In `fibers`, Lua has no channels, so each relay is a coroutine that asks the one before it for a value. Three coroutines still pause for each value.
- In `loop`, Janet numbers are all floats.
- `json` has no versions in the other languages, because neither has JSON in its standard library.

`make bench`, on the same machine and day: Lua 5.5.1 and Janet 1.43.1 from Homebrew. A program that only prints a number takes 5 ms in Istle, 2 ms in Lua and 4 ms in Janet, so starting does not change the comparison.

| Program | Istle | Lua | Janet | Istle against Lua | Istle against Janet |
| --- | --- | --- | --- | --- | --- |
| `calls` | 0.577 s | 0.048 s | 0.080 s | 12 times slower | 7 times slower |
| `loop` | 0.519 s | 0.027 s | 0.083 s | 19 times slower | 6 times slower |
| `fibers` | 0.590 s | 0.164 s | 0.207 s | 4 times slower | 3 times slower |
| `collections` | 0.675 s | 0.013 s | 0.058 s | 52 times slower | 12 times slower |
| `text` | 0.089 s | 0.059 s | 0.055 s | 1.5 times slower | 1.6 times slower |

- In `calls` and `loop`, Istle is now six to seven times slower than Janet, where it was ten times before P26.
- In `text`, building the buffer is no longer quadratic, and the gap is that of splitting the text and counting the fields.
- In `collections`, most of the gap still comes from the persistent structures, which the other languages do not build.

## Where the time goes

`sample`, on macOS, took a stack a millisecond during each program, made long enough to run for more than a second. Each sample counts toward the function at the top of the stack, grouped like this:

- **Evaluator:** `core_step` and the steps that it calls, such as `ask`, `finish` and `look_up`. Since P26, retaining and releasing a value in the common case is part of each step, so it counts here.
- **Reference counts:** freeing objects whose last reference goes, and what they refer to.
- **Allocation:** `malloc`, `free` and `realloc`, with what they call.
- **Handles:** the handles and scopes of the plugin API (ADR-010), which only plugins and a few functions of the core still use.

| Program | Evaluator | Reference counts | Allocation | Handles | Other |
| --- | --- | --- | --- | --- | --- |
| `calls.ist` | 73% | 2% | 12% | – | 13% |
| `loop.ist` | 82% | 1% | 4% | – | 14% |
| `fibers.ist` | 66% | 2% | 15% | – | 16% |
| `collections.ist` | 17% | 35% | 22% | – | 25% |
| `json.ist` | – | 3% | 61% | 4% | 32% |

- In `calls`, `loop` and `fibers`, the evaluator takes two thirds of the time or more: walking the code tree, pushing and popping an activation for each expression, and keeping the values of each call. Other is mostly the arithmetic of the core.
- In `collections`, freeing the nodes that an update replaced takes a third of the time, and copying nodes most of the rest (ADR-013). Updates in a loop never reuse a node in place, because the frame of the loop still refers to the old version while the update runs.
- In `json`, allocating the many small values of the document takes most of the time, and the rest is the plugin, which goes through the plugin API and checks that its text is UTF-8.

## What this means for bytecode

Before P26, the evaluator took about half of the time of code that calls functions, and changes cheaper than bytecode were left. They are done, and now the evaluator takes two thirds or more of that time, while Istle is still six to seven times slower than Janet there. What is left is the cost of walking the tree itself, which bytecode, or a tree compiled into closures, would cut. The copy of each top-level form that ADR-032 resolves is already a compiled form of the code, with every name decided, and either could start from it.

Programs that work on collections and JSON would gain little from that. For them, the next targets are allocation, with pools for the small objects of the core, and moving a local value at its last use, so that an update in a loop finds a single reference and reuses its nodes in place (ADR-005).

The recommendation is a phase on the execution of code, from the resolved copy of ADR-032, before reference counting and allocation. It needs an ADR that replaces part of ADR-016, which the user approves first. This document informs that decision but does not take it.
