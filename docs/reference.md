# Istle Reference

Every special form and every built-in function of Istle, with the rules of their names first. *Istle Tutorial* teaches the language; this document is where to look a name up. Every new built-in is added here.

A block of code followed at once by its output is an example that runs in `make test`, alone, as a program of its own:

```lisp
(use standard-streams print)

(print (+ 1 2))
```

```output
3
```

Other blocks of code show a part of a program and do not run, so they leave out the `use` of the libraries whose names they write. Those with tests run with `istle test`.

## Names

ADR-002 in *Istle ADRs* explains these rules.

- Names are descriptive.
- No historical names: `first`, never `car`.
- Words are joined with hyphens: `unique-symbol`.
- A function that answers true or false ends in `?`: `empty?`.
- Arithmetic and comparison use their usual symbols.
- The names that the language defines have no abbreviations, except established acronyms such as `json`. Parameters and the names of a program are free.
- The names of a library start with its name and a slash: `text/slice`. A file declares each library that it uses, as *Names of libraries* below shows. Only the names of the core and of the prelude, and those that the `istle` executable defines, have no prefix.
- Everything else prefers words to punctuation, in syntax and in macros too. Any new punctuation is decided with the user first.

## Reading and truth

- `;` starts a comment that runs to the end of the line.
- Only `nil` and `false` count as false.
- `()` is the empty list. It evaluates to itself, differs from `nil` and counts as true.
- `[1 (+ 1 1)]` is a vector. It evaluates each element, unless it is quoted.
- A table has no notation of its own: it is created with `table` and written the same way, `(table :a 1)`.
- `:name` is a keyword. It evaluates to itself, and its name follows the rules for names.
- A float has a fraction, an exponent or both, with digits on both sides of the point: `1.5`, `-0.5`, `1e3`, `1.5e-3`. It is written with the fewest digits that read back as the same float, and never as an integer: `2.0`.
- Strings are between double quotes, may span lines and accept the escapes `\n`, `\t`, `\r`, `\"` and `\\`.
- Names use letters, digits, any character outside ASCII and `+ - * / = < > ! ? _ % &`. The slash separates the name of a library from the rest, as in `text/slice`, so avoid it in names of your own. They do not start like a number.
- All other characters are reserved for later phases and are faults until then.

## Special forms

| Name | Form | Meaning |
| --- | --- | --- |
| `define` | `(define name documentation value)` | Names a value globally and returns it. The documentation, a string, is optional |
| `function` | `(function (x y) body...)` | Creates a function |
| `let` | `(let (x 1 y 2) body...)` | Names values locally |
| `loop` | `(loop (x 1 y 2) body...)` | Names values locally, as `let` does, and evaluates the body, which `again` can start again |
| `again` | `(again value ...)` | Gives the names of the innermost loop new values and starts its body again |
| `match` | `(match value pattern result ...)` | Gives the result of the first pattern that the value fits |
| `if` | `(if condition then else)` | Chooses between two expressions; `else` is optional and defaults to `nil` |
| `do` | `(do expression...)` | Evaluates in order and returns the last value |
| `quote` | `(quote form)` | Returns code as data |
| `try` | `(try expression)` | Gives the value of the expression; if it is an error, returns it from the current function |
| `macro` | `(define name (macro (x y) body...))` | Creates a macro; only allowed there |
| `template` | `(template form)` | Gives a copy of the form with its gaps filled |
| `unquote` | `(unquote expression)` | A gap of a template, for the value of the expression |
| `unquote-splicing` | `(unquote-splicing expression)` | A gap of a template, for each element of a list or a vector |
| `use` | `(use library name...)` | Declares that the file uses a library, and brings in the names listed without their prefix; only at the top level |
| `use` | `(use "path" name...)` | Loads a module and brings in the names listed; only at the top level |
| `use` | `(use (package name "path") name...)` | The same with a module of a package, or with its main one without the path; only at the top level |
| `export` | `(export name...)` | Offers names of a module to those that use it; only at the top level of a module |
| `documentation` | `(documentation name)` | Gives the documentation of a global name or a special form, or `nil` if it has none |
| `source-path` | `(source-path "path")` | Gives the path of a file, from the directory of the source that writes it |

Parameters and bindings are lists, because code is represented as lists (ADR-003).

- `define` is only allowed outside `function` and `let`. Repeating it gives the name a new value, which functions already defined also see.
- In `let`, each value sees the names before it, but not its own, so a local function cannot call itself.
- `again` is only allowed in tail position of its loop: the last expression of its body, or of a `do`, a `let` or a branch of `if` there. It cannot be inside a `function` within the loop, and it takes one value for each name. A loop checks this when it starts, even in branches that never run.

```lisp
(use standard-streams print)

(define sum-to
  (function (n)
    (loop (i 1 total 0)
      (if (> i n)
        total
        (again (+ i 1) (+ total i))))))

(print (sum-to 100))
```

```output
5050
```

- A function takes exactly as many arguments as it has parameters, unless the last one is `(rest name)`. That name receives a list with the remaining arguments, which may be empty: `(function (a (rest others)) others)`.
- A body with no expressions gives `nil`.
- The names of special forms cannot be given to anything else. The names of core functions can, and so can those of the prelude: a definition holds for the code that comes after it in the program or in the module, while the core, the libraries and the other files keep the original. Inside such a definition the name already means the new one, so to call the original, give it another name first: `(define whole-map map)`.

### Documentation

A `define` can say what the name is for, in a string between the name and the value. `documentation` gives it back, and editors show it (*Istle Language Server*):

```lisp
(use sequences)
(use standard-streams print)

(define area
  "The area of a rectangle.

  Both sides are in the same unit."
  (function (width height) (* width height)))

(print (documentation area))
(print (documentation sequences/reverse))
```

```output
The area of a rectangle.

Both sides are in the same unit.
The elements from the last to the first.
```

- The text belongs to the name, so macros and other values can have one too. `(define name "text")` gives the name a string, without documentation.
- It is Markdown, and its first sentence should be enough as a summary. The spaces that every line after the first starts with, blank lines apart, are left out.
- It must be a string as written, or as a macro writes it: `(define name (string "a" "b") 1)` is a fault.
- Defining the name again without a text leaves it without one.
- `use` brings the text along with the name.
- Every special form and every name of the core, the libraries and the `istle` executable has a text.
- `(documentation name)` of a name that is not defined is a fault, and so is that of a parameter or a local name, which cannot have a text.
- The REPL writes the text as in source code. `repl/describe` shows its lines, after how the name is called.
- ADR-050 in *Istle ADRs* explains the rest.

### Patterns

Where `let`, `loop`, `function` and `macro` take a name, they also take a pattern, which names the parts of a value. It is written the way the value is created:

| Pattern | Takes apart |
| --- | --- |
| `[x y]` | A list or a vector, by the order of its elements |
| `[x (rest others)]` | The same, with the elements left in a sequence of the same type |
| `(table :key x "other" y)` | A table, by its keys |

```lisp
(use standard-streams print)

(define area
  (function ((table :size [width height]))
    (* width height)))

(let ([first-box (rest others)] [(table :size [3 4]) (table :size [1 2])]
      (table :size size :color color) first-box)
  (print (area first-box) size color (length others)))

(print
  (loop ([a b] [0 1] left 10)
    (if (= left 0) a (again [b (+ a b)] (- left 1)))))
```

```output
12 [3 4] nil 1
55
```

- Patterns can be inside patterns, but not in `(rest name)`, nor in `define`.
- A part that the value does not have is `nil`, and those that the pattern does not name are ignored. To give another value to a part that is missing, use `or`.
- A value of another type is a fault, even `nil` or an error: `pattern: expected a table, got nil`.
- A key is a keyword, a string, an integer or a boolean. It is never evaluated.
- A pattern needs at least one name, and cannot have the same one twice. Neither can the parameters of a function.
- An argument for a pattern counts as one, and so does its value in `again`.
- `(rest name)` in a pattern copies the elements left of a vector. In a loop over a long one, count positions instead, or use a list.
- `expand` shows the code without the patterns. ADR-044 in *Istle ADRs* explains the rest.

### Choosing by shape

`match` compares a value with each pattern, in order, and gives the result of the first one that it fits, where the names of the pattern stand for the parts of the value:

| Pattern | Fits |
| --- | --- |
| `name` | Any value, even an error |
| `:circle`, `"text"`, `4`, `true`, `nil` | A value equal to this one, as `=` compares them |
| `[x y]`, `[]` | A list or a vector with exactly these elements |
| `[x (rest others)]` | A list or a vector with at least the elements before `rest` |
| `(table :key x)`, `(table)` | A table with these keys, and perhaps others |
| `(error kind message data)` | An error; the message and the data can be left out |
| `(or 4 6 9)` | A value equal to one of these, which cannot be names or other patterns |
| `(type :integer pattern)` | A value of this type that also fits the pattern inside, often a name, which can be left out |
| `(type (or :string :buffer) pattern)` | A value of any of these types |
| `(where pattern condition)` | What the pattern inside fits, if the condition counts as true |

```lisp
(use standard-streams print)
(use text)

(define area
  (function (shape)
    (match shape
      [:circle radius] (* 3 radius radius)
      (where [:box width height] (= width height)) (* width width)
      [:box width height] (* width height)
      (table :kind (or :point :line)) 0
      (error :missing) nil
      other (error :unknown-shape (string "not a shape: " (text/of other))))))

(print (map area [[:circle 2] [:box 3 3] [:box 3 4] (table :kind :point :at [1 2])]))
(print (area (error :missing "no shape")) (area [:box 3]))
```

```output
[12 9 12 0]
nil (error :unknown-shape "not a shape: [:box 3]")
```

A pattern by type chooses by what `type-of` gives, and can be wherever another pattern can:

```lisp
(use standard-streams print)

(define describe
  (function (value)
    (match value
      (where (type :integer number) (< number 0)) [:negative number]
      (type (or :integer :float) number) [:number number]
      (type (or :string :buffer) bytes) [:size (length bytes)]
      (type :list [name (rest arguments)]) [:call name arguments]
      [(type :keyword name) value] [:pair name value]
      (type (or :nil :boolean)) :small
      other (type-of other))))

(print (map describe [-1 2.5 "abc" (quote (add 1 2)) [:a 1] [1 2] nil]))
```

```output
[[:negative -1] [:number 2.5] [:size 3] [:call add (1 2)] [:pair :a 1] :vector :small]
```

- The value is evaluated once, and only the chosen result is. The result is in tail position, so it can be an `again`. For several expressions, use `do`.
- A value that fits no pattern is a fault: `match: no pattern for [:line 3]`. A name as the last pattern accepts everything else.
- A name always accepts the value and never compares it with what the name already stands for. For that, use `where`: `(where x (= x limit))`. A name alone before the last pattern is a fault, since nothing would reach the ones after it.
- Patterns are stricter here than in `let`: `[x y]` does not fit three elements, and `(table :key x)` does not fit a table without the key, though a key whose value is `nil` counts.
- Patterns can be inside vectors, tables, errors and types. `where` can only be around the whole pattern, and its condition sees the names inside it.
- In an error without data, the data is `nil`. A name fits errors too, so put the patterns of errors before it, or use `(match (try value) ...)`.
- An integer and a float are never equal: `1` does not fit `1.0`.
- The types are those that `type-of` gives, written in the pattern and never taken from a name. No word stands for several of them, such as numbers: `(or :integer :float)` does. One that does not exist is a fault when the `match` runs, whatever the value: `pattern: no type is called :number`. `istle check` finds it before.
- `error`, `or`, `type` and `where` are words of the patterns of `match` only. ADR-045 and ADR-075 in *Istle ADRs* explain the rest.

## Core functions

| Name | Meaning |
| --- | --- |
| `first` | First element of a sequence; `nil` if it is empty |
| `rest` | The sequence without its first element; empty if it is already empty |
| `prepend` | A new sequence with one element added at the front |
| `list` | Creates a list from its arguments |
| `vector` | Creates a vector from its arguments |
| `length` | How many elements a sequence has, keys a table has or bytes a buffer or a string has |
| `append` | `(append sequence element)`: a new sequence with one element added at the end |
| `get` | `(get collection key)`: the value of a key in a table, or the element or byte at an index of a sequence or buffer, counted from zero; `nil` if there is none |
| `table` | `(table key value ...)`: creates a table from keys and their values |
| `put` | `(put collection key value)`: a new table with the key set to the value, or a new vector with the element at an index replaced |
| `remove` | `(remove table key)`: a new table without the key |
| `has?` | `(has? table key)`: whether a table has a key |
| `keys` `values` | Vectors with the keys and with the values of a table, in the same order |
| `empty?` | Whether a sequence or a table has no elements, or a buffer or a string no bytes |
| `+` `*` | Sum and product of any number of numbers |
| `-` | Subtracts from the first number; with a single one, negates it |
| `/` | Divides the first number by the others, always giving a float; with a single one, divides 1 by it |
| `quotient` `remainder` | `(quotient a b)`: the quotient of two integers, rounded toward zero; `remainder` gives what is left, with the sign of the first |
| `round` `floor` `ceiling` `truncate` | `(round number)`: the integer nearest to a number, with halves away from zero; `floor` rounds down, `ceiling` up and `truncate` toward zero |
| `float` | `(float number)`: the float of an integer, or the float itself |
| `=` | Whether two values are equal |
| `<` | Whether the first of two numbers is smaller, or the first of two strings comes before the other |
| `type-of` | `(type-of value)`: the type of a value, as a keyword |
| `error` | `(error kind message context)`: creates an error from a keyword, a string and, optionally, a table |
| `error?` | Whether a value is an error |
| `error-data` | A table with the `:kind` and the `:message` of an error and, if it has one, its `:context` |
| `fault` | `(fault message place)`: ends the program with a fault that has this message, a string. The place is optional, and can only be `:here` |
| `buffer` | `(buffer part ...)`: joins strings, buffers and bytes, given as integers from 0 to 255, into a buffer |
| `string` | `(string part ...)`: joins strings and buffers into a string |
| `read` | `(read stream)`: a buffer with the bytes available, up to 4 KiB, or `nil` at the end |
| `write` | `(write stream buffer)`: writes what it can and gives a buffer with the bytes left to write |
| `close` | `(close stream)`: closes a stream and gives `nil` |
| `unique-symbol` | `(unique-symbol (quote name))`: a new symbol, different from any other |
| `expand` | `(expand form)`: the form with all its macros expanded |
| `start` | `(start function argument ...)`: creates a fiber that calls the function with the arguments, and gives the fiber |
| `start-supervised` | `(start-supervised function argument ...)`: as `start`, but a fault of the fiber does not end the program: it becomes the value of the fiber, an error of the kind `:faulted` |
| `wait` | `(wait fiber limit)`: pauses until the fiber ends, and gives its value. The limit, in milliseconds, is optional: when it runs out first, `wait` gives an error of the kind `:timed-out` |
| `cancel` | `(cancel fiber)`: ends the fiber, which leaves whatever it waits for, and gives `nil` |
| `pause` | `(pause)`: lets the other fibers run, and gives `nil` |
| `print-to` | `(print-to stream value ...)`: writes the values to a stream, separated by spaces, and a line break; gives `nil` |

- A sequence is a list or a vector. `rest`, `prepend` and `append` give a sequence of the same type they receive.
- Any value can be a key, and keys are compared as `=` does: `1` and `1.0` are different keys. When `table` receives a key twice, the last value stays.
- A table can hold `nil`, which `get` does not tell from a missing key, but `has?` does.
- The pairs of a table have no guaranteed order, and it changes from one run to the next. Two tables are equal when they have the same keys with equal values.
- `put` on an index that a vector does not have is a fault. `remove` on a missing key gives the same table.
- Adding to the end of a vector is cheap. `prepend` on a vector and `append` on a list copy the whole sequence.
- Arithmetic goes from left to right: integers give an integer, and from the first float on the result is a float.
- An arithmetic result that does not fit in 64 bits, or in a float, is a fault. There is no infinity and no "not a number".
- Dividing by zero is a fault, with integers and floats alike. `/` gives a float even when the division is exact: `(/ 6 3)` is `2.0`.
- `round`, `floor`, `ceiling` and `truncate` give an integer, and an integer as it is. A float whose rounding does not fit in 64 bits is a fault. `float` rounds integers beyond 2^53 to the nearest float.
- `<` compares an integer with a float by their exact values, without rounding.
- `<` orders strings by their code points, without the rules of any language: `"Z"` comes before `"a"`, and `"z"` before `"é"`. Comparing a string with a number is a fault.
- The types are `:nil`, `:boolean`, `:integer`, `:float`, `:string`, `:buffer`, `:symbol`, `:keyword`, `:list`, `:vector`, `:table`, `:error`, `:function`, `:resource`, `:fiber`, `:cell` and `:channel`. Every resource gives `:resource`, streams included.
- `=` compares contents, except for functions, fibers, resources, cells and channels, which are equal only to themselves. Values of different types are never equal: `(= 1 1.0)` and `(= [1] (quote (1)))` are false.

## Errors and faults

An error is a value that a function returns when something goes wrong in a correct program. A fault is a defect in the program and ends it, unless it happens in a supervised fiber, as *Supervised fibers* says below. ADR-014 in *Istle ADRs* explains the difference.

```lisp
(define load-port
  (function (path)
    (let (settings (try (load path)))
      (if (has? settings :port)
        (get settings :port)
        (error :missing-setting "no port" (table :path path))))))
```

- Most core functions only fail with faults. Errors come from libraries, from functions written in Istle, from `string` and from the functions that use a stream.
- An error that nobody receives is a fault: one that is not the last value of a body, or that is at the top level of a file. A `define` keeps its value, so it does not count. To ignore an error on purpose, name it with `let`.
- `try` outside any function turns an error into a fault.
- An error is not a collection: `get` on one is a fault, and `error-data` gives the table to read.
- An error counts as true, and two errors are equal when their kinds, messages and contexts are.
- An error is written the way it is created: `(error :not-found "no such file")`.
- The kind says what went wrong, not where: `:not-found`, never `:load-failed-in-settings`.

`fault` is for a function that receives what it cannot work with. In a module, the message points to the program, which made the mistake:

```text
main.ist:3:1: half: expected an integer
```

- In a module, `fault` points to the call that came from outside the module, and leaves out of the list the calls inside it. In a program, or when no call from outside is in progress, as in a fiber that the module started, it points to itself. A function of the program that a module calls belongs to the program.
- `(fault message :here)` always points to itself, with every call, for a module that finds a defect of its own.
- `assert`, of the prelude, states what the code around it takes for granted.

The message of a fault starts with where it happened, then lists the calls of functions still in progress, from the innermost one outwards:

```text
main.ist:3:23: +: expected a number, got a string
  in inner, called at main.ist:5:28
  in middle, called at main.ist:6:27
  in function, called at main.ist:9:5
```

- A function is named by the first `define` that gave it a name, and a function without one by `function`.
- A call in tail position replaces its caller (ADR-012), so the caller is not in the list.
- Functions of libraries, including those written in Istle such as `map`, are not in the list. A function of the program that one of them calls is, with the position of the call in the program.
- A list of more than 20 calls keeps the 10 innermost and the 10 outermost, with a line that counts the others: `  ... 99980 more`.

## Macros

A macro receives code and gives the code to run in its place. This is how the prelude defines `unless`:

```lisp
(use standard-streams print)

(define unless
  (macro (condition (rest body))
    (template
      (if (unquote condition)
        nil
        (do (unquote-splicing body))))))

(define names ["Ada" "Grace"])

(unless (empty? names)
  (print "first:" (first names))
  (print "done"))
```

```output
first: Ada
done
```

- A macro is called like a function and accepts the same parameters, but is not a value: `(list unless)` is a fault, and the `define` that creates it gives `nil`.
- A macro, and any function it calls, must be defined in an earlier expression at the top level. Giving the name of a macro another value does not change the functions already defined.
- A local name hides a macro with the same name.
- A template is ordinary code: it can be used in functions too, and a macro can make its code without one.
- The names that a template binds with `let`, `loop`, `match` and `function`, in patterns too, become unique, everywhere in the template except inside `quote`. Names given by `define` and names that come through gaps stay as they are.
- To give the caller a name on purpose, put it in a gap: `(let ((unquote (quote it)) 1) ...)`.
- Names that another macro binds are not seen by a template that calls it. Use `unique-symbol` for those.
- In the names of a `let`, `unquote-splicing` stands for names along with their values.
- A unique symbol is written with a number, `value.1`. No source text can have that name.
- To refuse its arguments, a macro gives an error: `(error :invalid-form "expected pairs")`. It becomes a fault at the call.
- A fault in code that a macro made points to the call: `main.ist:10:3: in macro unless: ...`. Code that the caller wrote keeps its own position.

## Modules

A program can be split into files. `geometry.ist` offers two names and keeps a third to itself:

```lisp
(export area perimeter)

(define square (function (x) (* x x)))
(define area (function (side) (square side)))
(define perimeter (function (side) (* 4 side)))
```

`main.ist`, in the same directory, brings in what it needs:

```lisp
(use "geometry" area)

(print (area 3))
```

- The path is relative to the directory of the file that contains the `use`, without `.ist`: `(use "shapes/circle" radius)`. In the REPL it is relative to the current directory.
- Bringing in a name that is already defined is a fault, and so is asking for one that the module does not export.
- The names of a module are its own, unless they are globals of the core or of the prelude that it does not define. A module can define `map` without changing the one of other files.
- A module declares the libraries that it uses, whatever the file that uses the module declares.
- A module runs once, the first time it is used. Modules that use each other in a cycle are a fault.
- An exported macro can call the private functions of its module.
- Names that a module brings in are private to it, and it cannot export them.
- ADR-027 in *Istle ADRs* explains the rest.

`source-path` gives the path of any other file that a module brings, such as a style or a template, wherever the program runs:

```lisp
(use files)

(define style (read-all (files/open (source-path "style.css"))))
```

- The path is a string in the source, not a value that the program computes, and `..` works as in `use`. It can be that of a directory: `(string (source-path "pages") "/" name)`.
- It only gives the path, and does not look whether the file is there.
- In a template, it is from the source that has the template, not from the one that calls the macro.

## Projects and packages

