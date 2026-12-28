# Istle

Istle is a Lisp written from scratch in C for network services and command-line tools, where it aims to compete with Node.js and Java (ADR-082). A core that performs no I/O holds the language, and a standard library that every program has, in `libraries/`, brings standard input, output and error, files, the clock, networking and the event loop itself. The name comes from istle, a plant fibre, a nod to the language's cooperative fibers. Source files use the `.ist` extension.

Scope rule: what serves services and command-line tools comes first, in small phases that each leave something that runs. Embedding Istle in other programs, graphical interfaces, Android and numeric computing are not goals.

## Where things live (one source each)

| Document | Holds |
|----------|-------|
| `STATUS.md` | Work in progress: current phase, next step, blockers. **Read it first in every session.** |
| `docs/roadmap.md` (*Istle Roadmap*) | Phases, dependencies, done criteria, milestones, and phase status (**Done (date)**). |
| `docs/adrs.md` (*Istle ADRs*) | Architecture decisions (ADR-001 to ADR-094) and open questions. |
| `docs/tech-stack.md` (*Istle Tech Stack*) | Compilers, build tool, sanitizers, test and fuzz tools, with versions. |
| `docs/reference.md` (*Istle Reference*) | The rules of names (ADR-002), then every special form and built-in function. Its examples run in `make test`. |
| `docs/tutorial.md` (*Istle Tutorial*) | Teaches the core of the language and how to think in functions, chapter by chapter. Its examples run in `make test`. |
| `docs/services.md` (*Istle Services*) | How to write a network service and keep it running. `make test` makes its files and runs it. |
| `docs/language-server.md` (*Istle Language Server*) | How to set up editors for Istle: the colors of `editors/` and the language server of `tools/language-server/`. |
| `docs/debug-adapter.md` (*Istle Debug Adapter*) | How to debug programs from an editor, with the adapter of `tools/debug-adapter/`. |
| `docs/benchmarks.md` (*Istle Benchmarks*) | Results of `make bench`, where the time goes, and what they mean for ADR-016. |
| `docs/ideas.md` (*Istle Ideas*) | Ideas for later that no phase holds yet: what each solves, and what it depends on. |
| `CHANGELOG.md` | What programs can notice in each version (ADR-093). The change that brings it writes it there. |
| `VERSION` | The version of the language, with `-development` between versions. |
| `GLOSSARY.md` | Language and runtime terms (fiber, stream, pin, opaque value). No implementation details. |
| `include/istle.h` | The internal API between the core and the libraries of the standard library. It is the only header of the core they may include, but for `text` and `json`. |
| `include/istle_values.h` | The values themselves, without handles, for the libraries whose calls measures showed to matter: `text` and `json` (ADR-083). |

Do not create parallel plan or status files, and keep ADRs in the single file `docs/adrs.md` (no `docs/adr/`).

File names: convention files at the root in capitals (`README.md`, `CLAUDE.md`, `GLOSSARY.md`, `STATUS.md`, `CHANGELOG.md`, `VERSION`); every other document in `docs/` in kebab-case. Documents cite each other by italic title (*Istle Tech Stack*), not by path.

## Working protocol

- At the start of a session, read `STATUS.md` and the Roadmap rows of the current phase.
- Once the user has approved a phase's decisions ("pode aplicar"), carry the phase through to its pull request without asking between steps. Implementation choices that follow from approved decisions are made and reported, not asked. Stop and ask only for a choice that is hard to reverse (an ADR, what programs in Istle rely on, the value representation, the bytecode format once it exists), changes the phase's scope in the Roadmap, adds a dependency, or contradicts an approved decision; for a failure that cannot be fixed; and for the merge.
- Commit, push to the phase branch and open the pull request without asking: none of it touches `main`. Then ask whether to merge once CI is green. When no service runs CI, run `make ci-linux-arm64` here (or `make ci-linux-x86_64` on an x86_64 machine): it reports its result to the pull request.
- Update `STATUS.md` (rewrite, do not append) whenever the current phase, the next step, a blocker or a pending decision changes.
- The change that completes a phase marks it **Done (YYYY-MM-DD)** in the Roadmap and moves `STATUS.md` to the next phase.
- Check `STATUS.md` against the Roadmap and git at the start of a session, before opening the pull request and after the merge. Fix any difference on the phase branch or, after the merge, in a pull request of its own.
- After the merge, finish the phase:
  1. Check that CI on `main` is green, or run a `ci-linux-*` target on it.
  2. Delete the phase branch (local and remote) and its worktrees. List any others and ask; never delete one with uncommitted changes without asking.
  3. End with a prompt, in the chat, that starts the next phase in a new session. It points to `STATUS.md` and repeats nothing from it; anything else the next session needs goes into `STATUS.md` first.
