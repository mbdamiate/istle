# Istle Tutorial

This tutorial teaches Istle from the first program to a complete one, one chapter at a time. Each chapter builds on the ones before it. *Istle Reference* describes every name in full; this tutorial shows how they fit together. If you come from an object-oriented or procedural language, *Istle Functional Tutorial* teaches how to think in a functional one.

A block of code followed at once by its output is an example that runs in `make test`, alone, as a program of its own. Save one in a file such as `example.ist` and run it with `./build/istle example.ist` to see the same output.

## 1. Running programs and the REPL

A program is a file with the extension `.ist`. Build Istle with `make`, write this in `hello.ist`, and run it with `./build/istle hello.ist`:

```lisp
(print "hello, world")
```

```output
hello, world
```

`./build/istle` with no file starts the REPL, which reads an expression, evaluates it and writes its value, until the input ends:

```text
> (+ 1 2)
3
> (print "hi")
hi
nil
```

The REPL writes `nil` after `hi` because `print` writes its arguments and then gives `nil`, the value that stands for nothing. Use the REPL to try what the following chapters show.

Whatever comes after the file on the command line reaches the program in `program-arguments`, a vector of strings. A semicolon starts a comment, which runs to the end of the line.

## 2. Values and expressions

Istle code is made of expressions. A number, a string or a keyword is an expression that gives itself. A list in parentheses is a call: its first element says what to call, and the others are the arguments.

```lisp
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

Lists and vectors hold several values. A vector is written between brackets, and a list is made with `list` or quoted with `'`, which gives code as data instead of evaluating it:

```lisp
(print [1 2 3] (list 1 2 3) '(1 2 3))
(print (first [1 2 3]) (rest [1 2 3]) (length "hello"))
(print '(+ 1 2) (+ 1 2))
```

```output
[1 2 3] (1 2 3) (1 2 3)
1 [2 3] 5
(+ 1 2) 3
```

## 3. Names and functions

`define` gives a value a global name. `fn` creates a function, with a list of parameters and a body:

```lisp
(define greeting "hello")
(define greet
  (fn (name)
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
(define hypotenuse-squared
  (fn (a b)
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
(define twice (fn (function value) (function (function value))))
(define adder (fn (amount) (fn (value) (+ value amount))))

(print (twice (adder 10) 1))
```

```output
21
```

A function takes exactly as many arguments as it has parameters, unless the last parameter is `(rest name)`, which receives the remaining ones in a list:

```lisp
(define label (fn (title (rest items)) (print title items)))

(label "fruits:" "apple" "pear")
(label "none:")
```

```output
fruits: ("apple" "pear")
none: ()
```

Names are words joined with hyphens, such as `hypotenuse-squared`, and a function that answers true or false ends in `?`, such as `empty?`. Istle prefers words to punctuation, and to the historical abbreviations of other Lisps: `first` and `rest`, never `car` and `cdr`.

## 4. Conditions, recursion and loop

`if` chooses between two expressions. Only `nil` and `false` count as false; everything else counts as true, `0` and the empty list too.

```lisp
(define describe
  (fn (number)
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

A function can call itself. A call in tail position, the last thing a function does, replaces the call that made it, so recursion in tail position never runs out of room:

```lisp
(define count-down
  (fn (n)
    (if (= n 0)
      (print "liftoff")
      (do (print n) (count-down (- n 1))))))

(count-down 3)

(define sum-to
  (fn (n total)
    (if (= n 0) total (sum-to (- n 1) (+ total n)))))

(print (sum-to 1000000 0))
```

```output
3
2
1
liftoff
500000500000
```

`loop` names values as `let` does and runs its body, which `again` starts once more with new values. It is a way to repeat inside a function without defining another:

```lisp
(define factorial
  (fn (n)
    (loop (i 1 result 1)
      (if (> i n)
        result
        (again (+ i 1) (* result i))))))

(print (factorial 10))
```

```output
3628800
```

`again` must be the last thing that its loop does, as in a tail call.

## 5. Sequences and the prelude

A sequence is a list or a vector, and the functions on sequences accept both and give back the type they receive. Code is made of lists, so lists are for code and vectors for everyday data: adding to the end of a vector is cheap.

```lisp
(define numbers [3 1 4 1 5 9 2 6])

