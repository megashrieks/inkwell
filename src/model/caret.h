#pragma once
// Logical caret movement (port of inkwell-ts caret.ts). Inside inline content the caret moves by
// grapheme or by word group, and steps over atomic inline nodes in one move (a mention behaves
// like a single character). At the edge of a textblock it moves to the next caret stop: the next
// textblock, a selectable block atom (node selection) or a gap position, whichever comes first.
// Visual movement (up/down, line ends, bidi) needs layout and lives in the view, which falls back
// on these functions.
#include "model/selection.h"
#include "model/text.h"

namespace iw::model {

enum class StepUnit : u8 { Char, Word };

// Stand-in for every position that is not a character (inline nodes and their boundaries) in
// inline_text. One byte, so string offsets equal content offsets. Categorized as punctuation.
constexpr char kObjectChar = 0x1A;

// Text of parent's content between two offsets, with kObjectChar for non-text positions.
void inline_text(const Node* parent, i32 from, i32 to, String& out);

// One caret step inside inline content. Returns false at the edge of the inline parent.
bool inline_step(const ResolvedPos& pos, i32 dir, StepUnit unit, WordStyle style, i32* out);
// The next block-level stop from a position between blocks: a gap position, a selectable atom or
// the nearest textblock edge, whichever is nearest in the direction of travel (gaps win ties).
Selection block_stop(const ResolvedPos& start, i32 dir, bool must_move = false, bool text_only = false);
// The selection one step away from a caret position; a null selection at the document edge.
Selection step_from(const ResolvedPos& pos, i32 dir, StepUnit unit, WordStyle style, bool text_only);
// Horizontal movement in logical direction dir for a single-range selection. With extend the head
// moves and the anchor stays. A null selection when nothing moves.
Selection move_horizontally(const Selection& sel, i32 dir, StepUnit unit = StepUnit::Char, bool extend = false,
                            WordStyle style = WordStyle::End);
// The word (or whitespace run, or atomic node) around a caret position (double click).
void word_range_at(const ResolvedPos& pos, i32* from, i32* to);
// The nearest caret position to pos: out of atomic nodes (towards bias) and onto a grapheme boundary.
ResolvedPos snap_caret(const ResolvedPos& pos, i32 bias = 1);
// Depth of the innermost textblock around pos, or -1.
i32 textblock_depth(const ResolvedPos& pos);
// The range one deletion step away from a cursor (Backspace, Delete); false at the content edge.
bool deletion_range(const ResolvedPos& cursor, i32 dir, StepUnit unit, WordStyle style, i32* from, i32* to);

}  // namespace iw::model
