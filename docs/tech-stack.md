# Istle Tech Stack

| Tool | Choice |
| --- | --- |
| Systems | Linux, on x86_64 and arm64, and macOS. WSL counts as Linux; Windows itself is not supported |
| Language | C11; no dependencies in `core/` beyond the C standard library |
| Compilers | clang on macOS (Apple clang 21 locally), clang and gcc on Linux |
| Build | One `Makefile`, compatible with GNU Make 3.81, the version macOS ships |
| Tests | In-repo harness, `tests/test.h` |
| Line editing | linenoise, only in the `repl` library |
| Formatting | clang-format 22 (CI pins 22.1.8) for C, `istle format` for Istle |
| Static analysis | clang-tidy 22 (CI pins 22.1.8) |
| Editors | Tree-sitter 0.27, `vscode-languageclient` 12, `@vscode/vsce` 4, `@vscode/test-electron` 4; only for `editors/` |
| License | MIT, in `LICENSE` |
| Event loop | kqueue on macOS, epoll on Linux, only in the `event-loop` library |
| Names of hosts | `getaddrinfo` in POSIX threads, only in the `networking` library |
| Random bytes | `getentropy`, only in the `randomness`, `cryptography`, `websockets` and `isolation` libraries and in `cli/` |
| TLS and cryptography | OpenSSL 3.0 or later, opened at the first use, only in the `tls`, `cryptography` and `websockets` libraries |
| Databases | SQLite 3.37 or later, only in the `sqlite` library |
| Compression | zlib 1.2.11 or later and zstd 1.4.0 or later, only in the `compression` library |
| Terminal | `termios` and the sequences of ANSI, only in the `terminal` and `repl` libraries |
| CI | `make ci-<system>-<architecture>`, Linux in a container of Podman; GitHub Actions runs it on GitHub |

## Compiler flags

- Always: `-std=c11 -Wall -Wextra -Wpedantic -Werror`
- Always, when linking too: `-pthread`, for the `networking`, `files`, `cryptography` and `sqlite` libraries
- Always when linking: `-lm`, for the rounding functions of the core, which Linux keeps in a library of its own
- For the `tls`, `cryptography` and `websockets` libraries and `libraries/openssl/`: the flags of the headers of OpenSSL, from `pkg-config openssl`, or else `-I` of Homebrew's `openssl`. Only the small program that tells the names of its libraries links with `-lssl -lcrypto`
- Always when linking: `-ldl`, for `dlopen`, which glibc before 2.34 keeps in a library of its own
- For the `sqlite` library and when linking: `-lsqlite3`, or `SQLITE_CFLAGS` and `SQLITE_LIBS` on the command line of `make`
- For the `compression` library and when linking: the path of `libzstd.a` and `-lz`, or `ZSTD_CFLAGS`, `ZSTD_LIBS`, `ZLIB_CFLAGS` and `ZLIB_LIBS` on the command line of `make`
- `make`: `-O2 -g`, and `-falign-functions=64` for `core/machine.c`: without it, any change elsewhere moves the machine in the executable, and *Istle Benchmarks* saw that make a program up to 9% slower. `core/machine_profiled.c` compiles the same code again for `istle profile` (ADR-086), and `core/machine_debugged.c` for `istle debug` (ADR-089), without that flag. The library is also made from nothing each time, so that the order of its files, which moves the machine too, does not depend on earlier builds
- `make test`: `-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g -O1 -DCORE_ORACLE`, which also builds the tree walker that checks the machine (ADR-033). `make tidy` defines `CORE_ORACLE` too, so that it reads the tree walker as well.

`make test` also builds linenoise with the sanitizers. Both builds silence its warnings with `-w`.

## linenoise

