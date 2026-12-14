# Istle Tech Stack

| Tool | Choice |
| --- | --- |
| Language | C11; no dependencies in `core/` beyond the C standard library |
| Compilers | clang on macOS (Apple clang 21 locally), clang and gcc on Linux |
| Build | One `Makefile`, compatible with GNU Make 3.81, the version macOS ships |
| Tests | In-repo harness, `tests/test.h` |
| Formatting | clang-format 22 (CI pins 22.1.8) |
| CI | GitHub Actions |

## Compiler flags

- Always: `-std=c11 -Wall -Wextra -Wpedantic -Werror`
- `make`: `-O2 -g`
- `make test`: `-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g -O1`

Apple clang's AddressSanitizer does not detect leaks, so leaks are caught only by the Linux jobs in CI.

## Tests

- **C unit tests:** each `tests/*_test.c` is its own executable, built with the sanitizers and linked against the core and the plugins.
- **Language tests (from P01):** a shell script runs each `tests/lang/*.ist` and compares the output with the `.expected` file next to it.

## Formatting

LLVM style with 4-space indentation and 100 columns. `make format-check` requires major version 22, because output differs between versions. It uses `clang-format` from the `PATH`, then Homebrew's `llvm@22`.

## CI

Every pull request and every push to `main` runs `make`, `make test` and `make format-check` on:

- Linux with clang
- Linux with gcc
- macOS with clang

## Open items

- [ ] License. The repository stays private until it is chosen.
- [ ] Fuzzing the reader. Apple clang does not ship libFuzzer.
- [ ] Static analysis with clang-tidy.
- [ ] Windows support.
- [ ] Test coverage.
