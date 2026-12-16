#pragma once
// Text boundaries for caret movement and deletion: grapheme clusters (caret stops) and word
// groups (Ctrl/Alt+Arrow, Ctrl+Backspace). Offsets are UTF-8 byte offsets.
//
// The segmentation itself is pluggable: the text module installs its UAX #29 implementation with
// current Unicode data through set_text_boundaries. The built-in fallback implements the extended
// grapheme cluster rules (CR LF, controls, Hangul syllables, extend and spacing marks, prepend,
// Indic conjuncts, emoji ZWJ sequences, regional indicator pairs) over compact tables of the
// common ranges, and treats each CJK ideograph as a word.
#include "base/base.h"

namespace iw::model {

// Word character category: 0 whitespace, 1 word character (letter, digit, mark, _), 2 punctuation
// or symbol (kObjectChar, the stand-in for inline nodes in caret.h, is punctuation).
enum CharCategory : u8 { CatSpace = 0, CatWord = 1, CatPunct = 2 };

struct TextBoundaries {
  // The grapheme boundary after i (i must be a boundary); text.len() at the end.
  u32 (*next_grapheme)(Str text, u32 i);
  // The grapheme boundary before i (i must be a boundary); 0 at the start.
  u32 (*prev_grapheme)(Str text, u32 i);
  bool (*is_grapheme_boundary)(Str text, u32 i);
  CharCategory (*category)(u32 codepoint);
  // Optional dictionary segmentation inside a run of word characters [run_from, run_to) (CJK):
  // the word containing byte at. Null: the built-in rule (each ideograph is a word).
  bool (*word_in_run)(Str text, u32 run_from, u32 run_to, u32 at, u32* from, u32* to);
};

// Installs boundaries (null restores the built-in ones). Not synchronized: set it at startup.
void set_text_boundaries(const TextBoundaries* boundaries);
const TextBoundaries& text_boundaries();
const TextBoundaries& builtin_text_boundaries();

u32 next_grapheme(Str text, u32 i);
u32 prev_grapheme(Str text, u32 i);
bool is_grapheme_boundary(Str text, u32 i);
// Moves i to a grapheme boundary, towards dir when it is inside a cluster (or a UTF-8 sequence).
u32 snap_grapheme(Str text, u32 i, i32 dir);
// Category of the code point that starts at byte i.
CharCategory category_at(Str text, u32 i);

enum class WordStyle : u8 {
  End,    // forward word movement stops after a word (macOS, Linux)
  Start,  // forward word movement stops before the next word (Windows)
};
// Word movement forward from i.
u32 word_forward(Str text, u32 i, WordStyle style = WordStyle::End);
// Word movement backward from i: skip whitespace, then the previous word or punctuation group.
u32 word_backward(Str text, u32 i);
// The word around i (double click): [from, to), empty when not on a word or punctuation.
void word_at(Str text, u32 i, u32* from, u32* to);

}  // namespace iw::model
