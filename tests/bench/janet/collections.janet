# collections.ist in Janet. Janet arrays and tables change in place, where Istle builds a new
# version of the vector or table at every step.

(def size 200000)

(def numbers @[])
(for i 0 size (array/push numbers i))

(def squares @{})
(for i 0 size (put squares i (* i i)))

(for i 0 size (put numbers i (* 2 (get numbers i))))

(var total 0)
(for i 0 size
  (set total (% (+ total (get numbers i) (get squares i)) 1000003)))
(print total)
