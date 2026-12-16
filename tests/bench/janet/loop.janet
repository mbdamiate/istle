# loop.ist in Janet: arithmetic with no collections. Janet numbers are all floats.

(var total 0)
(var average 0)
(for i 0 1000000
  (set total (% (+ total (* i i)) 1000003))
  (set average (/ (+ (* average i) i) (+ i 1))))
(print total " " average)
