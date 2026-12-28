# Istle Web Framework

Three modules written in Istle for services and pages over the `http` library: routes, HTML that is safe by default, and cookies. They are a package, `packages/web-framework/` in the repository of Istle, and the `project.ist` of a program says where it is (*Istle Reference*, Projects and packages). ADR-081 in *Istle ADRs* explains their choices, and *Istle Reference* describes the requests and the responses, which are those of `http`.

| Module | Names |
| --- | --- |
| `web-framework` | `handler-of`, `form-of`, `page`, `redirect-to` |
| `html` | `html-of` |
| `cookies` | `cookie-of`, `with-cookie`, `without-cookie` |

```lisp
(table :name "guest-book"
       :packages (table "web-framework" (table :directory "../istle/packages/web-framework")))
```

This guest book has a page with a form, remembers who signed it, and has a page for each guest. A client asks it in the same program:

```lisp
(use http)
(use networking)
(use randomness)
(use standard-streams print)
(use text)
(use (package web-framework "cookies") cookie-of with-cookie)
(use (package web-framework) handler-of form-of page redirect-to)

(define key (randomness/buffer 32))
(define guests (cell []))

(define show-guests
  (function (request)
    (let (name (cookie-of request "name" (table :key key)))
      (page [:html
             [:head [:title "Guests"]]
             [:body
              (if name [:p "Hello again, " name] nil)
              [:ul (map (function (guest) [:li guest]) (cell-value guests))]
              [:form (table :method "post" :action "/guests")
               [:input (table :name "name")]
               [:button "Sign"]]]]))))

(define add-guest
  (function (request)
    (let (name (or (get (try (form-of request)) "name") "nobody"))
      (do
        (set-cell guests (append (cell-value guests) name))
        (with-cookie (redirect-to ["guests" name]) "name" name (table :key key))))))

(define show-guest
  (function (request)
    (page [:p (get (get request :parameters) :name) " was here."])))

(define handler
  (handler-of [["GET" [] show-guests]
               ["POST" ["guests"] add-guest]
               ["GET" ["guests" :name] show-guest]]))

(define listener (try (networking/listen "127.0.0.1" 0 60000)))
(define server (start http/serve listener handler))
(define base (string "http://127.0.0.1:" (text/of (networking/listening-port listener))))

(define signed
  (try (http/request
         (table :url (string base "/guests") :method "POST"
                :headers (table "content-type" "application/x-www-form-urlencoded")
                :body (http/query-of (table "name" "<b>Ada</b>"))))))
(define address (get (get signed :headers) "location"))
(print (get signed :status) address)
(print (string (get (try (http/request (table :url (string base address)))) :body)))
(close listener)
```

```output
303 /guests/%3Cb%3EAda%3C%2Fb%3E
<p>&lt;b&gt;Ada&lt;/b&gt; was here.</p>
```

**A fault of a handler does not end the server.** The client receives 500 without a body, and `http/serve` reports the fault in the standard error, or to the function in its option `:report`. *Middleware* shows how to answer with a page. No request can make these modules fault. In your handlers, take care with what comes from outside: a field that the form does not have is `nil`, and JSON can have a value of any type.

**A fiber that a handler starts with `start` still ends the server if it faults.** Start it with `start-supervised`, and wait for it with `(try (wait fiber))`, so that its fault counts as one of the handler.

## Routes

`(handler-of routes options)` gives a handler for `http/serve`. A route is a vector with a method, a path and a handler:

```lisp
(use standard-streams print)
(use (package web-framework) handler-of)

(define answer-with
  (function (name)
    (function (request) (table :status 200 :body [name (get request :parameters)]))))

(define handler
  (handler-of [["GET" ["users" "new"] (answer-with :new-user)]
               ["GET" ["users" :name] (answer-with :show-user)]
               ["DELETE" ["users" :name] (answer-with :delete-user)]]))

(define ask
  (function (method path)
    (let (response (handler (table :method method :path path :headers (table))))
      (print (get response :status) (get response :body)))))

(ask "GET" "/users/new")
(ask "GET" "/users/Ana%20Mar%C3%ADa")
(ask "PUT" "/users/new")
(ask "GET" "/users/")
```

```output
200 [:new-user (table)]
200 [:show-user (table :name "Ana María")]
405 method not allowed
404 not found
```

- The path is a vector as `http/parse-url-path` gives it. A string stands for itself, and a keyword for any part that is not empty, which the request then has, decoded, in its `:parameters`. `[]` is the path `/`.
- **A parameter can be `..` or have a `/` in it.** Check it before using it in the name of a file.
- The first route that fits wins, so put `["users" "new"]` before `["users" :name]`. In the other order `handler-of` faults, as it does for any route that would never be reached.
- A route for `GET` also answers `HEAD`, whose response goes without its body.
- `handler-of` answers by itself with 404 when no path fits, with 405 and the header `allow` when only the method does not, and with 400 when the path is not valid. `OPTIONS` needs a route of its own.
- An error that a handler gives is the result, and `http/serve` then answers with 500, without showing it. A form that is not valid is the exception: 400.
- A `/` at the end counts: `/users/` is `["users" ""]`.

