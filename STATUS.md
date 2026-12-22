# Status

**Current phase:** none in progress. P55 Text patterns is done.

**Next step:** merge P53 Cryptography and P54 More from HTTP, which are in progress in branches of their own, then draft the next phase with the user, chosen from *Istle Ideas*.

**Pending decisions:** none

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
