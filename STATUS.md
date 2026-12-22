# Status

**Current phase:** none in progress. P45 Documentation in code is done.

**Next step:** choose the next phase with the user, from *Istle Ideas*, and draft it in *Istle Roadmap*. No phase is drafted yet. *A documentation generator* and *A better REPL* can now use the texts of definitions (ADR-050).

**Pending decisions:** none

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
