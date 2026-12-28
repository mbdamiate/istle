# Istle Debug Adapter

An adapter of the Debug Adapter Protocol for programs in Istle, written in Istle. Editors that speak the protocol stop a program at a line, at a fault or when asked, show its calls, its names and its fibers, and go on one step at a time, as `istle debug` does in a terminal (*Debugging* in *Istle Reference*). ADR-089 and ADR-091 in *Istle ADRs* explain its choices.

## Running it

The adapter is the program `tools/debug-adapter/main.ist`, which speaks the protocol on its standard input and output:

```text
istle /path/to/istle/tools/debug-adapter/main.ist
```

Editors start one for each program that they debug. In what follows, `/path/to/istle` is a copy of the repository, `~/.local/share/istle` after the installer, or `/usr/local/share/istle` after `make install`, written whole.

## VS Code

*Istle Language Server* says how to make and install the extension. For the debugger, in the settings of the user:

```text
"istle.command": "istle",
"istle.debugAdapter": "/path/to/istle/tools/debug-adapter/main.ist"
```

An editor started from the desktop may not have the `PATH` of the terminal; `istle.command` then needs the whole path.

With a file of Istle open, a click beside the number of a line makes it a stop, and F5 debugs the file. A `.vscode/launch.json` is only needed to choose more:

```text
{
  "version": "0.2.0",
  "configurations": [
    {
      "type": "istle",
      "request": "launch",
      "name": "The server",
      "program": "${workspaceFolder}/main.ist",
      "args": ["--port", "8080"]
    }
  ]
}
```

## What to run

| Field | Meaning |
| --- | --- |
| `program` | The file to run. A path that is not whole starts at `cwd` |
| `args` | The arguments of the program |
| `cwd` | The directory where it runs: by default, the folder that VS Code has open, or else that of the program |
| `stopOnEntry` | Whether to stop at the first line |
| `console` | Where it runs: `integratedTerminal`, a terminal of the editor, which is the default, `externalTerminal`, or `internalConsole` |
| `memory` | The most memory that it can use, as `--memory` in *Limits of a program* in *Istle Reference* |
| `steps` | The most steps that it can take, as `--steps` there |
| `istle` | The `istle` executable, which the extension takes from `istle.command`. Without one, it is `istle` in the `PATH` |

- **In a terminal,** the program reads its input as always, and can use the `terminal` library. Ctrl-C there ends it.
- **In the internal console,** the editor shows what the program writes, and the input of the program is empty. An editor that cannot open terminals always works this way.

## Other editors

Any editor with a client of the protocol can start the same command as an adapter on the standard streams, for the type `istle`, with a request `launch` that has the fields above. The extension of VS Code is the only one that this repository tests.

## What it does

- **Stops.** A line without code is refused, and shows as such. Stops can change while the program runs.
- **Faults.** The program stops at every fault, with its calls and names still there, also at one that only ends a supervised fiber. It cannot go on from it: continuing lets the fault end what it would have ended. Turning off *Faults*, among the breakpoints of the editor, lets them pass without stopping.
- **Fibers** are the threads of the editor, with what each one waits for. The one named `program` is the program itself. All of them stop at once, and a step always follows the one that was running, whichever is chosen.
- **Calls** of libraries appear without a place. A function called last by another replaces it, so the other one is not there (*Debugging* in *Istle Reference*).
- **Names** are the local ones that the call sees. `(no longer kept)` is for a value that was used for the last time.
- **Values** that have parts, which are lists, vectors, tables and errors, open one level at a time. Those with more than 100 come 100 at a time in VS Code, and an editor that does not ask for a number of them gets the first 1,000. A long value is cut in the lists. The keys of a table come in order, integers first, up to 1,000 of them.
- **A name on its own,** under the pointer, among the watched expressions or in the debug console, shows its value, local or global. Any other expression is refused, as no code is evaluated at a stop.
- **Running without debugging** starts the same program, with no stops at all.
- **The end.** When the editor stops the session, or goes away, the program ends with `SIGTERM`.

## What it leaves out

Evaluating code, changing values, stops with a condition, debugging `istle test` and reaching a process that already runs: *More from the debugger* in *Istle Ideas* holds them. Code in `isolation/evaluate` does not stop.
