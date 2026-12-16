;;; export-profile.el --- Export fixed word-motion semantics -*- lexical-binding: t; -*-
;; SPDX-License-Identifier: GPL-3.0-or-later
;; Research only: Emacs-derived tables, not linked into the IME.
(require 'json)
(require 'seq)

(defun wnn-motion-export-profile (destination)
  "Export a text-mode profile; no user buffers or text are read.
Run in the designated configured Emacs. Only Unicode scalar values are included."
  (with-temp-buffer
    (text-mode)
    (let ((interned (make-hash-table :test 'equal))
          (next-id 0)
          (relevant (delete-dups
                     (delq nil (apply #'append
                                      (mapcar (lambda (p) (list (car p) (cdr p)))
                                              (append word-combining-categories
                                                      word-separating-categories))))))
          entries ranges previous start)
      (dotimes (cp #x110000)
        (unless (<= #xd800 cp #xdfff)
          (let* ((set (char-category-set cp))
                 (hook (aref find-word-boundary-function-table cp))
                 ;; Retain only distinctions used by the chosen plain-text rules.
                 (syntax (char-syntax cp))
                 (entry (list (if (or (= syntax ?w)
                                     (and words-include-escapes (memq syntax '(?\\ ?/))))
                                 (char-to-string syntax) ".")
                              (symbol-name (aref char-script-table cp))
                              (and set (apply #'string
                                              (sort (seq-filter
                                                     (lambda (category) (aref set category))
                                                     relevant) #'<)))
                              (and (fboundp hook) (format "%S" hook))))
                 (id (gethash entry interned)))
            (unless id
              (setq id next-id next-id (1+ next-id))
              (puthash entry id interned)
              (push (vconcat entry) entries))
            (unless (and (equal previous id) (/= cp #xe000))
              (when start
                (push (vector start (if (= cp #xe000) #xd7ff (1- cp)) previous) ranges))
              (setq start cp previous id)))))
      (push (vector start #x10ffff previous) ranges)
      (let ((coding-system-for-write 'utf-8-unix)
            (encoded
           (json-encode
            `((version . 1) (license . "GPL-3.0-or-later")
              (emacs_version . ,emacs-version) (mode . "text-mode")
              (synthetic_only . t)
              (words_include_escapes . ,(if words-include-escapes t :json-false))
              (combining . ,(vconcat (mapcar (lambda (p) (vector (and (car p) (char-to-string (car p)))
                                                                                (and (cdr p) (char-to-string (cdr p)))))
                                           word-combining-categories)))
              (separating . ,(vconcat (mapcar (lambda (p) (vector (and (car p) (char-to-string (car p)))
                                                                                 (and (cdr p) (char-to-string (cdr p)))))
                                            word-separating-categories)))
              (property_order . ["syntax" "script" "categories" "boundary_function"])
              (properties . ,(vconcat (nreverse entries)))
              (ranges . ,(vconcat (nreverse ranges)))))))
        (with-temp-file destination
          (insert encoded "\n")))))
  destination)
