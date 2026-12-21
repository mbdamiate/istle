# Status

**Current phase:** P41 Grouping and totals, drafted in *Istle Roadmap* and not started. P40 Deleting old events is done.

**Next step:** decide with the user the names, the exact functions and how a total goes on from one batch to the next, and then refine P41 in the Roadmap. Already agreed: it lives in the `sequences` plugin, not in the event store, which does not look into the data of events.

**Pending decisions:** those of P41, above.

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main` again, at no cost since the repository became public on December 18, 2026; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
