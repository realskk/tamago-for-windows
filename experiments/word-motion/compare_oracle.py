#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate deterministic synthetic corpus, or compare with a real Emacs oracle.

prepare and compare are separate so the configured Emacs can evaluate the oracle.
Does not spawn Windows processes, install keys, or read existing user buffers.
"""
import argparse
import hashlib
import itertools
import json
from pathlib import Path
import random
from word_motion import Profile, move

HERE = Path(__file__).resolve().parent
SEED = 20261212


def corpus(profile):
    representatives = {}
    for first, last, prop in profile.ranges:
        representatives.setdefault(prop, chr(first))
    chars = list(representatives.values())
    # Every ordered property-class pair, including identical classes.
    examples = [a + b for a, b in itertools.product(chars, repeat=2)]
    rng = random.Random(SEED)
    readable = list('abcXYZ012_-/.,() 日本語を入力するかなカナｶﾅー々ゝヽ')
    readable += ['\r', '\n', '\t', '😀', '👩', '\u200d', '💻', 'e', '\u0301', '\u3099', '𠮷']
    for unused in range(300):
        examples.append(''.join(rng.choice(readable) for i in range(rng.randrange(0, 50))))
    for unused in range(100):
        examples.append(''.join(rng.choice(chars) for i in range(rng.randrange(1, 30))))
    return examples


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('operation', choices=('prepare', 'compare'))
    parser.add_argument('folder', type=Path)
    args = parser.parse_args()
    profile = Profile.load(HERE / 'text-profile.json')
    source = args.folder / 'corpus.json'
    oracle = args.folder / 'oracle.json'
    if args.operation == 'prepare':
        args.folder.mkdir(parents=True, exist_ok=True)
        source.write_text(json.dumps(corpus(profile), ensure_ascii=True) + '\n', encoding='utf-8')
        print(json.dumps({'examples': len(json.loads(source.read_text())), 'seed': SEED}))
        return
    examples = json.loads(source.read_text())
    actual = json.loads(oracle.read_text())
    if not actual.get('synthetic_only') or actual['mode'] != 'text-mode':
        raise ValueError('Incorrect oracle')
    if len(actual['rows']) != len(examples):
        raise ValueError('Oracle length mismatch')
    comparisons = 0
    failures = []
    for index, (text, rows) in enumerate(zip(examples, actual['rows'])):
        for direction, targets in zip((1, -1), rows):
            if len(targets) != len(text) + 1:
                raise ValueError('Incorrect oracle position count')
            for origin, expected in enumerate(targets):
                result = move(text, origin, direction, profile)
                comparisons += 1
                if expected != result:
                    failures.append([index, origin, direction, expected, result])
    report = {'synthetic_only': True, 'emacs_version': actual['emacs_version'],
              'profile_sha256': hashlib.sha256((HERE / 'text-profile.json').read_bytes()).hexdigest(),
              'corpus_sha256': hashlib.sha256(source.read_bytes()).hexdigest(),
              'oracle_sha256': hashlib.sha256(oracle.read_bytes()).hexdigest(),
              'seed': SEED, 'examples': len(examples), 'comparisons': comparisons,
              'mismatches': len(failures), 'failure_positions': failures[:20]}
    (args.folder / 'comparison.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report))
    if failures:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
