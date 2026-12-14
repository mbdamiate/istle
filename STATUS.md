# Status

**Current phase:** P12 Randomness, not started. P11 Clock is done.

**Next step:** grill the user about the decisions below, then refine P12 in *Istle Roadmap* with its scope and done criteria.

**Pending decisions:**

- What programs see: the names of the functions, which random values they give (integers in a range, floats, bytes) and whether a program can repeat a sequence from a seed.
- The seed for the hash of tables (an open question in *Istle ADRs*): how the embedder gives it to the context, before any table or symbol exists, and which hash to use. The current one, FNV-1a with a mixing step, may collide whatever the seed is. The order of the pairs of a table would then change from run to run, unless tests fix the seed.

**Blockers:** none
