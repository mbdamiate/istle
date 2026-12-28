# Istle Static Site Generator

A program written in Istle that turns a directory of Markdown files into a site of HTML pages, with no scripts and nothing taken from other sites. It is also a package, whose reader of Markdown other programs can use. ADR-069 in *Istle ADRs* explains its choices.

## Making a site

The program receives the directory with the documents and that of the site:

```sh
istle packages/static-site-generator/main.ist --title Istle --link-titles docs build/site
```

It ends with a line such as `12 files, 0 broken links`.

- Each file that ends in `.md` becomes a page: `guide/start.md` becomes `guide/start.html`. The others, such as images, are copied. Directories inside go along, and names that start with a dot stay out.
- The title of a page is its first heading of level 1, or the name of the file. Every page has a list of all the pages, in the order of their paths, and of the sections of its own, the headings of level 2.
- `index.md` becomes the first page. Without one, and without an `index.html`, the program makes a page that lists the others.

| Option | Meaning |
| --- | --- |
| `--title <string>` | The title of the site. Without it, that of `index.md`, or the name of the directory |
| `--style <string>` | A CSS file to use in place of the style of the generator, which follows the light or dark colors of the system |
| `--link-titles` | Makes a link of each text in italics that is the title of another page. A title that two pages have makes none |
| `--help` | Shows how to call the program |

The exit status is 0 when all went well, 1 when a link is broken or something failed, and 2 for a wrong command line.

## Links

A link to a file in Markdown, such as `[Start](guide/start.md#first-steps)`, leads to its page. One that starts with `/` counts from the directory of the documents. Each heading has the id that GitHub gives it, except those inside a list or a quote, which have none.

The program checks the links and the images that point inside the site, their headings included. It shows those that lead to nothing, and still writes the site:

```text
guide/start.md: broken link: ../setup.md
```

It does not check addresses of other sites.

## What it writes and what it leaves alone

- **It never deletes a file.** When a document is gone, its page stays, and the program says so: `old.html: no longer part of the site`.
- It only replaces files that it wrote itself, whose names it keeps in `.static-site-generator.json`, in the directory of the site. If another file is where one of its own would go, it says which one and writes nothing.
- The site cannot be inside the directory of the documents.
- A symbolic link to a file is read as that file. One to a directory is left out, as it could lead back to where it is.
- Two files that would have the same path, such as `a.md` and `a.html`, or a `style.css` of yours, are an error. To have your own style, use `--style`.

## The Markdown that it reads

- Headings with `#`, paragraphs, quotes with `>`, and lines of `---`, `***` or `___`.
- Lists with `-`, `*`, `+` or numbers, one inside the other, and tasks with `[ ]` and `[x]`.
- Tables, with the alignment of their columns. A `|` inside a cell is written `\|`.
- Blocks of code between lines of three or more backquotes or `~`. Those marked `lisp` or `istle` get the colors of Istle.
- Strong text, emphasis, code, links, images, addresses such as `<https://example.com>`, and line breaks with two spaces or a `\` at the end of a line. A `\` before punctuation makes it plain text.

Everything else is plain text, and no text is an error. That includes:

- **HTML, which always shows as it was written.** So a page never has markup that its author did not write in Markdown.
- Addresses with a scheme other than `http`, `https` and `mailto`, such as `javascript:`, which do not become links.
- Headings underlined with `===` or `---`, code marked only by its indentation, links whose address is elsewhere in the document, titles of links, and footnotes.
- Quotes and lists beyond 32 levels, and as many of strong text and emphasis.

A line that goes on in a list or in a quote needs the indentation of the item, or the `>`.

## Using the reader

`markdown` is a module of the package, which a program uses once its `project.ist` says where the directory is (*Istle Reference*, Projects and packages):

```lisp
(table :name "reader"
       :packages (table "static-site-generator" (table :directory "../istle/packages/static-site-generator")))
