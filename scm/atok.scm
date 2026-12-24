;;; atok.scm: ATOK X3 for Linux, for uim
;;;
;;; ATOK X3 (2007) is a 32-bit IIIMF language engine.  uim talks to it
;;; through a 32-bit helper process that speaks line oriented requests and
;;; answers with one S-expression per line, so this file is plain Scheme
;;; and needs no native plugin.  There are two helpers, with the same
;;; protocol (`atok-backend' chooses):
;;;
;;;   direct  uim --pipe--> uim-atok-helper-direct --unix socket-->
;;;             uim-atok-helper-direct --engine (one per user, ATOK inside)
;;;   iiimd   uim --pipe--> uim-atok-helper-iiimd --IIIMP--> iiimd (ATOK inside)
;;;
;;; Copyright (c) 2026 Masahito Omote
;;; SPDX-License-Identifier: BSD-3-Clause
;;; The license is that of uim; see the file LICENSE.

(require-extension (srfi 1 2))

(require "util.scm")
(require "process.scm")
(require "fileio.scm")
(require-custom "generic-key-custom.scm")

;;; ------------------------------------------------------------------
;;; settings (override in ~/.uim)
;;;
;;; This file is loaded lazily, i.e. after ~/.uim has been read, so each
;;; setting keeps a value that ~/.uim has already given it.

(define atok-helper-direct-command "/usr/local/libexec/uim-atok-helper-direct")
(define atok-helper-iiimd-command "/usr/local/libexec/uim-atok-helper-iiimd")

;; Which way to ATOK: 'direct (the helper's own engine process loads ATOK)
;; or 'iiimd (ATOK runs in iiimd, the IIIMF server).  When ~/.uim does not
;; say, the direct helper is used if it is installed, else the iiimd one.
;; The two keep ATOK's learning data in different places (README).
(define atok-backend
  (cond
   ((symbol-bound? 'atok-backend) atok-backend)
   ((file-readable? atok-helper-direct-command) 'direct)
   ((file-readable? atok-helper-iiimd-command) 'iiimd)
   (else 'direct)))

;; The helper to run; set this only to use one that is installed elsewhere.
(define atok-helper-command
  (if (symbol-bound? 'atok-helper-command)
      atok-helper-command
      (if (eq? atok-backend 'iiimd)
          atok-helper-iiimd-command
          atok-helper-direct-command)))
;; Extra arguments for the helper.  Each helper ignores the other's.
;; direct (handed to the engine it starts; an engine that already runs
;; keeps its own):
;;   "--data-dir" DIR    ATOK's user data (default ~/.local/share/uim-atok)
;;   "--idle" SECONDS    the engine leaves this long after its last client
;; iiimd:
;;   "--server" DIR      directory of iiimd's unix socket (or the socket
;;                       itself), e.g. "/var/run/iiim/.iiimp-unix"
;;   "--allow-tcp"       let the IIIMF client library use TCP
;; both:
;;   "--no-sandbox"      don't confine the helper/engine (troubleshooting)
;;   "--require-sandbox" don't reach ATOK unless fully confined
(define atok-helper-args
  (if (symbol-bound? 'atok-helper-args)
      atok-helper-args
      '()))
(define atok-show-status-in-toolbar?
  (if (symbol-bound? 'atok-show-status-in-toolbar?)
      atok-show-status-in-toolbar?
      #t))

;; ATOK's own windows (properties, word registration, character palette)
;; are opened with this command (install-system.sh --aux; see README).
(define atok-tool-command
  (if (symbol-bound? 'atok-tool-command)
      atok-tool-command
      "/usr/local/bin/uim-atok-tool"))
;; ATOK's palette (its toolbar: on/off, input mode, conversion mode and
;; its menu) for the context that has the focus, as ATOK shows it with its
;; own IIIMF clients.  It is started with the first ATOK context that gains
;; the focus, on that application's X display, and stays as long as
;; applications use ATOK there (install-system.sh --aux).  An ATOK context
;; is then made when an input field gains the focus, not at the first key.
(define atok-palette?
  (if (symbol-bound? 'atok-palette?)
      atok-palette?
      #t))
;; While ATOK is on and nothing is being composed, ATOK's own keys for
;; those windows open them: Ctrl+F12 properties, Ctrl+F7 word registration,
;; Ctrl+F11 character palette.  #f hands the keys to ATOK as before 0.4.0
;; (ATOK takes them, and nothing shows unless the palette is up).
(define atok-tool-keys?
  (if (symbol-bound? 'atok-tool-keys?)
      atok-tool-keys?
      #t))
;; What the character palette confirms goes to the application the palette
;; was opened from.  When: 'gtk, at once where uim is the GTK+ input module
;; of the application, elsewhere when the application is next used (it
;; regains the focus or a key is typed); #t, at once everywhere; #f, never
;; at once.  At that moment the application is not the active window:
;; ATOK's is.  The GTK+ input module passes text on to an inactive window
;; (tried with GTK+ 3).  uim's Qt 5 module, as its source reads, hands text
;; to the focus object of the application and has none then; through
;; uim-xim (tried with xterm) the text did not arrive, and neither did what
;; was typed afterwards.  See README.
(define atok-tool-commit-at-once
  (if (symbol-bound? 'atok-tool-commit-at-once)
      atok-tool-commit-at-once
      'gtk))

;; With ATOK's palette, ATOK's own windows at the text cursor, as ATOK
;; shows them with its own IIIMF clients:
;;   #t           all of them: its candidate window, the homonym usage (End)
;;                and the notes on a candidate (these two need atok-gtk-fix
;;                or ATOK's update for GTK+ 2.16; README)
;;   'candidates  its candidate window.  The homonym usage and the notes
;;                are not shown at all.
;;   #f           none: uim's candidate window shows ATOK's candidates,
;;                with the homonym usage and the notes as annotations, as
;;                before 0.5.0
;; ATOK's windows need a uim that tells where the text cursor is
;; (uim_set_cursor_location: a uim with the patch in uim-patch/, master or
;; 1.9.6; the GTK+ 3 module and uim-xim).  For a Wayland client they need
;; GNOME Shell with the extension in gnome-shell/ as well.  Where the text
;; cursor is not known, it is as with #f.
(define atok-native-windows?
  (if (symbol-bound? 'atok-native-windows?)
      atok-native-windows?
      #t))

;; ATOK's own windows are GTK+ 2 programs of 2007.  On GTK+ 2.15 and later
;; its notes and homonym usage windows lay out their rows side by side, and
;; its palette does not turn vertical, unless ATOK's update for GTK+ 2.16
;; (atokx3gtk216.tar.gz) is installed.  uim-atok-tool can preload a fix
;; into them (uim-atok-gtkfix.so; README):
;;   'auto  that fix unless the update is installed; the size of the windows
;;          for high resolutions in any case
;;   #t     always (harmless with the update)
;;   #f     never
(define atok-gtk-fix
  (if (symbol-bound? 'atok-gtk-fix)
      atok-gtk-fix
      'auto))

(define (atok-gtk-fix-arg)
  (cond ((eq? atok-gtk-fix #t) "on")
        ((not atok-gtk-fix) "off")
        (else "auto")))

;; With ATOK's palette (atok-palette?): #f shows no palette window, while
;; ATOK's own windows at the text cursor are still shown (uim's toolbar
;; still shows ATOK's state).  Needs ATOK 20.0.3.0, of JustSystems' update
;; module (README); before that, the palette window is shown anyway.
(define atok-palette-window?
  (if (symbol-bound? 'atok-palette-window?)
      atok-palette-window?
      #t))
;; #t: ATOK shows its status (as on the palette) in a small window at the
;; text cursor while it is on.  Needs ATOK 20.0.3.0 too.
(define atok-status-window?
  (if (symbol-bound? 'atok-status-window?)
      atok-status-window?
      #f))

;; the arguments for uim-atok-tool that carry the settings above
(define (atok-tool-window-args)
  (list "--gtk-fix" (atok-gtk-fix-arg)
        "--palette-window" (if atok-palette-window? "on" "off")
        "--status-window" (if atok-status-window? "on" "off")))

;; the command line for its window WHAT; the engine it may start and the
;; server it goes to are those of the helper, so it gets the same arguments
(define (atok-tool-command-line what)
  (append (list atok-tool-command
                "--backend" (symbol->string atok-backend))
          (atok-tool-window-args)
          (list what)
          (if (null? atok-helper-args)
              '()
              (cons "--" atok-helper-args))))

(define atok-im-name-label (N_ "ATOK"))
(define atok-im-short-desc (N_ "ATOK X3"))

;;; ------------------------------------------------------------------
;;; helper process (shared by all contexts)

(define atok-helper-in #f)    ; file port
(define atok-helper-out #f)   ; fd
(define atok-helper-failed? #f)
;; The helper passes the text cursor on to ATOK's palette host (0.5.0).
(define atok-helper-spot? #f)
;; Counts helper processes.  A context id is only meaningful to the
;; helper that issued it; a restarted helper starts numbering again.
(define atok-helper-generation 0)
(define atok-sandbox-warned? #f)
;; The helper passes ATOK's palette to the palette host (0.4.3 and later;
;; with the direct helper, it is the engine that says so).
(define atok-helper-relays? #f)

(define (atok-ref key alist)
  (let ((p (assq key alist)))
    (and p (cdr p))))

(define (atok-read-sexp str)
  (guard (err (#t #f))
    (read (open-input-string str))))

(define (atok-helper-close)
  (if atok-helper-in
      (guard (err (#t #f)) (close-file-port atok-helper-in)))
  (if atok-helper-out
      (guard (err (#t #f)) (file-close atok-helper-out)))
  (set! atok-helper-in #f)
  (set! atok-helper-out #f)
  (set! atok-helper-generation (+ atok-helper-generation 1)))

;; The last error shown, so that an engine or iiimd that cannot be
;; reached is reported once and not on every key.
(define atok-last-error #f)

(define (atok-notify-error resp)
  (let ((msg (atok-ref 'error resp)))
    (if (not (equal? msg atok-last-error))
        (begin
          (set! atok-last-error msg)
          (uim-notify-info (string-append "uim-atok: " msg))))))

;; Writing to the pipe of a helper that has died raises SIGPIPE, and
;; unless the application ignores that signal (GTK does, others don't)
;; it kills the application.  uim has no way to block the signal from
;; Scheme, so look before writing: poll(2) reports POLLERR on the write
;; end once the reader is gone.  (A helper dying between this check and
;; the write is still fatal; that window is a few microseconds.)
(define atok-poll-out (assq-cdr '$POLLOUT file-poll-flags-alist))
(define atok-poll-gone
  (apply bitwise-ior
         (map (lambda (flag)
                (or (assq-cdr flag file-poll-flags-alist) 0))
              '($POLLERR $POLLHUP $POLLNVAL))))

(define (atok-helper-alive?)
  (let ((ret (file-poll (list (cons atok-helper-out atok-poll-out)) 0)))
    (or (not (pair? ret))               ; poll failed, or the pipe is just
                                        ; full: no evidence that it is gone
        (= 0 (bitwise-and (cdar ret) atok-poll-gone)))))

;; Sends one request line and returns the response alist (which may be
;; an error alist), or #f when the helper itself is gone.
(define (atok-helper-send-raw line)
  (and atok-helper-out
       (if (or (not (atok-helper-alive?))
               (< (file-write-string atok-helper-out (string-append line "\n")) 0))
           (begin
             (atok-helper-close)
             (uim-notify-fatal (N_ "uim-atok: uim-atok-helper is gone"))
             #f)
           (let* ((res (file-read-line atok-helper-in))
                  (resp (and (string? res) (atok-read-sexp res))))
             (if (list? resp)
                 resp
                 (begin
                   (atok-helper-close)
                   (uim-notify-fatal (N_ "uim-atok: uim-atok-helper is gone"))
                   #f))))))

;; Like atok-helper-send-raw, but errors are reported and become #f.
(define (atok-helper-send line)
  (let ((resp (atok-helper-send-raw line)))
    (cond
     ((not resp) #f)
     ((atok-ref 'error resp)
      (atok-notify-error resp)
      #f)
     (else
      (set! atok-last-error #f)
      resp))))

;; The process that handles what is typed confines itself (the engine of
;; the direct helper, which has ATOK loaded; the iiimd helper, which has
;; the IIIMF client library loaded).  Tell the user once when the kernel
;; could not provide that.  `off' means it was switched off on purpose,
;; `unknown' that the engine could not be started (which the first `new'
;; reports).
(define (atok-check-sandbox level)
  (if (and (not atok-sandbox-warned?)
           (not (memq level '(full off unknown))))
      (begin
        (set! atok-sandbox-warned? #t)
        (uim-notify-info
         (if (eq? level 'fs)
             "uim-atok: cannot block TCP on this kernel (Landlock < 4)"
             "uim-atok: running without a sandbox (no Landlock)")))))

(define (atok-helper-start)
  (let ((fds (process-io atok-helper-command
                         (cons atok-helper-command atok-helper-args))))
    (and fds
         (begin
           (set! atok-helper-in (open-file-port (car fds)))
           (set! atok-helper-out (cdr fds))
           (let ((hello (atok-helper-send "hello")))
             (if (and hello (atok-ref 'uim-atok-helper hello))
                 (begin
                   (atok-check-sandbox (atok-ref 'sandbox hello))
                   (set! atok-helper-relays? (eq? (atok-ref 'aux-relay hello) #t))
                   (set! atok-helper-spot? (eq? (atok-ref 'spot hello) #t))
                   #t)
                 (begin
                   (atok-helper-close)
                   #f)))))))

(define (atok-helper-ensure)
  (or atok-helper-out
      (and (not atok-helper-failed?)
           (or (atok-helper-start)
               (begin
                 (set! atok-helper-failed? #t)
                 (uim-notify-fatal
                  (string-append "uim-atok: cannot start " atok-helper-command))
                 #f)))))

;;; ------------------------------------------------------------------
;;; context

(define atok-context-rec-spec
  (append
   context-rec-spec
   (list
    (list 'ic-id       #f)   ; context id in the helper
    (list 'ic-gen      -1)   ; atok-helper-generation that issued ic-id
    (list 'on          #f)
    (list 'has-preedit #f)
    (list 'cands       '())  ; candidates of the page ATOK shows
    (list 'cand-labels '())  ; and ATOK's label of each: the key that picks it
    (list 'cand-notes  '())  ; and what ATOK tells of each (the annotation)
    (list 'cand-active #f)
    (list 'status      "")
    (list 'status-head "")
    (list 'palette     #f)   ; the helper says ATOK's palette is up for it
    (list 'spot-reported #f) ; (origin x y width height): the text cursor, as
                             ; the bridge tells it ('screen or 'window)
    (list 'spot-sent   #f)   ; the one the helper was told
    (list 'atokwin     #f)   ; ATOK shows its own candidate window for it
    (list 'consumed    #f))))
(define-record 'atok-context atok-context-rec-spec)
(define atok-context-new-internal atok-context-new)

;; AC's context id, if the running helper knows it.
(define (atok-live-ic-id ac)
  (and atok-helper-out
       (atok-context-ic-id ac)
       (= (atok-context-ic-gen ac) atok-helper-generation)
       (atok-context-ic-id ac)))

(define (atok-native-wanted?)
  (and atok-native-windows? atok-palette? atok-helper-spot?))

;; which of ATOK's windows, for the helper (ATOKWIN_NATIVE_* of atokwin.h)
(define (atok-native-which)
  (if (eq? atok-native-windows? 'candidates) 2 1))

;; Where the focused window is on the screen: (PID X Y SCALE), which the
;; extension of GNOME Shell keeps in a file (gnome-shell/); #f if this is
;; not known or the window is not this process's.
(define atok-focus-window-file
  (let ((dir (getenv "XDG_RUNTIME_DIR")))
    (and (string? dir)
         (not (string=? dir ""))
         (string-append dir "/uim-atok/focus-window"))))

(define (atok-focus-window)
  (and atok-focus-window-file
       (guard (err (#t #f))
         (and (file-readable? atok-focus-window-file)
              (let ((fd (file-open atok-focus-window-file
                                   (file-open-flags-number '($O_RDONLY)) 0)))
                (and (integer? fd)
                     (>= fd 0)
                     (let* ((line (file-read-line (open-file-port fd)))
                            (w (begin
                                 (file-close fd)
                                 (and (string? line) (atok-read-sexp line)))))
                       (and (list? w)
                            (= (length w) 4)
                            (every integer? w)
                            (= (car w) (current-process-id))
                            w))))))))

;; (x y width height): AC's text cursor on the screen, #f if not known.
;; This is asked anew for every request: the window may have moved since
;; the bridge reported the cursor.
(define (atok-screen-spot ac)
  (let ((reported (atok-context-spot-reported ac)))
    (cond ((not reported) #f)
          ((eq? (car reported) 'screen) (cdr reported))
          (else
           (let ((w (atok-focus-window)))
             (and w
                  (let ((scale (lambda (n) (quotient (* n (list-ref w 3)) 1000)))
                        (rect (cdr reported)))
                    (list (+ (list-ref w 1) (scale (list-ref rect 0)))
                          (+ (list-ref w 2) (scale (list-ref rect 1)))
                          (scale (list-ref rect 2))
                          (scale (list-ref rect 3))))))))))

;; " @ X Y W H" when the helper is to learn where the text cursor is now;
;; it does before it does the request (atokwin.h)
(define (atok-spot-suffix ac)
  (let ((spot (and (atok-native-wanted?) (atok-screen-spot ac))))
    (if (and spot
             (not (equal? spot (atok-context-spot-sent ac))))
        (begin
          (atok-context-set-spot-sent! ac spot)
          (apply string-append " @"
                 (map (lambda (n) (string-append " " (number->string n)))
                      (append spot (list (atok-native-which))))))
        "")))

(define (atok-request-line ac verb args)
  (string-append
   (apply string-append
          verb " " (number->string (atok-context-ic-id ac))
          (map (lambda (n) (string-append " " (number->string n))) args))
   (atok-spot-suffix ac)))

;; Gives AC a fresh input context in the helper.  With RESTORE-ON?, ATOK
;; is turned back on in it (AC had one before and it was on).
(define (atok-create-ic ac restore-on?)
  (atok-context-set-ic-id! ac #f)
  (atok-context-set-spot-sent! ac #f)
  (atok-context-set-atokwin! ac #f)
  (let* ((resp (atok-helper-send "new"))
         (id (and resp (atok-ref 'id resp))))
    (and (integer? id)
         (begin
           (atok-context-set-ic-id! ac id)
           (atok-context-set-ic-gen! ac atok-helper-generation)
           (if restore-on?
               (atok-helper-send (atok-request-line ac "on" '())))
           id))))

;; What AC shows belongs to an input context that no longer exists.
(define (atok-forget-ui ac)
  (atok-deactivate-candidates ac)
  (if (atok-context-has-preedit ac)
      (begin
        (context-update-preedit ac '())
        (atok-context-set-has-preedit! ac #f))))

;; Sends VERB with ARGS for AC's input context.  When the context is gone
;; (the engine, iiimd or the helper was restarted), it is recreated once
;; and ATOK turned back on.
(define (atok-request ac verb . args)
  (let ((restore-on? (and (atok-context-on ac)
                          (not (member verb '("on" "off"))))))
    (and (atok-helper-ensure)
         (or (atok-live-ic-id ac)
             (begin
               (if (atok-context-ic-id ac)
                   (atok-forget-ui ac))
               (atok-create-ic ac restore-on?)))
         (let ((resp (atok-helper-send-raw (atok-request-line ac verb args))))
           (cond
            ((not resp)                 ; the helper died
             (atok-forget-ui ac)
             #f)
            ((memq (atok-ref 'code resp) '(invalid-context lost-connection))
             (atok-forget-ui ac)
             (and (atok-create-ic ac restore-on?)
                  (atok-helper-send (atok-request-line ac verb args))))
            ((atok-ref 'error resp)
             (atok-notify-error resp)
             #f)
            (else
             (set! atok-last-error #f)
             resp))))))

;;; ------------------------------------------------------------------
;;; reflecting the helper's state

;; The helper already splits the preedit at the caret, because uim's
;; string procedures count bytes, not characters.
(define (atok-preedit-attr fb)
  (cond
   ((= fb -1) preedit-cursor)
   ((= fb 1) (bitwise-ior preedit-reverse preedit-cursor))
   ((= fb 2) preedit-underline)
   (else preedit-none)))

;; ((fb . str) ...) -> ((attr . str) ...) for context-update-preedit
(define (atok-compose-preedit segs)
  (map (lambda (seg)
         (cons (atok-preedit-attr (car seg)) (cdr seg)))
       segs))

(define (atok-update-preedit ac resp)
  (let* ((p (assq 'preedit resp))
         (segs (if p (cdr p) '())))
    (cond
     ((not (null? segs))
      (context-update-preedit ac (atok-compose-preedit segs))
      (atok-context-set-has-preedit! ac #t))
     ((atok-context-has-preedit ac)
      (context-update-preedit ac '())
      (atok-context-set-has-preedit! ac #f)))))

(define (atok-update-commit ac resp)
  (let ((c (assq 'commit resp)))
    (if c
        (for-each (lambda (s)
                    (if (and (string? s) (not (string=? s "")))
                        (im-commit ac s)))
                  (cdr c)))))

(define (atok-deactivate-candidates ac)
  (if (atok-context-cand-active ac)
      (begin
        (im-deactivate-candidate-selector ac)
        (atok-context-set-cands! ac '())
        (atok-context-set-cand-labels! ac '())
        (atok-context-set-cand-notes! ac '())
        (atok-context-set-cand-active! ac #f))))

;; Must run *after* the preedit update so that the window is placed at
;; the new cursor.  Closing is done separately, before the preedit update
;; (see atok-update).
(define (atok-update-candidates ac resp)
  (let ((cand (atok-ref 'cand resp)))
    (if cand
        (let* ((items (or (atok-ref 'items cand) '()))
               (labels (or (atok-ref 'labels cand) '()))
               (notes (or (atok-ref 'notes cand) '()))
               (cur (or (atok-ref 'cur cand) 0))
               (nr (length items)))
          ;; ATOK only tells the page it shows; re-activate on page change,
          ;; and when what it tells of the candidates changed (its notes
          ;; on a candidate come a moment after; uim asks for the
          ;; annotations when the window is activated)
          (if (or (not (atok-context-cand-active ac))
                  (not (equal? items (atok-context-cands ac)))
                  (not (equal? labels (atok-context-cand-labels ac)))
                  (not (equal? notes (atok-context-cand-notes ac))))
              (begin
                (atok-context-set-cands! ac items)
                (atok-context-set-cand-labels! ac labels)
                (atok-context-set-cand-notes! ac notes)
                (im-activate-candidate-selector ac nr nr)
                (atok-context-set-cand-active! ac #t)))
          (if (and (>= cur 0) (< cur nr))
              (im-select-candidate ac cur))))))

(define (atok-update-status ac resp)
  (let ((st (atok-ref 'status resp))
        (head (atok-ref 'status-head resp)))
    (if (and (string? st)
             (not (string=? st (atok-context-status ac))))
        (begin
          (atok-context-set-status! ac st)
          (atok-context-set-status-head! ac (if (string? head) head ""))
          (if atok-show-status-in-toolbar?
              (context-update-widgets ac))))))

;; ATOK leaves (and enters) the conversion mode on its own as well: the
;; hot key, its own key bindings.  Follow what the helper reports,
;; so that the toolbar and the on/off handling stay true.
(define (atok-update-mode ac resp)
  (let ((m (assq 'mode resp)))
    (if (and m
             (boolean? (cdr m))
             (not (eq? (cdr m) (atok-context-on ac))))
        (begin
          (atok-context-set-on! ac (cdr m))
          (context-update-widgets ac)))))

(define (atok-update ac resp)
  (and resp
       (begin
         (atok-context-set-consumed! ac (atok-ref 'consumed resp))
         (atok-context-set-palette! ac (atok-ref 'palette resp))
         (atok-context-set-atokwin! ac (eq? (atok-ref 'atokwin resp) #t))
         ;; Close the candidate window before touching the preedit, as
         ;; anthy.scm does.  uim-gtk3 <= 1.8.8 re-lays out an active
         ;; candidate window whenever the client reports a new cursor
         ;; location; VTE does so synchronously on preedit-changed, and on
         ;; Wayland that relayout recreates the popup's subsurface, which
         ;; then survives the hide and lingers at the parent's origin.
         (if (not (atok-ref 'cand resp))
             (atok-deactivate-candidates ac))
         (atok-update-commit ac resp)
         (atok-update-preedit ac resp)
         (atok-update-candidates ac resp)
         (atok-update-status ac resp)
         (atok-update-mode ac resp)
         #t)))

;;; ------------------------------------------------------------------
;;; key translation: uim key -> IIIMF (Java VK) keycode/keychar/modifier

(define atok-special-key-alist
  '((return            . 10)
    (backspace         . 8)
    (delete            . 127)
    (escape            . 27)
    (tab               . 9)
    (left              . 37)
    (up                . 38)
    (right             . 39)
    (down              . 40)
    (prior             . 33)
    (next              . 34)
    (home              . 36)
    (end               . 35)
    (insert            . 155)
    (Kanji             . 25)
    (zenkaku-hankaku   . 25)
    (Muhenkan          . 29)
    (Henkan_Mode       . 28)
    (hiragana          . 242)
    (katakana          . 241)
    (hiragana-katakana . 242)
    (zenkaku           . 243)
    (hankaku           . 244)
    (eisu-toggle       . 240)
    (eisu-shift        . 240)
    (caps-lock         . 20)
    (F1 . 112) (F2 . 113) (F3 . 114) (F4 . 115) (F5 . 116) (F6 . 117)
    (F7 . 118) (F8 . 119) (F9 . 120) (F10 . 121) (F11 . 122) (F12 . 123)))

;; printable ASCII -> IIIMF keycode (others than letters and digits)
(define atok-symbol-keycode-alist
  '((32 . 32)                           ; space
    (44 . 44) (45 . 45) (46 . 46) (47 . 47) ; , - . /
    (59 . 59) (61 . 61)                 ; ; =
    (91 . 91) (92 . 92) (93 . 93)       ; [ \ ]
    (96 . 192) (39 . 222)               ; ` '
    (64 . 512) (58 . 513) (94 . 514) (36 . 515) ; @ : ^ $
    (33 . 517) (40 . 519) (35 . 520) (43 . 521) ; ! ( # +
    (41 . 522) (95 . 523)               ; ) _
    (38 . 150) (42 . 151) (34 . 152) (60 . 153) ; & * " <
    (62 . 160) (123 . 161) (125 . 162)  ; > { }
    (126 . 192) (124 . 92) (63 . 47)))  ; ~ | ?

(define (atok-modifier key-state)
  (+ (if (shift-key-mask key-state) 1 0)
     (if (control-key-mask key-state) 2 0)
     (if (meta-key-mask key-state) 4 0)
     (if (alt-key-mask key-state) 8 0)))

;; Returns (keycode keychar modifier) or #f
(define (atok-translate-key key key-state)
  (let ((mod (atok-modifier key-state)))
    (cond
     ((symbol? key)
      (let ((code (atok-ref key atok-special-key-alist)))
        (and code
             (list code (if (< code 32) code 0) mod))))
     ((and (integer? key) (>= key 97) (<= key 122))     ; a-z
      (list (- key 32) key mod))
     ((and (integer? key) (>= key 65) (<= key 90))      ; A-Z
      (list key key (if (= 0 (modulo mod 2)) (+ mod 1) mod)))
     ((and (integer? key) (>= key 48) (<= key 57))      ; 0-9
      (list key key mod))
     ;; % has no keycode of its own.  ATOK goes by the character for
     ;; symbols but by the keycode for the digit keys: send Shift+5.
     ((and (integer? key) (= key 37))
      (list 53 37 (if (= 0 (modulo mod 2)) (+ mod 1) mod)))
     ((and (integer? key) (atok-ref key atok-symbol-keycode-alist))
      => (lambda (code) (list code key mod)))
     (else #f))))

(define (atok-send-key ac key key-state)
  (let ((k (atok-translate-key key key-state)))
    (and k
         (atok-update ac (apply atok-request ac "key" k))
         (atok-context-consumed ac))))

;;; ------------------------------------------------------------------
;;; on/off

;; Turning ATOK off throws away the text being composed (so does its hot
;; key); commit it first, with Enter, as other input methods do.
(define (atok-commit-preedit ac)
  (if (atok-context-has-preedit ac)
      (atok-update ac (atok-request ac "key" 10 10 0))))

(define (atok-set-on! ac on?)
  (if (not on?)
      (atok-commit-preedit ac))
  (atok-update ac (atok-request ac (if on? "on" "off")))
  (atok-context-set-on! ac on?)
  (context-update-widgets ac))

;; Zenkaku_Hankaku is IIIMF's conversion hot key (VK_KANJI): ATOK is
;; turned off on it without being asked (by the IIIMF client library, or
;; by the direct helper's engine, which does the same).
(define (atok-conversion-hotkey? key key-state)
  (let ((k (atok-translate-key key key-state)))
    (and k (= (car k) 25))))

;;; ------------------------------------------------------------------
;;; ATOK's own windows

(define (atok-tool-available?)
  (file-readable? atok-tool-command))

;; A window of ATOK belongs to the context it was opened from, and so does
;; the text it commits (the character palette's character).  ATOK commits
;; it on the context of uim-atok-aux; the helper keeps it for the context
;; named with "auxowner", and uim-atok-aux then says that there is some by
;; giving atok-aux-commit-signal a new value through uim's helper server
;; ("prop_update_custom").  That message, unlike a property activation,
;; is acted on by every uim client whether or not it has the focus, which
;; the application has not at that moment: ATOK's window has.  The text
;; is asked for here, by the owner, where atok-tool-commit-at-once lets it;
;; if not, or if the message does not arrive, the owner still gets it with
;; its next key or when it regains the focus.
(define atok-aux-owner #f)              ; of this process
(define atok-aux-commit-signal 0)

(define (atok-string-has? s sub)
  (let ((n (string-length s))
        (m (string-length sub)))
    (let loop ((i 0))
      (cond ((> (+ i m) n) #f)
            ((string=? (substring s i (+ i m)) sub) #t)
            (else (loop (+ i 1)))))))

;; Is uim the GTK+ input module of this process?  uim does not tell its
;; input methods which bridge they run in; the module's file in the map of
;; this process does (GTK+ 2 and 3: .../immodules/im-uim.so).
(define atok-gtk-bridge 'unknown)
(define (atok-gtk-bridge?)
  (if (eq? atok-gtk-bridge 'unknown)
      (set! atok-gtk-bridge
            (let ((fd (file-open "/proc/self/maps"
                                 (file-open-flags-number '($O_RDONLY)) 0)))
              (and (integer? fd)
                   (>= fd 0)
                   (let ((port (open-file-port fd)))
                     (let loop ((line (file-read-line port)))
                       (cond ((not (string? line)) (file-close fd) #f)
                             ((atok-string-has? line "/immodules/im-uim.so")
                              (file-close fd)
                              #t)
                             (else (loop (file-read-line port))))))))))
  atok-gtk-bridge)

;; VERB for AC's input context, for requests a helper of 0.4.1 does not
;; know: its "unknown request" is not the user's concern.
(define (atok-request-quiet ac verb create?)
  (and (if create? (atok-helper-ensure) atok-helper-out)
       (or (atok-live-ic-id ac)
           (and create? (atok-create-ic ac (atok-context-on ac))))
       (let ((resp (atok-helper-send-raw (atok-request-line ac verb '()))))
         (and resp
              (not (atok-ref 'error resp))
              resp))))

;; The context with the focus in this process, and the one that had it
;; last (the application's window is not the active one while ATOK's is).
(define atok-focused-context #f)
(define atok-last-context #f)

;; With ATOK's palette up, what its windows commit is committed on the
;; context they were opened from (the helper keeps it), which is the
;; owner, or else the context that last had the focus.
(define (atok-aux-take)
  (if (or (eq? atok-tool-commit-at-once #t)
          (and (eq? atok-tool-commit-at-once 'gtk)
               (atok-gtk-bridge?)))
      (begin
        (if atok-aux-owner
            (atok-update atok-aux-owner (atok-request-quiet atok-aux-owner "poll" #f)))
        (if (and atok-last-context
                 (not (eq? atok-last-context atok-aux-owner)))
            (atok-update atok-last-context
                         (atok-request-quiet atok-last-context "poll" #f))))))

(if (symbol-bound? 'custom-add-hook)
    (custom-add-hook 'atok-aux-commit-signal 'custom-set-hooks atok-aux-take))

;;; ATOK's palette.  uim-atok-tool palette starts uim-atok-aux in palette
;;; mode, which hosts ATOK's X object for every context on the display: the
;;; helpers pass it what ATOK draws on their contexts (the palette shows the
;;; context that has the focus) and pass back what the palette does.  It
;;; reaches the applications as atok.scm does the character palette's text:
;;; with uim's helper server (see atok-aux-commit-signal above).
(define atok-palette-signal 0)          ; the palette host is up
(define atok-state-signal 0)            ; the palette changed a mode
(define atok-palette-started #f)        ; (time) of the last start from here

(define atok-palette-wanted 'unknown)
(define (atok-palette-wanted?)
  (if (eq? atok-palette-wanted 'unknown)
      (set! atok-palette-wanted
            (and atok-palette?
                 (atok-tool-available?)
                 (let ((d (getenv "DISPLAY")))
                   (and (string? d) (not (string=? d "")))))))
  atok-palette-wanted)

;; Starts the palette host unless AC's helper says it is up; at most every
;; 30 s from this process (one host per display: a second one leaves).
;; Not with a helper or engine of 0.4.2 or before (still running after an
;; update): it would not pass the palette on, and the host would come and
;; go for nothing.
(define (atok-palette-ensure ac)
  (if (and (atok-palette-wanted?)
           atok-helper-relays?
           (not (atok-context-palette ac))
           (or (not atok-palette-started)
               (let ((d (string->number (difftime (time) atok-palette-started))))
                 (or (not d) (> d 30)))))
      (begin
        (set! atok-palette-started (time))
        (let ((pid (process-with-daemon
                    atok-tool-command
                    (atok-tool-command-line "palette"))))
          (if (and (integer? pid) (> pid 0))
              (process-waitpid pid 0))))))

;; The host is up: the palette comes to our context when ATOK is told
;; again that it has the focus.
(define (atok-palette-refocus)
  (let ((ac atok-focused-context))
    (if (and ac (atok-live-ic-id ac))
        (atok-update ac (atok-request ac "focus")))))

;; The palette changed a mode (its ATOK button turns ATOK on and off):
;; follow it in uim, as when ATOK does so by itself.
(define (atok-state-refresh)
  (let ((ac (or atok-focused-context atok-last-context)))
    (if (and ac (atok-live-ic-id ac))
        (atok-update ac (atok-request-quiet ac "state" #f)))))

(if (symbol-bound? 'custom-add-hook)
    (begin
      (custom-add-hook 'atok-palette-signal 'custom-set-hooks atok-palette-refocus)
      (custom-add-hook 'atok-state-signal 'custom-set-hooks atok-state-refresh)))

;; ATOK's keys for its windows, IIIMF code and modifier (Ctrl)
(define atok-tool-key-alist
  '(("property" . 123) ("regword" . 118) ("charpalette" . 122)))

;; Opens ATOK's window WHAT for AC.  With the palette up and ATOK on, ATOK
;; is sent its key and opens the window through the palette host, as with
;; its own IIIMF clients.  Otherwise uim-atok-tool WHAT is started on its
;; own (it stays until the window is closed); the child that
;; process-with-daemon leaves behind is collected.
(define (atok-run-tool ac what)
  (set! atok-aux-owner ac)
  (cond
   ((and (atok-context-palette ac)
         (atok-context-on ac)
         (not (atok-context-has-preedit ac))
         (assoc what atok-tool-key-alist))
    => (lambda (key)
         ;; the window may be up already, opened from another context
         (atok-request-quiet ac "auxowner" #f)
         (atok-update ac (atok-request ac "key" (cdr key) 0 2))
         #t))
   ((atok-tool-available?)
    (atok-request-quiet ac "auxowner" #t)
    (let ((pid (process-with-daemon
                atok-tool-command
                (atok-tool-command-line what))))
      (if (and (integer? pid) (> pid 0))
          (process-waitpid pid 0))
      #t))
   (else #f)))

;; ATOK's key for one of its windows -> the name uim-atok-tool knows
(define (atok-tool-for-key key key-state)
  (let ((k (atok-translate-key key key-state)))
    (and k
         (= (caddr k) 2)                ; Ctrl alone
         (cond ((= (car k) 123) "property")      ; F12
               ((= (car k) 118) "regword")       ; F7
               ((= (car k) 122) "charpalette")   ; F11
               (else #f)))))

;;; ------------------------------------------------------------------
;;; actions and widgets

(register-action 'action_atok_direct
                 (lambda (ac) (list 'ja_direct "a" (N_ "Direct input") (N_ "Direct input mode")))
                 (lambda (ac) (not (atok-context-on ac)))
                 (lambda (ac) (atok-set-on! ac #f)))

(register-action 'action_atok_on
                 (lambda (ac)
                   (let ((st (atok-context-status ac))
                         (head (atok-context-status-head ac)))
                     (list 'ja_hiragana
                           (if (and atok-show-status-in-toolbar?
                                    (not (string=? head "")))
                               head
                               "あ")
                           (if (and (string? st) (> (string-length st) 0))
                               st
                               "ATOK")
                           (N_ "ATOK input mode"))))
                 (lambda (ac) (atok-context-on ac))
                 (lambda (ac) (atok-set-on! ac #t)))

(define atok-input-mode-actions '(action_atok_direct action_atok_on))

(register-widget 'widget_atok_input_mode
                 (activity-indicator-new atok-input-mode-actions)
                 (actions-new atok-input-mode-actions))

;; a menu in the toolbar for ATOK's own windows, where they are installed
(register-action 'action_atok_tool_menu
                 (lambda (ac) (list 'atok_tool "ATOK" (N_ "ATOK tools") (N_ "ATOK's own windows")))
                 (lambda (ac) #t)
                 (lambda (ac) #f))
(register-action 'action_atok_tool_property
                 (lambda (ac) (list 'atok_property "P" (N_ "ATOK properties") (N_ "ATOK properties (settings)")))
                 (lambda (ac) #f)
                 (lambda (ac) (atok-run-tool ac "property")))
(register-action 'action_atok_tool_regword
                 (lambda (ac) (list 'atok_regword "W" (N_ "Register a word") (N_ "ATOK word registration")))
                 (lambda (ac) #f)
                 (lambda (ac) (atok-run-tool ac "regword")))
(register-action 'action_atok_tool_charpalette
                 (lambda (ac) (list 'atok_charpalette "C" (N_ "Character palette") (N_ "ATOK character palette")))
                 (lambda (ac) #f)
                 (lambda (ac) (atok-run-tool ac "charpalette")))

(define atok-tool-actions '(action_atok_tool_menu action_atok_tool_property
                            action_atok_tool_regword action_atok_tool_charpalette))

(register-widget 'widget_atok_tool
                 (activity-indicator-new atok-tool-actions)
                 (actions-new atok-tool-actions))

(define atok-widgets
  (if (atok-tool-available?)
      '(widget_atok_input_mode widget_atok_tool)
      '(widget_atok_input_mode)))

;;; ------------------------------------------------------------------
;;; handlers

(define atok-init-handler
  (lambda (id im arg)
    (let ((ac (atok-context-new-internal id im)))
      (atok-context-set-widgets! ac atok-widgets)
      ac)))

(define atok-release-handler
  (lambda (ac)
    (if (atok-live-ic-id ac)
        (atok-helper-send
         (string-append "free " (number->string (atok-context-ic-id ac)))))
    (atok-context-set-ic-id! ac #f)
    (if (eq? ac atok-aux-owner)
        (set! atok-aux-owner #f))
    (if (eq? ac atok-focused-context)
        (set! atok-focused-context #f))
    (if (eq? ac atok-last-context)
        (set! atok-last-context #f))
    #f))

(define atok-press-key-handler
  (lambda (ac key key-state)
    (cond
     ((not (atok-context-on ac))
      (if (generic-on-key? key key-state)
          (atok-set-on! ac #t)
          (im-commit-raw ac)))
     ((and (generic-off-key? key key-state)
           (not (atok-context-has-preedit ac)))
      (atok-set-on! ac #f))
     ;; while composing, keys go to ATOK (Shift+Space converts, say), but
     ;; the hot key would lose the text: commit it and turn off instead
     ((and (atok-context-has-preedit ac)
           (atok-conversion-hotkey? key key-state))
      (atok-set-on! ac #f))
     ((and (not (atok-context-has-preedit ac))
           (or (super-key-mask key-state)
               (hyper-key-mask key-state)))
      (im-commit-raw ac))
     ;; ATOK's keys for its own windows: ATOK tells the IIIMF client to
     ;; open them, which is the palette host when it is up (then the key
     ;; goes to ATOK below); otherwise uim-atok-tool opens them
     ((and atok-tool-keys?
           (atok-tool-available?)
           (not (atok-context-has-preedit ac))
           (not (atok-context-palette ac))
           (atok-tool-for-key key key-state))
      => (lambda (what) (atok-run-tool ac what)))
     ((atok-send-key ac key key-state)
      #f)                               ; consumed by ATOK
     (else
      (im-commit-raw ac)))))

(define atok-release-key-handler
  (lambda (ac key key-state)
    (if (or (ichar-control? key)
            (not (atok-context-on ac)))
        (im-commit-raw ac))))

(define atok-reset-handler
  (lambda (ac)
    (if (atok-live-ic-id ac)
        (atok-update ac (atok-request ac "reset")))))

(define atok-focus-in-handler
  (lambda (ac)
    (set! atok-focused-context ac)
    (set! atok-last-context ac)
    ;; for the palette, ATOK is to know of the context at once
    (if (or (atok-live-ic-id ac)
            (atok-palette-wanted?))
        (begin
          (atok-update ac (atok-request ac "focus"))
          (atok-palette-ensure ac)))))

;; The bridge tells where the text cursor is (uim_set_cursor_location),
;; often.  It is kept, and goes with the next request; while ATOK shows its
;; own candidate window it goes at once, for the window to follow.  Nothing
;; that the helper answers is shown here: this handler must not change the
;; preedit.
;; (The uim of uim-atok 0.9.0's uim-patch/ gives no origin: the screen.)
(define (atok-cursor-location-handler ac . location)
  (let ((spot (if (symbol? (car location))
                  location
                  (cons 'screen location))))
    (if (not (equal? spot (atok-context-spot-reported ac)))
        (begin
          (atok-context-set-spot-reported! ac spot)
          (if (and (atok-context-atokwin ac)
                   (atok-live-ic-id ac)
                   (atok-native-wanted?))
              (let ((resp (atok-helper-send (atok-request-line ac "spot" '()))))
                (if resp
                    (atok-context-set-atokwin!
                     ac (eq? (atok-ref 'atokwin resp) #t)))))))))

(define atok-focus-out-handler
  (lambda (ac)
    (if (eq? ac atok-focused-context)
        (set! atok-focused-context #f))
    (if (atok-live-ic-id ac)
        (atok-update ac (atok-request ac "unfocus")))))

;; The label of a candidate is the one ATOK gives it, which is the key
;; that picks it.  It is not always the position: ATOK ends every page
;; with a line labelled "0", also on a page of two.  A helper that sends
;; no labels (before 0.3.6) gets the positions.
(define (atok-candidate-label ac idx)
  (let ((labels (atok-context-cand-labels ac)))
    (if (and (>= idx 0) (< idx (length labels)))
        (list-ref labels idx)
        (number->string (modulo (+ idx 1) 10)))))

;; The annotation is what ATOK tells of the candidate (0.4.5): its remark,
;; the homonym usage, the notes on it; empty if nothing.
(define atok-get-candidate-handler
  (lambda (ac idx accel-enum-hint)
    (let ((cands (atok-context-cands ac))
          (notes (atok-context-cand-notes ac)))
      (list (if (< idx (length cands)) (list-ref cands idx) "")
            (atok-candidate-label ac idx)
            (if (and (< idx (length notes)) (string? (list-ref notes idx)))
                (list-ref notes idx)
                "")))))

;; Clicking a candidate: ATOK selects with the key of the label, on the
;; page it shows
(define atok-set-candidate-index-handler
  (lambda (ac idx)
    (let ((label (atok-candidate-label ac idx)))
      (if (and (>= idx 0)
               (< idx (length (atok-context-cands ac)))
               (= (string-length label) 1))
          (let ((k (char->integer (string-ref label 0))))
            (if (and (> k 32) (< k 127))
                (atok-update ac (atok-request ac "key" k k 0))))))))

(register-im
 'atok
 "ja"
 "UTF-8"
 atok-im-name-label
 atok-im-short-desc
 #f
 atok-init-handler
 atok-release-handler
 context-mode-handler
 atok-press-key-handler
 atok-release-key-handler
 atok-reset-handler
 atok-get-candidate-handler
 atok-set-candidate-index-handler
 context-prop-activate-handler
 #f
 atok-focus-in-handler
 atok-focus-out-handler
 #f
 #f)

;; uim that tells input methods where the text cursor is
(if (symbol-bound? 'im-set-cursor-location-handler!)
    (let ((im (retrieve-im 'atok)))
      (if im
          (im-set-cursor-location-handler! im atok-cursor-location-handler))))
