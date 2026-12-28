# Istle Tutorial

This tutorial teaches the core of Istle, from the first program to a complete one. Part 1 presents the language. Part 2 teaches how to think in functions, and is written for people who come from object-oriented and procedural languages. Part 3 goes on to macros, modules, tests and fibers. Each chapter builds on the ones before it.

Almost everything here belongs to the core. The rest comes from the standard library, which every program has, and is the little that makes it useful: `print`, and a few functions on sequences and text. *Istle Reference* describes every name in full.

A block of code followed at once by its output is an example that runs in `make test`, alone, as a program of its own. Save one in a file such as `example.ist` and run it with `./build/istle example.ist` to see the same output. Then change it and run it again: that is the quickest way to learn.

**Part 1: The language**

- [1. Running programs and the REPL](#1-running-programs-and-the-repl)
- [2. Values and expressions](#2-values-and-expressions)
- [3. Names and functions](#3-names-and-functions)
- [4. Conditions](#4-conditions)
- [5. Sequences and text](#5-sequences-and-text)
- [6. Tables](#6-tables)
- [7. Taking values apart](#7-taking-values-apart)

**Part 2: Thinking in functions**

- [8. What changes](#8-what-changes)
- [9. Expressions instead of statements](#9-expressions-instead-of-statements)
- [10. New values instead of changes](#10-new-values-instead-of-changes)
- [11. Recursion instead of loops](#11-recursion-instead-of-loops)
- [12. Say what, not how](#12-say-what-not-how)
- [13. Functions as values](#13-functions-as-values)
- [14. Composition](#14-composition)
- [15. Errors instead of exceptions](#15-errors-instead-of-exceptions)
- [16. From classes to data and functions](#16-from-classes-to-data-and-functions)
- [17. State without variables](#17-state-without-variables)

**Part 3: Going further**

- [18. Macros](#18-macros)
- [19. Modules](#19-modules)
- [20. Tests](#20-tests)
- [21. Fibers and channels](#21-fibers-and-channels)
- [22. A complete program](#22-a-complete-program)

## Part 1: The language

### 1. Running programs and the REPL

A program is a file with the extension `.ist`. Build Istle with `make`, write this in `hello.ist`, and run it with `./build/istle hello.ist`:

```lisp
(use standard-streams print)

(print "hello, world")
```

```output
hello, world
```

The first line says that the program uses `standard-streams`, the library for the input and the output of a program, and brings in its function `print`. The core of Istle does no input and no output, so all of it comes from the standard library, a set of libraries that is always there. Without the name after it, `(use standard-streams)` only declares the library, and the function is called by its whole name, `standard-streams/print`. This tutorial calls `print` by its short name, since every example uses it, and the functions of other libraries by the whole one, such as `text/trim`, which tells where each comes from.

`./build/istle` with no file starts the REPL, which reads an expression, evaluates it and writes its value, until the input ends:

```text
> (+ 1 2)
3
> (print "hi")
hi
nil
```

The REPL writes `nil` after `hi` because `print` writes its arguments and then gives `nil`, the value that stands for nothing. Use the REPL to try what the following chapters show. Tab completes the name being typed, and the arrow up brings back earlier lines, those of earlier sessions too, which `istle` keeps in `~/.istle-history`.

The REPL brings in `print` by itself. Other libraries need a `use` there too, once in each session.

A semicolon starts a comment, which runs to the end of the line.

### 2. Values and expressions

Istle code is made of expressions. A number, a string or a keyword is an expression that gives itself. A list in parentheses is a call: its first element says what to call, and the others are the arguments.

```lisp
(use standard-streams print)

(print 42 -7 1.5 "text" :keyword true false nil)
(print (+ 1 2) (* 2 3 4) (- 10 4) (/ 7 2))
(print (+ 1 (* 2 3)))
```

```output
42 -7 1.5 text :keyword true false nil
3 24 6 3.5
7
```

There are no rules of precedence: the parentheses say the order. Integers have 64 bits, and floats have a point or an exponent. `/` always gives a float; `quotient` and `remainder` divide integers.

```lisp
(use standard-streams print)

(print (quotient 7 2) (remainder 7 2) (/ 6 3) (round 2.5) (float 3))
(print (= 1 1) (= 1 1.0) (< 1 2) (< "apple" "banana"))
(print (type-of 1) (type-of 1.0) (type-of "a") (type-of :a) (type-of nil))
```

```output
3 1 2.0 3 3.0
true false true true
:integer :float :string :keyword :nil
```

`1` and `1.0` are not equal, because values of different types never are. An arithmetic result that does not fit in 64 bits is not wrapped around: it ends the program with a fault, as dividing by zero does.

Lists and vectors hold several values. A vector is written between brackets, and a list is made with `list` or with `quote`, which gives code as data instead of evaluating it:

```lisp
(use standard-streams print)

(print [1 2 3] (list 1 2 3) (quote (1 2 3)))
(print (first [1 2 3]) (rest [1 2 3]) (length "hello"))
(print (quote (+ 1 2)) (+ 1 2))
```

```output
[1 2 3] (1 2 3) (1 2 3)
1 [2 3] 5
(+ 1 2) 3
```

### 3. Names and functions

`define` gives a value a global name. `function` creates a function, with a list of parameters and a body:

```lisp
(use standard-streams print)

(define greeting "hello")
(define greet
  (function (name)
    (print greeting name)))

(greet "Ada")
(greet "Grace")
```

```output
hello Ada
hello Grace
```

A function gives the value of the last expression of its body. `let` names values for a part of the code only, and each value sees the names before it:

```lisp
(use standard-streams print)

(define hypotenuse-squared
  (function (a b)
    (let (a-squared (* a a)
          b-squared (* b b))
      (+ a-squared b-squared))))

(print (hypotenuse-squared 3 4))
```

```output
25
```

A function is a value like any other: it can be passed to another function, or created and returned by one.

```lisp
(use standard-streams print)

(define twice (function (fn value) (fn (fn value))))
(define adder (function (amount) (function (value) (+ value amount))))

(print (twice (adder 10) 1))
```

```output
21
```

A function takes exactly as many arguments as it has parameters, unless the last parameter is `(rest name)`, which receives the remaining ones in a list:

```lisp
(use standard-streams print)

(define label (function (title (rest items)) (print title items)))

(label "fruits:" "apple" "pear")
(label "none:")
```

```output
fruits: ("apple" "pear")
none: ()
```

A definition can also say what it is for, in a string between the name and the value. `documentation` gives the text back, and works with the names that come with Istle too, which makes the REPL a good place to ask:

```lisp
(use sequences)
(use standard-streams print)

(define half
  "The number divided by two."
  (function (number) (/ number 2)))

(print (documentation half))
(print (documentation sequences/sum))
```

```output
The number divided by two.
The sum of the numbers, 0 when there are none.
```

In the REPL, `describe` is shorter, and also shows how the name is called. In a file it comes from the `repl` library:

```lisp
(use repl describe)
(use sequences)

(describe sequences/sum)
```

```output
(sequences/sum sequence)
The sum of the numbers, 0 when there are none.
```

Names are words joined with hyphens, such as `hypotenuse-squared`, and a function that answers true or false ends in `?`, such as `empty?`. Istle prefers words to punctuation, and to the historical abbreviations of other Lisps: `first` and `rest`, never `car` and `cdr`.

### 4. Conditions

`if` chooses between two expressions. Only `nil` and `false` count as false; everything else counts as true, `0` and the empty list too.

```lisp
(use standard-streams print)

(define describe
  (function (number)
    (if (< number 0)
      "negative"
      (if (= number 0) "zero" "positive"))))

(print (describe -5) (describe 0) (describe 3))
(print (if 0 "0 is true" "0 is false") (if nil "yes" "no"))
```

```output
negative zero positive
0 is true no
```

`when` and `unless` run several expressions when a condition is true, or false. `and`, `or` and `not` combine conditions, and `do` evaluates expressions in order and gives the last value.

There is no loop here yet. Chapter 11 shows how to repeat.

### 5. Sequences and text

A sequence is a list or a vector, and the functions on sequences accept both and give back the type they receive. Code is made of lists, so lists are for code and vectors for everyday data: adding to the end of a vector is cheap.

```lisp
(use sequences)
(use standard-streams print)

(define numbers [3 1 4 1 5 9 2 6])

(print (length numbers) (get numbers 2) (append numbers 5) (prepend 0 (list 1 2)))
(print (sequences/sort < numbers) (sequences/reverse numbers) (sequences/take 3 numbers) (sequences/drop 5 numbers))
(print (sequences/range 0 5) (sequences/concatenate [1 2] [3] (list 4)))
```

```output
8 4 [3 1 4 1 5 9 2 6 5] (0 1 2)
[1 1 2 3 4 5 6 9] [6 2 9 5 1 4 1 3] [3 1 4] [9 2 6]
[0 1 2 3 4] [1 2 3 4]
```

`sequences/sort` receives the function that says which of two elements comes first, so `<` puts the smallest first. `get` counts from zero, and gives `nil` when there is no such element. Chapter 12 presents the functions that go through a whole sequence.

#### Text

`string` joins strings into a new one. `text/split` cuts one at each separator and gives a vector, `text/trim` takes the white space off both ends, `text/replace` changes every piece equal to another, and `text/lower-case` changes the letters. `text/number` reads a number from text, and `text/of` writes any value as text:

```lisp
(use standard-streams print)
(use text)

(print (string "fi" "bre") (text/split "a,b,c" ",") (text/trim "  both ends "))
(print (text/replace "a b c" " " "-") (text/lower-case "ISTLE"))
(print (+ 1 (text/number "41")) (string "total: " (text/of 42)))
```

```output
fibre ["a" "b" "c"] both ends
a-b-c istle
42 total: 42
```

### 6. Tables

A table maps keys to values. Any value can be a key, but keywords are the usual choice:

```lisp
(use standard-streams print)

(define ada (table :name "Ada" :born 1815))

(print (get ada :name) (get ada :died) (has? ada :born) (length ada))
(print (keys (remove ada :born)) (get (table [1 2] "a vector as a key") [1 2]))
```

```output
Ada nil true 2
[:name] a vector as a key
```

No function changes a value. `put` and `remove` give a new table and leave the old one as it was; `put` on a vector does the same:

```lisp
(use standard-streams print)

(define before (table :count 1))
(define after (put before :count 2))

(print (get before :count) (get after :count))

(define letters [:a :b :c])
(print (put letters 1 :x) letters)
```

```output
1 2
[:a :x :c] [:a :b :c]
```

Chapter 10 shows how to program this way.

The order of the keys of a table is not guaranteed and changes from one run to the next. To have them in order, sort them:

```lisp
(use sequences)
(use standard-streams print)

(define stock (table "pears" 4 "apples" 10 "plums" 0))

(print (sequences/sort < (keys stock)))
```

```output
["apples" "pears" "plums"]
```

`sequences/pairs` gives each key with its value, as a vector of two elements. The functions on sequences work on the pairs, and `sequences/sort-by` sorts by what a function gives for each element:

```lisp
(use sequences)
(use standard-streams print)

(define stock (table "pears" 4 "apples" 10 "plums" 0))
(define count-of (function (pair) (get pair 1)))

(print (sequences/sort-by count-of > (sequences/pairs stock)))
```

```output
[["apples" 10] ["pears" 4] ["plums" 0]]
```

### 7. Taking values apart

Often the first thing to do with a vector or a table is to name its parts. A pattern does it at once: write the value the way you would create it, with names where the parts are.

```lisp
(use standard-streams print)

(define ada (table :name "Ada" :born 1815 :languages ["English" "French"]))

(let ((table :name name :languages [native (rest others)]) ada)
  (print name "speaks" native "and" others))
```

```output
Ada speaks English and ["French"]
```

A pattern can be wherever `let`, `loop` and `function` take a name. In a function, it says which parts of its argument matter:

```lisp
(use standard-streams print)
(use text)

(define price-of
  (function ((table :price price :quantity quantity))
    (* price (or quantity 1))))

(print (price-of (table :price 20 :quantity 3)) (price-of (table :price 20)))
(print (map (function ([name age]) (string name ": " (text/of age))) [["Ada" 36] ["Grace" 85]]))
```

```output
60 20
["Ada: 36" "Grace: 85"]
```

A part that is missing is `nil`, as with `get`, and `or` gives another value for it. A value that is not a vector, a list or a table, as the pattern expects, is a fault.

#### Choosing by the shape

When a value can come in several shapes, `match` takes the value and then pairs of a pattern and a result. It gives the result of the first pattern that the value fits:

```lisp
(use standard-streams print)

(define area
  (function (shape)
    (match shape
      [:square side] (* side side)
      [:box width height] (* width height)
      (table :area known) known
      other 0)))

(print (area [:square 3]) (area [:box 2 5]) (area (table :area 7)) (area "a cloud"))
```

```output
9 10 7 0
```

Here a pattern can also have values, such as `:square`, which must be equal to the ones in that place. A name accepts anything, so `other`, at the end, is for all that is left. Without it, a value that fits no pattern is a fault, which is what you want when no other shape should ever come.

In `match`, a pattern asks for the exact shape: `[:box width height]` does not fit a vector with two elements or with four, and a table must have the keys. `(or ...)` accepts any of several values, and `where` adds a condition:

```lisp
(use standard-streams print)

(define days-in
  (function (month leap-year)
    (match month
      2 (if leap-year 29 28)
      (or 4 6 9 11) 30
      (where number (and (>= number 1) (<= number 12))) 31
      other nil)))

(print (days-in 2 true) (days-in 4 false) (days-in 12 false) (days-in 13 false))
```

```output
29 30 31 nil
```

Some values have no shape of their own to tell them apart, only a type. `(type :integer number)` fits any integer and names it, and `(or ...)` takes several types here too:

```lisp
(use standard-streams print)

(define size-of
  (function (value)
    (match value
      (type (or :integer :float) number) number
      (type :string text) (length text)
      (table :size (type :integer size)) size
      other nil)))

(print (size-of 2.5) (size-of "four") (size-of (table :size 7)) (size-of (table :size "big")))
```

```output
2.5 4 7 nil
```

The types are the keywords that `type-of` gives.

## Part 2: Thinking in functions

### 8. What changes

This part is for everyone, and above all for people who program in an object-oriented or procedural language. It starts from the habits you have, such as loops that update variables, objects that change, inheritance and exceptions, and shows what takes the place of each.

A procedural program is a list of orders that change memory: set this, add to that, repeat. An object-oriented one splits that memory among objects, each with the methods that change it. In both, to know what a line does you must know what ran before it.

A functional program is made of functions that receive values and give new ones. Nothing that exists changes, so a function called with the same arguments gives the same answer, and you can understand it by reading it alone. The few parts that must touch the world, such as files and the screen, stay at the edges.

This table is the map of this part and of the next one:

| What you do today | What you do in Istle | Chapter |
| --- | --- | --- |
| Run statements, then `return` | Write one expression, whose value is the answer | 9 |
| Assign to a variable or a field | Make a new value, and give it a name | 10 |
| Repeat with `for` and `while` | Call the function again in tail position, or use `loop` | 11 |
| Loop over an array or a list | `map`, `filter`, `reduce` and `each` | 12 |
| Pass an object for the sake of one method | Pass a function | 13 |
| Call one method after another | Compose functions | 14 |
| Throw and catch exceptions | Give errors as values, and propagate them with `try` | 15 |
| Write a class | Keep the data in a table, and the functions in a module | 16 |
| Override a method | Choose a function by the kind of the data | 16 |
| Keep state in fields | Pass the state along, or keep it in a cell or a fiber | 17, 21 |
| Generate code, or wait for a new version of the language | Write a macro | 18 |

### 9. Expressions instead of statements

In a procedural language, a statement does something and an expression is worth something. Istle has only expressions. `if` does not choose which lines run: it chooses which value it gives, so there is no need to declare a variable first and fill it in each branch.

```lisp
(use standard-streams print)

(define shipping
  (function (total)
    (if (>= total 10000) 0 1500)))

(define price-with-shipping
  (function (total)
    (+ total (shipping total))))

(print (price-with-shipping 4000) (price-with-shipping 12000))
```

```output
5500 12000
```

There is no `return` either. The value of a function is that of the last expression of its body, so there is one way out, at the end. Where you would return early from the middle, put the rest of the work in the other branch:

```lisp
(use standard-streams print)

(define discount
  (function (customer)
    (if (not (get customer :active))
      0
      (let (years (get customer :years))
        (if (>= years 5) 20 (* years 2))))))

(print (discount (table :active false :years 9)))
(print (discount (table :active true :years 3)))
(print (discount (table :active true :years 9)))
```

```output
0
6
20
```

`let` is where the local variables went. It names the steps of a calculation, each one built from those before it, and the names never receive another value. They are names for values, not boxes to put values in.

### 10. New values instead of changes

Nothing in Istle changes a number, a string, a vector or a table. `append`, `put`, `remove` and `sequences/sort` all give a new value and leave the old one alone. The first mistake of everyone who comes from other languages is to call one of them and expect the original to change:

```lisp
(use standard-streams print)

(define cart ["bread"])

(append cart "milk")
(print "after append:" cart)

(define fuller-cart (append cart "milk"))
(print "the new value:" fuller-cart "the old one:" cart)
```

```output
after append: ["bread"]
the new value: ["bread" "milk"] the old one: ["bread"]
```

The first `append` did its job, and its result was thrown away. **The result is the only thing that a function gives you**, so do something with it: name it, return it or pass it on.

To change several things, pass the result of each step to the next one:

```lisp
(use standard-streams print)

(define ada (table :name "Ada" :city "London" :visits 1))

(define moved (put (put ada :city "Turin") :visits 2))

(print (get moved :city) (get moved :visits))
(print (get ada :city) (get ada :visits))
```

```output
Turin 2
London 1
```

A change that depends on the current value, the `x += 1` of other languages, is a `sequences/update`. It receives the key and the function that computes the new value:

```lisp
(use sequences)
(use standard-streams print)

(define increment (function (number) (+ number 1)))

(define ada (table :name "Ada" :visits 1))

(print (get (sequences/update ada :visits increment) :visits) (get ada :visits))
```

```output
2 1
```

To change a value inside another one, such as the customer inside an order, you need a new customer, and then a new order that holds it. `sequences/put-in` and `sequences/update-in` make both. They receive the path to the value, with a key for each level, and `sequences/get-in` reads by the same path:

```lisp
(use sequences)
(use standard-streams print)

(define increment (function (number) (+ number 1)))

(define order
  (table :number 7
         :customer (table :name "Ada" :visits 1)))

(define updated (sequences/update-in order [:customer :visits] increment))

(print (sequences/get-in updated [:customer :visits]) (sequences/get-in order [:customer :visits]))
(print (sequences/get-in (sequences/put-in order [:customer :city] "Turin") [:customer :city]))
```

```output
2 1
Turin
```

What do you gain?

- **No surprises.** When you pass a table to a function, it cannot come back different. There is no need for defensive copies.
- **No order to remember.** `order` means the same on every line of the program.
- **History for free.** The old value is still there, so undoing is just going back to it, as chapter 17 shows.

And is it slow to copy everything? Istle does not: a new table shares with the old one the parts that are equal, and a value that nobody else refers to is reused in place. You write as if everything were copied, and the runtime avoids the copies when nobody could notice.

### 11. Recursion instead of loops

A `for` loop works by changing a counter and a total. Without variables to change, how do you repeat? By calling the function again, with other arguments.

#### Think of the smallest case

A recursive function answers two questions. When is the answer obvious? And, if it is not, how does the answer for something a little smaller help?

```lisp
(use standard-streams print)

(define sum
  (function (numbers)
    (if (empty? numbers)
      0
      (+ (first numbers) (sum (rest numbers))))))

(print (sum [10 20 30]))
```

```output
60
```

The sum of nothing is 0. The sum of anything else is its first number plus the sum of the rest. No step says how to go through the vector: the function says what a sum *is*. The calls unfold like this:

```text
(sum [10 20 30])
(+ 10 (sum [20 30]))
(+ 10 (+ 20 (sum [30])))
(+ 10 (+ 20 (+ 30 (sum []))))
(+ 10 (+ 20 (+ 30 0)))
60
```

#### Tail calls

Look at the shape of those lines: they grow. Each call has to wait for the next one, because there is still a `+` to do afterwards, and a call that waits takes room. With enough numbers, the program ends with the fault `evaluation is nested too deeply`.

The way out is to leave nothing to do afterwards. Carry the total so far as an argument, so that the last thing the function does is to call itself:

```lisp
(use sequences)
(use standard-streams print)

(define sum-onto
  (function (total numbers)
    (if (empty? numbers)
      total
      (sum-onto (+ total (first numbers)) (rest numbers)))))

(define sum (function (numbers) (sum-onto 0 numbers)))

(print (sum [10 20 30]))
(print (sum (sequences/range 0 200001)))
```

```output
60
20000100000
```

```text
(sum-onto 0 [10 20 30])
(sum-onto 10 [20 30])
(sum-onto 30 [30])
(sum-onto 60 [])
60
```

Now the lines do not grow. This is a tail call: a call in tail position, the last thing that its function does. Since the caller has nothing left to do, Istle puts the new call in its place, and a function can repeat this way forever. This is a rule of the language, not an optimization that may or may not happen.

An argument that carries the result so far, such as `total`, is called an accumulator. It is the variable that the loop would have changed. The difference is that each call has its own, and none of them ever changes.

#### Is it in tail position?

Ask: *when this call gives its value, does the function still have something to do with it?* If not, it is in tail position. These places are:

- the last expression of a function, a `let`, a `do` or a `loop`;
- either branch of an `if` that is itself in one of those places;
- the last expression of `when`, `unless`, `and` and `or`, which become `if`.

An argument of another call never is. `(+ 1 (count-items ...))` still has to add, and `(try (read-more ...))` still has to look for an error.

#### From a loop to a tail call

The change is mechanical, and after a few times you will write the result directly:

1. Each variable that the loop changes becomes a parameter.
2. The values they start with become the arguments of the first call.
3. The condition that ends the loop becomes an `if`, which gives the result.
4. The body becomes the new arguments: instead of `i = i + 1`, pass `(+ i 1)`.

Take the greatest common divisor. With a loop, you repeat while `b` is not zero, putting `b` in `a` and the remainder in `b`, and you need a temporary variable so as not to lose `a`. With a tail call, the new values are all computed before any of them is used, and the temporary variable goes away:

```lisp
(use standard-streams print)

(define greatest-common-divisor
  (function (a b)
    (if (= b 0)
      a
      (greatest-common-divisor b (remainder a b)))))

(print (greatest-common-divisor 1071 462))
```

```output
21
```

#### `loop` and `again`

A function that needs an accumulator often ends up as two: one for the caller, and one with the additional arguments. `loop` puts the second inside the first. It names the starting values, and `again` starts its body once more with new ones:

```lisp
(use standard-streams print)

(define digits-of
  (function (number)
    (loop (left number digits ())
      (if (< left 10)
        (prepend left digits)
        (again (quotient left 10)
               (prepend (remainder left 10) digits))))))

(print (digits-of 1815))
```

```output
(1 8 1 5)
```

Do not be misled by the name: `loop` changes no variable. It is a tail call to a function without a name, and `again` is only allowed where a tail call would be. If you put it anywhere else, Istle refuses the loop instead of letting it run out of room later.

#### Functions that call each other

Any call in tail position takes no room, not just those of a function to itself. This gives a simple way to write a machine with states: each state is a function, and changing state is calling another one. This one counts the pieces between quotes, and gives `nil` when a quote is not closed.

```lisp
(use standard-streams print)

(define outside-quotes
  (function (characters count)
    (if (empty? characters)
      count
      (if (= (first characters) "'")
        (inside-quotes (rest characters) count)
        (outside-quotes (rest characters) count)))))

(define inside-quotes
  (function (characters count)
    (if (empty? characters)
      nil
      (if (= (first characters) "'")
        (outside-quotes (rest characters) (+ count 1))
        (inside-quotes (rest characters) count)))))

(print (outside-quotes ["a" "'" "b" "'" "c" "'" "'"] 0))
(print (outside-quotes ["a" "'" "b"] 0))
```

```output
2
nil
```

#### When not to bother

Not every recursion should become a tail call. When the data is a tree, plain recursion follows its shape, and the depth is that of the tree, which is small even when the tree has many elements:

```lisp
(use standard-streams print)

(define size-of
  (function (entry)
    (if (has? entry :entries)
      (reduce (function (total inner) (+ total (size-of inner)))
              0
              (get entry :entries))
      (get entry :size))))

(define documents
  (table :name "documents"
         :entries [(table :name "letter" :size 12)
                   (table :name "photos"
                          :entries [(table :name "sea" :size 300)
                                    (table :name "sun" :size 250)])]))

(print (size-of documents))
```

```output
562
```

Use a tail call or a `loop` when the number of steps grows with the amount of data, and plain recursion when it follows something nested.

### 12. Say what, not how

Most loops do one of a few things. Once you can write the recursion, you will rarely need to, because the prelude, a part of Istle written in Istle itself, already did it:

| The loop | Use |
| --- | --- |
| Makes a new sequence, with one element for each element | `map` |
| Keeps some of the elements | `filter` |
| Combines all the elements into one result | `reduce` |
| Does something for each element, such as printing it | `each` |
| Counts from one number to another | `sequences/range`, with one of the above |
| Stops in the middle, or follows no sequence | `loop` or a tail call |

`map`, `filter` and `each` take a function and call it for each element:

```lisp
(use sequences)
(use standard-streams print)

(define prices [12 -3 7 0 25])

(print (map (function (price) (* price 2)) prices))
(print (filter (function (price) (> price 0)) prices))
(each (function (price) (print "price:" price)) (sequences/take 2 prices))
```

```output
[24 -6 14 0 50]
[12 7 25]
price: 12
price: -3
```

Each step can then have its own line and its own name. A procedural program would do all of the following in one loop, with an `if` and two variables:

```lisp
(use standard-streams print)

(define orders
  [(table :customer "Ada" :total 12000 :paid true)
   (table :customer "Grace" :total 8000 :paid false)
   (table :customer "Alan" :total 5000 :paid true)])

(define paid? (function (order) (get order :paid)))
(define total-of (function (order) (get order :total)))

(define paid-orders (filter paid? orders))

(print (map (function (order) (get order :customer)) paid-orders))
(print (reduce + 0 (map total-of paid-orders)))
```

```output
["Ada" "Alan"]
17000
```

#### `reduce` is the loop with an accumulator

`reduce` takes a function, a starting value and a sequence. The function receives the result so far and one element, and gives the next result. `(reduce + 0 numbers)` adds them all. It is the `sum-onto` of the last chapter, with the `+` and the 0 left for you to choose. The result can be anything, a table for example:

```lisp
(use standard-streams print)

(define group-by
  (function (key-of elements)
    (reduce (function (groups element)
              (let (key (key-of element))
                (put groups key (append (or (get groups key) []) element))))
            (table)
            elements)))

(define words ["pear" "fig" "plum" "kiwi" "nut"])
(define by-length (group-by length words))

(print (get by-length 3) (get by-length 4))
```

```output
["fig" "nut"] ["pear" "plum" "kiwi"]
```

`map` and `filter` are themselves a `reduce` that adds to a new sequence. When neither fits, try `reduce`, and when the function you give it gets hard to read, write a `loop`.

#### Stopping early

`map`, `filter`, `reduce` and `each` always go to the end, unless they meet an error. To stop at the first element that will do, write the loop:

```lisp
(use standard-streams print)

(define find
  (function (suitable? sequence)
    (loop (left sequence)
      (if (empty? left)
        nil
        (if (suitable? (first left))
          (first left)
          (again (rest left)))))))

(print (find (function (number) (> number 10)) [3 8 12 5 40]))
(print (find (function (number) (> number 99)) [3 8 12 5 40]))
```

```output
12
nil
```

`find` is now yours, and you never have to write that loop again. This is how functional programs grow: what repeats becomes a function that receives what varies.

### 13. Functions as values

In many object-oriented designs, an object exists only to carry one method: a comparator, a listener, a command, a strategy. In Istle you pass the function.

```lisp
(use sequences)
(use standard-streams print)

(define people
  [(table :name "Grace" :born 1906)
   (table :name "Ada" :born 1815)
   (table :name "Alan" :born 1912)])

(define by
  (function (key)
    (function (a b) (< (get a key) (get b key)))))

(define names-of (function (records) (map (function (record) (get record :name)) records)))

(print (names-of (sequences/sort (by :born) people)))
(print (names-of (sequences/sort (by :name) people)))
```

```output
["Ada" "Grace" "Alan"]
["Ada" "Alan" "Grace"]
```

`by` gives a function, and that function still knows which `key` it was made with. A function that remembers the names around it is called a closure. It does the work of an object with private fields set by its constructor: `key` is the field, `by` is the constructor, and calling the function is the only method.

Two small functions made this way are useful everywhere. One fixes the first argument of a function and leaves the other for later. The other gives the opposite of a question:

```lisp
(use standard-streams print)

(define with-first
  (function (fn first-argument)
    (function (second-argument) (fn first-argument second-argument))))

(define opposite
  (function (question?)
    (function (value) (not (question? value)))))

(define double (with-first * 2))
(define present? (opposite empty?))

(print (map double [1 2 3]))
(print (filter present? ["a" "" "b"]))
```

```output
[2 4 6]
["a" "b"]
```

A function can also wrap another to add behavior, as a decorator does. The wrapped function does not know, and neither does who calls it:

```lisp
(use standard-streams print)

(define announced
  (function (name fn)
    (function (value)
      (let (result (fn value))
        (print name value "->" result)
        result))))

(define square (announced "square" (function (number) (* number number))))

(print (+ (square 3) (square 4)))
```

```output
square 3 -> 9
square 4 -> 16
25
```

### 14. Composition

Object-oriented programs grow by adding methods to classes. Functional ones grow by connecting small functions: the result of one is the argument of the next. To connect them you need nothing new, only calls inside calls:

```lisp
(use standard-streams print)
(use text)

(define words-of (function (text) (text/split (text/trim (text/lower-case text)) " ")))

(print (words-of "  The Quick Fox "))
```

```output
["the" "quick" "fox"]
```

This reads from the inside out: lower case, then trim, then split. Chapter 18 shows how to write a long chain from top to bottom. When the same chain is needed as a function, make one that composes. Functions are values, so a chain of them is just a vector or a list, and running it is a `reduce`:

```lisp
(use standard-streams print)
(use text)

(define pipeline
  (function ((rest steps))
    (function (value)
      (reduce (function (result step) (step result)) value steps))))

(define dashed (function (text) (text/replace text " " "-")))
(define page-name (pipeline text/trim text/lower-case dashed))

(print (page-name "  Thinking In Functions "))
(print (map page-name ["First Page" " Second Page"]))
```

```output
thinking-in-functions
["first-page" "second-page"]
```

`page-name` is defined without a parameter and without a body. It says only which steps it is made of, in order, and a step can be tested, replaced or reused on its own.

For functions to connect easily:

- **Do one thing.** A function that calculates and prints cannot be in the middle of a chain. Calculate in one, and print in another.
- **Receive everything, return everything.** A step that reads a global cell, or leaves its result in one, connects to nothing.
- **Use common shapes of data.** Functions on vectors and tables work with each other. With a class for every concept, each needs its own methods.
- **Give a function what to do, instead of a flag.** `(report orders paid?)` accepts any question, and `(report orders true)` only the ones you thought of.

### 15. Errors instead of exceptions

An exception jumps out of the function to somewhere you cannot see from the call. In Istle, a function that can fail *returns* an error, a value like any other. An error has a kind, a keyword that says what went wrong, and a message. `error?` tells it from other values, and `error-data` gives a table to read:

```lisp
(use standard-streams print)
(use text)

(define reading (text/number "forty-two"))

(print (error? reading) (error? (text/number "42")))
(print (get (error-data reading) :kind))
(print (get (error-data reading) :message))
```

```output
true false
:invalid-number
the text is not a number
```

Programs create their own with `error`. `try` says, at the exact place, "if this is an error, return it from here"; otherwise, it gives the value:

```lisp
(use standard-streams print)
(use text)

(define parse-quantity
  (function (text)
    (let (quantity (try (text/number text)))
      (if (and (= (type-of quantity) :integer) (> quantity 0))
        quantity
        (error :invalid-quantity "a quantity must be a positive integer")))))

(define line-total
  (function (price text)
    (* price (try (parse-quantity text)))))

(define show
  (function (result)
    (match result
      (error kind message) (print "refused:" message)
      total (print "total:" total))))

(show (line-total 250 "4"))
(show (line-total 250 "-1"))
(show (line-total 250 "four"))
```

```output
total: 1000
refused: a quantity must be a positive integer
refused: the text is not a number
```

`match` with a pattern `(error kind message)` is the `catch`, which can also choose by the kind, as in `(error :not-found)`. The absence of `try` is what stops an error from going further. And an error is hard to lose by accident: one that nobody receives ends the program.

Errors and composition fit together. The functions of the prelude on sequences stop at the first error and give it, so the `pipeline` of chapter 14, which is a `reduce`, already stops at the first step that fails:

```lisp
(use standard-streams print)
(use text)

(define pipeline
  (function ((rest steps))
    (function (value)
      (reduce (function (result step) (step result)) value steps))))

(define check-even
  (function (value)
    (if (= (remainder value 2) 0)
      value
      (error :odd-number "expected an even number"))))

(define half-of (pipeline text/trim text/number check-even (function (value) (quotient value 2))))

(print (half-of " 42 "))
(print (get (error-data (half-of "7")) :kind))
(print (get (error-data (half-of "seven")) :kind))
```

```output
21
:odd-number
:invalid-number
```

Not everything is an error. Passing a string to `+`, or dividing by zero, is a fault: a defect in the program, which ends it with a message that says where it happened and which calls led there. Errors are for what can go wrong in a correct program. A fault has nothing to catch: fix the program. A service that has to go on meanwhile starts its work in supervised fibers, which *Istle Reference* describes.

Your functions can end the program too. `fault` refuses an argument that only a defect could have given, and `assert` states what the code takes for granted:

```lisp
(use standard-streams print)

(define average
  (function (numbers)
    (do
      (when (empty? numbers) (fault "average: expected at least one number"))
      (let (result (/ (reduce + 0 numbers) (length numbers)))
        (assert (= (type-of result) :float))
        result))))

(print (average [1 2 6]))
```

```output
3.0
```

`(average [])` would end the program with the message, and an assertion that is not met shows its own code. Ask who is wrong: if the world is, as with a file that is not there, give an error; if the program is, `fault`.

### 16. From classes to data and functions

A class joins three things: data, the functions that work on it, and a wall around both. In Istle they are separate, and you use each when you need it.

#### Data is a table, methods are functions

The object that a method receives without saying, `this` or `self`, becomes an ordinary argument. A method that changes the object becomes a function that gives a new one:

```lisp
(use standard-streams print)

(define new-account (function (owner) (table :owner owner :balance 0)))

(define deposit
  (function (account amount)
    (put account :balance (+ (get account :balance) amount))))

(define withdraw
  (function (account amount)
    (if (> amount (get account :balance))
      (error :insufficient-funds "the balance is too low" (table :amount amount))
      (put account :balance (- (get account :balance) amount)))))

(define empty-account (new-account "Ada"))
(define account (withdraw (deposit empty-account 100) 30))

(print (get account :owner) (get account :balance))
(print (get empty-account :balance))
(print (get (error-data (withdraw account 500)) :kind))
```

```output
Ada 70
0
:insufficient-funds
```

Nothing happened to `empty-account`, and a refused withdrawal cannot leave an account half changed, because no account ever changes.

#### The wall is a module

Private methods are the names that a module, a file of its own, does not offer to the others. Chapter 19 puts these accounts in one.

The fields of the table stay visible, and this matters less than it seems. The main reason to hide fields is to stop others from changing them, and here nobody can.

#### Polymorphism is choosing a function

Instead of one class for each shape, each with its `area`, the data says its kind, and a table says which function serves each kind:

```lisp
(use standard-streams print)

(define areas
  (table :rectangle (function (shape) (* (get shape :width) (get shape :height)))
         :square (function (shape) (* (get shape :side) (get shape :side)))))

(define area-with
  (function (functions shape)
    (let (fn (get functions (get shape :kind)))
      (if fn
        (fn shape)
        (error :unknown-shape "no area for this kind" (table :shape shape))))))

(define shapes
  [(table :kind :rectangle :width 3 :height 4)
   (table :kind :square :side 5)])

(print (map (function (shape) (area-with areas shape)) shapes))

(define more-areas
  (put areas :triangle
    (function (shape) (quotient (* (get shape :base) (get shape :height)) 2))))

(print (area-with more-areas (table :kind :triangle :base 6 :height 3)))
```

```output
[12 25]
9
```

A new kind is one more `put`. A new operation, such as the perimeter, is one more table of functions, and no existing code changes for it. With classes, a new operation would touch every one of them.

#### An interface is a table of functions

When some code needs several functions that belong together, pass them in a table. This is also how to replace a part of the program in a test:

```lisp
(use standard-streams print)
(use text)

(define checkout
  (function (services order)
    (let (charge (get services :charge)
          notify (get services :notify)
          receipt (try (charge (get order :total))))
      (notify (string "paid: " receipt))
      receipt)))

(define test-services
  (table :charge (function (amount) (string "receipt for " (text/of amount)))
         :notify (function (message) (print "would send:" message))))

(print (checkout test-services (table :total 4200)))
```

```output
would send: paid: receipt for 4200
receipt for 4200
```

#### Inheritance becomes composition

A subclass usually wants most of what its parent has, with something added or replaced. With tables, that is putting one over the other:

```lisp
(use standard-streams print)

(define put-all
  (function (base changes)
    (reduce (function (result key) (put result key (get changes key)))
            base
            (keys changes))))

(define employee (table :role "employee" :vacation 20 :access [:door]))
(define manager (put-all employee (table :role "manager" :access [:door :safe])))

(print (get manager :role) (get manager :vacation) (get manager :access))
```

```output
manager 20 [:door :safe]
```

It works for a table of functions too: `(put-all default-services (table :notify silent))` overrides one method. And to run what the parent did plus something else, call its function from yours, as `announced` did in chapter 13.

### 17. State without variables

Programs do have state: a game has a score, a server has sessions. A functional program does not deny it. It writes down how one state leads to the next, as a function that receives the state and what happened and gives the new state. Everything that happened is then a sequence, and the final state is a `reduce`:

```lisp
(use standard-streams print)

(define next-state
  (function (state event)
    (let (kind (get event :kind))
      (if (= kind :scored)
        (put state :score (+ (get state :score) (get event :points)))
        (if (= kind :lost-life)
          (put state :lives (- (get state :lives) 1))
          state)))))

(define start-state (table :score 0 :lives 3))

(define events
  [(table :kind :scored :points 50)
   (table :kind :lost-life)
   (table :kind :scored :points 20)])

(define final (reduce next-state start-state events))

(print "score" (get final :score) "lives" (get final :lives))
```

```output
score 70 lives 2
```

`next-state` needs no screen, keyboard or clock, so testing it is calling it. In a program that runs on, the state is a value of the main `loop`, and each round passes the next one to `again`.

#### Undo

Since old states are never destroyed, a list of them is a history. The newest comes first, because adding to the front of a list is cheap:

```lisp
(use standard-streams print)

(define write-text
  (function (history text)
    (prepend (string (first history) text) history)))

(define undo
  (function (history)
    (if (empty? (rest history)) history (rest history))))

(define history (write-text (write-text (list "") "hello") ", wrld"))

(print (first history))
(print (first (undo history)))
(print (first (write-text (undo history) ", world")))
```

```output
hello, wrld
hello
hello, world
```

With objects that change, undoing needs an inverse for each command. Here it is `rest`.

#### A cell, when something must really change

Sometimes passing the state along is not practical, as with a counter that distant parts of the program share. A cell holds a value, and `set-cell` makes it hold another:

```lisp
(use standard-streams print)

(define update-cell
  (function (holder change)
    (set-cell holder (change (cell-value holder)))))

(define new-counter
  (function ()
    (let (count (cell 0))
      (function () (update-cell count (function (number) (+ number 1)))))))

(define next-ticket (new-counter))
(define next-visitor (new-counter))

(next-ticket)
(next-ticket)
(print (next-ticket) (next-visitor))
```

```output
3 1
```

A cell in a closure is an object with a private field, and it brings back what objects bring: `next-ticket` gives a different answer each time. Use few, and near the edges. If you reach for a cell inside a calculation, there is almost always an accumulator that does the same. Chapter 21 shows another place for state that many use: a fiber that owns it.

#### Keep the edges thin

A useful rule for the whole program: read at the start, calculate in the middle, write at the end. The middle is made of pure functions, those that only turn arguments into a result. It is the larger part, and the easy one to test. The edges, which read files and print, have as few decisions as possible. Chapter 22 is built this way.

## Part 3: Going further

### 18. Macros

Functions take you a long way, but there is one thing they cannot do: decide whether their arguments are evaluated. By the time a function runs, they already were.

```lisp
(use standard-streams print)

(define unless-function
  (function (condition value)
    (if condition nil value)))

(define unless-macro
  (macro (condition body)
    (template
      (if (unquote condition) nil (unquote body)))))

(unless-function true (print "the function printed this anyway"))
(unless-macro true (print "the macro did not let this run"))
(unless-macro false (print "the macro let this run"))
```

```output
the function printed this anyway
the macro let this run
```

In other languages, only who makes the language can add an `if`. Here you can, because code is made of lists, the same ones that chapter 2 showed, and a macro is a function from code to code. It receives the code of its arguments, and gives the code to run in place of the call.

#### Code from a template

A template is code with gaps. The template quotes its code, and `unquote` marks a gap in it, for one piece of code. `unquote-splicing` marks a gap for all the pieces of a list. This macro adds a way to repeat:

```lisp
(use standard-streams print)

(define repeat-times
  (macro (count (rest body))
    (template
      (loop (left (unquote count))
        (when (> left 0)
          (unquote-splicing body)
          (again (- left 1)))))))

(define left "the caller's own name")

(repeat-times 2
  (print "left is" left))
```

```output
left is the caller's own name
left is the caller's own name
```

The macro uses the name `left`, and so does the caller, without trouble: the names that a template binds become unique. To share a name with the caller on purpose, put it in a gap: `(unquote (quote left))`.

#### Code as data

Since code is a list, the functions you already know work on it. Calls inside calls read from the inside out, as chapter 14 showed, and a macro can let you write the steps from top to bottom instead. This one takes each step and puts the code so far at its end, as the last argument. It is a `reduce` and an `append`, with no template at all:

```lisp
(use standard-streams print)

(define through
  (macro (value (rest steps))
    (reduce (function (code step) (append step code)) value steps)))

(define positive? (function (number) (> number 0)))
(define square (function (number) (* number number)))

(print
  (through [3 -1 4 -5]
    (filter positive?)
    (map square)
    (reduce + 0)))

(print (expand (quote (through numbers (filter positive?) (map square) (reduce + 0)))))
```

```output
25
(reduce + 0 (map square (filter positive? numbers)))
```

`expand` shows the code that a macro gives, and it is the first thing to try when one does not do what you expected. This is also why `map`, `filter`, `reduce`, `sequences/sort` and `sequences/take` receive the sequence last: it leaves the place of the previous step at the end.

A macro must be defined before the code that uses it, at the top level of a file. The prelude defines `when`, `unless`, `and` and `or` in this way.

#### When to write one

Write a function first. A macro is not a value, so it cannot be passed to `map`, and who reads the call has to know that it follows rules of its own. A macro is worth it when you need to:

- choose whether, when or how many times an argument is evaluated, as `unless` and `repeat-times` do;
- give names to the code of the caller;
- remove a repetition of form that no function can, as `through` does.

When you do write one, keep it small: let it arrange the code, and leave the work to a function that it calls.

### 19. Modules

A program can be split into files. A module is a file that lists the names it offers with `export`, and keeps the others to itself. This is `accounts.ist`, which keeps `valid-amount?` private:

```lisp
(export new-account deposit)

(define valid-amount? (function (amount) (> amount 0)))

(define new-account (function (owner) (table :owner owner :balance 0)))

(define deposit
  (function (account amount)
    (if (valid-amount? amount)
      (put account :balance (+ (get account :balance) amount))
      (error :invalid-amount "an amount must be positive"))))
```

A file in the same directory brings in what it needs with `use`, with the path of the module without `.ist`:

```lisp
(use standard-streams print)
(use "accounts" new-account deposit)

(print (get (deposit (new-account "Ada") 50) :balance))
```

That program prints `50`. A path in quotes is a module, and a name without them, as `standard-streams`, is a library of the standard library. A module runs once, the first time it is used, and a path is relative to the file that uses it, so `(use "bank/accounts" deposit)` looks in a directory next to it.

Code of another project is a *package*. A file `project.ist` says where it is, and `(use (package accounts) deposit)` then brings in names from it. *Istle Reference* explains both in Projects and packages.

A good module holds one kind of data and the functions that work on it, and exports as few names as it can.

### 20. Tests

A pure function is easy to test: call it, and say what it must give. `assert` says it, and `test` gives it a name. Tests go in a file of their own, such as `deposit-test.ist`, which would bring in with `use` what it tests. This one has it all, so that it runs alone:

```lisp test
(define deposit
  (function (balance amount)
    (if (> amount 0)
      (+ balance amount)
      (error :invalid-amount "an amount must be positive"))))

(test "adds the amount to the balance"
  (assert (= (deposit 100 50) 150)))

(test "refuses an amount that is not positive"
  (assert (error? (deposit 100 0)))
  (assert (error? (deposit 100 -5))))
```

```output
2 tests, 0 failures
```

Run it with `./build/istle test deposit-test.ist`. If `deposit` forgot to add, the first test would fail and show both values, and the second would still run:

```text
failed: deposit-test.ist: adds the amount to the balance
  deposit-test.ist:8:3: in macro assert: assertion failed: (= (deposit 100 50) 150): got 100 and 150
2 tests, 1 failure
```

Each test starts from a file evaluated again, so the order of the tests does not matter, even when they change a cell.

A wrong argument is often a fault, not an error, and a fault ends the program. `test-fault` expects one, with a part of its message:

```lisp test
(define share
  (function (total people)
    (assert (> people 0) "nobody to share with")
    (quotient total people)))

(test-fault "needs somebody" "nobody to share with"
  (share 10 0))
```

```output
1 test, 0 failures
```

Nothing after a fault runs, so a test that makes a file gives `after-test` a function that deletes it, which runs however the test ends:

```lisp test
(use files)

(test "keeps what was written"
  (let (file (try (files/open "notes.txt" :write)))
    (do
      (after-test (function () (files/delete "notes.txt")))
      (try (write-all file (buffer "one line")))
      (try (close file))
      (assert (= (get (try (files/details "notes.txt")) :size) 8)))))
```

```output
1 test, 0 failures
```

When there are many files, `./build/istle test .` finds those that end in `-test.ist` here and in the directories inside, and `--name deposit` before the path runs only the tests with that in their name. A test that takes more than a minute fails, unless it asks for more with `limit-test-time`.

Test the middle of the program, where the decisions are. If a function is hard to test, it probably touches the world, and chapter 17 says what to do with it.

### 21. Fibers and channels

A fiber is a function that runs alongside the others. `start` creates one and gives it back, and `wait` gives its value once it ends. Fibers take turns on one thread: a fiber runs until it waits, for another fiber or a channel for example, or calls `pause`.

```lisp
(use standard-streams print)

(define worker
  (function (name times)
    (loop (i 1)
      (when (<= i times)
        (print name i)
        (pause)
        (again (+ i 1))))
    (string name " done")))

(define first-fiber (start worker "a" 2))
(define second-fiber (start worker "b" 2))
(print (wait first-fiber) (wait second-fiber))
```

```output
a 1
b 1
a 2
b 2
a done b done
```

The program ends when every fiber has ended. Since only one fiber runs at a time, and none is interrupted before it pauses, a program needs no locks for what it does between two pauses.

#### Channels

A channel passes values from one fiber to another, in order. `send` puts a value in, and `receive` pauses until there is one. After `close`, a channel gives what it still holds and then an error of the kind `:closed`, which tells the receiver to stop:

```lisp
(use sequences)
(use standard-streams print)

(define sum-all
  (function (jobs)
    (loop (total 0)
      (let (job (receive jobs))
        (if (error? job)
          total
          (again (+ total job)))))))

(define jobs (channel 4))
(define adder (start sum-all jobs))

(each (function (job) (send jobs job)) (sequences/range 1 101))
(close jobs)
(print (wait adder))
```

```output
5050
```

This channel has room for 4 values, and `send` pauses when it is full, so the fiber that sends never gets far ahead of the one that receives. `(channel)` has no room: each `send` waits for a `receive`.

#### A fiber that owns the state

Chapter 17 kept state that changes in a cell. The other way is to give it to a fiber, as a value of its loop, and let others send it messages. No other part of the program can touch the state, and the messages are dealt with one at a time:

```lisp
(use standard-streams print)

(define run-account
  (function (messages)
    (loop (balance 0)
      (let (message (receive messages))
        (if (error? message)
          balance
          (if (= (get message :kind) :deposit)
            (again (+ balance (get message :amount)))
            (do (send (get message :reply) balance)
                (again balance))))))))

(define messages (channel))
(define account (start run-account messages))

(send messages (table :kind :deposit :amount 100))
(send messages (table :kind :deposit :amount 50))

(define reply (channel))
(send messages (table :kind :balance :reply reply))
(print "balance:" (receive reply))

(close messages)
(print "final:" (wait account))
```

```output
balance: 150
final: 150
```

`run-account` changes nothing: each round of the loop has its own `balance`.

#### Giving up

`cancel` ends a fiber that is no longer needed, and the value of that fiber becomes an error of the kind `:cancelled`:

```lisp
(use standard-streams print)

(define orders (channel))
(define waiter (start receive orders))

(pause)
(cancel waiter)
(print (get (error-data (wait waiter)) :kind))
```

```output
:cancelled
```

### 22. A complete program

This program receives the sales of a day as text, one per line, and reports the total of each product, along with the lines that it could not read. In a procedural language it would be one loop, with a table of totals, a list of problems and several `if`s inside. Here it is a few functions that each do one thing:

```lisp
(use sequences)
(use standard-streams print)
(use text)

(define through
  (macro (value (rest steps))
    (reduce (function (code step) (append step code)) value steps)))

; The middle: pure functions.

(define parse-sale
  (function (line)
    (let (parts (map text/trim (text/split line ","))
          [product quantity price] parts)
      (if (= (length parts) 3)
        (table :product product
               :quantity (try (text/number quantity))
               :price (try (text/number price)))
        (error :invalid-line "expected a product, a quantity and a price")))))

(define add-sale
  (function (totals sale)
    (let ((table :product product :quantity quantity :price price) sale
          amount (* quantity price))
      (put totals product (+ amount (or (get totals product) 0))))))

(define add-line
  (function (summary line)
    (let (sale (parse-sale line))
      (if (error? sale)
        (sequences/update summary :refused
          (function (refused)
            (append refused (string line ": " (get (error-data sale) :message)))))
        (sequences/update summary :totals (function (totals) (add-sale totals sale)))))))

(define summarize
  (function (text)
    (through (text/split text "\n")
      (filter (function (line) (not (empty? (text/trim line)))))
      (reduce add-line (table :totals (table) :refused [])))))

(define report-lines
  (function (summary)
    (let (totals (get summary :totals)
          describe (function (product) (string product ": " (text/of (get totals product)))))
      (sequences/concatenate
        (map describe (sequences/sort < (keys totals)))
        (map (function (problem) (string "refused " problem)) (get summary :refused))))))

; The edge: the only part that touches the world.

(define sales "pear, 3, 50\nfig, 10, 20\npear, 2, 50\nplum, many, 30\n\nfig\n")

(each print (report-lines (summarize sales)))
```

```output
fig: 200
pear: 250
refused plum, many, 30: the text is not a number
refused fig: expected a product, a quantity and a price
```

Look for what you learned:

- No value changes. `add-line` receives a summary and gives another, and it is the `next-state` of chapter 17 with another name.
- No loop is written by hand. `reduce` goes through the lines, and `map` through the products.
- A line that cannot be read is a value. `parse-sale` uses `try` to give up at the first problem, and `add-line` decides what to do with it. Calling `parse-sale` with `map` would not do, because `map` stops at the first error.
- Only the last line prints. To take the sales from somewhere else, or send the report elsewhere, change that line and the one before it.

#### Reading the command line

The edge of a program is also where its arguments arrive. A table describes them, and `command-line/parse-arguments` gives a table with their values, or an error with a message for whoever typed them:

```lisp
(use command-line)
(use standard-streams print)
(use text)

(define command
  (table :name "sales"
         :options [(table :name :top :type :integer :default 10
                          :description "How many products to show")]
         :arguments [(table :name :file :description "The sales of the day")]))

(define describe
  (function (arguments)
    (match (command-line/parse-arguments command arguments)
      (error kind message) (string "sales: " message)
      (table :help true) (command-line/help command)
      (table :file file :top top) (string "the best " (text/of top) " of " file))))

(each print (map describe [["monday.txt" "--top" "3"] ["--top" "few"] ["monday.txt"]]))
```

```output
the best 3 of monday.txt
sales: --top needs an integer, not "few"
the best 10 of monday.txt
```

The description is data, so the help comes from it too, and `describe` can be tested by calling it. A real program passes `program-arguments`, the vector with what came after its file.

## Where to go from here

The habit changes faster than it seems. When you get stuck, ask these questions:

- *Which variable do I want to change?* Make it a parameter of a tail call, or the accumulator of a `reduce`.
- *Which object do I want to create?* Make a table, and a function that receives it.
- *Where does this result go?* If nobody receives it, the call did nothing, unless it touches the world.
- *Can I test this function by only calling it?* If not, take out the part that touches the world.

This tutorial stayed with the core of the language. *Istle Reference* describes every name, including those it left out: buffers and streams, and the parts of the standard library for files, time, networking, HTTP, TLS, JSON, binary data, text patterns, cryptography, dates, the command line, randomness and child processes.