- A decision that is hard to reverse goes into an ADR; a tool choice goes into the Tech Stack. Ideas not yet decided stay out of the ADRs until the user asks for one; they go into *Istle Ideas*, and leave it in the same commit that drafts them as a phase in the Roadmap.

## Conventions

- Documents and code are written in English; conversation with the user may be in Portuguese.
- One branch and one pull request per phase: branch `p01-hello-world`, PR title `P01: Hello world`. GitHub issues are for bugs only, never ideas or a second list of phases.
- No pull request is merged until `make ci-linux-x86_64` or `make ci-linux-arm64` has passed on its last commit, in a service of CI or on a machine of the user's. CI is these commands, not a service: *Istle Tech Stack* describes them, and the host of the repository only runs and reports them.

## Commands

- `make`: build the core library, the standard library and the `istle` executable.
- `make test`: build with AddressSanitizer and UndefinedBehaviorSanitizer and run all tests. This is the done criterion of every phase; run it before finishing.
- `make packages-test`: run the tests of the packages in `tests/packages/project.ist`, which have repositories of their own, with the `istle` just built (ADR-087). It needs a network the first time. Run it before the pull request of a phase that changes the language, the standard library or the `istle` executable.
- `make stress` and `make fuzz`: large loads, and random code for a minute. Run both before the pull request of a phase that changes `core/` or an I/O library.
- `make coverage`: show which lines the tests never reach.
- `make tidy`: static analysis with clang-tidy. Run it before the pull request of a phase that changes C code.
- `make editors-test`: test the colors and the indentation of `editors/`, and debugging in VS Code, with the editors themselves. Run it before the pull request of a phase that changes `editors/`, `tools/debug-adapter/` or the syntax.
- `make install`, `make uninstall`: install what `make` built under `PREFIX`, `/usr/local` by default, with `DESTDIR` before it, or remove it (ADR-093).
- `make release`: make the built program of this machine and the installer (ADR-094) from the commit at `HEAD`, in `build/release/`, and test them as on a clean one; `RELEASE_SYSTEM=linux` makes that for Linux with Podman. Run both before the pull request of a phase that changes `ci/release/`, the `Makefile` or what Istle needs from the system.
- `make bench`: time the benchmarks in `tests/bench/`, as *Istle Benchmarks* describes.
- `make format-check`: check formatting, of C with clang-format and of Istle with `istle format`. `make format` applies it.
- `make ci-linux-arm64`, `make ci-linux-x86_64`, `make ci-macos-arm64`, `make ci-macos-x86_64`: CI on the commit at `HEAD`, for the system and architecture in the name; Linux runs in the container of `ci/Dockerfile`. `make ci-logs` and `ci/logs.sh` read their logs in `build/ci/`.
- `./build/istle test [--name text] [--time milliseconds] [--runs count] [--seed number] [path ...]`: run the tests of these files, of the `-test.ist` files in these directories, or, without paths, of the project of the current directory (ADR-090), written with `test`, `test-fault` and `property` (ADR-042, ADR-063, ADR-071).
- `./build/istle check [file.ist ...]`: show what would fault in these files, or in those of the project, without running them (ADR-047).
- `./build/istle lint [file.ist ...]`: warn about names that are never used and forms that do nothing in these files, or in those of the project (ADR-054).
- `./build/istle format file.ist ...`: write these files in the layout of Istle code; `--check` before them only shows which would change (ADR-053).
- `./build/istle profile [--output file] file.ist [argument ...]`: run a program and show where its time and its memory go, by function and by line (ADR-086).
- `./build/istle debug [--commands file | --connect path] file.ist [argument ...]`: run a program and stop it at lines, at faults or with Ctrl-C, to look at its calls, names and fibers (ADR-089), or let the debug adapter do it (ADR-091).
- `./build/istle packages fetch|add|update|remove [argument ...]`: get the packages of the project of the current directory from repositories of Git, and change which ones it uses (ADR-092).
- `./build/istle doctor`: show what Istle uses of the system, what is missing and how to install it (ADR-093); `./build/istle --version` shows the version.
- `./build/istle [--memory bytes] [--steps count] [--time milliseconds] file.ist [argument ...]`: run a program, with limits if any are given (ADR-056); `./build/istle` with no file starts the REPL.

The build tool and flags are recorded in *Istle Tech Stack*; change them there first.

## What belongs in this repository (ADR-087)

