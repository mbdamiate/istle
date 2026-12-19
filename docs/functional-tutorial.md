# Istle Functional Tutorial

This tutorial is for people who already program in an object-oriented or procedural language, and want to learn to think in a functional one. It starts from the habits you have, such as loops that update variables, objects that change, inheritance and exceptions, and shows what takes the place of each in Istle.

It assumes the first chapters of *Istle Tutorial*, up to tables: how to call and define functions, and what a vector and a table are. *Istle Reference* describes every name in full.

As in *Istle Tutorial*, a block of code followed at once by its output is an example that runs in `make test`, alone, as a program of its own. Change them and run them again: that is the quickest way to learn.

## 1. What changes

A procedural program is a list of orders that change memory: set this, add to that, repeat. An object-oriented one splits that memory among objects, each with the methods that change it. In both, to know what a line does you must know what ran before it.

A functional program is made of functions that receive values and give new ones. Nothing that exists changes, so a function called with the same arguments gives the same answer, and you can understand it by reading it alone. The few parts that must touch the world, such as files and the screen, stay at the edges.

This table is the map of the tutorial:

| What you do today | What you do in Istle | Chapter |
| --- | --- | --- |
| Run statements, then `return` | Write one expression, whose value is the answer | 2 |
| Assign to a variable or a field | Make a new value, and give it a name | 3 |
| Repeat with `for` and `while` | Call the function again in tail position, or use `loop` | 4 |
| Loop over an array or a list | `map`, `filter`, `reduce` and `each` | 5 |
| Pass an object for the sake of one method | Pass a function | 6 |
| Call one method after another | Compose functions | 7 |
| Write a class | Keep the data in a table, and the functions in a module | 8 |
| Override a method | Choose a function by the kind of the data | 8 |
| Keep state in fields | Pass the state along, or keep it in a cell or a fiber | 9 |
| Throw and catch exceptions | Give errors as values, and propagate them with `try` | 10 |
| Generate code, or wait for a new version of the language | Write a macro | 11 |

## 2. Expressions instead of statements

In a procedural language, a statement does something and an expression is worth something. Istle has only expressions. `if` does not choose which lines run: it chooses which value it gives, so there is no need to declare a variable first and fill it in each branch.

```lisp
(define shipping
  (fn (total)
    (if (>= total 10000) 0 1500)))

(define price-with-shipping
  (fn (total)
    (+ total (shipping total))))

(print (price-with-shipping 4000) (price-with-shipping 12000))
```

```output
5500 12000
```

There is no `return` either. The value of a function is that of the last expression of its body, so there is one way out, at the end. Where you would return early from the middle, put the rest of the work in the other branch:

```lisp
(define discount
  (fn (customer)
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

## 3. New values instead of changes

Nothing in Istle changes a number, a string, a vector or a table. `append`, `put`, `remove` and `sort` all give a new value and leave the old one alone. The first mistake of everyone who comes from other languages is to call one of them and expect the original to change:

```lisp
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
(define ada (table :name "Ada" :city "London" :visits 1))

(define moved (put (put ada :city "Turin") :visits 2))

(print (get moved :city) (get moved :visits))
(print (get ada :city) (get ada :visits))
```

```output
Turin 2
London 1
```

A change that depends on the current value, the `x += 1` of other languages, deserves a function of its own. It receives the function that computes the new value:

```lisp
(define update-key
  (fn (record key change)
    (put record key (change (get record key)))))

(define increment (fn (number) (+ number 1)))

(define order
  (table :number 7
         :customer (table :name "Ada" :visits 1)))

(define updated
  (update-key order :customer
    (fn (customer) (update-key customer :visits increment))))