(print (length numbers) (get numbers 2) (append numbers 5) (prepend 0 '(1 2)))
(print (sort < numbers) (reverse numbers) (take 3 numbers) (drop 5 numbers))
(print (range 0 5) (concatenate [1 2] [3] '(4)))
```

```output
8 4 [3 1 4 1 5 9 2 6 5] (0 1 2)
[1 1 2 3 4 5 6 9] [6 2 9 5 1 4 1 3] [3 1 4] [9 2 6]
[0 1 2 3 4] [1 2 3 4]
```

The prelude, written in Istle and always loaded, adds `map`, `filter`, `reduce` and `each`, which take a function and call it for each element:

```lisp
(define prices [12 -3 7 0 25])

(print (map (fn (price) (* price 2)) prices))
(print (filter (fn (price) (> price 0)) prices))
(print (reduce + 0 prices))
(each (fn (price) (print "price:" price)) (take 2 prices))
```

```output
[24 -6 14 0 50]
[12 7 25]
41
price: 12
price: -3
```

`reduce` calls its function with the result so far and each element, starting from the value given. Any function that takes two values fits, `+` included.

## 6. Tables and immutability

A table maps keys to values. Any value can be a key, but keywords are the usual choice:

```lisp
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

Because values never change, a value can be shared freely: no other part of the program can change it behind its back. Istle does not copy everything to give this: values share their parts, and a value that nothing else refers to is reused in place.

The order of the keys of a table is not guaranteed and changes from one run to the next. To go through them in order, sort them:

```lisp
(define stock (table "pears" 4 "apples" 10 "plums" 0))

(each (fn (fruit) (print fruit (get stock fruit)))
      (sort < (keys stock)))
```

```output
apples 10
pears 4
plums 0
```

When a program must keep something that changes, such as a counter shared by several fibers, a cell holds a value that `set-cell` replaces. Chapter 11 uses one.

## 7. Errors as values

A function that can fail, such as opening a file or reading a number, gives either its value or an error. An error is a value with a kind, a keyword that says what went wrong, and a message:

```lisp
(define reading (number "forty-two"))

(print (error? reading))
(print (get (error-data reading) :kind))
(print (number "42") (error? (number "42")))
```

```output
true
:invalid-number
42 false
```

Programs create their own errors with `error`. `try` gives the value of an expression, and if it is an error, returns that error at once from the current function, so it reaches the caller:

```lisp
(define parse-age
  (fn (text)
    (let (age (try (number text)))
      (if (< age 0)
        (error :invalid-age "an age cannot be negative" (table :age age))
        age))))

(define describe
  (fn (text)
    (let (age (parse-age text))
      (if (error? age)
        (string "no: " (get (error-data age) :message))
        (string "age " (text-of age))))))

(print (describe "36"))
(print (describe "-1"))
(print (describe "old"))
```

```output
age 36
no: an age cannot be negative
no: the text is not a number
```

An error that nobody receives ends the program. A fault, a defect in the program such as calling `+` with a string or dividing by zero, ends it too, with a message that says where it happened and which calls led there. Errors are for what can go wrong in a correct program; faults are for programs that are wrong.

## 8. Macros and templates

A macro receives code, not values, and gives the code to run in its place. A template writes that code: it is a copy of a form, with gaps that `fill` fills with a value and `fill-all` with each element of a list.

```lisp
(define if-not
  (macro (condition (rest body))
    (template
      (if (fill condition)
        nil
        (do (fill-all body))))))

(if-not (= 1 2)
  (print "one is not two")
  (print "as expected"))

(print (expand '(if-not ready (print "waiting"))))
```

```output
one is not two
as expected
(if ready nil (do (print "waiting")))
```

`expand` shows the code that a macro gives. The prelude defines `when`, `unless`, `and` and `or` in this way.

Names that a template binds with `let` or `fn` become unique, so they never collide with the names of the code that calls the macro:

```lisp
(define with-double
  (macro (value body)
    (template
      (let (doubled (* 2 (fill value)))
        (if (> doubled 10) :large (fill body))))))

(let (doubled "the caller's")
  (print (with-double 3 doubled)))
```

```output
the caller's
```

A macro must be defined before the code that uses it, at the top level of a file.

## 9. Modules

A program can be split into files. A module lists the names it offers with `export`, and keeps the others to itself. This is `geometry.ist`:

```lisp
(export area perimeter)

(define square (fn (x) (* x x)))
(define area (fn (side) (square side)))
(define perimeter (fn (side) (* 4 side)))
```

A file in the same directory brings in what it needs with `use`, with the path of the module without `.ist`:

```lisp
(use "geometry" area perimeter)

(print (area 3) (perimeter 3))
```

That program prints `9 12`. The names come in without a prefix, and `square` stays private to `geometry.ist`. A module runs once, the first time it is used, and a path is relative to the file that uses it, so `(use "shapes/circle" radius)` looks in a directory next to it.

## 10. Buffers, streams and files

A string holds text in UTF-8. A buffer holds any bytes: those of a file, or of a connection, which need not be text. `buffer` joins strings, buffers and bytes into a buffer, and `string` turns a buffer back into text:

```lisp
(define bytes (buffer "hi " 33))

(print bytes (length bytes) (get bytes 0))
(print (string bytes "!") (error? (string (buffer 255))))
```

```output
(buffer "hi !") 4 104
hi !! true
```

All input and output goes through streams, which `read`, `write` and `close` use. `standard-output` is a stream, and `print` writes to it. `write` may take only part of a buffer, so `write-all`, from the prelude, writes until nothing is left, and `read-all` reads until the end:

```lisp
(try (write-all standard-output (buffer "written directly\n")))
(print-to standard-error "to the error stream")
```

```output
written directly
to the error stream
```

`open-file` opens a file as a stream, to `:read`, `:write` or `:append`. A file is closed when nothing refers to it anymore, or by `close`:

```lisp
(define path "shopping.txt")

(try (write-all (try (open-file path :write)) (buffer "milk\nbread\n")))
(try (write-all (try (open-file path :append)) (buffer "eggs\n")))

(define items (split (trim (string (try (read-all (try (open-file path)))))) "\n"))
(print items (length items))

(try (delete-file path))
(print (file-exists? path))
```

```output
["milk" "bread" "eggs"] 3
false
```

Every operation on a file can fail, so each one goes through `try`. The program does not wait for one stream while another fiber has work to do, as the next chapter shows.

## 11. Fibers and channels

A fiber is a function that runs alongside the others. `start` creates one and gives it back, and `wait` gives its value once it ends. Fibers take turns on one thread: a fiber runs until it waits, for another fiber, a stream, a channel or the clock, or calls `pause`.

```lisp
(define worker
  (fn (name times)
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

`sleep` pauses a fiber for some milliseconds and lets the others run meanwhile:

```lisp
(define remind (fn (milliseconds text) (do (sleep milliseconds) (print text))))

(start remind 40 "later")
(start remind 10 "sooner")
```

```output
sooner
later
```

The program ends when every fiber has ended. A channel passes values from one fiber to another, in order, and `receive` pauses until there is one. After `close`, a channel gives what it still holds and then an error of the kind `:closed`. A cell holds a value that several fibers share:

```lisp
(define sum-all
  (fn (jobs total)
    (loop ()
      (let (job (receive jobs))
        (if (error? job)
          (cell-value total)
          (do (set-cell total (+ (cell-value total) job)) (again)))))))

(define jobs (channel 4))
(define total (cell 0))
(define adder (start sum-all jobs total))

(each (fn (job) (send jobs job)) (range 1 101))
(close jobs)
(print (wait adder))
```

```output
5050
```

`send` pauses when the channel is full, so the fiber that sends never gets far ahead of the one that receives.

`wait` can take a limit in milliseconds. When it runs out, `wait` gives an error of the kind `:timed-out` and the fiber goes on, unless `cancel` ends it. A cancelled fiber stops waiting, and its value is an error of the kind `:cancelled`:

```lisp
(define slow (start (fn () (do (sleep 1000) :done))))
(print (get (error-data (wait slow 10)) :kind))
(cancel slow)
(print (get (error-data (wait slow)) :kind))
```

```output
:timed-out
:cancelled
```

## 12. A complete program

This program counts the words of a file and prints the five most common, with how many times each appears. It reads the path from the command line:

```lisp
(define words-of
  (fn (text)
    (filter (fn (word) (not (empty? word)))
            (split (lower-case (replace (replace text "\n" " ") "\t" " ")) " "))))

(define count-words
  (fn (words)
    (reduce (fn (counts word) (put counts word (+ 1 (or (get counts word) 0))))
            (table)
            words)))

(define more-common?
  (fn (counts)
    (fn (a b)
      (or (> (get counts a) (get counts b))
          (and (= (get counts a) (get counts b)) (< a b))))))

(define report
  (fn (path)
    (let (text (try (string (try (read-all (try (open-file path))))))
          counts (count-words (words-of text)))
      (each (fn (word) (print (get counts word) word))
            (take 5 (sort (more-common? counts) (keys counts)))))))

(try (report (first program-arguments)))
```

`words-of` turns line breaks and tabs into spaces, splits the text at each space and drops the empty pieces that two spaces in a row leave. `count-words` builds a table from each word to its count, one new table per word. `more-common?` gives the function that `sort` needs: a word comes first when it is more common, or, at the same count, when it comes first in the alphabet, so the order never depends on the order of the keys. `report` puts it together, and every step that can fail goes through `try`, so an error reaches the top level, where it ends the program with its message.

To try it without a file of your own, this version writes one first and passes its path to `report`:

```lisp
(define words-of
  (fn (text)
    (filter (fn (word) (not (empty? word)))
            (split (lower-case (replace (replace text "\n" " ") "\t" " ")) " "))))

(define count-words
  (fn (words)
    (reduce (fn (counts word) (put counts word (+ 1 (or (get counts word) 0))))
            (table)
            words)))

(define more-common?
  (fn (counts)
    (fn (a b)
      (or (> (get counts a) (get counts b))
          (and (= (get counts a) (get counts b)) (< a b))))))

(define report
  (fn (path)
    (let (text (try (string (try (read-all (try (open-file path))))))
          counts (count-words (words-of text)))
      (each (fn (word) (print (get counts word) word))
            (take 5 (sort (more-common? counts) (keys counts)))))))

(try (write-all (try (open-file "poem.txt" :write))
                (buffer "The fibre of the istle\nis spun in the sun\n\tand the fibre holds\n")))
(try (report "poem.txt"))
(try (delete-file "poem.txt"))
```

```output
4 the
2 fibre
1 and
1 holds
1 in
```

From here, *Istle Reference* lists every special form and built-in function, including those this tutorial left out: networking, HTTP, TLS, JSON, binary data, dates, randomness and child processes.
