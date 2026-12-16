#pragma once
// Line break opportunities: a UAX #14 subset (rules LB2 to LB31 without the Brahmic aksara rule
// LB28a, the quotation refinements LB15a/b and LB19a, and with LB25 for numbers reduced to its
// pair form), with the CSS controls that change opportunities rather than line filling:
//   word-break: break-all treats letters and digits like ideographs (breaks inside words),
//               keep-all treats ideographs and Hangul like letters (breaks at spaces only).
//   line-break: normal (CSS default) lets small kana (class CJ) start a line.
// Chromium compatibility (on by default, as browsers lay text out): like Blink, a break is allowed
// after every space run whatever follows, and two adjacent printable ASCII characters use Blink's
// table instead of UAX #14 (breaks after '-' and '?', before opening brackets after punctuation,
// not after '/'), so "and/or" stays whole as in Chromium.
// White-space handling, overflow-wrap and the fitting itself are text_layout's job.
#include "text/unicode.h"

namespace iw::text {

enum class BreakKind : u8 {
  None,       // no break before this code point
  Allowed,    // a soft break opportunity
  Mandatory,  // a hard break (after BK, LF, CR, NL)
};

enum class WordBreakMode : u8 { Normal, BreakAll, KeepAll };  // values match ui::WordBreak

// Streaming state: feed code points in order and get the opportunity before each.
struct LineBreaker {
  WordBreakMode mode = WordBreakMode::Normal;
  LineBreak base = LineBreak::BK;      // class before the spaces (marks attached to their base)
  LineBreak base_prev = LineBreak::BK; // the class before base (LB21a)
  LineBreak prev = LineBreak::BK;      // class of the previous code point
  bool started = false;
  bool spaces = false;   // spaces since base
  bool zw = false;       // a zero width space started the spaces (LB8)
  bool base_wide = false;  // base is East Asian wide (LB30 applies to narrow brackets only)
  bool ri_odd = false;   // an odd number of regional indicators precede (LB30a)
  bool chromium = true;  // Blink's space and ASCII rules (see above)
  u32 last_cp = 0, last_last_cp = 0;  // the previous two code points
};

inline void linebreak_init(LineBreaker* lb, WordBreakMode mode, bool chromium = true) {
  *lb = {};
  lb->mode = mode;
  lb->chromium = chromium;
}

// The break opportunity before cp. The first code point of a text never breaks (LB2).
BreakKind linebreak_step(LineBreaker* lb, u32 cp);

}  // namespace iw::text
