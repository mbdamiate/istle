# Status

**Current phase:** P27 Execution, on the branch `p27-execution`. Its decisions are approved, and ADR-033 records them.

**Next step:** settle the pending decision on `calls.ist`, then finish the phase: `make stress`, `make fuzz` and `make tidy`, the results in *Istle Benchmarks*, and the pull request.

**Done so far:** the compiler and the machine run every program, with the tree walker as the oracle; `make test` passes on both, and the fuzzer compares them. Side by side with P26: `loop.ist` 2.3 times as fast, `fibers.ist` 46% faster, `calls.ist` 1.87 times as fast, short of the 2 times that the Roadmap asks.

**Pending decisions:**

- `calls.ist`: about a fifth of its time is allocating and freeing the frame of each call. A prototype that reuses frames made it 2.4 times as fast, but pools are in the scope of P28. Either a pool of frames comes into P27, or the done criterion of `calls.ist` becomes 1.8 times and pools stay in P28.
- Making the repository public, now that *Istle Tutorial* and *Istle Reference* exist. The user changes the visibility.
- *Open items* in *Istle Tech Stack*: Windows, which needs OpenSSL (ADR-029) and a plugin of processes of its own (ADR-030). It has no phase yet.

**Blockers:** none
