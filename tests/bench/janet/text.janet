# text.ist in Janet. Janet buffers grow in place, where joining a piece to an Istle buffer
# copies it.

(def parts @"")
(for i 0 50000
  (buffer/push-string parts (string i) "," (string (* i 7)) "\n"))
(def text (string parts))

(var total 0)
(each row (string/split "\n" text)
  (unless (empty? row)
    (+= total (length (string/split "," row)))))
(print total)
