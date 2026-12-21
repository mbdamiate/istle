# Istle Language Server

A server of the Language Server Protocol for `.ist` files, written in Istle. Editors that speak the protocol show, as code is written, what `istle check` would find: names that are not defined, malformed forms, calls with a wrong count of arguments and the rest that *Istle Reference* lists under Checking. ADR-048 in *Istle ADRs* explains its choices.

## Running it

The server is the program `projects/language-server/main.ist`, which speaks the protocol on its standard input and output:

```text
istle /path/to/istle/projects/language-server/main.ist
```

Editors start it themselves; it is never run by hand but to try it. It ends when the editor asks it to, with status 0 after a `shutdown` and 1 without one, or when its input ends.

## Neovim

Neovim 0.11 or later has a client of its own. In `init.lua`:

```text
vim.filetype.add({ extension = { ist = "istle" } })

vim.lsp.config("istle", {
  cmd = { "istle", "/path/to/istle/projects/language-server/main.ist" },
  filetypes = { "istle" },
  root_markers = { ".git" },
})

vim.lsp.enable("istle")
```

## Helix

In `languages.toml`:

```text
[language-server.istle]
command = "istle"
args = ["/path/to/istle/projects/language-server/main.ist"]

[[language]]
name = "istle"
scope = "source.istle"
file-types = ["ist"]
language-servers = ["istle"]
```

## Other editors

Any editor with a client of the protocol can start the same command for files that end in `.ist`. VS Code has none without an extension, which *Modes for editors* in *Istle Ideas* holds.

## What it does

- It checks a document when it opens and at each change, with all of its text, and shows each problem as an error and each form not checked as information.
- A diagnostic goes from the place of the problem to the end of its line.
- A problem in a module that the document uses shows at the start of the document, with the place in the module.
- The document is checked with the path of its `file:` URI as its name, so `use` finds modules next to the file on the disk, as they are saved there. A document whose name ends in `-test.ist` has `test` and `test-fault`.
- Positions count UTF-16 units, or code points when the editor offers them.
- The macros of the document run at each check, as under `istle check`.
- It does not complete names, go to a definition, show documentation or format code; *More from the language server* in *Istle Ideas* holds those.

## From Istle

The server shows what `check-source` gives, which any program run by `istle` can call, with a table for each finding:

```lisp
(each
  (function (finding)
    (print (get finding :kind) (get finding :source) (get finding :line) (get finding :column)
           (get finding :message)))
  (check-source "greet.ist" "(print later)\n(define later 1)"))
```

```output
:problem greet.ist 1 8 undefined name: later
```