A project is a directory with a file `project.ist`, which says what the project is and which packages it uses. A package is a project that another one uses. Without packages, a program needs no project.

```lisp
(table :name "blog"
       :istle "0.1.0"
       :modules ["posts" "feeds/atom"]
       :packages (table "web-framework" (table :directory "../web-framework")))
```

| Key | Meaning |
| --- | --- |
| `:name` | The name of the project, with lowercase letters, digits and hyphens, that starts with a letter. The only key that every project needs |
| `:istle` | The lowest version of Istle that the project needs, as *Versions* says |
| `:modules` | The modules that other projects can use besides the main one, by their paths from the directory of the project, without `.ist` |
| `:packages` | The packages that the project uses, by their names. Each has a table with its `:directory`, from that of the project, or with its `:repository` and its `:version`, as *Packages from repositories* says |

A file of the project then uses the package by its name, wherever the file and the package are:

```lisp
(use (package web-framework) handler-of page)
(use (package web-framework "html") html-of)
```

- The first form loads the main module, which has the name of the package: `web-framework.ist` in its directory. The second loads one of its `:modules`.
- The project of a file is that of the nearest `project.ist`, in its directory or above. So the modules of a package use the packages of their own project, and not those of the program.
- `project.ist` is data: nothing in it runs. A key that a project does not have is a fault.
- The name that a project gives to a package has to be the one in the `project.ist` of the package. A program cannot use two packages with the same name, from two directories.
- Inside a project, files use each other by their paths, with `(use "posts" ...)`.
- In a project, `istle check`, `istle lint` and `istle test` without files take all of its files, from any directory inside it. Those in a directory with a `project.ist` of its own are left out.
- In a package, `use` and `source-path` cannot name a file outside its directory.
- `istle check` also takes a `project.ist`, and looks for the modules and the packages that it names.
- Isolated code has no packages, as it has no modules.
- ADR-090 in *Istle ADRs* explains the rest.

### Packages from repositories

A package can also come from a repository of Git, by its version:

```lisp
(table :name "blog"
       :packages (table "web-framework" (table :repository "https://example.com/web-framework"
                                               :version "1.4.2")))
```

`istle packages`, in any directory of the project, gets it and those that it asks for in turn:

| Command | What it does |
| --- | --- |
| `istle packages fetch` | Gets the packages that are missing, and checks those that are there. With `--locked`, fails if `project-lock.ist` would change |
| `istle packages add repository [version]` | Adds a package, or changes its version. Without a version, takes the highest one |
| `istle packages update [name ...]` | Takes the highest compatible version of these packages of the project, or of all of them |
| `istle packages remove name` | Takes a package out, with those that nothing else asks for |

- The version `1.4.2` is the tag `v1.4.2` of the repository, whose root has the `project.ist` of the package. Versions always have three numbers.
- The address is `https://host/path`, `ssh://host/path`, `user@host:path` or `file:///path`. An `https` one cannot have a user or a password, which Git keeps elsewhere.
- When the project and its packages ask for different versions of a package, the highest of those takes the place of the others. They have to be compatible: with the same first number, or the same first two when the first one is 0. To go to one that is not, use `add` with the version.
- A `:directory` in the project of the program takes the place of the repository of that package for every other one, which helps to work on both.
- The packages go to `.packages/`, which is not for Git, and `project-lock.ist` says exactly which ones they are. Keep it in Git, so that everybody gets the same content, and use `fetch --locked` in CI. Only the one of the program counts, not those of its packages.
- Running a program never uses the network. When `.packages/` does not have what `project-lock.ist` says, `use` is a fault that says to run `istle packages fetch`, which uses the network only for what is missing.
- A tag that was moved to another commit, and files that are not those of the digest in `project-lock.ist`, are refused. So is a package that somebody changed in `.packages/`: to work on one, use a `:directory`.
- Nothing in a package runs when it is fetched. One with symbolic links, submodules, paths that leave its directory or names that differ only in the case of their letters is refused. Once a program uses it, its code can do whatever the program can.
- The commands need `git`. The exit status is 0, 1 after a failure, which leaves the project as it was, or 2 for a wrong command line.
- ADR-092 in *Istle ADRs* explains the rest.

## Names of libraries

What is not in the core comes from the standard library, which is a set of libraries. Every program has all of them, with the version of the language, and there is nothing to install. Each library has names of its own, which start with its name and a slash, and a file declares with `use` each one whose names it writes:

```lisp
(use json)
(use standard-streams print)
(use text)

(print (json/of [1 2 3]))
(print (text/upper-case "istle"))
```

```output
[1,2,3]
ISTLE
```

- After `(use text)`, the names of the library are written whole: `text/slice`. Names listed after it can also be written alone: `(use text slice trim)` brings in `slice` and `trim`. There is no form that brings in every name.
- Writing `text/slice` without the `use` is a fault, `text/slice needs (use text) before it`, even in code that never runs. `istle check` shows it once for each library.
- Each file declares its own libraries, and so does the code that `isolation/evaluate` receives. A `use` can come again, and starts nothing: the libraries are there from the start, and only isolated code can have fewer of them.
- A name that is already defined cannot be brought in: `(use sequences range)` is a fault after `(define range 1)`. Two libraries can have the same name, such as `files/open` and `websockets/open`, since the prefix tells them apart.
- No file can define a name with the prefix of a library.
- Quoted code is data, so it can write any name.
- `(use text)`, without quotes, is a library, and `(use "text")` a module: the file `text.ist`.
- ADR-073 in *Istle ADRs* explains the rest.

This is the usual way to write it: `(use standard-streams print)`, with `print` alone since nearly every program calls it, and the other libraries without names, so that each call tells where its function comes from.

## Prelude

The `prelude` library adds these names, which are written in Istle. ADR-018 in *Istle ADRs* explains how.

| Name | Meaning |
| --- | --- |
| `or` | `(or expression ...)`: the first value that counts as true, otherwise the last one; `nil` without expressions |
| `and` | `(and expression ...)`: the first value that counts as false, otherwise the last one; `true` without expressions |
| `when` | `(when condition body...)`: evaluates the body if the condition is true, otherwise gives `nil` |
| `unless` | `(unless condition body...)`: evaluates the body if the condition is false, otherwise gives `nil` |
| `assert` | `(assert condition message)`: a fault if the condition gives `false`, `nil` or an error, otherwise gives `nil`. The message, a string, is optional, and defaults to one with the code of the condition |
| `not` | Whether a value counts as false |
| `>` `<=` `>=` | Compare two numbers or two strings, as `<` does |
| `map` | `(map function sequence)`: a new sequence with what the function gives for each element |
| `filter` | `(filter function sequence)`: a new sequence with the elements for which the function gives true |
| `reduce` | `(reduce function initial sequence)`: calls the function with the result so far and each element, and gives the last result |
| `each` | `(each function sequence)`: calls the function with each element, and gives `nil` |
| `read-all` | `(read-all stream)`: a buffer with all the bytes until the end of the stream |
| `write-all` | `(write-all stream buffer)`: writes the whole buffer, and gives `nil` |

```lisp
(use standard-streams print)

(define total
  (function (prices)
    (reduce + 0 (filter (function (price) (> price 0)) prices))))

(print (total [3 -1 4]))
```

```output
7
```

An assertion says what must be true at that point of a program:

```lisp
(use standard-streams print)

(define share
  (function (total people)
    (assert (> people 0) "nobody to share with")
    (quotient total people)))

(print (share 12 4))
```

```output
3
```

Without the message, a condition that is not met shows its code, and a comparison also shows the two values: `main.ist:3:5: in macro assert: assertion failed: (> people 0): got -1 and 0`.

- `or`, `and`, `when`, `unless` and `assert` are macros, and the others are functions. `or` and `and` evaluate nothing after the expression that decides.
- The last expression of `or`, `and`, `when` and `unless` is in tail position.
- `assert` points to itself, in a module too, and lists the calls that led to it. It cannot be turned off, and evaluates its message only when it fails. It uses the `text` library; the rest of the prelude does not.
- The comparisons that show their values are `=`, `<`, `>`, `<=` and `>=` with two arguments. Each side is evaluated once.
- An error counts as true for `or`, `and`, `when` and `unless`, as it does for `if`. Use `try` to propagate it: `(and (try (load path)) 1)`.
- `map` and `filter` give a sequence of the same type they receive.
- The functions on sequences stop at the first error that the function they call gives, and give that error.
- They accept only lists and vectors. For a table, use `keys` or `values`.
- A fault caused by a wrong argument points to the call in the program.
- A program that defines `reduce` does not change `map`, `filter`, `each` and `read-all`, which use the original.
- `read-all` and `write-all` pause the fiber as `read` and `write` do, and stop at the first error, which they give. They do not close the stream.

## Sequences

The `sequences` library adds these functions, which are written in Istle and use the prelude.

| Name | Meaning |
| --- | --- |
| `sequences/sort` | `(sequences/sort function sequence)`: the elements in order, where the function says whether the first of two comes before the second |
| `sequences/sort-by` | `(sequences/sort-by key function sequence)`: the elements in the order of their keys, where the first function gives the key of an element, and the second says whether the first of two keys comes before the second |
| `sequences/reverse` | `(sequences/reverse sequence)`: the elements from the last to the first |
| `sequences/concatenate` | `(sequences/concatenate sequence ...)`: the elements of one or more sequences, one sequence after the other |
| `sequences/take` | `(sequences/take count sequence)`: the first elements, as many as the count |
| `sequences/drop` | `(sequences/drop count sequence)`: the elements left without the first ones, as many as the count |
| `sequences/range` | `(sequences/range start end)`: a vector with the integers from the start up to the end, without the end |
| `sequences/sum` | `(sequences/sum sequence)`: the sum of the numbers, 0 when there are none |
| `sequences/minimum` `sequences/maximum` | `(sequences/minimum sequence)`: the smallest or the largest element, comparing numbers or strings as `<` does; `nil` when there are none |
| `sequences/reduce-by` | `(sequences/reduce-by key function initial sequence results)`: a table with a result for each key, where the first function gives the key of an element. Each result is what `reduce` would give for the elements with that key |
| `sequences/group-by` | `(sequences/group-by key sequence results)`: a table with a vector of the elements that have each key, in their order |
| `sequences/count-by` | `(sequences/count-by key sequence results)`: a table with how many elements have each key |

```lisp
(use sequences)
(use standard-streams print)

(define three-cheapest
  (function (prices)
    (sequences/take 3 (sequences/sort < prices))))

(print (three-cheapest [5 1 4 2 3]))
```

```output
[1 2 3]
```

The functions by key take the elements in one pass. Given the results so far, a table, at the end, they go on from them, so a program can take one batch at a time:

```lisp
(use sequences)
(use standard-streams print)

(define city (function (sale) (get sale :city)))
(define add (function (total sale) (+ total (get sale :amount))))

(define monday [(table :city "Lima" :amount 10) (table :city "Oslo" :amount 5)])
(define tuesday [(table :city "Lima" :amount 7)])

(define totals (sequences/reduce-by city add 0 monday))
(define totals (sequences/reduce-by city add 0 tuesday totals))

(print (get totals "Lima") (get totals "Oslo"))
(print (sequences/sum (values totals)) (sequences/maximum (values totals)))
(print (get (sequences/count-by city tuesday (sequences/count-by city monday)) "Lima"))
```

```output
17 5
22 17
2
```

- `sequences/sort`, `sequences/reverse`, `sequences/concatenate`, `sequences/take` and `sequences/drop` give a sequence of the same type they receive, and `sequences/range` always gives a vector. `sequences/concatenate` follows the type of the first.
- `sequences/sort` keeps the order of elements when neither comes before the other, as long as the function says false for equal ones: use `<` and `>`, not `<=` and `>=`.
- `sequences/sort` stops at the first error that the function gives, and gives that error.
- `sequences/sort-by` does both as `sequences/sort` does, and calls the function of the key once for each element: `(sequences/sort-by age < people)`. It stops at the first error of either function.
- When there are fewer elements than the count, `sequences/take` gives all of them and `sequences/drop` an empty sequence. A count of zero or less stands for no elements.
- To add up by key, `sequences/reduce-by` keeps only the results in memory, while `sequences/group-by` keeps every element.
- The functions by key stop at the first error that a function they call gives, and give that error. The initial result is for keys without a result yet, and the table of results that they receive does not change.
- `sequences/range` is empty when the end is not after the start. `(sequences/range 0 (length names))` gives the indexes of a sequence.

### Tables

The `sequences` library also has functions for the pairs of a table:

| Name | Meaning |
| --- | --- |
| `sequences/pairs` | `(sequences/pairs table)`: a vector with a `[key value]` for each key |
| `sequences/table-from-pairs` | `(sequences/table-from-pairs pairs)`: a table from a sequence of `[key value]` |
| `sequences/map-values` | `(sequences/map-values function table)`: a table with the same keys and what the function gives for each value |

`map`, `filter`, `reduce` and `sequences/sort` take sequences and not tables, so `sequences/pairs` comes before them, and `sequences/table-from-pairs` after them when the result is a table:

```lisp
(use sequences)
(use standard-streams print)

(define stock (table "pears" 4 "apples" 10 "plums" 0))
(define in-stock? (function ([product count]) (> count 0)))
(define left (sequences/table-from-pairs (filter in-stock? (sequences/pairs stock))))

(print (length left) (has? left "plums"))
(print (sequences/sort-by first < (sequences/pairs (sequences/map-values (function (count) (* count 2)) left))))
```

```output
2 false
[["apples" 20] ["pears" 8]]
```

- `sequences/pairs` gives the pairs in no guaranteed order, as `keys` does.
- `sequences/table-from-pairs` accepts lists and vectors of exactly two elements, and anything else is a fault. When a key repeats, the last value stays, as in `table`.
- `sequences/map-values` stops at the first error that the function gives, and gives that error.

### Nested collections

And functions for a value inside collections that are inside others. A path is a list or a vector with the key or the index to take at each level:

| Name | Meaning |
| --- | --- |
| `sequences/get-in` | `(sequences/get-in collection path)`: the value at the end of the path, or `nil` where one is missing |
| `sequences/put-in` | `(sequences/put-in collection path value)`: the collection with the value at the end of the path replaced |
| `sequences/update-in` | `(sequences/update-in collection path function)`: the same, with what the function gives for the value that is there |
| `sequences/update` | `(sequences/update collection key function)`: the same, for a single key |

```lisp
(use sequences)
(use standard-streams print)

(define order (table :customer (table :name "Ada" :visits [1 2])))
(define increment (function (number) (+ number 1)))

(print (sequences/get-in order [:customer :visits 0]) (sequences/get-in order [:shop :city]))
(print (sequences/get-in (sequences/update-in order [:customer :visits 1] increment) [:customer :visits]))
(print (sequences/put-in (table) [:shop :city] "Lima"))
(print (sequences/update (table :count 1) :count increment))
```

```output
1 nil
[1 3]
(table :shop (table :city "Lima"))
(table :count 2)
```

- Where a key is missing, or its value is `nil`, `sequences/get-in` gives `nil`, and `sequences/put-in`, `sequences/update-in` and `sequences/update` make a table. The collection itself can be `nil` too.
- The function of `sequences/update` and `sequences/update-in` receives `nil` for a value that is missing. An error that it gives is the result, and is not kept in the collection. `sequences/put-in` keeps any value, even an error.
- An empty path stands for the collection itself: `sequences/get-in` gives it, `sequences/put-in` gives the value, and `sequences/update-in` what the function gives for it.
- Each level follows `get` and `put`: another value on the way, such as a number or an error, is a fault, and so is putting in a list or on an index that a vector does not have.
- `sequences/get-in` makes a path at each call and goes through it, so it takes about three times as long as a `get` inside another. It matters only in code that runs for every element of something large.

## Buffers and streams

`write` may take only a part of a buffer, so a program writes what is left until there is nothing. `write-all`, in the prelude, does that:

```lisp
(define write-all
  (function (stream bytes)
    (let (left (try (write stream bytes)))
      (if (empty? left) nil (write-all stream left)))))
```

- A buffer is not a sequence: `first` and `rest` do not accept one. `get` gives a byte as an integer.
- A buffer is written the way it is created: `(buffer "text")`, or `(buffer 255 0)` when its bytes are not valid UTF-8. It is never equal to a string.
- `string` gives an error of the kind `:invalid-text` when the bytes are not valid UTF-8. A character can be split between two buffers, so join them first.
- `read`, `write`, `close`, `print-to` and `standard-streams/print` can give an error. Its kind comes from the stream.
- When a stream is not ready, these functions pause the fiber until it is. With no other fiber, the program just waits.
- Closing a closed stream does nothing. Reading from one or writing to one is a fault, and so is using a stream in a direction it does not have.
- `print` writes strings as they are, and everything else as in source code, including strings inside lists.
- To write a line somewhere other than the standard output, use `print-to` with the stream.
- When `print` gives an error, part of the line may already be written.
- When a stream takes only a part of a line, another fiber may print in the middle of it.
- Closing a stream that another fiber is waiting for is a fault in that fiber.
- A stream, like any other resource, is written as its type, `<standard-input>`, and is equal only to itself.

## Files

The `files` library adds these functions.

| Name | Meaning |
| --- | --- |
| `files/open` | `(files/open path mode)`: opens a file as a stream. The mode is `:read`, `:write`, `:append`, `:create` or `:update`, and `:read` when it is left out |
| `files/delete` | `(files/delete path)`: deletes a file and gives `nil` |
| `files/exists?` | `(files/exists? path)`: whether there is a file at the path |
| `files/list-directory` | `(files/list-directory path)`: a vector with the names in a directory, sorted by their bytes, without `.` and `..` |
| `files/create-directory` | `(files/create-directory path)`: creates a directory, whose parent must exist, and gives `nil` |
| `files/create-directories` | `(files/create-directories path)`: creates a directory and those above it that are missing, and gives `nil`, also when it is already there |
| `files/delete-directory` | `(files/delete-directory path)`: deletes an empty directory and gives `nil` |
| `files/delete-tree` | `(files/delete-tree path)`: deletes a directory with everything inside, without following symbolic links, and gives `nil` |
| `files/rename` | `(files/rename from to)`: gives a file or a directory another path, in the same file system, replacing a file that is there, and gives `nil` |
| `files/details` | `(files/details path)`: a table with the `:kind` of a file, `:file`, `:directory` or `:other`, its `:size` in bytes and when it last `:modified`, in milliseconds since the start of 1970. `(files/details path :itself)` describes a symbolic link, of the kind `:symbolic-link`, instead of what it points to |
| `files/read-at` | `(files/read-at file position count)`: a buffer with up to as many bytes as the count, from a position counted in bytes from zero; fewer only at the end of the file, and `nil` when there are none |
| `files/write-at` | `(files/write-at file position buffer)`: writes the whole buffer at a position, and gives `nil` |
| `files/resize` | `(files/resize file size)`: cuts a file to a size in bytes, or fills it with zeros up to it, and gives `nil` |
| `files/persist` | `(files/persist file)`: pauses until everything written to the file so far is on the disk, where it survives a loss of power, and gives `nil` |
| `files/persist-directory` | `(files/persist-directory path)`: pauses until the names in a directory are on the disk, and gives `nil` |
| `files/lock` | `(files/lock file)`: takes the lock of a file, which only one open file can have at a time, and gives `nil` |

```lisp
(define copy
  (function (from to)
    (let (bytes (try (read-all (try (files/open from)))))
      (write-all (try (files/open to :write)) bytes))))

(try (copy (first program-arguments) (get program-arguments 1)))
```

This one writes a file in the current directory and reads it back:

```lisp
(use files)
(use standard-streams print)
(use text)

(try (write-all (try (files/open "note.txt" :write)) (buffer "first line\n")))
(try (write-all (try (files/open "note.txt" :append)) (buffer "second line\n")))
(print (text/split (string (try (read-all (try (files/open "note.txt"))))) "\n"))
(print (get (try (files/details "note.txt")) :size))
(try (files/delete "note.txt"))
(print (files/exists? "note.txt"))
```

```output
["first line" "second line" ""]
23
false
```

This one keeps a log in which every record ends in a new line. It drops the last record, cut short by a loss of power, and adds another that will survive one (ADR-037):

```lisp
(use files)
(use standard-streams print)
(use text)

(try (write-all (try (files/open "log.txt" :create)) (buffer "first\nsecond\nthi")))

(define whole-records
  (function (bytes)
    (loop (end 0)
      (let (next (text/position-of bytes (buffer "\n") end))
        (if next (again (+ next 1)) end)))))

(let (log (try (files/open "log.txt" :append)))
  (try (files/lock log))
  (try (files/resize log (whole-records (try (read-all (try (files/open "log.txt")))))))
  (try (write-all log (buffer "third\n")))
  (try (files/persist log))
  (try (files/persist-directory ".")))

(print (files/read-at (try (files/open "log.txt")) 6 12))
(try (files/delete "log.txt"))
```

```output
(buffer "second\nthird")
```

A directory with others inside, and its deletion:

```lisp
(use files)
(use standard-streams print)

(try (files/create-directories "site/guide/images"))
(try (write-all (try (files/open "site/guide/start.md" :write)) (buffer "# Start\n")))
(print (files/list-directory "site/guide"))
(print (get (try (files/details "site/guide" :itself)) :kind))

(try (files/delete-tree "site"))
(print (get (error-data (files/details "site")) :kind))
```

```output
["images" "start.md"]
:directory
:not-found
```

