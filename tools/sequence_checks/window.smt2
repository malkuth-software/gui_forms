; Every query negates a preservation rule. Natural numbers model size_t
; up to M. L is the smaller ptrdiff_t byte limit converted to elements.
(set-logic QF_LIA)
(declare-const M Int)
(declare-const L Int)
(declare-const head Int)
(declare-const tail Int)
(declare-const cap Int)
(declare-const count Int)
(declare-const index Int)
(define-fun live () Int (- tail head))
(assert (and (<= 0 head tail cap M) (<= live L M) (<= 0 count M)))
; A validated acknowledgement retires a prefix. A full drain resets
; both cursors, otherwise head remains strictly below tail.
(push)
(assert (<= count live))
(assert (not (and (<= head (+ head count) tail M)
                  (= (- tail (+ head count)) (- live count))
                  (= (= (+ head count) tail) (= count live)))))
(check-sat)
(pop)
; Both size checks are by subtraction. The tail addition fits whenever
; the fast path is taken. Otherwise the replacement request fits as well.
(assert (<= count (- L live)))
(push)
(assert (<= count (- cap tail)))
(assert (not (and (<= (+ tail count) cap M) (<= (+ live count) L))))
(check-sat)
(pop)
; Rebase preserves each surviving index and disjoins the appended run.
(push)
(assert (and (<= 0 index) (< index live)))
(assert (not (and (<= head (+ head index)) (< (+ head index) tail)
                  (< index live) (<= live (+ live count) L))))
(check-sat)
(pop)
; The deliberate extra slot in the slack-growth path cannot wrap.
(push)
(assert (and (<= (+ live count) cap) (< cap L)))
(assert (not (and (<= (+ live count) (+ cap 1) L M) (> (+ cap 1) cap))))
(check-sat)
(pop)
; Compacting a prefix of at least floor(cap/4) moves at most three
; elements per retired element plus the three-element rounding remainder.
(push)
(assert (>= head (div cap 4)))
(assert (> live (+ (* 3 head) 3)))
(check-sat)
(pop)
