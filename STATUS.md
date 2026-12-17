# Status

**Current phase:** none in progress. P28 Memory is done and merged.

**Next step:** start P29 Plugin gaps, drafted in *Istle Roadmap*: ask the user about its decisions, and record them in an ADR and in the Roadmap.

**Pending decisions:**

- Making the repository public, now that *Istle Tutorial* and *Istle Reference* exist. The user changes the visibility.
- *Open items* in *Istle Tech Stack*: Windows, which needs OpenSSL (ADR-029) and a plugin of processes of its own (ADR-030). It has no phase yet.

**GitHub Actions:** off since December 17, 2026, when GitHub refused to start jobs over the billing of the account. CI runs as `make ci-linux-arm64` on the user's Mac or `make ci-linux-x86_64` on their x86_64 machine, which report to each pull request. Once the user settles the billing, turn the workflow back on with `gh workflow enable CI`, and remove this note.

**Blockers:** none
