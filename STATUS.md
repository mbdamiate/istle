# Status

**Current phase:** P26 Performance, on the branch `p26-performance`. Its scope and done criteria are in *Istle Roadmap*.

**Done so far:** floats and integers are written without `snprintf` (step 2), and the functions of the core are called on values, without handles (step 3).

**Next step:** once the user decides, reuse buffers when building them (step 1), then implement ADR-032 (step 4).

**Pending decisions:**

- ADR-032, *Proposed*: frames of slots and local names resolved once after expansion.
- How a buffer built one piece at a time stops being quadratic: an argument in a loop always has a second reference, from its frame, so reuse with a single reference does not reach it.
- Whether the target for `json.ist` stays at twice as fast: after steps 2 and 3 it runs 24% fewer instructions, and allocation, which the phase leaves out, now takes most of its time.
- Making the repository public, now that *Istle Tutorial* and *Istle Reference* exist. The user changes the visibility.
- *Open items* in *Istle Tech Stack*: Windows, which needs OpenSSL (ADR-029) and a plugin of processes of its own (ADR-030). It has no phase yet.

**Blockers:** none
