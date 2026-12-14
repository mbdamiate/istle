# Status

**Current phase:** P05 Streams (not started)

**Next step:** on branch `p05-streams`, grill the user about the C plugin API, then write the ADR that fixes ABI 1 and refine the scope of P05 in *Istle Roadmap*.

**Pending decisions (P05):**

- What ABI 1 contains and promises: the parts of ADR-010 still missing (plugin types, the stream table, pinning), and how the resources of a plugin are released.
- The functions and names that programs use for buffers and streams (*Istle Naming Guide*).
- How "not ready" reaches the caller before fibers exist (P07).
- How `print` finds the stream it writes to.

**Blockers:** none