### Requests from other sites

A page of any site can send a form to yours, with the cookies of whoever has it open. `handler-of` answers 403 to a request with a method other than `GET`, `HEAD` and `OPTIONS` when the browser says that it comes from another origin, in `sec-fetch-site` or, in older browsers, in `origin`. So forms need no token.

- **Never change anything in a route for `GET`,** which is not protected.
- `(table :origins ["https://example.com"])` in the options lets these other origins in, and `(table :origins :any)` all of them.
- Another subdomain is another origin. Programs that are not browsers usually do not say where they come from, and pass, so this does not replace knowing who asks.
- Without `sec-fetch-site`, the origin is compared with the header `host`. A proxy in front of the server has to keep it.

## Middleware

A middleware is a function that receives a handler and gives another, which can look at the request, at the response, or answer by itself. It needs nothing from the framework, only a call, around all the routes or around the handler of one:

```lisp
(use standard-streams print)
(use (package web-framework) handler-of page)

(define log-requests
  (function (handler)
    (function (request)
      (let (response (handler request))
        (do
          (print (get request :method) (get request :path)
                 (if (error? response) :failed (get response :status)))
          response)))))

(define with-pages
  (function (handler)
    (function (request)
      (match (handler request)
        (error kind) (put (try (page [:p "Something failed."])) :status 500)
        (table :status 404) (put (try (page [:p "There is nothing here."])) :status 404)
        response response))))

(define require-name
  (function (handler)
    (function (request)
      (if (get (get request :headers) "x-name") (handler request) (table :status 401)))))

(define greet (function (request) (page [:p "Hello"])))
(define fail (function (request) (error :broken "a detail that nobody should see")))
(define handler
  (log-requests
    (with-pages
      (handler-of [["GET" [] greet]
                   ["GET" ["private"] (require-name greet)]
                   ["GET" ["broken"] fail]]))))

(define ask (function (path) (handler (table :method "GET" :path path :headers (table)))))
(each ask ["/" "/private" "/broken" "/missing"])
(print (get (ask "/missing") :body))
```

```output
GET / 200
GET /private 401
GET /broken 500
GET /missing 404
GET /missing 404
<p>There is nothing here.</p>
```

A middleware around `handler-of` sees a request before it is checked for coming from another site. An error in place of a response would make `put` fault, hence the `try` before `page`. A middleware that turns every error into a page, as this one does, also takes the 400 and the 413 with which `http/serve` answers some errors, such as `:invalid-multipart`.

A fault ends all the middleware around it too, so none of them sees it. To see it as an error, run the handler in a supervised fiber of its own:

```lisp
(use standard-streams print)
(use (package web-framework) handler-of page)

(define supervised
  (function (handler)
    (function (request) (wait (start-supervised handler request)))))

(define with-pages
  (function (handler)
    (function (request)
      (match (handler request)
        (error :faulted)
        (do
          (print "fault:" (get request :method) (get request :path))
          (put (try (page [:p "Something failed."])) :status 500))
        response response))))

(define divide (function (request) (page [:p (/ 1 0)])))
(define handler (with-pages (supervised (handler-of [["GET" ["divide"] divide]]))))
(define response (handler (table :method "GET" :path "/divide" :headers (table))))
(print (get response :status) (get response :body))
```

```output
fault: GET /divide
500 <p>Something failed.</p>
```

- `http/serve` then receives a response like any other and reports nothing, so the middleware that makes the page has to report the fault. The calls that led to it are in the `:report` of its context.
- What is around `supervised` is not covered by it. A fault there is one of those that `http/serve` answers.

## HTML

`(html-of node)` gives the HTML of data, and `(page node)` a response with it, whose status is 200:

```lisp
(use standard-streams print)
(use (package web-framework "html") html-of)

(define item
  (function ([address text]) [:li [:a (table :href address :class "link") text]]))

(print (html-of [:ul (map item [["/a?x=1&y=2" "first"] ["javascript:alert(1)" "<second>"]])]))
(print (html-of [[:input (table :name "age" :value 36 :disabled true :title nil)] [:br] "a & b"]))
(print (html-of [:script [:raw "if (1 < 2) start();"]]))
```

```output
<ul><li><a class="link" href="/a?x=1&amp;y=2">first</a></li><li><a class="link">&lt;second&gt;</a></li></ul>
<input disabled name="age" value="36"><br>a &amp; b
<script>if (1 < 2) start();</script>
```

- A vector that starts with a keyword is an element. A table right after the keyword has its attributes, and the rest is what is inside it.
- Strings and numbers are text. `nil` and `false` are nothing, so `(if name [:p name] nil)` works. Any other sequence stands for its elements, one after the other.
- An attribute with `true` has only its name, and one with `nil` or `false` is left out. They come in the order of their names.
- `:html` brings `<!DOCTYPE html>` before it.
- **Every text is escaped,** in attributes too. Only `[:raw text]` goes as it is, so never put in it what comes from outside.
- **Addresses,** in attributes such as `href`, `src` and `action`, are relative or of `http`, `https` or `mailto`. An attribute with any other, such as `javascript:` or `data:`, is left out. Nothing checks which site an address leads to.
- **Code** cannot be made safe by escaping it. An attribute that starts with `on`, `style` and `srcdoc` are faults, and so is anything but `[:raw text]` inside `script` or `style`. Put scripts and styles in files of their own, and give data to them in attributes such as `:data-user`.
- A value that is not HTML, such as a table, gives an error of the kind `:invalid-html`. A name that is not one of HTML, or something inside `br`, is a fault, since only the program can write it. So are elements more than about 15,000 levels deep, which matters if visitors can make them grow, as answers to answers do. Data from JSON has no keywords, so it never becomes an element nor an attribute.

