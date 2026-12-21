# Status

**Current phase:** none in progress. P37 Event store in segments is done.

**Next step:** choose the next phase with the user, from *Istle Ideas*, and draft it in *Istle Roadmap*. No phase is drafted yet. *Destructuring* was the runner-up when P37 was chosen: the event store and the `http` plugin have more than a hundred lines that take a table apart with `get`. Segments also open the way to deleting old events, in *More from the event store*.

**Pending decisions:** none

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main` again, at no cost since the repository became public on December 18, 2026; no job runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). The runner of the Linux server is uninstalled, and `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