The `repl` library uses [linenoise](https://github.com/antirez/linenoise) for line editing, history and completing names. It is the only dependency beyond the C standard library and the operating system.

- **Version:** commit `a473823d74b93eab2ba83480df16ed37617493f2`. Its latest release, 2.0, limits a line to 4 KiB and breaks up pasted lines.
- **License:** BSD 2-Clause, in `libraries/repl/linenoise/LICENSE`.
- **Copy:** the files in `libraries/repl/linenoise/` are unchanged. To update it, replace them and the commit above.
- **Memory:** `libraries/repl/line_editor.c` compiles it with the allocator of the core in place of `malloc`, and makes room in the line for a completion, which linenoise copies without doing so.

It was preferred over isocline, which is over four times larger and documents no way to read without blocking, and over GNU readline, whose license is the GPL.

## OpenSSL

The `tls` library uses [OpenSSL](https://openssl-library.org) for TLS (ADR-029), the `cryptography` library for everything it does (ADR-057), and the `websockets` library for the SHA-1 of its handshake (ADR-065). With SQLite, zlib and zstd, it is one of the dependencies of the runtime that are not copied into the repository.

- **Version:** 3.0 or later. The libraries use only the API that 3.0 does not deprecate, with `OPENSSL_API_COMPAT` at 30000 and `OPENSSL_NO_DEPRECATED`, so OpenSSL 4 builds it too. Development uses Homebrew's `openssl`, 4.1 in December 2026; CI uses the one of each runner.
- **License:** Apache 2.0.
- **Installing:** `apt install libssl-dev` on Debian and Ubuntu, and `brew install openssl` on macOS, whose own LibreSSL has no headers. Without OpenSSL, `make` stops with a message that says so.
- **Finding it:** `make` asks `pkg-config openssl`, and without `pkg-config` uses Homebrew's `openssl`, or else its `openssl@3`. The macOS job of CI uses the `openssl@3` of its image, since Homebrew has no ready builds of newer ones for Intel and would compile them for ten minutes. `OPENSSL_CFLAGS` and `OPENSSL_LIBS` on the command line of `make` replace both, and have to name shared libraries.
- **Loading:** `libraries/openssl/` opens the shared libraries of OpenSSL with `dlopen` when a program first needs them (ADR-079), once for the process, and never closes them. It asks for those that `make` found, by the path that they declare on macOS, and by their name with its version on Linux, such as `libssl.so.3`. `libraries/openssl/libraries.sh` reads their names, with `otool` or `readelf`, from a program that `make` links with them and never runs. On Linux, one outside the directories of the system needs `LDFLAGS=-Wl,-rpath,<directory>`, as linking with it would.
- **Another major version:** needs a new build, since the headers have to match. A newer minor version, or a fix, does not.
- **Memory:** `libraries/openssl/` gives OpenSSL the allocator of the core, unless OpenSSL has already allocated.
- **Certificates of the tests:** `tests/tls/` holds an authority, a certificate that it signed for `localhost`, `127.0.0.1` and `::1`, its key, a certificate that signs itself with its own key, and a file that is not PEM. The certificates are valid for a hundred years, and `tests/tls/make-certificates.sh` makes them again. The key of the authority is not kept.

It was preferred over mbedTLS, which cannot read the certificates that the system trusts, and whose sources would be copied into the repository and compiled with the sanitizers in every build.

## SQLite

The `sqlite` library uses [SQLite](https://sqlite.org) for databases (ADR-060). It is the one of the system, and is not copied into the repository.

- **Version:** 3.37 or later, which has the counts of changes in 64 bits. In December 2026, macOS has 3.54 and Ubuntu 24.04, where CI runs, 3.45.
- **License:** public domain.
- **Installing:** `apt install libsqlite3-dev` on Debian and Ubuntu. macOS has it, with its headers in the Command Line Tools. Without it, compiling stops with a message that says so.
- **Threads:** each connection is used by a thread of its own, so SQLite runs without locks of its own around it (`SQLITE_OPEN_NOMUTEX`). A library compiled for a single thread, with `SQLITE_THREADSAFE=0`, does not serve.
- **Memory:** the library gives SQLite the allocator of the core, unless SQLite was already started.
- **macOS:** its SQLite uses `F_BARRIERFSYNC` where others use `F_FULLFSYNC`, so the library calls the latter after each commit. It also keeps the files of the write-ahead log after closing, unless told not to, which the library does.

It was preferred over a copy in the repository, a file of over 250,000 lines, which every build with the sanitizers would compile.

## zlib and zstd

The `compression` library uses [zlib](https://zlib.net) for gzip, as `istle profile` does (ADR-086), and [zstd](https://facebook.github.io/zstd/) for its own format (ADR-064). Neither is copied into the repository.

- **Versions:** zlib 1.2.11 or later, and zstd 1.4.0 or later. In December 2026, macOS has zlib 1.2.12 and Homebrew has zstd 1.6; CI uses those of Ubuntu 24.04.
- **License:** that of zlib, and BSD 3-Clause for zstd, which also offers the GPL 2.
- **Installing:** `apt install zlib1g-dev libzstd-dev` on Debian and Ubuntu, and `brew install zstd` on macOS, which has zlib. `make test` also needs the commands `gzip` and `zstd`; the second is in the package `zstd` of Debian and Ubuntu.
- **Static zstd:** `make` links `libzstd.a`, which it finds with `pkg-config libzstd` and the compiler, since the first gives the wrong directory on Ubuntu 24.04, or else in Homebrew, and stops with a message when there is none. The functions that take an allocator are declared under `ZSTD_STATIC_LINKING_ONLY`, since their dynamic versions may change, and a dynamic library makes every start slower. `ZSTD_LIBS=-lzstd` links the dynamic one anyway.
- **Memory:** both use the allocator of the core, which first asks the limit of memory of the context (ADR-055).

The built programs for Linux link the static SQLite and zlib of Ubuntu 22.04 as well (*Built programs*). `libraries/compression/licenses/` has the licenses of zlib and zstd, which go with every program that has them inside.

## Git

`istle packages` runs the command `git` of the system (ADR-092), and so do its tests and `make packages-test`. Nothing else in Istle needs it.

- **Version:** 2.12 or later, which has `protocol.allow`. In December 2026, macOS has 2.54 and Ubuntu 24.04, where CI runs, 2.43.
- **Installing:** `apt install git` on Debian and Ubuntu. macOS has it in the Command Line Tools.

## Libraries written in Istle

The Makefile turns the source of `prelude`, `sequences` and `http`, such as `libraries/prelude/prelude.ist`, into a list of bytes with `od` and `sed`, in `build/generated/`, and the library includes it. The program of `istle packages`, `cli/packages.ist`, goes into the executable in the same way. C11 has no `#embed`, and compilers may refuse string literals as long as those files.

## Tests

`make test` runs every test below on the machine, then again with `ISTLE_EVALUATOR=tree` on the tree walker, its oracle (ADR-033), with the same expected output. Only the fuzzer runs once, as it compares the two itself. `tests/run.sh` runs them, `TEST_JOBS` at a time (one by default), each with its output kept in `build/test/runs/`, and shows the outputs in the same order once all have ended; `make -j8 test TEST_JOBS=8` uses eight processors. It runs them itself rather than as targets of `make -j`, since GNU Make 3.81, the version of macOS, can wait more than a minute for a job slot after its jobs end. Tests that count descriptors or child processes wait up to 30 seconds for those that a busy machine releases late: a lookup of a name that outlives its context, and on macOS a child of a failed start.

- **C unit tests:** each `tests/*_test.c` is its own executable, built with the sanitizers and linked against the core and the libraries.
- **Language tests:** `tests/lang.sh` runs each `tests/lang/*.ist` with a sanitized `istle` and compares the output with the `.expected` file next to it: stdout, then stderr, then the exit status when it is not zero. Each `tests/lang/*.input` goes to the standard input of the REPL in the same way. The files in `tests/lang/command-line/` run with the arguments that `tests/lang.sh` gives them, and so do the projects in `tests/lang/projects/`, which use each other as packages (ADR-090). `istle check` (ADR-047) must find no problem in each test that runs without a fault. There too is a whole session of the language server (ADR-048), framed as the protocol frames it.
- **Tests of the tools:** `tests/projects.sh` runs `istle test` (ADR-042) on each `tools/<name>/`, whose files that end in `-test.ist` it finds (ADR-063), in an empty directory, and `istle check` and `istle lint` (ADR-054) on all the files of each project and of the libraries written in Istle, which must have no problem and no warning.
- **`istle packages`:** `tests/packages.sh` runs `istle packages` (ADR-092) on repositories that it makes with `git` in its output directory, without a network: what git would get from `example.com` is there too. It covers versions, the lock file, content that changed and hostile packages, whose trees `git mktree` makes, as `git add` refuses them.
- **Packages in other repositories:** `make packages-test`, which is not part of `make test`, gets the packages of `tests/packages/project.ist` at the commits of `project-lock.ist`, next to it, with `istle packages fetch --locked` (ADR-087). `tests/packages/run.sh` then runs their tests, `istle check` and `istle lint`, and the examples of their `README.md`, with the sanitized `istle`, on both evaluators at the same time. It also makes the site of `docs/` with the static site generator (ADR-069), whose links `tests/site-links.ist` checks by the HTML alone, and gives its colors to `tests/editors_test.c`, which checks that they know every special form and every macro of the prelude. What it gets stays in `build/test/packages-test/`, so only the first run needs a network. For a new version of a package, run `istle packages update` in `tests/packages/`, and commit both files.
- **The service of the documents:** `tests/services.sh` makes the files that *Istle Services* shows, runs its tests, `istle check`, `istle lint` and `istle format --check` on them, and starts the service twice, to see that what it saved stays.
- **Installing:** `tests/installing.sh` tests `istle --version`, `istle doctor` with a `git` that is new, old or missing, and `make install` and `make uninstall` in a directory of its own (ADR-093), only on the machine.
- **Profiles:** `tests/profile.sh` runs `istle profile` (ADR-086) on the programs of `tests/profile/`, only on the machine, as the tree walker takes no samples. Times vary, so it looks at the calls that the samples have, at what it says of the memory (ADR-088), at how the profile ends, with signals too, and at which function of three benchmarks takes the most time. `tests/profile-reader.ist` reads the files in the format of pprof. It needs `perl`, to give back a signal that shells ignore in the background.
- **Debugger:** `tests/debug.sh` runs `istle debug` (ADR-089) with the sessions of `tests/debug/`, only on the machine, as the tree walker never stops. Each file of commands has the whole output next to it, which `UPDATE=yes sh tests/debug.sh build/istle build/debug-try` writes again. It also interrupts programs, and compares what others write with and without the debugger. `perl` gives back the signal here too. The fuzzer runs each program in the debugger as well. `connection.ist` is the other side of `--connect` (ADR-091), and shows each command with its answer.
- **Debug adapter:** `tools/debug-adapter/debug-adapter-test.ist` starts the adapter and speaks the protocol with it, as an editor does. `tests/projects.sh` says in `ISTLE` and `ISTLE_DEBUG_ADAPTER` what to start, and runs it only on the machine. By hand: `ISTLE=$PWD/build/istle ./build/istle test tools/debug-adapter`.
- **Examples in documents:** `tests/docs.sh` takes from `README.md`, *Istle Reference*, *Istle Tutorial* and *Istle Language Server*, or from the documents that it is given, each block marked `lisp` that a block marked `output` follows, runs it alone in an empty directory, and compares the output in the same way. A block marked `lisp test` runs with `istle test`. `istle check` must find no problem in an example that runs without a fault. `tests/reference_test.c` checks that *Istle Reference* names every global of the core and of the standard library.
- **Failures of I/O:** the tests provoke them with the operating system itself, such as a broken or full pipe, a limit on the size of files and a limit on descriptors. Nothing simulates system calls, so a failure that cannot be provoked has no test, like that of `getentropy`.
- **Event loop:** `tests/fiber_test.c` runs fibers over pipes and sockets, with the real event loop, and also over simulated ones, which have a simulated clock.
- **Clock:** `tests/clock_test.c` sleeps for real, and so does its `clock/every`. Its upper limits are generous, because CI machines can be slow.
- **Randomness:** `tests/randomness_test.c` checks limits and rough frequencies of real random values, with margins so wide that chance alone practically never breaks them.
- **Hash:** `tests/table_test.c` compares SipHash-1-3 with values from CPython, which uses the same function.
- **Checksum:** `tests/binary_test.c` compares CRC-32C with the values that RFC 3720 publishes, and each entry of its table with the definition, one bit at a time.
- **Cryptography:** `tests/cryptography_test.c` compares each algorithm with the examples that its standard publishes: FIPS 180-4, RFC 4231, RFC 5869, RFC 7914 and the specification of GCM. A hash of a password written by passlib, another library, is read too. `tests/binary_test.c` does the same for hexadecimal and base64, with RFC 4648. No test provokes a failure of OpenSSL.
- **Order of tables:** C tests create contexts with the fixed seed, but the language tests run with a random one, so their output must not depend on the order of the pairs of a table.
- **Files:** `tests/files_test.c` works in a temporary directory of its own, which it removes. No test cuts the power: they check that the system is asked to reach the disk, and what happens when it refuses, as it does for a device. `tests/deletion_test.c` changes a tree between any two steps of its deletion, and `make stress` does it from another process. The fuzzer deletes trees only by paths that it knows, never by one that a function gave.
- **Loading OpenSSL:** `tests/openssl_test.c` runs each of its tests in a process of its own, since a process loads OpenSSL only once: the first use from several fibers and threads, and libraries that are missing, too old, too new or incomplete, which `make test` builds from `tests/openssl_library.c`.
- **TLS:** `tests/tls_test.c` and the language tests talk TLS only inside the machine, with the certificates of `tests/tls/`.
- **WebSockets:** `tests/lang/websockets.ist` writes frames by hand, and has the key and the answer that RFC 6455 gives as an example. The [Autobahn Testsuite](https://github.com/crossbario/autobahn-testsuite) checks the library from outside, by hand and not in CI: its container, `crossbario/autobahn-testsuite`, runs in Podman as a client of an echo server in Istle, and as a server that a client in Istle asks for each case. Run it again after a change to `libraries/websockets/connection.c`, without the cases 12 and 13, which are about compression.
- **Networking:** `tests/networking_test.c` only connects inside the machine, partly to sockets that the test itself handles. It looks up `localhost` and a name under `.invalid`, which never exists, though some systems need a network to say so. Connecting past the limit of time is only tested on Linux, because macOS refuses the connections that a full queue leaves waiting on Linux. No test provokes `:unreachable` over TCP, which depends on the machine.
- **Datagrams and Unix sockets:** `tests/datagrams_test.c` and `tests/paths_test.c` also stay inside the machine, with ports that the system chooses and a temporary directory. Waiting for a listener without room is only tested on Linux, for the same reason as above, as are clients with a name that is no text or has no file.
- **REPL in a terminal:** `tests/repl_test.c` types into a pseudo-terminal, with the `repl` library alone and, for the path of the history, with the `istle` executable next to it. Its histories are in a temporary directory, which it removes.
- **Terminal:** `tests/terminal_test.c` runs `istle` in a pseudo-terminal, under a small shell of its own, since macOS takes the terminal away when the process that leads its session ends and nothing could look at its mode then. `tests/terminal_emulator.h` is a terminal in memory that understands only what the library writes, and the fuzzer uses it too. The sequences of keys come from the terminfo of macOS and of Linux, for xterm, the console of Linux, rxvt, screen and tmux. No test runs in the terminal of a person.
- **Widths of characters:** the tables of `libraries/terminal/width.c` come from Unicode 17.0, as Python 3.15 has it in `unicodedata`. No columns are for the categories Mn, Me and Cf, but for U+00AD, and for U+1160 to U+11FF and U+D7B0 to U+D7FF; two are for the East Asian widths W and F. Ranges start at U+00A0 and join over characters that are not assigned.

## Editors

`editors/` holds the colors and the indentation of Istle for each editor. Nothing in `make`, `make test` or CI needs the tools below.

- **Names:** `tests/editors_test.c`, in `make test`, checks that each grammar lists every special form and every macro of the prelude. A new one goes into the four grammars.
- **Colors and indentation:** `make editors-test` compares the colors of `editors/test/sample.ist` in each grammar with `sample.expected`, and the indentation of Vim, Neovim and Emacs with the layout of every `.ist` file, but for the two that `make format` leaves out. It also reads those files with the Tree-sitter grammar, and checks that its parser is up to date. It takes about 20 seconds. Run it before the pull request of a change to `editors/` or to the syntax of the language.
- **Debugging:** `make editors-test` also debugs a program in VS Code 1.151.1, with its extension, in the debug console and in a terminal: `editors/test/vscode-debugger.js` stops at a line, reads a name and goes on. `@vscode/test-electron` downloads that version from Microsoft on the first run, about 1 GB on the disk, to `build/editors-test-vscode/`. A window opens during the test, with settings and extensions of its own.
- **Tools of the tests:** `tree-sitter` 0.27.3, Vim 9.1, Neovim 0.13, Emacs 31.1, and Node 26 with npm. `brew install tree-sitter-cli neovim emacs` gives those that macOS lacks. The indentation in Helix, 25.07, and the extension in VS Code were tried by hand.
- **Tree-sitter:** `tree-sitter generate`, in `editors/tree-sitter/`, makes `src/` from `grammar.js`. `src/` is committed, so that Helix only needs a C compiler.
- **Packages of npm:** `editors/vscode/package.json` has exact versions, and `package-lock.json` those of what they need. The extension uses `vscode-languageclient` 12.0.0 (MIT), the client that Microsoft maintains; the rest is for development: `@vscode/vsce` 4.1.1 makes the `.vsix`, `@vscode/test-electron` 4.0.0 (MIT) runs VS Code in the tests, and `vscode-textmate` 9.4.1 with `vscode-oniguruma` 2.0.1, which VS Code itself uses, run the grammar in the tests.

A client of the protocol written by hand was left out, as it would repeat what `vscode-languageclient` does.

## Fuzzing

`tests/fuzz_test.c` runs code that nobody wrote, with the sanitizers: the programs of `tests/lang/` with random changes, random calls that share their values, random values that are written and read back, random documents read as JSON, random bytes read with random binary formats, random patterns looked for in random texts, random bytes encrypted and written as text, random bytes received by a TLS server, random statements to a database from fibers that are cancelled, and random bytes as the keys of a terminal and random screens on one. Besides crashes and leaks, it checks that:

- a changed program does the same on the machine and on the tree walker: it writes the same, and gives the same value or the same fault, from the same random numbers. Their clock is simulated, since with the real one the order of their fibers could depend on how busy the machine is. Programs that reach the limit of nesting are left out, as the two count it differently (ADR-033)
- it does the same too whether the libraries define their names from the start, as on the tree walker, or at their first use, as on the machine (ADR-062)
- the layout of a changed program reads as the program does, or fails to as it does, and does not change when laid out again (ADR-053)
- checking, linting and naming a changed program never fault, and leave the context working (ADR-047, ADR-049, ADR-054)
- a changed program takes the same steps on both, and with a small limit of steps it stops at the same place. With one of memory, which each evaluator takes in its own way, it only has to stop and leave the context working (ADR-055)
- a changed program that runs isolated gives a value or an error, never a fault, and always ends (ADR-056)
- a value never changes, whatever is made from it
- a value read back is equal to the one written, with the same hash
- a context goes on working after any fault
- the memory that a context counts is zero once it is destroyed, or the sanitized build aborts (ADR-055)
- a document read as JSON gives a value or an error, never a fault, and a value written as JSON reads back as itself
- random bytes read with a valid binary format give a value or an error, never a fault, and a value written back gives the same bytes
- a random text pattern finds the same matches as a second engine, which tries each choice and goes back, and that `make test` alone has (ADR-059)
- random bytes encrypted, or written in hexadecimal or base64, are given back, a changed message is not, and reading them as any of these or as the hash of a password gives a value or an error, never a fault
- random bytes received by a TLS server give an error, never a fault

Each case runs in a process of its own and depends only on its seed and on the files in `tests/lang/`. A failure shows the seed and the command that repeats it. `make test` runs 400 cases, always the same ones, and `make fuzz` runs for a minute; `make fuzz FUZZ_SECONDS=600 FUZZ_SEED=1000000` goes further. A changed program may repeat forever, so it stops after two seconds without failing. The other cases always end, and fail if they take more than thirty seconds.

It was preferred over libFuzzer, which Apple clang does not ship.

## Stress tests

`make stress` runs `tests/stress.c`, with the sanitizers: thousands of fibers with timers and pipes, hundreds that send and receive with limits so short that many give up, copies of many megabytes, a server with a hundred clients at once, contexts created and destroyed with fibers in the middle of a wait, a text of many lines split and read as numbers, another searched and replaced with patterns, a JSON document of several megabytes written and read back, hundreds of thousands of binary records with checksums, hundreds of TLS connections at once, a log that hundreds of fibers write to and wait for on the disk, and large tables and vectors compared with simple arrays. It checks results and never times, which it only shows.

## Coverage

`make coverage` runs the tests without the sanitizers, in `build/coverage/`, and shows how much of the core, the libraries and `cli/` they reach, with a report line by line. It needs clang and its `llvm-profdata` and `llvm-cov`. No minimum is required: part of the code that is never reached handles failures that no test can provoke.

## Stack limits

The machine keeps its stack on the heap (ADR-016, ADR-033), where up to 100,000 calls nest in each fiber unless the owner of the context sets another limit (ADR-055); the tree walker counts expressions toward the same limit. The C stack limits the rest: code nests up to 1,000 levels in the reader, and macro expansions, templates and evaluations started from C up to 5,000 together. All three limits are in `core/internal.h`.

On macOS, macros that expand each other up to the limit take up to 1.8 MiB of C stack in the `make` build and 4.2 MiB in the sanitized one, out of the 8 MiB a main thread usually has. An owner that evaluates on a smaller thread stack can overflow it. A macro that calls `isolation/evaluate` can add the expansions of another context to its own (ADR-056): both up to the limit fit in the `make` build, but not in the sanitized one.

## Formatting

C has the LLVM style with 4-space indentation and 100 columns. `make format-check` requires major version 22, because output differs between versions. It uses `clang-format` from the `PATH`, then Homebrew's `llvm@22`.

Code in Istle has the layout of `istle format` (ADR-053). `make format` and `make format-check` build `istle` and run it on every `.ist` file but `fault-syntax.ist` and `fault-read-depth.ist` in `tests/lang/`, which test what cannot be read.

Claude Code runs `.claude/hooks/after-edit.sh` after each edit that it makes with its Edit and Write tools, as `.claude/settings.json` says. The hook lays out the file, C or Istle, and runs `istle check` and `istle lint` on code in Istle outside `tests/lang/` and `editors/test/`, where much is wrong on purpose; Claude sees what they find. It needs `jq`, and uses the `build/istle` of the checkout that holds the file: without a build it does nothing, and an old one may not know new names, until `make` runs. It misses edits made from a shell, so `make format-check` still decides.

## Static analysis

`make tidy` runs clang-tidy over `core/`, `libraries/` and `cli/`, one file at a time, so `make -j` runs them at once. It requires major version 22, from the `PATH` or else Homebrew's `llvm@22`, which ships it. `.clang-tidy` turns on `clang-analyzer-*`, `bugprone-*`, `performance-*` and `portability-*`, and every warning is an error. Linenoise and the headers of OpenSSL and of the system are left out.

These checks are off, because they only flag what is usual in C:

- `bugprone-easily-swappable-parameters`: functions that take two values of the same type.
- `bugprone-multi-level-implicit-pointer-conversion`: `void *` from the allocator turned into a pointer to pointers, as `istle_value *` is.
- `clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling`: `memcpy`, `memset` and `snprintf`, which C11 has no other way to call.
- `bugprone-reserved-identifier` accepts the macros that ask the system for its functions, such as `_DEFAULT_SOURCE`.

The analyzer cannot see what a function of another file gives, so it may believe that `core_fault` or `istle_fault` succeeded. Variables that a function fills only when it succeeds start with a value, helpers of libraries give `ISTLE_FAULT` themselves, and the few places left have a `NOLINTNEXTLINE` that says why.

## Benchmarks

`make bench` builds `istle` as `make` does, and runs each program of `tests/bench/` five times with `tests/bench/runner.c`, which shows the median and the fastest time, and the largest peak of memory of the runs. `BENCH_RUNS` changes the count. The output of the programs goes to `/dev/null`, and a run that fails stops the benchmarks. CI does not run them, because times on its machines vary too much. The same programs in Lua and in Janet, in `tests/bench/lua/` and `tests/bench/janet/`, run after them when `lua` and `janet` are on the `PATH`, or where `LUA` and `JANET` point; they are not dependencies, and the comparison used Lua 5.5.1 and Janet 1.43.1 from Homebrew. *Istle Benchmarks* records the results.

## Built programs

`make release` runs `ci/release.sh`, which makes `build/release/istle-<version>-<system>-<architecture>.tar.gz`, with a `.sha256` beside it, from the commit at `HEAD` (ADR-093). The version is that of the file `VERSION`, and the files are those of `make install`. It also leaves `build/release/install.sh`, the installer of that version (ADR-094), made from `ci/release/install.sh`.

- **Linux:** built with Podman in the container of `ci/release/Dockerfile`, Ubuntu 22.04, since a program needs the glibc of the system that built it, or a later one. It links the static SQLite, zlib and zstd of that system. `RELEASE_SYSTEM=linux` makes it on a Mac too, for the architecture of the Mac.
- **macOS:** built on the machine itself, with Homebrew's `openssl@3` and `zstd`. The program needs the macOS that built it, or a later one, so the ones to publish come from macOS 15. `RELEASE_OPENSSL=openssl` builds with another formula, only to try the command.
- **Tests:** `ci/release/test.sh` runs the programs of `README.md`, a server among them, SQLite, zlib and zstd, checks the tools for editors, runs the service of *Istle Services* with `tests/services.sh`, and compares what `istle doctor` says with what a program finds. Where that is OpenSSL, it runs the tests of TLS and cryptography too. For Linux it runs in clean containers of AlmaLinux 9, which has glibc 2.34, Ubuntu 22.04, Debian 12, which has no OpenSSL there, and Fedora 45, which has only OpenSSL 4. For macOS it runs under `sandbox-exec`, without access to what Homebrew installs, and again with it, where OpenSSL has to be found. The server uses the port 8080.
- **Tests of the installer:** `ci/release/test-installer.sh` runs it on the same clean systems, in containers of their own, since it may have to install `curl` there. `ISTLE_RELEASES` points it at a directory with the files of the release. It installs, updates, removes, and refuses a wrong digest, an `istle` of others and the systems that no built program serves, which commands in the `PATH` pretend to be. Alpine is a real one.
- **Publishing (ADR-094):** a tag such as `v0.1.0`, on the commit of `main` that has that version, makes `.github/workflows/release.yml` run all of this for the four systems, and then `ci/release/draft.sh`, which checks the files and makes a draft of the release with `gh`. A person publishes it. `CHECK_ONLY=yes sh ci/release/draft.sh v0.1.0` only checks the files in `build/release/` and shows the notes.
- **Compiler flags:** `-O2`, without `-g`.

## CI

CI is a command of the project, not of a service. Four targets of the `Makefile` run it, each named after the system and the architecture it tests, on the commit at `HEAD`, copied out of the working tree so that uncommitted changes never count:

| Target | Where | Compilers | Steps |
| --- | --- | --- | --- |
| `make ci-linux-x86_64` | the container of `ci/Dockerfile`, on an x86_64 machine | gcc and clang | `make`, `make test`, `make packages-test` and `make format-check`; with clang, also `make tidy`, `make stress` and `make fuzz` |
| `make ci-linux-arm64` | the same container, on an arm64 machine, such as a Mac with Apple silicon | gcc and clang | the same |
| `make ci-macos-arm64` | macOS with Apple silicon | clang | `make`, `make test` and `make packages-test` |
| `make ci-macos-x86_64` | macOS on Intel | clang | `make`, `make test` and `make packages-test` |

- **Linux environment:** `ci/Dockerfile` holds Ubuntu 24.04 with gcc, clang, OpenSSL, SQLite, zlib, zstd, `pkg-config`, and clang-format and clang-tidy 22.1.8 from PyPI. `ci/run.sh` builds it with Podman, without root, and copies the commit into it. Podman is a tool for development, not a dependency of Istle; on macOS it needs a virtual machine, `podman machine init` and `podman machine start`. The machine itself needs no compiler and no OpenSSL for the Linux targets.
- **Changes of text:** `ci/changes.sh` compares the commit with its merge base with `origin/main`. When every changed file is plain text that no test reads (`STATUS.md`, `README.md`, `CHANGELOG.md`, `GLOSSARY.md`, `LICENSE`, and `roadmap.md`, `adrs.md`, `ideas.md`, `benchmarks.md` and `tech-stack.md` in `docs/`), no step runs. When the changes also touch *Istle Reference* or *Istle Tutorial*, whose examples run, only `make` and their examples run, on both evaluators. Any other file, `CLAUDE.md` included, runs every step. The steps not run show as "skipped (text only)", with the changed files, in the log, the summary and the report to the pull request. `CI_FULL=yes` runs every step anyway.
- **Parallel:** each step runs `make` with as many jobs as the machine has processors, through `MAKEFLAGS`, and `make test` with as many runs (`TEST_JOBS`); `CI_JOBS` gives fewer. Most of the memory of `make test` goes to `tls_test`, up to 2.7 GB in a run, held by the quarantine of AddressSanitizer, so a machine with little memory needs a lower `CI_JOBS`: with 3 GB, as WSL2 had, two or three jobs fit. The compilers run one after the other, and the local runner runs one target at a time: two containers of tests at once ran out of the 8 GB of Docker on a Mac, and made cases of the fuzzer pass their limit of time.
- **arm64:** the Linux targets on arm64 turn off `detect_stack_use_after_return` of AddressSanitizer, whose fake stacks make some tests built by gcc take minutes there instead of a second. `make ci-linux-x86_64` keeps it.
- **Network:** `make packages-test` gets the packages from GitHub in each run, since each one starts from a clean copy. No other step uses the network.
- **No emulation:** a target refuses to run on another architecture, and the macOS ones on another system, so that a slow emulated run never passes for the real one.
- **Logs:** each compiler leaves `build/ci/<date>-<commit>-<system>-<architecture>-<compiler>.log`, with every line of output, and a `.summary` beside it with the result and the seconds of each step; the date is in UTC, to the minute. A step that fails skips the rest. `make ci-logs`, or `ci/logs.sh`, lists the latest runs; `ci/logs.sh <run>` shows the steps of a run and the lines that explain a failure, such as a report of a sanitizer, a difference of expected output or a seed of the fuzzer; `ci/logs.sh --compare <run> <run>` shows the steps whose results differ, such as between gcc and clang. Any part of the name picks a run.
- **Reporting:** a run on a machine of a developer reports to the host of the repository with `ci/report.sh`, unless `CI_REPORT=no`: a status named after the target on the commit that the run tested, and a comment with the summary on its open pull request. `ci/run.sh` reads `HEAD` once, when it starts, so a commit made in the checkout during a run changes neither what is tested nor where the result goes. A service of CI, which sets `CI`, reports by itself.
- **Merging:** a pull request is merged only when `make ci-linux-x86_64` or `make ci-linux-arm64` passed on its last commit, in a service or on a machine of a developer. Development happens on macOS with Apple silicon, where `make test` also runs before each pull request.

Apple clang's AddressSanitizer does not detect leaks, so only the Linux targets find them.

### The local runner

`ci/runner.sh`, or `make ci-runner`, runs the macOS targets above by itself on the Macs of developers, without a service of CI. It runs only on macOS, since GitHub Actions runs CI on Linux. It asks GitHub, every 60 seconds, for the commits to test: the head of `main` and the head of each open pull request whose branch is in the repository itself; it never runs a branch of a fork, whose code would run on the machine. A commit is tested when it has no status for a target of the machine yet:

| Machine | Targets |
| --- | --- |
| macOS with Apple silicon | `ci-macos-arm64` |
| macOS on Intel | `ci-macos-x86_64` |

- **Runs:** one at a time on each machine. A run sets the status of its target on the commit to `pending`, then runs `make <target>` of that commit, which reports as any run does. A run that stops before it reports turns the status to `error` once it has stayed `pending` for 30 seconds, since GitHub can still give the previous status right after a new one. A `pending` older than three hours counts as none, so that the commit runs again. A Linux target waits while Podman is not installed or not running. The Linux targets run only by hand, or with `CI_RUNNER_TARGETS`.
- **Token:** the runner and `ci/report.sh` call the REST API of GitHub with `curl` and `jq`, in `ci/github.sh`, with a token of the machine in `~/.config/istle-runner/token`, or where `CI_TOKEN_FILE` points, that only its user can read. Each machine has a token of its own, fine-grained, for this repository alone, with two permissions: commit statuses and pull requests, read and write. A token that ends, or is missing, stops the reports and the runner, which says so in its log, until a new one is in the file. The token goes to `curl` through its standard input, never on its command line.
- **Clone:** the runner tests in a clone of its own, in `~/.local/share/istle-runner/`, never in the working tree; `istle/` follows `main` and holds the runner, `work/` holds the commit under test and its logs in `work/build/ci/`. When `main` moves, the runner of the clone moves with it.
- **Commands:** `ci/runner.sh` runs passes until stopped; `once` runs one pass; `list` shows what a pass would run, without running it; `install` starts it as a service of the user, and `uninstall` stops and removes it. `CI_RUNNER_TARGETS`, `CI_RUNNER_INTERVAL`, `CI_RUNNER_TIMEOUT` (seconds of a `pending`), `CI_RUNNER_HOME` and `CI_TOKEN_FILE` change the defaults. `install` waits for the runner that runs, if any, to stop before it starts the new one, and the runner stops at once when asked to, even while it waits between passes.
- **Service:** `ci/runner.sh install` writes `~/Library/LaunchAgents/local.istle.runner.plist` from `ci/runner/` and loads it with `launchctl`. It runs while the user is logged in, with the `PATH` of the shell that installed it, and logs to `~/.local/share/istle-runner/runner.log`. Its `ProcessType` is `Standard`: as `Background`, macOS ran it on the cores for efficiency, and `make test` of `ci-macos-arm64` took three times as long.
- **Watching:** `tail -f ~/.local/share/istle-runner/runner.log` follows the runner; `grep ci-runner` keeps only the lines of the runner itself, which say when each run starts and ends and why a target was skipped. `launchctl print gui/$(id -u)/local.istle.runner` shows whether the service is running. `ci/logs.sh`, run in `~/.local/share/istle-runner/work/`, reads the logs of its runs, and `gh pr checks <number> --watch` follows the statuses of a pull request from any machine, `pending` included.

### The host: GitHub

`.github/workflows/release.yml` runs `make release` for the four systems, on `ubuntu-latest`, `ubuntu-24.04-arm`, `macos-15` and `macos-15-intel`, by hand, on pull requests that change `VERSION`, `ci/release.sh` or `ci/release/`, and for the tag of a version. It keeps the programs as artifacts of the run, and for a tag also makes a draft of the release, the only job that can write to the repository. It publishes nothing.

GitHub hosts the repository and reviews, and `ci/report.sh` reports to it through `ci/github.sh`. Its Actions run CI in `.github/workflows/ci.yml`, which only calls the targets above and keeps `build/ci/` as an artifact: `make ci-linux-x86_64` on `ubuntu-latest`, on each pull request and each push to `main`, and by hand with `gh workflow run CI --ref <branch>`. The repository is public, so its standard runners cost nothing. No job runs macOS there: its runners took long to start, ran `macos-latest` on Apple silicon until GitHub found none four times in a row in December 2026, and then `macos-15-intel`; the local runner of the Mac runs `ci-macos-arm64` instead.

Another host needs only its own version of the workflow and of `ci/github.sh`.
