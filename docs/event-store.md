# Istle Event Store

A database of events for programs with event sourcing, written in Istle. It keeps a log that only grows, with a history of events for each entity, such as an account or an order. A program loads it as a module; it is not part of the `istle` executable. ADR-040 and ADR-043 in *Istle ADRs* explain the format on disk and what the store promises.

A block of code followed at once by its output is an example that runs in `make test`, alone, in an empty directory.

## Start

Copy `projects/event-store/` into the project, where only `event-store.ist` is needed and the other files are its tests, and bring in the names that the program needs:

```lisp
(use "event-store/event-store" open-store close-store append-events read-history)

(define store (try (open-store "accounts")))

(define event
  (function (type data) (table :type type :data (buffer (json-of data)))))

(print (try (append-events store "ada" 0
              [(event "opened" (table :limit 100))
               (event "deposited" (table :amount 50))])))

(each
  (function (event)
    (print (get event :version) (get event :type) (string (get event :data))))
  (try (read-history store "ada" 0 100)))

(try (close-store store))
```

```output
2
1 opened {"limit":100}
2 deposited {"amount":50}
```

## Functions

| Name | Meaning |
| --- | --- |
| `open-store` | `(open-store path options)`: opens the store in a directory, creating it when it is not there, and gives the store. The parent of the directory must exist. The options, a table, are optional |
| `close-store` | `(close-store store)`: waits for the events on their way to the disk, writes the indexes that are missing, closes the store and gives `nil` |
| `append-events` | `(append-events store history expected events)`: adds the events of a list or a vector at the end of a history, all of them or none, waits until they are on the disk, and gives the new version of the history |
| `read-history` | `(read-history store history after limit)`: a vector with the events of a history after a version, up to as many as the limit |
| `read-events` | `(read-events store after limit)`: a vector with the events of the whole store after a position, up to as many as the limit |
| `follow-events` | `(follow-events store after action)`: calls the action with each event after a position, then with each new one as it comes, until it gives an error, and gives that error |
| `verify-store` | `(verify-store store)`: reads every event that is on the disk, to find damage, and gives `nil` or an error |

The only option is `:segment-size`: from how many bytes on a file of the log gives way to the next, 16777216 by default.

An event to append is a table with a `:type`, a string, and its `:data`, a buffer that the store does not look into: JSON, binary data or anything else. An event that was read also has:

| Key | Value |
| --- | --- |
| `:history` | The name of its history, a string |
| `:version` | Its place in the history, from 1 on |
| `:position` | Its place in the whole store, from 1 on |
| `:time` | When it was appended, as `current-time` gives it. It can go back when the clock of the system is adjusted, so order events by their position |

- `after` is the last version or position already read, so 0 reads from the start.
- A history needs no creation. One without events has the version 0, and gives `[]` when read.
- Nobody reads an event before it is on the disk.
- A store closes when nothing refers to it anymore, as a file does. Give it a name that lasts as long as the program uses it.
- Each fiber that appends waits for the disk, which takes milliseconds. Events that many fibers append meanwhile share the next trip, so many fibers write much more per second than one.
- A wrong argument is a fault.

The errors have these kinds, besides those of files:

| Kind | Meaning |
| --- | --- |
| `:wrong-version` | The history does not have the expected version. The context has the `:history`, the `:expected` version and the real `:version` |
| `:closed` | The store is closed |
| `:already-locked` | Another program, or this one, has the store open |
| `:persist-failed` | The disk failed. Some events may be lost, so the store takes no more until it is opened again, which shows what is left |
| `:damaged-log` | The log is damaged before its last record, or one of its files is missing. No event was changed. The context has the `:path` and the `:offset` in the file |
| `:unknown-format` | The log was written by a version of the store with another format |

## Deciding with the expected version

The state of an entity comes from its events, with `reduce`. A program reads the history, decides what happens next, and appends it with the version it read. If another fiber appended first, the version is another one, nothing is written, and the program decides again:

