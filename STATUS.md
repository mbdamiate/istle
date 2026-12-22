# Status

**Current phase:** P55 and P57, about text patterns and the command line, each in its own session and with a pull request of its own. P53 Cryptography, P54 More from HTTP and P56 SQLite are done.

**Next step:** draft the next phase with the user, chosen from *Istle Ideas*.

**Pending decisions:** none

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
