# Status

**Current phase:** none in progress. P44 Names in the editor is done.

**Next step:** choose the next phase with the user, from *Istle Ideas*, and draft it in *Istle Roadmap*. No phase is drafted yet. *Documentation in code* would let hover show what a name does (ADR-049).

**Pending decisions:** none

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
