;;; test-atok-key.scm: uim's keys -> IIIMF's keycode, keychar, modifier
;;;
;;; Copyright (c) 2026 Masahito Omote
;;; SPDX-License-Identifier: BSD-3-Clause
;;; The license is that of uim; see the file LICENSE.

(load (string-append (getenv "UIM_ATOK_SRCDIR") "/test/scheme/atok-test-utils.scm"))

(define shift 1)
(define ctrl 2)
(define alt 4)                          ; uim's values; IIIMF has 8 for Alt
(define meta 8)                         ; and 4 for Meta

(define (char-key c state) (atok-translate-key (char->integer c) state))

(test-begin "modifiers")
(test-equal 0 (atok-modifier 0))
(test-equal 1 (atok-modifier shift))
(test-equal 2 (atok-modifier ctrl))
(test-equal 8 (atok-modifier alt))
(test-equal 4 (atok-modifier meta))
(test-equal 15 (atok-modifier (+ shift ctrl alt meta)))
(test-end)

(test-begin "letters and digits")
(test-equal '(65 97 0) (char-key #\a 0))
(test-equal '(90 122 0) (char-key #\z 0))
(test-equal '(65 97 2) (char-key #\a ctrl))
(test-equal '(65 65 1) (char-key #\A shift))
;; Caps Lock gives a capital without Shift
(test-equal '(65 65 1) (char-key #\A 0))
(test-equal '(90 90 3) (char-key #\Z ctrl))
(test-equal '(48 48 0) (char-key #\0 0))
(test-equal '(57 57 0) (char-key #\9 0))
(test-end)

(test-begin "symbols")
(test-equal '(32 32 0) (char-key #\space 0))
(test-equal '(47 47 0) (char-key #\/ 0))
(test-equal '(47 63 1) (char-key #\? shift))
(test-equal '(192 96 0) (char-key #\` 0))
(test-equal '(192 126 1) (char-key #\~ shift))
(test-equal '(92 124 1) (char-key #\| shift))
;; % goes as Shift+5
(test-equal '(53 37 1) (char-key #\% shift))
(test-equal '(53 37 1) (char-key #\% 0))
;; every printable character has a translation that keeps the character
(let loop ((k 32))
  (if (< k 127)
      (let ((r (atok-translate-key k 0)))
        (test-true (string-append "printable " (number->string k))
                   (and r (= (length r) 3) (= (cadr r) k)))
        (loop (+ k 1)))))
(test-end)

(test-begin "special keys")
(test-equal '(10 10 0) (atok-translate-key 'return 0))
(test-equal '(8 8 0) (atok-translate-key 'backspace 0))
(test-equal '(27 27 0) (atok-translate-key 'escape 0))
(test-equal '(9 9 1) (atok-translate-key 'tab shift))
;; those without a control character have keychar 0
(test-equal '(127 0 0) (atok-translate-key 'delete 0))
(test-equal '(37 0 1) (atok-translate-key 'left shift))
(test-equal '(112 0 0) (atok-translate-key 'F1 0))
(test-equal '(123 0 2) (atok-translate-key 'F12 ctrl))
(test-end)

(test-begin "keys ATOK does not get")
(test-false (atok-translate-key 'F13 0))
(test-false (atok-translate-key 'Shift_key 0))
(test-false (atok-translate-key 127 0))
(test-false (atok-translate-key 233 0))
(test-false (atok-translate-key #f 0))
(test-end)

(test-begin "conversion hot key")
(test-true (atok-conversion-hotkey? 'zenkaku-hankaku 0))
(test-true (atok-conversion-hotkey? 'Kanji 0))
(test-false (atok-conversion-hotkey? 32 shift))
(test-false (atok-conversion-hotkey? 'F13 0))
(test-end)

(test-begin "keys of ATOK's windows")
(test-equal "property" (atok-tool-for-key 'F12 ctrl))
(test-equal "regword" (atok-tool-for-key 'F7 ctrl))
(test-equal "charpalette" (atok-tool-for-key 'F11 ctrl))
(test-false (atok-tool-for-key 'F12 0))
(test-false (atok-tool-for-key 'F12 (+ ctrl shift)))
(test-false (atok-tool-for-key 'F6 ctrl))
(test-false (atok-tool-for-key 'F13 ctrl))
(test-end)

(test-report-result)
