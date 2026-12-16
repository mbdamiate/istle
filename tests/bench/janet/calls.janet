# calls.ist in Janet: calls of functions, most of them not in tail position.

(defn fibonacci [n]
  (if (< n 2)
    n
    (+ (fibonacci (- n 1)) (fibonacci (- n 2)))))

(print (fibonacci 30))
