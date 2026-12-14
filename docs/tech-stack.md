# Istle Tech Stack

| Tool | Choice |
| --- | --- |
| Language | C11; no dependencies in `core/` beyond the C standard library |
| Compilers | clang on macOS (Apple clang 21 locally), clang and gcc on Linux |
| Build | One `Makefile`, compatible with GNU Make 3.81, the version macOS ships |
| Tests | In-repo harness, `tests/test.h` |
| Line editing | linenoise, only in the `repl` plugin |
| Formatting | clang-format 22 (CI pins 22.1.8) |
| CI | GitHub Actions |

## Compiler flags

- Always: `-std=c11 -Wall -Wextra -Wpedantic -Werror`
- `make`: `-O2 -g`
- `make test`: `-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g -O1`

Apple clang's AddressSanitizer does not detect leaks, so leaks are caught only by the Linux jobs in CI.

`make test` also builds linenoise with the sanitizers. Both builds silence its warnings with `-w`.

## linenoise

The `repl` plugin uses [linenoise](https://github.com/antirez/linenoise) for line editing and history. It is the only dependency beyond the C standard library and the operating system.

- **Version:** commit `a473823d74b93eab2ba83480df16ed37617493f2`. Its latest release, 2.0, limits a line to 4 KiB and breaks up pasted lines.
- **License:** BSD 2-Clause, in `plugins/repl/linenoise/LICENSE`.
- **Copy:** the files in `plugins/repl/linenoise/` are unchanged. To update it, replace them and the commit above.
- **Memory:** `plugins/repl/line_editor.c` compiles it with the allocator of the core in place of `malloc`.

It was preferred over isocline, which is over four times larger and documents no way to read without blocking, and over GNU readline, whose license is the GPL.

## Tests

- **C unit tests:** each `tests/*_test.c` is its own executable, built with the sanitizers and linked against the core and the plugins.
- **Language tests:** `tests/lang.sh` runs each `tests/lang/*.ist` with a sanitized `istle` and compares the output with the `.expected` file next to it: stdout, then stderr, then the exit status when it is not zero. Each `tests/lang/*.input` goes to the standard input of the REPL in the same way.
- **REPL in a terminal:** `tests/repl_test.c` types into a pseudo-terminal.

## Stack limits

Code nests up to 1,000 levels in the reader and 5,000 evaluations in the evaluator (`core/internal.h`). Expanding macros and filling templates count towards the same limit. On macOS, reaching it takes up to 2.5 MiB of C stack in the `make` build and 6 MiB in the sanitized one, out of the 8 MiB a main thread usually has. An embedder that evaluates on a smaller thread stack can overflow it.

## Formatting

LLVM style with 4-space indentation and 100 columns. `make format-check` requires major version 22, because output differs between versions. It uses `clang-format` from the `PATH`, then Homebrew's `llvm@22`.

## CI

On each pull request and each push to `main`, one Linux job with clang and one with gcc run `make`, `make test` and `make format-check`.

macOS is disabled for now, because its runners can stay in the queue for long and cost more. Development happens on macOS, where `make test` runs before each pull request.

## Open items

- [ ] When macOS returns to CI. In P07 the event loop gets code specific to it.
- [ ] License. The repository stays private until it is chosen.
- [ ] Fuzzing the reader. Apple clang does not ship libFuzzer.
- [ ] Static analysis with clang-tidy.
- [ ] Windows support.
- [ ] Test coverage.
