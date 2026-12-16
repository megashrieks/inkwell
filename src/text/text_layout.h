#pragma once
// Text layout: a string and a style laid out into lines of positioned glyphs. This is the
// TextLayout that ui/dom.h forward-declares (Element::text_layout): one per Text element, owned by
// whoever creates it (text_layout_new / text_layout_free).
//
// Pipeline, all in logical px (CSS px): white-space processing (collapsing, segment breaks, tabs),
// text-transform, shaping (text/shape.h) and break opportunities (text/linebreak.h) depend only on
// the text and the font style and are kept until either changes; lines depend on the width and are
// rebuilt only when the width (or a line-level property) changes. Measurement for the layout
// module: min-content and max-content widths are computed with the shaping, height for a width
// counts lines without building them (the last two widths are cached).
//
// Line boxes follow Chromium: ascent, descent and line gap of the primary face rounded to whole
// device px each (TextParams::scale; normal line height is their sum), the half-leading of a fixed
// line-height is floored above the text and the rest goes below, every line is line-height tall.
// text-box-trim cuts the first line box's top and the last shown line box's bottom to the ascent
// and descent, or to the cap height and the baseline (TextParams::box_trim, box_edge).
// Alignment: start/left, center, right/end, justify (spaces, and ideographs on lines without
// spaces; not on the last line or before a forced break). Truncation: text-overflow ellipsis on
// overflowing lines, line clamp keeps N lines and ends the last with U+2026 (from the face, else
// "..."). Drawing places decorations like Chromium too (solid lines; other styles draw solid).
//
// Carets are byte offsets into the source text, at grapheme cluster boundaries. Affinity decides
// which line an offset at a soft wrap belongs to: upstream draws it at the end of the first line.
#include "gpu/gpu.h"
#include "text/color_run.h"
#include "text/glyph_atlas.h"
#include "text/shape.h"
#include "ui/style.h"

