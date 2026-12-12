; Arithmetic obligations for View, Shape, Buffer and sequence kernels.
; Model size_t by a natural number bounded by M. Use mathematical integers
; so a wrapped intermediate is a counterexample, never a valid result.
(set-logic QF_NIA)
(declare-const M Int)
(declare-const n Int)
(declare-const k Int)
(declare-const w Int)
(declare-const i Int)
(assert (and (> M 0) (<= 0 n M) (<= 0 k M) (<= 1 w M) (<= 0 i M)))
; take/split_at validate the cut before subtracting. A valid index in
; the suffix maps inside the original run.
(push)
(assert (<= k n))
(assert (not (and (<= 0 (- n k) M) (= n (+ k (- n k)))
                  (=> (< i (- n k)) (<= k (+ k i) (- n 1))))))
(check-sat)
(pop)
; next/prev and neighbours, including the step to the end sentinel.
(push)
(assert (< i n))
(assert (not (and (<= (+ i 1) n M) (=> (> i 0) (<= 0 (- i 1) (- n 1))))))
(check-sat)
(pop)
; Given n = q*w + r, 0 <= r < w, the induction step from block i to
; i+1 cannot cross the full prefix. The tail starts at its exact end.
(declare-const q Int)
(declare-const r Int)
(push)
(assert (and (>= q 0) (<= 0 r) (< r w) (= n (+ (* q w) r))))
(assert (not (and (<= 0 (- n r) M) (= (- n r) (* q w))
                  (=> (< i q) (<= 0 (* i w) (+ (* i w) w) (- n r) M))
                  (=> (< k r) (< (+ (* q w) k) n)))))
(check-sat)
(pop)
; Multiplication guard n <= M / w. Applies successively to shape
; products, rectangle elements and allocation bytes. w=0 is handled
; separately by the rectangle factory and has product zero.
(push)
(assert (and (>= q 0) (<= 0 r) (< r w) (= M (+ (* q w) r))))
(assert (not (= (<= n q) (<= (* n w) M))))
(check-sat)
(pop)
; Flattening one coordinate, applied recursively to trailing axes.
(push)
(assert (and (<= (* n w) M) (< i n) (< k w)))
(assert (not (and (<= 0 (* i w) M) (< (+ (* i w) k) (* n w)))))
(check-sat)
(pop)
; Append k elements after n. The refusal test precedes the sum, and
; every destination n+i is strictly inside the requested live extent.
(push)
(assert (<= k (- M n)))
(assert (not (and (<= n (+ n k) M)
                  (=> (< i k) (<= n (+ n i) (- (+ n k) 1))))))
(check-sat)
(pop)
; Removing a last element of a nonempty stack strictly decreases the
; live length. The removed slot is disjoint from the entire new prefix.
(push)
(assert (> n 0))
(assert (not (and (<= 0 (- n 1)) (< (- n 1) n)
                  (=> (< i (- n 1)) (distinct i (- n 1))))))
(check-sat)
(pop)
; Stable compaction. At read index i, k elements were kept. A write
; cannot reach the unread tail. Both keep and merge preserve k <= i.
(push)
(assert (and (<= k i) (< i n)))
(assert (not (and (< k n) (< k (+ i 1)) (<= (+ k 1) (+ i 1) n)
                  (=> (> k 0) (<= 0 (- k 1) (- i 1))))))
(check-sat)
(pop)
; Bounded publication with used=n, capacity=w and input length=k.
(push)
(assert (and (<= n w) (<= k (- w n))))
(assert (not (and (<= (+ n k) w M) (=> (< i k) (<= n (+ n i) (- w 1))))))
(check-sat)
(pop)
; A full tail is advanced to a fresh block before its first write.
; n is total, k is occupancy and i is the new block capacity.
(push)
(assert (and (< n M) (<= k w) (> i 0)))
(assert (not (and (<= (+ n 1) M) (< (ite (= k w) 0 k) (ite (= k w) i w)))))
(check-sat)
(pop)
