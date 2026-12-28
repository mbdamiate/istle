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
| `library-calls.ist` | 200,000 turns of eight short calls to functions of `text` and `json` |
| `text-patterns.ist` | Finding the requests and their parts in a log of 20,000 lines, and replacing the addresses |
| `json.ist` | Writing a document of 20,000 tables as JSON and reading it back, ten times |
| `json-messages.ist` | Reading a request of 56 bytes, writing an answer of about 1.6 KB and reading it, 20,000 times |
| `fibers.ist` | 500,000 values that pass through three channels and two fibers, which pause at every one |
| `grouping.ist` | Totals by key of 200,000 tables with 1,000 keys, in one pass, in batches and by making the groups first |
| `event-store.ist` | An event store (ADR-040), a fixed copy of the package in `tests/bench/event-store/`, that 1,000 fibers write 20,000 events to, one at a time, which is then opened again and read twice |

## Results

`make bench`, on December 16, 2026, after P28: Apple M2 with 16 GB, macOS 27.0, Apple clang 21, with `-O2`. Each time is the median of five runs, and it includes starting `istle` and loading its libraries. The memory is the largest peak of the five runs.

| Program | Median | Fastest | Memory | Per unit of work |
| --- | --- | --- | --- | --- |
| `calls.ist` | 0.154 s | 0.153 s | 3.3 MB | 0.06 µs per call |
| `collections.ist` | 0.123 s | 0.123 s | 27.2 MB | 0.10 µs per element added, updated or read |
| `fibers.ist` | 0.211 s | 0.210 s | 3.4 MB | 0.14 µs per value sent and received |
| `json.ist` | 0.321 s | 0.301 s | 46.8 MB | 1.6 µs per table written and read |
| `loop.ist` | 0.127 s | 0.126 s | 3.3 MB | 0.13 µs per repetition, which calls nine functions of the core |
| `text.ist` | 0.045 s | 0.045 s | 10.3 MB | 0.9 µs per line joined, split and counted; it grows linearly |

The times vary by a fifth or more from one hour to the next on this machine, so the comparisons below run the versions one after the other, alternating at each run.

## Text patterns

P55 added `text-patterns.ist` (ADR-059). On December 22, 2026, on the same machine, it took 0.09 s alone and 0.17 s, the median of `make bench`, while other work ran, with 28 MB. It makes a text of 20,000 lines, finds a request in each, with four parts, and replaces every address.

## The event store

`make bench`, on December 21, 2026, after P34, on the same machine with macOS 27.3: `event-store.ist` takes 0.563 s, with 12.8 MB. Given an argument, the program shows how long each part takes. The same parts with ten times the events take ten times as long:

| Part | 20,000 events | 200,000 events | Per event |
| --- | --- | --- | --- |
| Writing, by 1,000 fibers, one event in each call | 0.25 s | 2.7 s | 13 µs |
| Opening the store | 0.11 s | 1.1 s | 5 µs |
| Reading each history | 0.10 s | 0.9 s | 5 µs |
| Reading the whole log | 0.09 s | 0.9 s | 5 µs |

- A single fiber that appends one event at a time takes 2.8 ms for each, almost all of it waiting for the disk. A single call with 100,000 events takes 0.15 s.
- Much of the time goes to the system: reaching the disk, writing and reading, with one write and two reads for each record. Nothing in the module stands out as worth writing in C.
- At first, each fiber waited for the disk by itself, and `event-store.ist` took 0.688 s. A profile showed that fibers waiting for the same descriptor walk through each other, so now a single fiber reaches the disk and tells the others.

### In segments

P37 split the log into segments with an index each (ADR-043). `tests/bench/event-store.ist` with 1000 as its argument writes a million events of 131 bytes, in 1,000 histories, which take eight segments. On the same day and machine, opening that store in a new process, as the median of three runs:

| Version | Time to open | Memory |
| --- | --- | --- |
| P34, a single log | 5.86 s | 48.5 MB |
| P37 | 0.58 s | 12.4 MB |
| P37, making every index again | 6.90 s | not measured |

