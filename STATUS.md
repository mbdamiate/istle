# Status

**Current phase:** none in progress. P49 Linter is done.

**Next step:** P50 Syntax highlighting, drafted in *Istle Roadmap*. Limits of resources and the sandbox (*Istle Ideas*) come after it.

**Pending decisions:** none

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
