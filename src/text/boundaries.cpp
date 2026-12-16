// Text boundaries: grapheme clusters from either side and word groups (see boundaries.h).
#include "text/boundaries.h"

namespace iw::text {

namespace {
namespace tbx {

IW_INLINE u32 decode_at(Str s, u32 i, u32* cp) { return utf8_decode(s.ptr + i, s.len() - i, cp); }

// A code point starts at i the way utf8_decode reads the text: anywhere but inside a valid
// multi-byte sequence (bytes that are not UTF-8 decode one at a time, as U+FFFD, so a stray
// continuation byte, or one after a truncated, overlong or surrogate sequence, starts one).
bool cp_start(Str s, u32 i) {
  if (i == 0 || i >= s.len() || ((u8)s[i] & 0xC0) != 0x80) return true;
  u32 floor = i >= 3 ? i - 3 : 0;
  for (u32 j = i; j-- > floor;) {
    if (((u8)s[j] & 0xC0) == 0x80) continue;
    u32 cp;
    return j + decode_at(s, j, &cp) <= i;  // the sequence starting at j (one byte when invalid)
  }
  return true;
}

// Start of the code point that ends at i (i > 0). A lead byte whose sequence does not reach i
// decodes as one byte (utf8_decode's U+FFFD): step back one byte.
u32 prev_start(Str s, u32 i) {
  u32 j = i - 1;
  u32 floor = i >= 4 ? i - 4 : 0;
  while (j > floor && ((u8)s[j] & 0xC0) == 0x80) j--;
  u32 cp;
  if (j + decode_at(s, j, &cp) != i) return i - 1;
  return j;
}

IW_INLINE u32 cp_at(Str s, u32 i) {
  u32 cp;
  decode_at(s, i, &cp);
  return cp;
}

// A boundary between code points a and b whatever precedes a: the rules that look further back
// (GB9c Indic conjuncts, GB11 emoji ZWJ sequences, GB12 and GB13 regional indicator pairs) make it uncertain.
bool certain_break(u32 a, u32 b) {
  using G = GraphemeBreak;
  if (a < 0x300 && b < 0x300) return !(a == '\r' && b == '\n');  // no extenders, joiners or prepends there
  G p = char_grapheme_break(a), c = char_grapheme_break(b);
  if (p == G::CR && c == G::LF) return false;
  if (p == G::Control || p == G::CR || p == G::LF) return true;
  if (c == G::Control || c == G::CR || c == G::LF) return true;
  if (p == G::L && (c == G::L || c == G::V || c == G::LV || c == G::LVT)) return false;
  if ((p == G::LV || p == G::V) && (c == G::V || c == G::T)) return false;
  if ((p == G::LVT || p == G::T) && c == G::T) return false;
  if (c == G::Extend || c == G::ZWJ || c == G::SpacingMark) return false;
  if (p == G::Prepend) return false;
  if ((char_props(b) >> 14) == 1 && (char_props(a) >> 14) >= 2) return false;  // GB9c may look back
  if (p == G::ZWJ && char_is_pictographic(b)) return false;
  if (p == G::RegionalIndicator && c == G::RegionalIndicator) return false;
  return true;
}

bool certain_at(Str s, u32 i) {
  if (i == 0 || i >= s.len()) return true;
  if (!cp_start(s, i)) return false;
  return certain_break(cp_at(s, prev_start(s, i)), cp_at(s, i));
}

// A boundary at or before i to walk clusters from: the nearest certain one, at most look_back
// bytes back (a longer cluster than that is walked from where the search stopped).
u32 walk_start(Str s, u32 i, u32 look_back = kClusterLookBack) {
  u32 j = min(i, (u32)s.len());
  while (j > 0 && !cp_start(s, j)) j--;
  u32 floor = j > look_back ? j - look_back : 0;
  while (j > floor && !certain_at(s, j)) j = prev_start(s, j);
  return j;
}

// Clusters walked from a boundary j < len are exact: the rules that look back stay inside a cluster.
IW_INLINE u32 next_from(Str s, u32 j) { return (u32)grapheme_next(s, j); }

bool is_han(u32 cp) {
  return (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
         (cp >= 0x20000 && cp <= 0x2EBEF) || (cp >= 0x30000 && cp <= 0x3134F);
}

IW_INLINE bool is_digit(u32 cp) { return cp - '0' < 10 || (cp >= 0x80 && char_line_break(cp) == LineBreak::NU); }

// Characters that continue a word between two word characters: an apostrophe or a period between
// letters ("don't", "e.g"), a period or a comma between digits ("3.14", "1,000").
bool joins(u32 before, u32 mid, u32 after) {
  if (word_class(before) != WordClass::Word || word_class(after) != WordClass::Word) return false;
  if (is_han(before) || is_han(after)) return false;
  bool db = is_digit(before), da = is_digit(after);
  if (db && da) return mid == '.' || mid == ',';
  if (!db && !da) return mid == '\'' || mid == 0x2019 || mid == '.';
  return false;
}

// End of the group starting at i (i < len, not whitespace): a word run, a punctuation run, or one
// ideograph.
u32 group_end(Str s, u32 i) {
  u32 len = (u32)s.len();
  u32 cp;
  u32 j = i + decode_at(s, i, &cp);
  WordClass c = word_class(cp);
  if (c == WordClass::Word && is_han(cp)) return cluster_snap(s, j, 1);
  u32 prev = cp;
  while (j < len) {
    u32 q;
    u32 n = decode_at(s, j, &q);
    if (word_class(q) == c) {
      if (c == WordClass::Word && is_han(q)) break;
      prev = q;
      j += n;
      continue;
    }
    if (c == WordClass::Word && j + n < len) {
      u32 r = cp_at(s, j + n);
      if (joins(prev, q, r)) {
        prev = q;
        j += n;
        continue;
      }
    }
    break;
  }
  return cluster_snap(s, j, 1);
}

// Start of the group ending at i (i > 0, the code point before it not whitespace).
u32 group_start(Str s, u32 i) {
  u32 j = prev_start(s, i);
  u32 cp = cp_at(s, j);
  WordClass c = word_class(cp);
  if (c == WordClass::Word && is_han(cp)) return cluster_snap(s, j, -1);
  u32 next = cp;
  while (j > 0) {
    u32 p = prev_start(s, j);
    u32 q = cp_at(s, p);
    if (word_class(q) == c) {
      if (c == WordClass::Word && is_han(q)) break;
      next = q;
      j = p;
      continue;
    }
    if (c == WordClass::Word && p > 0) {
      u32 r = cp_at(s, prev_start(s, p));
      if (joins(r, q, next)) {
        next = q;
        j = p;
        continue;
      }
    }
    break;
  }
  return cluster_snap(s, j, -1);
}

IW_INLINE bool space_at(Str s, u32 i) { return word_class(cp_at(s, i)) == WordClass::Space; }

// Backspace's classes of code points.
IW_INLINE bool is_vs(u32 cp) { return (cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0xE0100 && cp <= 0xE01EF); }
IW_INLINE bool is_ri(u32 cp) { return cp >= 0x1F1E6 && cp <= 0x1F1FF; }
IW_INLINE bool is_skin_tone(u32 cp) { return cp >= 0x1F3FB && cp <= 0x1F3FF; }
IW_INLINE bool is_keycap_base(u32 cp) { return cp - '0' < 10 || cp == '#' || cp == '*'; }
IW_INLINE bool is_emoji(u32 cp) { return char_is_pictographic(cp); }
// A base a variation selector applies to (combining class 0): not a mark or another selector.
bool vs_base(u32 cp) {
  GraphemeBreak g = char_grapheme_break(cp);
  return !is_vs(cp) && g != GraphemeBreak::Extend && g != GraphemeBreak::SpacingMark && g != GraphemeBreak::ZWJ;
}

}  // namespace tbx
}  // namespace

u32 cluster_next(Str s, u32 i) {
  u32 len = (u32)s.len();
  if (i >= len) return len;
  u8 c = (u8)s[i];
  if (c < 0x80 && c != '\r') {  // ASCII followed by a code point below U+0300 (lead bytes below 0xCC)
    if (i + 1 >= len) return len;
    if ((u8)s[i + 1] < 0xCC) return i + 1;
  }
  if (!tbx::certain_at(s, i)) {  // inside a cluster, or a boundary decided by what precedes it
    u32 j = tbx::walk_start(s, i);
    for (;;) {
      u32 e = tbx::next_from(s, j);
      if (e > i || e >= len) return e;
      j = e;
    }
  }
  return tbx::next_from(s, i);
}

u32 cluster_prev(Str s, u32 i) {
  if (i == 0) return 0;
  if (i > s.len()) i = (u32)s.len();
  u32 p = tbx::prev_start(s, i);
  if (tbx::certain_at(s, p)) return p;
  u32 j = tbx::walk_start(s, p);
  for (;;) {
    u32 e = tbx::next_from(s, j);
    if (e >= i) return j;
    j = e;
  }
}

bool cluster_boundary(Str s, u32 i) {
  if (i == 0 || i >= s.len()) return true;
  if (!tbx::cp_start(s, i)) return false;
  if (tbx::certain_at(s, i)) return true;
  u32 j = tbx::walk_start(s, i);
  while (j < i) j = tbx::next_from(s, j);
  return j == i;
}

u32 cluster_snap(Str s, u32 i, i32 dir) {
  if (i >= s.len()) return (u32)s.len();
  if (cluster_boundary(s, i)) return i;
  return dir > 0 ? cluster_next(s, i) : cluster_prev(s, i);
}

u32 detail::cluster_floor_exact(Str s, u32 i) {
  if (i >= s.len()) return (u32)s.len();
  // Persistent offsets need a proven restart point, even when the nearest one is far away.
  u32 j = tbx::walk_start(s, i, i);
  while (j < i) {
    u32 next = tbx::next_from(s, j);
    if (next > i) break;
    j = next;
  }
  return j;
}

u32 detail::GraphemeCursor::snap(Str s, u32 i, i32 dir) {
  if (i >= s.len()) return (u32)s.len();
  if (i < start || i > end) {
    // Skip an unseen prefix only at a proven boundary. Otherwise walk from the cached end
    // (or the start of the text), never from an arbitrary look-back limit inside a cluster.
    u32 floor = i < start ? 0 : end;
    u32 j = i;
    while (j > floor && !tbx::certain_at(s, j)) j = tbx::prev_start(s, j);
    start = end = j;
    while (end < i) {
      start = end;
      end = tbx::next_from(s, start);
    }
  }
  return i == start || i == end ? i : dir > 0 ? end : start;
}

u32 backspace_prev(Str s, u32 i) {
  using namespace tbx;
  if (i > s.len()) i = (u32)s.len();
  if (i == 0) return 0;
  // What precedes the caret, code point by code point backward (Chrome's BackspaceStateMachine).
  enum class B : u8 { LF, Keycap, VSKeycap, Modifier, VSModifier, VS, Emoji, ZWJ, VSZWJ, RI };
  u32 at = prev_start(s, i), cut = at, pair = at, ris = 1;
  u32 cp = cp_at(s, at);
  B st;
  if (cp == '\n') st = B::LF;
  else if (is_vs(cp)) st = B::VS;
  else if (is_ri(cp)) st = B::RI;
  else if (is_skin_tone(cp)) st = B::Modifier;
  else if (cp == 0x20E3) st = B::Keycap;
  else if (is_emoji(cp)) st = B::Emoji;
  else return cut;  // one code point: a letter, an accent, part of an Indic or Hangul cluster
  u32 floor = i > kClusterLookBack ? i - kClusterLookBack : 0;
  for (u32 p = 0; at > floor; at = p) {
    p = prev_start(s, at);
    u32 c = cp_at(s, p);
    switch (st) {
      case B::LF: return c == '\r' ? p : cut;
      case B::Keycap:
        if (is_vs(c)) {
          st = B::VSKeycap;
          continue;
        }
        return is_keycap_base(c) ? p : cut;
      case B::VSKeycap: return is_keycap_base(c) ? p : cut;
      case B::Modifier:  // a skin tone: with its base, then what joins that
        if (is_vs(c)) {
          st = B::VSModifier;
          continue;
        }
        if (!is_emoji(c)) return cut;
        cut = p;
        st = B::Emoji;
        continue;
      case B::VSModifier: return is_emoji(c) ? p : cut;
      case B::VS:
        if (is_emoji(c)) {
          cut = p;
          st = B::Emoji;
          continue;
        }
        return vs_base(c) ? p : cut;
      case B::Emoji:
        if (c != 0x200D) return cut;
        st = B::ZWJ;
        continue;
      case B::ZWJ:
      case B::VSZWJ:
        if (st == B::ZWJ && is_vs(c)) {
          st = B::VSZWJ;
          continue;
        }
        if (is_skin_tone(c)) {  // an emoji with a skin tone joined by the ZWJ: all of it
          cut = p;
          st = B::Modifier;
          continue;
        }
        if (!is_emoji(c)) return cut;
        cut = p;
        st = B::Emoji;
        continue;
      case B::RI:  // flags pair up from the start of the run: an odd count leaves the last one alone
        if (!is_ri(c)) return ris % 2 ? cut : pair;
        if (ris++ == 1) pair = p;
        continue;
    }
  }
  return st == B::RI && ris % 2 == 0 ? pair : cut;
}

u32 cluster_count(Str s) {
  u64 n = 0;
  for (usize i = 0; i < s.len(); n++) i = grapheme_next(s, i);
  return n > UINT32_MAX ? UINT32_MAX : (u32)n;
}

WordClass word_class(u32 cp) {
  if (cp < 0x80) {
    if (cp == ' ' || (cp >= 9 && cp <= 13)) return WordClass::Space;
    if ((cp | 0x20) - 'a' < 26 || cp - '0' < 10 || cp == '_') return WordClass::Word;
    return WordClass::Punct;
  }
  if (cp == 0x85 || cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 ||
      cp == 0x202F || cp == 0x205F || cp == 0x3000)
    return WordClass::Space;
  if (char_is_pictographic(cp)) return WordClass::Punct;
  if (char_is_letter(cp)) return WordClass::Word;
  LineBreak lb = char_line_break(cp);
  if (lb == LineBreak::NU || lb == LineBreak::CM || lb == LineBreak::ZWJ) return WordClass::Word;  // digits, marks
  return WordClass::Punct;
}

u32 word_next(Str s, u32 i, WordStyle style) {
  u32 len = (u32)s.len();
  u32 pos = min(i, len);
  if (style == WordStyle::Start) {
    if (pos < len && !tbx::space_at(s, pos)) pos = tbx::group_end(s, pos);
    while (pos < len && tbx::space_at(s, pos)) pos = cluster_next(s, pos);
    return pos;
  }
  while (pos < len && tbx::space_at(s, pos)) pos = cluster_next(s, pos);
  return pos < len ? tbx::group_end(s, pos) : len;
}

u32 word_prev(Str s, u32 i) {
  u32 pos = min(i, (u32)s.len());
  while (pos > 0 && tbx::space_at(s, tbx::prev_start(s, pos))) pos = cluster_prev(s, pos);
  return pos > 0 ? tbx::group_start(s, pos) : 0;
}

void word_range(Str s, u32 i, u32* from, u32* to) {
  u32 len = (u32)s.len();
  if (!len) {
    *from = *to = 0;
    return;
  }
  u32 at = i < len ? i : tbx::prev_start(s, len);
  while (at > 0 && !tbx::cp_start(s, at)) at--;
  if (tbx::space_at(s, at) && at > 0 && !tbx::space_at(s, tbx::prev_start(s, at))) at = tbx::prev_start(s, at);
  u32 cp;
  u32 n = tbx::decode_at(s, at, &cp);
  if (word_class(cp) == WordClass::Space) {
    u32 f = at, t = at + n;
    while (f > 0 && tbx::space_at(s, tbx::prev_start(s, f))) f = tbx::prev_start(s, f);
    while (t < len && tbx::space_at(s, t)) t = cluster_next(s, t);
    *from = cluster_snap(s, f, -1);
    *to = cluster_snap(s, t, 1);
    return;
  }
  // A joiner between word characters ("3.14", "don't") belongs to their word.
  if (word_class(cp) == WordClass::Punct && at > 0 && at + n < len &&
      tbx::joins(tbx::cp_at(s, tbx::prev_start(s, at)), cp, tbx::cp_at(s, at + n))) {
    u32 f = tbx::group_start(s, at);
    *from = f;
    *to = tbx::group_end(s, f);
    return;
  }
  u32 f = tbx::group_start(s, at + n);
  *from = f;
  *to = max(tbx::group_end(s, f), cluster_snap(s, at + n, 1));
}

}  // namespace iw::text
