# Status

**Current phase:** none in progress. P53 Cryptography, P54 More from HTTP, P55 Text patterns, P56 SQLite, P57 Command line, P58 Faster start, P59 More from tests, P60 Compression, P61 WebSockets, P62 Instructions that do more, P63 References and rename, P64 Terminal, P65 Static site generator, P66 JSON performance, P67 Property tests, P68 More networking, P69 Web framework, P70 Names of plugins, P72 Patterns by type in match, P73 HTTP uploads and connections, P75 Cheaper calls, P76 OpenSSL when it is used, P77 File trees and links, P78 Standard library, P79 Direct calls to the standard library, P80 Faults that end one fiber, P81 Servers that survive faults, P82 Profiler, P83 Statistics of memory, P84 Debugger, P85 Debugger in editors, P86 Projects and names of packages, P87 Fetching packages and P94 Packages in their own repositories are done.

**Next step:** start P88 Versions and installing, in the package *Istle for services* (P78 to P94 in the Roadmap). Its dependencies are done, and it needs an ADR on compatibility. The event store, the web framework and the static site generator are now in repositories of their own, `istle-event-store`, `istle-web-framework` and `istle-static-site-generator`, all at `v0.1.0`; `make packages-test` tests them at the versions of `tests/packages/`. They have no CI of their own, as they need an `istle` to install, which P88 gives: decide it there. Nothing says which version of Istle a package needs either. P74 Colors by meaning is postponed. P71 and P74, and ADR-074 and ADR-077, stay unused.

**Pending decisions:** those of the phase that starts, taken to the user. Each later phase of the package takes its own decisions there too, in the ADR that the Roadmap names.

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
