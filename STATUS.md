# Status

**Current phase:** none in progress. P41 Grouping and totals is done.

**Next step:** choose the next phase with the user, from *Istle Ideas*, and draft it in *Istle Roadmap*. No phase is drafted yet. A language server was the third option when P40 was chosen.

**Pending decisions:** none

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main` again, at no cost since the repository became public on December 18, 2026; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
