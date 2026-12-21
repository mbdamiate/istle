# Status

**Current phase:** P44 Names in the editor, on the branch `p44-names-in-the-editor` (ADR-049).

**Next step:** report definitions and uses from the check in `core/`, then `names-in-source` in the executable, then definition, completion and hover in the language server.

**Pending decisions:** none

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
