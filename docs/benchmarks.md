# Istle Benchmarks

What `make bench` measures, its results, and where the time goes. ADR-016 waited for these measurements before deciding on bytecode, and ADR-033 took that decision after P26.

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

`make bench`, on December 16, 2026, after P27: Apple M2 with 16 GB, macOS 27.0, Apple clang 21, with `-O2`. Each time is the median of five runs, and it includes starting `istle` and loading its plugins.

| Program | Median | Fastest | Per unit of work |
| --- | --- | --- | --- |
| `calls.ist` | 0.284 s | 0.284 s | 0.11 µs per call |
| `collections.ist` | 0.524 s | 0.523 s | 0.44 µs per element added, updated or read |
| `fibers.ist` | 0.320 s | 0.318 s | 0.21 µs per value sent and received |
| `json.ist` | 0.440 s | 0.439 s | 2.2 µs per table written and read |
| `loop.ist` | 0.221 s | 0.221 s | 0.22 µs per repetition, which calls nine functions of the core |
| `text.ist` | 0.064 s | 0.063 s | 1.3 µs per line joined, split and counted; it grows linearly |

## What P27 changed

The same machine ran the runtime of P26 and that of P27, one program after the other, so that both met the same load. Each time is the median of seven runs.

| Program | P26 | P27 | Faster by |
| --- | --- | --- | --- |
| `calls.ist` | 0.549 s | 0.286 s | 1.92 times |
| `collections.ist` | 0.671 s | 0.540 s | 20% |
| `fibers.ist` | 0.602 s | 0.329 s | 45% |
| `json.ist` | 0.481 s | 0.451 s | 6% |
| `loop.ist` | 0.520 s | 0.222 s | 2.34 times |
| `text.ist` | 0.089 s | 0.064 s | 28% |

- **Bytecode.** Each top-level form is compiled once, with the functions inside it, and a machine with a stack of operands runs it (ADR-033). A call takes one frame, where the tree walker took an activation for each expression.
- **Calls.** The positions of a call are found only when a fault asks for them, each call makes room on the stack once for all the values that its code keeps, and a tail call to a function in C returns at once.
- **Functions of the core** take their arguments where they are on the stack, and the usual arithmetic and comparison of two integers takes no detour.
- **Small values,** such as integers and nil, are made without calling a function.

`calls.ist` was to be twice as fast. About a fifth of its time is allocating and freeing the frame of each call, and a prototype that reused frames made it 2.4 times as fast as P26, and `loop.ist` 2.5 times. Pools are for P28.

## P26

The changes of P26, measured the same way against the runtime before it, made `calls.ist` 33% faster, `collections.ist` 28%, `fibers.ist` 30%, `json.ist` 32%, `loop.ist` 44% and `text.ist` 81%:

- **Buffers** share a storage that grows at its end, so joining a piece to a buffer no longer copies it, and `text.ist` grows linearly.
- **Numbers** are written by the core without `snprintf`, with the same text as before.
- **Functions of the core** that need no plugin API work on the values of the fiber, without handles and scopes.
- **Local names** are found by their place in the frames around them (ADR-032), and global names without walking the local frames.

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
| `calls` | 0.284 s | 0.048 s | 0.080 s | 6 times slower | 3.6 times slower |
| `loop` | 0.221 s | 0.027 s | 0.082 s | 8 times slower | 2.7 times slower |
| `fibers` | 0.320 s | 0.163 s | 0.205 s | 2 times slower | 1.6 times slower |
| `collections` | 0.524 s | 0.013 s | 0.059 s | 40 times slower | 9 times slower |
| `text` | 0.064 s | 0.058 s | 0.055 s | 1.1 times slower | 1.2 times slower |

- In `calls` and `loop`, Istle is now three to four times slower than Janet, where it was six to seven times after P26 and ten times before it.
- In `collections`, most of the gap still comes from the persistent structures, which the other languages do not build.

## Where the time goes

Instruments, on macOS, sampled each program, made long enough to run for more than a second. Each sample counts toward the function at the top of the stack, grouped like this:

- **Machine:** the loop of the machine and the calls that it makes, with their frames and stacks.
- **Reference counts:** freeing objects whose last reference goes, and what they refer to.
- **Allocation:** `malloc`, `free` and `realloc`, with what they call, and moving memory.
- **Handles:** the handles and scopes of the plugin API (ADR-010), which only plugins and a few functions of the core still use.

| Program | Machine | Reference counts | Allocation | Handles | Other |
| --- | --- | --- | --- | --- | --- |
| `calls.ist` | 68% | 2% | 24% | – | 6% |
| `loop.ist` | 63% | 3% | 15% | – | 19% |
| `fibers.ist` | 55% | 4% | 27% | – | 14% |
| `collections.ist` | 15% | 28% | 32% | – | 25% |
| `json.ist` | 4% | 3% | 49% | 3% | 41% |

- In `calls`, `loop` and `fibers`, most of the time of the machine is choosing the next instruction, and most of the allocation is the frame of each call and each turn of a loop.
- In `collections`, freeing the nodes that an update replaced and copying nodes take most of the time (ADR-013), as an update in a loop never finds a single reference.
- In `json`, allocating the many small values of the document takes half of the time, and the rest is the plugin.

## What comes next

Allocation is now the largest part that the machine does not take, in every program. P28 is for it: pools for the small objects of the core, frames of calls among them, and moving a local value at its last use, so that an update in a loop finds a single reference and reuses its nodes in place (ADR-005). Both come from an intermediate representation between the resolved copy and the bytecode, which the oracle checks as it checks the machine (ADR-033).
