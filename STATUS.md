# Status

**Current phase:** none. P24 Tooling is done, and P25 Documentation is a draft in *Istle Roadmap*.

**Next step:** grill P25 Documentation with the user, starting with its open questions in *Istle Roadmap*, then settle its scope and done criteria before it starts.

**Pending decisions:**

- The goals, scope and open questions of the draft phase P25, when it starts.
- Whether to install Lua 5.4 and Janet on the development machine, so that *Istle Benchmarks* can compare with them. The benchmarks in those languages do not exist yet.
- What to do about what *Istle Benchmarks* found: building a buffer one piece at a time is quadratic, and bytecode would only speed up half of the time of code that calls functions.
- Making the repository public, now that it has a license.
- *Open items* in *Istle Tech Stack*: Windows, which needs OpenSSL (ADR-029) and a plugin of processes of its own (ADR-030).

**Blockers:** none