```

| Name | Meaning |
| --- | --- |
| `read-markdown` | `(read-markdown text)`: the blocks of a document, as a vector |
| `html-of` | `(html-of blocks options)`: the HTML of blocks. The options are a table, whose `:code` is a function that gives the HTML of a block of code from its language and its text, or `nil` to only escape it |
| `plain-text` | `(plain-text inlines)`: the text of inlines, without their marks |
| `change-inlines` | `(change-inlines function blocks)`: the blocks with each inline replaced by what the function gives for it. It does not go inside links |
| `all-inlines` | `(all-inlines blocks)`: a vector with all the inlines, each before those inside it |
| `safe-address?` | `(safe-address? address)`: whether a page can have the address |
| `escape-html` | `(escape-html text)`: the text as HTML shows it, in an attribute too |

```lisp
(use standard-streams print)
(use (package static-site-generator "markdown") read-markdown html-of change-inlines)

(define document (read-markdown "# Fibers\n\nThey *take turns*, see `pause` & <others>."))

(each print document)
(print (html-of document (table)))

(define louder
  (function (inline)
    (match inline
      [:emphasis inlines] [:strong inlines]
      other other)))

(print (html-of (change-inlines louder (rest document)) (table)))
```

```output
[:heading 1 "fibers" ["Fibers"]]
[:paragraph ["They " [:emphasis ["take turns"]] ", see " [:code "pause"] " & <others>."]]
<h1 id="fibers">Fibers</h1>
<p>They <em>take turns</em>, see <code>pause</code> &amp; &lt;others&gt;.</p>

<p>They <strong>take turns</strong>, see <code>pause</code> &amp; &lt;others&gt;.</p>

```

A block is one of these vectors:

| Block | Parts |
| --- | --- |
| `[:heading level id inlines]` | The id is `nil` inside a list or a quote |
| `[:paragraph inlines]` | |
| `[:code language text]` | The language is what follows the marks, or `nil` |
| `[:quote blocks]` | |
| `[:list start spacing items]` | The start is the first number, or `nil` for bullets. The spacing is `:tight` or `:loose`. Each item is `[state blocks]`, where the state is `:open` or `:done` for a task, and `nil` for the others |
| `[:table alignments header rows]` | An alignment is `:left`, `:center`, `:right` or `nil`. A row is a vector of cells, and a cell one of inlines. A row can have fewer cells than the header |
| `[:rule]` | |

Inlines are a vector of strings, which are plain text, and of `[:strong inlines]`, `[:emphasis inlines]`, `[:code text]`, `[:link address inlines]`, `[:image address text]` and `[:break]`.

`html-of` escapes every text and leaves out unsafe addresses, also in blocks that a program made. Only what the function of `:code` gives goes to the page as it is.

## A layout of your own

The main module exports `generate-site`, which the program calls. Its `:layout` is a function that gives the HTML of a whole page:

```lisp
(use files)
(use standard-streams print)
(use (package static-site-generator) generate-site)
(use (package static-site-generator "markdown") escape-html)

(define write-text
  (function (path text)
    (write-all (try (files/open path :write)) (buffer text))))

(try (files/create-directory "documents"))
(try (write-text "documents/start.md" "# Start\n\nSee [the end](end.md)."))

(define layout
  (function ((table :title title :content content))
    (string "<!DOCTYPE html>\n<title>" (escape-html title) "</title>\n" content)))

(define result (try (generate-site "documents" "site" (table :layout layout))))

(print (get result :written))
(print (map (function (link) (get link :address)) (get result :broken)))
(print (string (try (read-all (try (files/open "site/start.html"))))))
```

```output
["index.html" "start.html" "style.css"]
["end.md"]
<!DOCTYPE html>
<title>Start</title>
<h1 id="start">Start</h1>
<p>See <a href="end.md">the end</a>.</p>

```

- The function receives a table with the `:title` of the page, that of the `:site`, the `:content`, which is HTML already, the address of the `:style`, the `:sections`, a vector of tables with a `:title` and an `:address`, and the `:pages`, the same with `:current`, which is true for the page itself.
- Every text in the table but the `:content` needs `escape-html`. `page-html`, of the module `layout`, is the one that the generator uses.
- The other options are `:title`, `:style`, the text of the CSS file, and `:link-titles`.
- The result has the paths `:written`, the links that are `:broken`, each a table with its `:page` and its `:address`, and the paths `:left` by an earlier run that are no longer part of the site.
- The errors have the kinds `:output-inside-input`, `:same-path`, `:not-written-here`, for a file in the way, `:invalid-list`, for a list of written files that was changed, and `:invalid-text`, for a document that is not UTF-8, with the `:path` in their context. Those of the `files` library pass through.
