# Status

**Current phase:** none in progress. P27 Execution is done, and P28 Memory is next, as drafted in *Istle Roadmap*.

**Next step:** start P28 on the branch `p28-memory`: ask the user about its decisions, then record them in an ADR and in the Roadmap. *Istle Benchmarks* says where the time goes after P27, and the Roadmap draft gives the scope.

**Pending decisions:**

- P28: the intermediate representation (its shape, and which optimizations come in this phase), the pools (which objects, and how they are kept by the context, since freeing an object does not reach the context today), and its done criterion. A prototype that reused frames made `calls.ist` 2.4 times and `loop.ist` 2.5 times as fast as after P26.
- Making the repository public, now that *Istle Tutorial* and *Istle Reference* exist. The user changes the visibility.
- *Open items* in *Istle Tech Stack*: Windows, which needs OpenSSL (ADR-029) and a plugin of processes of its own (ADR-030). It has no phase yet.

**Blockers:** none
