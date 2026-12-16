#pragma once
// Unicode properties for text segmentation and case mapping: line break classes (UAX #14),
// grapheme cluster boundaries (UAX #29 extended grapheme clusters), Extended_Pictographic,
// letters, East Asian wide characters, and case mapping (simple mappings plus the unconditional
// SpecialCasing expansions such as U+00DF to "SS"). Tables: text/unicode_tables.h (UCD 16.0).
#include "base/base.h"
#include "text/unicode_tables.h"

namespace iw::text {

// UAX #14 classes as the line breaker uses them: AI, SG, XX, AK, AP and AS resolve to AL, SA to
// CM (marks) or AL, VF and VI to CM, CB to ID, CJ to NS (char_is_cj tells them apart).
enum class LineBreak : u8 {
  AL, BK, CR, LF, NL, CM, ZWJ, WJ, ZW, GL, SP, B2, BA, BB, HY, CL, CP, EX, IN, NS, OP, QU, IS, NU, PO, PR,
  SY, EB, EM, H2, H3, HL, ID, JL, JV, JT, RI,
  Count,
};

enum class GraphemeBreak : u8 {
  Other, CR, LF, Control, Extend, ZWJ, RegionalIndicator, Prepend, SpacingMark, L, V, T, LV, LVT,
};

namespace ucd {
// Property words of U+0000..U+007F, read directly.
struct AsciiProps {
  u16 v[128];
};
constexpr AsciiProps ascii_props() {
  AsciiProps a = {};
  for (u32 c = 0; c < 128; c++)
    a.v[c] = kValues[kStage2[(u32)kStage1[c >> kBlockShift] << kBlockShift | (c & ((1u << kBlockShift) - 1))]];
  return a;
}
inline constexpr AsciiProps kAscii = ascii_props();
}  // namespace ucd

// Property word of a code point (bit layout in unicode_tables.h).
IW_INLINE u16 char_props(u32 cp) {
  if (IW_LIKELY(cp < 0x80)) return ucd::kAscii.v[cp];
  if (IW_LIKELY(cp < ucd::kLimit))
    return ucd::kValues[ucd::kStage2[(u32)ucd::kStage1[cp >> ucd::kBlockShift] << ucd::kBlockShift |
                                     (cp & ((1u << ucd::kBlockShift) - 1))]];
  if (cp < 0x40000) return (u16)((u16)LineBreak::ID | 1u << 11 | 1u << 12);  // CJK ideograph extensions
  if (cp >= 0xE0000 && cp < 0xE1000) {  // tags and variation selectors extend, the rest is ignorable
    bool extend = (cp >= 0xE0020 && cp < 0xE0080) || (cp >= 0xE0100 && cp < 0xE01F0);
    return (u16)((u16)LineBreak::CM | (u16)(extend ? GraphemeBreak::Extend : GraphemeBreak::Control) << 6 |
                 (extend ? 2u << 14 : 0));
  }
  return (u16)LineBreak::AL;
}

IW_INLINE LineBreak char_line_break(u32 cp) { return (LineBreak)(char_props(cp) & 63); }
IW_INLINE GraphemeBreak char_grapheme_break(u32 cp) { return (GraphemeBreak)(char_props(cp) >> 6 & 15); }
IW_INLINE bool char_is_pictographic(u32 cp) { return char_props(cp) >> 10 & 1; }
IW_INLINE bool char_is_letter(u32 cp) { return char_props(cp) >> 11 & 1; }
IW_INLINE bool char_is_wide(u32 cp) { return char_props(cp) >> 12 & 1; }
IW_INLINE bool char_is_cj(u32 cp) { return char_props(cp) >> 13 & 1; }

// Grapheme cluster boundaries, fed one code point at a time (rules GB3 to GB13).
struct GraphemeState;
inline bool grapheme_step(GraphemeState*, u32);
namespace ucd_detail {
class ConjunctState {
  friend bool ::iw::text::grapheme_step(GraphemeState*, u32);
  u8 value = 0;  // consonant followed by extends (1), with at least one linker (2)
  bool joins(u32 incb) const { return incb == 1 && value == 2; }
  void step(u32 incb) { value = incb == 1 ? 1 : incb == 2 ? value : incb == 3 && value ? 2 : 0; }
};
}
struct GraphemeState {
  GraphemeBreak prev = GraphemeBreak::Control;  // start of text: a boundary before the first one
  bool pict = false;      // inside Extended_Pictographic Extend*
  bool pict_zwj = false;  // ... followed by ZWJ
  bool ri_odd = false;    // an odd number of regional indicators precede
  ucd_detail::ConjunctState gb9c = {};  // trailing state keeps existing aggregate initializers valid
};

// True when a boundary lies between the previous code point and cp; updates the state.
inline bool grapheme_step(GraphemeState* s, u32 cp) {
  using G = GraphemeBreak;
  if (cp - 0x20u < 0x5Fu && s->prev == G::Other) {  // printable ASCII after another character: GB999
    s->pict = s->pict_zwj = s->ri_odd = false;
    s->gb9c = {};
    return true;
  }
  u16 props = char_props(cp);
  GraphemeBreak p = s->prev, c = (G)((props >> 6) & 15);
  u32 incb = props >> 14;
  bool brk;
  if (p == G::CR && c == G::LF) brk = false;  // GB3
  else if (p == G::Control || p == G::CR || p == G::LF) brk = true;  // GB4
  else if (c == G::Control || c == G::CR || c == G::LF) brk = true;  // GB5
  else if (p == G::L && (c == G::L || c == G::V || c == G::LV || c == G::LVT)) brk = false;  // GB6
  else if ((p == G::LV || p == G::V) && (c == G::V || c == G::T)) brk = false;  // GB7
  else if ((p == G::LVT || p == G::T) && c == G::T) brk = false;  // GB8
  else if (c == G::Extend || c == G::ZWJ || c == G::SpacingMark) brk = false;  // GB9, GB9a
  else if (p == G::Prepend) brk = false;  // GB9b
  else if (s->gb9c.joins(incb)) brk = false;  // GB9c
  else if (s->pict_zwj && char_is_pictographic(cp)) brk = false;  // GB11
  else if (p == G::RegionalIndicator && c == G::RegionalIndicator) brk = !s->ri_odd;  // GB12, GB13
  else brk = true;  // GB999
  s->gb9c.step(incb);
  bool pict = (props >> 10) & 1;
  s->pict_zwj = s->pict && c == G::ZWJ;
  s->pict = pict || (s->pict && c == G::Extend);
  s->ri_odd = c == G::RegionalIndicator ? !(s->ri_odd && !brk) : false;
  s->prev = c;
  return brk;
}

// Byte offset of the grapheme cluster boundary after offset i (i < s.len()) of UTF-8 text.
inline usize grapheme_next(Str s, usize i) {
  GraphemeState st;
  u32 cp;
  i += utf8_decode(s.ptr + i, s.len() - i, &cp);
  grapheme_step(&st, cp);
  while (i < s.len()) {
    u32 n = utf8_decode(s.ptr + i, s.len() - i, &cp);
    if (grapheme_step(&st, cp)) break;
    i += n;
  }
  return i;
}

// Byte offset of the grapheme cluster boundary before offset i (0 < i <= s.len()). Scans from the
// start of the text, so callers with long texts pass a slice starting at a known boundary.
inline usize grapheme_prev(Str s, usize i) {
  usize b = 0;
  for (usize n = 0; n < i;) {
    usize next = grapheme_next(s, n);
    if (next >= i) return n;
    b = n = next;
  }
  return b;
}

// Case mapping of one code point: writes 1 to 3 code points to out and returns the count.
namespace ucd_detail {
inline u32 apply(const ucd::CaseRun* runs, u32 n, u32 cp) {
  u32 lo = 0, hi = n;  // last run starting at or before cp
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (runs[mid].start <= cp) lo = mid + 1;
    else hi = mid;
  }
  if (lo == 0) return cp;
  const ucd::CaseRun& r = runs[lo - 1];
  u32 d = cp - r.start;
  if (d % r.stride || d / r.stride >= r.count) return cp;
  return (u32)((i32)cp + r.delta);
}
inline u32 expand(const ucd::CaseExpansion* e, u32 n, u32 cp, u32* out) {
  u32 lo = 0, hi = n;
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (e[mid].cp == cp) {
      u32 k = 0;
      while (k < 3 && e[mid].to[k]) {
        out[k] = e[mid].to[k];
        k++;
      }
      return k;
    }
    if (e[mid].cp < cp) lo = mid + 1;
    else hi = mid;
  }
  return 0;
}
}  // namespace ucd_detail

