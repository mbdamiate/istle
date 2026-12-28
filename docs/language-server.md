# Istle Language Server

A server of the Language Server Protocol for `.ist` files, written in Istle. Editors that speak the protocol show, as code is written, what `istle check` would find: names that are not defined, malformed forms, calls with a wrong count of arguments and the rest that *Istle Reference* lists under Checking. They also show the warnings of `istle lint`, go to where a name is defined, show what a name is when the pointer rests on it, complete names, find every use of a name, rename it, and format code. ADR-048, ADR-049, ADR-050, ADR-053, ADR-054 and ADR-067 in *Istle ADRs* explain its choices.

## Running it

The server is the program `tools/language-server/main.ist`, which speaks the protocol on its standard input and output:

```text
istle /path/to/istle/tools/language-server/main.ist
```

Editors start it themselves; it is never run by hand but to try it. It ends when the editor asks it to, with status 0 after a `shutdown` and 1 without one, or when its input ends.

## Editors

`editors/` has the colors, the indentation and the matching of parentheses of Istle for each editor, which work without the language server too. In what follows, `/path/to/istle` is a copy of the repository, or, for what is in `tools/`, `~/.local/share/istle` after the installer, or `/usr/local/share/istle` after `make install`, written whole, and `istle` is on the `PATH`, or else written with its whole path.

They color comments, strings, numbers, keywords, `nil`, `true` and `false`, the name that a `define` gives, and the special forms and the macros of the prelude, such as `when`, at the start of a list. The server gives no colors.

## VS Code

The extension is not in a store. With Node 22 or later, make it and install it:

```sh
cd /path/to/istle/editors/vscode
npm ci --ignore-scripts
npm run package
code --install-extension istle.vsix
```

VSCodium has `codium` in place of `code`. For the language server, in the settings of the user:

```text
"istle.command": "istle",
"istle.languageServer": "/path/to/istle/tools/language-server/main.ist"
```

Without `istle.languageServer` there are only colors. *Istle Debug Adapter* has the setting for the debugger. An editor started from the desktop may not have the `PATH` of the terminal; `istle.command` then needs the whole path.

## Vim

`editors/vim/` is a package of Vim:

```sh
mkdir -p ~/.vim/pack/istle/start
ln -s /path/to/istle/editors/vim ~/.vim/pack/istle/start/istle
```

It needs `filetype plugin indent on` and `syntax on` in `.vimrc`. Vim has no client of the protocol of its own.

## Neovim

The same package goes in another place:

```sh
mkdir -p ~/.local/share/nvim/site/pack/istle/start
ln -s /path/to/istle/editors/vim ~/.local/share/nvim/site/pack/istle/start/istle
```

Neovim 0.11 or later has a client of its own. In `init.lua`:

```text
vim.lsp.config("istle", {
  cmd = { "istle", "/path/to/istle/tools/language-server/main.ist" },
  filetypes = { "istle" },
  root_markers = { ".git" },
})

vim.lsp.enable("istle")
```

## Helix

In `~/.config/helix/languages.toml`, where the first line makes Helix build this grammar alone and keep those that it came with:

```text
use-grammars = { only = ["istle"] }

[language-server.istle]
command = "istle"
args = ["/path/to/istle/tools/language-server/main.ist"]

[[language]]
name = "istle"
scope = "source.istle"
file-types = ["ist"]
comment-token = ";"
indent = { tab-width = 2, unit = "  " }
language-servers = ["istle"]

[[grammar]]
name = "istle"
source = { path = "/path/to/istle/editors/tree-sitter" }
```

Then, with a C compiler:

```sh
mkdir -p ~/.config/helix/runtime/grammars ~/.config/helix/runtime/queries
ln -s /path/to/istle/editors/tree-sitter/queries ~/.config/helix/runtime/queries/istle
hx --grammar build
```

The indentation is closest to that of `istle format` with `indent-heuristic = "tree-sitter"` under `[editor]` in `config.toml`.

## Emacs

Emacs 29 or later, which has Eglot, a client of the protocol. In `init.el`:

```text
(add-to-list 'load-path "/path/to/istle/editors/emacs")
(require 'istle-mode)
(with-eval-after-load 'eglot
  (add-to-list 'eglot-server-programs
               '(istle-mode "istle" "/path/to/istle/tools/language-server/main.ist")))
(add-hook 'istle-mode-hook #'eglot-ensure)
```

## Other editors

Any editor with a client of the protocol can start the same command for files that end in `.ist`.

## What it does