- The errors have the kinds `:not-found`, also for a path through something that is not a directory, `:permission-denied`, `:is-directory`, `:already-exists`, `:not-empty` and `:invalid-path`, for a path with a null byte. Anything else gives a kind named after what failed, such as `:open-failed` or `:rename-failed`. Their context has the `:path`.
- `files/create-directories` and `files/delete-tree` also give `:not-directory`, when something that is not a directory is where one has to be. The `:path` is then that of what is in the way, and in any other failure that of what could not be created or deleted.
- `files/details` follows symbolic links, so it describes what one points to, and gives `:not-found` for one that leads nowhere. With `:itself` it follows none in the last part of the path, so it tells whether there is one. The other functions follow them too, except `files/delete`, `files/delete-directory`, `files/rename` and `files/delete-tree`.
- A name in a directory that is not valid UTF-8 gives `:invalid-text` in `files/list-directory`.
- `files/create-directories` counts a symbolic link to a directory as one. What it created before a failure stays.
- `files/delete-tree` deletes a symbolic link inside the tree, and never what it points to, also when another program puts one there meanwhile. When the path itself is a symbolic link, it gives `:not-directory` and deletes nothing: `files/delete` deletes the link. A path that is empty, `/`, or ends in `.` or `..` gives `:invalid-path`.
- `files/delete-tree` stops at the first failure, and what it deleted before is gone. Calling it again goes on. It also stops at a directory of another file system, such as a disk mounted inside the tree, and at one that another program moved elsewhere. What another program deletes first counts as deleted.
- `files/delete-tree` lets the other fibers run every few milliseconds, and takes a step for each file and directory. Cancelling its fiber stops it, with the rest of the tree in place.
- `files/delete-tree` cannot know that another program moves a directory out of the tree while it deletes what is inside, and then goes on in that directory. A directory of the same file system that is mounted inside the tree, as Linux allows, is part of it.
- `:write` creates the file, or removes what it had. `:append` creates it if needed and writes at the end. `:create` creates it to write, and gives `:already-exists` if it is there. `:update` opens a file that is there to read and write from its start, and removes nothing. Any other mode is a fault.
- A path is a string. When it is relative, it starts at the directory where the program was run, not at that of its source.
- A file is closed when nothing refers to it anymore. Use `close` to do it earlier, or to see an error of closing.
- The streams of files give `:read-failed`, `:write-failed` and `:close-failed`, with the `:path` in their context too.
- `files/exists?` never gives an error, which would count as true. It gives false for directories and for what cannot be reached. The file can be gone right after it, so prefer to open the file and handle `:not-found`.
- `files/read-at`, `files/write-at` and `files/resize` do not move the place where `read` and `write` go on. `files/write-at` can write past the end, which leaves zeros between. They fault when the mode does not allow them, and so does `files/write-at` on a file open with `:append`, which only grows at its end.
- `files/persist` holds back only the fiber that calls it. Fibers that call it at once on the same open file share their trips to the disk, so many small writes cost little more than one. It covers what `write` and `files/write-at` already took, not what another fiber writes later.
- When `files/persist` gives `:persist-failed` because the disk failed, some of what was written may be lost, and every later call on that open file gives the same error. Open the file again and check what it has.
- A new, renamed or deleted file survives a loss of power only after `files/persist-directory` on its directory.
- `files/lock` never waits: when another open file has the lock, in this program or in another, it gives `:already-locked`. The lock ends when the file is closed or the program ends. It only keeps out those that ask for it too, and some network file systems do not support it.
- A file is written `<file>`.

## Fibers

This program copies in both directions at once, with `write-all` from the prelude:

```lisp
(define copy
  (function (from to)
    (let (bytes (try (read from)))
      (if bytes
        (do (try (write-all to bytes)) (copy from to))
        nil))))

(let (upload (start copy standard-streams/input connection)
      download (start copy connection standard-streams/output))
  (list (wait upload) (wait download)))
```

- `start` does not run the fiber at once: the caller goes on until it pauses. Then fibers run in the order in which they became ready.
- A fiber pauses when it waits for another one, for a stream or for the network, and when it calls `pause` or `clock/sleep`. A long computation without any of these holds back all the others.
- Several fibers can wait for the same one, even after it ended.
- `start` takes functions, not macros. A wrong number of arguments is a fault at the `start`.
- The program ends when all its fibers have ended. A REPL session ends them.
- An error that ends a fiber is its value, and `wait` gives it. If nobody can receive it anymore, or if nobody did when the program ends, it is a fault, which points to the `start`.
- A fault in any fiber ends the program, unless it was started with `start-supervised`. In the REPL, it ends that fiber and the current input. Waiting for that fiber later is a fault too.
- Fibers that wait for each other, with nothing else to run, are a fault.
- A fiber is written `<fiber>`.

This function gives up on a fiber that takes too long, as one that reads from a stream that never answers (ADR-035):

```lisp
(use clock)
(use standard-streams print)

(define within
  (function (milliseconds fiber)
    (let (outcome (wait fiber milliseconds))
      (when (error? outcome) (cancel fiber))
      outcome)))

(print (within 1000 (start (function () (do (clock/sleep 10) :quick)))))
(print (get (error-data (within 20 (start receive (channel)))) :kind))
```

```output
:quick
:timed-out
```

- When the limit runs out, the fiber goes on: only `cancel` ends it. A limit of 0 only checks whether it has ended, without pausing. A negative limit is a fault, and so is a limit other than 0 when there is no event loop, which keeps the time.
- A cancelled fiber leaves what it waits for: a stream, the network, the clock, a channel or another fiber. A value that it was sending and nobody took leaves the channel. What it was doing is dropped, so a stream that only it referred to is closed as any other. The fibers that it started go on.
- The value of a cancelled fiber is an error of the kind `:cancelled`, which `wait` gives. Nobody has to receive it.
- Cancelling a fiber that has ended does nothing. A fiber that cancels itself is a fault.
- A fiber that runs inside a function of a library, which runs the others meanwhile, is cancelled once that function returns and the fiber pauses.

### Supervised fibers

`start-supervised` starts a fiber whose faults do not end the program (ADR-084). Whoever waits for it receives an error in place of its value:

```lisp
(use standard-streams print)

(define average
  (function (numbers) (/ (reduce + 0 numbers) (length numbers))))

(define report-of
  (function (numbers) (string "average: " (average numbers))))

(let (result (wait (start-supervised report-of [])))
  (when (error? result)
    (print (get (error-data result) :kind))
    (print-to standard-streams/error (get (get (error-data result) :context) :report))))
(print "the program goes on")
```

It prints `:faulted` and `the program goes on`, and writes the report to the standard error:

```text
main.ist:4:23: /: division by zero
  in average, called at main.ist:7:43
  in report-of, called at main.ist:9:20
```

- The error has the kind `:faulted`, the message of the fault with its place, and in its context the `:report`: the same message followed by the calls that led to it.
- When the fiber gives a value or an error of its own, `wait` gives it, as with `start`.
- What the fiber held is released, as when it is cancelled: a file that only it referred to is closed, and its transaction is undone. What it changed before stays, such as cells and files.
- An error that nobody receives is still a fault, which ends the program. To go on whatever happens, name what `wait` gives, with `let`.
- Only the fault of that fiber is kept. The fibers that it starts with `start` end the program if they fault, so start them with `start-supervised` too, and pass on what happens with `(try (wait fiber))`.
- Going past a limit of memory, steps or time ends the program all the same, and so do fibers that all wait for each other. Too many nested calls end only the fiber.

## State and channels

These functions belong to the core (ADR-025).

| Name | Meaning |
| --- | --- |
| `cell` | `(cell value)`: a new cell that holds the value |
| `cell-value` | `(cell-value cell)`: the value that the cell holds |
| `set-cell` | `(set-cell cell value)`: makes the cell hold the value, and gives it |
| `channel` | `(channel)` or `(channel capacity)`: a new channel, without room or with room for that many values |
| `send` | `(send channel value limit)`: sends the value, pausing until a fiber receives it or the channel has room; gives `nil`. The limit, in milliseconds, is optional |
| `receive` | `(receive channel limit)`: pauses until there is a value, and gives it. The limit, in milliseconds, is optional |
| `receive-any` | `(receive-any channels limit)`: receives from the first channel of a list or a vector that has a value, pausing until one does, and gives a vector with the channel and the value. The limit, in milliseconds, is optional |

This program counts what a worker receives, until the channel closes:

```lisp
(use sequences)
(use standard-streams print)

(define count-all
  (function (jobs total)
    (loop ()
      (if (error? (receive jobs))
        (cell-value total)
        (do (set-cell total (+ (cell-value total) 1)) (again))))))

(let (jobs (channel 10)
      total (cell 0)
      worker (start count-all jobs total))
  (each (function (job) (send jobs job)) (sequences/range 0 100))
  (close jobs)
  (print (wait worker)))
```

```output
100
```

- A cell and a channel are equal only to themselves, and are written `<cell>` and `<channel>`.
- The value in a cell never changes: `set-cell` replaces it with another.
- A fiber can pause between `cell-value` and `set-cell`, and another one can change the cell meanwhile. Code that pauses there loses that change.
- A cell or a channel that holds itself, even through other values, is never freed until the program ends.
- The capacity is an integer from 0 on. `(channel)` is `(channel 0)`: each `send` waits for a `receive`.
- Values come out in the order in which they were sent. Fibers that wait to send or to receive go on in the order in which they started waiting.
- `close` closes a channel too, and closing it again does nothing. The values that it holds can still be received, and after them `receive` gives an error of the kind `:closed`.
- Sending to a closed channel is a fault, and so is a `send` that still waits when the channel closes.
- Fibers that all wait for channels, with nothing else to run, are a fault.
- When a limit runs out, `send`, `receive` and `receive-any` give an error of the kind `:timed-out`, and a value that was not received leaves the channel. A limit of 0 only tries, without pausing: `send` to a channel without room then works only if a fiber already waits to receive. A negative limit is a fault, and so is one above 0 that would have to wait when there is no event loop, which keeps the time.
- A value goes to the fiber that has waited the longest. If that fiber is cancelled before it goes on, the next one receives the value.

This worker (ADR-039) takes jobs until another channel closes, and notices when none comes for a while:

```lisp
(use clock)
(use standard-streams print)

(define work
  (function (jobs stop)
    (loop (done [])
      (let (received (receive-any [stop jobs] 20))
        (if (error? received)
          (do (print "nothing to do") (again done))
          (if (= (get received 0) stop)
            done
            (again (append done (get received 1)))))))))

(let (jobs (channel)
      stop (channel)
      worker (start work jobs stop))
  (send jobs :first)
  (send jobs :second)
  (clock/sleep 30)
  (close stop)
  (print (wait worker)))
```

```output
nothing to do
[:first :second]
```

- When several channels have something, the first one in the sequence wins, so put first the one that matters most. One that always has values keeps those after it waiting.
- For `receive-any`, a closed channel without values has something to give: an error of the kind `:closed`, in the vector along with the channel. `try` does not see an error there, so check the value with `error?`. When the limit runs out, the error comes by itself.
- An empty sequence is a fault.

## Time

The `clock` library adds these functions. They count time in milliseconds, as integers.

| Name | Meaning |
| --- | --- |
| `clock/sleep` | `(clock/sleep milliseconds)`: pauses the fiber for this long, and gives `nil` |
| `clock/every` | `(clock/every milliseconds action)`: calls the action, a function without arguments, each time that this long passes, until it gives an error, and gives that error |
| `clock/running-time` | `(clock/running-time)`: the time since the program started. It never goes back |
| `clock/current-time` | `(clock/current-time)`: the time since the start of 1970, in UTC |

```lisp
(use clock)
(use standard-streams print)

(define ticks (channel))
(define ticking (start clock/every 10 (function () (send ticks :tick))))

(print (receive ticks) (receive ticks))
(cancel ticking)
```

```output
:tick :tick
```

- `clock/sleep` lets the other fibers run. It never ends early, but ends late if another fiber takes long to pause.
- `clock/every` runs in the fiber that calls it, so `start` it to go on with something else, and `cancel` that fiber to end it. The first call comes after one interval; to act at once too, call the action before.
- The times of `clock/every` are counted from its start, so they never drift. Those that pass while the action runs are skipped. The interval is an integer from 1 on.
- For `clock/sleep`, zero or less does not wait, nor lets others run. `(clock/sleep (- deadline (clock/running-time)))` is right even when the deadline has passed.
- Use `clock/running-time` to measure how long something takes. `clock/current-time` can jump, forwards or backwards, when the clock of the system is adjusted.
- The program ends only after the fibers that sleep have ended.

## Memory

The `memory` library tells what a program keeps in memory, to find what grows in one that runs for long. ADR-088 in *Istle ADRs* explains its choices.

| Name | Meaning |
| --- | --- |
| `memory/statistics` | `(memory/statistics)`: a table with the bytes `:in-use`, how many objects of each type are `:living`, and the `:objects` and `:bytes` that the `:pools` keep for later |
| `memory/cells` | `(memory/cells)`: a vector with a table for each line that made cells which still exist, those that keep the most first: its `:source` and `:line`, the `:count` of cells, and the `:bytes` of them and of what they keep |

Looking at the cells twice shows which one grows:

```lisp
(use memory)
(use standard-streams print)

(define requests (cell 0))
(define sessions (cell []))

(define handle
  (function (name)
    (do
      (set-cell requests (+ (cell-value requests) 1))
      (set-cell sessions (append (cell-value sessions) (table :name name))))))

(define bytes-by-line
  (function ()
    (reduce (function (lines place) (put lines (get place :line) (get place :bytes)))
            (table)
            (memory/cells))))

(define before (bytes-by-line))
(loop (i 0) (when (< i 1000) (handle "someone") (again (+ i 1))))
(define after (bytes-by-line))

(print "these lines grew:"
       (filter (function (line) (> (get after line) (get before line))) (keys before)))
```

```output
these lines grew: [5]
```

- **`:in-use`** is what the limit of memory counts, as *What the limits count* says, and does not include the pools. The pools hold freed objects that the next ones of the same size use again, so they are not a leak. The system still counts them as memory of the process.
- **`:living`** has a number for each of `:string`, `:list`, `:vector`, `:table`, `:function`, `:resource`, `:fiber`, `:cell`, `:channel`, `:frame` and `:code`. Buffers count as strings. A list counts once for each of its elements, and errors and source code are made of lists too. A frame holds the names of a call that a function made inside it can still use, and code is what the program compiled to. The functions and names of the libraries are in the numbers, so compare two moments instead of reading one.
- **`:bytes`** counts each value once for each line, even if several of its cells share it. What cells of two lines share counts in both. Another cell, a channel or a fiber inside a cell is not part of what it keeps, nor is the code of a function, but what a function keeps from around it is.
- **`:source` and `:line`** are where `cell` was called, so cells made by the same function are together. They are `nil` for cells that a library made while no line of the program was calling it.
- `memory/statistics` takes the same short time however much there is. `memory/cells` walks through everything that cells keep, one step for each object, and no other fiber runs meanwhile.
- `istle profile` shows both when a program ends, as *Profiling* says.

## Networking

The `networking` library adds these functions, for connections over TCP. *Unix sockets* and *Datagrams*, below, have the others.

| Name | Meaning |
| --- | --- |
| `networking/connect` | `(networking/connect host port limit)`: connects to a server, and gives the connection, a stream that reads and writes |
| `networking/listen` | `(networking/listen host port limit)`: starts to receive connections at an address of this machine, and gives a listener |
| `networking/accept` | `(networking/accept listener)`: the next connection, for which it pauses the fiber; `nil` once the listener is closed |
| `networking/listening-port` | `(networking/listening-port listener)`: the port where a listener receives connections, or a datagram socket its datagrams |
| `networking/host-addresses` | `(networking/host-addresses host)`: a vector with the addresses of a host, as numbers, each once |
| `networking/remote-address` | `(networking/remote-address connection)`: a table with the `:address`, as numbers, and the `:port` of the other side |
| `networking/close-writing` | `(networking/close-writing connection)`: ends the writing side of a connection, so that the other side reads the end, and gives `nil`. Reading goes on |

This server sends back what it receives. Each connection has a fiber of its own:

```lisp
(define echo
  (function (connection)
    (let (bytes (try (read connection)))
      (when bytes
        (try (write-all connection bytes))
        (echo connection)))))

(define serve
  (function (listener)
    (let (connection (try (networking/accept listener)))
      (when connection
        (start (function () (let (outcome (echo connection)) nil)))
        (serve listener)))))

(try (serve (try (networking/listen "127.0.0.1" 8080 60000))))
```

- A host is a string with a name or an address, of IPv4 or IPv6. When a name has several addresses, each one is tried until one works.
- A port goes from 1 to 65535. `networking/listen` also accepts 0, for any port that is free, which `networking/listening-port` tells.
- `networking/listen` on `"127.0.0.1"` receives connections only from this machine, and on `"::"` from any other.
- The limit, in milliseconds, is optional, and without it there is none. `networking/connect` takes at most this long, and then each wait to read from the connection or to write to it does too. For `networking/listen`, it is the limit of the connections that it accepts. `networking/accept` itself waits for as long as it takes.
- Connecting, accepting and looking up a name pause only their own fiber.
- `networking/host-addresses` gives the addresses in the order in which `networking/connect` tries them, and gives an address as it is. Its errors have the `:host` in their context, and are of the kind `:not-found`, or `:lookup-failed` for anything else.
- `read` gives `nil` when the other side has closed the connection.
- `close` on a listener stops it, and the connections that it accepted go on. A connection or a listener is closed when nothing refers to it anymore.
- Closing a connection before reading all that the other side sent can make it lose the end of what was written to it.
- `networking/close-writing` lets the other side know that the request is whole, while the answer can still arrive. Writing after it gives an error of the kind `:connection-closed`. Doing it again, or on a closed connection, does nothing. It works on connections over TCP only, not on TLS.
- An error that ends a fiber is a fault if nobody receives it, and would end the whole server when a client disappears. That is why the example names the `outcome` of `echo`.
- The errors have the `:host` and the `:port` in their context, and these kinds:

| Kind | When |
| --- | --- |
| `:not-found` | No host has this name |
| `:connection-refused` | Nothing receives connections at this port |
| `:unreachable` | There is no way to the host |
| `:timed-out` | The limit ran out, or that of the operating system |
| `:connection-closed` | The other side ended the connection in the middle of reading or writing |
| `:address-in-use` | Another listener has the port |
| `:permission-denied` | The operating system does not allow it, as with some low ports |
| `:connect-failed` `:listen-failed` `:accept-failed` `:read-failed` `:write-failed` `:close-failed` | Anything else |

- A connection is written `<connection>`, and a listener `<listener>`.
- `networking/remote-address` works on a connection that is already closed, and gives what it was when the connection was made.

### Unix sockets

Programs of the same machine can connect at the path of a file, in place of a host and a port. ADR-072 in *Istle ADRs* explains the choices of this section and of the next.

| Name | Meaning |
| --- | --- |
| `networking/connect-unix` | `(networking/connect-unix path limit)`: connects to a server at a path, and gives the connection, a stream that reads and writes. The limit is optional |
| `networking/listen-unix` | `(networking/listen-unix path options)`: creates the file of a socket at a path, starts to receive connections there, and gives a listener. The options are optional |

```lisp
(use files)
(use networking)
(use standard-streams print)

(define listener (try (networking/listen-unix "greetings.socket")))
(define server
  (start (function ()
           (let (connection (try (networking/accept listener))
                 name (string (try (read-all connection))))
             (try (write-all connection (buffer "hello, " name)))
             (close connection)))))

(define client (try (networking/connect-unix "greetings.socket")))
(try (write-all client (buffer "Ada")))
(try (networking/close-writing client))
(print (string (try (read-all client))))
(try (wait server))
(close listener)
(print (files/exists? "greetings.socket"))
```

```output
hello, Ada
false
```

- The connection and the listener are those of TCP, so `networking/accept`, `networking/close-writing`, `tls/client`, `tls/server` and `http/serve` work on them. `http/request` and `websockets/open` take a URL, which has no place for a path. `networking/listening-port` is a fault.
- The options are a table with `:limit`, the limit of the connections as in `networking/listen`, and `:access`, who can connect: `:owner`, only the user of the process, which it is without the option, `:group`, also its group, or `:everyone`. The permissions of the directories on the way count too.
- `close` on the listener deletes the file, and so does the end of the program. A listener never deletes a file that is not the one it created.
- A program that is killed, even with Control and C, leaves the file. The path then gives an error of the kind `:address-in-use`, as it does while another server uses it, and nobody can connect there. A program that knows that no other server runs can call `files/delete` before it listens.
- `networking/remote-address` gives a table with the `:path` of the other side, which is empty for a client without a path, as almost every one is. The requests of `http/serve` then have `nil` as their `:address` and `:port`.
- A path has at most 103 bytes on macOS and 107 on Linux.
- The errors have the `:path` in their context, and the kinds of the table above, with these differences: `:not-found` is for a path that does not exist, `:connection-refused` for a file that no server uses anymore, and `:invalid-path` for a path that is empty, too long or has a null byte.
- When a listener has no room for more connections, `networking/connect-unix` waits on Linux, and gives `:connection-refused` on macOS.

### Datagrams

A datagram is a buffer that travels by itself, over UDP. It arrives whole or not at all, and nothing says that it was lost. It can also arrive twice, or after a later one.

| Name | Meaning |
| --- | --- |
| `networking/open-datagram-socket` | `(networking/open-datagram-socket host port)`: a socket that receives datagrams at an address of this machine, and sends them to any other |
| `networking/connect-datagram-socket` | `(networking/connect-datagram-socket host port)`: a socket that sends datagrams to a single address, and receives only those that come from it |
| `networking/send-datagram` | `(networking/send-datagram socket bytes host port)`: sends the buffer as one datagram, and gives `nil`. A connected socket takes no host and no port |
| `networking/receive-datagram` | `(networking/receive-datagram socket limit)`: pauses until there is a datagram, and gives a table with its `:bytes`, and the `:address` and the `:port` of who sent it; `nil` once the socket is closed. The limit, in milliseconds, is optional |

This server answers each datagram, and the client asks again when no answer comes:

```lisp
(use networking)
(use standard-streams print)

(define socket (try (networking/open-datagram-socket "127.0.0.1" 0)))

(define serve
  (function ()
    (let (got (try (networking/receive-datagram socket)))
      (when got
        (try (networking/send-datagram socket (buffer "hello, " (get got :bytes))
                            (get got :address) (get got :port)))
        (serve)))))

(define ask
  (function (client text)
    (let (unused-sent (try (networking/send-datagram client (buffer text))))
      (match (networking/receive-datagram client 1000)
        (error :timed-out) (ask client text)
        (table :bytes bytes) (string bytes)
        failure failure))))

(define server (start serve))
(define client (try (networking/connect-datagram-socket "127.0.0.1" (networking/listening-port socket))))
(print (try (ask client "Ada")))
(close socket)
(print (wait server))
```

