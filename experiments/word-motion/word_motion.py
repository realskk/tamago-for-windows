# SPDX-License-Identifier: GPL-3.0-or-later
"""Isolated Emacs-compatible word motion, with fixed Emacs-derived properties.

Research prototype; no hooks, UIA, network, clipboard or input text logging.
Semantics reference Emacs syntax.c:scan_words and category.c:word_boundary_p.
Unsupported callable boundary hooks are refused, never approximated.
"""
from bisect import bisect_right
from dataclasses import dataclass
import json
from pathlib import Path


class Unsupported(ValueError):
    pass


@dataclass(frozen=True)
class Property:
    syntax: str
    script: str
    categories: frozenset | None
    hook: str | None


class Profile:
    def __init__(self, data):
        if data['version'] != 1 or data['mode'] != 'text-mode':
            raise Unsupported('Unsupported profile')
        self.properties = tuple(Property(a, b, None if c is None else frozenset(c), d)
                                for a, b, c, d in data['properties'])
        self.ranges = tuple(tuple(row) for row in data['ranges'])
        self.starts = tuple(row[0] for row in self.ranges)
        self.combining = tuple(tuple(pair) for pair in data['combining'])
        self.separating = tuple(tuple(pair) for pair in data['separating'])
        self.escapes = data['words_include_escapes']

    @classmethod
    def load(cls, path):
        return cls(json.loads(Path(path).read_text(encoding='utf-8')))

    def character(self, char):
        cp = ord(char)
        row = bisect_right(self.starts, cp) - 1
        if row < 0 or cp > self.ranges[row][1]:
            raise Unsupported('Character outside scalar profile')
        return self.properties[self.ranges[row][2]]

    def word(self, prop):
        return prop.syntax == 'w' or (self.escapes and prop.syntax in ('\\', '/'))

    def separated(self, left, right):
        """Arguments remain in document order even for backward movement."""
        different = left.script != right.script
        rules = self.combining if different else self.separating
        a, b = left.categories, right.categories
        if a is None or b is None:
            return different
        for first, second in rules:
            starts = first is None or (first in a and first not in b)
            ends = second is None or (second not in a and second in b)
            if starts and ends:
                return not different
        return different


def move(text, origin, direction, profile):
    """Return a zero-based codepoint offset, preserving Emacs's directionality.

    Standalone plain text only: no field boundaries, syntax properties,
    narrowing, subword mode, universal arguments, or mark state.
    """
    if direction not in (-1, 1) or not 0 <= origin <= len(text):
        raise ValueError('Invalid movement')
    props = [profile.character(c) for c in text]
    if any(p.hook for p in props):
        raise Unsupported('Callable word-boundary function')
    if direction == 1:
        start = origin
        while start < len(text) and not profile.word(props[start]):
            start += 1
        if start == len(text):
            return start
        end = start + 1
        while (end < len(text) and profile.word(props[end])
               and not profile.separated(props[end - 1], props[end])):
            end += 1
        return end
    end = origin
    while end and not profile.word(props[end - 1]):
        end -= 1
    if not end:
        return 0
    start = end - 1
    while (start and profile.word(props[start - 1])
           and not profile.separated(props[start - 1], props[start])):
        start -= 1
    return start


def utf16_to_codepoint(text, offset):
    if offset < 0:
        raise ValueError('Negative UTF-16 offset')
    units = 0
    for index, char in enumerate(text):
        if units == offset:
            return index
        cp = ord(char)
        if 0xd800 <= cp <= 0xdfff:
            raise Unsupported('Unpaired surrogate')
        units += 1 if cp < 0x10000 else 2
        if units > offset:
            raise Unsupported('Inside surrogate pair')
    if units == offset:
        return len(text)
    raise ValueError('Offset beyond text')


def move_utf16(text, origin, direction, profile):
    target = move(text, utf16_to_codepoint(text, origin), direction, profile)
    return len(text[:target].encode('utf-16-le')) // 2