- Almost all of the 0.58 s goes to reading the last segment, of up to 16 MB. An early program that only loaded entries took 10 ms for eight indexes with 1,000 histories each, 82 ms with 10,000 and 821 ms with 100,000.
- With 20,000 events, which fit in one segment, writing by 1,000 fibers takes 0.34 s instead of 0.27 s, and reading takes up to a tenth longer: each event is now found through its segment. `event-store.ist` takes 0.71 s instead of 0.63 s, with both versions measured one after the other.
- Reading a whole store of a million events still takes about 6 µs for each one.

## Grouping

P41 added functions that give a result for each key, written in Istle. On December 21, 2026, on the same machine, `grouping.ist` takes 0.591 s, with 85 MB, almost all of it for the 400,000 tables that it adds up. A program apart, with elements that are tables and 1,000 keys, timed each part:

| Part | 200,000 elements | 2,000,000 elements | Per element |
| --- | --- | --- | --- |
| `reduce` alone, without keys | 33 ms | 340 ms | 0.17 µs |
| `sequences/reduce-by` | 83 ms | 833 ms | 0.42 µs |
| `sequences/group-by` | 105 ms | 1,251 ms | 0.5 to 0.6 µs |
| Adding up each group of `sequences/group-by` | 52 ms | 553 ms | 0.3 µs |

Reading an event from an event store takes 5 to 6 µs, more than ten times as long as adding it to a total. Writing these functions in C would need a way for libraries to call functions of Istle, which the API does not have (ADR-010).

## Starting

P58 made the libraries written in Istle wait until a program uses them (ADR-062). On December 22, 2026, on the same machine, busy with other work, the smallest of three counts of instructions, which vary by about 1%:

| Program | P57 | P58 |
| --- | --- | --- |
| `hello.ist`, which uses none of them | 74.2 million | 46.4 million |
| One that uses the prelude | 74.0 million | 48.4 million |
| One that uses the prelude and `sequences` | 74.2 million | 51.2 million |
| One that uses `dates` | 74.4 million | 52.6 million |
| One that uses `http` | 74.0 million | 60.2 million |
| 200 calls of `isolation/evaluate` with `(+ 1 2)` | 1,854 million | 150 million |
| `istle test` with 200 tests of one `assert` | 10,059 million | 5,005 million |

- `hello.ist` takes 5.3 ms of processor instead of 8.2 ms, the median of 200 runs that alternated the versions, and 1.3 MB of memory instead of 3.2 MB. Isolated code takes 0.07 ms for each call instead of 1 ms, and each test 2.6 ms instead of 5.7 ms, start included.
- Before, the 28 million instructions of the libraries went to `http` (11 million), `command-line` (6.6), `dates` (3.9), `sequences` (3), `prelude` (2) and the rest. A third went to compiling, a quarter to reading, a quarter to expanding, and the rest almost all to freeing what was read.
- Of the 46 million that are left, about 9 are those of a process that does nothing, and 27 load the libraries of OpenSSL, which P76 puts off.
- In `make bench`, each program executes 25 to 103 million instructions fewer, up to 4%.

P76 made the libraries of OpenSSL wait until a program uses them (ADR-079). On December 23, 2026, on the same machine, the smallest of seven counts of instructions on macOS, and on Linux those that callgrind counts in the container of CI, which leave out the kernel, so the two systems do not compare:

| Program | macOS, before | macOS, P76 | Linux, before | Linux, P76 |
| --- | --- | --- | --- | --- |
| One expression | 47.1 million | 19.9 million | 2.46 million | 1.74 million |
| One `cryptography/digest` | 53.4 million | 44.0 million | 9.04 million | 8.60 million |
| One `tls/server` whose certificate is missing | 59.5 million | 59.9 million | 15.60 million | 15.70 million |

- A start takes about 2.8 ms instead of 5.0 ms on macOS, and 0.85 ms instead of 1.08 ms on Linux, measured with a prototype.
- A digest takes fewer since it loads only `libcrypto`.
- A program that uses OpenSSL takes about 0.6 MB more memory on macOS, and one that does not a little less.
- In `make bench`, `event-store.ist` executes 0.2% more and every other program fewer, up to 4.7%. The counts of `json-messages.ist` vary by a tenth from one run to the next in both versions.

## Combined instructions

P62 made the machine calculate with two numbers by itself (ADR-066). On December 22, 2026, on the same machine, busy with other work, the smallest of three to five counts of instructions, in millions, which vary by about 1%:

