# Status

**Current phase:** P30 Durable files, on the branch `p30-durable-files`. Its decisions are approved (ADR-037).

**Next step:** implement the scope of P30 in *Istle Roadmap*, then open its pull request.

**Pending decisions:**

- *Open items* in *Istle Tech Stack*: Windows, which needs OpenSSL (ADR-029) and a plugin of processes of its own (ADR-030). It has no phase yet.

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main` again, at no cost since the repository became public on December 18, 2026; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
