;;; oracle.el --- Real Emacs oracle for synthetic corpus -*- lexical-binding: t; -*-
;; SPDX-License-Identifier: GPL-3.0-or-later
(require 'json)
(defun wnn-motion-oracle (source destination)
  "Read supplied synthetic JSON examples and record text-mode movement only."
  (let* ((json-array-type 'list)
         (examples (with-temp-buffer
                     (insert-file-contents source)
                     (json-read)))
         rows)
    (with-temp-buffer
      (text-mode)
      (dolist (text examples)
        (erase-buffer)
        (insert text)
        (let (forward backward)
          (dotimes (offset (1+ (length text)))
            (goto-char (1+ offset))
            (forward-word 1)
            (push (1- (point)) forward)
            (goto-char (1+ offset))
            (backward-word 1)
            (push (1- (point)) backward))
          (push (vector (vconcat (nreverse forward))
                        (vconcat (nreverse backward))) rows))))
    (let ((coding-system-for-write 'utf-8-unix)
          (encoded (json-encode `((synthetic_only . t) (emacs_version . ,emacs-version)
                                  (mode . "text-mode") (rows . ,(vconcat (nreverse rows)))))))
      (with-temp-file destination (insert encoded "\n")))))
