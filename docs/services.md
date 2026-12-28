# Istle Services

This guide takes a network service from an empty directory to a machine that keeps it running. It needs only an installed `istle`, as `README.md` says, and `istle doctor` tells whether something is missing. *Istle Tutorial* teaches the language, and *Istle Reference* describes every name that appears here.

The service keeps notes: it receives texts, saves them in a database, and lists them.

## 1. The project

A service is a directory with a file `project.ist`, which gives it a name and says the lowest version of Istle that it needs:

```lisp
; project.ist
(table :name "notes" :istle "0.1.0")
```

The module `notes.ist` has what the service does. `handler-of` gives a function that receives each request, a table, and gives the response, another table:

```lisp
; notes.ist
(use json)
(use sqlite)
(export open-notes handler-of)

(define open-notes
  (function (path)
    (let (database (try (sqlite/open-database path)))
      (do
        (try (sqlite/execute-statement
               database
               "create table if not exists notes (text text not null)"))
        database))))

(define answer
  (function (status value)
    (table :status status
           :headers (table "content-type" "application/json")
           :body (json/of value))))

(define list-notes
  (function (database)
    (answer 200 (try (sqlite/query-database database "select text from notes order by rowid")))))

(define add-note
  (function (database request)
    (let (data (json/parse (get request :body)))
      (match data
        (table "text" (type :string text))
        (do
          (try (sqlite/execute-statement database "insert into notes values (?)" [text]))
          (answer 201 (table "text" text)))
        _ (answer 400 (table "error" "expected {\"text\": \"...\"}"))))))

(define handler-of
  (function (database)
    (function (request)
      (match [(get request :method) (get request :path)]
        ["GET" "/health"] (answer 200 (table "status" "ok"))
        ["GET" "/notes"] (list-notes database)
        ["POST" "/notes"] (add-note database request)
        _ (answer 404 (table "error" "not found"))))))
```

`main.ist` starts it. What changes from one machine to another comes from variables of the environment, and has a value for development:

```lisp
; main.ist
(use http)
(use networking)
(use standard-streams print)
(use system)
(use text)
(use "notes" open-notes handler-of)

(define setting
  (function (name default) (or (system/environment-variable name) default)))

(define address (setting "NOTES_ADDRESS" "127.0.0.1"))
(define port (try (text/number (setting "NOTES_PORT" "8080"))))
(define database (try (open-notes (setting "NOTES_DATABASE" "notes.db"))))

(define listener (try (networking/listen address port 60000)))
(print "listening on" address port)
(http/serve listener (handler-of database))
```

The 60,000 is the limit, in milliseconds, of each wait for a client, so that connections that were left open do not pile up.

## 2. Tests

A handler is a function, so its tests need no network. A file whose name ends in `-test.ist` has them:

```lisp
; notes-test.ist
(use json)
(use "notes" open-notes handler-of)

(define handler (handler-of (open-notes :memory)))
(define ask
  (function (method path body)
    (let (response (handler (table :method method :path path :body (buffer body))))
      [(get response :status) (json/parse (get response :body))])))

(test "keeps the notes in order"
  (ask "POST" "/notes" "{\"text\": \"first\"}")
  (ask "POST" "/notes" "{\"text\": \"second\"}")
  (assert (= (ask "GET" "/notes" "")
             [200 [(table "text" "first") (table "text" "second")]])))

(test "refuses what is not a note"
  (assert (= (first (ask "POST" "/notes" "nothing")) 400))
  (assert (= (first (ask "POST" "/notes" "{\"text\": 1}")) 400)))
```

In the directory of the project, `istle test` runs the tests, `istle check` finds what would fault without running it, and `istle lint` finds what does nothing:

```sh
istle test
istle check
istle lint
```

## 3. Running it

```sh
istle main.ist
```

From another terminal:

```sh
curl http://127.0.0.1:8080/health
curl -d '{"text": "hello"}' http://127.0.0.1:8080/notes
curl http://127.0.0.1:8080/notes
```

Ctrl-C ends it. The notes are in `notes.db`, and are there when it starts again.

`istle debug main.ist` stops it at a line, and `istle profile main.ist` shows, after Ctrl-C, where its time and its memory went.

## 4. Packages

