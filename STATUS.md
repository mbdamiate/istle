# Status

**Current phase:** P04 Errors as values (not started)

**Next step:** on branch `p04-errors`, grill the user about the syntax of errors, then write the ADR and refine the scope of P04 in *Istle Roadmap*.

**Pending decisions (P04):**

- The syntax of the error result and of its propagation, preferring words to punctuation (*Istle Naming Guide*). ADR-006 compares it to Rust's question mark.
- Which failures of core functions become error values.
- How plugins create and read tables through the public API, so that they can report errors.

**Blockers:** none