```lisp
(use "event-store/event-store" open-store close-store append-events read-history)

(define store (try (open-store "accounts")))
(define amount-of (function (event) (number (string (get event :data)))))

(define balance
  (function (events)
    (reduce
      (function (total event)
        (if (= (get event :type) "deposited")
          (+ total (amount-of event))
          (- total (amount-of event))))
      0
      events)))

(define withdraw
  (function (name amount)
    (loop ()
      (let (events (try (read-history store name 0 1000))
            left (- (balance events) amount))
        (if (< left 0)
          (error :no-funds "the balance is too low")
          (let (outcome (append-events store name (length events)
                          [(table :type "withdrawn" :data (buffer (text-of amount)))]))
            (if (and (error? outcome) (= (get (error-data outcome) :kind) :wrong-version))
              (again)
              (do (try outcome) left))))))))

(try (append-events store "ada" 0 [(table :type "deposited" :data (buffer "100"))]))

(let (one (start withdraw "ada" 70)
      other (start withdraw "ada" 70))
  (print (wait one))
  (print (wait other)))
(print (balance (try (read-history store "ada" 0 1000))))
(try (close-store store))
```

```output
30
(error :no-funds "the balance is too low")
30
```

- Give `:any` as the expected version when the order does not matter, as in a log of visits.
- This program reads up to 1000 events, enough for a small history. Read a longer one in pieces until none is left, or its version never matches.
- After `:wrong-version`, the events that made it wrong can already be read.
- Appending no events writes nothing, but still checks the version.

## Following the events

`follow-events` keeps something up to date, such as a table in memory or another program. Run it in a fiber of its own:

```lisp
(use "event-store/event-store" open-store close-store append-events follow-events)

(define store (try (open-store "visits")))
(define visit (table :type "visited" :data (buffer)))
(define counts (cell (table)))

(define count-visit
  (function (event)
    (let (page (get event :history)
          before (or (get (cell-value counts) page) 0))
      (set-cell counts (put (cell-value counts) page (+ before 1))))))

(try (append-events store "home" :any [visit visit]))
(define follower (start follow-events store 0 count-visit))
(try (append-events store "about" :any [visit]))
(try (append-events store "home" :any [visit]))

(sleep 20)
(print (get (cell-value counts) "home") (get (cell-value counts) "about"))
(cancel follower)
(try (close-store store))
```

```output
3 1
```

- Each follower reads the log at its own pace, so a slow one holds back nobody and gathers no events in memory.
- To go on later from where it stopped, a program keeps the `:position` of the last event it handled. If it handles the event and stops before keeping the position, it receives that event again, so handling one twice must do no harm.
- Cancel a follower before closing the store, or wait for it: closing ends it with an error of the kind `:closed`, which is a fault when nobody receives it.
- When the store takes no more events because the disk failed, a follower ends with that error.

## On disk

A store is a directory with the log, split into files called segments:

| File | Content |
| --- | --- |
| `00000000000000000001.log` | A segment of the log, named after the position of its first event |
| `00000000000000000001.index` | Where each event of that segment is |

Only the last segment receives events. Once it has 16 MB, the next event opens another one. The others never change again, and each has an index. Copy the directory as a backup only while no program has the store open. The indexes can be left out: the store makes again any that is missing or damaged.

When it opens, the store reads the indexes and the last segment. A million of small events takes about 0.6 seconds, and *Istle Benchmarks* has the measurements. What it keeps in memory for the closed segments grows with the histories in each one, not with their events.

If the end of the last segment was cut short or damaged, as a loss of power leaves it, opening the store cuts off the last record. The store promises to keep every event that `append-events` confirmed, but a disk that damages the last record later cannot be told from a write that never ended.

Damage anywhere before that is `:damaged-log`, and the log stays as it is, for a person to look at. In the last segment, opening the store finds it. In the others, reading the damaged event does, and so does `verify-store`, which reads the whole log while other fibers run:

```lisp
(use "event-store/event-store" open-store close-store append-events verify-store)

(define store (try (open-store "audit" (table :segment-size 1000))))
(define event (table :type "noted" :data (buffer 1 2 3)))

(each (function (i) (print (append-events store "ada" i [event event])))
      [0 2 4])
(print (verify-store store))
(try (close-store store))
```

```output
2
4
6
nil
```

Verify a store now and then, such as after restoring a backup, since new events can be written after damage that nobody has seen.

The first version of the module, from before the log had segments, knows only the first file. Do not open a store that has more than one with it: it would write events with positions that are already taken. The other way around is fine, and an old store needs no conversion.

## What it does not have

One program uses a store at a time, on one machine. *Istle Ideas* keeps what may come later: projections and snapshots that the store manages, deleting old events, followers on other machines and Raft.
