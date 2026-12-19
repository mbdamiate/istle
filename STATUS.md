# Status

**Current phase:** none in progress. P30 Durable files is done, in the pull request of the branch `p30-durable-files`.

**Next step:** choose the next phase with the user, from *Istle Ideas* or Windows, and draft it in *Istle Roadmap*. No phase is drafted yet. When P30 was chosen, checksums (*Identifiers and fast hashes*) and *Binary formats* were suggested as the phase after it, since the event store needs both.

**Pending decisions:**

- *Open items* in *Istle Tech Stack*: Windows, which needs OpenSSL (ADR-029) and a plugin of processes of its own (ADR-030). It has no phase yet.

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main` again, at no cost since the repository became public on December 18, 2026; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
