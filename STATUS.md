# Status

**Current phase:** none. P14 Networking, the last phase in *Istle Roadmap*, is done.

**Next step:** decide with the user what the next phase is, then add it to *Istle Roadmap* with its scope and done criteria.

**Pending decisions:**

- The goal of the next phase. What the phases so far have left open, as a starting point:
  - Programs cannot turn text into numbers, take part of a buffer or a string, or search in one. Reading a port from `program-arguments` or a request from a connection needs that.
  - A program is a single file, and libraries by other people would reopen the question of modules (ADR-019).
  - A program cannot end only the writing side of a connection, or see who connected.
  - *Open items* in *Istle Tech Stack*: the license, without which the repository stays private, clang-tidy and Windows.

**Blockers:** none
