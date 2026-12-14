# Status

**Current phase:** P14 Networking, not started. P13 Robustness is done.

**Next step:** grill the user about the decisions below, then refine P14 in *Istle Roadmap* with its scope and done criteria.

**Pending decisions:**

- What programs see: the names of the functions to connect, to listen and to accept connections, what stands for a listening socket, and whether the first version has only TCP.
- Names of hosts: the functions of the operating system that resolve them block every fiber. The options include accepting only addresses at first, a thread inside the plugin and a resolver of its own.
- Time limits: how a program gives one to connecting, accepting, reading and writing. Any wait can have a timeout since ADR-020, but programs cannot ask for one yet.
- The errors of connections and their kinds, such as a refused connection.
- Writing to a closed connection: the operating system ends the process with SIGPIPE unless something ignores it, as already happens today with a pipe, so the program never sees the error. Who ignores it (the `istle` executable, each plugin or each write), and what `istle` does when its output goes to a closed pipe, as in `istle program.ist | head`.

**Blockers:** none
