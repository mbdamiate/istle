# Status

**Current phase:** P09 Sequence library (not started)

**Next step:** on branch `p09-sequence-library`, grill the user about the decisions below, then refine the scope of P09 in *Istle Roadmap*.

**Pending decisions (P09):**

- The module system, which an ADR must settle first. Today every name is global, and a library is a plugin.
- Whether a plugin can use the names of another, such as `or` from the prelude. *Istle ADRs* has it as an open question.
- Which functions go into the library. *Istle Roadmap* suggests `sort`, `reverse` and `range`.
- Whether `map`, `filter`, `reduce` and `each` move there from the prelude.

**Blockers:** none