```output
hello, Ada
nil
```

- The host and the port of `networking/open-datagram-socket` are as in `networking/listen`: 0 takes any port that is free, which `networking/listening-port` tells, and `"::"` receives from any other machine, over IPv4 too. `networking/connect-datagram-socket` takes the first address of a name, without knowing whether anything receives there.
- `networking/send-datagram` takes an address only as numbers, such as the `:address` of a datagram that came, and gives an error of the kind `:invalid-address` for a name. `networking/host-addresses` finds the addresses of one. A socket opened at an address of IPv4 cannot send to one of IPv6.
- A datagram has up to 65,507 bytes over IPv4 and 65,527 over IPv6; a larger one gives an error of the kind `:too-large`. Beyond about 1,200 bytes, the network may divide it, and losing one part loses it all. One without bytes is a datagram like the others.
- With a limit, `networking/receive-datagram` gives an error of the kind `:timed-out` once it runs out, and with 0 it only tries, without pausing. A negative one is a fault.
- When nothing receives at the address of a connected socket, its next `networking/send-datagram` or `networking/receive-datagram` may give an error of the kind `:connection-refused`. The socket still works. Any other socket never knows.
- The system keeps the datagrams that nobody received yet, and loses those that come once there is no room. A loop that always finds another one waiting does not let other fibers run, unless it calls `pause`.
- Anybody can write any address as that of the sender of a datagram, so an answer much larger than its question can be used to flood somebody else.
- The other errors have the kinds of the table above, with `:open-failed`, `:connect-failed`, `:send-failed` and `:receive-failed` for anything else.
- `close` ends the socket, and every fiber that waits for a datagram gets `nil`. Sending then is a fault. A socket is written `<datagram-socket>`, and is closed when nothing refers to it anymore.
- Broadcast and multicast do not work.

## Randomness

The `randomness` library adds these functions. Without a generator, nobody can predict what they give, so they are good enough for passwords and keys.

| Name | Meaning |
| --- | --- |
| `randomness/integer` | `(randomness/integer start end generator)`: an integer from the start up to the end, without the end |
| `randomness/float` | `(randomness/float generator)`: a float from 0 up to 1, without 1 |
| `randomness/buffer` | `(randomness/buffer count generator)`: a buffer with as many bytes as the count |
| `randomness/shuffle` | `(randomness/shuffle sequence generator)`: the elements in a random order |
| `randomness/generator` | `(randomness/generator seed)`: a generator whose values repeat for the same seed, an integer |

```lisp
(define choose
  (function (sequence)
    (get sequence (randomness/integer 0 (length sequence)))))
```

- All integers in the range are equally likely, and so are all the orders of `randomness/shuffle`. An end that is not after the start is a fault, since there is nothing to choose from, and so is `choose` with an empty sequence.
- A negative count is a fault.
- `randomness/shuffle` gives a sequence of the same type it receives.
- The generator is optional in each of them. Without one, the values come from the operating system.

A generator gives the same values for the same seed, on every machine and in every version, so tests can repeat them (ADR-036):

```lisp
(use randomness)
(use sequences)
(use standard-streams print)

(define deal
  (function (cards generator)
    (sequences/take 3 (randomness/shuffle cards generator))))

(print (deal [:a :b :c :d :e] (randomness/generator 7)))
(print (= (deal [:a :b :c :d :e] (randomness/generator 7)) (deal [:a :b :c :d :e] (randomness/generator 7))))
```

```output
[:b :d :a]
true
```

- Anyone who knows the seed knows the values, so a generator is never for passwords or keys.
- Each value that a generator gives changes it. Fibers that share one take values from the same sequence, in the order in which they run.
- A generator is written `<random-generator>`.

## Text

The `text` library adds these functions, written in C. ADR-023 and ADR-031 in *Istle ADRs* explain their choices.

| Name | Meaning |
| --- | --- |
| `text/number` | `(text/number text)`: the integer or the float that a string writes |
| `text/slice` | `(text/slice text start end)`: the part of a string or a buffer from the start up to the end, without the end. The end is optional and defaults to the length |
| `text/position-of` | `(text/position-of text piece start)`: the position of the first piece in a string or a buffer, from the start on; `nil` if there is none. The start is optional and defaults to 0 |
| `text/split` | `(text/split text separator)`: a vector with the parts of a string or a buffer between the separators |
| `text/join` | `(text/join pieces separator)`: the strings or the buffers of a list or a vector, one after the other, with the separator between them |
| `text/of` | `(text/of value)`: a string with the value written as `print` writes it: a string as it is, anything else as in source code |
| `text/upper-case` `text/lower-case` | `(text/upper-case text)`: a string or a buffer with the ASCII letters in upper case; `text/lower-case` puts them in lower case |
| `text/trim` | `(text/trim text)`: a string or a buffer without the ASCII white space at its start and at its end |
| `text/replace` | `(text/replace text piece replacement)`: a string or a buffer with every piece replaced |

This function reads the request line of HTTP from what a connection sends, which can arrive in pieces:

```lisp
(define read-head
  (function (connection received)
    (let (end (text/position-of received (buffer "\r\n\r\n")))
      (if end
        (string (text/slice received 0 end))
        (let (bytes (try (read connection)))
          (if bytes
            (read-head connection (buffer received bytes))
            (error :incomplete-request "the connection ended before the headers")))))))

(define request-line
  (function (connection)
    (text/split (first (text/split (try (read-head connection (buffer))) "\r\n")) " ")))
```

```lisp
(use standard-streams print)
(use text)

(print (text/number "1.5e3") (text/slice "hello, world" 7) (text/position-of "banana" "an" 2))
(print (text/split "a,,b" ",") (text/join ["a" "b" "c"] "-"))
(print (text/upper-case "café") (text/trim "  both sides \n") (text/replace "aaa" "aa" "b"))
(print (get (error-data (text/number "4 2")) :kind))
```

```output
1500.0 world 3
["a" "" "b"] a-b-c
CAFé both sides ba
:invalid-number
```

- Positions and lengths count bytes, in strings too: `(length "é")` is 2. They start at 0.
- `text/slice`, `text/position-of`, `text/split` and `text/join` accept strings and buffers, and give the type that they receive. The text, the piece and the separator of one call must be of the same type, and so must the pieces of `text/join`.
- `text/number` accepts the numbers of source code, such as `"42"`, `"-7"` and `"1.5e3"`, and nothing else, not even spaces around them. Otherwise, or when the number does not fit in 64 bits or in a float, it gives an error of the kind `:invalid-number`, with the `:text` in its context.
- A position outside the text, from 0 up to its length, is a fault, and so is an end before the start. In a string, a part that starts or ends in the middle of a character is a fault too. A position that `text/position-of` gives never is.
- `text/position-of` with an empty piece gives the start.
- `text/split` gives the parts in order, with the empty ones: `(text/split "a,,b" ",")` gives `["a" "" "b"]`, and `(text/split "" ",")` gives `[""]`. An empty separator is a fault.
- `text/join` of no pieces gives an empty string or buffer, of the type of the separator.
- `(text/of 42)` gives `"42"`, and `(text/of [1 "a"])` gives `"[1 \"a\"]"`. `text/number` reads back what `text/of` gives for a number.
- `text/upper-case` and `text/lower-case` change only the letters from `a` to `z` and from `A` to `Z`: `(text/upper-case "café")` gives `"CAFé"`.
- `text/trim` takes the space, the tab, the line feed, the carriage return, the form feed and the vertical tab.
- `text/replace` goes from left to right, and replaced text is not searched again: `(text/replace "aaa" "aa" "b")` gives `"ba"`. The text, the piece and the replacement must be of the same type, and an empty piece is a fault.

## Text patterns

The `text-patterns` library adds these functions, which look for text by its shape. ADR-059 in *Istle ADRs* explains their choices.

| Name | Meaning |
| --- | --- |
| `text-patterns/match` | `(text-patterns/match text pattern)`: the match of a pattern with a whole string or buffer; `nil` if it does not fit |
| `text-patterns/find` | `(text-patterns/find text pattern start)`: the first match of a pattern in a string or a buffer, from the start on; `nil` if there is none. The start is optional and defaults to 0 |
| `text-patterns/find-all` | `(text-patterns/find-all text pattern)`: a vector with every match, in order and without overlaps |
| `text-patterns/replace` | `(text-patterns/replace text pattern replacement)`: a string or a buffer with every match replaced by a text, or by what a function gives for the match |

A pattern is made of these pieces:

| Piece | Accepts |
| --- | --- |
| `"text"` | This text |
| `:digit` `:letter` `:space` | A digit, a letter or a white space of ASCII |
| `:any` | Any character, a line break included |
| `:start` `:end` | Nothing, but only at the start or at the end of the text |
| `[a b c]` | The pieces, one after the other |
| `[:or a b]` | One of the pieces |
| `[:one-of "_-" :digit [:range "a" "f"]]` | One character that is in the strings, the classes or the ranges |
| `[:none-of "\"" :space]` | One character that is in none of them |
| `[:optional a]` | The piece or nothing |
| `[:zero-or-more a]` `[:one-or-more a]` | The piece as often as it comes |
| `[:repeat 4 a]` `[:repeat 1 3 a]` | The piece four times, or from one to three |
| `[:name :year a]` | What the piece accepts, which the match then has as a part called `:year` |

A match is a table with its `:start` and `:end`, its `:text`, and its `:parts`, a table with the text of each name:

```lisp
(use standard-streams print)
(use text-patterns)

(define month
  [[:name :year [:repeat 4 :digit]] "-" [:name :month [:repeat 2 :digit]]])
(define report "from 2026-11 to 2027-02")

(let ((table :start start :end end :text text :parts (table :year year)) (text-patterns/find report month))
  (print start end text year))
(print (text-patterns/match report month))
(print (map (function (found) (get found :text)) (text-patterns/find-all report month)))
(print (text-patterns/replace report month "?"))
(print
  (text-patterns/replace report month
                (function ((table :parts (table :year year :month month)))
                  (string month "/" year))))
```

```output
5 12 2026-11 2026
nil
["2026-11" "2027-02"]
from ? to ?
from 11/2026 to 02/2027
```

Since a pattern is a value, one can be part of another:

```lisp
(use standard-streams print)
(use text-patterns)

(define spaces [:zero-or-more :space])
(define word [:one-or-more [:one-of :letter "-_"]])
(define quoted ["\"" [:name :value [:zero-or-more [:none-of "\""]]] "\""])
(define setting
  [:start spaces [:name :key word] spaces "=" spaces
    [:or quoted [:name :value [:one-or-more [:none-of :space]]]] spaces :end])

(define read-setting
  (function (line)
    (match (text-patterns/find line setting)
      (table :parts (table :key key :value value)) [key value]
      nil (error :invalid-setting line))))

(print (read-setting "color = dark-blue") (read-setting " title=\"two words\" "))
(print (read-setting "no value"))
```

```output
["color" "dark-blue"] ["title" "two words"]
(error :invalid-setting "no value")
```

- The match that starts first wins. From there, repetitions take as much as they can, and `[:or a b]` prefers the first piece with which the rest of the pattern works: `(text-patterns/find "ab" [:or "a" "ab"])` finds `"a"`. To stop at the first quote, use `:none-of`, as `quoted` does, and not `:any`.
- A name that took no part in the match is not in `:parts`. In a repetition, the part is that of the last turn. The same name can be in several pieces of an `:or`, but not inside itself.
- Positions count bytes, as in the other functions on text. In a string, `:any` and the sets take whole characters, and in a buffer, bytes. A pattern for a buffer can also have buffers as pieces, and its sets only ASCII characters.
- `:start` and `:end` are those of the text, even when `text-patterns/find` starts further on. For lines, use `text/split` first.
- The text of a replacement is taken as it is. It has the type of the text, and so must what the function gives. If the function gives an error, that is the result.
- A malformed pattern is a fault, and so is one that is too large: 10,000 instructions, pieces and characters of sets, with the repetitions written out, 64 names or 512 levels.
- In `text-patterns/find-all` and `text-patterns/replace`, a pattern that can accept an empty text, such as `[:zero-or-more :digit]`, is a fault.
- The time of a search grows with the text and with the pattern, never exponentially. Each call prepares the pattern, so to search many lines, a single `text-patterns/find-all` on the whole text is faster than a call for each.

## Dates

The `dates` library adds these functions, written in Istle. They use the time of the `clock` library, milliseconds since the start of 1970 in UTC. ADR-031 in *Istle ADRs* explains their choices.

| Name | Meaning |
| --- | --- |
| `dates/of` | `(dates/of time offset)`: a table with the `:year`, `:month`, `:day`, `:hour`, `:minute`, `:second`, `:millisecond`, `:weekday` and `:offset` of a time. The offset is optional and defaults to 0 |
| `dates/time-of` | `(dates/time-of date)`: the time of a table such as `dates/of` gives, or of text such as `"2026-12-16T09:07:18.500-03:00"` |
| `dates/text` | `(dates/text time offset)`: the time as text, such as `"2026-12-16T09:07:18.500-03:00"`. The offset is optional and defaults to 0 |

```lisp
(use clock)
(use dates)
(use standard-streams print)

(define stamp
  (function (message)
    (print (string (dates/text (clock/current-time) -180) " " message))))

(define days-between
  (function (from to)
    (quotient (- (try (dates/time-of to)) (try (dates/time-of from))) 86400000)))

(print (days-between "2026-01-01T00:00:00Z" "2026-12-16T00:00:00Z"))
(print (dates/text 0 -180))
(print (get (dates/of 0) :weekday))
```

```output
349
1969-12-31T21:00:00.000-03:00
:thursday
```

- The offset counts minutes from UTC, from -1439 to 1439: -180 is the time of Brasília. There are no named time zones and no local time of the system.
- The calendar is the Gregorian one, also before 1582, for the years from 0 to 9999. There are no leap seconds.
- Months and days start at 1, and the rest at 0. The `:weekday` is a keyword, from `:monday` to `:sunday`.
- `dates/time-of` needs the `:year`, the `:month` and the `:day` of a table; the other fields default to 0, and the `:weekday` is not read.
- The text is that of RFC 3339: the date, `T`, the time with optional fractions of a second, and `Z` or the offset as `+03:00` or `-03:00`. `T` and `Z` may be in lower case. `dates/time-of` keeps the first three digits of a fraction, and `dates/text` always writes three, with `Z` for an offset of 0.
- Text that is not a date, or a date that does not exist, such as `"2026-02-30T00:00:00Z"`, gives an error of the kind `:invalid-date`, with the `:text` in its context. A second 60 does not exist.
- A field or an offset out of its range, or that is not an integer, is a fault, and so is a time whose date falls outside the years from 0 to 9999.

## JSON

The `json` library adds these functions, written in C. ADR-026 in *Istle ADRs* explains their choices.

| Name | Meaning |
| --- | --- |
| `json/parse` | `(json/parse text)`: the value that a string or a buffer of JSON writes |
| `json/of` | `(json/of value)`: a string with the value written as JSON |

This function answers a request whose body is JSON with a greeting, or explains what is wrong:

```lisp
(use json)
(use standard-streams print)

(define greeting
  (function (body)
    (let (request (json/parse body))
      (if (error? request)
        (json/of (table :problem "invalid JSON" :at (get (get (error-data request) :context) :position)))
        (json/of (table :greeting (string "hello, " (get request "name"))))))))

(print (greeting "{\"name\": \"Ada\"}"))
(print (greeting "{\"name\": "))
```

```output
{"greeting":"hello, Ada"}
{"at":9,"problem":"invalid JSON"}
```

- `null` is `nil`, `true` and `false` are themselves, an array becomes a vector and an object a table whose keys are strings. A number without `.` or `e` becomes an integer, and one with either becomes a float.
- When a key repeats, the last value stays. `has?` tells a key whose value is `null` from a missing one.
- Invalid JSON gives an error of the kind `:invalid-json`, with the `:position` in bytes in its context. That includes text after the value, a number that does not fit in 64 bits or in a float, invalid UTF-8 in a buffer, an escape of half a surrogate pair and nesting deeper than 512 levels.
- `json/of` writes `nil`, booleans, integers, floats, strings, vectors, lists and tables, and keywords as strings with their name. Keys must be strings or keywords, and are written sorted by their bytes, with no spaces. A float is written with `.` or `e`, so that it reads back as a float.
- Writing any other value, any other key, a table where a keyword and a string give the same key, or nesting deeper than 512 levels, is a fault.

## Binary data

The `binary` library adds these functions, written in C. ADR-038 in *Istle ADRs* explains their choices.

| Name | Meaning |
| --- | --- |
| `binary/parse` | `(binary/parse format buffer start)`: the table that the bytes stand for, from a position on. The start is optional and defaults to 0 |
| `binary/of` | `(binary/of format table)`: a buffer with the table written as bytes |
| `binary/size` | `(binary/size format table)`: how many bytes the table takes. The table is optional when the format has a fixed size |
| `binary/checksum` | `(binary/checksum buffer previous)`: the CRC-32C of the bytes, an integer from 0 to 4294967295. The previous one, optional, is that of the bytes that come before them |
| `binary/hexadecimal-of` | `(binary/hexadecimal-of data)`: the bytes of a buffer or a string as text, two lowercase hexadecimal digits for each |
| `binary/parse-hexadecimal` | `(binary/parse-hexadecimal text)`: a buffer with the bytes that hexadecimal digits stand for |
| `binary/base64-of` | `(binary/base64-of data)`: the bytes of a buffer or a string as text in base64, completed with `=` |
| `binary/parse-base64` | `(binary/parse-base64 text)`: a buffer with the bytes that a text in base64 stands for |
| `binary/base64-url-of` | `(binary/base64-url-of data)`: the same in the base64 of URLs, with `-` and `_` in place of `+` and `/`, and without `=` |
| `binary/parse-base64-url` | `(binary/parse-base64-url text)`: a buffer with the bytes that a text in the base64 of URLs stands for |

A format is a vector with the name of each field, a keyword, followed by its type:

| Type | Value |
| --- | --- |
| `:integer-8` `:integer-16` `:integer-32` `:integer-64` | An integer with sign, of as many bits |
| `:unsigned-8` `:unsigned-16` `:unsigned-32` `:unsigned-64` | An integer without sign |
| `:float-32` `:float-64` | A float |
| `[:buffer size]` | A buffer of as many bytes |
| `[:string size]` | A string of as many bytes |
| `[:repeat count type]` | A vector with as many values of a type |
| `[:record format]` | A table, described by a format of its own |

This program writes two readings of a sensor, one after the other, and reads them back:

```lisp
(use binary)
(use standard-streams print)

(define reading
  [:sensor :unsigned-16
   :length :unsigned-8
   :place [:string :length]
   :values [:repeat 2 :float-32]])

(define bytes
  (buffer (binary/of reading (table :sensor 7 :place "roof" :values [21.5 22.0]))
          (binary/of reading (table :sensor 260 :place "yard" :values [18.25 17.0]))))

(define show-readings
  (function (position)
    (when (< position (length bytes))
      (let (value (try (binary/parse reading bytes position)))
        (print (get value :sensor) (get value :place) (get value :values))
        (show-readings (+ position (binary/size reading value)))))))

(print (length bytes))
(show-readings 0)
```

```output
30
7 roof [21.5 22.0]
260 yard [18.25 17.0]
```

A checksum kept beside a record finds damage to it:

```lisp
(use binary)
(use standard-streams print)
(use text)

(define record [:checksum :unsigned-32 :length :unsigned-32 :body [:buffer :length]])

(define whole?
  (function (bytes)
    (let (value (binary/parse record bytes))
      (if (error? value) false (= (get value :checksum) (binary/checksum (get value :body)))))))

(define body (buffer "paid"))
(define bytes (binary/of record (table :checksum (binary/checksum body) :body body)))

(print (whole? bytes))
(print (whole? (buffer (text/slice bytes 0 11) "n")))
(print (binary/parse record (text/slice bytes 0 10)))
```

```output
true
false
(error :incomplete-binary "the bytes end before the value does" (table :position 8))
```

- The most significant byte of a number comes first. The suffix `-little` puts the least significant one first, as in `:unsigned-32-little`; the types of 8 bits do not have it.
- A size or a count is an integer, or the name of an earlier field of the same format that holds an integer. `binary/of` writes that field itself, so the table can leave it out. When the table has it, it must be the real one, or it is a fault. Fields that share a size must agree on it.
- `binary/parse` ignores the bytes after the value. To read the next one, add the `binary/size` of this one to the position.
- `binary/parse` gives two kinds of error, with the `:position` in the buffer in their context. `:incomplete-binary` means that the bytes end before the value does: read more, or drop what was cut short. `:invalid-binary` means that they stand for no value: text that is not valid UTF-8, an unsigned integer beyond 9223372036854775807, a float that is infinite or not a number, or a negative size.
- A format that is not valid, a position outside the buffer, a field that the table does not have and a value that its type cannot hold are faults. A float field takes only floats, and an integer one only integers. What a table has besides the fields of the format is left out.
- `:float-32` rounds to the nearest float of 32 bits, so `0.1` reads back as `0.10000000149011612`.
- `:repeat` does not take a type that can take no bytes, such as a buffer whose size is in another field. Put it in a `:record` together with its size. Types nest up to 512 levels.
- A checksum finds damage by accident. It protects nothing from someone who changes the bytes on purpose, who can compute it again. `cryptography/authentication-code` does protect.

Hexadecimal and base64 write any bytes as text (ADR-057):

```lisp
(use binary)
(use standard-streams print)

(define bytes (buffer "istle" 255 254))

(print (binary/hexadecimal-of bytes))
(print (binary/base64-of bytes) (binary/base64-url-of bytes))
(print (= (binary/parse-base64 (binary/base64-of bytes)) bytes))
(print (binary/parse-hexadecimal "ff0"))
```

```output
6973746c65fffe
aXN0bGX//g== aXN0bGX__g
true
(error :invalid-hexadecimal "the text ends in the middle of a byte" (table :position 3))
```

