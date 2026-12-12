; HistoryRing. Model a record by logical position i. Physical and logical
; orders differ by exactly one rotation, even for a whole-ring eviction.
(set-logic QF_LIA)
(declare-const limit Int)
(declare-const head Int)
(declare-const used Int)
(declare-const drop Int)
(declare-const i Int)
(declare-const j Int)
(define-fun pos ((h Int) (k Int)) Int
  (ite (< k (- limit h)) (+ h k) (- k (- limit h))))
(assert (and (> limit 0) (<= 0 head) (< head limit) (<= 0 used limit)
             (<= 1 drop limit) (<= 0 i) (< i limit)))
; Each live index fits and each has its own slot.
(push)
(assert (and (<= 0 j) (< j limit)))
(assert (or (< (pos head i) 0) (>= (pos head i) limit)
            (and (distinct i j) (= (pos head i) (pos head j)))))
(check-sat)
(pop)
; Each published run fits. Their lengths sum to used, and the split
; maps every logical index to its exact physical index.
(define-fun first () Int (ite (< used (- limit head)) used (- limit head)))
(push)
(assert (or (< first 0) (> (+ head first) limit) (< (- used first) 0)
            (> (- used first) head)
            (and (< i used) (distinct (pos head i) (ite (< i first) (+ head i) (- i first))))))
(check-sat)
(pop)
; Full turnover. The next insertion reuses the old first slot. Every
; survivor stays at precisely its old address. This includes drop=limit.
(define-fun next () Int (pos head drop))
(define-fun kept () Int (- limit drop))
(assert (or (< next 0) (>= next limit) (> (+ kept 1) limit)
            (distinct (pos next kept) head)
            (and (< i kept) (distinct (pos next i) (pos head (+ i drop))))))
(check-sat)
