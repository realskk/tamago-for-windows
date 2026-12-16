Emacs word-motion research prototype
===================================

Scope
-----
This directory is an isolated GPL-3.0-or-later research prototype. It is
not linked into the IME. The separate native calculator is built from
native_oracle.cpp; see CALCULATOR-BUILD.txt and THIRD-PARTY.org.
The baseline is the configured FreeBSD Emacs 31.1 text-mode, as requested.
No Windows Emacs version comparison is needed.

word_motion.py computes a destination only; it never selects, deletes,
sends keys, reads a clipboard, contacts Emacs, or records input text.
The fixed JSON profile supplies character properties without an Emacs
runtime dependency. This does not establish UIA/native caret compatibility.

Source and licence
------------------
The scan and pair-classification semantics were adapted from GNU Emacs:
  src/syntax.c: scan_words, forward-word
  src/category.c: word_boundary_p
  lisp/international/characters.el: category-pair rules
  lisp/simple.el: backward-word
See provenance.json for local source hashes and copyright notices.
COPYING.txt contains the GNU General Public License version 3.
The Emacs-derived profile and this prototype are GPL-3.0-or-later.
This directory does not change the licence of unrelated project files.

Profile
-------
export-profile.el reads fixed text-mode properties for every Unicode scalar
from the designated configured Emacs, without exporting any existing buffer.
Only distinctions relevant to these rules are retained: word/nonword syntax
(and escape syntax when enabled), script, categories used by the rule pairs,
and callable boundary hooks. Contiguous equal properties are combined.
The present profile has 330 distinct tuples in 1402 ranges, about 51 KiB.

This profile is pinned to the designated text-mode. It does not claim to
follow arbitrary application modes, syntax text properties, field boundaries,
narrowing, subword mode, or later changes in Emacs settings.
Callable boundary hooks and unpaired surrogate code units are unsupported.
UTF-16 origins inside a surrogate pair are refused. UTF-16 conversion alone
does not prove that UIA can express a target inside an emoji grapheme.

Checks (from the project root; Python 3.10+)
------------------------------------------
python3 -B -m unittest discover -s experiments/word-motion -p 'test_*.py' -v

This compares all 1662 recorded forward/backward moves, including UTF-16
mapping, and tests scalar coverage, surrogate refusal and boundary direction.

Differential run
----------------
Temporary files must be under ~/tmp/codex/.

python3 -B experiments/word-motion/compare_oracle.py prepare \
  ~/tmp/codex/wnn-word-motion/differential-v2

Load oracle.el in the designated configured Emacs and call:
(wnn-motion-oracle "/absolute/path/to/corpus.json"
                   "/absolute/path/to/oracle.json")

python3 -B experiments/word-motion/compare_oracle.py compare \
  ~/tmp/codex/wnn-word-motion/differential-v2

The corpus is deterministic: every ordered pair of profile classes, plus
400 mixed random strings with a fixed seed. No real user text is read.
comparison.json retains counts, seed and hashes, not input text.
The committed differential-result.json records this run's 671592 matches.
Regenerating the Unicode profile is optional and can briefly occupy Emacs;
normal unit tests and the prototype itself use the committed profile.

Native Windows pilot (2026-12-12)
--------------------------------
word_core.h is the compiled C++ counterpart, using word_profile.h generated
from the same JSON profile. It preserves zero-based UTF-16 offsets and rejects
surrogate interiors, invalid units and documents above 65535 UTF-16 units.
The separate CMake project builds a GUI host, a private-control test and an
oracle stream executable; it does not modify the main IME build/install.

wnn_word_motion_host.exe has standard Edit and RichEdit fields. Alt-f/Alt-b
move over confirmed text only in these two controls. It checks native focus,
readonly/password styles, text/selection consistency and active selection end.
An existing selection keeps its opposite anchor; an unknown active end refuses.
The host does not install a keyboard hook or change Keyhac. Existing Dvorak
translation continues to supply logical Alt-f/Alt-b. No global shortcut is set.
TSF/native active composition vetoes this host's movement. In that case existing
IME segment navigation has priority. Unknown composition state also refuses.
No input content, key events, selections or clipboard are logged by this host.

Automated controls run with a fixture foreground inside the developer account,
not the real desktop: synthetic Edit/RichEdit text and caret changes, forward/
backward, CRLF/blank lines, selection, Unicode, composition refusal, readonly/
password and foreground mismatch. They do not send keys to user applications.

Build the private project on Windows with MSVC/CMake or build-native.ps1.
Native tests: wnn_word_motion_controls.exe, and compare_native.py with the
synthetic oracle frame stream. The binary stream is test-only; the GUI host
calculates in memory and starts no helper process per command.

The GUI keyboard path, actual desktop TSF composition and Dvorak/Alt interaction
require the user's final test. This pilot does not add word motion to Slack,
Chrome, Notepad or other applications yet. Close it to end the trial.