| Program | P61 | P62 | Fewer by |
| --- | --- | --- | --- |
| `calls.ist` | 2,569 | 1,701 | 34% |
| `loop.ist` | 2,190 | 1,203 | 45% |
| `collections.ist` | 1,399 | 1,126 | 19% |
| `fibers.ist` | 3,007 | 2,529 | 16% |
| `text.ist` | 601 | 580 | 3% |
| `grouping.ist` | 8,404 | 8,249 | 2% |
| `event-store.ist` | 7,872 | 7,760 | 1% |
| `text-patterns.ist` | 1,383 | 1,365 | 1% |
| `json.ist` | 5,185 | 5,183 | the same |
| One that prints a number | 46.4 | 46.3 | the same |

- Four instructions of the bytecode, for the name of a function of the core, two simple arguments and the call, were about half of those that `calls.ist` ran, and a quarter of those of `loop.ist`.
- Prototypes told the parts apart. One instruction for those four that still called the function saved 3% at most, since choosing an instruction takes few of the processor. Calculating with integers in the machine took `calls.ist` to 37% fewer and `loop.ist` to 27%. Floats and `remainder` then took `loop.ist` to 49%, and cost `calls.ist` two points.
- A combined call of the other functions of the core, added to that, saved about 1% in `grouping.ist` and less elsewhere, so it was left out.
- Instructions are compared instead of times because the machine was busy. The results at the start of this document are still those of P28.

## JSON

P66 made JSON execute fewer instructions (ADR-070). On December 22, 2026, on the same machine, busy with other work. A program in C, apart, counted the instructions of reading and of writing, in thousands for each document, as the smallest of five counts:

| Document | Reading before | After | Fewer by | Writing before | After | Fewer by |
| --- | --- | --- | --- | --- | --- | --- |
| That of `json.ist`, 1.7 MB | 309,400 | 120,800 | 61% | 177,500 | 115,700 | 35% |
| Messages with text, 1.3 MB | 125,600 | 46,000 | 63% | 108,000 | 72,400 | 33% |
| An answer of an API, 1.5 KB | 157.6 | 75.1 | 52% | 123.3 | 79.2 | 36% |
| A request, 56 bytes | 5.8 | 4.0 | 31% | 5.5 | 3.4 | 38% |

The programs of `make bench`, in millions, as the smallest of three counts:

| Program | Before | P66 | Change |
| --- | --- | --- | --- |
| `json.ist` | 5,227 | 2,714 | 48% fewer |
| `json-messages.ist` | 6,111 | 3,441 | 44% fewer |
| `text.ist` | 584 | 515 | 12% fewer |
| `text-patterns.ist` | 1,365 | 1,279 | 6% fewer |
| `event-store.ist` | 7,780 | 7,441 | 4% fewer |
| `collections.ist` | 1,128 | 1,111 | 2% fewer |
| `grouping.ist` | 8,259 | 8,236 | the same |
| `loop.ist` | 1,203 | 1,204 | the same |
| `fibers.ist` | 2,530 | 2,534 | the same |
| `calls.ist` | 1,701 | 1,712 | 0.6% more |
| One that prints a number | 46.6 | 46.6 | the same |

- **The pools** matter to large documents alone. With no limit to what they keep, and nothing else changed, reading the largest took 28% fewer instructions, and the answer of an API the same.
- **Memory.** The peak of `json.ist` went from 41 to 38 MB, since objects share the strings of their keys. After reading and dropping a document of 17 MB, a process at rest takes 94 MB instead of 66.
- **Reading the text** without making any value took 33 thousand instructions for the answer of an API in a prototype, 44% of what reading takes. The rest is making strings, vectors and tables.
- **Where the time of `json.ist` goes now,** sampled as below: 23% allocation, 7% reference counts, 8% handles and 62% the rest, half of it the library itself. After P28, allocation was 54%.
- **On Linux,** in the container of CI on the same machine, where `malloc` is another, `json.ist` takes 0.19 s of processor instead of 0.40, and `json-messages.ist` 0.20 instead of 0.39, as the fastest of seven runs that alternated the versions.
- **The same results.** 40,000 random documents, many of them damaged, gave the same values, messages and positions as before.

## Names on the stack

P75 made calls of functions written in Istle cheaper (ADR-078). On December 23, 2026, on the same machine, busy with other work, against the runtime of P76, the smallest of three counts of instructions, in millions, with the versions taken in turns. Those of `json-messages.ist` are of 25, since each run of it falls around one of two values 5% apart, in every version:

