# Status

**Current phase:** P52, about isolated code, in its own session and on the branch `p52-isolated-code`, which has the number ADR-056. P53 Cryptography is done.

**Next step:** draft the next phase with the user, chosen from *Istle Ideas*.

**Pending decisions:** none

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
