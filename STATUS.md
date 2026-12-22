# Status

**Current phase:** P45 Documentation in code, on the branch `p45-documentation-in-code` (ADR-050).

**Next step:** documentation of names in `core/` and `include/istle.h`, then a text for each built-in name, then the language server and the projects.

**Pending decisions:** none

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
