#pragma once
// Text block: a text of paragraphs (separated by line feeds) laid out as one, each paragraph a
// TextLayout (text/text_layout.h) of its own. An edit re-shapes only the paragraphs it touches; the
// others keep their glyphs and lines, and the ones below move by the height difference. What text
// inputs and text areas show (ui/text_input.h); the editor lays its blocks out the same way.
//
// Offsets are byte offsets into the whole text (line feeds included), carets are text::Caret like
// TextLayout's. Geometry is in logical px relative to the block's top-left corner. Every paragraph
// counts its lines at the block's width (text_height, no line building); lines are built for the
// paragraphs that are drawn or queried, so a 100k character text area builds the lines of the
// screenful it shows. Paragraph lookups by offset or by y are binary searches.
//
//   TextBlock b;
//   text_block_init(&b);
//   text_block_set(&b, "first paragraph\nsecond", params);
//   text_block_width(&b, 320);
//   BlockChange c = text_block_replace(&b, 5, 5, new_text, 1);  // one byte inserted at 5
//   Rect caret = text_block_caret(&b, {6, false});
//   text_block_free(&b);
#include "text/text_layout.h"

namespace iw::text {

struct BlockPara {
  TextLayout* layout = nullptr;
  u32 start = 0;   // byte offset of its first byte in the block's text
  u32 len = 0;     // content bytes, without the terminating LF or CRLF
  f32 top = 0;     // y of its first line box
  f32 height = 0;  // its line boxes at the block's width (an empty paragraph has one)
};

// What text_block_replace changed: paragraphs [first, first + count) are new (they replaced
// old_count paragraphs); the band from top to old_bottom became top to new_bottom, and everything
// below moved by new_bottom - old_bottom. [y0, y1) is what looks different now: the lines an edit
// inside one paragraph changed (from the line above it to the first line that kept its text), else
// the band, to the end of the block (huge y1) when the paragraphs below moved.
struct BlockChange {
  u32 first = 0, count = 0, old_count = 0;
  f32 top = 0, old_bottom = 0, new_bottom = 0;
  f32 y0 = 0, y1 = 0;
};

struct TextBlock {
  FontCollection* fonts = nullptr;
  TextParams params;
  Array<BlockPara> paras;  // at least one once set
  u32 size = 0;            // bytes of text
  f32 width = -1;          // the wrap width (negative: unwrapped), set by text_block_width
  f32 height = 0;          // all line boxes at width
  f32 line_height = 0;     // one line box
  f32 max_content = -1;    // the widest paragraph without wrapping (-1: not computed since a change)
  f32 min_content = -1;
  Array<TextLayout*> spare;  // layouts of removed paragraphs, reused by new ones
  u32 painted_first = 0, painted_end = 0;  // only this paragraph range retains positioned glyphs
  u64 partial_frame = 0;  // keep the preceding viewport across all passes of one narrower repaint
  u32 shapes = 0;            // paragraphs shaped whole so far (tests, benchmarks)
  u32 splices = 0;           // edits inside a paragraph that spliced its shaping instead
};

// fonts: null for fonts_system().
void text_block_init(TextBlock* b, FontCollection* fonts = nullptr);
void text_block_free(TextBlock* b);
// Sets the whole text (copied) and the parameters. Paragraphs that keep their text and shaping
// parameters keep their layouts. Returns true when anything changed.
// runs (offsets in text; sorted, nonoverlapping): each paragraph shapes with the font fields of the
// runs over it (text_layout_set with runs), and one whose text and font runs stay keeps its shaping.
// Colors and lines are drawn from TextDraw::color_runs, so runs that only paint change nothing here.
//   const ColorRun code[] = {{.from = 5, .to = 11, .family = RunFamily::Mono}};
//   text_block_set(&b, "Call\nprintf twice", params, {code, 1});  // "printf" in the code font
bool text_block_set(TextBlock* b, Str text, const TextParams& p, Slice<const ColorRun> runs = {});
// Bytes [from, to) of the old text were replaced by `inserted` bytes: text is the whole new text.
// Re-shapes the paragraphs the change touches (a line feed inserted or removed splits or joins
// them; an edit inside one paragraph splices its shaping: text_layout_splice) and moves the ones
// below.
// runs (offsets in the new text): the paragraphs the change touches shape with the font fields of
// the runs over them (one with font runs is shaped whole, not spliced). The others keep theirs,
// which move with them: text_block_set changes runs elsewhere, shaping only the paragraphs whose
// font runs changed.
BlockChange text_block_replace(TextBlock* b, u32 from, u32 to, Str text, u32 inserted, Slice<const ColorRun> runs = {});
// The wrap width (negative: unwrapped). Every paragraph counts its lines again when it changes.
void text_block_width(TextBlock* b, f32 width);
// Height at another width (layout's measurements), the block's own width unchanged.
f32 text_block_height_at(TextBlock* b, f32 width);
f32 text_block_max_content(TextBlock* b);
f32 text_block_min_content(TextBlock* b);

// The paragraph holding an offset (the one it ends or starts), and the one at a y.
u32 text_block_para(const TextBlock* b, u32 index);
u32 text_block_para_at_y(const TextBlock* b, f32 y);
// The paragraph's layout with its lines built at the block's width.
TextLayout* text_block_lines(TextBlock* b, u32 para);

// The caret nearest to a point; the caret line at a caret (zero width, the content area of its
// line: ascent and descent around the baseline).
Caret text_block_hit(TextBlock* b, V2 p);
Rect text_block_caret(TextBlock* b, Caret c);
// Highlight rects of [from, to) in the band [y0, y1), one per line. A range that continues past a
// paragraph includes its line feed (a space wide at the end of its last line).
void text_block_selection(TextBlock* b, u32 from, u32 to, f32 y0, f32 y1, Array<Rect>* out);
// The first and last caret positions of the visual line showing c (Home and End).
Caret text_block_line_start(TextBlock* b, Caret c);
Caret text_block_line_end(TextBlock* b, Caret c);
// True when the paragraph holding an offset runs right to left (shapes it if needed).
bool text_block_rtl(TextBlock* b, u32 index);
// The caret at x on the line dy px above (negative) or below c's line, keeping the goal x of
// vertical movement: above the first line it is the start of the text, below the last the end.
Caret text_block_vertical(TextBlock* b, Caret c, f32 x, f32 dy);

// Draws the paragraphs inside d.clip (spans are offsets of the block's text). Returns false when
// the atlas evicted glyphs used earlier in this frame (see text_draw).
bool text_block_draw(TextBlock* b, gpu::DrawList* dl, GlyphAtlas* atlas, gpu::Texture texture, const TextDraw& d);
// Heap bytes held by the block.
usize text_block_bytes(const TextBlock* b);

}  // namespace iw::text
