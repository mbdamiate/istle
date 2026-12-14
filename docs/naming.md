# Istle Naming Guide

Names of special forms and built-in functions, per ADR-002. Every new built-in is added here.

## Rules

- Names are descriptive. Abbreviations are accepted only when they are short and universal, like `let`.
- No historical names: `first`, never `car`.
- Words are joined with hyphens: `unique-symbol`.
- A function that answers true or false ends in `?`: `empty?`.
- Arithmetic and comparison use their usual symbols.
- Everything else prefers words to punctuation, in syntax and in macros too. Any new punctuation is decided with the user first.

## Special forms

| Name | Form | Meaning | Phase |
| --- | --- | --- | --- |
| `define` | `(define name value)` | Names a value globally and returns it | P01 |
| `fn` | `(fn (x y) body...)` | Creates a function | P01 |
| `let` | `(let (x 1 y 2) body...)` | Names values locally | P01 |
| `if` | `(if condition then else)` | Chooses between two expressions; `else` is optional and defaults to `nil` | P01 |
| `do` | `(do expression...)` | Evaluates in order and returns the last value | P01 |
| `quote` | `(quote form)` or `'form` | Returns code as data | P01 |
| `try` | `(try expression)` | Gives the value of the expression; if it is an error, returns it from the current function | P04 |

Parameters and bindings are lists, because code is represented as lists (ADR-003).

- `define` is only allowed outside `fn` and `let`. Repeating it gives the name a new value, which functions already defined also see.
- In `let`, each value sees the names before it, but not its own, so a local function cannot call itself.
- A function takes exactly as many arguments as it has parameters.
- A body with no expressions gives `nil`.
- The names of special forms cannot be given to anything else. The names of core functions can.

## Core functions

| Name | Meaning | Phase |
| --- | --- | --- |
| `first` | First element of a sequence; `nil` if it is empty | P01 |
| `rest` | The sequence without its first element; empty if it is already empty | P01 |
| `prepend` | A new sequence with one element added at the front | P01 |
| `list` | Creates a list from its arguments | P01 |
| `vector` | Creates a vector from its arguments | P02 |
| `length` | How many elements a sequence has, or keys a table has | P02 |
| `append` | `(append sequence element)`: a new sequence with one element added at the end | P03 |
| `get` | `(get collection key)`: the value of a key in a table, or the element at an index of a sequence, counted from zero; `nil` if there is none | P02 |
| `table` | `(table key value ...)`: creates a table from keys and their values | P03 |
| `put` | `(put collection key value)`: a new table with the key set to the value, or a new vector with the element at an index replaced | P03 |
| `remove` | `(remove table key)`: a new table without the key | P03 |
| `has?` | `(has? table key)`: whether a table has a key | P03 |
| `keys` `values` | Vectors with the keys and with the values of a table, in the same order | P03 |
| `empty?` | Whether a sequence or a table has no elements | P01 |
| `+` `*` | Sum and product of any number of numbers | P01 |
| `-` | Subtracts from the first number; with a single one, negates it | P01 |
| `=` | Whether two values are equal | P01 |
| `<` | Whether the first of two numbers is smaller | P01 |
| `error` | `(error kind message context)`: creates an error from a keyword, a string and, optionally, a table | P04 |
| `error?` | Whether a value is an error | P04 |
| `error-data` | A table with the `:kind` and the `:message` of an error and, if it has one, its `:context` | P04 |

- A sequence is a list or a vector. `rest`, `prepend` and `append` give a sequence of the same type they receive.
- Any value can be a key, and keys are compared as `=` does: `1` and `1.0` are different keys. When `table` receives a key twice, the last value stays.
- A table can hold `nil`, which `get` does not tell from a missing key, but `has?` does.
- The pairs of a table have no guaranteed order. Two tables are equal when they have the same keys with equal values.
- `put` on an index that a vector does not have is a fault. `remove` on a missing key gives the same table.
- Adding to the end of a vector is cheap. `prepend` on a vector and `append` on a list copy the whole sequence.
- Arithmetic goes from left to right: integers give an integer, and from the first float on the result is a float.
- An arithmetic result that does not fit in 64 bits, or in a float, is a fault. There is no infinity and no "not a number".
- `<` compares an integer with a float by their exact values, without rounding.
- `=` compares contents, except for functions, which are equal only to themselves. Values of different types are never equal: `(= 1 1.0)` and `(= [1] '(1))` are false.

## Errors and faults

An error is a value that a function returns when something goes wrong in a correct program. A fault is a defect in the program and ends it. ADR-014 in *Istle ADRs* explains the difference.

```lisp
(define load-port
  (fn (path)
    (let (settings (try (load path)))
      (if (has? settings :port)
        (get settings :port)
        (error :missing-setting "no port" (table :path path))))))
```

- Core functions only fail with faults. Errors come from plugins and from functions written in Istle.
- An error that nobody receives is a fault: one that is not the last value of a body, or that is at the top level of a file. A `define` keeps its value, so it does not count. To ignore an error on purpose, name it with `let`.
- `try` outside any function turns an error into a fault.
- An error is not a collection: `get` on one is a fault, and `error-data` gives the table to read.
- An error counts as true, and two errors are equal when their kinds, messages and contexts are.
- An error is written the way it is created: `(error :not-found "no such file")`.
- The kind says what went wrong, not where: `:not-found`, never `:load-failed-in-settings`.

## Plugin functions

| Name | Plugin | Meaning | Phase |
| --- | --- | --- | --- |
| `print` | `stdout` | Writes its arguments, separated by spaces, and a line break | P01 |
| `repl` | `repl` | Reads expressions from standard input and prints their values until the input ends | P02 |

`print` gives `nil`, or an error of the kind `:write-failed`.

`print` writes strings as they are, and everything else as in source code, including strings inside lists.

`print` writes synchronously until streams arrive in P05; see *Istle Roadmap*.

`repl` prints the value of the last expression of each input, written as in source code. The message of a fault goes to standard error and does not end the session. An error is printed like any other value.

## Reading and truth

- `;` starts a comment that runs to the end of the line.
- Only `nil` and `false` count as false.
- `()` is the empty list. It evaluates to itself, differs from `nil` and counts as true.
- `[1 (+ 1 1)]` is a vector. It evaluates each element, unless it is quoted.
- A table has no notation of its own: it is created with `table` and written the same way, `(table :a 1)`.
- `:name` is a keyword. It evaluates to itself, and its name follows the rules for names.
- A float has a fraction, an exponent or both, with digits on both sides of the point: `1.5`, `-0.5`, `1e3`, `1.5e-3`. It is written with the fewest digits that read back as the same float, and never as an integer: `2.0`.
- Strings are between double quotes, may span lines and accept the escapes `\n`, `\t`, `\r`, `\"` and `\\`.
- Names use letters, digits, any character outside ASCII and `+ - * / = < > ! ? _ % &`. They do not start like a number.
- All other characters are reserved for later phases and are faults until then.