| Program | Before | P75 | Change |
| --- | --- | --- | --- |
| `calls.ist` | 1,685 | 1,204 | 29% fewer |
| `grouping.ist` | 8,201 | 6,668 | 19% fewer |
| `event-store.ist` | 7,512 | 6,710 | 11% fewer |
| `text.ist` | 491 | 447 | 9% fewer |
| `loop.ist` | 1,176 | 1,121 | 5% fewer |
| `fibers.ist` | 2,507 | 2,405 | 4% fewer |
| `collections.ist` | 1,082 | 1,041 | 4% fewer |
| `text-patterns.ist` | 1,251 | 1,246 | the same |
| `json.ist` | 2,658 | 2,653 | the same |
| `json-messages.ist` | 3,354 | 3,359 | the same |
| An empty program | 19.9 | 19.8 | the same |

A loop of a million turns that calls one function, less the same loop without the call, gives the instructions of each call:

| Function | Before | P75 |
| --- | --- | --- |
| `(function (x) x)` | 472 | 283 |
| `(function (x) (let (y x) y))` | 655 | 315 |
| `(function (x) (function () x))`, which keeps its frame | 620 | 605 |

- **The parts,** in prototypes. Names on the stack, with no reference to the code of a function that runs, took `calls.ist` to 22% fewer. The smaller changes to the call and to the loop of the machine made the rest.
- **Which calls gain.** In `calls.ist`, `grouping.ist` and `json-messages.ist`, almost every call in Istle is of a function that makes no other, as are 97% in `event-store.ist`, and 96% to 99% in the tests of the programs in `packages/` and `tools/`.
- **The loop of the machine is sensitive.** The same C, with an unlikely branch inside the loop or out of it, changed `calls.ist` by up to 5% and `loop.ist` by up to 6%, as the compiler ran out of registers. Measure after each change to it.
- **Memory.** The peak of each program is the same, within 0.3 MB.
- The comparison with Lua and Janet, below, is from before P75.

## What P38 changed

P38 took patterns out during macro expansion (ADR-044), without touching the machine. Measured against the runtime of P37 on December 21, 2026, `loop.ist` was still 9% slower and `calls.ist` 5%. The instructions of `core/machine.c` were the same: the new code had only moved them in the executable, and unused functions added to the runtime of P37 changed its times too, by up to 3%.

Aligned to 64 bytes, the machine takes the same time wherever it falls. Each time is the median, of twenty runs or more for these four, with the versions alternating at each run; `calls.ist` and `loop.ist` count processor time:

| Program | P37 | P38 |
| --- | --- | --- |
| `calls.ist` | 0.161 s | 0.163 s |
| `loop.ist` | 0.149 s | 0.149 s |
| `event-store.ist` | 0.735 s | 0.737 s |
| `json.ist` | 0.388 s | 0.383 s |

`collections.ist` and `text.ist` take the same time, and `fibers.ist` 0.269 s instead of 0.265 s, as the median of nine runs.

## What P28 changed

The runtimes of P26, P27 and P28 ran on the same machine, alternating at each run. Each time is the median of fifteen runs. The peak of memory of each program is at most 6% above that after P27.

| Program | P26 | P27 | P28 | Faster than P27 by | Faster than P26 by |
| --- | --- | --- | --- | --- | --- |
| `calls.ist` | 0.428 s | 0.225 s | 0.160 s | 1.41 times | 2.68 times |
| `collections.ist` | 0.574 s | 0.457 s | 0.134 s | 3.41 times | 4.28 times |
| `fibers.ist` | 0.524 s | 0.287 s | 0.240 s | 20% | 2.18 times |
| `json.ist` | 0.415 s | 0.402 s | 0.357 s | 13% | 16% |
| `loop.ist` | 0.445 s | 0.194 s | 0.143 s | 1.36 times | 3.11 times |
| `text.ist` | 0.078 s | 0.057 s | 0.051 s | 12% | 54% |

- **Pools** (ADR-034). Frames, functions, nodes, strings, vectors, tables and their nodes go back to a pool of their size in the context, and come from it first. Nodes of tables and vectors grow from one pool to the next instead of being reallocated, which is most of what `json.ist` gained.
- **Last uses** (ADR-034). An update of a vector or a table held by a local name, at its last use, finds a single reference and changes its nodes in place, which is what `collections.ist` gained.
- **Direct calls** (ADR-034). A call of a function of the core by its name checks that the name still holds it, and calls it without putting it on the stack; the usual case stays in the loop of the machine.
- **Text.** UTF-8 is checked eight bytes of ASCII at a time.

