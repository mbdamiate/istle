# fibers.ist in Janet: values that pass through channels and two fibers.

(def count 500000)

(defn relay [from to]
  (repeat count
    (ev/give to (+ 1 (ev/take from)))))

(def first-channel (ev/chan))
(def second-channel (ev/chan))
(def third-channel (ev/chan))
(ev/spawn (relay first-channel second-channel))
(ev/spawn (relay second-channel third-channel))

(var total 0)
(for i 0 count
  (ev/give first-channel i)
  (+= total (ev/take third-channel)))
(print total)