- It checks a document when it opens and at each change, with all of its text, and shows each problem as an error, each warning of `istle lint` as a warning, and each form not checked as information.
- A diagnostic goes from the place of the problem to the end of its line.
- A problem in a module that the document uses shows at the start of the document, with the place in the module.
- The document is checked with the path of its `file:` URI as its name, so `use` finds modules next to the file on the disk, and packages from the nearest `project.ist`, as they are saved there. A document whose name ends in `-test.ist`, or starts with `test-`, has the names of tests, such as `test` and `after-test`.
- In a `project.ist`, it shows what `istle check` finds there: a key that a project does not have, a module without a file, or a package that is not where it says.
- Positions count UTF-16 units, or code points when the editor offers them.
- The macros of the document run at each check, as under `istle check`, and once more for the warnings.
- It formats a whole document as `istle format` does (*Istle Reference*), when the editor asks. The settings of the editor for indentation are not used, and a document that cannot be read stays as it is.
- Coloring names by what they mean, and formatting a part of a document, are left out; *More from the language server* in *Istle Ideas* holds those.

## Names

- **Going to a definition** works from a name in the document, or from where it is defined: a parameter, a local name of a `let`, a `loop` or a pattern, a global of the document, or one of a module that it uses, also of a package, which opens the file of the module. A built-in has no place to go to.
- **Hover** shows how a name is called, with its parameters when it is a function or a macro, its documentation (*Istle Reference*), its kind, and where it is defined.
- **Completion** offers the names that start with what is written before the cursor: the parameters and local names in scope, then the globals of the document and those that the modules it uses export, then the built-ins. Each one comes with its documentation.
- A local name is in scope after its place, up to the end of the line of the last element of the form that binds it.
- While a document cannot be read, as when a list is not closed yet, these use the names of the last text of it that could be read. Its diagnostics still come from the text as it is.
- A name that a macro writes for the code it makes, rather than taking it from its arguments, has no place of its own.

## References and renaming

- **References** are every place that means the same as the name under the cursor, and not only those that write the same word: a parameter `size` and a global `size` are apart. They work from any of the places, with or without the definition, as the editor asks.
- **Highlighting** shows the same places in the document alone.
- **Renaming** changes all of them at once. Editors that ask first are told whether the name can be renamed.
- A parameter, a local name and a global that is not exported are only in their document. An exported name is looked for in every `.ist` file of the folders that the editor has open, but for those in directories whose names start with `.` and behind links to directories. Without a folder, references look only at the file that defines the name and the open documents.
- Documents that are open count as they are, saved or not.
- In a `template`, a name outside `unquote` counts as the global of its file.

### What renaming refuses

The editor shows the reason, and nothing changes:

- a built-in or a special form, a name that is not defined, and one that a macro defines;
- an exported name when the editor has no folder open, or when its module is outside them;
- a new name that is not a name, or that is a built-in;
- a new name already written in a file that would change, or, for a parameter or a local name, in the same form at the top level, as one could hide the other;
- a name written in a `quote`, or in code that could not be checked, such as a form with a problem, when it could be the global: `cannot rename area to size: what it means at shapes.ist:4:9 is not known`;
- a place that a macro copies to where it means different things;
- a file that uses the name and has a list never closed, or something else that cannot be read.

Before it answers, the server checks the new texts, and refuses if anything but the name would change in what the check sees.

### What they do not find

- Comments, strings, documentation and other files, such as Markdown, which may talk about the name.
- Files that cannot be opened, and those outside the folders of the editor.
- Names in a `quote` or in code that could not be checked, which references leave out and renaming refuses.
- Built-ins, which have no references.
- A macro that only shows the text of a name, as a message, then shows the new one.

## From Istle

The server shows what `check-source`, `lint-source` and `names-in-source` give, which any program run by `istle` can call. `check-source` gives a table for each finding:

```lisp
(use standard-streams print)

(each
  (function (finding)
    (print (get finding :kind) (get finding :source) (get finding :line) (get finding :column)
           (get finding :message)))
  (check-source "greet.ist" "(use standard-streams print)\n(print later)\n(define later 1)"))
```

```output
:problem greet.ist 2 8 undefined name: later
```

`lint-source` gives the warnings in the same way, with the `:kind` `:warning`.

`names-in-source` gives the definitions and the uses of names, which *Istle Reference* describes:

```lisp
(use standard-streams print)

(let (names (names-in-source "greet.ist" "(define greet (function (who) (print who)))"))
  (each
    (function (definition)
      (print (get definition :kind) (get definition :name) (get definition :line)
             (get definition :column) (get definition :parameters)))
    (filter (function (definition) (not (= (get definition :kind) :built-in)))
            (get names :definitions))))
```

```output
:function greet 1 9 (who)
:parameter who 1 26 nil
```
