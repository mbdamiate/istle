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
- **Language tests:** `tests/lang.sh` runs each `tests/lang/*.ist` with a sanitized `istle` and compares the output with the `.expected` file next to it: stdout, then stderr, then the exit status when it is not zero.

## Stack limits

Code nests up to 1,000 levels in the reader and 5,000 evaluations in the evaluator (`core/internal.h`). On macOS, reaching the evaluator's limit takes about 1.5 MiB of C stack in the `make` build and 5 MiB in the sanitized one, out of the 8 MiB a main thread usually has. An embedder that evaluates on a smaller thread stack can overflow it.

## Formatting

LLVM style with 4-space indentation and 100 columns. `make format-check` requires major version 22, because output differs between versions. It uses `clang-format` from the `PATH`, then Homebrew's `llvm@22`.

## CI

Each job runs `make`, `make test` and `make format-check`:

| Job | Pull requests | Pushes to `main` |
| --- | --- | --- |
| Linux with clang | Yes | Yes |
| Linux with gcc | Yes | Yes |
| macOS with clang | No | Yes |

macOS stays out of pull requests because development happens on macOS, where `make test` runs before each one, and its runners are slower to start and cost more.

## Open items

- [ ] Whether macOS returns to pull requests in P07, when the event loop gets code specific to it.
- [ ] License. The repository stays private until it is chosen.
- [ ] Fuzzing the reader. Apple clang does not ship libFuzzer.
- [ ] Static analysis with clang-tidy.
- [ ] Windows support.
- [ ] Test coverage.
