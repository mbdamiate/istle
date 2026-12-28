;;; istle-mode.el --- Major mode for Istle -*- lexical-binding: t; -*-

;; Version: 0.1.0
;; Package-Requires: ((emacs "29.1"))
;; Keywords: languages, lisp

;;; Commentary:

;; Colors, indentation and matching of parentheses for Istle, a small Lisp.  The document "Istle
;; Language Server" says how to install it and how to start the language server with Eglot.

;;; Code:

(defgroup istle nil
  "Editing code in Istle."
  :group 'languages)

(defvar istle-mode-syntax-table
  (let ((table (make-syntax-table)))
    (dolist (character (string-to-list "+-*/=<>!?_%&"))
      (modify-syntax-entry character "_" table))
    (dolist (character (string-to-list "#$',.:@^`{|}~"))
      (modify-syntax-entry character "." table))
    (modify-syntax-entry ?\( "()" table)
    (modify-syntax-entry ?\) ")(" table)
    (modify-syntax-entry ?\[ "(]" table)
    (modify-syntax-entry ?\] ")[" table)
    (modify-syntax-entry ?\" "\"" table)
    (modify-syntax-entry ?\\ "\\" table)
    (modify-syntax-entry ?\; "<" table)
    (modify-syntax-entry ?\n ">" table)
    table)
  "Syntax table of `istle-mode'.")

;; The special forms, then the macros of the prelude.  tests/editors_test.c checks these names.
(defconst istle-mode--special
  '("define" "function" "let" "loop" "match" "again" "if" "do" "quote" "try" "macro" "template"
    "unquote" "unquote-splicing" "use" "package" "export" "documentation" "source-path"
    "and" "or" "when" "unless" "assert")
  "Names with a color of their own at the start of a list.")

(defun istle-mode--match-escape (limit)
  "Find the next escape inside a string, up to LIMIT."
  (let (found)
    (while (and (not found) (re-search-forward "\\\\[ntr\"\\\\]" limit t))
      (setq found (save-match-data (save-excursion (nth 3 (syntax-ppss (match-beginning 0)))))))
    found))

(defconst istle-mode--font-lock-keywords
  `((istle-mode--match-escape 0 'font-lock-constant-face t)
    ("([ \t]*define[ \t]+\\(\\(?:\\sw\\|\\s_\\)+\\)" 1 'font-lock-function-name-face)
    (,(concat "([ \t]*" (regexp-opt istle-mode--special t) "\\_>") 1 'font-lock-keyword-face)
    (":\\(?:\\sw\\|\\s_\\)+" 0 'font-lock-builtin-face)
    ("\\_<\\(?:nil\\|true\\|false\\)\\_>" 0 'font-lock-constant-face)
    ("\\_<-?[0-9]+\\(?:\\.[0-9]+\\)?\\(?:e-?[0-9]+\\)?\\_>" 0 'font-lock-number-face))
  "Colors of `istle-mode'.")

;; The names after which istle format indents a body, as cli/layout.c lists them.
(defconst istle-mode--body
  '(define function macro let loop if match when unless use export test test-fault
    property)
  "Names of the forms whose lines go two columns inside the list.")

(defun istle-mode--binds-p (start)
  "Whether the list at START holds parameters, or the names of a `let' or the like."
  (save-excursion
    (goto-char start)
    (skip-chars-backward " \t\n")
    ;; Those of a `property' come after its text.
    (let ((after-text (eq (char-before) ?\")))
      (when after-text
        (backward-sexp)
        (skip-chars-backward " \t\n"))
      (let ((end (point)))
        (skip-syntax-backward "w_")
        (and (eq (char-before) ?\()
             (member (buffer-substring-no-properties (point) end)
                     (if after-text '("property") '("function" "macro" "let" "loop"))))))))

(defun istle-mode--column ()
  "The column where istle format puts the line at point, or nil inside a string."
  (let* ((state (save-excursion (syntax-ppss (line-beginning-position))))
         (start (nth 1 state)))
    (cond
     ((nth 3 state) nil)
     ((not start) 0)
     (t
      (save-excursion
        (goto-char start)
        (let ((inside (1+ (current-column))))
          (if (or (eq (char-after) ?\[)
                  (istle-mode--binds-p start)
                  (looking-at "([ \t]*\\(?:[]:\"[;)\n]\\|-?[0-9]\\)"))
              inside
            (forward-char)
            (let* ((from (point))
                   (name (progn (forward-sexp)
                                (buffer-substring-no-properties from (point)))))
              (skip-chars-forward " \t")
              (if (or (memq (intern-soft name) istle-mode--body)
                      (string-prefix-p "with-" name)
                      (looking-at "[;\n]"))
                  (1+ inside)
                (current-column))))))))))

(defun istle-mode-indent-line ()
  "Indent the line as istle format does."
  (interactive)
  (let ((column (istle-mode--column)))
    (if (not column)
        'noindent
      (if (<= (current-column) (current-indentation))
          (indent-line-to column)
        (save-excursion (indent-line-to column))))))

;;;###autoload
(define-derived-mode istle-mode prog-mode "Istle"
  "Major mode for code in Istle."
  (setq-local comment-start "; ")
  (setq-local comment-start-skip ";+[ \t]*")
  (setq-local comment-end "")
  (setq-local indent-tabs-mode nil)
  (setq-local indent-line-function #'istle-mode-indent-line)
  (setq-local font-lock-defaults '(istle-mode--font-lock-keywords)))

;;;###autoload
(add-to-list 'auto-mode-alist '("\\.ist\\'" . istle-mode))

(provide 'istle-mode)

;;; istle-mode.el ends here
