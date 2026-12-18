;;; wnn-ime-register.el --- Explicit IME registration adapter -*- lexical-binding: t; -*-
;; SPDX-License-Identifier: LGPL-2.1-or-later
;; Loading installs no hooks/timers and changes no synchronization settings.
(require 'cl-lib)
(require 'json)
(require 'subr-x)

(defun wnn-ime-register--get (key object)
  (alist-get key object nil nil #'equal))

(defun wnn-ime-register--validate (request)
  (let ((keys '("schema_version" "surface_format" "request_id" "operation" "host" "dictionary"
                "dictionary_path" "jserver" "reading" "surface" "part_of_speech")))
    (unless (and (listp request) (= (length request) (length keys))
                 (equal (sort (mapcar #'car request) #'string<) (sort (copy-sequence keys) #'string<))
                 (eql 2 (wnn-ime-register--get "schema_version" request))
                 (equal "tue1-storage" (wnn-ime-register--get "surface_format" request))
                 (equal "add" (wnn-ime-register--get "operation" request))
                 (equal "ud" (wnn-ime-register--get "dictionary" request))
                 (wnn-sync--uuid-p (wnn-ime-register--get "request_id" request))
                 (equal (downcase (wnn-ime-register--get "host" request)) (downcase (system-name)))
                 (equal (wnn-ime-register--get "dictionary_path" request) wnn-sync-ud-dictionary)
                 (string-match-p "\\`127\\.0\\.0\\.1:[0-9]+\\'" (wnn-ime-register--get "jserver" request)))
      (error "Registration request identity mismatch"))
    (dolist (key '("reading" "surface" "part_of_speech"))
      (let ((value (wnn-ime-register--get key request)))
        (unless (and (stringp value) (<= 1 (length value) 128)
                     (not (string-match-p "[[:cntrl:]]" value)))
          (error "Invalid registration text"))
        (wnn-sync--tamago-check-text value key)))
    (when (or (string-match-p "[[:space:]　]" (wnn-ime-register--get "reading" request))
              (string-match-p "\\`[[:space:]　]*\\'" (wnn-ime-register--get "surface" request))
              (string-suffix-p "/" (wnn-ime-register--get "part_of_speech" request)))
      (error "Invalid registration word or category"))))

(defun wnn-ime-register--target (request env)
  (let* ((target (wnn-sync--tamago-target env))
         (host (wnn-ime-register--get "server_host" target))
         (service (wnn-ime-register--get "server_service" target))
         (offset (string-to-number (substring (wnn-ime-register--get "jserver" request) 10))))
    (unless (and (<= offset 43262)
                 (member host '("localhost" "127.0.0.1" "::1"))
                 (equal service (number-to-string (+ 22273 offset)))
                 (equal (wnn-ime-register--get "dictionary_path" target)
                        (wnn-ime-register--get "dictionary_path" request)))
      (error "Emacs and IME jserver targets differ"))
    target))

(defun wnn-ime-register--local (request)
  "Register the already encoded storage surface under the vocabulary lock.
The Windows worker encodes original Unicode once.  Do not call the
Unicode-aware wnn-sync-toroku-string entry here or encode again."
  (let* ((context (wnn-sync--receive-context)) (env (car context)) (info (cadr context))
         (target (wnn-ime-register--target request env))
         (id (wnn-ime-register--get "request_id" request))
         (reading (wnn-ime-register--get "reading" request))
         (surface (wnn-ime-register--get "surface" request))
         (pos (wnn-ime-register--get "part_of_speech" request))
         (path (expand-file-name (concat id ".json") (wnn-sync--directory)))
         (dictionary-id (aref info 0))
         (hinshi (wnnrpc-hinshi-number (aref env 0) pos))
         record origin added matches)
    (unless (and (integerp hinshi) (>= hinshi 0)) (error "Unknown part of speech"))
    (if (or (file-exists-p path) (file-symlink-p path))
        (progn
          (setq record (wnn-sync--read-record path))
          (let ((change (wnn-ime-register--get "change" record))
                (word (wnn-ime-register--get "word" (wnn-ime-register--get "change" record))))
            (unless (and (equal (wnn-ime-register--get "local_target" record) target)
                         (equal (wnn-ime-register--get "source" change) (or wnn-sync-source (system-name)))
                         (equal (wnn-ime-register--get "operation" change) "add")
                         (equal word `(("dictionary" . "ud") ("reading" . ,reading)
                                       ("surface" . ,surface) ("part_of_speech" . ,pos))))
              (error "Request ID already belongs to another operation")))
          ;; Unconfirmed RPCs must be recovered explicitly, never auto-added again.
          (wnn-sync--assert-current-local-operation record)
          (list record nil))
      (setq matches (wnn-sync--tamago-matches env dictionary-id reading surface hinshi))
      ;; A caller-supplied UUID keeps the request and outbox identity identical.
      ;; The existing writer validates schema and performs durable atomic creation.
      (setq record
            `(("outbox_version" . 2)
              ("change" . (("schema_version" . 2) ("operation_id" . ,id)
                           ("source" . ,(or wnn-sync-source (system-name)))
                           ("operation" . "add") ("occurred_at" . ,(wnn-sync--timestamp))
                           ("word" . (("dictionary" . "ud") ("reading" . ,reading)
                                      ("surface" . ,surface) ("part_of_speech" . ,pos)))))
              ("local_state" . "unconfirmed") ("delivery_state" . "pending")
              ("local_target" . ,target)))
      (wnn-sync--write-new record)
      (when wnn-sync--origin-begin-function
        (unless (functionp wnn-sync--origin-confirm-function) (error "Incomplete origin callbacks"))
        (setq origin (funcall wnn-sync--origin-begin-function
                             (wnn-ime-register--get "change" record) env matches)))
      (unless matches
        (unless (eql 0 (wnnrpc-add-word env dictionary-id reading surface "" hinshi 0))
          (error "Registration not confirmed"))
        (setq added t))
      (setq matches (wnn-sync--tamago-matches env dictionary-id reading surface hinshi))
      (unless matches (error "Registered word not found"))
      (wnn-sync--tamago-save env info)
      (when origin (funcall wnn-sync--origin-confirm-function origin env matches added t))
      (setq record (wnn-sync--mark-local-saved record))
      (list record t))))

(defun wnn-ime-register-submit (request)
  "Process one explicit request. Never prompt, retry an add, or expose raw errors."
  (let ((phase "rejected") (id (wnn-ime-register--get "request_id" request)))
    (condition-case nil
        (progn
          (unless (and (featurep 'wnn-sync) (featurep 'wnn-sync-vocabulary-lock))
            (error "Existing WnnSync runtime required"))
          (dolist (function '(wnn-sync--uuid-p wnn-sync--tamago-check-text
                               wnn-sync--receive-context wnn-sync--tamago-target
                               wnn-sync--directory wnn-sync--read-record wnn-sync--write-new
                               wnn-sync--timestamp wnn-sync--assert-current-local-operation
                               wnn-sync--tamago-matches wnn-sync--tamago-save wnn-sync--mark-local-saved
                               wnn-sync-vocabulary-lock--unit wnn-sync-send-operation
                               wnnrpc-hinshi-number wnnrpc-add-word))
            (unless (fboundp function) (error "Unsupported WnnSync adapter API")))
          (dolist (variable '(wnn-sync--origin-begin-function wnn-sync--origin-confirm-function
                              wnn-sync-ud-dictionary wnn-sync-source wnn-sync-send-after-registration))
            (unless (boundp variable) (error "Incomplete WnnSync runtime")))
          (wnn-ime-register--validate request)
          (when (or wnn-sync--local-operation wnn-sync--rpc-busy wnn-sync--running)
            (error "Existing foreground operation in progress"))
          (let* ((local (wnn-sync--with-local-operation
                         (wnn-sync-vocabulary-lock--unit #'wnn-ime-register--local request)))
                 (record (car local)) (fresh (cadr local)))
            (if (not (equal (wnn-ime-register--get "local_state" record) "saved"))
                (setq phase "unconfirmed")
              (setq phase "saved-pending")
              ;; Release the target lock before HTTP. PROMPT=nil uses the existing
              ;; session credential and cannot open a password prompt in Emacs.
              (when (and fresh wnn-sync-send-after-registration)
                (condition-case nil (wnn-sync-send-operation id nil) ((error quit) nil)))
              (setq record (wnn-sync--read-record
                            (expand-file-name (concat id ".json") (wnn-sync--directory))))
              (when (equal (wnn-ime-register--get "delivery_state" record) "applied")
                (setq phase "saved-and-sent")))))
      ((error quit)
       ;; If the durable intent exists, preserve the uncertainty for recovery.
       (when (and (featurep 'wnn-sync) (wnn-sync--uuid-p id))
         (condition-case nil
             (when (file-exists-p (expand-file-name (concat id ".json") (wnn-sync--directory)))
               (setq phase "unconfirmed"))
           (error nil)))))
    `(("version" . 1) ("request_id" . ,id) ("phase" . ,phase))))

(defun wnn-ime-register-run (path)
  "Read a bounded request file and return only a redacted JSON receipt."
  (let ((attributes (file-attributes path)))
    (unless (and (not (file-remote-p path)) (not (file-symlink-p path)) attributes
                 (null (file-attribute-type attributes)) (<= 1 (file-attribute-size attributes) 8192))
      (error "Invalid registration request file")))
  (let ((json-object-type 'alist) (json-key-type 'string) (json-array-type 'list))
    (json-encode (wnn-ime-register-submit (json-read-file path)))))
(provide 'wnn-ime-register)
