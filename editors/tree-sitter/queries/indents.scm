; Indentation in Helix, close to that of istle format.

; After these names, and in any call with its first argument on another line, lines go two columns
; inside.
((list . (symbol) @_name) @indent
  (#any-of? @_name
    "define" "function" "macro" "let" "loop" "if" "match" "when" "unless" "use" "export" "test"
    "test-fault" "property"))

((list . (_) @_first . (_) @_argument) @indent
  (#not-same-line? @_first @_argument))

; In other calls they go under the first argument.
((list . (symbol) @_name . (_) @anchor) @align
  (#not-any-of? @_name
    "define" "function" "macro" "let" "loop" "if" "match" "when" "unless" "use" "export" "test"
    "test-fault" "property")
  (#same-line? @_name @anchor))

; In vectors, they go under the first element.
(vector . (_) @anchor) @align

; So do the names of a let and the like, even after the rule for calls.
(list . (symbol) @_name . (list . (_) @anchor) @align
  (#any-of? @_name "function" "macro" "let" "loop"))

; And those of a property, which come after its text.
(list . (symbol) @_name . (_) . (list . (_) @anchor) @align
  (#eq? @_name "property"))
