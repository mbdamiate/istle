# Status

**Current phase:** P07 Fibers and event loop (not started)

**Next step:** on branch `p07-fibers-and-event-loop`, grill the user about the decisions below, then write the ADR on the execution model and refine the scope of P07 in *Istle Roadmap*.

**Pending decisions (P07):**

- The execution model: how a fiber pauses when the evaluator recurses on the C stack. It settles the open question "direct interpreter or bytecode" in *Istle ADRs*. Macros are already expanded before evaluation, so either model receives code without them.
- The names and the meaning of the functions that create, pause and resume fibers, and what happens to a fiber that ends with an error or a fault.
- The entry point that the core offers to an event loop, and how "not ready" pauses a fiber instead of giving an error (ADR-015).
- How `print`, the standard streams and the REPL stop blocking, which ends the temporary limits of P02 and P05.
- When macOS returns to CI, as kqueue is specific to it (*Istle Tech Stack*).

**Blockers:** none
