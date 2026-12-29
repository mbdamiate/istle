# Istle

Istle is a Lisp written from scratch in C, for network services and command-line tools. Its standard library has files, the clock, randomness, networking, TLS, HTTP, WebSockets, cryptography, databases and an event loop, each in a library of its own, and every program has all of them.

The name comes from istle, a plant fibre, a nod to the language's cooperative fibers. Source files use the `.ist` extension.

> **Status:** early. While the first number of its version is 0, a new second one, as in `0.2.0`, can break programs.

## Install

On Linux and macOS:

```sh
curl -fsSL https://github.com/mbdamiate/istle/releases/latest/download/install.sh | sh
```

This gets the built program of the newest version for this machine, checks its SHA-256 and installs it in `~/.local`, without `sudo`: `istle` in `bin/`, the tools for editors in `share/istle/tools/` and the licenses in `share/doc/istle/`. It says what to do when `~/.local/bin` is not in the `PATH`, which counts from the next terminal that you open, and what is missing in the system. Run again, it updates Istle. Options come after `sh -s --`:

```sh
curl -fsSL https://github.com/mbdamiate/istle/releases/latest/download/install.sh | sh -s -- --uninstall
```

| Option | What it does |
| --- | --- |
| `--prefix directory` | Installs in another place than `~/.local`, or removes from it |
| `--version number` | Installs this version, such as `0.1.0` |
| `--uninstall` | Removes what the installer put there, and nothing else |

The built programs need:

| System | What it needs |
| --- | --- |
| Linux, on x86_64 or arm64 | glibc 2.34 or later, as in Ubuntu 22.04, Debian 12 and Red Hat Enterprise Linux 9, and OpenSSL 3 (`apt install openssl` or `dnf install openssl-libs`). Alpine does not serve. A system that has only OpenSSL 4, such as Fedora 45, needs a build from the source to use it |
| macOS 15 or later, on Apple silicon or Intel | OpenSSL 3 (`brew install openssl@3`) |

`istle doctor` says whether the system has what Istle uses as it runs: OpenSSL, for TLS, cryptography, WebSockets and `istle packages`, and `git`, for `istle packages`. Everything else works without them. `istle --version` shows the version, and [CHANGELOG.md](CHANGELOG.md) what each one changes.

### By hand

