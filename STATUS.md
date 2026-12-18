# Status

**Current phase:** P29 Plugin gaps, on the branch `p29-plugin-gaps`. Its decisions are approved, and ADR-035 and ADR-036 record them.

**Next step:** add the limit of `wait` and `cancel` to the core, then `close-writing`, `random-generator` and `shuffle`, with their tests, fuzzer cases and entries in *Istle Reference*.

**Pending decisions:**

- *Open items* in *Istle Tech Stack*: Windows, which needs OpenSSL (ADR-029) and a plugin of processes of its own (ADR-030). It has no phase yet.

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main` again, at no cost since the repository became public on December 18, 2026; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
