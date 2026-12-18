#!/usr/bin/env python3
"""明示登録のJSONを既存Emacsへ一度渡す。HTTP・辞書操作を重複実装しない。"""
import json
import os
from pathlib import Path
import re
import subprocess
import sys

sys.dont_write_bytecode = True
PHASES = {'saved-and-sent': 0, 'saved-pending': 10, 'unconfirmed': 11, 'rejected': 12}
UUID = re.compile(r'[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}')
KEYS = {'schema_version', 'request_id', 'operation', 'host', 'dictionary',
        'dictionary_path', 'jserver', 'reading', 'surface', 'part_of_speech', 'surface_format'}


def unique(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError('Duplicate key')
        result[key] = value
    return result


def read_request(path):
    if path.is_symlink() or not path.is_file() or not 0 < path.stat().st_size <= 8192:
        raise ValueError('Invalid request file')
    value = json.loads(path.read_text(encoding='utf-8'), object_pairs_hook=unique)
    if not isinstance(value, dict) or set(value) != KEYS or type(value['schema_version']) is not int or value['schema_version'] != 2:
        raise ValueError('Invalid schema')
    if not isinstance(value['request_id'], str) or not UUID.fullmatch(value['request_id']):
        raise ValueError('Invalid request identity')
    if value['operation'] != 'add' or value['dictionary'] != 'ud':
        raise ValueError('Unsupported operation')
    for key in KEYS - {'schema_version'}:
        item = value[key]
        if not isinstance(item, str) or not item or len(item) > 4096 or any(ord(c) < 32 or ord(c) == 127 for c in item):
            raise ValueError('Invalid field')
    if not re.fullmatch(r'127\.0\.0\.1:[0-9]+', value['jserver']) or not value['dictionary_path'].startswith('/'):
        raise ValueError('Unsupported target')
    if value['surface_format'] != 'tue1-storage':
        raise ValueError('Expected encoded storage surface')
    if not all(0 < len(value[key]) <= 128 for key in ('reading', 'surface', 'part_of_speech')):
        raise ValueError('Invalid word')
    return value


def run(request_path, server_file):
    request = read_request(request_path)
    if os.environ.get('WSL_DISTRO_NAME') != 'Ubuntu-24.04':
        raise ValueError('Expected Ubuntu-24.04')
    client = Path.home() / 'emacs30/bin/emacsclient'
    if not client.is_file() or not server_file.is_file():
        raise ValueError('Existing Emacs server unavailable')
    entry = Path(__file__).with_name('wnn-ime-register.el')
    expression = '(progn (load ' + json.dumps(str(entry), ensure_ascii=False) + ' nil t) (wnn-ime-register-run ' + json.dumps(str(request_path), ensure_ascii=False) + '))'
    try:
        result = subprocess.run([str(client), '-a', 'false', '--server-file', str(server_file), '--eval', expression],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding='utf-8', timeout=40)
    except subprocess.TimeoutExpired:
        return {'version': 1, 'request_id': request['request_id'], 'phase': 'unconfirmed'}
    if result.returncode:
        # emacsclient errors can contain private paths; never forward raw errors.
        return {'version': 1, 'request_id': request['request_id'], 'phase': 'unconfirmed'}
    try:
        receipt = json.loads(json.loads(result.stdout.strip()))
    except (TypeError, ValueError):
        return {'version': 1, 'request_id': request['request_id'], 'phase': 'unconfirmed'}
    if (not isinstance(receipt, dict) or set(receipt) != {'version', 'request_id', 'phase'}
            or type(receipt['version']) is not int or receipt['version'] != 1 or receipt['request_id'] != request['request_id']
            or not isinstance(receipt['phase'], str) or receipt['phase'] not in PHASES):
        return {'version': 1, 'request_id': request['request_id'], 'phase': 'unconfirmed'}
    return receipt


def main():
    try:
        if len(sys.argv) != 3:
            raise ValueError('Request and server file required')
        receipt = run(Path(sys.argv[1]), Path(sys.argv[2]))
        # Keep a receipt beside the immutable request for later inspection.
        destination = Path(sys.argv[1]).with_name('receipt.json')
        try:
            with destination.open('x', encoding='utf-8') as stream:
                json.dump(receipt, stream, ensure_ascii=True)
        except OSError:
            pass  # 受信済みの結果を、補助記録の失敗で結果不明へ変更しない。
        print(json.dumps(receipt, ensure_ascii=True))
        return PHASES[receipt['phase']]
    except Exception:
        print('{"version":1,"phase":"unavailable"}')
        return 13


if __name__ == '__main__':
    sys.exit(main())
