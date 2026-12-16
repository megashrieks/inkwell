# `text/text_layout.h`

`text/text_layout.h` turns a UTF-8 string and styling parameters into shaped glyphs, wrapped lines, caret and selection geometry, bidirectional visual runs, and positioned glyph quads in `namespace iw::text` (with `TextLayout` defined in `namespace iw::ui` and aliased into `iw::text`). Public signatures share `u8`, `u16`, `u32`, `u64`, `i32`, `f32`, and `usize` from `base/core.h`; `V2`, `Rect`, `Color`, and `rgb` from `base/math.h`; `Array` and `Slice` from `base/array.h`; `Str` from `base/str.h`; `Direction` from `text/direction.h`; `ColorRun` from `text/color_run.h`; `FontCollection` from `text/fonts.h`; `GlyphAtlas` from `text/glyph_atlas.h`; `ui::Style`, `ui::FontFamily`, `ui::TextAlign`, `ui::TextTransform`, `ui::WhiteSpace`, `ui::WordBreak`, `ui::OverflowWrap`, `ui::TextOverflow`, `ui::TextBoxTrim`, and `ui::TextBoxEdge` from `ui/style.h`; and `gpu::DrawList` and `gpu::Texture` from `gpu/gpu.h`.

The pipeline splits width-independent work (white-space processing, text transform, shaping via `text/shape.h`, break analysis via `text/linebreak.h`, primary-face metrics, and intrinsic widths) from width-dependent line building (alignment, justification, UAX #9 visual run ordering, ellipsis truncation, line clamping, and box trimming). All coordinates and advances are in logical pixels; primary-face `ascent`, `descent`, and `line_gap` are each rounded to whole device pixels at `TextParams::scale` (normal line height equals their sum), and fixed `line_height` floors half-leading above the content area with the remainder below.

```cpp
struct TextParams {
  ui::FontFamily family = ui::FontFamily::Sans;
  u16 weight = 400;
  bool italic = false;
  bool tabular_nums = false;
  ui::TextBoxTrim box_trim : 2 = ui::TextBoxTrim::None;
  ui::TextBoxEdge box_edge : 1 = ui::TextBoxEdge::Text;
  f32 size = 16;
  f32 line_height = 0;
  f32 letter_spacing = 0;
  ui::TextAlign align = ui::TextAlign::Start;
  ui::TextTransform transform = ui::TextTransform::None;
  ui::WhiteSpace white_space = ui::WhiteSpace::Normal;
  ui::WordBreak word_break = ui::WordBreak::Normal;
  ui::OverflowWrap overflow_wrap = ui::OverflowWrap::Normal;
  ui::TextOverflow overflow = ui::TextOverflow::Clip;
  u8 line_clamp = 0;
  Direction direction = Direction::Ltr;
  f32 scale = 1;
};
```

Styling and layout inputs for a `TextLayout` in logical pixels, mirroring `ui::TextStyle` plus `box_trim` (2-bit, default `ui::TextBoxTrim::None`), `box_edge` (1-bit, default `ui::TextBoxEdge::Text`), `overflow` (`ui::TextOverflow::Clip`), `line_clamp` (`0` disables clamping), `direction` (`Direction::Ltr`, `Direction::Rtl`, or `Direction::Auto` resolving from the first strong character with LTR fallback), and `scale` (device pixels per logical pixel, default `1`).

`box_trim` trims the space above the first line (`Start`, `Both`) and/or below the last shown line (`End`, `Both`, respecting `line_clamp`) to the edges chosen by `box_edge`: `Text` cuts to primary-face `ascent` and `descent` (removing only half-leading), while `Cap` cuts to the primary face's device-pixel-rounded cap height above (falling back to `ascent` if absent) and the alphabetic baseline below. A start trim shifts every `TextLine::top` and `TextLine::baseline` upward so the first trimmed edge sits at `y = 0`. Fields partition into shaping-level properties (`family`, `weight`, `italic`, `tabular_nums`, `size`, `letter_spacing`, `transform`, `white_space`, `word_break`, `overflow_wrap`, `direction`) and line-level properties (`line_height`, `scale`, `align`, `overflow`, `line_clamp`, `box_trim`, `box_edge`); changing only line-level fields preserves existing shaping.

Example (`type_TextParams.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(FontCollection* fonts, const TextParams& p) {
  return text_metrics(fonts, p);
}
```

Passes a `FontCollection*` (or `nullptr` for `fonts_system()`) and `const TextParams&` directly into `text_metrics(fonts, p)` to compute device-pixel-rounded primary-face metrics in logical pixels without allocating or shaping a full `TextLayout`.

```cpp
TextParams text_params(const ui::Style& s, f32 scale = 1);
```

Extracts a `TextParams` from a computed `ui::Style` at device `scale` (default `1`), copying the typography fields from `s.text` (`family`, `weight`, `italic`, `tabular_nums`, `size`, `line_height`, `letter_spacing`, `align`, `transform`, `white_space`, `word_break`, `overflow_wrap`, `direction`) along with `s.text_overflow`, `s.line_clamp`, and `scale`. When `s.text_box_trim != ui::TextBoxTrim::None`, also copies `s.text_box_trim` into `box_trim` and `s.text.text_box_edge` into `box_edge` (leaving `box_edge` at its default when untrimmed, since the edge only affects trimmed boxes).

Example (`text_params.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const ui::Style& s) {
  return text_params(s);
}
```

Converts a computed `ui::Style` into a `TextParams` via `text_params(s)` at the default logical-to-device scale of `1`, ready to pass into `text_metrics`, `text_layout_set`, or `text_layout_splice` for measurement and wrapping.

```cpp
struct TextMetrics {
  f32 ascent = 0, descent = 0, line_gap = 0;
};
```

Logical-pixel vertical metrics (`ascent`, `descent`, and `line_gap`, all default `0`) of the primary face selected for a style, each rounded to whole device pixels at `TextParams::scale` and scaled back to logical pixels so inline box struts and `TextLayout` line boxes match identically.

Example (`type_TextMetrics.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextMetrics& value) { return value.line_gap; }
```

Reads `value.line_gap` from a `TextMetrics` result, representing the primary face's device-pixel-rounded inter-line gap in logical pixels alongside `ascent` and `descent` (whose sum is the normal line height).

```cpp
TextMetrics text_metrics(FontCollection* fonts, const TextParams& p);
```

Matches the primary face for `p` inside `fonts` (or `fonts_system()` when `fonts` is null) and returns its device-pixel-rounded `TextMetrics` in logical pixels using `p.scale > 0 ? p.scale : 1`. Returns `{0, 0, 0}` if no face matches.

Example: `type_TextParams.inc`, above.

```cpp
struct Caret {
  u32 index = 0;
  bool upstream = false;
};
```

Caret position in source-text UTF-8 byte coordinates: `index` (`0` default) is a grapheme cluster boundary byte offset, and `upstream` (`false` default) selects affinity to the preceding character when two visual positions share one byte offset (such as the end of a soft-wrapped line versus the start of the next line, or opposite sides of a bidirectional run boundary).

Example (`type_Caret.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t, Caret c) {
  return text_line_at(t, c);
}
```

Queries `text_line_at(t, c)` with a `Caret` value to resolve which visual line displays that byte offset and affinity, distinguishing soft-wrap line ends (`upstream = true`) from the following line's start (`upstream = false`).

```cpp
struct TextLine {
  u32 glyph_start = 0, glyph_end = 0;
  u32 content_end = 0;
  u32 char_start = 0, char_end = 0;
  f32 x = 0;
  f32 width = 0;
  f32 top = 0;
  f32 baseline = 0;
  f32 justify = 0;
  u32 ellipsis_at = 0xFFFFFFFF;
  bool hard_break = false;
  u8 para_level = 0;
  u8 run_level = 0;
  u32 run_start = 0, run_end = 0;
};
```

Per-line geometry produced by `text_layout`, in logical pixels relative to the layout's top-left corner. `glyph_start`..`glyph_end` spans all glyphs on the line (including trailing spaces and breaks), `content_end` excludes trailing hanging spaces and forced breaks, `char_start`..`char_end` spans shaped `TextChar` indices, `x` and `width` hold the aligned content origin and width, `top` and `baseline` locate the line box vertically, `justify` stores extra advance added per justification opportunity, `ellipsis_at` (`0xFFFFFFFF` when not truncated) marks the first glyph replaced by the ellipsis, `hard_break` marks a forced line break, `para_level` records the paragraph's resolved base bidi level, `run_level` stores the sole visual run's level when implicit, and `[run_start, run_end)` indexes visual runs via `text_visual_run` (empty for plain level-0 lines).

Example (`type_TextLine.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLine& value) { return value.glyph_end; }
```

Reads `value.glyph_end` from a laid-out `TextLine`, giving the exclusive end index into the layout's shaped glyph array (including trailing hanging spaces and any forced break glyph at the line end).

```cpp
enum TextCharFlags : u8 {
  CharCluster = 1, CharBreak = 2, CharHardBreak = 4, CharSpace = 8, CharNewline = 16, CharJustify = 32, CharRtlParagraph = 64
};
```

Bitmask flags (`u8`) stored in `TextChar::flags` after white-space processing and text transform: `CharCluster` (`1`, grapheme cluster boundary / caret stop), `CharBreak` (`2`, soft wrap opportunity before this character), `CharHardBreak` (`4`, forced line break before this character), `CharSpace` (`8`, space that hangs or collapses at a line end), `CharNewline` (`16`, forced break character that draws nothing), `CharJustify` (`32`, justification opportunity after this character), and `CharRtlParagraph` (`64`, character belongs to an odd-level RTL paragraph regardless of its local embedding level).

Example (`type_TextCharFlags.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

constexpr auto example = TextCharFlags::CharCluster;
```

References `TextCharFlags::CharCluster`, the bit flag marking characters that start a grapheme cluster and therefore serve as valid caret stops for `text_prev_caret`, `text_next_caret`, hit testing, and visual caret motion.

```cpp
struct TextChar {
  u32 cp : 24;
  u32 flags : 8;
  u32 src;
  TextChar() = default;
  constexpr TextChar(u32 c, u32 s, u8 f);
};
```

Eight-byte record representing one character after white-space processing and `ui::TextTransform`: `cp` (24-bit Unicode scalar value), `flags` (8-bit `TextCharFlags` bitmask), and `src` (source UTF-8 byte offset in the input string). Provides a default constructor and `constexpr TextChar(u32 c, u32 s, u8 f)`.

Example (`type_TextChar.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

u32 example(const TextChar& ch) { return ch.cp; }
```

Reads the 24-bit Unicode scalar value `ch.cp` from a post-processed `TextChar` entry, which reflects any white-space collapsing or case transformation applied before shaping while `ch.src` maps back to the original UTF-8 byte offset.

```cpp
struct TextSegment {
  u32 glyph_end;
  f32 width;
  f32 trailing;
  bool hard;
  bool tab;
};
```

Width-independent slice of glyphs between consecutive break opportunities used by line counting and wrapping: `glyph_end` (exclusive index into the glyph array; the segment starts at the preceding segment's end), `width` (content advance in logical pixels), `trailing` (advance of trailing hanging spaces), `hard` (true when followed by a forced break), and `tab` (true when the segment contains tabs whose advance depends on horizontal pen position).

Example (`type_TextSegment.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextSegment& value) { return value.glyph_end; }
```

Reads `value.glyph_end` from a `TextSegment`, giving the exclusive glyph boundary that separates consecutive breakable pieces (alongside `width`, `trailing`, `hard`, and `tab`) during fast line counting (`text_height`) and full line building (`text_layout`).

```cpp
struct TextLayout {
  TextLayout() = default;
  ~TextLayout();
};
```

Non-copyable, non-movable layout object (defined in `namespace iw::ui` and aliased into `iw::text`) holding copied UTF-8 input text, `TextParams`, width-independent shaping buffers (`chars`, `glyphs`, `faces`, `segments`, optional retained bidi and font-run metadata, lazily shaped ellipsis), width-dependent `lines`, two-slot `text_height` cache, and internal positioned-glyph draw cache. Its destructor releases all owned buffers; standalone instances are normally allocated via `text_layout_new` and freed via `text_layout_free`.

Example (`type_TextLayout.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::ui;

V2 example(const TextLayout* layout) { return text::text_size(layout); }
```

Takes a `const ui::TextLayout*` and forwards it to `text::text_size(layout)` to read the laid-out `{content_width, height}` vector in logical pixels, demonstrating that `ui::TextLayout` and `text::TextLayout` name the same type.

```cpp
TextLayout* text_layout_new(FontCollection* fonts = nullptr);
```

Heap-allocates a new `TextLayout` bound to `fonts` (default `nullptr`, which selects `fonts_system()`). The caller owns the returned pointer, populates it via `text_layout_set` or `text_layout_splice`, and must release it with `text_layout_free`.

Example (`text_layout_new.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return text_layout_new();
}
```

Allocates a standalone `TextLayout*` bound to the system `FontCollection` via `text_layout_new()`, ready to receive UTF-8 text and parameters through `text_layout_set` before intrinsic measurement, line layout, hit testing, or drawing.

```cpp
void text_layout_free(TextLayout* t);
```

Destroys and releases a `TextLayout` allocated by `text_layout_new` (or releases an internal pooled element layout back to its `LabelStore`, freeing a detached store once empty). Safe to call with `nullptr`.

Example (`text_layout_free.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(TextLayout* t) {
  return text_layout_free(t);
}
```

Releases a `TextLayout*` and all of its shaping arrays, line records, bidi metadata, ellipsis glyphs, and positioned-glyph cache via `text_layout_free(t)` once the owning element or caller no longer needs it.

```cpp
bool text_layout_set(TextLayout* t, Str text, const TextParams& p);
```

Copies `text` and `p` into `t` and clears any prior font runs. Returns `false` when already shaped with identical text, no prior font runs, and matching shaping and line parameters. When only line-level parameters (`line_height`, `scale`, `align`, `overflow`, `line_clamp`, `box_trim`, `box_edge`) changed, keeps existing shaping, refreshes line metrics if `line_height` or `scale` changed, invalidates cached lines and `text_height` slots, and returns `true`; otherwise marks shaping dirty and returns `true`.

Example (`text_layout_set.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(TextLayout* t, const TextParams& p) {
  return text_layout_set(t, "Notes", p);
}
```

Updates `t` with the literal string `"Notes"` and `TextParams` `p` via `text_layout_set(t, "Notes", p)`, returning `true` only when the text, parameters, or prior font-run state changed and parent layout should be dirtied.

```cpp
bool text_layout_set(TextLayout* t, Str text, const TextParams& p, Slice<const ColorRun> runs, u32 run_base = 0);
```

Overload accepting `Slice<const ColorRun> runs` with byte origin `run_base` (default `0`, clipped to `[0, text.len())`). Only font-affecting run fields (`weight`, `italic`, `family`, `position`) are extracted; each styled span shapes independently (no kerning or ligatures across span edges, break opportunities unchanged). Paint-only runs (`light`, `dark`, `oblique`, `underline`, `strike`, applied later via `TextDraw::color_runs`) shape identically to no runs and do not cause a change return when modified alone.

Example (`text_layout_set3.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(TextLayout* t, const TextParams& p) {
  const ColorRun bold[] = {{.from = 4, .to = 8, .weight = 700}};
  return text_layout_set(t, "Old deadline", p, {bold, 1});
}
```

Applies a single bold `ColorRun` covering bytes `[4, 8)` (`"dead"`) inside `"Old deadline"` via `text_layout_set(t, "Old deadline", p, {bold, 1})`, shaping that span with weight `700` while keeping the rest in `p`'s base font.

```cpp
inline bool text_layout_set(TextLayout* t, Str text, const ui::Style& s, f32 scale = 1);
```

Inline convenience overload calling `text_layout_set(t, text, text_params(s, scale))` so callers with a computed `ui::Style` and optional device `scale` (default `1`) can update a `TextLayout` in one call.

Example (`text_layout_set2.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(TextLayout* t, const ui::Style& s) {
  return text_layout_set(t, "Notes", s);
}
```

Updates `t` with `"Notes"` using parameters extracted from `ui::Style` `s` at the default device scale `1` via `text_layout_set(t, "Notes", s)`, returning `true` whenever text, shaping, or line-level parameters changed.

```cpp
bool text_layout_splice(TextLayout* t, u32 from, u32 to, Str text, const TextParams& p);
```

Incremental edit entry point reporting that UTF-8 byte range `[from, to)` of `t`'s previous text was replaced to form the full new string `text` with parameters `p`. When `t` is already shaped, shaping and line parameters match, `white_space` does not collapse, `transform == ui::TextTransform::None`, `[from, to)` is valid with `text.len() + (to - from) >= old_len`, there is no bidi state, and no `font_runs` are active, re-shapes only between the space before and the space after the edit and splices the rest; otherwise falls back to full `text_layout_set` (keeping existing font-run offsets untouched). Invalidates cached lines and positioned glyphs and returns `true` if the layout changed.

Example (`text_layout_splice.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(TextLayout* t, const TextParams& p) {
  return text_layout_splice(t, 1, 1, "Notes", p);
}
```

Notifies `t` that the empty byte range `[1, 1)` was replaced to produce `"Notes"` with parameters `p` via `text_layout_splice(t, 1, 1, "Notes", p)`, taking the local-word re-shaping fast path when eligible or falling back transparently to full shaping.

```cpp
f32 text_min_content(TextLayout* t);
```

Lazily shapes `t` if needed and returns its minimum intrinsic width in logical pixels: the widest unbreakable piece under `p.word_break` and `p.overflow_wrap` (or the widest grapheme cluster under `ui::OverflowWrap::Anywhere`).

Example (`text_min_content.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(TextLayout* t) {
  return text_min_content(t);
}
```

Queries `text_min_content(t)` to retrieve the narrowest logical width into which `t` can wrap without overflowing an unbreakable word or cluster, lazily shaping `t` on the first query after an edit.

```cpp
f32 text_max_content(TextLayout* t);
```

Lazily shapes `t` if needed and returns its maximum intrinsic width in logical pixels: the widest line produced without soft wraps, respecting explicit forced breaks and any configured `letter_spacing` or `white_space` rules.

Example (`text_max_content.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(TextLayout* t) {
  return text_max_content(t);
}
```

Queries `text_max_content(t)` to retrieve the logical width `t` occupies when laid out without soft wrapping, lazily shaping `t` if needed so parent containers can size shrink-to-fit text boxes.

```cpp
f32 text_height(TextLayout* t, f32 width);
```

Lazily shapes `t` if needed and returns the total laid-out height in logical pixels when wrapped at `width` (any negative `width` is normalized to `-1` for unwrapped measurement), applying `p.line_clamp` and any `p.box_trim`/`p.box_edge` trim (returning `0` when there are no lines). Reuses `t->lines.len` when valid at `width` or a two-slot width/line-count cache; on a miss counts lines without building `TextLine` structs before computing the full or trimmed height.

Example (`text_height.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(TextLayout* t) {
  return text_height(t, 1.f);
}
```

Measures `t`'s logical height when wrapped to `1.f` px via `text_height(t, 1.f)` without allocating or rebuilding `TextLine` structs, caching the resulting line count in `t`'s two-slot height cache.

```cpp
void text_layout(TextLayout* t, f32 width);
```

Lazily shapes `t` if needed and builds `t->lines` for `width` logical pixels (no-op when `lines_valid` and `t->width == width`). A negative `width` disables soft wrapping and aligns lines against the widest line. Clears any compact single-line state and positioned-glyph cache, applies alignment, justification, UAX #9 visual run reordering, ellipsis truncation, and `line_clamp`, and increments per-layout and thread-local line-build counters.

Example (`text_layout.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(TextLayout* t) {
  return text_layout(t, 1.f);
}
```

Materializes `t->lines` wrapped to `1.f` logical px via `text_layout(t, 1.f)` so subsequent calls to `text_size`, `text_hit`, `text_caret_rect`, `text_selection_rects`, `text_visual_run`, and `text_draw` operate on finalized line geometry.

```cpp
struct TextWork {
  u64 shapes = 0;
  u64 lines = 0;
  u64 bidi = 0;
  u64 font_spans = 0;
};
```

Thread-local cumulative counters tracking layout work across all `TextLayout` instances on the calling thread: `shapes` (full and spliced shapings), `lines` (line builds in `text_layout`), `bidi` (texts that ran UAX #9 level resolution; skipped for pure LTR text), and `font_spans` (spans shaped in a `ColorRun` font override). Callers take differences across frames for profiling and benchmarks.

Example (`type_TextWork.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextWork& value) { return value.shapes; }
```

Reads the cumulative `shapes` counter from a `TextWork` snapshot, typically diffed before and after an update or frame to measure how many text shapings occurred on the current thread.

```cpp
TextWork text_work();
```

Returns the calling thread's current cumulative `TextWork` snapshot (`shapes`, `lines`, `bidi`, and `font_spans`). Counters only increase over the thread's lifetime, require no synchronization, and are intended to be diffed across intervals.

Example (`text_work.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return text_work();
}
```

Captures the calling thread's cumulative `TextWork` counters via `text_work()`, allowing callers to subtract an earlier snapshot and verify how many shaping, line-build, bidi, or font-span operations a test or frame performed.

```cpp
V2 text_size(const TextLayout* t);
```

Returns `{content_width, height}` in logical pixels after `text_layout`, where `content_width` is the widest laid-out line and `height` is `lines.len * line_height` when untrimmed, or the trimmed distance from the top edge to the last shown line's bottom edge when `p.box_trim != ui::TextBoxTrim::None` (`0` when `lines` is empty).

Example (`text_size.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t) {
  return text_size(t);
}
```

Reads the laid-out logical bounding size `{width, height}` of `t` via `text_size(t)` after `text_layout` has built `t->lines`, giving the widest line width and total stacked line-box height (less any active `box_trim`).

```cpp
f32 text_first_baseline(const TextLayout* t);
```

Returns the first line's baseline distance in logical pixels from the top of the layout box (`half_leading + ascent`, shifted upward by any start trim from `p.box_trim`/`p.box_edge`), even when `lines` is empty (`0` before metrics are shaped).

Example (`text_first_baseline.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t) {
  return text_first_baseline(t);
}
```

Queries `text_first_baseline(t)` to obtain the logical y offset from the top of `t` to the first line's alphabetic baseline, used for baseline alignment with sibling inline boxes or form controls.

```cpp
f32 text_last_baseline(const TextLayout* t);
```

Returns the last line's baseline distance in logical pixels from the top of the layout box (`lines.last().baseline`, already shifted by any start trim), falling back to `text_first_baseline(t)` when `lines` is empty.

Example (`text_last_baseline.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t) {
  return text_last_baseline(t);
}
```

Queries `text_last_baseline(t)` to obtain the logical y offset from the top of `t` to the final line's baseline, used by multi-line containers that align by last baseline.

```cpp
Caret text_hit(const TextLayout* t, V2 p);
```

Hit-tests point `p` (logical pixels relative to `t`'s top-left corner) against laid-out lines and returns the nearest `Caret`. Returns `{0, false}` when `lines` is empty. Clamps `(p.y - lines[0].top) / line_height` to `[0, lines.len - 1]` (accounting for any start-trim offset), delegates bidi lines (`run_end > run_start`) to visual run hit testing, and on plain lines picks the closest grapheme cluster stop with `upstream = true` at a soft-wrapped line's `char_end`.

Example (`text_hit.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t, V2 p) {
  return text_hit(t, p);
}
```

Maps pointer position `p` (relative to `t`'s top-left corner in logical pixels) to the nearest `Caret` byte offset and affinity via `text_hit(t, p)` after `text_layout` has populated `t->lines`.

```cpp
Rect text_caret_rect(const TextLayout* t, Caret c);
```

Returns a zero-width `Rect` `{x, baseline - ascent, x, baseline + descent}` in logical pixels locating `c` (snapped to a grapheme cluster boundary), letting the caller choose caret stroke thickness. For empty layouts (`lines` empty), returns `{empty_caret_x, top, empty_caret_x, top + ascent + descent}` positioned according to alignment and paragraph direction, where `top` is `half_leading` shifted upward by any active start trim. In bidirectional text, `c.upstream` selects the trailing edge of the preceding character versus the leading edge of the following character.

Example (`text_caret_rect.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t, Caret c) {
  return text_caret_rect(t, c);
}
```

Computes the zero-width vertical caret `Rect` for `Caret` `c` inside `t` via `text_caret_rect(t, c)`, providing the x coordinate and `[baseline - ascent, baseline + descent]` span to stroke or scroll into view.

```cpp
void text_selection_rects(const TextLayout* t, u32 from, u32 to, Array<Rect>* out);
```

Appends line-box-height highlight `Rect`s (`[l.top, l.top + line_height]`) for source UTF-8 byte range `[from, to)` into `out`. No-op when `to <= from` or `lines` is empty. Bidirectional lines may emit multiple disjoint rects per line; ranges crossing a line's `ellipsis_at` stop before the ellipsis; ranges crossing an unellipsized forced break extend by `space_advance` to highlight the line break.

Example (`text_selection_rects.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t, Array<Rect>* out) {
  return text_selection_rects(t, 1, 1, out);
}
```

Appends selection highlight rectangles for the byte range `[1, 1)` into `out` via `text_selection_rects(t, 1, 1, out)` (an empty range is a no-op; pass `from < to` to collect one or more rects per intersected line).

```cpp
u32 text_prev_caret(const TextLayout* t, u32 index);
```

Binary-searches `t->chars` by `src` and walks backward to return the source UTF-8 byte offset of the previous `CharCluster` caret stop strictly before `index`, clamping to `0` at or before the first cluster.

Example (`text_prev_caret.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t) {
  return text_prev_caret(t, 0);
}
```

Queries `text_prev_caret(t, 0)` to find the grapheme cluster boundary preceding byte offset `0`, returning `0` at the start of the text and stepping cleanly over multi-byte UTF-8 and combining sequences elsewhere.

```cpp
u32 text_next_caret(const TextLayout* t, u32 index);
```

Binary-searches `t->chars` by `src` and walks forward to return the source UTF-8 byte offset of the next `CharCluster` caret stop strictly after `index`, clamping to `(u32)t->text.len()` when no later cluster exists.

Example (`text_next_caret.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t) {
  return text_next_caret(t, 0);
}
```

Queries `text_next_caret(t, 0)` to advance from byte offset `0` to the next grapheme cluster boundary in `t`'s source text, clamping cleanly to the string's byte length at or past the final cluster.

```cpp
u32 text_line_at(const TextLayout* t, Caret c);
```

Returns the 0-based index of the `TextLine` displaying `Caret` `c`, honoring `c.upstream` at soft-wrap boundaries so an upstream caret stays on the earlier line while a downstream caret at the same byte offset moves to the next line. Returns `0` when `lines` is empty.

Example: `type_Caret.inc`, above.

```cpp
Caret text_line_start(const TextLayout* t, u32 line);
```

Returns `{src_of(lines[line].char_start), false}`, the logical start `Caret` of `line` with downstream affinity (pointing at the first shaped character's source UTF-8 byte offset on that line). Returns `{0, false}` when `line >= lines.len`.

Example (`text_line_start.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t) {
  return text_line_start(t, 1);
}
```

Queries `text_line_start(t, 1)` to obtain the logical first `Caret` on line index `1` (with `upstream = false`), safely returning `{0, false}` if the layout has fewer than two lines.

```cpp
Caret text_line_end(const TextLayout* t, u32 line);
```

Returns the logical end `Caret` of `line`: immediately before the newline character (`upstream = false`) when `hard_break` is set, at `char_end` with `upstream = true` on soft-wrapped non-final lines, and at `{text.len(), false}` on the last line or when `line >= lines.len`.

Example (`text_line_end.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t) {
  return text_line_end(t, 1);
}
```

Queries `text_line_end(t, 1)` to obtain the logical last `Caret` on line index `1`, distinguishing forced-break endings (`upstream = false`), soft-wrapped endings (`upstream = true`), and out-of-range lines (`{text.len(), false}`).

```cpp
usize text_layout_bytes(const TextLayout* t);
```

Returns the total heap and inline byte footprint held by `t`: `sizeof(TextLayout)` plus its positioned-glyph draw cache, `text` capacity, shaping storage (packed `block_size` or the four separate array capacities), `lines` capacity, optional retained `bidi` and `font_runs` structures, and `ellipsis_bytes`.

Example (`text_layout_bytes.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t) {
  return text_layout_bytes(t);
}
```

Measures the total memory footprint owned by `t` in bytes via `text_layout_bytes(t)`, combining shaping storage, laid-out lines, bidi/font-run metadata, ellipsis glyphs, and any active positioned-glyph cache for memory budgets or diagnostics.

```cpp
f32 const kFromFont;
```

Sentinel constant (`-1e30f`) accepted by `TextDraw::decoration_thickness` and `TextDraw::underline_offset` to request metrics from the primary face's `post` table (`underline_thickness` when positive and `underline_position` when non-zero) rather than automatic or explicit logical-pixel overrides.

Example (`kFromFont.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example() { return kFromFont; }
```

Returns the `kFromFont` sentinel (`-1e30f`), which callers assign to `TextDraw::decoration_thickness` or `TextDraw::underline_offset` so `text_draw` reads underline thickness or baseline offset directly from the primary font's metrics table instead of using auto defaults.

```cpp
struct TextSpan {
  u32 from = 0, to = 0;
  Color color;
};
```

Caller-owned source byte range `[from, to)` (default `0, 0`) paired with a `Color` override for drawing highlighted text (such as selection foregrounds). Matching glyphs take the first matching span's color; decorations retain `TextDraw::decoration_color` (or `TextDraw::color`).

Example (`type_TextSpan.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextSpan& value) { return value.to; }
```

Reads the exclusive end byte offset `value.to` of a `TextSpan`, which pairs a `[from, to)` source UTF-8 byte range with a foreground `Color` override supplied to `text_draw` through `TextDraw::spans`.

```cpp
struct TextDraw {
  V2 origin;
  f32 scale = 1;
  Color color = rgb(0x000000);
  Rect clip = {-1e30f, -1e30f, 1e30f, 1e30f};
  u8 decorations = 0;
  Color decoration_color;
  f32 decoration_thickness = 0;
  f32 underline_offset = 0;
  Slice<const TextSpan> spans;
  Slice<const ColorRun> color_runs;
  u32 run_base = 0;
  bool dark_runs = false;
  f32 run_opacity = 1;
};
```

Parameters for `text_draw`: `origin` (top-left of layout box in logical px), `scale` (device px per logical px, default `1`), `color` (default `rgb(0x000000)`), `clip` (logical-px culling rect, default `{-1e30f, -1e30f, 1e30f, 1e30f}`), `decorations` (`ui::DecorationLine` bitmask, default `0`), `decoration_color` (alpha `0` falls back to `color`), `decoration_thickness` (`0` = auto `size / 10`, `kFromFont` = font `post` thickness, positive = explicit logical px, always `>= 1` device px), `underline_offset` (`0` = auto `max(1 device px, ceil(thickness / 2))` below baseline, `kFromFont` = font `post` position, otherwise explicit logical px), `spans` (first matching `TextSpan` overrides glyph color), `color_runs` (rich foreground/oblique/underline/strike runs offset by `run_base`), `dark_runs` (selects `ColorRun::dark` when its alpha is non-zero, else `light`), and `run_opacity` (alpha multiplier `0..1` for runs that supply their own color, default `1`).

```cpp
void text_draw_style(const ui::Style& s, TextDraw* d);
```

Copies `color`, `decoration_lines` (into `d->decorations`), `decoration_color`, `decoration_thickness`, and `underline_offset` from `s.text` into `*d`, leaving geometric and run fields (`origin`, `scale`, `clip`, `spans`, `color_runs`, `run_base`, `dark_runs`, and `run_opacity`) untouched.

Example (`type_TextDraw.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const ui::Style& s, TextDraw* d) {
  return text_draw_style(s, d);
}
```

Populates `*d`'s foreground color and text-decoration fields from a computed `ui::Style` `s` via `text_draw_style(s, d)` while preserving any caller-configured `origin`, `scale`, `clip`, selection `spans`, or `color_runs` already set on `*d`.

```cpp
bool text_draw(const TextLayout* t, gpu::DrawList* dl, GlyphAtlas* atlas, gpu::Texture texture, const TextDraw& d);
```

Emits glyph quads (grayscale via `texture` and color/emoji glyphs via `atlas`'s color atlas) and whole-device-pixel solid decoration rectangles into `dl` for lines intersecting `d.clip`. Returns `!atlas->redraw` immediately if `!t->lines_valid`. Plain draws (no `color_runs` or `spans`) lazily admit a positioned-glyph cache after consecutive logical frames at the exact same `origin.x`, sharing geometry across two luminance buckets without breaking on isolated narrower damage clips and trimming >2x slack after 120 frames to at most 25% slack; caller-owned `spans` and `color_runs` (including per-run underlines and strikes) are always read fresh. Returns `false` when `atlas->redraw` indicates an in-frame eviction requiring the caller to rebuild the frame.

Example (`text_draw.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

auto example(const TextLayout* t, gpu::DrawList* dl, GlyphAtlas* atlas, gpu::Texture texture, const TextDraw& d) {
  return text_draw(t, dl, atlas, texture, d);
}
```

Emits `t`'s laid-out lines and decorations into `gpu::DrawList` `dl` via `text_draw(t, dl, atlas, texture, d)`, returning `false` if the `GlyphAtlas` evicted earlier glyphs this frame and the caller must redraw.

```cpp
struct TextRun {
  u32 glyph_start = 0, glyph_end = 0;
  f32 x = 0;
  f32 width = 0;
  u8 level = 0;
};
```

One visual glyph run of uniform bidi level on a `TextLine`: logical glyph range `[glyph_start, glyph_end)`, left edge `x` relative to the layout box in logical pixels, `width`, and resolved UAX #9 `level` (after rule L1; odd levels draw and step right to left from `glyph_end - 1` down to `glyph_start`).

```cpp
TextRun text_visual_run(const TextLayout* t, const TextLine& line, u32 i);
```

Returns the `i`-th visual `TextRun` on `line` for `i` in `[line.run_start, line.run_end)`. When `i > 0`, returns `t->bidi->runs[i - 1]`; when `i == 0`, synthesizes the sole implicit run from `line`'s fields (adjusting `width` and `x` for `ellipsis_at`, trailing hanging spaces, or `justify`).

Example (`visual_run.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

f32 example(const TextLayout* layout, const TextLine& line, u32 run) {
  return text_visual_run(layout, line, run).width;
}
```

Fetches visual run index `run` on `line` via `text_visual_run(layout, line, run)` and returns its logical `width`, following the `[line.run_start, line.run_end)` left-to-right visual iteration contract for both implicit and retained bidi runs.

```cpp
bool text_move_visual(const TextLayout* t, Caret c, i32 dir, Caret* out);
```

Moves `Caret` `c` one grapheme cluster visually left (`dir < 0`) or right (`dir > 0`) on screen and writes the destination to `*out`. Returns `false` (leaving `*out` unchanged) when `lines` is empty, `dir == 0`, or moving past the outer edge of the first or last line. On level-0 lines steps via `text_prev_caret`/`text_next_caret` (entering an adjacent bidi line at its near edge via `text_line_edge`); on bidi lines steps across the neighboring visual cluster and crosses into the adjacent line in logical order for that direction.

```cpp
Caret text_line_edge(const TextLayout* t, u32 line, bool right);
```

Returns the `Caret` at the visual left (`right = false`) or visual right (`right = true`) edge of `line`, skipping `CharNewline` clusters on bidi lines. When `line >= lines.len`, returns `{right != text_rtl(t) ? text.len() : 0, false}`.

Example (`move_caret.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

Caret example(const TextLayout* layout, u32 line) {
  Caret left = text_line_edge(layout, line, false), next;
  return text_move_visual(layout, left, 1, &next) ? next : left;
}
```

Starts at the visual left edge of `line` with `text_line_edge(layout, line, false)` and steps one visual grapheme cluster to the right with `text_move_visual(layout, left, 1, &next)`, falling back to `left` if already at the layout's outer edge.

```cpp
inline bool text_rtl(const TextLayout* t);
```

Inline helper returning `t->para_level & 1`, which is `true` when the layout's first paragraph has an odd (right-to-left) resolved base bidi level; subsequent preserved paragraphs carry their own `TextLine::para_level`.

```cpp
u8 text_level(const TextLayout* t, u32 ch);
```

Returns the resolved UAX #9 embedding level for shaped character index `ch` (before line-specific whitespace resets): `t->bidi->levels[ch]` when mixed levels were retained in `t->bidi`, otherwise `t->uniform_level` (even = LTR, odd = RTL).

Example (`direction.inc`):

```cpp
#include "text/text_layout.h"

using namespace iw;
using namespace iw::text;

bool example(const TextLayout* layout, u32 character) {
  return bool(text_level(layout, character) & 1) != text_rtl(layout);
}
```

Compares the parity of `text_level(layout, character)` against `text_rtl(layout)` to test whether `character` runs counter to the first paragraph's base direction (for example an embedded LTR run inside an RTL paragraph, or vice versa).
