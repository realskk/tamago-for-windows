# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare independent motion calculations with observations from real Emacs."""
import json
from pathlib import Path
import unittest
from word_motion import Profile, Unsupported, move, move_utf16, utf16_to_codepoint

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent


class WordMotionTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.profile = Profile.load(HERE / 'text-profile.json')
        cls.fixture = json.loads((ROOT / 'tests/fixtures/word-motion/emacs31-configured.json')
                                 .read_text(encoding='utf-8'))

    def test_all_observed_origins_both_directions(self):
        for obs in self.fixture['observations']:
            for direction, name in ((1, 'forward'), (-1, 'backward')):
                for origin, target in enumerate(obs[name]):
                    with self.subTest(mode=obs['mode'], example=obs['id'], origin=origin,
                                      direction=direction):
                        self.assertEqual(move(obs['text'], origin, direction, self.profile), target)
                        self.assertEqual(move_utf16(obs['text'], obs['utf16_offsets'][origin],
                                                    direction, self.profile), obs['utf16_offsets'][target])

    def test_profile_covers_all_scalars_exactly_once(self):
        expected = 0
        for first, last, prop in self.profile.ranges:
            if expected == 0xd800:
                expected = 0xe000
            self.assertEqual(first, expected)
            self.assertGreaterEqual(last, first)
            self.assertFalse(first <= 0xdfff and last >= 0xd800)
            self.assertTrue(0 <= prop < len(self.profile.properties))
            expected = last + 1
        self.assertEqual(expected, 0x110000)

    def test_scalar_utf16_roundtrip_and_surrogate_refusal(self):
        # Every scalar, including supplementary characters: never use a surrogate half.
        for cp in range(0x110000):
            if 0xd800 <= cp <= 0xdfff:
                continue
            text = chr(cp)
            end = 1 if cp < 0x10000 else 2
            self.assertEqual(utf16_to_codepoint(text, 0), 0)
            self.assertEqual(utf16_to_codepoint(text, end), 1)
        with self.assertRaises(Unsupported):
            move_utf16('𠮷野', 1, 1, self.profile)
        with self.assertRaises(Unsupported):
            move('\ud800', 0, 1, self.profile)
        with self.assertRaises(ValueError):
            move('abc', 0, 0, self.profile)
        with self.assertRaises(ValueError):
            move('abc', 4, 1, self.profile)

    def test_hook_is_explicitly_unsupported(self):
        source = json.loads((HERE / 'text-profile.json').read_text(encoding='utf-8'))
        index = next(i for i, row in enumerate(source['properties']) if row[0] == 'w')
        source['properties'][index][3] = 'example-hook'
        cp = next(row[0] for row in source['ranges'] if row[2] == index)
        with self.assertRaises(Unsupported):
            move(chr(cp), 0, 1, Profile(source))

    def test_direction_is_not_reversed_rules(self):
        # Han->Hiragana combines, Hiragana->Han splits, in either travel direction.
        for direction, origin, target in ((1, 0, 3), (-1, 3, 0)):
            self.assertEqual(move('漢字を', origin, direction, self.profile), target)
        self.assertEqual(move('を漢字', 0, 1, self.profile), 1)
        self.assertEqual(move('を漢字', 3, -1, self.profile), 1)


if __name__ == '__main__':
    unittest.main()