## Forms and redirects

- `(form-of request)` gives a table with the names and the values of a form, as in the first example. When a name repeats, the last value stays. Anything else than a valid `application/x-www-form-urlencoded` is an error of the kind `:invalid-form`. For forms with files, use `http/parse-multipart`.
- `(redirect-to parts query)` gives a response with the status 303, after which the browser asks for that page with `GET`. The parts are those of a path, and the query is an optional table. Both have only strings, and are encoded:

```lisp
(use standard-streams print)
(use (package web-framework) redirect-to)

(define show (function (response) (print (get (get response :headers) "location"))))
(show (redirect-to ["users" "Ana María"]))
(show (redirect-to ["search"] (table "q" "a & b")))
(show (redirect-to ["" "example.com"]))
(print (redirect-to ["users" nil]))
```

```output
/users/Ana%20Mar%C3%ADa
/search?q=a%20%26%20b
/.//example.com
(error :invalid-address "redirect-to: not a part of an address: nil")
```

The address is always one of the same site, whatever the parts. A part that is not a string, or is `.` or `..`, gives an error of the kind `:invalid-address`. To send the browser to another site, write the response: `(table :status 303 :headers (table "location" "https://example.com/"))`. With an address that comes from outside, check it first: anyone could use yours to lead people to theirs, and a line break in it is a fault.

## Cookies

`(with-cookie response name value options)` gives the response with one more cookie, and `(cookie-of request name options)` the value that a request brings, or `nil`:

```lisp
(use standard-streams print)
(use text)
(use (package web-framework "cookies") cookie-of with-cookie without-cookie)

(define response (with-cookie (table :status 200) "theme" "dark; blue"))
(print (get response :set-cookies))

(define request (table :headers (table "cookie" "a=1; theme=dark%3B%20blue")))
(print (cookie-of request "theme") (cookie-of request "other"))

; With a key, a value that somebody changed does not count.
(define signed (table :key "0123456789abcdef0123456789abcdef"))
(define line (first (get (with-cookie (table :status 200) "user" "7" signed) :set-cookies)))
(define sent (first (text/split line ";")))
(print (cookie-of (table :headers (table "cookie" sent)) "user" signed))
(print (cookie-of (table :headers (table "cookie" (text/replace sent "7" "8"))) "user" signed))
```

```output
["theme=dark%3B%20blue; Path=/; HttpOnly; Secure; SameSite=Lax"]
dark; blue nil
7
nil
```

| Option | Meaning | Without it |
| --- | --- | --- |
| `:key` | Signs the value, a string or a buffer that nobody else knows, such as `(randomness/buffer 32)` | Not signed |
| `:max-age` | How long the cookie lasts, in seconds | Until the browser closes |
| `:path` | The path under which the browser sends it | `"/"` |
| `:domain` | A domain whose subdomains also receive it | Only this host |
| `:http-only` | With `false`, scripts of the page can read it | `true` |
| `:secure` | With `false`, it also goes over `http` | `true` |
| `:same-site` | `:strict`, `:lax` or `:none`: when requests from other sites bring it. `:none` needs `:secure` | `:lax` |

- Without `https`, as when you try a program on your own machine, some browsers accept a cookie that is `:secure` from `localhost`, and Safari does not. Give `:secure false` there.
- Values can be any text, and are encoded. A cookie that another program wrote without encoding comes as it is.
- **A signed value can be read by whoever has the cookie.** The signature only shows that a program with the key wrote it, for this name. To hide it, use `cryptography/encrypt`.
- With a `:max-age`, the signature also covers when it ends, so an old copy is worth nothing. Without one, a copy counts for as long as the key does. Signing out does not change that: `without-cookie` only makes this browser forget.
- Keep the key where the program finds it when it starts again, or every signed cookie stops counting. Read it from outside the source, as with `system/environment-variable`.
- Sign something once before the server starts, as in `(with-cookie (table) "start" "" (table :key key))`, and ignore the result. A key that is not valid, or an OpenSSL that is missing, is a fault, which then shows at the start and not at the first request that needs it.
- `(without-cookie response name options)` makes the browser forget a cookie. It needs the same `:path` and `:domain` as when it was written.
- Given an error in place of a response, both functions give it back, so `(with-cookie (page ...) ...)` needs no `try`.
- A value that is not a string gives an error of the kind `:invalid-cookie`, and one that is too large for browsers, with more than 4,096 bytes once written, `:cookie-too-large`. A name or an option that is not valid is a fault.
