# Status

**Current phase:** P69 Web framework, P75 Cheaper calls and P77 File trees and links are in progress at the same time, each on its own branch: `p69-web-framework`, `p75-cheaper-calls` and `p77-file-trees`. P53 Cryptography, P54 More from HTTP, P55 Text patterns, P56 SQLite, P57 Command line, P58 Faster start, P59 More from tests, P60 Compression, P61 WebSockets, P62 Instructions that do more, P63 References and rename, P64 Terminal, P65 Static site generator, P66 JSON performance, P67 Property tests, P68 More networking, P70 Names of plugins, P72 Patterns by type in match, P73 HTTP uploads and connections and P76 OpenSSL when it is used are done.

**Next step:** finish these three phases, which merge in the order that they are ready. P74 Colors by meaning is postponed. P71 and P74, and ADR-074 and ADR-077, stay unused.

**Pending decisions:** none

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