namespace iw::text {

namespace detail {
constexpr f32 kFitEpsilon = 1.0f / 128;  // allowance for summed advances, in logical px
}
namespace label_internal { struct LabelStore; }

// What a layout reads from the style. Values follow ui::TextStyle (logical px).
struct TextParams {
  ui::FontFamily family = ui::FontFamily::Sans;
  u16 weight = 400;
  bool italic = false;
  bool tabular_nums = false;
  // text-box-trim and text-box-edge (ui/style.h): the first line box's top and the last shown
  // one's bottom move to the edge; line tops and baselines move up by the start trim. A TextBlock
  // would trim each paragraph, so text inputs lay out untrimmed. Both in byte 6: as bytes 6 and 7,
  // text_params' 4 flag stores (bytes 4 to 7) became one vector store, built with 3 pinsrb.
  ui::TextBoxTrim box_trim : 2 = ui::TextBoxTrim::None;
  ui::TextBoxEdge box_edge : 1 = ui::TextBoxEdge::Text;
  f32 size = 16;
  f32 line_height = 0;  // px, 0 = normal (from the font)
  f32 letter_spacing = 0;
  ui::TextAlign align = ui::TextAlign::Start;
  ui::TextTransform transform = ui::TextTransform::None;
  ui::WhiteSpace white_space = ui::WhiteSpace::Normal;
  ui::WordBreak word_break = ui::WordBreak::Normal;
  ui::OverflowWrap overflow_wrap = ui::OverflowWrap::Normal;
  ui::TextOverflow overflow = ui::TextOverflow::Clip;
  u8 line_clamp = 0;  // 0 = none
  // Base direction (UAX #9 paragraph level): ltr, rtl, or auto (the first strong character's,
  // ltr without one). Start and end alignment follow it.
  Direction direction = Direction::Ltr;
  // Device px per logical px. Like Chromium, line boxes round the font's ascent, descent and line
  // gap (and the half-leading) in device px, so line heights and baselines depend on it.
  f32 scale = 1;
};

// The layout inputs of a computed style, for a device scale.
TextParams text_params(const ui::Style& s, f32 scale = 1);

// Metrics of the primary face of a style (the face fonts_match picks), as TextLayout's line boxes
// use them: logical px, each rounded in device px like Chromium. Layout's strut
// (ui::LayoutContext::font_metrics) and the content area of inline boxes.
struct TextMetrics {
  f32 ascent = 0, descent = 0, line_gap = 0;
};
// fonts: null for fonts_system().
TextMetrics text_metrics(FontCollection* fonts, const TextParams& p);

// Caret position: a byte offset of the text (a grapheme cluster boundary) and its affinity: the
// character the caret sticks to where the two sides of the offset are apart on screen.
struct Caret {
  u32 index = 0;
  // The character before the offset rather than the one after it: at a soft wrap, the end of the
  // earlier line rather than the start of the next; at the boundary of two runs of different
  // directions, the edge of the run before the offset.
  bool upstream = false;
};

// A run of glyphs of one bidi level on a line, in visual order (TextLine::run_start, run_end).
struct TextRun {
  u32 glyph_start = 0, glyph_end = 0;  // logical glyph range
  f32 x = 0;      // left edge, relative to the layout
  f32 width = 0;
  u8 level = 0;   // UAX #9 level after rule L1: odd runs are right to left (drawn from the last glyph)
};

// Per line results, logical px relative to the layout's top-left corner.
struct TextLine {
  u32 glyph_start = 0, glyph_end = 0;  // glyphs of the line (trailing spaces and the break included)
  u32 content_end = 0;                 // glyph_end without the trailing hanging spaces and the break
  u32 char_start = 0, char_end = 0;    // characters of the line
  f32 x = 0;       // alignment offset of the first glyph (bidi lines: of the content, see run_start)
  f32 width = 0;   // content width (hanging and collapsed trailing spaces excluded)
  f32 top = 0;     // line box top
  f32 baseline = 0;
  f32 justify = 0;     // extra advance after each justification opportunity
  u32 ellipsis_at = 0xFFFFFFFF;  // glyphs from here on are replaced by the ellipsis
  bool hard_break = false;      // the line ends with a forced break
  u8 para_level = 0;  // resolved independently across preserved paragraph breaks
  u8 run_level = 0;  // sole visual run's level when its geometry is implicit
  // Pass each index in [run_start, run_end) to text_visual_run, from left to right.
  // Empty for the usual level-zero line laid out from glyph_start at x.
  u32 run_start = 0, run_end = 0;
};

// A character after white-space processing and text-transform.
enum TextCharFlags : u8 {
  CharCluster = 1,     // a grapheme cluster starts here (caret stop)
  CharBreak = 2,       // a soft wrap opportunity before this character
  CharHardBreak = 4,   // a forced break before this character
  CharSpace = 8,       // a space that hangs or collapses at the end of a line
  CharNewline = 16,    // a forced break character (drawn as nothing)
  CharJustify = 32,    // a justification opportunity after this character
  CharRtlParagraph = 64,  // odd base level, independent of this character's embedding level
};
struct TextChar {
  u32 cp : 24;
  u32 flags : 8;  // TextCharFlags
  u32 src;        // byte offset of the source character
  TextChar() = default;
  constexpr TextChar(u32 c, u32 s, u8 f) : cp(c), flags(f), src(s) {}
};
static_assert(sizeof(TextChar) == 8);

// Glyphs between two break opportunities: content, then the spaces that hang at a line end.
struct TextSegment {
  u32 glyph_end;   // exclusive (the segment starts at the previous one's end)
  f32 width;       // content advance
  f32 trailing;    // advance of the trailing hanging spaces
  bool hard;       // a forced break follows
  bool tab;        // contains tabs: its width depends on its position
};

}  // namespace iw::text

