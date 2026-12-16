#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare the compiled UTF-16 engine with saved synthetic real-Emacs results."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess


def create(folder):
    examples = json.loads((folder / 'corpus.json').read_text())
    oracle = json.loads((folder / 'oracle.json').read_text())
    if not oracle['synthetic_only'] or len(examples) != len(oracle['rows']):
        raise ValueError('Synthetic oracle mismatch')
    requests = bytearray()
    expected = bytearray()
    for text, rows in zip(examples, oracle['rows']):
        encoded = text.encode('utf-16-le')
        units = [len(text[:i].encode('utf-16-le')) // 2 for i in range(len(text) + 1)]
        for direction, targets in enumerate(rows, 1):
            for origin, target in enumerate(targets):
                requests.extend(struct.pack('<III', len(encoded) // 2, units[origin], direction))
                requests.extend(encoded)
                expected.extend(struct.pack('<I', units[target]))
    # Additional invalid-origin and unpaired-surrogate frames must be refused.
    for text, origin, direction in [('𠮷野', 1, 1), ('abc', 4, 1), ('abc', 0, 3), ('\ud800', 0, 1), ('\udc00', 0, 2)]:
        encoded = text.encode('utf-16-le', errors='surrogatepass')
        requests.extend(struct.pack('<III', len(encoded) // 2, origin, direction) + encoded)
        expected.extend(struct.pack('<I', 0xffffffff))
    (folder / 'native-requests.bin').write_bytes(requests)
    (folder / 'native-expected.bin').write_bytes(expected)
    print(json.dumps({'frames': len(expected) // 4, 'synthetic_only': True}))


def compare(folder, executable):
    requests = (folder / 'native-requests.bin').read_bytes()
    expected = (folder / 'native-expected.bin').read_bytes()
    completed = subprocess.run([str(executable)], input=requests, capture_output=True, timeout=30)
    if completed.returncode != 0 or completed.stdout != expected:
        raise SystemExit('NATIVE_ORACLE_FAILED (result/length/exit mismatch)')
    result = {'synthetic_only': True, 'frames': len(expected) // 4, 'mismatches': 0,
              'expected_sha256': hashlib.sha256(expected).hexdigest(),
              'executable_sha256': hashlib.sha256(executable.read_bytes()).hexdigest()}
    (folder / 'native-comparison.json').write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result))


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('operation', choices=('prepare', 'compare'))
    parser.add_argument('folder', type=Path)
    parser.add_argument('--executable', type=Path)
    args = parser.parse_args()
    if args.operation == 'prepare':
        create(args.folder)
    elif args.executable:
        compare(args.folder, args.executable)
    else:
        parser.error('--executable required for comparison')