- A text that stands for no bytes gives an error of the kind `:invalid-hexadecimal` or `:invalid-base64`, for both kinds of base64, with the `:position` in its context. Spaces and ends of lines are not accepted: take them out first.
- `binary/parse-hexadecimal` accepts uppercase letters too.
- Only one text in base64 stands for each buffer. `binary/parse-base64` requires the `=` at the end, `binary/parse-base64-url` refuses them, and both refuse a last digit with bits that belong to no byte.

## Cryptography

The `cryptography` library adds these functions, written in C over OpenSSL, which is loaded when one of them is first used. If it cannot be loaded, because it is missing or is not of the major version that Istle was built for, they are faults that say why, until the process ends. ADR-057 and ADR-079 in *Istle ADRs* explain these choices. Data, passwords and what is associated with a message are strings or buffers.

| Name | Meaning |
| --- | --- |
| `cryptography/digest` | `(cryptography/digest algorithm data)`: a buffer with the digest of the data. The algorithm is `:sha-256` or `:sha-512` |
| `cryptography/authentication-code` | `(cryptography/authentication-code algorithm key data)`: a buffer with the HMAC of the data, which only who has the key can make. The algorithms are the same |
| `cryptography/derive-key` | `(cryptography/derive-key key count purpose salt)`: a new key, a buffer of as many bytes as the count, made from another one with HKDF and SHA-256. The salt is optional |
| `cryptography/encrypt` | `(cryptography/encrypt key data associated)`: a buffer with the data encrypted with AES-256-GCM. What is associated with it is optional |
| `cryptography/decrypt` | `(cryptography/decrypt key bytes associated)`: a buffer with the data that `cryptography/encrypt` received |
| `cryptography/hash-password` | `(cryptography/hash-password password)`: a string to keep in place of the password, made with scrypt |
| `cryptography/password-matches?` | `(cryptography/password-matches? password hash)`: whether the password is the one that `cryptography/hash-password` received |
| `cryptography/same-bytes?` | `(cryptography/same-bytes? a b)`: whether two strings or buffers have the same bytes, in a time that does not tell where they differ |

A secret encrypted for one name cannot be read as that of another, nor after any change:

```lisp
(use cryptography)
(use randomness)
(use standard-streams print)

(define master (randomness/buffer 32))
(define key (cryptography/derive-key master 32 "secrets"))

(define sealed (cryptography/encrypt key "p4ssw0rd" "database"))

(print (string (cryptography/decrypt key sealed "database")))
(print (get (error-data (cryptography/decrypt key sealed "mail")) :kind))
```

```output
p4ssw0rd
:cannot-decrypt
```

A server keeps the hash of each password, and signs what it gives to its clients:

```lisp
(use binary)
(use cryptography)
(use randomness)
(use standard-streams print)

(define kept (cryptography/hash-password "correct horse"))

(print (cryptography/password-matches? "correct horse" kept))
(print (cryptography/password-matches? "battery staple" kept))

(define sign
  (function (key text)
    (binary/base64-url-of (cryptography/authentication-code :sha-256 key text))))

(define genuine?
  (function (key text signature)
    (cryptography/same-bytes? (sign key text) signature)))

(define key (randomness/buffer 32))
(define signature (sign key "client 7"))

(print (genuine? key "client 7" signature))
(print (genuine? key "client 8" signature))
```

```output
true
false
true
false
```

- The key of `cryptography/encrypt` and `cryptography/decrypt` is a buffer of 32 bytes, from `(randomness/buffer 32)` or `cryptography/derive-key`. Anything else, such as a password, is a fault. That of `cryptography/derive-key` is a buffer too, and has to be as hard to guess as a random one.
- `cryptography/encrypt` gives 28 bytes more than it receives: a random nonce of 12 bytes first, and a tag of 16 bytes last. Nobody chooses the nonce, since using one twice with the same key gives the messages away. One key is good for four billion messages; make another with `cryptography/derive-key` before that.
- `cryptography/decrypt` gives an error of the kind `:cannot-decrypt` when the key, the bytes or what is associated with them is not the same, without saying which.
- What is associated with a message is not encrypted nor included in it. It says what the message is for, and `cryptography/decrypt` needs the same.
- `cryptography/derive-key` gives the same key for the same arguments, and keys that say nothing about each other for different purposes. It gives from 1 to 8160 bytes, and the purpose has up to 1024.
- `cryptography/hash-password` and `cryptography/password-matches?` take a fraction of a second and 32 MiB on purpose, so that guessing costs as much. They pause the fiber while a thread works, and the others go on. Many at once take as much memory each: a server can hold them back with a channel.
- A hash is written `$scrypt$ln=15,r=8,p=3$salt$hash`, as other libraries write it, and says how it was made, so old ones go on working if the cost changes. `cryptography/password-matches?` reads any with up to 128 MiB and about five times the work, and gives an error of the kind `:invalid-password-hash` for the others and for text that is not a hash. A wrong password is only `false`.
- `cryptography/digest` is not for passwords, since it is fast, nor for signing, since anyone can compute it.
- Compare signatures and codes with `cryptography/same-bytes?` and not with `=`, which takes longer the more bytes are right. It gives `false` at once for different lengths.
- An algorithm that is not one of the two, or an empty key, is a fault.

## Compression

The `compression` library adds these functions, written in C over zlib and zstd. ADR-064 in *Istle ADRs* explains their choices. The format is `:gzip` or `:zstd`, and the options, a table, are optional.

| Name | Meaning |
| --- | --- |
| `compression/compress` | `(compression/compress buffer format options)`: a buffer with the bytes compressed |
| `compression/decompress` | `(compression/decompress buffer format options)`: a buffer with the bytes that were compressed, or an error |
| `compression/writer` | `(compression/writer stream format options)`: a new stream that compresses what is written to it into the one below |
| `compression/reader` | `(compression/reader stream format options)`: a new stream that gives, decompressed, what it reads from the one below |

```lisp
(use compression)
(use standard-streams print)
(use text)

(define packed (compression/compress (buffer "row, row, row your boat") :zstd))

(print (string (compression/decompress packed :zstd)))
(print (get (error-data (compression/decompress (text/slice packed 0 10) :zstd)) :message))
```

```output
row, row, row your boat
cannot decompress zstd: it ends too early
```

With streams, data larger than memory goes through. This writes a file that the command `gzip` can read, and reads it back:

```lisp
(use compression)
(use files)
(use standard-streams print)

(let (log (compression/writer (try (files/open "log.gz" :write)) :gzip (table :level 9)))
  (try (write-all log (buffer "first line\n")))
  (try (write-all log (buffer "second line\n")))
  (try (close log)))

(let (log (compression/reader (try (files/open "log.gz")) :gzip))
  (print (string (try (read-all log))))
  (close log))
```

```output
first line
second line

```

- **Levels.** `:level`, for `compression/compress` and `compression/writer`, goes from 1, the fastest, to 9 with `:gzip` and to 19 with `:zstd`, which give the smallest result. Without it, they are 6 and 3, as in the commands. The highest levels of `:zstd` take up to 90 MiB while they work.
- **Closing.** The new stream owns the one below. `close` on a `compression/writer` writes the end of the data, waits for it to go and closes both; without it, the data is cut short. If the end cannot be written, `close` gives the error, and both are closed all the same.
- **Writing.** The stream keeps bytes until it has enough to compress, so what was written can take long to reach the one below, and so can an error of it.
- **Size limits.** A few bytes can stand for gigabytes. `:size-limit`, for `compression/decompress` and `compression/reader`, is the most bytes that they give, and going beyond it is an error of the kind `:decompressed-too-large`. It is 64 MiB for `compression/decompress` unless given. A `compression/reader` has none unless given, so `read-all` of data that nobody can trust needs one.
- **Damaged data** gives an error of the kind `:invalid-compressed-data`, with the `:format` in its context. That includes data in another format, that ends too early, that is empty, or that has something else after it. A stream gives what came before the damage first, so only its end says that the data was whole.
- **Several in a row.** Compressed data followed by more in the same format is read as one, as the commands do.
- `:zstd` data that needs more than 128 MiB of memory to be decompressed, which only `--ultra` and `--long` of the command make, is an error too.
- The other fibers run between pieces of 64 KiB. One piece takes a few milliseconds, or tens of them at the highest levels.
- A format, a level or an option that does not exist is a fault.

## Databases

The `sqlite` library adds these functions, for databases of SQLite. ADR-060 in *Istle ADRs* explains their choices.

| Name | Meaning |
| --- | --- |
| `sqlite/open-database` | `(sqlite/open-database path options)`: opens the database in a file, which it creates if there is none, or a new one in memory if the path is `:memory`. The options are optional |
| `sqlite/query-database` | `(sqlite/query-database database statement parameters)`: runs a statement of SQL that gives rows, and gives a vector of tables. The parameters are optional |
| `sqlite/execute-statement` | `(sqlite/execute-statement database statement parameters)`: runs a statement of SQL that gives no rows, and gives how many it inserted, changed or deleted. The parameters are optional |
| `sqlite/run-transaction` | `(sqlite/run-transaction database action)`: calls the action with a transaction, to use in place of the database, and gives its value. If that is an error, everything the action did is undone |

```lisp
(use sqlite)
(use standard-streams print)

(define database (try (sqlite/open-database "people.db")))
(try (sqlite/execute-statement database "create table people (name text unique, age integer)"))
(try (sqlite/execute-statement database "insert into people values (?, ?), ('Bob', 41)" ["Ana" 30]))

(define names
  (function (limit)
    (map
      (function (row) (get row "name"))
      (sqlite/query-database
        database
        "select name from people where age < :limit order by name"
        (table :limit limit)))))

(print (names 100))
(print (names 35))
(print (sqlite/query-database database "select avg(age) as average from people"))
(print (get (error-data (sqlite/execute-statement database "insert into people values ('Ana', 1)")) :kind))
(close database)
```

```output
["Ana" "Bob"]
["Ana"]
[(table "average" 35.5)]
:constraint-failed
```

A transaction keeps everything or nothing:

```lisp
(use sqlite)
(use standard-streams print)

(define database (sqlite/open-database :memory))
(sqlite/execute-statement database "create table accounts (name text, amount integer)")
(sqlite/execute-statement database "insert into accounts values ('Ana', 100), ('Bob', 0)")

(define add
  (function (transaction name amount)
    (sqlite/execute-statement
      transaction
      "update accounts set amount = amount + ? where name = ?"
      [amount name])))

(define move
  (function (amount)
    (sqlite/run-transaction
      database
      (function (transaction)
        (do
          (try (add transaction "Ana" (- amount)))
          (try (add transaction "Bob" amount))
          (let ([row] (sqlite/query-database transaction "select min(amount) as least from accounts"))
            (if (< (get row "least") 0) (error :no-funds "too much") :moved)))))))

(print (move 70))
(print (move 70))
(print (sqlite/query-database database "select max(amount) as most from accounts"))
```

```output
:moved
(error :no-funds "too much")
[(table "most" 70)]
```

- **Values.** `nil`, integers, floats, strings and buffers are NULL, INTEGER, REAL, TEXT and BLOB. `true` and `false` go in as 1 and 0, and come out as integers. Any other value is a fault.
- **Parameters.** A list or a vector fills in each `?`, in order, and a table fills in the names, such as `:limit`, with keywords or strings as keys. Give values this way, never joined into the statement: a text from outside could change what the statement does. A value that is missing or left over is a fault.
- **Rows.** The keys of each table are the names of the columns, as strings. Name computed columns with `as`. Two columns with the same name are a fault. All the rows come at once, so use `limit` for a large table.
- **Statements.** One in each call. A statement that gives rows, such as `insert ... returning`, is for `sqlite/query-database`, and any other for `sqlite/execute-statement`; the wrong function is a fault.
- **Transactions.** They start and end only with `sqlite/run-transaction`, and `begin` in a statement is a fault. Other fibers that use the database wait until the transaction ends. Inside the action, use the transaction and not the database, which would wait forever. A transaction inside another is a fault, but `savepoint` works.
- **Errors.** The kinds are `:constraint-failed`, `:database-busy`, when another program holds the database for too long, and `:database-failed` for everything else, wrong SQL and a file that is not a database included. The message is the one of SQLite, and the context has its `:code`.
- **Fibers.** The others go on while a statement runs. Statements of one database run one at a time, in order; to read in parallel, open it more than once. Cancelling a fiber interrupts its statement and undoes its transaction.
- **On disk.** What `sqlite/execute-statement` or `sqlite/run-transaction` changed survives a loss of power once it returns. While a database is open, there are two more files next to it, whose names end in `-wal` and `-shm`. It should not be on a network drive, nor be read with `read-file` while it is open. Foreign keys are enforced.
- **Closing.** `close` waits for the statements and the transactions that came before it. A database that nothing refers to is closed too.

The options are a table:

| Option | Meaning | Without it |
| --- | --- | --- |
| `:mode` | `:read` only reads, and gives an error if there is no file; `:write` also writes | `:write` |
| `:busy-limit` | How long to wait while another program holds the database, in milliseconds | 5,000 |

## HTTP