The [releases](https://github.com/mbdamiate/istle/releases) have a file for each system, `linux` or `macos`, and architecture, `x86_64` or `arm64`, with its SHA-256 in another one. For version 0.1.0 on Linux and x86_64:

```sh
name=istle-0.1.0-linux-x86_64
curl -fLO https://github.com/mbdamiate/istle/releases/download/v0.1.0/$name.tar.gz
curl -fLO https://github.com/mbdamiate/istle/releases/download/v0.1.0/$name.sha256
shasum -a 256 -c $name.sha256
tar -xzf $name.tar.gz
./$name/bin/istle --version
```

Where there is no `shasum`, `sha256sum -c` does the same. The directory runs from any place: leave it where it is, with its `bin/` in the `PATH`, or copy what is in it to another one, such as `/usr/local`.

### From the source

With what Build asks for:

```sh
make
sudo make install
```

This puts the same files in `/usr/local`. `PREFIX=/another/directory` chooses another place, for `make uninstall` too, which removes them.

## Build

You need a C11 compiler, GNU Make, OpenSSL 3.0 or later (`apt install libssl-dev` or `brew install openssl`), SQLite 3.37 or later (`apt install libsqlite3-dev`; macOS has it), zlib 1.2.11 or later (`apt install zlib1g-dev`; macOS has it), zstd 1.4.0 or later (`apt install libzstd-dev zstd` or `brew install zstd`) and, for the format check, clang-format 22.

| Command | What it does |
| --- | --- |
| `make` | Builds the core library, the standard library and the `istle` executable. |
| `make test` | Builds with AddressSanitizer and UndefinedBehaviorSanitizer and runs all tests. |
| `make stress` | Runs large loads, with the same sanitizers. |
| `make fuzz` | Runs random code for a minute, with the same sanitizers. |
| `make editors-test` | Tests the colors in `editors/`. Needs the editors, as *Istle Tech Stack* says. |
| `make coverage` | Shows how much of the code the tests reach. Needs clang. |
| `make format-check` | Checks formatting, with clang-format and `istle format`. |
| `make format` | Applies the formatting. |
| `make install`, `make uninstall` | Installs what was built, or removes it. |
| `make release` | Makes and tests a built program for this machine, in `build/release/`, or for Linux with `RELEASE_SYSTEM=linux`. |

If clang-format is not found, pass it explicitly: `make format-check CLANG_FORMAT=/path/to/clang-format`. `make` finds OpenSSL with `pkg-config` or Homebrew; elsewhere, give both `OPENSSL_CFLAGS` and `OPENSSL_LIBS`.

## Run

*Istle Tutorial* teaches the language, *Istle Services* shows how to write a network service and keep it running, and *Istle Reference* describes every name; all are listed under Documents below. In a copy of the repository that was only built, `istle` is `./build/istle`.

```lisp
; hello.ist
(use standard-streams print)

(define greet (function (name) (print "hello," name)))
(greet "world")
```

```output
hello, world
```

```sh
istle hello.ist
```

Macros and functions such as `or`, `when` and `map` come from the prelude, and `sequences/sort`, `sequences/range` and others on sequences from the `sequences` library. The names of a library start with its name, and `use` declares the libraries of a file, as `(use standard-streams print)` above, which also brings in `print` without its prefix. Both are written in Istle. Turning text into numbers, taking parts of it, searching in it, changing its case and replacing in it come from the `text` library, finding and replacing what a pattern describes from the `text-patterns` library, dates at UTC or at a fixed offset, as tables and as ISO 8601 text, from the `dates` library, also written in Istle, the options and arguments of a program and its help from the `command-line` library, written in Istle too, reading and writing JSON from the `json` library, binary data, checksums, hexadecimal and base64 from the `binary` library, digests, encryption and hashes of passwords from the `cryptography` library, HTTP servers and clients from the `http` library, also written in Istle, conversations over WebSocket from the `websockets` library, TLS, for `https://` too, from the `tls` library, databases of SQLite from the `sqlite` library, reading and writing gzip and zstd from the `compression` library, what a program keeps in memory from the `memory` library, and keys, colors and the whole screen of a terminal from the `terminal` library.

Fibers wait without holding back the others:

```lisp
; timers.ist
(use clock)
(use standard-streams print)

(define remind (function (milliseconds text) (do (clock/sleep milliseconds) (print text))))
(start remind 2000 "two seconds")
(start remind 1000 "one second")
```

Connections are streams too. This server answers each client once, and `nc 127.0.0.1 8080` talks to it:

```lisp
; server.ist
(use networking)

(define listener (try (networking/listen "127.0.0.1" 8080)))
(define serve
  (function ()
    (let (connection (try (networking/accept listener)))
      (let (outcome (write-all connection (buffer "hello from istle\n"))) nil)
      (serve))))
(serve)
```

What comes after the file goes to the program, in the vector `program-arguments`. This one shows a text file:

```lisp
; show.ist
(use files)
(use standard-streams print)

(print (string (try (read-all (try (files/open (first program-arguments)))))))
```

```sh
istle show.ist hello.ist
```

Options before the file limit what a program spends: `--memory` in bytes, `--steps` in calls and turns of loops, and `--time` in milliseconds:

```sh
istle --memory 64M --time 5000 show.ist hello.ist
```

A program can be split into files. A module exports some of its names and keeps the others to itself, and `use` brings in those listed, with a path relative to the file that uses it:

```lisp
; greetings.ist
(use standard-streams print)
(export greet)
(define punctuation "!")
(define greet (function (name) (print (string "hello, " name punctuation))))
```

```lisp
; main.ist
(use "greetings" greet)
(greet "world")
```

A `project.ist` names the packages that a program uses, which are other projects (*Istle Reference*). `istle packages` gets them from repositories of Git, always the same ones:

```sh
istle packages add https://github.com/mbdamiate/istle-web-framework 0.1.1
```

`istle test` runs the tests of a file, each one on its own, and shows those that fail:

```lisp test
; double-test.ist
(define double (function (x) (* 2 x)))
(test "doubles" (assert (= (double 4) 8)))
```

```output
1 test, 0 failures
```

```sh
istle test double-test.ist
```

Given a directory, it runs the files in it that end in `-test.ist`, and `--name` chooses tests by their names:

```sh
istle test --name doubles .
```

`istle check` reads, expands and compiles files without running them, and shows what would fault, such as a name written wrong inside a function that nothing has called yet:

```sh
istle check main.ist greetings.ist
```

`istle lint` warns about code that runs but does nothing, such as a name that is never used:

```sh
istle lint main.ist greetings.ist
```

`istle profile` runs a program and shows which functions and lines took its time, what they allocated and what was still in memory at the end. With `--output`, it also writes a file for viewers such as speedscope:

```sh
istle profile --output profile.pb.gz main.ist
```

`istle debug` runs a program and stops it at a line, at a fault or with Ctrl-C, to look at its calls, its names and its fibers:

```sh
istle debug main.ist
```

With no file, `istle` starts a REPL, where Tab completes names, Ctrl-C discards the current input and Ctrl-D leaves:

```text
> (define double (function (x) (* 2 x)))
<function>
> (double 1.5)
3.0
```

More examples are in `tests/lang/`.

## License

Istle is under the MIT License, in `LICENSE`.

## Third-party code

The REPL includes [linenoise](https://github.com/antirez/linenoise), under the license in `libraries/repl/linenoise/LICENSE`. The `tls`, `cryptography` and `websockets` libraries load [OpenSSL](https://openssl-library.org), under the Apache License 2.0, the `sqlite` library links [SQLite](https://sqlite.org), which is in the public domain, and the `compression` library links [zlib](https://zlib.net), under the zlib License, and [zstd](https://facebook.github.io/zstd/), under the BSD 3-Clause License. None of them is part of this repository. The built programs have zlib, zstd and SQLite inside, those for macOS only zstd, and come with their licenses.

## Documents

To learn Istle:

- [Istle Tutorial](docs/tutorial.md): learn the core of the language and how to think in functions, chapter by chapter
- [Istle Services](docs/services.md): a network service, from an empty directory to a machine that keeps it running
- [Istle Reference](docs/reference.md): every special form and built-in function
- [Istle Debug Adapter](docs/debug-adapter.md): debugging programs from an editor
- [Istle Language Server](docs/language-server.md): colors and diagnostics of `.ist` files in editors, the second from a server written in Istle
- [Glossary](GLOSSARY.md): language and runtime terms

Packages written in Istle, each in a repository of its own:

- [Istle Event Store](https://github.com/mbdamiate/istle-event-store): a database of events
- [Istle Static Site Generator](https://github.com/mbdamiate/istle-static-site-generator): a site of HTML pages from Markdown, and a reader of Markdown
- [Istle Web Framework](https://github.com/mbdamiate/istle-web-framework): routes, HTML that is safe by default, forms and cookies

To develop Istle:

- [Istle Roadmap](docs/roadmap.md): phases, dependencies and done criteria
- [Istle ADRs](docs/adrs.md): architecture decisions and open questions
- [Istle Tech Stack](docs/tech-stack.md): compilers, build, sanitizers and tests
- [Istle Benchmarks](docs/benchmarks.md): measurements of speed, and where the time goes
