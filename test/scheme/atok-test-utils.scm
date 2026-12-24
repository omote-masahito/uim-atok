;;; atok-test-utils.scm: loads the tree's atok.scm for the tests
;;;
;;; Copyright (c) 2026 Masahito Omote
;;; SPDX-License-Identifier: BSD-3-Clause
;;; The license is that of uim; see the file LICENSE.

;;; Runs in uim-sh, with SigScheme's unittest library, as uim's own test2/.
;;; uim-sh has no bridge (GTK+, XIM...), so what an input method asks of it
;;; is recorded here instead.  test/run-test.rb sets the environment.

(require-extension (srfi 1 2) (unittest))

(define test-srcdir (getenv "UIM_ATOK_SRCDIR"))

;; Settings that ~/.uim would give: nothing of what is installed is used.
(define atok-backend 'direct)
(define atok-helper-command
  (or (getenv "UIM_ATOK_TEST_HELPER") "/nonexistent/uim-atok-helper"))
(define atok-helper-args
  (let ((args (getenv "UIM_ATOK_TEST_HELPER_ARGS")))
    (if args (read (open-input-string args)) '())))
(define atok-tool-command "/nonexistent/uim-atok-tool")

(set! enabled-im-list '(atok))
(load (string-append test-srcdir "/scm/atok.scm"))

;;; ------------------------------------------------------------------
;;; the bridge

(define test-events '())
(define (test-event! ev) (set! test-events (cons ev test-events)))
;; what the bridge was asked since the last call, oldest first
(define (test-take-events)
  (let ((evs (reverse test-events)))
    (set! test-events '())
    evs))

(define test-preedit '())

;; uim's own takes the C uim_context
(define (im-retrieve-context uc)
  (if (pair? uc)
      uc
      (find (lambda (c) (eqv? (context-uc c) uc)) context-list)))
(define (im-set-encoding uc encoding) #f)
(define (im-commit uc str) (test-event! (list 'commit str)))
(define (im-clear-preedit uc) (set! test-preedit '()))
(define (im-pushback-preedit uc attr str)
  (set! test-preedit (cons (cons attr str) test-preedit)))
(define (im-update-preedit uc)
  (test-event! (cons 'preedit (reverse test-preedit))))
(define (im-activate-candidate-selector uc nr limit)
  (test-event! (list 'cand-activate nr limit)))
(define (im-select-candidate uc idx) (test-event! (list 'cand-select idx)))
(define (im-deactivate-candidate-selector uc) (test-event! '(cand-deactivate)))
(define (im-update-prop-list uc str) #f)
(define (im-clear-mode-list uc) #f)
(define (im-pushback-mode-list uc str) #f)
(define (im-update-mode-list uc) #f)
(define (im-update-mode uc mode) #f)
(define (uim-notify-info msg) (test-event! (list 'info msg)) #t)
(define (uim-notify-fatal msg) (test-event! (list 'fatal msg)) #t)

(define (test-new-context uc)
  (let ((c (create-context uc "ja" 'atok)))
    (setup-context c)
    c))

;;; ------------------------------------------------------------------
;;; a helper that says what the test tells it to (for the unit tests; the
;;; Ruby tests run a process instead)

(define test-requests '())
(define (test-take-requests)
  (let ((reqs (reverse test-requests)))
    (set! test-requests '())
    reqs))

;; Answers to come: an alist, or #f for a helper that has died.  Without
;; any, `new' gets a new id and everything else an empty state.
(define test-responses '())
(define (test-respond! . resps)
  (set! test-responses (append test-responses resps)))

(define test-next-id 1)

(define (test-use-scripted-helper!)
  (set! atok-helper-ensure
        (lambda ()
          (set! atok-helper-out #t)
          #t))
  (set! atok-helper-close
        (lambda ()
          (set! atok-helper-out #f)
          (set! atok-helper-generation (+ atok-helper-generation 1))))
  (set! atok-helper-send-raw
        (lambda (line)
          (set! test-requests (cons line test-requests))
          (cond
           ((pair? test-responses)
            (let ((resp (car test-responses)))
              (set! test-responses (cdr test-responses))
              (if (not resp)
                  (atok-helper-close))
              resp))
           ((string=? line "new")
            (let ((id test-next-id))
              (set! test-next-id (+ id 1))
              (list (cons 'id id))))
           (else (test-state))))))

;; a state as the helper answers it, with PARTS before the defaults
(define (test-state . parts)
  (append parts '((consumed . #t) (preedit) (caret . 0))))

;; a new context that is on, with nothing recorded
(define (test-new-on-context uc)
  (let ((c (test-new-context uc)))
    (atok-set-on! c #t)
    (test-take-requests)
    (test-take-events)
    c))
