# Status

**Current phase:** none in progress. P53 Cryptography, P54 More from HTTP, P55 Text patterns, P56 SQLite, P57 Command line, P58 Faster start, P59 More from tests, P60 Compression, P61 WebSockets, P62 Instructions that do more, P63 References and rename, P64 Terminal, P65 Static site generator, P66 JSON performance, P67 Property tests, P68 More networking, P69 Web framework, P70 Names of plugins, P72 Patterns by type in match, P73 HTTP uploads and connections, P75 Cheaper calls, P76 OpenSSL when it is used, P77 File trees and links, P78 Standard library and P79 Direct calls to the standard library are done.

**Next step:** start P80 Faults that end one fiber, in the package *Istle for services* (P78 to P93 in the Roadmap). It needs an ADR that revises ADR-014 and ADR-017. P74 Colors by meaning is postponed. P71 and P74, and ADR-074 and ADR-077, stay unused.

**Pending decisions:** the ADR of P80, which the user decides: the name and the form of the boundary that turns the fault of a fiber into a value, and what whoever supervises the fiber receives. Each later phase of the package takes its own decisions to the user, in the ADR that the Roadmap names.

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