The `http` library adds these functions, written in Istle over `networking` and `text`. ADR-028, ADR-058, ADR-076 and ADR-081 in *Istle ADRs* explain their choices. The [web framework](https://github.com/mbdamiate/istle-web-framework) adds routes, HTML and cookies over them.

| Name | Meaning |
| --- | --- |
| `http/serve` | `(http/serve listener handler options)`: answers the requests of each connection that the listener accepts, with the table that the handler gives for each one, until the listener is closed; then gives `nil`. The options are optional |
| `http/request` | `(http/request request)`: sends a request, described by a table, and gives the response as a table |
| `http/connections` | `(http/connections options)`: connections that requests with them as `:connections` leave open for the next ones, until `close`. The options are optional |
| `http/parse-multipart` | `(http/parse-multipart request options)`: a vector with the parts of a request that is a form with files. The options are optional |
| `http/receive-parts` | `(http/receive-parts request action options)`: calls the action with each part of a request that is a form with files, whose `:body` is a stream, and gives a vector with the results. The options are optional |
| `http/multipart-of` | `(http/multipart-of parts)`: a table with the `:headers` and the `:body` of a request that sends these parts as a form with files |
| `http/parse-url-path` | `(http/parse-url-path path)`: a vector with the parts of the path of a URL, decoded |
| `http/url-path-of` | `(http/url-path-of parts)`: the path of a URL with these parts, encoded |
| `http/parse-query` | `(http/parse-query query)`: a table with the names and the values of a query or a form, decoded. When a name repeats, the last value stays |
| `http/query-pairs` | `(http/query-pairs query)`: a vector with each name and value of a query or a form, decoded, in order |
| `http/query-of` | `(http/query-of values)`: the text of a query, encoded, from a table or from pairs of names and values |

This service greets in JSON whoever sends a name, and a client asks it in the same program:

```lisp
(use http)
(use json)
(use networking)
(use standard-streams print)
(use text)

(define greet
  (function (request)
    (let (data (try (json/parse (get request :body))))
      (table :status 200
             :headers (table "content-type" "application/json")
             :body (json/of (table "greeting" (string "hello, " (get data "name"))))))))

(define listener (try (networking/listen "127.0.0.1" 0 60000)))
(define server (start http/serve listener greet))
(define url (string "http://127.0.0.1:" (text/of (networking/listening-port listener)) "/greet"))

(define response
  (try (http/request (table :url url :method "POST"
                            :body (json/of (table "name" "Ada"))))))
(print (get (json/parse (get response :body)) "greeting"))
(close listener)
```

```output
hello, Ada
```

- A request is a table with `:method`, `:path` and `:query`, strings as the request wrote them, without decoding; `:query` is `nil` without `?`. It also has `:headers`, `:body`, a buffer that is empty when there is none, and the `:address` and `:port` of the client.
- Headers are a table whose names are strings in lower case. A header that repeats has its values joined with `", "`.
- A response is a table with `:status`, from 200 to 599, and optionally `:headers`, a table of strings, `:set-cookies`, a vector of strings, and `:body`, a string, a buffer or a stream. The status 101 is for *Other protocols*, below. The library writes `content-length` and `connection` itself, and a response cannot have them, nor `transfer-encoding`. A response to `HEAD` has no body, and those of 204 and 304 have neither a body nor its length.
- A handler runs in the fiber of its connection, so it can pause. If it gives an error, the client receives 500. A response that is not a table as above is a fault of the handler.
- A connection stays open for the next request, unless the client is on HTTP/1.0 or asked to close it.
- The library answers by itself, and then closes the connection: 400 for a request that is not valid HTTP, 431 for a head larger than 64 KiB and 413 for a body larger than the limit. The limit is 1 MiB, or `(table :body-limit bytes)` in the options.
- The limit of time of the listener covers each wait for a request. Without one, a connection that stays open waits for as long as the client wants.
- A request for `http/request` has the `:url`, such as `"http://host:8080/path?query"`, and optionally the `:method`, `"GET"` when left out, `:headers`, `:body`, a string, a buffer or a stream, and a `:limit` of time, as `networking/connect` takes. The port is 80 when left out, and an address of IPv6 goes between brackets.
- A URL of `https://` speaks TLS, with port 443 when it is left out, and the request may have `:trust`, as `tls/client` takes.
- `(table :tls (table :certificate path :key path))` in the options of `http/serve` makes it speak TLS on each connection, as `tls/server` does. A server that cannot read its certificate or its key is a fault, at the first connection, which ends the program; any other failure of TLS closes the connection.
- The library writes `host`, `content-length` and `connection` itself, and the headers of a request cannot have them, nor `transfer-encoding`.
- Each string in `:set-cookies` goes in a header `set-cookie` of its own, as `"theme=dark; Path=/"`, since the values of this one cannot be joined. With it, the `:headers` cannot have `set-cookie`.
- A response of `http/request` has the `:status`, the `:headers`, the `:body`, a buffer, and the `:url` that gave it. It also has `:set-cookies`, a vector with the value of each `set-cookie`, which is empty when there is none. In the `:headers` they are joined, like any other. A status of 4xx or 5xx is a response like any other.
- The body of a response goes up to 64 MiB, or up to the `:body-limit` of the request. Beyond it, `http/request` gives an error of the kind `:body-too-large`.
- `http/request` gives an error of the kind `:invalid-url`, with the `:url` in its context, for a URL that is not of `http://` or `https://`; `:invalid-request` for a method that is not a word, or headers or a body that cannot be sent; and `:invalid-http` for a response that is not valid HTTP. Errors of the connection come from `networking`, and those of TLS from `tls`.

### Faults of handlers

A fault of a handler does not end the server (ADR-085). The client receives 500, the connection closes, and the server reports the fault and goes on:

```lisp
(use http)
(use networking)
(use standard-streams print)
(use text)

(define share
  (function (request)
    (let (people (text/number (string (get request :body))))
      (table :status 200 :body (text/of (quotient 12 people))))))
(define report
  (function (failure request)
    (print (get request :method) (get request :path) (get (error-data failure) :kind))))

(define listener (try (networking/listen "127.0.0.1" 0 60000)))
(define server (start http/serve listener share (table :report report)))
(define url (string "http://127.0.0.1:" (text/of (networking/listening-port listener)) "/share"))
(define ask
  (function (people)
    (let (response (try (http/request (table :url url :method "POST" :body people))))
      (if (= (get response :status) 200)
        (print 200 (string (get response :body)))
        (print (get response :status))))))
(ask "0")
(ask "3")
(close listener)
```

```output
POST /share :faulted
500
200 4
```

- `:report` is a function that receives the fault, an error of the kind `:faulted` as `start-supervised` gives, and the request. Without it, the server writes to the standard error the method, the path and the `:report` of the fault, which has the calls that led to it. The query is left out, since it may have secrets.
- The request that `:report` receives is whole, so take care with what goes from it to a log.
- `:report` runs after the client was answered, in a fiber of its own. If it faults or gives an error, the server writes that and the first fault to the standard error, and goes on. To end the program at the first fault, call `exit` there.
- An error that a handler gives is not reported, except one of the kind `:faulted`, as that of a supervised fiber that the handler waited for with `(try (wait fiber))`.
- **When the response had started,** as with a `:body` that is a closed stream or in the function of `:upgrade`, the connection only closes. A websocket closes with the code 1011.
- **The fibers that a handler starts** with `start` end the program if they fault. Start them with `start-supervised`.
- Going past a limit of memory, steps or time still ends the program.

### Paths and queries

`:path` and `:query` are as the request wrote them. These functions give what they mean, and write them from what a program has:

```lisp
(use http)
(use standard-streams print)

(print (http/parse-url-path "/authors/Ana%20Mar%C3%ADa/books"))
(print (http/url-path-of ["authors" "Ana María" "a/b"]))
(print (get (http/parse-query "q=two+words&page=2") "q"))
(print (http/query-pairs "tag=a&tag=b"))
(print (http/query-of [["q" "two words"] ["page" "2"]]))
```

```output
["authors" "Ana María" "books"]
/authors/Ana%20Mar%C3%ADa/a%2Fb
two words
[["tag" "a"] ["tag" "b"]]
q=two%20words&page=2
```

- The path is split at each `/` before it is decoded, so a `/` that was encoded stays inside its part. `"/"` has no parts, and `"/a/"` has two, the last one empty.
- **A part can be `..` or have a `/` in it.** It comes from whoever sent the request, so check it before using it in the name of a file.
- `http/parse-url-path`, `http/parse-query` and `http/query-pairs` take a string or a buffer, so the last two also read the body of a form sent as `application/x-www-form-urlencoded`. They take `nil`, the `:query` of a request without `?`, as an empty query. A name without `=` has an empty value.
- What is not valid, such as `%` without two hexadecimal digits or bytes that are not UTF-8, gives an error of the kind `:invalid-url-encoding`.
- `http/url-path-of` and `http/query-of` take strings only, and anything else is a fault. A table gives its pairs in no particular order.

### Bodies as streams

A body that is a stream never has to be whole in memory. This server sends a file and counts what it receives, and both directions go piece by piece:

```lisp
(use files)
(use http)
(use networking)
(use standard-streams print)
(use text)

(define count-bytes
  (function (stream)
    (loop (total 0)
      (let (bytes (try (read stream)))
        (if bytes (again (+ total (length bytes))) total)))))

(define answer
  (function (request)
    (if (= (get request :method) "PUT")
      (table :status 200 :body (text/of (try (count-bytes (get request :body)))))
      (table :status 200 :body (try (files/open "notes.txt" :read))))))

(let (file (try (files/open "notes.txt" :write)))
  (try (write-all file (buffer "a long text")))
  (close file))
(define listener (try (networking/listen "127.0.0.1" 0 60000)))
(define server (start http/serve listener answer (table :stream true)))
(define url (string "http://127.0.0.1:" (text/of (networking/listening-port listener)) "/"))

(define sent
  (try (http/request (table :url url :method "PUT" :body (files/open "notes.txt" :read)))))
(print (string (get sent :body)))
(define received (try (http/request (table :url url :stream true))))
(print (try (count-bytes (get received :body))))
(close (get received :body))
(close listener)
(try (files/delete "notes.txt"))
```

```output
11
11
```

- **Sending.** Any stream that can be read can be the `:body` of a response or of a request. Each piece goes as soon as it is read, in a chunk of its own, so a response can last for as long as its stream does. A client on HTTP/1.0 receives it until the connection closes. The library closes the stream in the end, also when it fails or is not read, as for `HEAD`.
- **When the stream that is sent gives an error,** `http/request` gives that error, and `http/serve` closes the connection without the end of the body, so that the client knows that a part is missing.
- `http/request` reads the response only after it sent the whole body. A server that answers with the stream it receives, as it comes, needs a client that reads and writes at the same time, or both wait for each other once the body is large.
- **Receiving.** With `:stream true`, in the options of `http/serve` or in the request for `http/request`, the `:body` is a stream, even when it is empty. There is no limit then, unless `:body-limit` gives one.
- In a server, the stream is valid until the response was sent. When the handler did not read it to its end, the connection closes after the response, as what was left could be of any size, and a client that is still sending may miss the response.
- In a client, close the stream when done, which closes the connection, or keeps it when the request had `:connections`.
- Reading gives an error of the kind `:body-too-large` when the body goes beyond the limit, and `:invalid-http` when it is not valid or ends too early. A handler that gives an error after that answers with 413 or 400, as with whole bodies.

### Connections that are used again

Each request opens a connection and closes it, unless it has `:connections`. Then the connection stays open for the next request to the same place, which saves connecting and, over `https`, most of the work:

```lisp
(use http)
(use networking)
(use standard-streams print)
(use text)

(define ports (cell (table)))
(define listener (try (networking/listen "127.0.0.1" 0 1000)))
(define server
  (start http/serve listener
         (function (request)
           (do
             (set-cell ports (put (cell-value ports) (get request :port) true))
             (table :status 200 :body (get request :path))))))
(define base (string "http://127.0.0.1:" (text/of (networking/listening-port listener))))

(define connections (http/connections (table :idle-limit 10000)))
(define ask
  (function (path)
    (string (get (try (http/request (table :url (string base path) :connections connections)))
                 :body))))
(print (map ask ["/a" "/b" "/c"]) (length (keys (cell-value ports))))
(close connections)
(close listener)
```

```output
["/a" "/b" "/c"] 1
```

| Option | Meaning | Without it |
| --- | --- | --- |
| `:idle-limit` | How long a connection waits for the next request, in milliseconds | 30,000 |
| `:count-limit` | The most connections that wait at the same time, whatever their servers. A new one takes the place of the oldest | 32 |

- Any number of fibers can use the same connections. Each request has one to itself until its response ends, so requests at the same time open as many as they need.
- Requests share a connection when they have the same scheme, host, port, `:trust` and `:limit`. One with `:upgrade` always opens its own.
- With `:stream true`, closing a body that was read to its end keeps the connection, and closing it before that closes the connection too.
- If the server closed a connection that was waiting, the request opens another. If it closes it just as the request arrives, `GET`, `HEAD`, `OPTIONS`, `PUT` and `DELETE` are sent once more, unless their body is a stream. Any other method, such as `POST`, gives the error, since the server may have done what it asked.
- The connections that wait do not keep a program from ending. Those that waited for too long close at the next request with the same value, or when it is closed.
- `close` closes those that wait, and those in use close when their responses end. A request with closed connections is a fault.

### Forms with files

A form of a browser that has files comes as `multipart/form-data`: one part for each field, with its name, its headers and its body. This server receives one, and a client writes it:

```lisp
(use http)
(use networking)
(use standard-streams print)
(use text)

(define receive-form
  (function (request)
    (let (parts (try (http/parse-multipart request)))
      (table :status 200
             :body (text/join (map (function (part)
                                     (string (get part :name) ": "
                                             (or (get part :file-name) (string (get part :body)))))
                                   parts)
                              ", ")))))
(define listener (try (networking/listen "127.0.0.1" 0 60000)))
(define server (start http/serve listener receive-form (table :body-limit 10000000)))
(define url (string "http://127.0.0.1:" (text/of (networking/listening-port listener)) "/"))

(define form
  (http/multipart-of
    [(table :name "title" :body "A photo")
     (table :name "photo" :file-name "sea.png" :headers (table "content-type" "image/png")
            :body (buffer 137 80 78 71))]))
(define response
  (try (http/request (table :url url :method "POST"
                            :headers (get form :headers) :body (get form :body)))))
(print (string (get response :body)))
(close listener)
```

```output
title: A photo, photo: sea.png
```

With files that do not fit in memory, `http/receive-parts` gives each body as a stream, which the action reads, for example into a file:

```lisp
(use http)
(use standard-streams print)

(define count-bytes
  (function (stream)
    (loop (total 0)
      (let (bytes (try (read stream)))
        (if bytes (again (+ total (length bytes))) total)))))

(define request
  (http/multipart-of [(table :name "first" :body "12345") (table :name "second" :body "123")]))
(print (http/receive-parts request
                           (function (part) [(get part :name) (count-bytes (get part :body))])))
```

```output
[["first" 5] ["second" 3]]
```

- A part is a table with `:name`, `:headers`, `:body` and, for a file, `:file-name`. Its headers do not have `content-disposition`, which holds the names. `http/multipart-of` takes the same, and `:headers` can be left out there. The names go in as text, so encoding them is not needed.
- **A `:file-name` comes from whoever sent it.** It can have `/` or `..`, or be empty, so never use it as a path without checking it.
- `http/parse-multipart` and `http/receive-parts` take a request, or any table with its `:headers` and its `:body`, whole or a stream. With a server that has `:stream true`, give it a `:body-limit`, since there is none then.
- The stream of a part is valid until the action returns. What it did not read is skipped. An error that the action gives ends the reading, and is the result.
- The options are `:count-limit`, the most parts, 100 unless given, and `:part-limit`, the most bytes in the body of each, without a limit unless given. The headers of a part have up to 8 KiB.
- The errors are `:too-many-parts`, `:part-too-large` and `:invalid-multipart`, for what is not a valid form. A handler that gives one of them, as with `try`, answers with 413 for the first two and with 400 for the last.
- In names, `http/multipart-of` writes a quote as `%22` and line breaks as `%0D` and `%0A`, as browsers do, and reading leaves them so. A part that is not as above is a fault.

### Compressed responses

A handler asks to compress a response, and a client asks to receive it so:

```lisp
(use http)
(use networking)
(use sequences)
(use standard-streams print)
(use text)

(define page (text/join (map (function (i) (string "row " (text/of i))) (sequences/range 0 1000)) "\n"))
(define listener (try (networking/listen "127.0.0.1" 0 60000)))
(define server
  (start http/serve listener (function (request) (table :status 200 :compress true :body page))))
(define url (string "http://127.0.0.1:" (text/of (networking/listening-port listener)) "/"))

(define opened (try (http/request (table :url url :decompress true))))
(print (= (string (get opened :body)) page))
(define raw (try (http/request (table :url url :headers (table "accept-encoding" "gzip")))))
(print (get (get raw :headers) "content-encoding") (< (length (get raw :body)) (length page)))
(close listener)
```

```output
true
gzip true
```

- **Do not compress a response that has a secret next to text that comes from outside,** such as a token in a page that repeats what was searched for. Over TLS, whoever sees the sizes of many such responses can find the secret. This is why each response asks for it, and not the server.
- With `:compress true`, the response is compressed with zstd or gzip, as the client prefers, if the body is whole and has at least 1 KiB. Otherwise it goes as it is: for a client that accepts neither, a body that is a stream, a status 206, or a response that already has `content-encoding`.
- The library adds `content-encoding`, and `vary: accept-encoding` to each response with `:compress true`, for the caches on the way. An `etag` becomes a weak one, with `W/` before it, when the body is compressed.
- With `:decompress true`, `http/request` sends `accept-encoding`, which the headers then cannot have, and gives the body decompressed, whole or as a stream, without `content-encoding` and `content-length` in the headers. A response in another format comes as it is.
- `:body-limit` holds for the bytes that arrive, whose error is `:body-too-large`, and for the decompressed ones, whose error is `:decompressed-too-large`. Data that is not valid gives `:invalid-compressed-data`.

### Redirects

- `http/request` follows redirects only with `:redirects`, the most of them that it may follow. One more gives an error of the kind `:too-many-redirects`. The `:url` of the response says where it came from.
- 303 goes on with `GET` and without the body, and so do 301 and 302 after `POST`. In any other case the method and the body are the same.
- The headers `authorization`, `cookie` and `proxy-authorization` do not go to another scheme, host or port.
- A redirect that cannot be followed is a response like any other: one from `https` to `http`, one without a valid location, and one that needs a stream to be sent again.
- `:body-limit` and `:redirects` are integers from zero on, and anything else is an error of the kind `:invalid-request`.

### Other protocols

A connection can leave HTTP for another protocol that both sides agree on, as that of *WebSockets* does:

```lisp
(use http)
(use networking)
(use standard-streams print)
(use text)

(define shout
  (function (stream)
    (let (bytes (try (read stream)))
      (if bytes
        (do (try (write-all stream (text/upper-case bytes))) (shout stream))
        nil))))
(define listener (try (networking/listen "127.0.0.1" 0 60000)))
(define server
  (start http/serve listener
         (function (request)
           (table :status 101 :headers (table "upgrade" "shout") :upgrade shout))))

(define url (string "http://127.0.0.1:" (text/of (networking/listening-port listener)) "/"))
(define response (try (http/request (table :url url :upgrade "shout"))))
(define stream (get response :body))
(try (write-all stream (buffer "hello")))
(print (get response :status) (string (try (read stream))))
(close stream)
(close listener)
```

```output
101 HELLO
```

- A response with the `:status` 101 has an `:upgrade`, a function, and no `:body`. The function receives the connection as a stream that reads and writes, which closes when the function ends. The response names the protocol in the header `upgrade`, and the library writes `connection`.
- The handler checks that the request asked for the protocol, in its header `upgrade`. A client on HTTP/1.0, or one that sent a body that the handler did not read, receives 400 instead.
- `:upgrade` in the request for `http/request` is the name of a protocol. If the server agrees, the response has the `:status` 101 and its `:body` is a stream that reads and writes. If not, it is a response like any other.

## WebSockets

The `websockets` library adds these functions, for conversations with messages in both directions over a connection that stays open (RFC 6455). ADR-065 in *Istle ADRs* explains their choices.

| Name | Meaning |
| --- | --- |
| `websockets/open` | `(websockets/open url options)`: connects to a server, and gives a websocket. The options are optional |
| `websockets/accept` | `(websockets/accept request action options)`: the response with which a handler of `http/serve` accepts a websocket, which the action then receives. The options are optional |
| `websockets/send-message` | `(websockets/send-message websocket message)`: sends a string as text, or a buffer as bytes, and gives `nil` once it left |
| `websockets/receive-message` | `(websockets/receive-message websocket)`: waits for the next message, and gives a string or a buffer, or `nil` once the other side closed the websocket |
| `websockets/close` | `(websockets/close websocket code reason)`: tells the other side that the conversation ends, waits for its answer, closes the connection and gives `nil`. The code, 1000 when left out, and the reason are optional |
| `websockets/protocol` | `(websockets/protocol websocket)`: the protocol that both sides agreed on, a string, or `nil` |

This server gives each message back, and a client talks to it in the same program:

```lisp
(use http)
(use networking)
(use standard-streams print)
(use text)
(use websockets)

(define echo
  (function (websocket)
    (let (message (try (websockets/receive-message websocket)))
      (if message
        (do (try (websockets/send-message websocket message)) (echo websocket))
        nil))))
(define listener (try (networking/listen "127.0.0.1" 0 60000)))
(define server
  (start http/serve listener (function (request) (websockets/accept request echo))))

(define url (string "ws://127.0.0.1:" (text/of (networking/listening-port listener)) "/echo"))
(define websocket (try (websockets/open url)))
(try (websockets/send-message websocket "hello"))
(print (try (websockets/receive-message websocket)))
(websockets/close websocket)
(print (get (error-data (websockets/send-message websocket "too late")) :kind))
(close listener)
```

```output
hello
:websocket-closed
```

- The URL is of `ws://`, or of `wss://` for TLS. The server speaks TLS with the option `:tls` of `http/serve`.
- The action runs in a fiber of its own, and the websocket closes when it ends: with the code 1000, or 1011 if it gave an error or faulted. The server reports a fault as that of a handler, and goes on.
- A message is received whole, even if the other side sent it in fragments.
- **The end.** `websockets/receive-message` gives `nil` when the other side closes with the code 1000 or 1001, or without one, and after this side closes. Any other end is an error, the same each time:

| Error | Meaning |
| --- | --- |
| `:websocket-closed` | The other side closed with another code. Its context has the `:code` and the `:reason`. The code is 1006 when the connection ended without closing |
| `:invalid-websocket` | The other side sent what the protocol does not allow, or text that is not UTF-8 |
| `:message-too-large` | A message was larger than the limit |
| `:timed-out` | The other side is gone, as below |

- `websockets/send-message` gives those errors too, and `:websocket-closed` when the conversation ended well.
- `websockets/close` waits for up to 5 seconds, and drops the messages that arrive meanwhile. The code is one that can be sent, such as 1000, 1001, 1008 or, for the meanings of a program, one from 3000 to 4999, and the reason has at most 123 bytes. `close` closes a websocket too, without waiting.
- **Pings.** The library answers those of the other side while a fiber waits in `websockets/receive-message`. When nothing arrives for as long as the limit of time of the connection, it sends a ping, and when nothing arrives for as long again, it gives `:timed-out`. A program that only sends should have a fiber that receives as well.
- **Several fibers** can send at the same time, and each message goes whole. `websockets/send-message` waits while the other side does not read. When several receive, each message goes to one of them.
- An address that expects a WebSocket answers 426 to a request that is not one, and 400 to one that is malformed.

| Option | Of | Meaning | When left out |
| --- | --- | --- | --- |
| `:message-limit` | both | The most bytes of a message that is received | 1 MiB in a server, 64 MiB in a client |
| `:protocols` | both | A vector of names of protocols, the preferred first. The server chooses the first of its own that the client offers | None |
| `:origins` | `websockets/accept` | A vector with the origins that may connect, such as `"https://example.com"`, or `:any` | Only the host and port of the request |
| `:headers` | `websockets/open` | More headers for the request, as in `http/request` | None |
| `:limit` `:trust` | `websockets/open` | As in `http/request` | None |

- **Origins.** A browser says which page connects, and lets any page connect to any server, with the cookies of the server. A page of another origin receives 403. A program that is not a browser usually says nothing, and is accepted, so the origin does not replace authentication.
- `websockets/open` gives an error of the kind `:websocket-refused`, with the `:status` in its context, when the server answers with anything but a websocket. It does not follow redirects. Its other errors are those of `http/request`.

## TLS

The `tls` library adds these functions, written in C over OpenSSL, which is loaded when one of them is first used, as with `cryptography`. ADR-029 in *Istle ADRs* explains their choices.

| Name | Meaning |
| --- | --- |
| `tls/client` | `(tls/client stream host options)`: speaks TLS as a client over a stream that reads and writes, usually a connection, and gives a new stream once the certificate of the host is checked. The options are optional |
| `tls/server` | `(tls/server stream options)`: speaks TLS as a server over a stream that reads and writes, with the certificate and the key that the options name, and gives a new stream once the client has started |

This client and this server talk in the same program, with a certificate that the server's own authority signed:

```lisp
(define listener (try (networking/listen "127.0.0.1" 8443 60000)))
(define server
  (start (function ()
           (let (connection (try (networking/accept listener))
                 secure (try (tls/server connection (table :certificate "server.pem"
                                                           :key "server-key.pem"))))
             (try (write-all secure (buffer "hello")))
             (close secure)))))

(define secure
  (try (tls/client (try (networking/connect "localhost" 8443 60000)) "localhost"
                   (table :trust "authority.pem"))))
(print (string (try (read-all secure))))
(close secure)
(close listener)
```

- Both functions pause the fiber until the handshake ends. The new stream owns the one below: closing it sends the closing message of TLS, if it can, and closes the one below, and a handshake that fails closes the one below too.
- The client checks the certificate against the authorities that the system trusts, and against the host, a name or an address as numbers. `(table :trust path)` in the options adds the authorities of a PEM file. Nothing skips the check.
- The options of `tls/server` are `:certificate`, a PEM file with the certificate followed by those of the authorities between it and the root, and `:key`, a PEM file with its private key. They are read at each call.
- TLS 1.2 and 1.3. A stream that ends without the closing message of TLS ends as any other.
- Limits of time and errors of the stream below pass through unchanged. The errors of TLS have the kinds `:untrusted-certificate`, with the `:host` and the `:reason` in their context, when the certificate fails the check, and `:tls-failure` for everything else, with the `:file` in their context when a certificate or a key cannot be read.

## System

The `system` library adds these functions, written in C. ADR-030 in *Istle ADRs* explains their choices.

| Name | Meaning |
| --- | --- |
| `system/start-process` | `(system/start-process program arguments options)`: starts a program with the arguments, a list or a vector of strings, and gives a table with the streams `:input`, `:output` and `:error` of the child and the `:process`. The arguments and the options are optional |
| `system/wait-process` | `(system/wait-process process)`: pauses the fiber until the child ends, and gives its exit status |
| `system/stop-process` | `(system/stop-process process)` or `(system/stop-process process :force)`: asks the child to end, or ends it, and gives `nil` without waiting |
| `system/environment-variable` | `(system/environment-variable name)`: the value of a variable of the environment, or `nil` if it is not set |

```lisp
(use standard-streams print)
(use system)

(let (child (try (system/start-process "sort" ["-r"])))
  (write-all (get child :input) (buffer "a\nb\nc\n"))
  (close (get child :input))
  (print (string (try (read-all (get child :output)))))
  (print (system/wait-process (get child :process))))
```

```output
c
b
a

0
```

- There is no shell: the arguments reach the program as they are. A program without `/` is searched in the `PATH` of the process.
- The options are `:directory`, where the child starts, and `:environment`, a table of strings that replaces the environment of the child. By default it has those of the process.
- The exit status is the integer that the child gave, or 128 plus the number of the signal that ended it. A status other than 0 is not an error.
- `system/stop-process` sends `SIGTERM`, or `SIGKILL` with `:force`, and does nothing to a child that has ended. A child that nothing refers to anymore is not stopped: its streams close and it is reaped once it ends.
- Writing to a child that closed its input gives `:write-failed`. The streams of a child are written as `<process-input>`, `<process-output>` and `<process-error>`, and the process as `<process>`.
- The errors of `system/start-process` have the kinds `:not-found`, for a program or a directory that does not exist, `:permission-denied`, `:start-failed`, `:invalid-path`, for a program or a directory with a null byte, and `:invalid-argument`, for an argument or a variable with one. A variable whose value is not valid UTF-8 gives `:invalid-text`.
- A wait learns that the child ended up to 50 ms late.

## Terminal

The `terminal` library adds these functions, written in C but for the first one. ADR-068 in *Istle ADRs* explains their choices.

| Name | Meaning |
| --- | --- |
| `terminal/take` | `(terminal/take action options)`: takes the terminal, calls the action with it and gives its value, once the terminal is as it was. The options are optional |
| `terminal/read-key` | `(terminal/read-key terminal limit)`: waits for a key and gives a table, or `nil` when no more can come. The limit, in milliseconds, is optional |
| `terminal/draw-screen` | `(terminal/draw-screen terminal lines options)`: shows the lines on the whole screen, and gives `nil`. The options are optional |
| `terminal/size` | `(terminal/size)`: a table with the `:columns` and the `:rows` of the terminal, or `nil` if the standard output is not one or its size is not known |
| `terminal/styled-text` | `(terminal/styled-text line options)`: a line of `terminal/draw-screen` as a string. The options are optional |
| `terminal/text-width` | `(terminal/text-width text)`: how many columns a string takes in a terminal |

This counts with the arrow up until `q` is pressed:

```lisp
(define count
  (terminal/take
    (function (terminal)
      (loop (count 0)
        (do
          (terminal/draw-screen terminal
                       [["Count: " (table :text (text/of count) :color :green :bold true)]
                        "The arrow up adds one, and q leaves."])
          (match (terminal/read-key terminal)
            (table :key "q") count
            (table :key :up) (again (+ count 1))
            other (again count)))))))
```

- **Taking.** The standard input and output must both be a terminal, or the error has the kind `:not-a-terminal`. With `:screen false` in the options, only the keys are taken: what the program writes stays on the screen, and `terminal/draw-screen` is a fault.
- **One at a time.** While something else in the process has the terminal, the error has the kind `:terminal-in-use`. That is also so while the REPL edits a line, or if the terminal was already in the mode that gives keys one by one. Any other failure to take it is `:terminal-failed`.
- **Giving back.** The terminal is given back when the action ends, with a value, an error or a fault, when its fiber is cancelled and when the program ends, by itself, with `exit`, with a fault, at a limit or by a signal such as `SIGTERM` or `SIGHUP`. Nothing can do it after `SIGKILL`, when the machine stops, or when the C stack overflows: the command `reset` does it by hand. A terminal that was given back cannot be used, which is a fault, also for a fiber that was waiting for a key.
- **Ctrl-C and Ctrl-Z** end and suspend the program, as always, with the terminal given back. A suspended program takes it again when it goes on. With `:interrupt false`, they are keys, and the program has to offer another way out. In the REPL, Ctrl-C ends the whole session while a program has the terminal.
- **Printing.** While the whole screen is taken, what `print` writes spoils it until everything is drawn again, and is lost when it is given back.

`terminal/read-key` gives a table that always has the same keys: `:key`, and `:control`, `:alt` and `:shift`, which are true or false.

- **Characters** have a string as their `:key`, with the case that was typed: `"a"`, `"A"`, `" "`, `"é"`. `:shift` is false for them, since a terminal does not tell. Ctrl with a letter gives it in lowercase, with `:control`.
- **Other keys** have a keyword: `:enter`, `:tab`, `:backspace`, `:escape`, `:up`, `:down`, `:left`, `:right`, `:home`, `:end`, `:page-up`, `:page-down`, `:insert`, `:delete`, and `:f1` to `:f12`.
- **Same bytes.** A terminal sends the same for Ctrl-I and Tab, Ctrl-M and Enter, and Ctrl-H and, in some, Backspace: they are `:tab`, `:enter` and `:backspace`. Other sequences, that no key above sends, are skipped.
- **A new size** arrives as the key `:resized`, and so does coming back after being suspended. `terminal/size` gives the size, and the next `terminal/draw-screen` draws everything.
- **Escape** starts the sequences of other keys, so it is a key of its own once nothing follows it for 50 ms. Over a connection with longer gaps, an arrow can arrive in pieces, as `[` with `:alt` and `"A"`. A program that is busy for longer finds what was typed meanwhile together, so Escape and then a letter can become that letter with `:alt`.
- **Limits.** When the limit runs out, the error has the kind `:timed-out`; 0 only looks, without pausing. A negative one is a fault. Without a limit, it waits for as long as it takes.
- **Fibers.** The others run while one waits for a key, and a fiber that waits can be cancelled. When several wait, each key goes to one of them.
- A pasted text arrives as its characters, one key each.

`terminal/draw-screen` receives the whole screen each time, a list or a vector of lines from the top, and writes only what changed. A line is a string, or a list or a vector of pieces, each a string or a table with its `:text` and any of these:

| Key | Meaning |
| --- | --- |
| `:color`, `:background` | The color of the text and of what is behind it: a name, an integer from 0 to 255 for one of the 256 colors, or a string such as `"#ff8000"` for any color |
| `:bold`, `:dim`, `:italic`, `:underline`, `:reverse` | True to show it so. Not every terminal has all of them |

- **Names of colors** are `:black`, `:red`, `:green`, `:yellow`, `:blue`, `:magenta`, `:cyan` and `:white`, and the same after `bright-`, as `:bright-red`. Each terminal chooses how these sixteen look.
- **What does not fit** is cut, and rows without a line are empty.
- **Text from outside is safe.** Control characters are left out, so nothing in a text can command the terminal. A tab is shown as a space.
- **Options.** `:cursor` is a vector with the column and the row where the cursor shows, counted from 0; without it, it is hidden. `:redraw true` writes everything, for when something else wrote on the screen.
- **Colors that a terminal lacks.** Unless the environment variable `COLORTERM` is `truecolor` or `24bit`, a color such as `"#ff8000"` becomes the closest of the 256. When `NO_COLOR` is set and not empty, there are no colors, and the other styles stay.

`terminal/styled-text` gives a line as text for `print`, with the sequences that show its styles only when the standard output is a terminal that understands them. `:styles` in the options, true or false, decides it instead, as for text that goes to `standard-streams/error`. Control characters are left out too, but for line breaks and tabs:

```lisp
(use standard-streams print)
(use terminal)

(print (terminal/styled-text [(table :text "error:" :color :red :bold true) " no such file"]))
(print (map terminal/text-width ["word" "漢字" "é"]))
```

```output
error: no such file
[4 4 1]
```

`terminal/text-width` counts two columns for the characters that Unicode calls wide, such as those of East Asia and most emoji, and none for marks that go over another character and for control characters. An emoji made of several, such as a family, counts as the sum of its parts, which some terminals show in fewer columns.

## Command line

The `command-line` library adds these functions, written in Istle. ADR-061 in *Istle ADRs* explains their choices.

| Name | Meaning |
| --- | --- |
| `command-line/parse-arguments` | `(command-line/parse-arguments command arguments environment)`: a table with the values that the arguments, a sequence of strings, give to a command, or an error. The last argument, a function that reads a variable of the environment, is needed only by options with a `:variable` |
| `command-line/help` | `(command-line/help command)`: a string that explains how to call the command |

A command is a table that describes its options and its arguments. This program keeps the arguments in a vector so that the example runs alone. One of your own passes `program-arguments`:

```lisp
(use command-line)
(use standard-streams print)
(use system)

(define command
  (table :name "backup"
         :description "Copies a directory."
         :options [(table :name :retries :type :integer :default 3 :variable "BACKUP_RETRIES"
                          :description "How many times to try")
                   (table :name :verbose :type :boolean :short "v"
                          :description "Shows each file")]
         :arguments [(table :name :source :description "What to copy")]))

(define run
  (function (arguments)
    (match (command-line/parse-arguments command arguments system/environment-variable)
      (error :invalid-arguments message) (print "backup:" message)
      (table :help true) (print (command-line/help command))
      (table :source source :retries retries :verbose verbose) (print source retries verbose))))

(run ["photos" "--retries=5" "-v"])
(run ["--retries" "many"])
(run ["--help"])
```

```output
photos 5 true
backup: --retries needs an integer, not "many"
Usage: backup [options] <source>

Copies a directory.

Arguments:
  <source>  What to copy

Options:
      --retries <integer>  How many times to try (default 3; or BACKUP_RETRIES)
  -v, --verbose            Shows each file
  -h, --help               Shows this help
```

A command has a `:name`, a string, and, optionally, a `:description` and sequences of `:options` and `:arguments`. Each option and each argument is a table:

| Key | Meaning | Without it |
| --- | --- | --- |
| `:name` | A keyword: the key of the value in the result. The option `:retries` is written `--retries` | It is a fault |
| `:description` | What the help says about it | Nothing |
| `:type` | `:string`, `:integer`, `:float` or, only for options, `:boolean` | `:string` |
| `:choices` | A sequence with the only values that it accepts | Any value of the type |
| `:default` | The value when none is given; with `:many`, a sequence | `nil`, `false` for a boolean, `[]` with `:many` |
| `:many` | With `true`, the option can repeat, or the last argument takes all that are left, and the value is a vector | One value |
| `:required` | Only for options: with `true`, leaving it out is an error | It can be left out |
| `:optional` | Only for arguments: with `true`, it can be left out, as with a `:default` | It is required |
| `:short` | Only for options: a string with one ASCII letter, as `"r"` for `-r` | Only the long form |
| `:variable` | Only for options: the variable of the environment that gives the value when the command line does not | None |

- An option takes its value as `--retries 5`, `--retries=5` or `-r 5`. It takes the next argument whatever it is, so `--offset -5` works.
- A boolean option is `true` when it is there. It never takes the next argument: `--verbose=false` turns it off.
- Options and arguments can come in any order. After `--`, everything is an argument, and `-` alone always is. An argument such as `-5` has to come after `--`.
- `--help` and `-h` exist in every command, and make the result `(table :help true)`, whatever else is there. Otherwise `:help` is `false`, and the result has a key for each option and argument.
- A value comes from the command line, then from the variable, then from the default. A variable that is empty counts as not set, and one for a boolean has to be `true` or `false`.
- What the user got wrong is an error of the kind `:invalid-arguments`, whose message is ready to show. Its context has the `:name` of the option or argument, or the `:text` of an unknown option or of an argument too many. Only the first problem shows. An error of the function that reads the environment is given as it is.
- A mistake in the description is a fault, whatever the arguments are, and so is a `:variable` without a function to read it.
- Neither function writes anything or ends the program, which chooses where the message goes and calls `exit` with a status.

## Isolated code

The `isolation` library adds this function, for code that a program does not trust, such as rules that others write. ADR-056 in *Istle ADRs* explains its choices.

| Name | Meaning |
| --- | --- |
| `isolation/evaluate` | `(isolation/evaluate source options)`: evaluates a source, a string or a buffer, in a context of its own, and gives a copy of its value, or an error. The options are optional |

```lisp
(use isolation)
(use standard-streams print)

(define discount
  (function (rule price)
    (isolation/evaluate rule (table :values (table :price price) :steps 10000))))

(print (discount "(if (> price 100) (- price 10) price)" 120))
(print (discount "(loop () (again))" 120))
(print (discount "(read-file \"/etc/passwd\")" 120))
```

```output
110
(error :limit-reached "isolated:1:10: the limit of steps was reached" (table :limit :steps))
(error :isolated-fault "isolated:1:2: undefined name: read-file")
```

The options are a table:

| Option | Meaning | Without it |
| --- | --- | --- |
| `:values` | A table whose keys, keywords, become global names in the code | No names |
| `:steps` | How many steps it can take, as *What the limits count* says below | 10,000,000 |
| `:memory` | How many bytes it can use, of which its libraries take up to half a megabyte once the code uses them | 67,108,864, which is 64 MiB |
| `:libraries` | A vector with some of `:text`, `:prelude`, `:sequences`, `:json`, `:binary`, `:text-patterns` and `:dates` | All of them |
| `:name` | What the messages of faults call the source, a string | `"isolated"` |

- The code reaches nothing outside, whatever libraries it has: no files, networks, processes, clock, randomness, streams or modules, nor the names of the program. Nothing of one call stays for the next.
- Only data goes in and out, as copies: `nil`, booleans, numbers, strings, buffers, keywords, and vectors and tables of them, up to 512 levels deep. Lists do not: `(sequences/concatenate [] items)` gives a vector with the elements of one.
- The errors have the kinds `:isolated-fault`, when the code faults or cannot be read; `:limit-reached`, with the `:limit` in its context: `:steps`, `:memory` or `:nesting`; `:invalid-result`, when the value is not data; and `:isolated-error`, when the value is an error, whose `error-data` is the context.
- A wrong call is a fault: an option that does not exist, a limit that is not from 1 to 1,000,000,000,000,000, a value that is not data, or a library without one that it needs, as `:dates` needs `:text` and `:prelude`.
- The call returns once the fibers that the code started have ended, and the other fibers of the program wait until then. Give few steps where others cannot wait.
- When the program itself has limits, all the steps given to the code count toward its own before the code starts, and the memory has to fit in what is left. Going past them is a fault.

### Limits of a program

`istle [--memory bytes] [--steps count] [--time milliseconds] file.ist [argument ...]` runs a program with limits, each one optional. Going past one is a fault, which ends the program with the exit status 1.

- Each limit is an integer greater than 0. That of memory can end in `K`, `M` or `G`, as in `--memory 64M`, for units of 1,024. Any other value ends with the exit status 2, and runs nothing.
- Steps and time count from when the program starts. Memory includes what the libraries take, less than a megabyte.
- The options come before the file; those after it go to the program. `istle test` has a `--time` of its own, for each test; the other commands and the REPL take no limits.

### What the limits count

| Limit | Counts | Once it is reached |
| --- | --- | --- |
| Memory: `--memory`, `:memory` | The bytes that the core allocated for the values, the code and the stacks, with those of the libraries | What the evaluation held is free again |
| Steps: `--steps`, `:steps` | A step for each call of a function and each turn of a loop, and for each element that some functions walk through, such as comparing, writing as text and reading JSON | Nothing else runs |
| Time: `--time` | Milliseconds of real time, even while every fiber waits | Nothing else runs |
| Nesting | Calls in progress at once in a fiber, always up to 100,000 | The program ends, or the isolated code or the supervised fiber does |

- Going past a limit is a fault that no program can intercept, but for that of nesting in a supervised fiber. In isolated code it ends only that code, and the program receives the error `:limit-reached`.
- The same code takes the same steps each time, so a limit of steps stops it at the same place on every machine. One of time does not.
- The names of `prelude`, `sequences`, `http`, `websockets`, `dates`, `command-line` and `terminal` take memory only once something uses one of them, so the limit can be reached there. Defining them spends no steps.
- ADR-055 in *Istle ADRs* explains these choices.

### What the limits do not promise

- **Functions in C are not interrupted.** One that blocks or takes long stops only when it returns, and the fault comes then. Searching in a long text, for example, is a single step.
- **Some memory is not counted:** what a library takes for itself, such as the buffers of a connection, and what reading, compiling and checking code take while they run. Use can go past the limit by one allocation before the fault.
- **Running out of memory ends the process.** The limit has to be below what the machine has.
- **A defect in the core or in a library is not contained.** Isolated code runs in the same process as the program, with the same memory.

For code that someone may have written to attack the program, the limits are the first barrier and not the only one: run it in a process of its own, with the limits and the permissions of the operating system, and end that process if it does not answer.

### What each library reaches

A program has the whole standard library, so it reaches everything below, and there is no permission to give or to take. Isolated code can have only the libraries of the first row:

| Library | Reaches |
| --- | --- |
| `text`, `sequences`, `prelude`, `json`, `binary`, `text-patterns`, `dates` | Nothing outside the code |
| `command-line` | Nothing outside the program |
| `compression` | Nothing but the streams that the program already has |
| `isolation` | Nothing outside: it runs code that has only libraries of the first row |
| `randomness` | Random bytes of the operating system |
| `cryptography` | Random bytes of the operating system, and a thread for each password while it is hashed |
| `event-loop` | Nothing by itself: it lets fibers wait, and has the clock of the limits |
| `memory` | Nothing outside the program: how much memory it uses, and the lines that made its cells |
| `clock` | The date, the running time, and waiting for as long as the program asks |
| `standard-streams` | The standard input, output and error of the process |
| `files` | Every file and directory that the process can read, write or delete |
| `networking` | Every address that the process can connect to or send datagrams to, listening on its ports, and every Unix socket that the process can open, which includes services of the machine such as that of Docker. It also creates the files of the Unix sockets where it listens, wherever the process can, and deletes those that it created |
| `tls` | The certificates and the files of certificates and keys that the program names |
| `http` | What `networking` and `tls` reach, and random bytes of the operating system |
| `websockets` | What `http` reaches, and random bytes of the operating system |
| `sqlite` | Every file that the process can read or write, as a database, since SQL can also open others, and threads |
| `system` | Starting any program and stopping those that it started, and the variables of the environment |
| `terminal` | The terminal of the process: its keys, its screen and its size, and the signals that end the process while it is taken |
| `repl` | The terminal, and the file of its history |

## Tests

`istle test [--name text] [--time milliseconds] [--runs count] [--seed number] path ...` runs the tests of files and directories. These names exist only there:

| Name | Meaning |
| --- | --- |
| `test` | `(test name body...)`: a test, which fails if the body faults or gives an error |
| `test-fault` | `(test-fault name text body...)`: a test that passes only if the body ends in a fault whose message contains the text |
| `after-test` | `(after-test function)`: calls the function, without arguments, when the test has ended, even by a fault |
| `limit-test-time` | `(limit-test-time milliseconds)`: gives the test this much time from now on, in place of its limit |
| `property` | `(property name (input generator ...) body...)`: a test that runs its body with many random inputs, as [Properties](#properties) describes |

```lisp test
(define share
  (function (total people)
    (assert (> people 0) "nobody to share with")
    (quotient total people)))

(test "shares in equal parts"
  (assert (= (share 12 4) 3))
  (assert (= (share 13 4) 3)))

(test-fault "refuses to share with nobody" "nobody to share with"
  (share 12 0))
```

```output
2 tests, 0 failures
```

A test that fails shows its name and why:

```text
failed: share-test.ist: shares in equal parts
  share-test.ist:7:3: in macro assert: assertion failed: (= (share 12 4) 4): got 3 and 4
2 tests, 1 failure
```

- Each test runs alone, in a file that was just evaluated again for it, so it does not see what another one changed. Keep slow work out of the top level of the file.
- The test ends when the fibers that it started have ended. A fault in one of them, or an error that nobody received, makes it fail.
- `exit` is a fault in a test, and `program-arguments` is empty.
- The names are strings, and two tests of a file with the same name are a fault. A test cannot be inside another, but a function can define tests: `(each (function (n) (test (string "case " (text/of n)) ...)) [1 2 3])`.
- The text of `test-fault` can be any part of the message as a program shows it, with the place and the calls.
- The exit status is 0 when every test passed, 1 when something failed and 2 for a wrong command line. A file that cannot be read or evaluated, or that has no tests, counts as a failure, and the next files still run.
- ADR-042 and ADR-063 in *Istle ADRs* explain the rest.

### Choosing what runs

- A directory stands for the files in it, and in the directories inside it, that end in `-test.ist`, in the order of their names. Names that start with `.` and links to directories are left out. A directory without such files is a failure.
- A file given by its own path runs whatever its name.
- Without a path, it takes the project of the current directory (*Projects and packages*).
- `--name text` runs only the tests whose name contains the text. Given more than once, any of the texts is enough. The last line then says how many were left out, as in `2 tests, 0 failures, 12 not chosen`, and choosing none is a failure.
- The options come before the paths.

### Time and cleaning up

Each test has 60 seconds, or what `--time` says, which include evaluating its file. Going past that is a failure, for `test-fault` too, and the next tests still run. A test that needs longer asks for it with `limit-test-time`.

A fault ends the body of a test, so what cleans up goes to `after-test`, as soon as there is something to clean:

```lisp test
(use files)

(define with-file
  (function (path action)
    (let (file (try (files/open path :write)))
      (do
        (after-test (function () (files/delete path)))
        (try (write-all file (buffer "one line")))
        (try (close file))
        (action path)))))

(test "reads what was written"
  (limit-test-time 5000)
  (with-file "notes.txt"
    (function (path)
      (assert (= (string (read-all (try (files/open path)))) "one line")))))

(test-fault "deletes the file after a fault" "a defect"
  (with-file "notes.txt" (function (path) (fault "a defect"))))

(test "finds no file from another test"
  (assert (not (files/exists? "notes.txt"))))
```

```output
3 tests, 0 failures
```

- The functions run from the last one to the first, once the fibers of the test have ended or it has failed. Each has the whole limit of time of the test. One that faults or gives an error makes the test fail, and the others still run.
- At the top level of a file, `limit-test-time` is for all its tests, and `after-test` for each time that the file is evaluated: once for each test and once more to find their names.
- Fibers that a failed test left behind run while one of these functions waits, and a fault in one of them ends that function.
- `after-test` is a fault inside one of these functions. Ctrl-C ends the command without calling any.
- A function in C that blocks is not interrupted before it returns.
- A module that uses these names works only under `istle test`. `istle check` and `istle lint` know them in files whose names start with `test-`, such as `test-helpers.ist`, which `istle test` does not run by itself.

### Properties

A property says what holds for any input of some shape. It runs its body 100 times, each with other random inputs, and fails if one of the runs does. The names of the inputs come in a list, as in `let`, each followed by what gives it:

```lisp test
(use sequences)

(define encode
  (function (text)
    (map (function (group) [(first group) (length group)])
      (reduce (function (groups byte)
                (let (latest (if (empty? groups) [] (get groups (- (length groups) 1))))
                  (if (= (first latest) byte)
                    (put groups (- (length groups) 1) (append latest byte))
                    (append groups [byte]))))
        []
        text))))
(define decode
  (function (groups)
    (reduce sequences/concatenate
      []
      (map (function ([byte count]) (map (function (unused-index) byte) (sequences/range 0 count)))
        groups))))

(define any-byte (function () (any-integer 0 256)))
(property "decoding gives back what was encoded" (bytes (any-vector any-byte))
  (assert (= (decode (encode bytes)) bytes)))
(property "an element is in the sequence"
  (numbers (any-vector any-integer 1 10)
   chosen (any-element numbers))
  (assert (not (empty? (filter (function (number) (= number chosen)) numbers)))))
```

```output
2 tests, 0 failures
```

When a run fails, the command looks for a smaller input that fails in the same place, and shows it:

```text
failed: small-test.ist: every number is small
  small-test.ist:2:31: in macro assert: assertion failed: (< number 100): got 100 and 100
    in function, called at small-test.ist:2:3
  numbers: [100]
  repeat with: --seed 48213
```

These functions are generators, and exist only where `property` does:

| Name | Meaning |
| --- | --- |
| `any-integer` | `(any-integer start end)`: an integer from the start up to the end, without the end. Without both, any integer |
| `any-float` | `(any-float start end)`: a float, in the same way |
| `any-boolean` | `(any-boolean)`: `true` or `false` |
| `any-string` | `(any-string start end)`: a string of any characters. Its count of characters goes from the start up to the end, without the end, and both are optional |
| `any-buffer` | `(any-buffer start end)`: a buffer of any bytes, whose length goes in the same way |
| `any-keyword` | `(any-keyword)`: a keyword of lowercase letters, digits and hyphens |
| `any-vector` | `(any-vector generator start end)`: a vector whose elements the generator gives, and whose length goes in the same way |
| `any-table` | `(any-table key-generator value-generator)`: a table whose keys and values the two generators give |
| `any-element` | `(any-element sequence)`: one of the elements of a list or a vector |
| `any-of` | `(any-of generator ...)`: what one of the generators gives |

- A function without arguments that calls generators is a generator too, such as `any-byte` above. The functions that receive a generator receive the function: `(any-vector any-integer)`, not `(any-vector (any-integer))`. The list of inputs has calls: `(text/number (any-integer))`.
- Only what gives the inputs can call a generator, as the inputs are all that a failure shows. Anywhere else it is a fault. An input can use the ones before it, and its name can be a pattern, as in `let`.
- Without limits, sizes are 7 on average. Small numbers are more likely than large ones, and the largest ones come now and then. The first element of `any-element`, and the first generator of `any-of`, count as the simplest.
- A property fails as a test does, by a fault or an error, never because its body gives `false`: use `assert`.
- `--runs count` runs each property this many times.
- `--seed number` gives the seed of the first run, and each run after it has the next one. The seed that a failure shows is that of the run that failed, so it fails at once with it. Without the option, the seed is a new one each time. A seed gives the same inputs as long as neither the generators nor the version of `istle` change.
- The runs of a property share the file, evaluated once: a cell of the top level keeps what the run before put in it. After a run that fails, the next one evaluates the file again. A failure that does not happen again alone gets no smaller input, and a line says that it depends on the runs before it, or on something outside, such as a clock.
- Each run waits for its fibers and then calls what it gave to `after-test`, before the next one. What it prints shows, also while looking for a smaller input.
- The limit of time of a test is for all the runs and the search together. When it is over during the search, the smallest input so far shows. A run that takes all the time that is left fails with its input as it was.
- A control character, which source code has no way to write, shows as `\x00`, with its number in hexadecimal, and a long input shows only its start.
- ADR-071 in *Istle ADRs* explains the rest.

## Checking

`istle check file.ist ...` reads, expands and compiles one or more files without running them, and shows what would fault if they ran. Given `greet.ist`:

```text
(define greet (function (name) (prnt "hello," name)))
(define pair (function (a b) [a b]))
(define first-pair (function () (pair 1)))
(print later)
(define later 1)
```

```text
greet.ist:1:33: undefined name: prnt
greet.ist:3:33: pair: expected 2 arguments, got 1
greet.ist:4:8: undefined name: later
1 file, 3 problems
```

- It finds what reading, macro expansion and the special forms refuse, names that are not defined, special forms and macros used as values, a `use` that would fault, and calls with a count of arguments that the function does not take, for functions written in Istle and those of the libraries.
- Code at the top level must find a name already defined, as when it runs. Code inside a function finds any name that the file defines, even later.
- A call at the top level is checked against the function that the name holds then. A call inside a function is checked only when the name has one definition: a single `define`, or a function of a library that the program never defines again. The functions of the core, such as `first`, check how many arguments they get only when they run.
- Nothing runs but the `define` of a macro, of a `function` and of a fixed value, alone or in a `do`, so that macros can expand. The macros of the program run as they would. A macro that needs a value that only running gives, such as that of `(define factor (+ 1 2))`, leaves its form *not checked*, which shows and is not a problem.
- The problems show in the order of their places, and those of a module once, with its own place. A file with an `export` is checked as a module.
- A file whose name ends in `-test.ist`, or starts with `test-`, has `test`, `test-fault`, `property`, its generators, `after-test` and `limit-test-time`, as under `istle test`, and every file has `exit`, `check-source`, `lint-source`, `names-in-source`, `source-files`, `format-source` and `program-arguments`.
- A value of a wrong type, and everything else that depends on what running computes, still faults only when it runs. A name used in a branch that never runs is a problem all the same.
- The exit status is 0 without problems, 1 when there are any, including a file that cannot be read, and 2 for a wrong command line. A program in a file named `check` runs as `./check`.
- Without files, it takes those of the project of the current directory, `project.ist` and `project-lock.ist` included (*Projects and packages*).
- `check-source` does the same from a program, `names-in-source` gives the definitions and the uses of names that the check finds, and *Istle Language Server* shows both in editors.
- ADR-047 in *Istle ADRs* explains the rest.

## Linting

`istle lint file.ist ...` warns about code that runs, but likely not as meant. It runs nothing, as `istle check`, and shows no problem that `istle check` finds. Given `area.ist`:

```text
(define double (function (x) (* 2 x)))
(define area
  (function (width height)
    (let (scale 2
          unused-log (print "area" width height))
      (* width height))))
(print (area 2 3) (table :unit "cm" :unit "m"))
```

```text
area.ist:1:9: unused name: double
area.ist:4:11: unused name: scale
area.ist:7:37: table: repeated key: :unit
1 file, 3 warnings
```

It warns about names that nothing reads:

- A name that a `let` or a `loop` binds. Parameters and the names inside patterns give no warning, as they are often there only for the shape.
- A global that the file defines and does not export. A function that only calls itself counts as unused. A name that `use` brings in, and a library that the file declares and never calls, give a warning too.
- A name that a `use` brings in.

And about forms that do nothing:

- A `try` around a fixed value, which is never an error. A fixed value is a number, a string, a keyword, a boolean, `nil`, a quoted form or a vector of those.
- A fixed value or a name that is not the last expression of a `do`, or of the body of a `function`, a `let` or a `loop`, whose value is dropped.
- An `if` whose condition is a fixed value.
- A key written twice in a `table`, where the last one wins.

The rest:

- A name that starts with `unused-` gives no warning. It says that the value is left out on purpose, such as that of `(let (unused-closed (close connection)) nil)`.
- Only what the file writes gives warnings: not the code that a macro makes, nor the modules that it uses. A name that reaches code through macros, or that a template or quoted data has, counts as read.
- A file with a malformed form gives no warnings about names, as those in the form are not known. A file that cannot be read shows why, as a problem.
- The exit status is 0 without warnings, 1 when there are any or a file cannot be read, and 2 for a wrong command line. A program in a file named `lint` runs as `./lint`.
- Without files, it takes those of the project of the current directory (*Projects and packages*).
- `lint-source` does the same from a program, and *Istle Language Server* shows the warnings in editors.
- ADR-054 in *Istle ADRs* explains the rest.

## Formatting

`istle format file.ist ...` writes files in the one layout of Istle code. It changes the space between forms, and nothing else: which forms start a line, the text of comments and that of strings stay as they were written. Given `greet.ist`:

```text
(define greet
    (function (name)   ; who to greet
  (print "hello,"
   name)
  ))
```

```text
(define greet
  (function (name) ; who to greet
    (print "hello,"
           name)))
```

- After `define`, `function`, `macro`, `let`, `loop`, `if`, `match`, `when`, `unless`, `use`, `export`, `test`, `test-fault` and names that start with `with-`, a form that starts a line goes two columns inside the list.
- In other calls it goes under the first argument, or two columns inside the list when that one starts a line too.
- In vectors, parameters, the names of `let` and `loop`, and lists that start with a number, a string, a keyword or a vector, it goes under the first element.
- There is one space between forms on a line, no space after an opening parenthesis or before a closing one, and at most one empty line in a row. A closing parenthesis starts a line only after a comment.
- Long lines stay long. There are no options.
- It shows the path of each file that it changed. `istle format --check file.ist ...` changes none, and shows those that are not in the layout.
- A file whose lists, vectors or strings are not closed, or that cannot be read for another reason of the kind, stays as it is, and its problem shows with its place. The next files are still formatted.
- The exit status is 0 when all went well, 1 for a file with a problem or, with `--check`, one that would change, and 2 for a wrong command line. A program in a file named `format` runs as `./format`.
- ADR-053 in *Istle ADRs* explains the rest.

`(format-source source)` gives the layout of a source, a string or a buffer, as a string. It gives an error of the kind `:invalid-source`, with the `:line` and the `:column` in its context, when the source cannot be laid out:

```lisp
(use standard-streams print)

(print (format-source "(define area (function (width height)\n(* width height)))"))
(print (get (error-data (format-source "(print 1")) :message))
```

```output
(define area (function (width height)
               (* width height)))

list is never closed
```

## Profiling

`istle profile file.ist [argument ...]` runs a program as `istle` does and, when it ends, shows in the standard error where its time went and what it allocated. It takes the same options for limits, and `--output file`, which also writes the whole profile to a file. ADR-086 in *Istle ADRs* explains its choices.

```text
Profile of main.ist: 53.4 ms, 50.7 ms of them in the processor, in 38 samples, and 15.0 MiB allocated

By function:
           own time       with its calls       allocated
     20.2 ms  39.8%       27.3 ms  53.9%         0.0 MiB  function
     15.3 ms  30.3%       23.4 ms  46.1%         0.0 MiB  total-of (main.ist:8)
      7.1 ms  14.0%        7.1 ms  14.0%        14.0 MiB  append
      4.9 ms   9.8%        4.9 ms   9.8%         0.0 MiB  get
      3.1 ms   6.1%        3.1 ms   6.1%         0.0 MiB  length
      0.0 ms   0.0%        0.0 ms   0.0%         0.6 MiB  (reading and compiling)
      0.0 ms   0.0%        0.0 ms   0.0%         0.3 MiB  table
      0.0 ms   0.0%        0.0 ms   0.0%         0.1 MiB  (between fibers)
      0.0 ms   0.0%       27.3 ms  53.9%         0.0 MiB  (top level) (main.ist)

By line:
               time       allocated
     27.3 ms  53.9%        13.4 MiB  main.ist:12
     23.4 ms  46.1%         0.0 MiB  main.ist:9
      0.0 ms   0.0%         0.9 MiB  main.ist:11

Memory at the end: 454.6 KiB in use, and 6934.3 KiB in the pools, of 14129 freed objects

By type:
      living
         218  string
        1905  list
          33  vector
        1000  table
         199  function
           3  resource
           2  cell
           6  frame
          67  code

By line that made cells:
       cells            kept
           1       126.7 KiB  main.ist:3
           1         0.1 KiB  main.ist:4
```

- **Time** is that of the processor, estimated from a sample about each millisecond. Waiting for the network, the disk or another program is of no function: the title has the real time, waiting included, before that of the processor. The time of other threads, as those that `sqlite` uses, is not there.
- **Own time** is that of the function itself, and the second column adds that of what it called. A function that calls itself counts once.
- **Allocated** is all that the function itself allocated, also what is free again. The total is exact, and the rest is estimated from a sample each 32 KiB or so. It counts what the limit of memory counts, as *What the limits count* says.
- **By function.** The place after a name is the line where the body of the function starts. Functions of the libraries have no place. Those without a name are `function`. `(top level)` is code outside any function, `(between fibers)` is choosing the next fiber and looking at what is ready, and `(reading and compiling)` is what comes before running.
- **By line.** The time of a function in C, or of a library, belongs to the line of the program that called it.
- **Memory at the end** is what the program still kept: the numbers of `memory/statistics` and `memory/cells`, as *Memory* describes them, with the 20 lines whose cells keep the most. After a signal, they are those of the last sample, without the cells: a server can print `memory/cells` itself.
- Each table shows the 20 with the most time.
- A tail call replaces the call it comes from, as in the message of a fault, so its caller is not in the second column for it. A fiber starts at its own function, not where `start` was called. The time of isolated code is that of `isolation/evaluate`.
- A program that is profiled executes up to a tenth more instructions. One that is not pays nothing for it.

The report also comes after `exit`, a fault and a limit. For a server, use Ctrl-C or `SIGTERM`: the report comes first, and then the signal ends the program.

The file is in the format of [pprof](https://github.com/google/pprof), compressed with gzip, and has every function and line, with the calls that led to them. [speedscope](https://www.speedscope.app) and `go tool pprof` open it:

```sh
istle profile --output profile.pb.gz main.ist
```

It is written over a file that is already there. If it cannot be, nothing runs and the exit status is 1.

## Debugging

`istle debug file.ist [argument ...]` runs a program, stops it where it is told to and shows what it was doing. It takes `--memory` and `--steps`, as *Limits of a program* says. ADR-089 in *Istle ADRs* explains its choices.

It first stops before anything runs, to choose where to stop:

```text
main.ist is about to start. Write help for the commands.
debug> stop-at main.ist:8
debug> continue
divide at main.ist:8, in fiber 1
>    8        (+ rest-of (/ a b)))))
debug> names
  rest-of  7
  a  17
  b  0
debug> continue
Fault: main.ist:8:18: /: division by zero
divide at main.ist:8, in fiber 1
>    8        (+ rest-of (/ a b)))))
```

| Command | What it does |
| --- | --- |
| `stop-at file.ist:12` | stops before this line runs, in any fiber |
| `remove file.ist:12` | no longer stops there |
| `stops` | lists where it stops |
| `continue` | goes on to the next stop |
| `step` | goes on to the next line, also in the functions that are called |
| `next` | goes on to the next line of this call, or of its caller once it ends |
| `finish` | goes on until this call ends |
| `calls` | lists the calls in progress, from the innermost one |
| `call 2` | looks at one of them |
| `names` | lists the local names that the call sees, the innermost first |
| `show name` | shows the whole value of a local or global name |
| `fibers` | lists the fibers and what each one waits for |
| `fiber 3` | looks at one of them |
| `source` | shows the lines around the call |
| `help` | lists the commands |
| `exit` | ends the program |

- An empty line repeats the last `step` or `next`. The end of the input, Ctrl-D, is `exit`.
- **Faults.** The program stops at every fault, also one that a supervised fiber keeps, with its calls and names still there. It cannot go on from it: `continue` lets it end what it would have ended.
- **Ctrl-C** stops the program as it runs or waits. A second one before it stops ends the program, for a function in C that takes too long.
- **Files.** A stop takes the path of the file or only its end, so `store.ist:12` is also line 12 of `source/store.ist`. A line without code is refused. One where only the last arguments of a call are, names or constants, has code but never starts to run.
- **Fibers.** `step`, `next` and `finish` follow the fiber that was running, also after looking at another one. The others run when it waits, and nothing runs while the program is stopped. Once the fiber ends, the step ends at the next line of any. Fibers have the numbers in which `start` made them, and 0 is the program itself.
- **Tail calls** replace the call they come from, so `next` at one goes on to the caller, and `calls` does not list the call that ended. When a function calls itself, `next` stops in the new turn.
- **Values that are gone.** A name whose value was used for the last time shows `(no longer kept)`, unless it is a number, a boolean, a keyword, a symbol or `nil`. To see it, stop at a line before that use.
- **Macros.** Code that a macro made is at the line of the call of the macro. Steps go over its expansion, and `stop-at` works inside the macro.
- **Libraries.** Their calls appear in `calls`, without places or names. Steps go through them, and stop in the functions of the program that they call.
- **Modules.** Their forms run as `use` loads them: `step` stops there, and `next` does not. Outside any function, `finish` goes on to the end of the file.
- **Time** goes on while the program is stopped, so timers and deadlines can pass meanwhile. For the same reason there is no `--time`.
- Code in `isolation/evaluate` does not stop, and a program that uses the `terminal` library shares the terminal with the debugger, which shows neither well.

The commands come from the terminal, and what they show goes to the standard error, so a program can read its standard input and write to its standard output as always. `--commands file` reads them from a file, for scripts:

```sh
istle debug --commands commands.txt main.ist
```

At the end of the file, the program goes on without stopping again. If the file cannot be read, or there is no terminal, nothing runs and the exit status is 1.

Editors debug with the same functions, through the adapter that *Istle Debug Adapter* describes. It starts the program with `--connect path`, which takes the commands from a Unix socket and answers in JSON. What goes through that socket can change with any version (ADR-091).

## Versions

`istle --version` shows the version of Istle, such as `istle 0.1.0`. One that ends in `-development` was built from the repository between versions.

- While the first number is 0, a new second number can break programs, and a new third one only corrects. After `1.0.0`, only a new first number can break them.
- The promise covers what this document describes, `project.ist` and `project-lock.ist`. It leaves out the texts of faults and errors, but not the kinds of errors, and the reports that `istle` writes for people. `CHANGELOG.md` says what each version changes.
- A name that is going to leave is first *deprecated*: this document says so and names what takes its place, and it goes on working for at least one version that could have broken it. No name is deprecated now.
- `:istle "0.1.0"` in a `project.ist` says that the project needs that version or a higher one. With an older Istle, using the project or getting it with `istle packages` is refused:

```text
project.ist:1:29: this project needs Istle 0.2.0 or later, and this is 0.1.0
```

`istle doctor` says whether the system has what Istle uses as it runs, which is OpenSSL and, for `istle packages`, `git`:

```text
istle 0.1.0, on Linux x86_64
OpenSSL 3.0.13: found
git: missing
  without it, these do not work: istle packages
  to have it: apt install git
```

- Everything else works without them. It installs nothing and uses no network.
- The exit status is 0 when nothing is missing, 1 when something is, and 2 for a wrong command line. A program in a file named `doctor` runs as `./doctor`.
- ADR-093 in *Istle ADRs* explains the rest.

## Other library functions and values

| Name | Library | Meaning |
| --- | --- | --- |
| `standard-streams/input` `standard-streams/output` `standard-streams/error` | `standard-streams` | The standard streams of the process |
| `standard-streams/print` | `standard-streams` | `(standard-streams/print value ...)`: does what `print-to` does, in the standard output |
| `repl/start` | `repl` | `(repl/start options)`: reads expressions from standard input and prints their values until the input ends. The options are optional |
| `repl/describe` | `repl` | `(repl/describe name)`: writes how a name is called and its documentation, and gives `nil` |
| `repl/name-description` | `repl` | `(repl/name-description symbol documentation)`: what `repl/describe` writes, as a string |

The `istle` executable itself defines `program-arguments`, a vector of strings with what comes after the file on the command line. It is empty in the REPL. It also defines `exit`: `(exit status)` ends the program at once with the status, an integer from 0 to 255, from any fiber, without waiting for the others or closing streams. In the REPL it ends the session.

`(check-source name source)`, also from the executable, checks a source, a string or a buffer, as `istle check` checks a file with that name, in a context of its own, so that nothing of one check stays for the next (ADR-048). It gives a vector with a table for each finding, in the order of their places: its `:kind`, `:problem` or `:not-checked`, its `:message` without the place, and the `:source`, `:line` and `:column` of the place, which are `nil` when the message has none. A name that ends in `-test.ist` has `test` and `test-fault`, and `use` finds modules from the directory of the name. A name or a source of another type is a fault.

```lisp
(use standard-streams print)

(print (map (function (finding) [(get finding :line) (get finding :message)])
            (check-source "pair.ist" "(define pair (function (a b) [a b]))\n(pair 1)")))
```

```output
[[2 "pair: expected 2 arguments, got 1"]]
```

`(lint-source name source)` gives in the same way what `istle lint` finds, with the `:kind` `:warning`, or `:problem` for a source that cannot be read (ADR-054):

```lisp
(use standard-streams print)

(print (map (function (finding) [(get finding :column) (get finding :message)])
            (lint-source "sum.ist" "(let (x 1 y 2) (print (+ x 1)))")))
```

```output
[[11 "unused name: y"]]
```

`(names-in-source name source)` gives the definitions and the uses of names in a source, checked as `check-source` checks it, in a context of its own (ADR-049). It gives a table:

- `:definitions`, a vector with a table for each definition: the built-ins first, in the order of their names, then the others in the order the check finds them. Each has its `:name`, its `:kind` (`:built-in`, `:function`, `:macro`, `:value`, `:parameter` or `:local`), the `:source`, `:line` and `:column` of the name, `nil` for a built-in; `:end-line` and `:end-column`, the last place where a parameter or a local name is seen, the start of the last element of the form that binds it, and `nil` for the others; `:parameters`, the parameters of a function or a macro written in Istle as text, or `nil`; `:exported`, whether the module of a global exports it; and `:documentation`, the text of a global or a special form, or `nil`.
- `:uses`, a vector with a table for each name that the source writes and code reads or calls, the names of `use` and `export` included: its `:name`, `:source`, `:line` and `:column`, and `:definition`, the position in `:definitions` of what it refers to, or `nil` for a built-in or a name not defined. A short name that `use` brought in from a library has the position of the built-in.
- `:readable`, whether the source could be read. One that cannot gives no definitions and no uses.

Names that a macro writes are not uses, and what a macro defines has the place of its call. A name that the source writes in the call of a macro is a use where the macro puts it in code, more than once if the macro copies it, and so is the name of the macro. The names of the modules that the source uses come with their places in those modules.

`(names-in-source name source texts)` takes the texts of modules from a table, by their paths, instead of from their files, as an editor needs before it saves them. Modules that are not in the table come from their files (ADR-067).

```lisp
(use standard-streams print)

(let (names (names-in-source "pair.ist" "(define pair (function (a b) [a b]))\n(pair 1 2)")
      definitions (get names :definitions))
  (each (function (found)
          (let (definition (and (get found :definition) (get definitions (get found :definition))))
            (print (get found :name) (get found :line) (get found :column) "->"
                   (and definition (get definition :kind)) (and definition (get definition :line))
                   (and definition (get definition :column)))))
        (get names :uses)))
```

```output
a 1 31 -> :parameter 1 25
b 1 33 -> :parameter 1 27
pair 2 2 -> :function 1 9
```

`(source-files directory)`, also from the executable, gives a vector with the paths of the files that end in `.ist` in a directory and in those inside it, in the order of their names. Files named `project.ist`, names that start with `.` and links to directories are left out, and so are directories inside it that cannot be read. It gives an error of the kind `:read-failed` when the directory itself cannot be read.

The errors of the standard streams have the kinds `:read-failed` and `:write-failed`. Closing one of these streams leaves the descriptor of the process open. The `event-loop` library adds no names: it lets fibers wait for streams and for time without keeping the processor busy.

`repl/start` writes the value of the last expression of each input to `standard-streams/output`, as in source code. The message of a fault goes to `standard-streams/error` and does not end the session. An error is written like any other value. The session ends when the REPL cannot write. Other fibers run while it waits for input, and the messages of their faults go to `standard-streams/error` too.

In a terminal that can edit lines, the REPL also helps to write them (ADR-051):

- Tab completes the name at the end of the line, with the global names and the special forms that start like it, one for each Tab, in the order of their names. After the last one comes what was typed. Inside a string or a comment there is nothing to complete.
- The arrows up and down go through the lines typed before, the latest 1,000 of them. A line that repeats the one before it is kept once.
- `(repl/start (table :history path))` keeps those lines in a file, also for later sessions. Each one is added as it is typed, only the owner of the file can read it, and a file with more than 1,000 is cut when it is opened. If the file cannot be used, the REPL says so once and goes on without it. A path with a null byte gives the error `:invalid-path`.

The REPL of `istle` starts with `(use standard-streams print)` and `(use repl describe)`, and every other library has to be declared, as in a file: a `use` holds until the session ends. It keeps the lines in `~/.istle-history`. The environment variable `ISTLE_HISTORY` gives another path, and an empty one turns the file off. Everything typed in the REPL stays there as plain text, passwords included.

`repl/describe` takes any name that `documentation` takes, in any program: a function, a macro, a value or a special form. It shows the parameters of what is written in Istle; the documentation of a function in C starts with how it is called. A private name of a module shows without its parameters. A name that is not defined is a fault, which `istle check` finds.

```lisp
(use repl)

(define area
  "The area of a rectangle."
  (function (width height) (* width height)))

(repl/describe area)
(repl/describe first)
```

```output
(area width height)
The area of a rectangle.
`(first sequence)`: the first element of a list or a vector, or `nil` if it is empty.
```
