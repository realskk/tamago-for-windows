#!/usr/bin/env python3
"""保存済み要求とoutboxを読む。登録・保存・送信は呼ばない。"""
import json
from pathlib import Path
import subprocess
import sys

root = Path(sys.argv[1])
server = Path(sys.argv[2])
report = {'read_only': True, 'requests': [], 'server_file_exists': server.is_file()}
ids = []
latest_job = None
if root.is_dir():
    jobs = sorted(root.iterdir(), key=lambda p: p.stat().st_mtime, reverse=True)[:3]
    for job in jobs:
        if not job.is_dir():
            continue
        item = {'id': job.name, 'receipt_exists': (job / 'receipt.json').is_file()}
        try:
            request = json.loads((job / 'request.json').read_text(encoding='utf-8'))
            ids.append(request['request_id'])
            item['id'] = request['request_id']
            item['runner_exists'] = (job / 'run-registration.py').is_file()
            item['adapter_exists'] = (job / 'wnn-ime-register.el').is_file()
            if item['runner_exists']:
                import hashlib
                import runpy
                runner_bytes = (job / 'run-registration.py').read_bytes()
                item['runner_sha256'] = hashlib.sha256(runner_bytes).hexdigest()
                if item['runner_sha256'] != 'f017cf89790852123cfef16c2dbc5cc7f47283860ffe00c652f36d8103dd1b41':
                    raise ValueError('Runner identity mismatch')
                # __main__ではロードしない。登録要求を送らず、JSON検証だけを行う。
                runner = runpy.run_path(str(job / 'run-registration.py'), run_name='wnn_diagnostic_import')
                runner['read_request'](job / 'request.json')
                item['request_valid'] = True
                if latest_job is None:
                    latest_job = job
            if item['receipt_exists']:
                receipt = json.loads((job / 'receipt.json').read_text(encoding='utf-8'))
                item['phase'] = receipt.get('phase')
        except Exception as error:
            item['read_error'] = type(error).__name__
        report['requests'].append(item)
# 語・認証情報を返さず、該当IDの状態だけを読む。
expression = r'''(progn (require 'json) (condition-case problem
(let ((records nil) (json-object-type 'alist) (json-key-type 'string))
 (dolist (id 'IDS)
  (let* ((path (and (boundp 'wnn-sync-outbox-directory)
                    (expand-file-name (concat id ".json") wnn-sync-outbox-directory)))
         (record (and path (file-exists-p path) (json-read-file path))))
   (push `(("id" . ,id) ("exists" . ,(if record t :json-false))
           ("local_state" . ,(cdr (assoc "local_state" record)))
           ("delivery_state" . ,(cdr (assoc "delivery_state" record)))) records)))
 (json-encode `(("connected" . t)
  ("wnn_sync" . ,(if (featurep 'wnn-sync) t :json-false))
  ("vocabulary_lock" . ,(if (featurep 'wnn-sync-vocabulary-lock) t :json-false))
  ("records" . ,(vconcat (nreverse records))))))
(error (json-encode `(("error_symbol" . ,(symbol-name (car problem))))))))'''
# IDs originate from immutable local request files; validate before Lisp interpolation.
import re
safe_ids = []
for value in ids:
    if isinstance(value, str) and re.fullmatch(r'[0-9a-f-]{36}', value):
        safe_ids.append(json.dumps(value))
expression = expression.replace('IDS', '(' + ' '.join(safe_ids) + ')')
try:
    result = subprocess.run([str(Path.home() / 'emacs30/bin/emacsclient'), '-a', 'false',
                             '--server-file', str(server), '--eval', expression],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                            encoding='utf-8', timeout=12)
    report['client_exit'] = result.returncode
    if result.returncode == 0:
        try:
            report['emacs'] = json.loads(json.loads(result.stdout.strip()))
        except (TypeError, ValueError):
            report['reply_format'] = 'not-double-json'
            report['reply_length'] = len(result.stdout)
    else:
        # 生のエラーは認証情報や語を含む可能性があるため出さない。
        report['client_error'] = 'not-connected-or-evaluation-failed'
        for phrase in ['Connection refused', 'Permission denied', 'No such file', 'Authentication failed']:
            if phrase.lower() in result.stderr.lower():
                report['client_error'] = phrase
                break
except Exception as error:
    report['client_error'] = type(error).__name__
# 実際のJSON入口を通すが、submitは一時的な無変更応答へ必ず置き換える。
if latest_job is not None:
    adapter = latest_job / 'wnn-ime-register.el'
    import hashlib
    if hashlib.sha256(adapter.read_bytes()).hexdigest() == '368d32f8740091ff09295786af1b7bc25bb06f067b02c9b20661057552ed411e':
        expression = '(progn (require \'cl-lib) (require \'json) (condition-case problem (progn (load ' + json.dumps(str(adapter)) + ' nil t) (cl-letf (((symbol-function \'wnn-ime-register-submit) (lambda (request) `(("version" . 1) ("request_id" . ,(cdr (assoc "request_id" request))) ("phase" . "diagnostic-only"))))) (wnn-ime-register-run ' + json.dumps(str(latest_job / 'request.json')) + '))) (error (json-encode `(("error_symbol" . ,(symbol-name (car problem))))))))'
        try:
            result = subprocess.run([str(Path.home() / 'emacs30/bin/emacsclient'), '-a', 'false', '--server-file', str(server), '--eval', expression], stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding='utf-8', timeout=12)
            report['entry_client_exit'] = result.returncode
            if result.returncode == 0:
                try:
                    value = json.loads(json.loads(result.stdout.strip()))
                    report['entry_probe'] = value
                except (TypeError, ValueError):
                    report['entry_probe'] = 'reply-format-error'
            else:
                report['entry_probe'] = 'client-error'
        except Exception as error:
            report['entry_probe'] = type(error).__name__
    else:
        report['entry_probe'] = 'adapter-identity-mismatch'
encoded = json.dumps(report, ensure_ascii=True, indent=2)
if len(sys.argv) == 4:
    # 呼出側が作った一時診断フォルダにだけ、登録語を含まない報告を書く。
    with Path(sys.argv[3]).open('x', encoding='utf-8') as stream:
        stream.write(encoded + '\n')
print(encoded)