namespace iw::ui {

struct TextLayout {
  text::label_internal::LabelStore* label_store = nullptr;  // internal: element-owned layout
  text::FontCollection* fonts = nullptr;
  // Inputs.
  String text;
  text::TextParams params;
  bool shaped : 1 = false;
  bool label_block_on_heap : 1 = false;  // sticky after a pooled label outgrows or unpacks its first block
  bool has_tabs : 1 = false;
  bool lines_valid : 1 = false;  // width dependent
  bool count_next : 1 = false;   // the height for width slot to fill next
  u8 run_slot = 64;
  u8 para_level = 0, uniform_level = 0;
  u32 compact_content_end = ~0u;  // fitting label's last non-hanging glyph (exclusive), or no compact line
  // Width independent: characters after white-space processing and transform, glyphs, faces,
  // segments between break opportunities, line metrics and intrinsic widths. A shaping keeps the
  // four arrays in one block (`block`; pooled for the initial shaping of short UI labels); an edit
  // (text_layout_splice) gives them buffers of their own, kept from then on (a full shaping copies
  // into them, so clearing a field and typing again allocates nothing).
  u8* block = nullptr;
  usize block_size = 0;
  Array<text::TextChar> chars;
  Array<text::Glyph> glyphs;
  Array<text::FaceRef> faces;
  Array<text::TextSegment> segments;
  f32 ascent = 0, descent = 0, line_gap = 0;  // primary face, rounded in device px like Chromium
  f32 line_height = 0;                        // line box height
  f32 half_leading = 0;                       // line top to the top of the content area
  f32 min_content = 0, max_content = 0;
  f32 space_advance = 0;  // primary face, px: tab stops (8 spaces), selected line breaks
  // Only mixed levels or mixed visual runs require retained bidi storage.
  struct BidiData;
  BidiData* bidi = nullptr;
  // The font fields of the runs (text_layout_set with runs) by byte range of text; null when no run
  // sets one.
  struct FontRuns;
  FontRuns* font_runs = nullptr;
  // Ellipsis (shaped on first need): U+2026 or three periods. Only a face absent from the label
  // needs extra storage: its FaceRef follows the three glyphs, leaving the packed label intact.
  text::Glyph* ellipsis = nullptr;
  u16 ellipsis_count = 0;  // 0: not shaped yet
  u16 ellipsis_bytes = 0;  // capacity, including the optional FaceRef
  f32 ellipsis_width = 0;
  // Drawing (text_draw, internal): a PositionedGlyphCache*, or while none is admitted, a tagged
  // probe of the last plain draw (see text/positioned_glyph_cache.h). Freed with the layout.
  mutable u64 positioned = 0;
  // Width dependent.
  Array<text::TextLine> lines;
  f32 width = 0;  // the width the lines were built for (negative: unconstrained)
  f32 content_width = 0;  // widest line
  u32 total_lines = 0;     // lines before clamping
  // Height for width cache.
  f32 count_width[2] = {-2, -2};  // the widths counted (-1: unwrapped, -2: empty slot)
  u32 count_lines[2] = {};
  // Stats (tests, benchmarks): full shapings, incremental ones (text_layout_splice), line builds.
  u32 shapes = 0, splices = 0, layouts = 0;

  // The arrays may view the block: neither copies nor moves (text_layout_new / text_layout_free,
  // or a local that the destructor releases).
  TextLayout() = default;
  ~TextLayout();
  TextLayout(const TextLayout&) = delete;
  TextLayout& operator=(const TextLayout&) = delete;
};
static_assert(sizeof(void*) != 8 || sizeof(TextLayout) == 280);  // positioned glyph state adds no bytes per layout

}  // namespace iw::ui

