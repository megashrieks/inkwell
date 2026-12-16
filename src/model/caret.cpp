// Logical caret movement (port of inkwell-ts caret.ts).
#include "model/caret.h"

namespace iw::model {

void inline_text(const Node* parent, i32 from, i32 to, String& out) {
  const Fragment& content = parent->content();
  if (from >= to || content.empty()) return;
  IndexOffset f = content.find_index(from);
  i32 index = f.index;
  for (i32 pos = f.offset; index < content.child_count() && pos < to; index++) {
    const Node* child = content.child(index);
    i32 end = pos + child->node_size();
    i32 s = from > pos ? from : pos;
    i32 e = to < end ? to : end;
    if (e > s) {
      if (child->is_text()) {
        out.append(sub(child->text(), (usize)(s - pos), (usize)(e - s)));
      } else {
        for (i32 i = s; i < e; i++) out.append(kObjectChar);
      }
    }
    pos = end;
  }
}

i32 inline_text_into(const Node* parent, i32 from, i32 to, char* dst, i32 cap) {
  const Fragment& content = parent->content();
  if (from >= to || content.empty() || cap <= 0) return 0;
  i32 written = 0;
  IndexOffset f = content.find_index(from);
  i32 index = f.index;
  for (i32 pos = f.offset; index < content.child_count() && pos < to && written < cap; index++) {
    const Node* child = content.child(index);
    i32 end = pos + child->node_size();
    i32 s = from > pos ? from : pos;
    i32 e = to < end ? to : end;
    if (e > s) {
      i32 n = min(e - s, cap - written);
      if (child->is_text()) {
        memcpy(dst + written, child->text().ptr + (s - pos), (usize)n);
      } else {
        memset(dst + written, (unsigned char)kObjectChar, (usize)n);
      }
      written += n;
    }
    pos = end;
  }
  return written;
}

static i32 word_step_in(const Node* parent, i32 off, i32 dir, WordStyle style) {
  i32 size = parent->content_size();
  for (i32 span = 256;; span *= 4) {
    i32 from = dir < 0 ? max(0, off - span) : off;
    i32 to = dir > 0 ? min(size, off + span) : off;
    String text;
    inline_text(parent, from, to, text);
    i32 target = from + (i32)(dir > 0 ? word_forward(text.str(), (u32)(off - from), style) : word_backward(text.str(), (u32)(off - from)));
    if (dir > 0 ? target < to || to == size : target > from || from == 0) return target;
  }
}

bool inline_step(const ResolvedPos& pos, i32 dir, StepUnit unit, WordStyle style, i32* out) {
  const Node* parent = pos.parent();
  i32 off = pos.parent_offset;
  if (dir > 0 ? off >= parent->content_size() : off <= 0) return false;
  if (unit == StepUnit::Word) {
    *out = pos.pos - off + word_step_in(parent, off, dir, style);
    return true;
  }
  i32 text_off = pos.text_offset();
  if (dir > 0) {
    const Node* child = parent->child(pos.index());
    if (child->is_text()) {
      *out = pos.pos - text_off + (i32)next_grapheme(child->text(), (u32)text_off);
      return true;
    }
    *out = pos.pos + (child->type->atomic || !child->inline_content() ? child->node_size() : 1);
    return true;
  }
  if (text_off) {
    const Node* child = parent->child(pos.index());
    *out = pos.pos - text_off + (i32)prev_grapheme(child->text(), (u32)text_off);
    return true;
  }
  const Node* child = parent->child(pos.index() - 1);
  if (child->is_text()) {
    Str t = child->text();
    *out = pos.pos - (i32)t.len() + (i32)prev_grapheme(t, (u32)t.len());
    return true;
  }
  *out = pos.pos - (child->type->atomic || !child->inline_content() ? child->node_size() : 1);
  return true;
}

Selection block_stop(const ResolvedPos& start, i32 dir, bool must_move, bool text_only) {
  Selection found = find_selection_from(start, dir, text_only);
  if (text_only) return found;
  ResolvedPos gap;
  if (!find_gap(start, dir, must_move, &gap)) return found;
  if (!found) return gap_selection(gap);
  i32 edge = dir > 0 ? found.from() : found.to();
  return (dir > 0 ? gap.pos <= edge : gap.pos >= edge) ? gap_selection(gap) : found;
}

Selection step_from(const ResolvedPos& pos, i32 dir, StepUnit unit, WordStyle style, bool text_only) {
  if (is_caret_pos(pos)) {
    const Node* doc = pos.doc();
    i32 next;
    if (inline_step(pos, dir, unit, style, &next)) return text_selection(doc, next);
    if (pos.depth == 0) return Selection();
    // Leaving an inline node with content (an editable chip) lands in the enclosing inline content.
    if (pos.parent()->is_inline()) return text_selection(doc, dir > 0 ? pos.after() : pos.before());
    return block_stop(resolve(doc, dir > 0 ? pos.after() : pos.before()), dir, false, text_only);
  }
  return block_stop(pos, dir, false, text_only);
}

Selection move_horizontally(const Selection& sel, i32 dir, StepUnit unit, bool extend, WordStyle style) {
  const Node* doc = sel.doc();
  if (extend) {
    if (sel.is_all()) return Selection();
    bool whole = sel.is_node() || sel.is_gap();
    const ResolvedPos& anchor = whole ? (dir > 0 ? sel.from_pos() : sel.to_pos()) : sel.anchor_pos();
    const ResolvedPos& from = whole ? (dir > 0 ? sel.to_pos() : sel.from_pos()) : sel.head_pos();
    Selection next = step_from(from, dir, unit, style, true);
    if (!next) return Selection();
    return text_between(anchor, next.head_pos());
  }
  if (sel.is_all()) {
    // A document without any caret stop keeps its AllSelection: nothing moves.
    Selection edge = dir > 0 ? selection_at_end(doc) : selection_at_start(doc);
    return edge.is_all() ? Selection() : edge;
  }
  if (sel.is_gap()) return block_stop(sel.head_pos(), dir, true);
  if (sel.is_node()) {
    if (sel.node()->is_inline()) {
      const ResolvedPos& side = dir > 0 ? sel.to_pos() : sel.from_pos();
      if (is_caret_pos(side)) return text_selection(side);
    }
    return block_stop(dir > 0 ? sel.to_pos() : sel.from_pos(), dir);
  }
  if (!sel.empty()) {
    const ResolvedPos& edge = dir > 0 ? sel.to_pos() : sel.from_pos();
    if (unit == StepUnit::Char) return text_selection(edge);
    return step_from(edge, dir, unit, style, false);
  }
  return step_from(sel.head_pos(), dir, unit, style, false);
}

void word_range_at(const ResolvedPos& pos, i32* from, i32* to) {
  const Node* parent = pos.parent();
  i32 start = pos.pos - pos.parent_offset;
  i32 off = pos.parent_offset;
  i32 size = parent->content_size();
  i32 lo = max(0, off - 512), hi = min(size, off + 512);
  String text;
  inline_text(parent, lo, hi, text);
  u32 a, b;
  word_at(text.str(), (u32)(off - lo), &a, &b);
  *from = start + lo + (i32)a;
  *to = start + lo + (i32)b;
}

ResolvedPos snap_caret(const ResolvedPos& in, i32 bias) {
  ResolvedPos pos = exit_atom(in, bias);
  i32 off = pos.text_offset();
  if (off && pos.parent()->inline_content()) {
    const Node* child = pos.parent()->child(pos.index());
    if (child->is_text()) {
      i32 snapped = (i32)snap_grapheme(child->text(), (u32)off, bias);
      if (snapped != off) return resolve(pos.doc(), pos.pos - off + snapped);
    }
  }
  return pos;
}

i32 textblock_depth(const ResolvedPos& pos) {
  for (i32 d = pos.depth; d > 0; d--)
    if (pos.node(d)->is_textblock()) return d;
  return -1;
}

bool deletion_range(const ResolvedPos& cursor, i32 dir, StepUnit unit, WordStyle style, i32* from, i32* to) {
  i32 target;
  if (!inline_step(cursor, dir, unit, style, &target)) return false;
  if (dir > 0) {
    *from = cursor.pos;
    *to = target;
  } else {
    *from = target;
    *to = cursor.pos;
  }
  return true;
}

}  // namespace iw::model
