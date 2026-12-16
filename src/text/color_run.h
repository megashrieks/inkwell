#pragma once
#include "base/base.h"

namespace iw::text {
// The family a run's glyphs use: the element's, or a theme role resolved like the font-sans,
// font-serif and font-mono classes (the theme's --font-sans, --font-serif and --font-mono).
enum class RunFamily : u32 { Element, Sans, Serif, Mono };
// Sub and Super draw the run smaller, below or above the baseline.
enum class RunPosition : u32 { Baseline, Sub, Super };
// ColorRun::weight: one bolder step from the element's weight, as CSS bolder (400 gives 700, 600
// gives 900).
constexpr u32 kRunBolder = 1023;

// A run of text style: nonoverlapping, nonempty UTF-8 byte ranges, sorted by start. Gaps use the
// element's color and font.
// Paint fields (the colors, oblique, underline, strike) never change advances or line breaks: a
// change to them only repaints. Font fields (weight, italic, family, position) shape the run with
// another face or size, and a change to them lays the text out again. A field left at zero keeps
// the element's value, so a font-only run draws in the element's color.
// Underline and strike draw like the element's underline and line-through (its thickness and
// underline offset, at its font's position, so a line runs on unbroken into a code span), in the
// run's color, else the element's decoration color.
//   // "Use printf for H2O, not the old deadline"
//   const text::ColorRun runs[] = {
//       {.from = 4, .to = 10, .family = text::RunFamily::Mono},       // printf: the theme's code font
//       {.from = 16, .to = 17, .position = text::RunPosition::Sub},   // the 2 in H2O
//       {.from = 20, .to = 23, .weight = 700},                        // "not": bold
//       {.from = 28, .to = 40, .light = rgb(0x808080), .strike = 1},  // "old deadline": gray, struck through
//   };
//   txt("text-base", "Use printf for H2O, not the old deadline", {runs, IW_COUNT(runs)});
// Cost: 20 bytes per run; a Text whose runs only paint lays out like one without runs. A line is
// one rect per stretch of one color on a text line; a Text whose runs set no line skips that work.
struct ColorRun {
  u32 from, to;
  // A transparent light color draws the element's color; a transparent dark override uses the
  // light color in both modes.
  Color light, dark;
  u32 oblique : 1 = 0;    // slant the glyph without changing source offsets, advances or line breaks
  u32 underline : 1 = 0;  // a line under the run
  u32 strike : 1 = 0;     // a line through the run
  u32 italic : 1 = 0;     // the italic face of the run's family
  RunPosition position : 2 = RunPosition::Baseline;
  RunFamily family : 2 = RunFamily::Element;
  u32 weight : 10 = 0;    // 0: the element's; 1..1000; kRunBolder
  u32 reserved : 14 = 0;  // leave at zero
};
static_assert(sizeof(ColorRun) == 20);

namespace detail {
// The fields of a run that change its shaping, packed; 0 for a run that only paints.
inline u32 run_font(const ColorRun& r) {
  return r.weight | r.italic << 10 | (u32)r.family << 11 | (u32)r.position << 13;
}
// The run changes how its glyphs draw: a visible color, a slant or a line.
inline bool run_paints(const ColorRun& r) { return r.light.a || r.dark.a || r.oblique || r.underline || r.strike; }
// The next range of bytes with one font from runs[*i] on: touching runs with an equal font merge.
// Returns that font, 0 past the last one.
inline u32 next_run_font(Slice<const ColorRun> runs, usize* i, u32* from, u32* to) {
  while (*i < runs.len && !run_font(runs[*i])) ++*i;
  if (*i == runs.len) return 0;
  u32 font = run_font(runs[*i]);
  *from = runs[*i].from;
  *to = runs[(*i)++].to;
  while (*i < runs.len && runs[*i].from == *to && run_font(runs[*i]) == font) *to = runs[(*i)++].to;
  return font;
}
// Both lists give every byte the same font: they lay out alike, whatever their colors. O(runs).
inline bool same_run_fonts(Slice<const ColorRun> a, Slice<const ColorRun> b) {
  usize i = 0, j = 0;
  for (;;) {
    u32 a0 = 0, a1 = 0, b0 = 0, b1 = 0;
    u32 fa = next_run_font(a, &i, &a0, &a1), fb = next_run_font(b, &j, &b0, &b1);
    if (fa != fb || a0 != b0 || a1 != b1) return false;
    if (!fa) return true;
  }
}
}  // namespace detail
}  // namespace iw::text
