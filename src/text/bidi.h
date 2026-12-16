#pragma once
// Unicode Bidirectional Algorithm (UAX #9, Unicode 16.0): the embedding levels of a paragraph and
// the visual order of its lines. Rules P2 and P3 (paragraph level), X1 to X10 (explicit embeddings,
// overrides and isolates, at most 125 levels deep; isolating run sequences), W1 to W7, N0 (paired
// brackets, with the canonical equivalents of U+2329 and U+232A), N1 and N2, I1 and I2, L1 (per
// line) and L2 (reordering). L3 (combining marks before their base) is not applied and L4
// (mirroring) is the shaper's: char_mirror gives the glyph of a mirrored character in a right to
// left run. Verified with the whole of BidiTest.txt and BidiCharacterTest.txt (tests/data).
//
// The algorithm works on Bidi_Class values (one per character, the caller maps code points) so the
// conformance test's class sequences run through the same code as text. Characters rule X9
// removes (embedding and override controls, BN) get the level kBidiRemoved; text layout gives them
// the level of what precedes them (they draw nothing). Temporaries live in the scratch arena.
//
//   BidiClass cls[n]; ...                       // char_bidi_class of each character
//   u8 levels[n];
//   u8 para = bidi_resolve(cls, nullptr, n, kBidiAuto, levels);
//   bidi_line_levels(cls, 0, n, para, levels);  // L1 for the line [0, n)
//   u32 order[n];
//   u32 shown = bidi_reorder(levels, n, order); // order[k]: the k-th character from the left
#include "base/base.h"

namespace iw::text {

enum class BidiClass : u8 {
  L, R, AL, EN, ES, ET, AN, CS, NSM, BN, B, S, WS, ON, LRE, LRO, RLE, RLO, PDF, LRI, RLI, FSI, PDI,
};

BidiClass char_bidi_class(u32 cp);
// Bidi_Mirroring_Glyph: the code point a right to left run draws instead of cp (U+0028 for U+0029),
// 0 when cp has none.
u32 char_mirror(u32 cp);
// Paired brackets for rule N0: both brackets of a pair share a key (the opening bracket's code
// point, canonical equivalents folded); type 1 opens, 2 closes, 0 is not a paired bracket.
struct BidiBracket {
  u32 key = 0;
  u8 type = 0;
};
BidiBracket char_bracket(u32 cp);
// True for a class that makes text bidirectional: right to left letters, Arabic numbers, and the
// explicit embedding, override and isolate controls. Text without any is all level 0 in a left to
// right paragraph.
inline bool bidi_class_is_rtl_or_explicit(BidiClass c) {
  return c == BidiClass::R || c == BidiClass::AL || c == BidiClass::AN || (u8)c >= (u8)BidiClass::LRE;
}

constexpr u8 kBidiMaxDepth = 125;
constexpr u8 kBidiAuto = 0xFE;     // bidi_resolve's paragraph level: from the text (rules P2 and P3)
constexpr u8 kBidiRemoved = 0xFF;  // the level of characters rule X9 removes

// Rules P2 and P3 on cls[0, n): 0 when the first strong character outside isolates is L, 1 when it
// is R or AL, 2 when there is none.
u8 bidi_first_strong(const BidiClass* cls, u32 n);
// Rules X1 to I2 for one paragraph: levels[i] of every character (kBidiRemoved for the ones X9
// removes). brackets: per character (char_bracket), null for none (N0 then pairs nothing).
// para_level: 0, 1, or kBidiAuto (P2, P3; left to right without a strong character). Returns the
// paragraph level.
u8 bidi_resolve(const BidiClass* cls, const BidiBracket* brackets, u32 n, u8 para_level, u8* levels);
// Rule L1 for the line [from, to) of a paragraph: segment and paragraph separators, and the
// whitespace and isolate controls before them or at the end of the line (with the removed
// characters among them), get the paragraph level. cls are the original classes.
void bidi_line_levels(const BidiClass* cls, u32 from, u32 to, u8 para_level, u8* levels);
// Rule L2: order[k] is the index of the k-th character of levels[0, n) from the left, characters
// at kBidiRemoved skipped. Returns how many were placed.
u32 bidi_reorder(const u8* levels, u32 n, u32* order);
// Rule L2 on runs: the visual order (left to right) of n runs whose levels are levels[0, n) in
// logical order: order[k] is the logical index of the k-th run from the left.
void bidi_reorder_runs(const u8* levels, u32 n, u32* order);

}  // namespace iw::text