`json.ist` was to be 15% faster than after P27. What is left of its time is mostly the library reading and writing text, and the handles of the library API, not the allocation of the core.

## P27

The changes of P27, measured the same way against the runtime of P26, made `calls.ist` 1.92 times as fast, `collections.ist` 20% faster, `fibers.ist` 45%, `json.ist` 6%, `loop.ist` 2.34 times and `text.ist` 28%: code runs as bytecode (ADR-033), a call takes one frame, the positions of a call are found only when a fault asks for them, and functions of the core take their arguments where they are on the stack.

## P26

The changes of P26, measured the same way against the runtime before it, made `calls.ist` 33% faster, `collections.ist` 28%, `fibers.ist` 30%, `json.ist` 32%, `loop.ist` 44% and `text.ist` 81%:

- **Buffers** share a storage that grows at its end, so joining a piece to a buffer no longer copies it, and `text.ist` grows linearly.
- **Numbers** are written by the core without `snprintf`, with the same text as before.
- **Functions of the core** that need no library API work on the values of the fiber, without handles and scopes.
- **Local names** are found by their place in the frames around them (ADR-032), and global names without walking the local frames.

## Direct calls to the standard library

P79 let `text` and `json` work on values without handles, and moved the count of arguments out of the functions (ADR-083). On December 24, 2026, on the same machine, busy with other work, against the runtime of P78, with the versions taken in turns. The instructions of one call, with the loop around it subtracted, as the smallest of three counts:

| Call | Before | P79 | Change |
| --- | --- | --- | --- |
| `length` of a string, of the core | 166 | 167 | the same |
| `text/of` of a string | 386 | 158 | 59% fewer |
| `text/position-of` | 687 | 332 | 52% fewer |
| `text/slice` | 980 | 563 | 43% fewer |
| `text/number` | 559 | 268 | 52% fewer |
| `text/trim` | 727 | 414 | 43% fewer |
| `json/parse` of a number | 680 | 417 | 39% fewer |
| `json/of` of a number | 788 | 479 | 39% fewer |

The programs of `make bench`, in millions, as the smallest of five counts:

| Program | Before | P79 | Change |
| --- | --- | --- | --- |
| `library-calls.ist` | 1,483 | 974 | 34% fewer |
| `json-messages.ist` | 3,394 | 2,567 | 24% fewer |
| `json.ist` | 2,665 | 2,099 | 21% fewer |
| `text.ist` | 447 | 390 | 13% fewer |
| `text-patterns.ist` | 1,246 | 1,221 | 2% fewer |
| `calls.ist` | 1,204 | 1,204 | the same |
| `collections.ist` | 1,043 | 1,043 | the same |
| `fibers.ist` | 2,404 | 2,410 | 0.3% more |
| `grouping.ist` | 6,665 | 6,668 | the same |
| `loop.ist` | 1,120 | 1,120 | the same |
| `event-store.ist`, the median of 15 | 6,745 | 6,722 | the same |

- **The loop of the machine is sensitive.** The first version made `calls.ist`, `loop.ist` and `fibers.ist` 5% slower, though they call no library: with the check of the count inside, the compiler stopped putting the call of a function of the core inline, which left the loop fewer registers. That call is now always inline.

## Compared with Lua and Janet

`tests/bench/lua/` and `tests/bench/janet/` hold the same programs in Lua and Janet, and `make bench` runs them too when `lua` and `janet` are on the `PATH`. Each prints the same result as its Istle version. Both languages compile to bytecode for a virtual machine written in C, which is what ADR-016 weighs.

The versions in the other languages are written as people write them in those languages, so they do not do the same work:

- In `collections`, Lua tables and Janet arrays and tables change in place. Istle builds a new version of the vector or table at every step (ADR-004, ADR-013).
- In `text`, Lua joins the lines once with `table.concat`, and Janet buffers grow in place.
- In `fibers`, Lua has no channels, so each relay is a coroutine that asks the one before it for a value. Three coroutines still pause for each value.
- In `loop`, Janet numbers are all floats.
- `json` has no versions in the other languages, because neither has JSON in its standard library.

