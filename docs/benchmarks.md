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

`make bench`, on December 16, 2026: Apple M2 with 16 GB, macOS 27.0, Apple clang 21, with `-O2`. Each time is the median of five runs, and it includes starting `istle` and loading its plugins.

| Program | Median | Fastest | Per unit of work |
| --- | --- | --- | --- |
| `calls.ist` | 0.744 s | 0.741 s | 0.28 µs per call |
| `collections.ist` | 0.867 s | 0.860 s | 0.7 µs per element added, updated or read |
| `fibers.ist` | 0.802 s | 0.801 s | 0.53 µs per value sent and received |
| `json.ist` | 0.610 s | 0.608 s | 3 µs per table written and read |
| `loop.ist` | 0.846 s | 0.840 s | 0.85 µs per repetition, which calls nine functions of the core |
| `text.ist` | 0.436 s | 0.428 s | Grows with the square of the number of lines; see below |

## Compared with Lua and Janet

`tests/bench/lua/` and `tests/bench/janet/` hold the same programs in Lua and Janet, and `make bench` runs them too when `lua` and `janet` are on the `PATH`. Each prints the same result as its Istle version. Both languages compile to bytecode for a virtual machine written in C, which is what ADR-016 weighs.

The versions in the other languages are written as people write them in those languages, so they do not do the same work:

- In `collections`, Lua tables and Janet arrays and tables change in place. Istle builds a new version of the vector or table at every step (ADR-004, ADR-013).
- In `text`, Lua joins the lines once with `table.concat`, and Janet buffers grow in place. Istle copies the buffer at every line.
- In `fibers`, Lua has no channels, so each relay is a coroutine that asks the one before it for a value. Three coroutines still pause for each value.
- In `loop`, Janet numbers are all floats.
- `json` has no versions in the other languages, because neither has JSON in its standard library.

`make bench`, on the same machine and day: Lua 5.5.1 and Janet 1.43.1 from Homebrew. A program that only prints a number takes 5 ms in Istle, 2 ms in Lua and 4 ms in Janet, so starting does not change the comparison.

| Program | Istle | Lua | Janet | Istle against Lua | Istle against Janet |
| --- | --- | --- | --- | --- | --- |
| `calls` | 0.737 s | 0.044 s | 0.073 s | 17 times slower | 10 times slower |
| `loop` | 0.845 s | 0.026 s | 0.077 s | 32 times slower | 11 times slower |
| `fibers` | 0.791 s | 0.152 s | 0.192 s | 5 times slower | 4 times slower |
| `collections` | 0.853 s | 0.012 s | 0.057 s | 71 times slower | 15 times slower |
| `text` | 0.428 s | 0.055 s | 0.051 s | 8 times slower | 8 times slower |

- In `calls` and `loop`, Istle is ten times slower than Janet. Halving the time of the evaluator would still leave it about eight times slower, because the reference counts, the allocation and the handles of each step cost more than all the work of Janet.
- In `fibers`, the gap is smallest, and the other two languages spend much more of their time here than in `calls` or `loop`, so pausing and resuming fibers costs them more than calls do.
- In `collections` and `text`, most of the gap comes from the persistent structures and the copies of buffers, which the other languages do not make.

## Where the time goes

`sample`, on macOS, took a stack a millisecond during each program. Each sample counts toward the function at the top of the stack, grouped like this:

- **Evaluator:** `core_step` and the steps that it calls, such as `ask`, `finish` and `look_up`, which finds a name by walking the frames of its scope.
- **Reference counts:** retaining and releasing values.
- **Allocation:** `malloc`, `free` and the growth of the stacks of fibers.
- **Handles:** the handles and scopes that each call of a function of the core or of a plugin creates (ADR-010).

Functions with fewer than five samples are left out, and a dash marks a group with none left.

| Program | Evaluator | Reference counts | Allocation | Handles | Other |
| --- | --- | --- | --- | --- | --- |
| `calls.ist` | 49% | 21% | 13% | 9% | 4% |
| `loop.ist` | 54% | 20% | 11% | 10% | 2% |
| `fibers.ist` | 46% | 20% | 13% | 12% | 5% |
| `collections.ist` | 25% | 41% | 16% | 4% | 12% |
| `json.ist` | – | 7% | 34% | 2% | 55% |
| `text.ist` | 8% | 4% | 2% | – | 83% |

- In `calls`, `loop` and `fibers`, the evaluator takes about half of the time. Reference counting, allocation and handles take most of the rest.
- In `collections`, the persistent structures of ADR-013 take the time: copying nodes and counting their references.
- In `json`, writing floats takes most of the time, in `snprintf`, which `core_format_float` calls with growing precision until the number reads back the same. So does allocating the many small values of the document.
- In `text`, copying memory takes 83% of the time, in `buffer`. Joining a piece to a buffer copies the whole buffer, so a buffer built one piece at a time costs the square of its length: 25,000 lines take 0.16 s, 50,000 take 0.43 s, and 100,000 take 1.54 s.

## What this means for bytecode

Bytecode would replace the evaluator, which takes about half of the time of code that calls functions. Making it twice as fast would make those programs a quarter faster. The other half, and the programs that work on collections, text and JSON, would not change. Some changes are cheaper than bytecode and would help programs that bytecode does not:

- Finding local names by their position in the frame, decided once, instead of by walking the frames each time.
- Calling the functions of the core without the handles and scopes of the plugin API.
- Joining many pieces into a buffer or a string at once, or reusing a buffer that only one value refers to, so that building one is no longer quadratic.
- Writing floats without trying each precision with `snprintf`.

Lua and Janet show how far a virtual machine of bytecode can go, but Istle is ten times slower than Janet even in the programs where the evaluator takes half of the time, so the cost of each step lies in more than the evaluator. The measurements do not yet ask for bytecode. A decision on it, or on any of these changes, is a phase of its own with an ADR that the user approves first. P26 in *Istle Roadmap* is the draft of that phase.
