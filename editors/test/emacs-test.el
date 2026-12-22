;;; emacs-test.el --- Shows what istle-mode does -*- lexical-binding: t; -*-

;;; Code:

(require 'istle-mode)

(defconst emacs-test-kinds
  '((font-lock-comment-face . "comment") (font-lock-comment-delimiter-face . "comment")
    (font-lock-string-face . "string") (font-lock-number-face . "number")
    (font-lock-builtin-face . "keyword") (font-lock-constant-face . "constant")
    (font-lock-keyword-face . "special") (font-lock-function-name-face . "definition")))

(defun emacs-test-kind (position)
  "The kind of the color at POSITION, or nil."
  (let ((face (get-text-property position 'face)))
    ;; Strings and escapes have more than one face on themes; the first one shows.
    (setq face (if (listp face) (car face) face))
    (if (and (eq face 'font-lock-constant-face) (nth 3 (syntax-ppss position)))
        "escape"
      (cdr (assq face emacs-test-kinds)))))

(defun emacs-test-colors ()
  "Show the colors of the file on the command line."
  (find-file (pop command-line-args-left))
  (unless (eq major-mode 'istle-mode) (error "The mode is %s" major-mode))
  (font-lock-ensure)
  (goto-char (point-min))
  (while (not (eobp))
    (let ((start (point)))
      (while (not (eolp))
        (let ((kind (emacs-test-kind (point))) (from (point)))
          (while (and (not (eolp)) (equal kind (emacs-test-kind (point)))) (forward-char))
          (when kind
            (princ (format "%d %s %s\n" (line-number-at-pos start) kind
                           (buffer-substring-no-properties from (point)))))))
      (forward-line))))

(defun emacs-test-indentation ()
  "Show each line of the files on the command line that the mode indents in another way.
At last, show how many lines it looked at."
  (let ((count 0))
    (while command-line-args-left
      (let ((file (pop command-line-args-left)))
        (with-temp-buffer
          (insert-file-contents file)
          (istle-mode)
          (while (not (eobp))
            (let ((before (current-indentation)))
              (unless (looking-at-p "[ \t]*$")
                (setq count (1+ count))
                (istle-mode-indent-line)
                (unless (= before (current-indentation))
                  (princ (format "%s:%d: %d columns, not %d\n" file (line-number-at-pos)
                                 (current-indentation) before)))
                (beginning-of-line)
                (indent-line-to before)))
            (forward-line)))))
    (princ (format "%d lines\n" count))))

;;; emacs-test.el ends here