What must change together with the language: the core, the standard library, the `istle` executable, its tools, the support for editors, and their tests and documents. Everything else written in Istle is a package. Do not add a new package here: propose a repository of its own, as [istle-event-store](https://github.com/mbdamiate/istle-event-store), [istle-web-framework](https://github.com/mbdamiate/istle-web-framework) and [istle-static-site-generator](https://github.com/mbdamiate/istle-static-site-generator) have. When a change of the language breaks one of them, fix the package first, give it a new version, and then run `istle packages update` in `tests/packages/`.

## Language design rules (from *Istle ADRs*)

- **A core without I/O (ADR-082).** The core holds the reader, the evaluator, value types, collections, memory management, fibers and the library interface. It performs no I/O: no `stdio.h` output, `fopen`, sockets, clocks or randomness in `core/`. Those come from the standard library, which is the set of libraries in `libraries/`.
- **Descriptive names (ADR-002).** No names that say nothing at the language level: `first`, `rest`, `prepend`, `function`, never `car`, `cdr`, `cons`, `lambda`, `gensym`. Traditional names that say what they do, such as `quote` and `unquote`, are fine. No abbreviations in the names that the language and its libraries define, except established acronyms (`json`); parameters in Istle code are free. New built-ins are added to *Istle Reference*.
- **Names of libraries (ADR-073).** They start with the name of the library, `text/slice`, and do not repeat it: `json/parse`. Each file declares its libraries with `(use text)`. Istle code brings in only `print`, with `(use standard-streams print)`, and writes the others whole. Only the core, the prelude and what the `istle` executable defines have no prefix.
- **Words over punctuation.** Avoid symbolic notation in Istle code, including in macros and templates: `(quote x)`, never `'x`. Never introduce one on your own: when a phase needs new syntax, grill the user about it first.
- **Data structures (ADR-003).** Linked lists represent code; vectors, tables, UTF-8 strings, buffers, symbols, keywords, 64-bit integers, floats, booleans and nil are the everyday types. Sequence functions accept lists and vectors alike.
- **Immutable by default (ADR-004).** No built-in mutates a value. "Updates" return new values.
- **Reference counting (ADR-005).** In-place reuse when a value has a single reference is an optimization of the runtime, never visible to programs.
- **Errors as values (ADR-006, ADR-014).** Functions that can fail return their plain value or an error, and `try` propagates it. A defect in the program is a *fault*, which ends it, or only the fiber if `start-supervised` started it (ADR-084): never call one an error, in code or documents. No exceptions, and no `longjmp` across the library API.
- **Streams (ADR-007).** All I/O goes through the stream interface (read, write, close on buffers). Stream operations never block: they return "not ready" and what to wait on. A stream is a resource with stream operations (ADR-015).
- **Fibers (ADR-008).** Cooperative fibers on a single thread; the event loop is a library.
- **Macros (ADR-009).** Unhygienic macros, expanded before evaluation, with automatic unique names in templates.

## Code conventions

- C11, no dependencies in `core/` beyond the C standard library. Compile with `-std=c11 -Wall -Wextra -Wpedantic -Werror`.
- Layout: `core/` (runtime), `include/` (internal API), `libraries/<name>/` (one folder per library, and `libraries/openssl/`, which three of them share), `cli/` (the `istle` executable), `tools/<name>/` (tools of the language written in Istle, outside the executable), `editors/<name>/` (colors and indentation for each editor), `tests/`.
- Symbols of `include/istle.h` carry the `istle_` prefix, and those of `include/istle_values.h` the `core_` prefix; everything else in `core/` is `static` or declared in internal headers under `core/`.
- Library API (ADR-010, ADR-083): values are opaque handles; libraries never see internal structs, except `text` and `json`, which count references by hand. Each function declares how many arguments it takes, and does not count them. Each library exports one init function that declares its name and registers its functions and types. Libraries never touch reference counts: values live until the library call returns, and a value kept beyond the call is pinned and later unpinned explicitly.
- No abbreviations in C names: `length`, `context`, `result`, never `len`, `ctx`, `res`. The exceptions are loop counters (`i`, `j`), the two sides of an operation (`a`, `b`), `argc` and `argv`, and names that come from C, the operating system or a library.
- Every allocation goes through the core allocator, never raw `malloc` in libraries.
- Tests: C unit tests in `tests/` named after the file they cover (`tests/reader_test.c`); language-level tests as `.ist` files in `tests/lang/` with their expected output next to them; tests of the programs in `tools/<name>/` as files there that end in `-test.ist`, which `istle test` runs; programs that use packages in `tests/lang/projects/`; examples in documents as a block marked `lisp`, or `lisp test` for tests, followed at once by a block marked `output`, which `tests/docs.sh` runs.
- Formatting by clang-format (`.clang-format` at the root) for C and by `istle format` for Istle; Markdown is formatted by hand.
