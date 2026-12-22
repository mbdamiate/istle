# Status

**Current phase:** P46 A better REPL, on the branch `p46-better-repl` (ADR-051).

**Next step:** `istle_global_names` in the core, then `describe`, Tab and the history in the `repl` plugin and the executable, then the documents.

**Pending decisions:** none

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
