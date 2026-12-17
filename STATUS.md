# Status

**Current phase:** P28 Memory, on the branch `p28-memory`. Its decisions are approved, and ADR-034 records them.

**Next step:** add the pools kept by the context, then the intermediate tree, last uses and direct calls to the core, with `make bench` after each.

**After the merge of P28:** in a pull request of its own, take the draft phase P29 SQLite out of *Istle Roadmap*, since SQLite is now an idea in *Istle Ideas* (pull request #34), and make P30 Plugin gaps P29. Once #34 is merged, ideas not yet decided go into *Istle Ideas*, and anything P28 leaves out that no phase drafts goes there too.

**Pending decisions:**

- Making the repository public, now that *Istle Tutorial* and *Istle Reference* exist. The user changes the visibility.
- *Open items* in *Istle Tech Stack*: Windows, which needs OpenSSL (ADR-029) and a plugin of processes of its own (ADR-030). It has no phase yet.

**Blockers:** none