namespace iw::text {

using ui::TextLayout;

namespace detail {
// Source offsets [from, to).
struct SourceSpan {
  u32 from, to;
};
// Appends what of a visual line shows in [left, right), in logical order: one span per logical
// run of clusters that intersect it (lines with right to left runs can have several). A paragraph
// separator, if present, has the same one-space box as in text_block_selection.
void clipped_line(const TextLayout* t, u32 line, f32 left, f32 right, bool separator, Array<SourceSpan>* out);
// The lines text_height(t, width) counts: those shown at that width, after the line clamp (0
// without text). Does not build lines.
u32 shown_lines(TextLayout* t, f32 width);
// text_height of that many shown lines. Inline without a box trim (whole line boxes: 2 lines of
// line-height 20px are 40px); the trims are out of line, trimmed_lines_height (text_height's
// example: 10 for one line, 30 for two).
f32 trimmed_lines_height(const TextLayout* t, u32 lines);
inline f32 lines_height(const TextLayout* t, u32 lines) {
  if (IW_LIKELY(t->params.box_trim == ui::TextBoxTrim::None)) return (f32)lines * t->line_height;
  return trimmed_lines_height(t, lines);
}
}

// fonts: the collection to resolve families in (null: fonts_system()).
TextLayout* text_layout_new(FontCollection* fonts = nullptr);
void text_layout_free(TextLayout* t);
// Sets the text (copied) and parameters. Cheap when nothing changed; keeps the shaping when only
// line-level parameters changed (line height, scale, alignment, overflow, clamp, box trim).
// Returns true when the layout changed (the caller marks the element's layout dirty).
bool text_layout_set(TextLayout* t, Str text, const TextParams& p);
// With runs (offsets from run_base in text, clipped to it): bytes a run gives a font field shape in
// that weight, italic, family or position, each such span on its own (no ligature or kerning across
// its edges; break opportunities do not change). Only those fields are kept: runs that only paint
// (colors, oblique, lines; drawn from TextDraw::color_runs) shape like no runs, and changing them
// returns false.
//   const ColorRun bold[] = {{.from = 4, .to = 8, .weight = 700}};
//   text_layout_set(t, "Old deadline", p, {bold, 1});  // "dead" in the bold face
bool text_layout_set(TextLayout* t, Str text, const TextParams& p, Slice<const ColorRun> runs, u32 run_base = 0);
inline bool text_layout_set(TextLayout* t, Str text, const ui::Style& s, f32 scale = 1) {
  return text_layout_set(t, text, text_params(s, scale));
}
// An edit: bytes [from, to) of the current text were replaced and `text` is the whole new text.
// Shapes again only from the space before the edit to the space after it (shaping, grapheme
// clusters and break opportunities do not reach across a space), splicing the rest of the glyphs:
// typing in a long paragraph costs the word it touches, not the paragraph. Text that collapses
// white space, transforms case, or has no space nearby is shaped again whole (text_layout_set), as
// is text with font runs, which keep their byte offsets (set them again when an edit moves them).
// Lines are built again at the next text_layout. Returns true when the layout changed.
bool text_layout_splice(TextLayout* t, u32 from, u32 to, Str text, const TextParams& p);

// Intrinsic widths: the widest unbreakable piece (overflow-wrap anywhere: the widest grapheme
// cluster) and the width without soft wraps.
f32 text_min_content(TextLayout* t);
f32 text_max_content(TextLayout* t);
// Height when wrapped at width (negative: unwrapped; line clamp applied): the line boxes less the
// box trims (0 without lines). Does not build lines. For 14px text with line-height 20px, trimmed
// at both ends to the cap edge at scale 1.5 (cap height 15 device px): 10 for one line, 30 for two.
f32 text_height(TextLayout* t, f32 width);
// Builds the lines for a width (no work when it is the width of the current lines). Alignment
// uses this width; a negative width means no wrapping and alignment against the widest line.
void text_layout(TextLayout* t, f32 width);
// Work done by every TextLayout of the calling thread so far: texts shaped (whole, or around an
// edit by text_layout_splice) and line sets built (frame statistics and benchmarks take differences).
struct TextWork {
  u64 shapes = 0;
  u64 lines = 0;
  // Texts that resolved bidi levels: never left to right text without a right to left character.
  u64 bidi = 0;
  // Spans shaped in a run's font rather than the element's (text_layout_set with runs).
  u64 font_spans = 0;
};
TextWork text_work();
// Bytes the calling thread's shaping and splicing buffers keep between layouts (bounded: a large
// text's buffers are released once its result is copied out).
usize text_scratch_bytes();
// After text_layout: the size of the laid out text (widest line, total height less the box trims).
V2 text_size(const TextLayout* t);
// Baselines from the top of the (trimmed) box; without lines, the first line's.
f32 text_first_baseline(const TextLayout* t);
f32 text_last_baseline(const TextLayout* t);

// After text_layout: the caret nearest to a point (relative to the layout's top-left corner).
// Its affinity is upstream where that side of the offset is where the point is (the end of a line
// at a soft wrap, the edge of a run before a direction change), downstream otherwise.
Caret text_hit(const TextLayout* t, V2 p);
// The caret line at an offset (snapped to a cluster boundary): x of the boundary, the top and
// bottom of the content area (ascent and descent around the baseline). Zero width: callers pick
// the caret thickness. Valid for empty text too (an empty line at the alignment position). In
// bidirectional text the affinity picks the side: the trailing edge of the character before the
// offset (upstream) or the leading edge of the one after it.
Rect text_caret_rect(const TextLayout* t, Caret c);
// Highlight rects of the byte range [from, to): one per line, several where bidirectional text
// splits the range on screen (line box height). A range that continues past a line end includes
// that line's trailing spaces or break.
void text_selection_rects(const TextLayout* t, u32 from, u32 to, Array<Rect>* out);
// The previous and next caret stops (grapheme cluster boundaries) of the source text.
u32 text_prev_caret(const TextLayout* t, u32 index);
u32 text_next_caret(const TextLayout* t, u32 index);
// After text_layout: the caret one grapheme cluster to the left (dir < 0) or right (dir > 0) on
// screen: in left to right text the previous or next cluster; in bidirectional text across the
// cluster next to the caret on that side, the caret
// sticking to it. Past a line's edge it goes to the adjacent line in that direction's logical
// order (the end of the line before, or the start of the next, in a left to right paragraph).
// Returns false at the edge of the first or last line (out unchanged).
bool text_move_visual(const TextLayout* t, Caret c, i32 dir, Caret* out);
// The caret at the left (right = false) or right edge of a line.
Caret text_line_edge(const TextLayout* t, u32 line, bool right);
// True when the first paragraph runs right to left (later lines carry their own para_level).
inline bool text_rtl(const TextLayout* t) { return t->para_level & 1; }
// Resolved level of a shaped character, before line-specific whitespace resets.
u8 text_level(const TextLayout* t, u32 ch);
// After text_layout: for (u32 i = line.run_start; i < line.run_end; ++i)
// inspect text_visual_run(layout, line, i). Its glyph range remains logical.
TextRun text_visual_run(const TextLayout* t, const TextLine& line, u32 i);
// After text_layout: the line showing a caret (0 without lines), and the first and last caret
// positions of a line: its start, and its end (before a forced break; at a soft wrap after the
// trailing spaces, with upstream affinity; the end of the text on the last line).
u32 text_line_at(const TextLayout* t, Caret c);
Caret text_line_start(const TextLayout* t, u32 line);
Caret text_line_end(const TextLayout* t, u32 line);
// Bytes held by a layout, including shaping, lines and any cached positioned glyphs.
usize text_layout_bytes(const TextLayout* t);

// Drawing: glyph quads at device scale. Pen x positions keep their subpixel phase (the atlas
// rasterizes kSubpixel phases), the baseline is snapped to whole device pixels, decorations are
// rects of whole device pixel rows placed like Chromium does.
constexpr f32 kFromFont = -1e30f;  // TextDraw::decoration_thickness and underline_offset: the font's value
// A run of the source text drawn in a color of its own (selected text): byte offsets [from, to).
struct TextSpan {
  u32 from = 0, to = 0;
  Color color;
};
struct TextDraw {
  V2 origin;                // top-left of the layout box, logical px
  f32 scale = 1;            // device px per logical px
  Color color = rgb(0x000000);
  Rect clip = {-1e30f, -1e30f, 1e30f, 1e30f};  // logical px: lines outside are skipped
  u8 decorations = 0;       // ui::DecorationLine bits
  Color decoration_color;   // alpha 0: the text color
  // px. 0 = auto: the font size / 10 (CSS auto, what browsers draw by default; ui::TextStyle's 0);
  // kFromFont: the font's underline thickness (post table). At least 1 device px.
  f32 decoration_thickness = 0;
  // Underline position, px below the baseline. 0 = auto: a gap of half the thickness (at least 1
  // device px); kFromFont: the font's underline position (CSS text-underline-position: from-font).
  f32 underline_offset = 0;
  // Glyphs whose source character falls in a span take the first such span's color (the ::selection
  // color of selected text). Decorations keep color.
  Slice<const TextSpan> spans;
  Slice<const ColorRun> color_runs;
  u32 run_base = 0;  // paragraph start in the run coordinate space
  bool dark_runs = false;
  f32 run_opacity = 1;
};
// The color and decorations of a computed style (origin, scale and clip are left as they are).
void text_draw_style(const ui::Style& s, TextDraw* d);
// Emits the text into dl (texture: the atlas texture). Plain runs reuse one set of positioned
// glyphs after draws at the same x in consecutive logical frames, sharing geometry across two luminance buckets.
// One-shot labels need no cache allocation. Invalidating cached contents keeps
// capacity. After 120 frames above twice the working set, or on memory trim, buffers keep
// at most 25% slack (rounded up). Aging requests no frames. An isolated narrower damage clip
// does not replace the full run. Caller-owned color runs and selection spans are read anew.
// Returns false when the atlas evicted glyphs used earlier in this frame (GlyphAtlas::redraw):
// build the frame again.
bool text_draw(const TextLayout* t, gpu::DrawList* dl, GlyphAtlas* atlas, gpu::Texture texture, const TextDraw& d);

}  // namespace iw::text