Packages come from repositories of Git, and need `git` and OpenSSL. This one has routes, HTML that is safe by default, forms and cookies, and [its document](https://github.com/mbdamiate/istle-web-framework) shows a whole service:

```sh
istle packages add https://github.com/mbdamiate/istle-web-framework
```

It writes the version in `project.ist` and the exact content in `project-lock.ist`. Keep both in Git, and not `.packages/`, where the package is. On the machine of the service, `istle packages fetch --locked` gets the same content.

## 5. Keeping it running

The system starts the service, and starts it again when it ends. What to know of the program first:

- **It writes to the standard output and the standard error,** which the system keeps. A fault in a handler answers 500, goes to the standard error with the calls that led to it, and the service goes on. Any other fault ends the program with the status 1.
- **`SIGTERM` ends it at once.** Requests that were being answered are cut. What a statement of SQLite changed is on the disk once it returned.
- **`--memory`** ends it with a fault when it passes the limit, instead of letting it take the machine.

### Linux, with systemd

From the directory of the project, put a copy of it in `/srv/notes`, and Istle where every user finds it, since the service cannot use the one in your home:

```sh
sudo mkdir -p /srv/notes
sudo cp -r . /srv/notes
curl -fsSL https://github.com/mbdamiate/istle/releases/latest/download/install.sh | sudo sh -s -- --prefix /usr/local
```

Then this file, in `/etc/systemd/system/notes.service`:

```ini
[Unit]
Description=Notes
After=network.target

[Service]
ExecStart=/usr/local/bin/istle --memory 256M main.ist
WorkingDirectory=/srv/notes
Environment=NOTES_PORT=8080 NOTES_DATABASE=/var/lib/notes/notes.db
DynamicUser=yes
StateDirectory=notes
Restart=always
RestartSec=2

[Install]
WantedBy=multi-user.target
```

`DynamicUser` runs it as a user of its own, who can write only to `/var/lib/notes`, which `StateDirectory` makes. Start it, now and with the machine, and follow what it writes:

```sh
sudo systemctl enable --now notes
sudo journalctl --unit notes --follow
```

After a change in the project, copy it again and run `sudo systemctl restart notes`.

### macOS, with launchd

This file, in `~/Library/LaunchAgents/local.notes.plist`, runs it while the user is logged in. The paths have to be whole, so change `/Users/ana` to your home, in all of them:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key>
    <string>local.notes</string>
    <key>ProgramArguments</key>
    <array>
        <string>/Users/ana/.local/bin/istle</string>
        <string>--memory</string>
        <string>256M</string>
        <string>main.ist</string>
    </array>
    <key>WorkingDirectory</key>
    <string>/Users/ana/notes</string>
    <key>RunAtLoad</key>
    <true/>
    <key>KeepAlive</key>
    <true/>
    <key>StandardOutPath</key>
    <string>/Users/ana/Library/Logs/notes.log</string>
    <key>StandardErrorPath</key>
    <string>/Users/ana/Library/Logs/notes.log</string>
</dict>
</plist>
```

```sh
launchctl bootstrap gui/$(id -u) ~/Library/LaunchAgents/local.notes.plist
tail -f ~/Library/Logs/notes.log
```

After a change in the project, `launchctl kickstart -k gui/$(id -u)/local.notes`. To stop it for good, `launchctl bootout gui/$(id -u)/local.notes`.

## 6. Letting others reach it

On `127.0.0.1`, only programs of the same machine reach the service. This one has no users nor passwords: whoever reaches it reads and writes every note, so add that before opening it to a network.

**Behind a proxy.** A server such as Caddy or nginx receives HTTPS from the outside, renews the certificates and passes the requests on to `127.0.0.1:8080`. With Caddy, this is all of its configuration:

```text
notes.example.com {
    reverse_proxy 127.0.0.1:8080
}
```

The `:address` of each request is then that of the proxy, and that of the client comes in the header `x-forwarded-for`, which Caddy writes by itself.

**By itself.** With `:tls`, the service speaks HTTPS, and with the address `"::"` it receives connections from other machines:

```lisp
(http/serve listener (handler-of database)
            (table :tls (table :certificate "certificate.pem" :key "key.pem")))
```

It needs OpenSSL. The two files are read for each connection, so a renewed certificate needs no restart. A certificate or a key that cannot be read ends the program at the first connection.

## 7. Updating Istle

The installer, run again, puts the newest version in the place of the one that is there, and `--version` chooses one. It updates only the directory that it is told, `~/.local` without `--prefix`, so for the service on Linux run it as in part 5, with `sudo` and `--prefix /usr/local`. `CHANGELOG.md` says what each version changes, and *Versions* in *Istle Reference* what a version can break. Run `istle test` and `istle check` in the project, and then start the service again: until then it goes on with the version that it started with.
