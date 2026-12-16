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

Lua 5.4 and Janet were not installed on the machine, so there is no comparison with them yet.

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

The measurements do not yet ask for bytecode. A decision on it, or on any of these changes, is a phase of its own with an ADR that the user approves first.
