# Istle Naming Guide

Names of special forms and built-in functions, per ADR-002. Every new built-in is added here.

## Rules

- Names are descriptive. Abbreviations are accepted only when they are short and universal, like `let`.
- No historical names: `first`, never `car`.
- Words are joined with hyphens: `unique-symbol`.
- A function that answers true or false ends in `?`: `empty?`.
- Arithmetic and comparison use their usual symbols.

## Special forms

| Name | Form | Meaning | Phase |
| --- | --- | --- | --- |
| `define` | `(define name value)` | Names a value globally | P01 |
| `fn` | `(fn (x y) body...)` | Creates a function | P01 |
| `let` | `(let (x 1 y 2) body...)` | Names values locally | P01 |
| `if` | `(if condition then else)` | Chooses between two expressions | P01 |
| `do` | `(do expression...)` | Evaluates in order and returns the last value | P01 |
| `quote` | `(quote form)` or `'form` | Returns code as data | P01 |

Parameters and bindings are lists, because code is represented as lists (ADR-003).

## Core functions

| Name | Meaning | Phase |
| --- | --- | --- |
| `first` | First element of a sequence | P01 |
| `rest` | The sequence without its first element | P01 |
| `prepend` | A new sequence with one element added at the front | P01 |
| `list` | Creates a list from its arguments | P01 |
| `empty?` | Whether a sequence has no elements | P01 |
| `+` `-` `*` | Arithmetic | P01 |
| `=` | Equality | P01 |
| `<` | Less than | P01 |

## Plugin functions

| Name | Plugin | Meaning | Phase |
| --- | --- | --- | --- |
| `print` | `stdout` | Writes its arguments followed by a line break | P01 |

`print` writes synchronously until streams arrive in P05; see *Istle Roadmap*.

## Reading and truth

- `;` starts a comment that runs to the end of the line.
- Only `nil` and `false` count as false.
