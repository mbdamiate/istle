# Status

**Current phase:** none in progress. P53 Cryptography, P54 More from HTTP, P55 Text patterns, P56 SQLite, P57 Command line, P58 Faster start, P59 More from tests, P60 Compression, P61 WebSockets, P62 Instructions that do more, P63 References and rename, P64 Terminal, P65 Static site generator, P66 JSON performance, P67 Property tests, P68 More networking, P69 Web framework, P70 Names of plugins, P72 Patterns by type in match, P73 HTTP uploads and connections, P75 Cheaper calls, P76 OpenSSL when it is used, P77 File trees and links, P78 Standard library, P79 Direct calls to the standard library, P80 Faults that end one fiber, P81 Servers that survive faults, P82 Profiler, P83 Statistics of memory, P84 Debugger and P86 Projects and names of packages are done.

**Next step:** start P87 Fetching packages or P85 Debugger in editors, in the package *Istle for services* (P78 to P94 in the Roadmap). Both have their dependencies done. P85 is an adapter in Istle for the Debug Adapter Protocol: ADR-089 left the stops, calls, names and fibers as data in `include/istle.h`, and programs in Istle do not reach them yet. P87 needs an ADR on versions and the lock file: ADR-090 left a table for each package in `project.ist`, one directory for each name in a program, and whether a package may use files outside its directory still open. P94 takes the packages of `packages/` to repositories of their own (ADR-087), and can start as soon as P87 ends. P74 Colors by meaning is postponed. P71 and P74, and ADR-074 and ADR-077, stay unused.

**Pending decisions:** those of the phase that starts, taken to the user. Each later phase of the package takes its own decisions there too, in the ADR that the Roadmap names.

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
