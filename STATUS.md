# Status

**Current phase:** P13 Networking, not started. P12 Randomness is done.

**Next step:** grill the user about the decisions below, then refine P13 in *Istle Roadmap* with its scope and done criteria.

**Pending decisions:**

- What programs see: the names of the functions to connect, to listen and to accept connections, what stands for a listening socket, and whether the first version has only TCP.
- Names of hosts: the functions of the operating system that resolve them block every fiber. The options include accepting only addresses at first, a thread inside the plugin and a resolver of its own.
- Time limits: how a program gives one to connecting, accepting, reading and writing. Any wait can have a timeout since ADR-020, but programs cannot ask for one yet.
- The errors of connections and their kinds, such as a refused connection.

**Blockers:** none