inline u32 char_to_upper(u32 cp, u32 out[3]) {
  if (cp < 0x80) {
    out[0] = cp >= 'a' && cp <= 'z' ? cp - 32 : cp;
    return 1;
  }
  if (u32 n = ucd_detail::expand(ucd::kUpperExpansions, IW_COUNT(ucd::kUpperExpansions), cp, out)) return n;
  out[0] = ucd_detail::apply(ucd::kUpper, IW_COUNT(ucd::kUpper), cp);
  return 1;
}

inline u32 char_to_lower(u32 cp, u32 out[3]) {
  if (cp < 0x80) {
    out[0] = cp >= 'A' && cp <= 'Z' ? cp + 32 : cp;
    return 1;
  }
  if (cp == 0x130) {  // capital I with dot above: i + combining dot above
    out[0] = 'i';
    out[1] = 0x307;
    return 2;
  }
  out[0] = ucd_detail::apply(ucd::kLower, IW_COUNT(ucd::kLower), cp);
  return 1;
}

// Titlecase (CSS capitalize): differs from uppercase for digraphs (U+01C6 to U+01C5) and some
// ligatures (U+FB01 to "Fi").
inline u32 char_to_title(u32 cp, u32 out[3]) {
  if (cp >= 0x80) {
    if (u32 n = ucd_detail::expand(ucd::kTitleExpansions, IW_COUNT(ucd::kTitleExpansions), cp, out)) return n;
    u32 t = ucd_detail::apply(ucd::kTitle, IW_COUNT(ucd::kTitle), cp);
    if (t != cp) {
      out[0] = t;
      return 1;
    }
  }
  return char_to_upper(cp, out);
}

}  // namespace iw::text
