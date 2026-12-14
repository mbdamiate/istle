# Istle

Istle is a small, embeddable Lisp written from scratch in C, in the spirit of Janet. Its core performs no I/O: standard input and output, files, the clock, networking and the event loop all come in as plugins behind a C API, so whoever embeds the language decides what it can do.

The name comes from istle, a plant fibre, a nod to the language's cooperative fibers. Source files use the `.ist` extension.

> **Status:** early development. There is no runnable interpreter yet; `STATUS.md` says what comes next.

## Build

You need a C11 compiler, GNU Make and, for the format check, clang-format 22.

| Command | What it does |
| --- | --- |
| `make` | Builds the core library, the bundled plugins and the `istle` executable. Nothing to build until P01. |
| `make test` | Builds with AddressSanitizer and UndefinedBehaviorSanitizer and runs all tests. |
| `make format-check` | Checks formatting with clang-format. |
| `make format` | Applies the formatting. |

If clang-format is not found, pass it explicitly: `make format-check CLANG_FORMAT=/path/to/clang-format`.

## Documents

- [Istle Roadmap](docs/roadmap.md): phases, dependencies and done criteria
- [Istle ADRs](docs/adrs.md): architecture decisions and open questions
- [Istle Tech Stack](docs/tech-stack.md): compilers, build, sanitizers and tests
- [Istle Naming Guide](docs/naming.md): names of special forms and built-in functions
- [Glossary](GLOSSARY.md): language and runtime terms
