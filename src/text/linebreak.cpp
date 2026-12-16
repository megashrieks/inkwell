#include "text/linebreak.h"

namespace iw::text {

namespace {
namespace lbx {

using L = LineBreak;
constexpr u32 kClasses = (u32)L::Count;

template<typename... T> constexpr bool is_any(L c, T... xs) { return ((c == xs) || ...); }

// UAX #14 rules LB11 to LB31 for adjacent classes a (marks attached to it) and b: true when a
// break between them is prohibited. LB20a, LB21a, LB30 and LB30a need more than two classes and
// are checked in linebreak_step.
constexpr bool no_break_direct(L a, L b) {
  if (a == L::WJ || b == L::WJ) return true;  // LB11
  if (a == L::GL) return true;  // LB12
  if (b == L::GL && !is_any(a, L::SP, L::BA, L::HY)) return true;  // LB12a
  if (is_any(b, L::CL, L::CP, L::EX, L::IS, L::SY)) return true;  // LB13
  if (a == L::OP) return true;  // LB14
  if (a == L::QU && b == L::OP) return true;  // LB15
  if (is_any(a, L::CL, L::CP) && b == L::NS) return true;  // LB16
  if (a == L::B2 && b == L::B2) return true;  // LB17
  if (a == L::QU || b == L::QU) return true;  // LB19
  if (is_any(b, L::BA, L::HY, L::NS) || a == L::BB) return true;  // LB21
  if (a == L::SY && b == L::HL) return true;  // LB21b
  if (b == L::IN) return true;  // LB22
  if ((is_any(a, L::AL, L::HL) && b == L::NU) || (a == L::NU && is_any(b, L::AL, L::HL))) return true;  // LB23
  if (a == L::PR && is_any(b, L::ID, L::EB, L::EM)) return true;  // LB23a
  if (is_any(a, L::ID, L::EB, L::EM) && b == L::PO) return true;
  if (is_any(a, L::PR, L::PO) && is_any(b, L::AL, L::HL)) return true;  // LB24
  if (is_any(a, L::AL, L::HL) && is_any(b, L::PR, L::PO)) return true;
  // LB25 in its pair form: numbers keep their prefixes, suffixes, separators and signs.
  if (is_any(a, L::CL, L::CP, L::NU) && is_any(b, L::PO, L::PR)) return true;
  if (is_any(a, L::PO, L::PR) && is_any(b, L::OP, L::NU)) return true;
  if (is_any(a, L::HY, L::IS, L::NU, L::SY) && b == L::NU) return true;
  // LB26, LB27: Korean syllable blocks.
  if (a == L::JL && is_any(b, L::JL, L::JV, L::H2, L::H3)) return true;
  if (is_any(a, L::JV, L::H2) && is_any(b, L::JV, L::JT)) return true;
  if (is_any(a, L::JT, L::H3) && b == L::JT) return true;
  if (is_any(a, L::JL, L::JV, L::JT, L::H2, L::H3) && b == L::PO) return true;
  if (a == L::PR && is_any(b, L::JL, L::JV, L::JT, L::H2, L::H3)) return true;
  if (is_any(a, L::AL, L::HL) && is_any(b, L::AL, L::HL)) return true;  // LB28
  if (a == L::IS && is_any(b, L::AL, L::HL)) return true;  // LB29
  if (a == L::EB && b == L::EM) return true;  // LB30b
  return false;  // LB31
}

// Rules that hold across spaces (a SP+ b): nothing breaks before WJ (LB11) or closing
// punctuation (LB13), and LB14 to LB17. Everything else may break after spaces (LB18).
constexpr bool no_break_spaced(L a, L b) {
  if (is_any(b, L::WJ, L::CL, L::CP, L::EX, L::IS, L::SY)) return true;
  if (a == L::OP) return true;
  if (a == L::QU && b == L::OP) return true;
  if (is_any(a, L::CL, L::CP) && b == L::NS) return true;
  if (a == L::B2 && b == L::B2) return true;
  return false;
}

struct Pairs {
  u8 bits[kClasses][kClasses];  // bit 0: no break when adjacent, bit 1: no break across spaces
};

constexpr Pairs make_pairs() {
  Pairs p = {};
  for (u32 a = 0; a < kClasses; a++)
    for (u32 b = 0; b < kClasses; b++)
      p.bits[a][b] = (u8)((no_break_direct((L)a, (L)b) ? 1 : 0) | (no_break_spaced((L)a, (L)b) ? 2 : 0));
  return p;
}

constexpr Pairs kPairs = make_pairs();

// The class with the CSS adjustments applied.
IW_INLINE L css_class(L c, u32 cp, WordBreakMode mode) {
  if (c == L::NS && char_is_cj(cp)) c = L::ID;  // line-break: normal lets small kana start lines
  if (mode == WordBreakMode::BreakAll) {
    if (is_any(c, L::AL, L::HL, L::NU)) c = L::ID;
  } else if (mode == WordBreakMode::KeepAll) {
    if (is_any(c, L::ID, L::H2, L::H3, L::JL, L::JV, L::JT)) c = L::AL;
  }
  return c;
}

IW_INLINE bool is_hard(L c) { return is_any(c, L::BK, L::CR, L::LF, L::NL); }

// Chromium's line breaker for two adjacent printable ASCII characters (Blink's
// kAsciiLineBreakTable and ShouldBreakAfter): breaks after '-' and '?' (not before closing
// punctuation and the like), and before opening brackets after other punctuation; never after
// '/', '$', letters or digits. '-' before a digit breaks only after a letter or digit
// ("ABCD-1234", not "-5").
bool blink_ascii_break(u32 last_last, u32 last, u32 c) {
  auto digit = [](u32 x) { return x >= '0' && x <= '9'; };
  auto alnum = [&](u32 x) { return digit(x) || ((x | 0x20) >= 'a' && (x | 0x20) <= 'z'); };
  if (last == '-' && digit(c)) return alnum(last_last);
  if (last == '-')
    return !(c == '!' || c == '$' || c == ')' || c == ',' || c == '.' || c == '/' || c == ':' || c == ';' || c == '?' ||
             c == ']' || c == '}' || c == 0x7F);
  if (last == '?')
    return !(c == '!' || c == '"' || c == '\'' || c == ')' || c == ',' || c == '.' || c == '/' || c == ':' ||
             c == ';' || c == '?' || c == ']' || c == '}' || c == 0x7F);
  bool opening = c == '(' || c == '<' || c == '[' || c == '{';
  return opening && last < 0x7F && strchr("!\"#%&)*+,.:;=>@\\]^_`|}~", (int)last) != nullptr;
}

IW_INLINE bool printable_ascii(u32 c) { return c > 0x20 && c <= 0x7F; }

}  // namespace lbx
}  // namespace

BreakKind linebreak_step(LineBreaker* lb, u32 cp) {
  using L = LineBreak;
  // Two printable ASCII characters in a row (the bulk of most text) in Chromium mode: its ASCII
  // table decides, and the state update is the plain one (see below).
  if (lb->chromium && lb->mode != WordBreakMode::BreakAll && lb->started && !lb->spaces && !lb->zw &&
      cp - 0x21u < 0x5Eu && lb->last_cp - 0x21u < 0x5Eu) {
    L c = char_line_break(cp);
    BreakKind kind = lbx::blink_ascii_break(lb->last_last_cp, lb->last_cp, cp) ? BreakKind::Allowed : BreakKind::None;
    lb->ri_odd = false;
    lb->base_prev = lb->base;
    lb->base = c;
    lb->base_wide = false;
    lb->prev = c;
    lb->last_last_cp = lb->last_cp;
    lb->last_cp = cp;
    return kind;
  }
  L c = lbx::css_class(char_line_break(cp), cp, lb->mode);
  L prev = lb->prev;
  BreakKind kind = BreakKind::None;
  bool fresh = !lb->started;  // nothing to attach to: the start of the text or of a line
  bool attach = false;        // a mark joining the previous character (LB9)
  if (!lb->started) {
    lb->started = true;  // LB2: no break at the start
  } else if (lbx::is_hard(prev) && !(prev == L::CR && c == L::LF)) {
    kind = BreakKind::Mandatory;  // LB4, LB5
    fresh = true;
  } else if (lbx::is_hard(c) || c == L::SP || c == L::ZW) {
    kind = BreakKind::None;  // LB6, LB7 (and CR x LF)
  } else if (lb->zw) {
    kind = BreakKind::Allowed;  // LB8: ZW SP* /
  } else if (prev == L::ZWJ) {
    kind = BreakKind::None;  // LB8a
    attach = c == L::CM || c == L::ZWJ;
  } else if ((c == L::CM || c == L::ZWJ) && !lb->spaces) {
    kind = BreakKind::None;  // LB9: X CM* behaves as X
    attach = true;
  } else {
    if (c == L::CM || c == L::ZWJ) c = L::AL;  // LB10
    L a = lb->base;
    u8 bits = lbx::kPairs.bits[(u32)a][(u32)c];
    bool prohibited = lb->spaces ? (bits & 2) : (bits & 1);
    if (!lb->spaces) {
      // LB20a: no break after a word-initial hyphen.
      if (lbx::is_any(a, L::HY) && lbx::is_any(c, L::AL, L::HL) &&
          lbx::is_any(lb->base_prev, L::BK, L::CR, L::LF, L::NL, L::SP, L::ZW, L::GL))
        prohibited = true;
      if (lb->base_prev == L::HL && lbx::is_any(a, L::HY, L::BA) && c != L::HL) prohibited = true;  // LB21a
      if (lbx::is_any(a, L::AL, L::HL, L::NU) && c == L::OP && !char_is_wide(cp)) prohibited = true;  // LB30
      if (a == L::CP && !lb->base_wide && lbx::is_any(c, L::AL, L::HL, L::NU)) prohibited = true;
      if (a == L::RI && c == L::RI && lb->ri_odd) prohibited = true;  // LB30a
    }
    if (lb->chromium) {
      // Chromium breaks after every space run, and uses its own table for printable ASCII pairs
      // (break-all still breaks between letters).
      if (lb->spaces && lb->last_cp == ' ') prohibited = false;
      else if (!lb->spaces && lbx::printable_ascii(lb->last_cp) && lbx::printable_ascii(cp))
        prohibited = !lbx::blink_ascii_break(lb->last_last_cp, lb->last_cp, cp) &&
                     (lb->mode != WordBreakMode::BreakAll || prohibited);
    }
    kind = prohibited ? BreakKind::None : BreakKind::Allowed;
  }

  if (fresh && (c == L::CM || c == L::ZWJ)) c = L::AL;  // LB10 at the start of a line
  if (c == L::SP) {
    lb->spaces = true;
  } else if (c == L::ZW) {
    lb->zw = true;
    lb->spaces = true;
  } else if (!attach) {
    bool spaced = lb->spaces || fresh;
    lb->ri_odd = c == L::RI && !(lb->base == L::RI && !spaced && lb->ri_odd);
    lb->base_prev = fresh ? L::BK : lb->spaces ? L::SP : lb->base;
    lb->base = c;
    lb->base_wide = char_is_wide(cp);
    lb->spaces = false;
    lb->zw = false;
  }
  lb->prev = c;
  lb->last_last_cp = lb->last_cp;
  lb->last_cp = cp;
  return kind;
}

}  // namespace iw::text