(print (get (get updated :customer) :visits))
(print (get (get order :customer) :visits))
```

```output
2
1
```

The same function reaches a value inside another one: to change the customer inside an order, make a new customer, and then a new order that holds it.

What do you gain?

- **No surprises.** When you pass a table to a function, it cannot come back different. There is no need for defensive copies.
- **No order to remember.** `order` means the same on every line of the program.
- **History for free.** The old value is still there, so undoing is just going back to it, as chapter 9 shows.

And is it slow to copy everything? Istle does not: a new table shares with the old one the parts that are equal, and a value that nobody else refers to is reused in place. You write as if everything were copied, and the runtime avoids the copies when nobody could notice.

## 4. Recursion instead of loops

A `for` loop works by changing a counter and a total. Without variables to change, how do you repeat? By calling the function again, with other arguments.

### Think of the smallest case

A recursive function answers two questions. When is the answer obvious? And, if it is not, how does the answer for something a little smaller help?

```lisp
(define sum
  (fn (numbers)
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

### Tail calls

Look at the shape of those lines: they grow. Each call has to wait for the next one, because there is still a `+` to do afterwards, and a call that waits takes room. With enough numbers, the program ends with the fault `evaluation is nested too deeply`.

The way out is to leave nothing to do afterwards. Carry the total so far as an argument, so that the last thing the function does is to call itself:

```lisp
(define sum-onto
  (fn (total numbers)
    (if (empty? numbers)
      total
      (sum-onto (+ total (first numbers)) (rest numbers)))))

(define sum (fn (numbers) (sum-onto 0 numbers)))

(print (sum [10 20 30]))
(print (sum (range 0 200001)))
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

### Is it in tail position?

Ask: *when this call gives its value, does the function still have something to do with it?* If not, it is in tail position. These places are:

- the last expression of a function, a `let`, a `do` or a `loop`;
- either branch of an `if` that is itself in one of those places;
- the last expression of `when`, `unless`, `and` and `or`, which become `if`.

An argument of another call never is. `(+ 1 (count-items ...))` still has to add, and `(try (read-more ...))` still has to look for an error.

### From a loop to a tail call

The change is mechanical, and after a few times you will write the result directly:

1. Each variable that the loop changes becomes a parameter.
2. The values they start with become the arguments of the first call.
3. The condition that ends the loop becomes an `if`, which gives the result.
4. The body becomes the new arguments: instead of `i = i + 1`, pass `(+ i 1)`.

Take the greatest common divisor. With a loop, you repeat while `b` is not zero, putting `b` in `a` and the remainder in `b`, and you need a temporary variable so as not to lose `a`. With a tail call, the new values are all computed before any of them is used, and the temporary variable goes away:

```lisp
(define greatest-common-divisor
  (fn (a b)
    (if (= b 0)
      a
      (greatest-common-divisor b (remainder a b)))))

(print (greatest-common-divisor 1071 462))
```

```output
21
```

### `loop` and `again`

A function that needs an accumulator often ends up as two: one for the caller, and one with the additional arguments. `loop` puts the second inside the first. It names the starting values, and `again` starts its body once more with new ones:

```lisp
(define digits-of
  (fn (number)
    (loop (left number digits '())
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

### Functions that call each other

Any call in tail position takes no room, not just those of a function to itself. This gives a simple way to write a machine with states: each state is a function, and changing state is calling another one.

```lisp
(define outside-quotes
  (fn (characters count)
    (if (empty? characters)
      count
      (if (= (first characters) "'")
        (inside-quotes (rest characters) count)
        (outside-quotes (rest characters) count)))))

(define inside-quotes
  (fn (characters count)
    (if (empty? characters)
      (error :open-quote "a quote was not closed")
      (if (= (first characters) "'")
        (outside-quotes (rest characters) (+ count 1))
        (inside-quotes (rest characters) count)))))

(print (outside-quotes ["a" "'" "b" "'" "c" "'" "'"] 0))
(print (error? (outside-quotes ["a" "'" "b"] 0)))
```

```output
2
true
```

### When not to bother

Not every recursion should become a tail call. When the data is a tree, plain recursion follows its shape, and the depth is that of the tree, which is small even when the tree has many elements:

```lisp
(define size-of
  (fn (entry)
    (if (has? entry :entries)
      (reduce (fn (total inner) (+ total (size-of inner)))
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

## 5. Say what, not how

Most loops do one of a few things. Once you can write the recursion, you will rarely need to, because the prelude already did it:

| The loop | Use |
| --- | --- |
| Makes a new sequence, with one element for each element | `map` |
| Keeps some of the elements | `filter` |
| Combines all the elements into one result | `reduce` |
| Does something for each element, such as printing it | `each` |
| Counts from one number to another | `range`, with one of the above |
| Stops in the middle, or follows no sequence | `loop` or a tail call |

A procedural program would do all of this in one loop, with an `if` and two variables. Here each step has its own line and its own name:

```lisp
(define orders
  [(table :customer "Ada" :total 12000 :paid true)
   (table :customer "Grace" :total 8000 :paid false)
   (table :customer "Alan" :total 5000 :paid true)])

(define paid? (fn (order) (get order :paid)))
(define total-of (fn (order) (get order :total)))

(define paid-orders (filter paid? orders))

(print (map (fn (order) (get order :customer)) paid-orders))
(print (reduce + 0 (map total-of paid-orders)))
```

```output
["Ada" "Alan"]
17000
```

### `reduce` is the loop with an accumulator

`reduce` takes a function, a starting value and a sequence. The function receives the result so far and one element, and gives the next result. It is the `sum-onto` of the last chapter, with the `+` and the 0 left for you to choose. The result can be anything, a table for example:

```lisp
(define group-by
  (fn (key-of elements)
    (reduce (fn (groups element)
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

### Stopping early

`map`, `filter`, `reduce` and `each` always go to the end, unless they meet an error. To stop at the first element that will do, write the loop:

```lisp
(define find
  (fn (suitable? sequence)
    (loop (left sequence)
      (if (empty? left)
        nil
        (if (suitable? (first left))
          (first left)
          (again (rest left)))))))

(print (find (fn (number) (> number 10)) [3 8 12 5 40]))
(print (find (fn (number) (> number 99)) [3 8 12 5 40]))
```

```output
12
nil
```

`find` is now yours, and you never have to write that loop again. This is how functional programs grow: what repeats becomes a function that receives what varies.

## 6. Functions as values

In many object-oriented designs, an object exists only to carry one method: a comparator, a listener, a command, a strategy. In Istle you pass the function.

```lisp
(define people
  [(table :name "Grace" :born 1906)
   (table :name "Ada" :born 1815)
   (table :name "Alan" :born 1912)])

(define by
  (fn (key)
    (fn (a b) (< (get a key) (get b key)))))

(define names-of (fn (records) (map (fn (record) (get record :name)) records)))

(print (names-of (sort (by :born) people)))
(print (names-of (sort (by :name) people)))
```

```output
["Ada" "Grace" "Alan"]
["Ada" "Alan" "Grace"]
```

`by` gives a function, and that function still knows which `key` it was made with. A function that remembers the names around it is called a closure. It does the work of an object with private fields set by its constructor: `key` is the field, `by` is the constructor, and calling the function is the only method.

Two small functions made this way are useful everywhere. One fixes the first argument of a function and leaves the other for later. The other gives the opposite of a question:

```lisp
(define with-first
  (fn (function first-argument)
    (fn (second-argument) (function first-argument second-argument))))

(define opposite
  (fn (question?)
    (fn (value) (not (question? value)))))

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
(define announced
  (fn (name function)
    (fn (value)
      (let (result (function value))
        (print name value "->" result)
        result))))

(define square (announced "square" (fn (number) (* number number))))

(print (+ (square 3) (square 4)))
```

```output
square 3 -> 9
square 4 -> 16
25
```

## 7. Composition

Object-oriented programs grow by adding methods to classes. Functional ones grow by connecting small functions: the result of one is the argument of the next. To connect them you need nothing new, only calls inside calls:

```lisp
(define words-of (fn (text) (split (trim (lower-case text)) " ")))

(print (words-of "  The Quick Fox "))
```

```output
["the" "quick" "fox"]
```

This reads from the inside out: lower case, then trim, then split. Chapter 11 shows how to write a long chain from top to bottom. When the same chain is needed as a function, make one that composes. Functions are values, so a chain of them is just a vector or a list, and running it is a `reduce`:

```lisp
(define pipeline
  (fn ((rest steps))
    (fn (value)
      (reduce (fn (result step) (step result)) value steps))))

(define dashed (fn (text) (replace text " " "-")))
(define page-name (pipeline trim lower-case dashed))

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

## 8. From classes to data and functions

A class joins three things: data, the functions that work on it, and a wall around both. In Istle they are separate, and you use each when you need it.

### Data is a table, methods are functions

The object that a method receives without saying, `this` or `self`, becomes an ordinary argument. A method that changes the object becomes a function that gives a new one:

```lisp
(define new-account (fn (owner) (table :owner owner :balance 0)))

(define deposit
  (fn (account amount)
    (put account :balance (+ (get account :balance) amount))))

(define withdraw
  (fn (account amount)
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

### The wall is a module

Private methods are the names that a module does not export. This is `accounts.ist`, which keeps `valid-amount?` to itself:

```lisp
(export new-account deposit)

(define valid-amount? (fn (amount) (> amount 0)))

(define new-account (fn (owner) (table :owner owner :balance 0)))

(define deposit
  (fn (account amount)
    (if (valid-amount? amount)
      (put account :balance (+ (get account :balance) amount))
      (error :invalid-amount "an amount must be positive"))))
```

The fields of the table stay visible, and this matters less than it seems. The main reason to hide fields is to stop others from changing them, and here nobody can.

### Polymorphism is choosing a function

Instead of one class for each shape, each with its `area`, the data says its kind, and a table says which function serves each kind:

```lisp
(define areas
  (table :rectangle (fn (shape) (* (get shape :width) (get shape :height)))
         :square (fn (shape) (* (get shape :side) (get shape :side)))))

(define area-with
  (fn (functions shape)
    (let (function (get functions (get shape :kind)))
      (if function
        (function shape)
        (error :unknown-shape "no area for this kind" (table :shape shape))))))

(define shapes
  [(table :kind :rectangle :width 3 :height 4)
   (table :kind :square :side 5)])

(print (map (fn (shape) (area-with areas shape)) shapes))

(define more-areas
  (put areas :triangle
    (fn (shape) (quotient (* (get shape :base) (get shape :height)) 2))))

(print (area-with more-areas (table :kind :triangle :base 6 :height 3)))
```

```output
[12 25]
9
```

A new kind is one more `put`. A new operation, such as the perimeter, is one more table of functions, and no existing code changes for it. With classes, a new operation would touch every one of them.

### An interface is a table of functions

When some code needs several functions that belong together, pass them in a table. This is also how to replace a part of the program in a test:

```lisp
(define checkout
  (fn (services order)
    (let (charge (get services :charge)
          notify (get services :notify)
          receipt (try (charge (get order :total))))
      (notify (string "paid: " receipt))
      receipt)))

(define test-services
  (table :charge (fn (amount) (string "receipt for " (text-of amount)))
         :notify (fn (message) (print "would send:" message))))

(print (checkout test-services (table :total 4200)))
```

```output
would send: paid: receipt for 4200
receipt for 4200
```

### Inheritance becomes composition

A subclass usually wants most of what its parent has, with something added or replaced. With tables, that is putting one over the other:

```lisp
(define put-all
  (fn (base changes)
    (reduce (fn (result key) (put result key (get changes key)))
            base
            (keys changes))))

(define employee (table :role "employee" :vacation 20 :access [:door]))
(define manager (put-all employee (table :role "manager" :access [:door :safe])))

(print (get manager :role) (get manager :vacation) (get manager :access))
```

```output
manager 20 [:door :safe]
```

It works for a table of functions too: `(put-all default-services (table :notify silent))` overrides one method. And to run what the parent did plus something else, call its function from yours, as `announced` did in chapter 6.

## 9. State without variables

Programs do have state: a game has a score, a server has sessions. A functional program does not deny it. It writes down how one state leads to the next, as a function that receives the state and what happened and gives the new state. Everything that happened is then a sequence, and the final state is a `reduce`:

```lisp
(define next-state
  (fn (state event)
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

### Undo

Since old states are never destroyed, a list of them is a history. The newest comes first, because adding to the front of a list is cheap:

```lisp
(define write-text
  (fn (history text)
    (prepend (string (first history) text) history)))

(define undo
  (fn (history)
    (if (empty? (rest history)) history (rest history))))

(define history (write-text (write-text '("") "hello") ", wrld"))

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

### A cell, when something must really change

Sometimes passing the state along is not practical, as with a counter that distant parts of the program share. A cell holds a value, and `set-cell` makes it hold another:

```lisp
(define update-cell
  (fn (holder change)
    (set-cell holder (change (cell-value holder)))))

(define new-counter
  (fn ()
    (let (count (cell 0))
      (fn () (update-cell count (fn (number) (+ number 1)))))))

(define next-ticket (new-counter))
(define next-visitor (new-counter))

(next-ticket)
(next-ticket)
(print (next-ticket) (next-visitor))
```

```output
3 1
```

A cell in a closure is an object with a private field, and it brings back what objects bring: `next-ticket` gives a different answer each time. Use few, and near the edges. If you reach for a cell inside a calculation, there is almost always an accumulator that does the same.

### A fiber that owns the state

The other way is to give the state to a fiber, as a value of its loop, and let others send it messages. No other part of the program can touch the state, and the messages are dealt with one at a time:

```lisp
(define run-account
  (fn (messages)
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

`run-account` changes nothing: each round of the loop has its own `balance`. *Istle Tutorial* has a chapter on fibers and channels.

### Keep the edges thin

A useful rule for the whole program: read at the start, calculate in the middle, write at the end. The middle is made of pure functions, those that only turn arguments into a result. It is the larger part, and the easy one to test. The edges, which read files and print, have as few decisions as possible. Chapter 12 is built this way.

## 10. Errors instead of exceptions

An exception jumps out of the function to somewhere you cannot see from the call. In Istle, a function that can fail *returns* an error, a value like any other. `try` says, at the exact place, "if this is an error, return it from here":

```lisp
(define parse-quantity
  (fn (text)
    (let (quantity (try (number text)))
      (if (and (= (type-of quantity) :integer) (> quantity 0))
        quantity
        (error :invalid-quantity "a quantity must be a positive integer")))))

(define line-total
  (fn (price text)
    (* price (try (parse-quantity text)))))

(define show
  (fn (result)
    (if (error? result)
      (print "refused:" (get (error-data result) :message))
      (print "total:" result))))

(show (line-total 250 "4"))
(show (line-total 250 "-1"))
(show (line-total 250 "four"))
```

```output
total: 1000
refused: a quantity must be a positive integer
refused: the text is not a number
```

`if` with `error?` is the `catch`, and the absence of `try` is what stops an error from going further. And an error is hard to lose by accident: one that nobody receives ends the program.

Errors and composition fit together. The functions of the prelude on sequences stop at the first error and give it, so the `pipeline` of chapter 7, which is a `reduce`, already stops at the first step that fails:

```lisp
(define pipeline
  (fn ((rest steps))
    (fn (value)
      (reduce (fn (result step) (step result)) value steps))))

(define check-even
  (fn (value)
    (if (= (remainder value 2) 0)
      value
      (error :odd-number "expected an even number"))))

(define half-of (pipeline trim number check-even (fn (value) (quotient value 2))))

(print (half-of " 42 "))
(print (get (error-data (half-of "7")) :kind))
(print (get (error-data (half-of "seven")) :kind))
```

```output
21
:odd-number
:invalid-number
```

Not everything is an error. Passing a string to `+` is a fault, a defect in the program, and there is nothing to catch: fix the program.

## 11. Macros

Functions take you a long way, but there is one thing they cannot do: decide whether their arguments are evaluated. By the time a function runs, they already were.

```lisp
(define unless-function
  (fn (condition value)
    (if condition nil value)))

(define unless-macro
  (macro (condition body)
    (template
      (if (fill condition) nil (fill body)))))

(unless-function true (print "the function printed this anyway"))
(unless-macro true (print "the macro did not let this run"))
(unless-macro false (print "the macro let this run"))
```

```output
the function printed this anyway
the macro let this run
```

In other languages, only who makes the language can add an `if`. Here you can, because code is made of lists, the same ones you have used since chapter 4, and a macro is a function from code to code. It runs before the program does, receives the code of its arguments, and gives the code to run in place of the call.

### Code from a template

A template is code with gaps. `fill` puts one piece of code in a gap, and `fill-all` puts all those of a list. This macro adds a way to repeat:

```lisp
(define repeat-times
  (macro (count (rest body))
    (template
      (loop (left (fill count))
        (when (> left 0)
          (fill-all body)
          (again (- left 1)))))))

(define left "the caller's own name")

(repeat-times 2
  (print "left is" left))
```

```output
left is the caller's own name
left is the caller's own name
```

The macro uses the name `left`, and so does the caller, without trouble: the names that a template binds become unique.

### Code as data

Since code is a list, the functions you already know work on it. Calls inside calls read from the inside out, as chapter 7 showed, and a macro can let you write the steps from top to bottom instead. This one takes each step and puts the code so far at its end, as the last argument. It is a `reduce` and an `append`, with no template at all:

```lisp
(define through
  (macro (value (rest steps))
    (reduce (fn (code step) (append step code)) value steps)))

(define positive? (fn (number) (> number 0)))
(define square (fn (number) (* number number)))

(print
  (through [3 -1 4 -5]
    (filter positive?)
    (map square)
    (reduce + 0)))

(print (expand '(through numbers (filter positive?) (map square) (reduce + 0))))
```

```output
25
(reduce + 0 (map square (filter positive? numbers)))
```

`expand` shows the code that a macro gives, and it is the first thing to try when one does not do what you expected. This is also why `map`, `filter`, `reduce`, `sort` and `take` receive the sequence last: it leaves the place of the previous step at the end.

### When to write one

Write a function first. A macro is not a value, so it cannot be passed to `map`, and who reads the call has to know that it follows rules of its own. A macro is worth it when you need to:

- choose whether, when or how many times an argument is evaluated, as `unless` and `repeat-times` do;
- give names to the code of the caller;
- remove a repetition of form that no function can, as `through` does.

When you do write one, keep it small: let it arrange the code, and leave the work to a function that it calls.

## 12. A complete program

This program receives the sales of a day as text, one per line, and reports the total of each product, along with the lines that it could not read. In a procedural language it would be one loop, with a table of totals, a list of problems and several `if`s inside. Here it is a few functions that each do one thing:

```lisp
(define through
  (macro (value (rest steps))
    (reduce (fn (code step) (append step code)) value steps)))

; The middle: pure functions.

(define parse-sale
  (fn (line)
    (let (parts (map trim (split line ",")))
      (if (= (length parts) 3)
        (table :product (get parts 0)
               :quantity (try (number (get parts 1)))
               :price (try (number (get parts 2))))
        (error :invalid-line "expected a product, a quantity and a price")))))

(define add-sale
  (fn (totals sale)
    (let (product (get sale :product)
          amount (* (get sale :quantity) (get sale :price)))
      (put totals product (+ amount (or (get totals product) 0))))))

(define add-line
  (fn (summary line)
    (let (sale (parse-sale line))
      (if (error? sale)
        (put summary :refused
             (append (get summary :refused)
                     (string line ": " (get (error-data sale) :message))))
        (put summary :totals (add-sale (get summary :totals) sale))))))

(define summarize
  (fn (text)
    (through (split text "\n")
      (filter (fn (line) (not (empty? (trim line)))))
      (reduce add-line (table :totals (table) :refused [])))))

(define report-lines
  (fn (summary)
    (let (totals (get summary :totals)
          describe (fn (product) (string product ": " (text-of (get totals product)))))
      (concatenate
        (map describe (sort < (keys totals)))
        (map (fn (problem) (string "refused " problem)) (get summary :refused))))))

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

- No value changes. `add-line` receives a summary and gives another, and it is the `next-state` of chapter 9 with another name.
- No loop is written by hand. `reduce` goes through the lines, and `map` through the products.
- A line that cannot be read is a value. `parse-sale` uses `try` to give up at the first problem, and `add-line` decides what to do with it. Calling `parse-sale` with `map` would not do, because `map` stops at the first error.
- Only the last line prints. To read the sales from a file, or to send the report over the network, change that line and the one before it.

## Where to go from here

The habit changes faster than it seems. When you get stuck, ask these questions:

- *Which variable do I want to change?* Make it a parameter of a tail call, or the accumulator of a `reduce`.
- *Which object do I want to create?* Make a table, and a function that receives it.
- *Where does this result go?* If nobody receives it, the call did nothing, unless it touches the world.
- *Can I test this function by only calling it?* If not, take out the part that touches the world.

*Istle Tutorial* goes on to modules, streams, files and fibers, and *Istle Reference* describes every name.