`make bench` with `BENCH_RUNS=15`, on December 22, 2026, after P62 and P63, on the same machine with macOS 27.3: Lua 5.5.1 and Janet 1.43.1 from Homebrew. The times of Istle are lower than in *Results*, which holds those after P28. A program that only prints a number takes 4 ms in Istle, 2 ms in Lua and 3 ms in Janet, so starting does not change the comparison.

| Program | Istle | Lua | Janet | Istle against Lua | Istle against Janet |
| --- | --- | --- | --- | --- | --- |
| `calls` | 0.108 s | 0.036 s | 0.061 s | 3.0 times slower | 1.8 times slower |
| `loop` | 0.068 s | 0.021 s | 0.067 s | 3.2 times slower | about the same |
| `fibers` | 0.139 s | 0.128 s | 0.164 s | 1.1 times slower | 15% less time |
| `collections` | 0.091 s | 0.010 s | 0.046 s | 9 times slower | 2.0 times slower |
| `text` | 0.034 s | 0.044 s | 0.044 s | 23% less time | 23% less time |

- Against Janet after P28, Istle was 2.5 times slower in `calls` and 1.9 times slower in `loop`. The instructions that calculate by themselves (ADR-066) are the main change since then in what these two programs run.
- In `collections`, what is left comes mostly from the persistent structures, which the other languages do not build.

## Profiling

P82 added `istle profile` (ADR-086). On December 27, 2026, on the same machine, the smallest of seven counts of instructions, in millions, alternating the versions:

| Program | P81 | P82 | Profiled | More when profiled |
| --- | --- | --- | --- | --- |
| `calls.ist` | 1,204 | 1,204 | 1,306 | 8.5% |
| `loop.ist` | 1,121 | 1,121 | 1,190 | 6.2% |
| `collections.ist` | 1,041 | 1,042 | 1,102 | 5.7% |
| `text.ist` | 390 | 391 | 410 | 4.8% |
| `library-calls.ist` | 973 | 975 | 1,051 | 7.7% |
| `text-patterns.ist` | 1,221 | 1,222 | 1,229 | 0.5% |
| `json.ist` | 2,099 | 2,102 | 2,111 | 0.4% |
| `json-messages.ist` | 2,566 | 2,581 | 2,587 | 0.2% |
| `fibers.ist` | 2,426 | 2,431 | 2,597 | 6.8% |
| `grouping.ist` | 6,668 | 6,675 | 7,029 | 5.3% |
| `event-store.ist` | 6,652 | 6,705 | 6,872 | 2.5% |

- A program that is not profiled executes up to 0.8% more, in `event-store.ist`, whose counts vary by 2% from one run to the next, and up to 0.3% in the programs that do not use the disk or many small messages. What it adds is the count of the allocated bytes, three instructions in each allocation.
- Prototypes compared the ways of taking samples, before the choice. Looking for a request at each step in the only machine took 1.6% more in `calls.ist` and 1.8% in `loop.ist`. Stopping at each step through the limits (ADR-055) took 2.5 times as many in `calls.ist` and 2.7 times in `loop.ist`, only when profiled.
- The profiles find what these programs exercise: `fibonacci` takes all of `calls.ist`, `text-patterns/find-all` and `text-patterns/replace` nine tenths of `text-patterns.ist`, and `json/parse` and `json/of` four fifths of `json.ist`. In `event-store.ist`, `binary/parse`, `files/read-at` and `files/write-at` take 40%.
- A program that computes for 0.3 ms and then sleeps for 2 ms showed that asking for samples while it slept gave that time to the scheduler. Asking only while it runs, at moments that vary, gives the function 79% to 91% of the time, where about 90% is its own.

## Statistics of memory

P83 counts the living objects of each type (ADR-088). On December 27, 2026, on the same machine, the smallest of seven counts of instructions, in millions, alternating the versions:

