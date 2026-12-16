#pragma once
// Text boundaries for caret movement, deletion and selection in UTF-8 text: grapheme clusters
// (caret stops: UAX #29 extended grapheme clusters with text/unicode.h's tables) and word groups
// (Ctrl or Option+Arrow, Ctrl+Backspace, double click). Offsets are byte offsets. Bytes that are not
// UTF-8 decode one at a time as U+FFFD, as utf8_decode reads them, so each is a caret stop.
//
// Clusters are found from either side in a bounded neighborhood, never by scanning from the start
// of the text: the previous boundary is walked to from a certain boundary before it (a pair of code
// points that breaks whatever precedes them), at most kClusterLookBack bytes back.
//
// Words: runs of word characters (letters, digits, marks, '_', and an apostrophe or a period
// between letters, a period or a comma between digits: "don't", "e.g", "3.14"), runs of
// punctuation and symbols, and whitespace runs; an ideograph (with its marks) is a word of its own.
// Moving forward stops after a word (macOS, Linux) or before the next one (Windows), like the
// platforms' text controls.
#include "text/unicode.h"

namespace iw::text {

constexpr u32 kClusterLookBack = 1024;

// The grapheme cluster boundary after i (len at the end; i inside a cluster: that cluster's end).
u32 cluster_next(Str s, u32 i);
// The grapheme cluster boundary before i (0 at the start; i inside a cluster: that cluster's start).
u32 cluster_prev(Str s, u32 i);
bool cluster_boundary(Str s, u32 i);
// i when it is a boundary, else the boundary after it (dir > 0) or before it.
u32 cluster_snap(Str s, u32 i, i32 dir);
namespace detail {
// For retained offsets after an edit: snap backward without a look-back cutoff.
u32 cluster_floor_exact(Str s, u32 i);
// Outward rounding for a run of ranges in the same source text. Retains the exact enclosing
// cluster so successive display lines inside one source grapheme do not walk it again.
struct GraphemeCursor {
  u32 start = 0, end = 0;
  u32 snap(Str s, u32 i, i32 dir);
};
}
// Grapheme clusters in s (a password field shows one bullet per cluster).
u32 cluster_count(Str s);
// Where Backspace deletes back to from i (a cluster boundary): one code point, so an accent or the
// last part of an Indic or Hangul jamo cluster goes on its own, except what the platforms delete
// whole: CR LF, emoji with their variation selectors and skin tones, emoji ZWJ sequences, keycaps,
// and flags (regional indicators pair up from the start of their run). Chrome's backspace state
// machine; Cocoa and Windows text controls agree. Forward Delete takes the whole cluster.
u32 backspace_prev(Str s, u32 i);

// Where a forward word move stops.
enum class WordStyle : u8 {
  End,    // after the word (macOS, Linux)
  Start,  // before the next word: after the word and the spaces that follow (Windows)
};
#if IW_OS_WINDOWS
constexpr WordStyle kPlatformWordStyle = WordStyle::Start;
#else
constexpr WordStyle kPlatformWordStyle = WordStyle::End;
#endif

enum class WordClass : u8 { Space, Word, Punct };
WordClass word_class(u32 cp);

// Word movement forward from i, and backward (skip whitespace, then the group before it).
u32 word_next(Str s, u32 i, WordStyle style = kPlatformWordStyle);
u32 word_prev(Str s, u32 i);
// The group around i (double click): a word, a punctuation run or a whitespace run, [from, to).
// The group after i, or the one before it when i ends a group and a space or the end follows.
void word_range(Str s, u32 i, u32* from, u32* to);

}  // namespace iw::text
