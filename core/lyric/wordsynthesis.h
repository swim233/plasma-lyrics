#pragma once

#include "lyricmodel.h"

namespace PlasmaLyrics {

/// Builds a fake word-by-word timeline for a line whose lyric source never
/// carries one, so the existing word renderer can be reused untouched. See
/// DESIGN.md decision 74.
///
/// Splitting: a CJK character (Han/Hiragana/Katakana/Hangul/Bopomofo) is its
/// own token; any other non-whitespace run (Latin letters, digits,
/// punctuation) accumulates into one token until whitespace or a CJK
/// character closes it. Whitespace never becomes its own token -- it is
/// always folded onto the tail of the token before it (LyricLine.qml's
/// `wordRow` is a Row with no spacing, so a dropped space would visibly
/// glue two words together). Every character's weight is 1, whitespace
/// included, because the renderer ignores glyph width everywhere else too.
///
/// Returns an empty list when the line has no non-whitespace text or its
/// [startMs, endMs) span is empty or inverted -- both are treated as "cannot
/// synthesize", not an error.
///
/// Known gap, accepted: line.text is scanned one QChar at a time, not one code
/// point at a time, and QChar::script() on a lone surrogate never resolves to a
/// CJK script. A run of astral-plane CJK characters therefore comes out as one
/// token instead of one per character, and each of them counts as weight 2. No
/// surrogate pair is ever torn apart across two tokens. No recorded lyric
/// contains one; iterate by code point the day a real line does.
///
/// Hangul is in the CJK set purely by extension of "CJK": the lyrics the other
/// rules were checked against contain no Korean, so per-character splitting is
/// unverified for it.
QList<LyricWord> synthesizeWords(const LyricLine &line);

} // namespace PlasmaLyrics
