; The names of the captures are those of the themes of Helix. Where two patterns fit, Helix takes
; the last one.

(comment) @comment
(string) @string
(escape) @constant.character.escape
(number) @constant.numeric
(keyword) @string.special.symbol
(nil) @constant.builtin
(boolean) @constant.builtin

; The special forms, then the macros of the prelude. tests/editors_test.c checks these names.
(list
  .
  (symbol) @keyword
  (#any-of? @keyword
    "define" "function" "let" "loop" "match" "again" "if" "do" "quote" "try" "macro" "template"
    "unquote" "unquote-splicing" "use" "package" "export" "documentation" "source-path"
    "and" "or" "when" "unless" "assert"))

(list
  .
  (symbol) @_define
  .
  (symbol) @function
  (#eq? @_define "define"))

["(" ")" "[" "]"] @punctuation.bracket