| Program | P82 | P83 | Change |
| --- | --- | --- | --- |
| `calls.ist` | 1,207 | 1,205 | −0.1% |
| `loop.ist` | 1,122 | 1,122 | 0.0% |
| `collections.ist` | 1,043 | 1,042 | −0.1% |
| `text.ist` | 391 | 393 | +0.5% |
| `library-calls.ist` | 976 | 978 | +0.2% |
| `text-patterns.ist` | 1,221 | 1,222 | +0.1% |
| `json.ist` | 2,099 | 2,107 | +0.4% |
| `json-messages.ist` | 2,600 | 2,598 | −0.1% |
| `fibers.ist` | 2,433 | 2,447 | +0.6% |
| `grouping.ist` | 6,677 | 6,675 | 0.0% |
| `event-store.ist` | 6,685 | 6,669 | −0.2% |

- A prototype that also counted the bytes of each type took 2.2% more in `text.ist`, 1.7% in `json-messages.ist` and 1.4% in `fibers.ist`, so the bytes were left out.
- `memory/cells` took about 5 ms to walk through a cell with a vector of 200,000 tables, which keep 34 MiB. `memory/statistics` takes the same time however much there is.

## Debugging

P84 added `istle debug` (ADR-089). On December 27, 2026, on the same machine, the smallest of seven counts of instructions, in millions, alternating the versions, and the smallest of three in the debugger without any stop:

| Program | P83 | P84 | Change | In the debugger | More there |
| --- | --- | --- | --- | --- | --- |
| `calls.ist` | 1,204 | 1,204 | 0.0% | 1,693 | 40.6% |
| `loop.ist` | 1,121 | 1,121 | 0.0% | 1,503 | 34.1% |
| `collections.ist` | 1,041 | 1,043 | +0.1% | 1,184 | 13.5% |
| `text.ist` | 393 | 393 | 0.0% | 428 | 9.0% |
| `library-calls.ist` | 978 | 977 | −0.1% | 1,137 | 16.4% |
| `text-patterns.ist` | 1,223 | 1,224 | +0.1% | 1,235 | 0.9% |
| `json.ist` | 2,102 | 2,104 | +0.1% | 2,137 | 1.6% |
| `json-messages.ist` | 2,587 | 2,586 | 0.0% | 2,604 | 0.7% |
| `fibers.ist` | 2,445 | 2,456 | +0.4% | 2,905 | 18.3% |
| `grouping.ist` | 6,674 | 6,670 | −0.1% | 7,369 | 10.5% |
| `event-store.ist` | 6,671 | 6,652 | −0.3% | 7,257 | 9.1% |

- What a program pays without the debugger is a look at whether there is one each time that a fiber takes its turn, which only `fibers.ist` shows.
- The executable takes 39 KB more, most of them for the third copy of the machine.

## Where the time goes

`sample`, on macOS, sampled each program after P28, made long enough to run for more than a second. Each sample counts toward the function at the top of the stack, grouped like this:

- **Machine:** the loop of the machine and the calls that it makes, with their frames and stacks.
- **Reference counts:** freeing objects whose last reference goes, and what they refer to.
- **Allocation:** the pools, `malloc`, `free` and `realloc`, with what they call, and moving memory.
- **Handles:** the handles and scopes of the library API (ADR-010), which only libraries and a few functions of the core used then.

| Program | Machine | Reference counts | Allocation | Handles | Other |
| --- | --- | --- | --- | --- | --- |
| `calls.ist` | 78% | 6% | 8% | – | 8% |
| `loop.ist` | 66% | 5% | 3% | – | 26% |
| `fibers.ist` | 54% | 6% | 23% | – | 18% |
| `collections.ist` | 53% | 5% | 12% | – | 30% |
| `json.ist` | – | 4% | 54% | 6% | 36% |

- In `calls` and `loop`, allocation is no longer a large part: frames come from the pools. Most of the time is the machine choosing the next instruction and calling functions.
- In `fibers`, allocation is still a fifth of the time, outside frames: what a fiber and a channel allocate when a fiber pauses and resumes.
- In `json`, the library allocates the many small values of a document one at a time and frees them all at once, more than a pool keeps, so most of them still go through `malloc` and `free`.

## What comes next

- **The machine** still takes most of the time of code that calls functions. Arithmetic no longer leaves it (ADR-066), and most calls allocate nothing (ADR-078), so what is left is choosing instructions and moving values on the stack.
- **Fibers:** what pausing and resuming a fiber allocates.
- **Libraries:** `text` and `json` make no handles since P79 (ADR-083). The others still do, and move when a measure shows that their calls matter.
- Left out of P28: folding constants, a linear intermediate representation, and pools for what libraries allocate.
