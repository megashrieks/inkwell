// Commands.
#include "model/commands.h"
#include "model/perf.h"

namespace iw::model {

// ------------------------------------------------------------------------------------------
// Helpers


static void send(const DispatchFn* dispatch, Transaction& tr) {
  tr.scroll_into_view();
  (*dispatch)(tr);
}

static const ResolvedPos* cursor_of(const Selection& sel) { return sel.cursor(); }

// Whether earlier changes in tr deleted the content around a part (both sides of its head, and of its anchor).
static bool consumed(const Selection& part, const Transaction& tr) {
  if (!tr.mapping.map_result(part.head()).deleted_across()) return false;
  return part.empty() || tr.mapping.map_result(part.anchor()).deleted_across();
}

bool run_command(const Command& c, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  PerfScope span("command");
  const Selection& sel = state.selection;
  if (c.multi || !sel.is_multi()) return c(state, dispatch, view);
  u32 n_parts = sel.part_count();
  if (!dispatch) {
    for (u32 i = 0; i < n_parts; i++) {
      StateRef scoped = state.scoped(state.doc.get(), sel.part(i), state.stored_marks.get(), state.has_stored_marks);
      if (c(*scoped, nullptr, view)) return true;
    }
    return false;
  }
  Transaction tr = state.tr();
  Array<Selection> results;
  Array<u32> result_steps;
  Transaction captured;
  bool got = false;
  struct Slot {
    Transaction* tr;
    bool* got;
  } slot{&captured, &got};
  DispatchFn capture = [slot](Transaction& sub) {
    IW_CHECK(!*slot.got);  // a command dispatched more than one transaction
    *slot.tr = move(sub);
    *slot.got = true;
  };
  bool applied = false, changed = false, primary_marks_set = false;
  MarkSetRef primary_marks;
  bool primary_marks_present = false;
  for (u32 i = 0; i < n_parts; i++) {
    const Selection& original = sel.part(i);
    u32 n = tr.steps.len;
    if (n && consumed(original, tr)) {
      results.push(original.map(tr.doc.get(), tr.mapping));
      result_steps.push(n);
      continue;
    }
    Selection part = n ? original.map(tr.doc.get(), tr.mapping) : original;
    got = false;
    StateRef scoped = state.scoped(tr.doc.get(), part, state.stored_marks.get(), state.has_stored_marks);
    bool ok = c(*scoped, &capture, view);
    if (ok) applied = true;
    if (!ok || !got) {
      results.push(part);
      result_steps.push(n);
      continue;
    }
    IW_CHECK(captured.before() == tr.doc.get());  // the command's transaction must start from its state
    changed = true;
    for (u32 j = 0; j < captured.steps.len; j++) tr.add_step(captured.steps[j], j + 1 < captured.steps.len ? captured.docs[j + 1] : captured.doc);
    tr.adopt_meta(captured);
    if (i == sel.primary() && captured.stored_marks_set()) {
      primary_marks_set = true;
      primary_marks_present = captured.has_stored_marks();
      primary_marks = captured.stored;
    }
    results.push(captured.selection());
    result_steps.push(tr.steps.len);
  }
  if (!changed) return applied;
  u32 total = tr.steps.len;
  for (u32 i = 0; i < results.len; i++)
    if (result_steps[i] < total) results[i] = results[i].map(tr.doc.get(), tr.mapping.view(result_steps[i]));
  tr.set_selection(multi_selection(results.slice(), (i32)sel.primary()));
  if (primary_marks_set) {
    if (primary_marks_present) tr.set_stored_marks(primary_marks.get());
    else tr.clear_stored_marks();
  }
  (*dispatch)(tr);
  return true;
}

namespace cmd {

bool chain(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const Command* list = (const Command*)self.p;
  for (i32 i = 0; i < self.a; i++)
    if (list[i](state, dispatch, view)) return true;
  return false;
}

// ------------------------------------------------------------------------------------------
// Deleting and joining

bool delete_selection(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  if (state.selection.empty()) return false;
  return commit(state, dispatch, [](Transaction& tr) {
    tr.delete_selection();
    return true;
  });
}

bool delete_char(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  i32 dir = self.a;
  StepUnit unit = (StepUnit)self.b;
  WordStyle style = (WordStyle)self.c;
  const ResolvedPos* cursor = cursor_of(state.selection);
  if (!cursor) return false;
  const Node* doc = state.doc.get();
  i32 from, to;
  if (!deletion_range(*cursor, dir, unit, style, &from, &to)) {
    const Node* parent = cursor->parent();
    if (!parent->is_inline() || !node_selectable(parent)) return false;
    if (dispatch) {
      Transaction tr = state.tr();
      tr.set_selection(node_selection(doc, cursor->before()));
      send(dispatch, tr);
    }
    return true;
  }
  const Node* adjacent = cursor->text_offset() ? nullptr : dir > 0 ? cursor->child_after() : cursor->child_before();
  if (unit == StepUnit::Char) {
    if (adjacent && !adjacent->is_text() && !adjacent->type->atomic && adjacent->inline_content()) {
      if (node_selectable(adjacent)) {
        if (dispatch) {
          Transaction tr = state.tr();
          tr.set_selection(node_selection(doc, dir > 0 ? from : to - adjacent->node_size()));
          send(dispatch, tr);
        }
        return true;
      }
      if (dir > 0) to = from + adjacent->node_size();
      else from = to - adjacent->node_size();
    }
  } else {
    // A word step can end inside an inline node: widen the range to cover that node.
    ResolvedPos other = resolve(doc, dir > 0 ? to : from);
    if (other.depth > cursor->depth) {
      if (dir > 0) to = other.after(cursor->depth + 1);
      else from = other.before(cursor->depth + 1);
    }
  }
  bool guard = state.config->has_guard();
  if (!dispatch && !guard) return true;
  Transaction tr = state.tr();
  tr.delete_(from, to);
  if (guard && tr.steps.len && !state.config->guard(tr)) {
    if (!adjacent || adjacent->is_text() || adjacent->node_size() != to - from || !node_selectable(adjacent)) return false;
    if (dispatch) {
      Transaction sel = state.tr();
      sel.set_selection(node_selection(doc, from));
      send(dispatch, sel);
    }
    return true;
  }
  if (dispatch) send(dispatch, tr);
  return true;
}

bool delete_to_line_boundary(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  i32 dir = self.a;
  bool visual = self.b != 0;
  const ResolvedPos* cursor = cursor_of(state.selection);
  if (!cursor || !cursor->parent()->is_textblock()) return false;
  i32 measured;
  bool has = visual && view && view->line_boundary && view->line_boundary(view, state, cursor->pos, dir, &measured);
  i32 target = snap_caret(resolve(state.doc.get(), has ? measured : dir > 0 ? cursor->end() : cursor->start()), dir).pos;
  if (target == cursor->pos || (dir > 0) != (target > cursor->pos)) return false;
  i32 at = cursor->pos;
  return commit(state, dispatch, [&](Transaction& tr) { return dir > 0 ? tr.delete_(at, target) : tr.delete_(target, at); });
}

// The cursor when it sits at the start (dir -1) or end (dir 1) of its textblock.
static const ResolvedPos* cursor_at_edge(const Selection& sel, i32 dir) {
  const ResolvedPos* c = cursor_of(sel);
  if (!c || !c->parent()->is_textblock()) return nullptr;
  return c->parent_offset == (dir < 0 ? 0 : c->parent()->content_size()) ? c : nullptr;
}

// The boundary between two siblings next to the textblock of a cursor, where the join commands act.
struct JoinSeam {
  i32 pos;
  i32 depth;  // of the parent
  i32 index;  // of the node after the seam
  const Node* parent;
  const Node* before;
  const Node* after;
  bool sibling;  // the parent is the textblock's own parent
};

// The seam on the dir side of the textblock that holds c: the first level, from the textblock out,
// that has a sibling on that side. The search stops at isolating nodes and below the doc.
static bool find_join_seam(const ResolvedPos& c, i32 dir, JoinSeam* out) {
  if (c.parent()->type->isolating) return false;
  for (i32 d = c.depth; d > 0; d--) {
    const Node* parent = c.node(d - 1);
    i32 index = c.index(d - 1);
    if (dir < 0 ? index > 0 : index + 1 < parent->child_count()) {
      i32 next = dir < 0 ? index : index + 1;
      *out = JoinSeam{dir < 0 ? c.before(d) : c.after(d), d - 1, next, parent, parent->child(next - 1), parent->child(next), d == c.depth};
      return true;
    }
    if (parent->type->isolating || d == 1) return false;
  }
  return false;
}

// Walks into node from its end (from_end) or its start down to a textblock, through first or last
// children. Variant 2 also gives up at a node with more than one child, variant 3 at an isolating
// node. *levels is the number of nodes passed on the way.
static const Node* walk_to_textblock(const Node* node, bool from_end, i32 variant, i32* levels) {
  for (i32 n = 0;; n++) {
    if (node->is_atom()) return nullptr;
    if (node->is_textblock()) {
      *levels = n;
      return node;
    }
    i32 count = node->child_count();
    if (!count || (variant == 2 && count > 1) || (variant == 3 && node->type->isolating)) return nullptr;
    node = node->child(from_end ? count - 1 : 0);
  }
}

// An empty copy of node that keeps the path down to the textblock at its end, levels below it.
static NodeRef empty_textblock_chain(const Node* node, i32 levels) {
  if (!levels) return node->copy(Fragment());
  NodeRef inner = empty_textblock_chain(node->child(node->child_count() - 1), levels - 1);
  return node->copy(Fragment::from_node(inner.get()));
}

// Lifts the block range at the cursor c to the depth lift_target gives; false when there is no
// such range or depth.
static bool lift_block_at_cursor(const EditorState& state, const DispatchFn* dispatch, const ResolvedPos& c) {
  NodeRange range;
  i32 target;
  if (!block_range(c, c, &range) || !lift_target(range, &target)) return false;
  return commit(state, dispatch, [&](Transaction& tr) { return tr.lift(range, target); });
}

static bool sealed_node(const Node* node) { return node->type->isolating || node->is_atom(); }

// join_backward (dir -1) and join_forward (dir 1). With a seam, seven ways to join across it are
// tried in order; the first whose checks pass and whose transaction is accepted wins.
static bool join_across_seam(const EditorState& state, const DispatchFn* dispatch, i32 dir) {
  const ResolvedPos* c = cursor_at_edge(state.selection, dir);
  if (!c) return false;
  JoinSeam s;
  if (!find_join_seam(*c, dir, &s)) return dir < 0 && lift_block_at_cursor(state, dispatch, *c);
  const Node* doc = state.doc.get();
  const Node* before = s.before;
  const Node* after = s.after;
  i32 seam = s.pos;
  bool open = !sealed_node(before) && !sealed_node(after);
  bool compatible = open && before->type->compatible_content(after->type);
  bool drop_before = compatible && !before->content_size() && s.parent->can_replace(s.index - 1, s.index);
  // 1: delete the empty node before the seam.
  if (drop_before && commit(state, dispatch, [&](Transaction& tr) { return tr.delete_(seam - before->node_size(), seam); })) return true;
  bool movable = open && s.parent->can_replace(s.index, s.index + 1);
  // 2: join the two nodes.
  if (compatible && !drop_before && movable && (after->is_textblock() || can_join(doc, seam)) &&
      commit(state, dispatch, [&](Transaction& tr) { return tr.join(seam); }))
    return true;
  // 3: move the node after the seam into the end of the one before, wrapped to fit there.
  if (movable) {
    const ContentMatch* match = before->content_match_at(before->child_count());
    TypeList wrap;
    if (match && match->find_wrapping(after->type, &wrap)) {
      const ContentMatch* end_match = match->match_type(wrap.count ? wrap[0] : after->type);
      if (end_match && end_match->valid_end && commit(state, dispatch, [&](Transaction& tr) {
            Fragment inner;
            for (i32 i = wrap.count; i-- > 0;) {
              NodeRef wrapper = wrap[i]->create(nullptr, &inner);
              inner = Fragment::from_node(wrapper.get());
            }
            NodeRef holder = before->copy(inner);
            i32 end = seam + after->node_size();
            DocSlice slice{Fragment::from_node(holder.get()), 1, 0};
            if (!tr.step(replace_around_step(seam - 1, end, seam, end, slice, wrap.count, true))) return false;
            const Node* next = s.parent->maybe_child(s.index + 1);
            i32 joint = end + 2 * wrap.count;
            if (next && next->type == before->type && can_join(tr.doc.get(), joint)) tr.join(joint);
            return true;
          }))
        return true;
    }
  }
  // 4: lift the first block after the seam.
  if (!sealed_node(after) && (dir < 0 || open)) {
    Selection first = find_selection_from(resolve(doc, seam), 1);
    NodeRange range;
    i32 target;
    if (first && block_range(first.from_pos(), first.to_pos(), &range) && lift_target(range, &target) && target >= s.depth &&
        commit(state, dispatch, [&](Transaction& tr) { return tr.lift(range, target); }))
      return true;
  }
  // 5: append the textblock at the start of the node after the seam to the last textblock before it.
  if (movable) {
    i32 a = 0, b = 0;
    const Node* text_after = walk_to_textblock(after, false, 2, &a);
    const Node* text_before = text_after ? walk_to_textblock(before, true, 1, &b) : nullptr;
    if (text_before && text_before->can_replace(text_before->child_count(), text_before->child_count(), text_after->content()) &&
        commit(state, dispatch, [&](Transaction& tr) {
          NodeRef chain = empty_textblock_chain(before, b);
          DocSlice slice{Fragment::from_node(chain.get()), b + 1, 0};
          i32 gap = seam + 1 + a;
          return tr.step(replace_around_step(seam - 1 - b, seam + after->node_size(), gap, gap + text_after->content_size(), slice, 0, true));
        }))
      return true;
  }
  // 6: delete the empty textblock of the cursor (going backward, or its ancestors that hold only it).
  const Node* far = dir < 0 ? before : after;
  if (!c->parent()->content_size()) {
    i32 levels = 0;
    const Node* landing = walk_to_textblock(far, dir < 0, 1, &levels);
    if (landing || node_selectable(far)) {
      Step step;
      for (i32 d = c->depth;; d--) {
        i32 from = c->before(d), to = c->after(d);
        Step fitted = replace_step_fitted(doc, from, to);
        if (fitted && fitted.kind() == StepKind::Replace && fitted.d->slice.size() < fitted.d->to - fitted.d->from) {
          step = move(fitted);
          break;
        }
        if (dir > 0 || d == 1 || c->node(d - 1)->child_count() != 1) break;
      }
      if (step && commit(state, dispatch, [&](Transaction& tr) {
            if (!tr.step(step)) return false;
            const Node* now = tr.doc.get();
            if (landing) {
              ResolvedPos at = resolve(now, tr.mapping.map(seam, dir));
              Selection found = find_selection_from(at, dir);
              tr.set_selection(found ? found : selection_near(at, dir));
            } else {
              tr.set_selection(node_selection(now, dir < 0 ? seam - far->node_size() : tr.mapping.map(seam)));
            }
            return true;
          }))
        return true;
    }
  }
  // 7: delete a sibling atom that cannot be selected.
  if (far->is_atom() && !node_selectable(far) && s.sibling) {
    i32 start = dir < 0 ? seam - far->node_size() : seam;
    return commit(state, dispatch, [&](Transaction& tr) { return tr.delete_(start, start + far->node_size()); });
  }
  return false;
}

bool join_backward(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  return join_across_seam(state, dispatch, -1);
}

bool join_forward(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  return join_across_seam(state, dispatch, 1);
}

// join_textblock_backward (dir -1) and join_textblock_forward (dir 1): joins the textblocks on
// both sides of the seam, however deep they are, when deleting between them shrinks the document.
static bool join_textblocks_at(const EditorState& state, const DispatchFn* dispatch, i32 dir) {
  const ResolvedPos* c = cursor_at_edge(state.selection, dir);
  JoinSeam s;
  if (!c || !find_join_seam(*c, dir, &s)) return false;
  i32 b = 0, a = 0;
  if (!walk_to_textblock(s.before, true, 3, &b) || !walk_to_textblock(s.after, false, 3, &a)) return false;
  i32 from = s.pos - 1 - b, to = s.pos + 1 + a;
  Step step = replace_step_fitted(state.doc.get(), from, to);
  if (!step || step.d->from != from) return false;
  if (step.kind() != StepKind::ReplaceAround && (step.kind() != StepKind::Replace || step.d->slice.size() >= to - from)) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    if (!tr.step(step)) return false;
    tr.set_selection(text_selection(tr.doc.get(), from));
    return true;
  });
}

bool join_textblock_backward(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  return join_textblocks_at(state, dispatch, -1);
}

bool join_textblock_forward(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  return join_textblocks_at(state, dispatch, 1);
}

// select_node_backward (dir -1) and select_node_forward (dir 1): selects the node across the seam
// from the edge of a textblock, or next to a cursor outside textblocks.
static bool select_adjacent_node(const EditorState& state, const DispatchFn* dispatch, i32 dir) {
  const Selection& sel = state.selection;
  if (!sel.empty()) return false;
  const ResolvedPos& head = sel.head_pos();
  const Node* node;
  i32 pos;
  if (head.parent()->is_textblock()) {
    JoinSeam s;
    if (head.parent_offset != (dir < 0 ? 0 : head.parent()->content_size()) || !find_join_seam(head, dir, &s)) return false;
    node = dir < 0 ? s.before : s.after;
    pos = s.pos;
  } else {
    if (head.text_offset()) return false;
    node = dir < 0 ? head.child_before() : head.child_after();
    pos = head.pos;
  }
  if (!node || !node_selectable(node)) return false;
  if (dispatch) {
    Transaction tr = state.tr();
    tr.set_selection(node_selection(state.doc.get(), dir < 0 ? pos - node->node_size() : pos));
    send(dispatch, tr);
  }
  return true;
}

bool select_node_backward(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  return select_adjacent_node(state, dispatch, -1);
}

bool select_node_forward(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  return select_adjacent_node(state, dispatch, 1);
}

// join_up (dir -1) and join_down (dir 1), on the main part of the selection.
static bool join_up_down(const EditorState& state, const DispatchFn* dispatch, i32 dir) {
  const Selection& part = state.selection.main();
  const Node* doc = state.doc.get();
  bool selected = part.is_node();
  i32 point = dir < 0 ? part.from() : part.to();
  if (selected) {
    if (part.node()->is_textblock() || !can_join(doc, point)) return false;
  } else if (!join_point(doc, point, dir, &point)) {
    return false;
  }
  ResolvedPos at = resolve(doc, point);
  const Node* above = at.child_before();
  const Node* below = at.child_after();
  if ((above && above->is_atom()) || (below && below->is_atom())) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    if (!tr.join(point)) return false;
    if (selected && dir < 0) tr.set_selection(node_selection(tr.doc.get(), point - above->node_size()));
    return true;
  });
}

bool join_up(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  return join_up_down(state, dispatch, -1);
}

bool join_down(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  return join_up_down(state, dispatch, 1);
}

// ------------------------------------------------------------------------------------------
// Block structure

// The block ranges covered by the parts of a selection, in document order. Ranges of sibling
// blocks that overlap or touch are merged, ranges inside another range are dropped, so the result
// can be changed from last to first without positions shifting under the earlier ranges.
static void block_ranges_of(const Selection& sel, Array<NodeRange>& out) {
  for (u32 i = 0; i < sel.part_count(); i++) {
    const Selection& part = sel.part(i);
    NodeRange range;
    if (!block_range(part.from_pos(), part.to_pos(), &range)) continue;
    if (out.len && range.start() >= out.last().start() && range.end() <= out.last().end()) continue;
    while (out.len && range.start() <= out.last().start() && range.end() >= out.last().end()) out.pop();
    if (out.len) {
      NodeRange& last = out.last();
      if (range.depth == last.depth && range.from.start(range.depth) == last.from.start(last.depth) && range.start_index() <= last.end_index()) {
        if (range.to.pos > last.to.pos) last.to = range.to;
        continue;
      }
    }
    out.push(range);
  }
}

// The same range resolved in a document that is unchanged up to the end of the range.
static NodeRange reresolve(const Node* doc, const NodeRange& range) {
  NodeRange r;
  r.from = resolve(doc, range.from.pos);
  r.to = resolve(doc, range.to.pos);
  r.depth = range.depth;
  return r;
}

// Runs apply on every block range of the selection, last to first, when has holds for one of them.
// A range is resolved again in the changed document first (the changes so far are all after it).
template<typename Has, typename Apply>
static bool change_block_ranges(const EditorState& state, const DispatchFn* dispatch, Has&& has, Apply&& apply) {
  Array<NodeRange> ranges;
  block_ranges_of(state.selection, ranges);
  bool any = false;
  for (const NodeRange& r : ranges) any = any || has(r);
  if (!any) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    for (u32 i = ranges.len; i-- > 0;)
      if (!apply(tr, tr.doc_changed() ? reresolve(tr.doc.get(), ranges[i]) : ranges[i])) return false;
    return true;
  });
}

bool lift(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  i32 target;
  auto has = [&](const NodeRange& r) { return lift_target(r, &target); };
  auto apply = [&](Transaction& tr, const NodeRange& r) { return !lift_target(r, &target) || tr.lift(r, target); };
  return change_block_ranges(state, dispatch, has, apply);
}

bool wrap_in(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const NodeType* type = (const NodeType*)self.p;
  const Attrs* attrs = (const Attrs*)self.q;
  Array<Wrapper> wrappers;
  auto has = [&](const NodeRange& r) { return find_wrapping(r, type, attrs, wrappers); };
  auto apply = [&](Transaction& tr, const NodeRange& r) {
    return !find_wrapping(r, type, attrs, wrappers) || tr.wrap(r, wrappers.slice());
  };
  return change_block_ranges(state, dispatch, has, apply);
}

bool set_block_type(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const NodeType* type = (const NodeType*)self.p;
  const Attrs* attrs = (const Attrs*)self.q;
  const Selection& sel = state.selection;
  bool applies = false;
  for (u32 i = 0; i < sel.range_count() && !applies; i++) {
    SelRange r = sel.range(i);
    state.doc.get()->nodes_between(r.from, r.to, [&](const Node* node, i32, const Node* parent, i32 index) {
      if (applies) return false;
      if (!node->is_textblock()) return !node->is_atom();
      applies = !node->has_markup(type, attrs) && (node->type == type || parent->can_replace_with(index, index + 1, type));
      return false;
    });
  }
  if (!applies) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    for (u32 i = 0; i < sel.range_count(); i++) {
      SelRange r = sel.range(i);
      if (!tr.set_block_type(tr.mapping.map(r.from), tr.mapping.map(r.to), type, attrs)) return false;
    }
    return true;
  });
}

bool wrap_in_named(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const NodeType* type = state.schema()->node_type(cstr((const char*)self.p));
  if (!type) return false;
  Command c = self;
  c.p = type;
  return wrap_in(c, state, dispatch, view);
}

bool set_block_type_named(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const NodeType* type = state.schema()->node_type(cstr((const char*)self.p));
  if (!type) return false;
  Command c = self;
  c.p = type;
  return set_block_type(c, state, dispatch, view);
}

bool newline_in_code(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  if (!sel.head_pos().parent()->type->code || !sel.head_pos().same_parent(sel.anchor_pos())) return false;
  return commit(state, dispatch, [](Transaction& tr) {
    tr.insert_text("\n");
    return true;
  });
}

bool exit_code(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  const ResolvedPos& head = sel.head_pos();
  if (!head.depth || !head.parent()->type->code || !head.same_parent(sel.anchor_pos())) return false;
  const Node* above = head.node(-1);
  i32 index = head.index_after(-1);
  const NodeType* type = default_block_at(above->content_match_at(index));
  if (!type || !above->can_replace_with(index, index, type)) return false;
  i32 pos = head.after();
  return commit(state, dispatch, [&](Transaction& tr) {
    NodeRef block = type->create_and_fill();
    if (!block || !tr.insert(pos, block.get())) return false;
    tr.set_selection(selection_near(resolve(tr.doc.get(), pos), 1));
    return true;
  });
}

bool create_paragraph_near(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  const ResolvedPos& from = sel.from_pos();
  const ResolvedPos& to = sel.to_pos();
  if (sel.is_all() || from.parent()->inline_content() || to.parent()->inline_content()) return false;
  const NodeType* type = default_block_at(to.parent()->content_match_at(to.index_after()));
  if (!type) return false;
  i32 pos = !from.parent_offset && to.index() < to.parent()->child_count() ? from.pos : to.pos;
  return commit(state, dispatch, [&](Transaction& tr) {
    NodeRef block = type->create_and_fill();
    if (!block || !tr.insert(pos, block.get())) return false;
    tr.set_selection(text_selection(tr.doc.get(), pos + 1));
    return true;
  });
}

bool lift_empty_block(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const ResolvedPos* c = cursor_of(state.selection);
  if (!c || c->parent()->content_size()) return false;
  if (c->depth > 1 && c->index(-1) + 1 < c->node(-1)->child_count() && can_split(state.doc.get(), c->before())) {
    i32 at = c->before();
    return commit(state, dispatch, [&](Transaction& tr) { return tr.split(at); });
  }
  return lift_block_at_cursor(state, dispatch, *c);
}

bool split_block(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const SplitSpec* spec = (const SplitSpec*)self.p;
  const Selection& sel = state.selection;
  const ResolvedPos& from = sel.from_pos();
  if (sel.is_node() && sel.node()->is_block()) {
    if (!from.parent_offset || !can_split(state.doc.get(), from.pos)) return false;
    return commit(state, dispatch, [&](Transaction& tr) { return tr.split(from.pos); });
  }
  // The deepest block around from is split, with the inline nodes between it and from.
  i32 d = from.depth;
  while (d > 0 && !from.node(d)->is_block()) d--;
  if (!d) return false;
  i32 levels = from.depth - d + 1;
  const Node* above = from.node(d - 1);
  i32 index = from.index(d - 1);
  // from is at the end (or the start) of the block's content when only the ends (or the starts) of
  // the inline nodes around it lie in between, one position each.
  i32 inline_levels = from.depth - d;
  bool at_end = from.pos + inline_levels == from.end(d);
  bool at_start = from.pos - inline_levels == from.start(d);
  const NodeType* deflt = default_block_at(above->content_match_at(index + 1));
  Wrapper first;
  if (!spec || !spec->fn || !spec->fn(sel.to_pos().parent(), at_end, from, &first)) {
    first = Wrapper();
    first.type = at_end ? deflt : nullptr;
  }
  Wrapper fallback;
  fallback.type = deflt;
  Array<Wrapper> deep;
  auto types_for = [&](const Wrapper& top) {
    if (levels == 1) return Slice<const Wrapper>(&top, 1);
    if (!deep.len) deep.resize((u32)levels);
    deep[0] = top;
    return Slice<const Wrapper>(deep.data, deep.len);
  };
  Transaction tr = state.tr();
  if (!sel.empty() && (sel.is_text() || sel.is_all())) tr.delete_selection();
  i32 pos = tr.mapping.map(from.pos);
  Slice<const Wrapper> types = types_for(first);
  if (!can_split(tr.doc.get(), pos, levels, types)) {
    types = types_for(fallback);
    if (!can_split(tr.doc.get(), pos, levels, types)) return false;
  }
  if (!tr.split(pos, levels, types)) return false;
  if (!at_end && at_start && deflt && from.node(d)->type != deflt && above->can_replace_with(index, index + 1, deflt))
    tr.set_node_markup(tr.mapping.map(from.before(d)), deflt, nullptr);
  return commit_built(state, dispatch, tr);
}

bool split_block_keep_marks(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  if (!dispatch) return split_block(Command{}, state, nullptr, view);
  struct Ctx {
    const EditorState* state;
    const DispatchFn* dispatch;
  } ctx{&state, dispatch};
  DispatchFn keep = [ctx](Transaction& tr) {
    const EditorState& s = *ctx.state;
    if (s.has_stored_marks) {
      tr.ensure_marks(s.stored_marks.get());
    } else if (s.selection.to_pos().parent_offset) {
      MarkSetRef m = s.selection.from_pos().marks();
      tr.ensure_marks(m.get());
    }
    (*ctx.dispatch)(tr);
  };
  return split_block(Command{}, state, &keep, view);
}

// ------------------------------------------------------------------------------------------
// Selection

bool select_parent_node(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const ResolvedPos& from = state.selection.from_pos();
  i32 to = state.selection.to();
  for (i32 d = from.shared_depth(to); d > 0; d--) {
    if (!node_selectable(from.node(d))) continue;
    if (dispatch) {
      Transaction tr = state.tr();
      tr.set_selection(node_selection(state.doc.get(), from.before(d)));
      (*dispatch)(tr);
    }
    return true;
  }
  return false;
}

bool select_all(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  if (dispatch) {
    Transaction tr = state.tr();
    tr.set_selection(all_selection(state.doc.get()));
    (*dispatch)(tr);
  }
  return true;
}

bool select_textblock_side(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  i32 side = self.a;
  const ResolvedPos& pos = side < 0 ? state.selection.from_pos() : state.selection.to_pos();
  i32 depth = pos.depth;
  while (pos.node(depth)->is_inline()) {
    if (!depth) return false;
    depth--;
  }
  if (!pos.node(depth)->is_textblock()) return false;
  if (dispatch) {
    Transaction tr = state.tr();
    tr.set_selection(text_selection(state.doc.get(), side < 0 ? pos.start(depth) : pos.end(depth)));
    send(dispatch, tr);
  }
  return true;
}

bool collapse_selection(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  if (!sel.is_multi()) return false;
  if (dispatch) {
    Transaction tr = state.tr();
    tr.set_selection(sel.main());
    send(dispatch, tr);
  }
  return true;
}

// ------------------------------------------------------------------------------------------
// Marks

// The cursor that stored marks apply to: a text cursor, or the primary one when all parts are text cursors.
static const ResolvedPos* stored_mark_cursor(const Selection& sel) {
  if (sel.is_text()) return sel.cursor();
  if (!sel.is_multi() || !sel.empty()) return nullptr;
  for (u32 i = 0; i < sel.part_count(); i++)
    if (!sel.part(i).is_text()) return nullptr;
  return &sel.head_pos();
}

struct PosRange {
  ResolvedPos from, to;
};

// Calls f(from, to) for each piece of [from, to] that toggle_mark changes. With enter_atoms the
// piece is the whole range. Otherwise the range is cut around each inline atom with content that
// lies wholly inside it: a piece ends one position into the atom and the next one starts at the end
// of the atom's content. The last piece is dropped when it is empty.
template<typename F> static void for_each_mark_piece(const Node* doc, i32 from, i32 to, bool enter_atoms, F&& f) {
  if (enter_atoms) {
    f(from, to);
    return;
  }
  i32 start = from;
  doc->nodes_between(from, to, [&](const Node* node, i32 pos, const Node*, i32) {
    if (!node->is_inline() || !node->is_atom() || !node->content_size()) return true;
    if (pos < from || pos + node->node_size() > to) return true;
    f(start, pos + 1);
    start = pos + node->node_size() - 1;
    return false;
  });
  if (start < to) f(start, to);
}

static i32 leading_space(Str s) {
  i32 n = 0;
  while ((usize)n < s.len() && category_at(s, (u32)n) == CatSpace) {
    u32 cp;
    n += (i32)utf8_decode(s.ptr + n, s.len() - (usize)n, &cp);
  }
  return n;
}

static i32 trailing_space(Str s) {
  // Scan forward, remembering where the trailing whitespace run starts.
  i32 run = -1;
  for (usize i = 0; i < s.len();) {
    u32 cp;
    u32 n = utf8_decode(s.ptr + i, s.len() - i, &cp);
    if (category_at(s, (u32)i) == CatSpace) {
      if (run < 0) run = (i32)i;
    } else {
      run = -1;
    }
    i += n;
  }
  return run < 0 ? 0 : (i32)s.len() - run;
}

static bool only_space(Str s) { return leading_space(s) == (i32)s.len(); }

// Moves the ends of the piece [*from, *to] (resolved in r) past the whitespace of the text right
// after its start and right before its end, unless the piece would end up empty.
static void trim_mark_piece(const PosRange& r, i32* from, i32* to) {
  i32 lead = 0, trail = 0;
  const Node* after = r.from.child_after();
  if (after && after->is_text()) lead = leading_space(sub(after->text(), (usize)r.from.text_offset()));
  const Node* before = r.to.child_before();
  if (before && before->is_text()) {
    i32 offset = r.to.text_offset();
    trail = trailing_space(offset ? sub(before->text(), 0, (usize)offset) : before->text());
  }
  if (*from + lead < *to) {
    *from += lead;
    *to -= trail;
  }
}

bool toggle_mark_named(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const MarkType* type = state.schema()->mark_type(cstr((const char*)self.p));
  if (!type) return false;
  Command c = self;
  c.p = type;
  return toggle_mark(c, state, dispatch, view);
}

bool toggle_mark(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const MarkType* type = (const MarkType*)self.p;
  const Attrs* attrs = (const Attrs*)self.q;
  bool remove_when_present = self.a != 0, enter_atoms = self.b != 0, include_whitespace = self.c != 0;
  const Selection& sel = state.selection;
  const Node* doc = state.doc.get();
  // The ranges: those of a custom selection, else one per part.
  u32 count = sel.is_custom() ? sel.range_count() : sel.part_count();
  auto range_at = [&](u32 i) {
    if (sel.is_custom()) return sel.range(i);
    const Selection& part = sel.part(i);
    return SelRange{part.from(), part.to()};
  };
  bool allowed = false;
  for (u32 i = 0; i < count && !allowed; i++) {
    SelRange r = range_at(i);
    if (doc->inline_content() && doc->type->allows_mark_type(type) && !resolve(doc, r.from).depth) {
      allowed = true;
      break;
    }
    doc->nodes_between(r.from, r.to, [&](const Node* node, i32 pos, const Node*, i32) {
      if (allowed) return false;
      if (!enter_atoms && node->is_inline() && node->is_atom() && pos >= r.from && pos + node->node_size() <= r.to) return false;
      allowed = node->inline_content() && node->type->allows_mark_type(type);
      return !allowed;
    });
  }
  if (!allowed) return false;

  if (const ResolvedPos* cursor = stored_mark_cursor(sel)) {
    if (dispatch) {
      MarkSetRef own;
      const MarkSet* current = state.stored_marks.get();
      if (!state.has_stored_marks) {
        own = cursor->marks();
        current = own.get();
      }
      Transaction tr = state.tr();
      if (type->is_in_set(current)) {
        tr.remove_stored_mark(type);
      } else {
        MarkRef mark = type->create(attrs);
        tr.add_stored_mark(mark.get());
      }
      (*dispatch)(tr);
    }
    return true;
  }
  if (sel.empty()) return false;

  bool add = false;
  if (remove_when_present) {
    bool present = false;
    for (u32 i = 0; i < count && !present; i++) {
      SelRange r = range_at(i);
      for_each_mark_piece(doc, r.from, r.to, enter_atoms, [&](i32 from, i32 to) {
        if (!present) present = doc->range_has_mark(from, to, type);
      });
    }
    add = !present;
  } else {
    // Add when some node in a piece lacks the mark where its parent allows it and no existing mark
    // excludes it (text that is only whitespace inside the piece does not count).
    auto excluded_by = [](const MarkType* mt, const MarkSet* marks) {
      for (u32 i = 0, n = set_count(marks); i < n; i++) {
        const MarkType* other = marks->items()[i]->type;
        if (other->excludes(mt) && !mt->excludes(other)) return true;
      }
      return false;
    };
    for (u32 i = 0; i < count && !add; i++) {
      SelRange r = range_at(i);
      for_each_mark_piece(doc, r.from, r.to, enter_atoms, [&](i32 from, i32 to) {
        doc->nodes_between(from, to, [&](const Node* node, i32 pos, const Node* parent, i32) {
          if (add) return false;
          if (type->is_in_set(node->marks) || !parent->type->allows_mark_type(type) || excluded_by(type, node->marks))
            return true;
          if (!node->is_text()) {
            add = true;
          } else {
            i32 start = max(from, pos) - pos, end = min(to, pos + node->node_size()) - pos;
            add = !only_space(sub(node->text(), (usize)start, (usize)(end - start)));
          }
          return !add;
        });
      });
    }
  }

  return commit(state, dispatch, [&](Transaction& tr) {
    bool ok = true;
    if (!add) {
      for (u32 i = 0; i < count && ok; i++) {
        SelRange r = range_at(i);
        for_each_mark_piece(doc, r.from, r.to, enter_atoms, [&](i32 from, i32 to) {
          if (ok) ok = tr.remove_mark(from, to, type);
        });
      }
      return ok;
    }
    MarkRef mark = type->create(attrs);
    for (u32 i = 0; i < count && ok; i++) {
      SelRange r = range_at(i);
      for_each_mark_piece(doc, r.from, r.to, enter_atoms, [&](i32 from, i32 to) {
        if (!ok) return;
        if (!include_whitespace) trim_mark_piece(PosRange{resolve(doc, from), resolve(doc, to)}, &from, &to);
        ok = tr.add_mark(from, to, mark.get());
      });
    }
    return ok;
  });
}

// ------------------------------------------------------------------------------------------
// Auto join

struct AutoJoinCtx {
  const AutoJoin* spec;
  const DispatchFn* outer;
};

// Adds the joins of auto_join to tr: in the ranges tr changed, adjacent children of the same type
// that the predicate accepts are joined, from the last position to the first.
static void add_auto_joins(Transaction& tr, JoinPred joinable) {
  Array<i32> ranges;  // from, to pairs in the document after the steps so far
  for (u32 j = 0; j < tr.steps.len; j++) {
    StepMap map = tr.steps[j].get_map();
    for (u32 k = 0; k < ranges.len; k++) ranges[k] = map.map(ranges[k]);
    map.for_each([&](i32, i32, i32 new_start, i32 new_end) {
      ranges.push(new_start);
      ranges.push(new_end);
    });
  }
  Array<i32> kept;  // the positions to join, ascending, each once
  const Node* doc = tr.doc.get();
  for (u32 k = 0; k + 1 < ranges.len; k += 2) {
    i32 from = ranges[k], to = ranges[k + 1];
    ResolvedPos start = resolve(doc, from);
    i32 depth = start.shared_depth(to);
    const Node* parent = start.node(depth);
    i32 pos = start.after(depth + 1);
    for (i32 i = start.index_after(depth); i < parent->child_count() && pos <= to; i++) {
      const Node* node = parent->child(i);
      if (i > 0) {
        // Positions mostly come in ascending order: one past the last kept goes at the end, after
        // one compare. Otherwise a binary search finds its slot.
        u32 slot = kept.len;
        if (slot && pos <= kept[slot - 1]) {
          u32 lo = 0, hi = slot - 1;  // kept[hi] >= pos
          while (lo < hi) {
            u32 mid = (lo + hi) / 2;
            if (kept[mid] < pos) lo = mid + 1;
            else hi = mid;
          }
          slot = lo;
        }
        const Node* prev = parent->child(i - 1);
        if ((slot == kept.len || kept[slot] != pos) && prev->type == node->type && !prev->is_atom() && joinable(prev, node))
          kept.insert(slot, pos);
      }
      pos += node->node_size();
    }
  }
  for (u32 i = kept.len; i-- > 0;)
    if (can_join(tr.doc.get(), kept[i])) tr.join(kept[i]);
}

bool auto_join(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const AutoJoin* spec = (const AutoJoin*)self.p;
  if (!dispatch) return (*spec->command)(state, nullptr, view);
  AutoJoinCtx ctx{spec, dispatch};
  DispatchFn joined = [ctx](Transaction& tr) {
    if (tr.is_generic()) add_auto_joins(tr, ctx.spec->joinable);
    (*ctx.outer)(tr);
  };
  return (*spec->command)(state, &joined, view);
}

// ------------------------------------------------------------------------------------------
// Caret movement

struct MoveCtx {
  const EditorState* state;
  const Selection* part;
  i32 dir;
  CaretUnit unit;
  bool extend;
  WordStyle style;
  ViewLike* view;
};

static Selection default_move(const CaretNext* next) {
  const MoveCtx& c = *(const MoveCtx*)next->ctx;
  const Selection& part = *c.part;
  switch (c.unit) {
    case CaretUnit::Char:
    case CaretUnit::Word:
      return move_horizontally(part, c.dir, c.unit == CaretUnit::Word ? StepUnit::Word : StepUnit::Char, c.extend, c.style);
    case CaretUnit::Line:
      if (c.view && c.view->vertical_move) return c.view->vertical_move(c.view, *c.state, part, c.dir, c.extend);
      return vertical_step(part, c.dir, c.extend);
    case CaretUnit::LineBoundary: {
      bool text = part.is_text();
      const ResolvedPos& pos = text ? part.head_pos() : c.dir > 0 ? part.to_pos() : part.from_pos();
      if (!is_caret_pos(pos)) return Selection();
      i32 depth = textblock_depth(pos);
      if (depth < 0) return Selection();
      i32 measured;
      bool has = c.view && c.view->line_boundary && c.view->line_boundary(c.view, *c.state, pos.pos, c.dir, &measured);
      ResolvedPos target = snap_caret(resolve(c.state->doc.get(), has ? measured : c.dir > 0 ? pos.end(depth) : pos.start(depth)), c.dir);
      if (c.extend) return text_between(text ? part.anchor_pos() : c.dir > 0 ? part.from_pos() : part.to_pos(), target);
      return text_selection(target);
    }
  }
  return Selection();
}

// Runs the caret_move hooks for one selection part, then the default movement.
static Selection hooked_move(const MoveCtx& ctx) {
  CaretNext next{default_move, &ctx};
  const Array<const Plugin*>& hooks = ctx.state->config->caret_move[0];
  for (const Plugin* p : hooks) {
    CaretDecision d = p->spec.props.caret_move(p, *ctx.state, *ctx.part, ctx.dir, ctx.unit, ctx.extend, next);
    if (d.kind == CaretDecision::Block) return Selection();
    if (d.kind == CaretDecision::Move) return d.sel;
  }
  return next.get();
}

// Moves every part of the selection with f (a null result keeps a part). Fails when no part moves.
template<typename F> static bool move_parts(const EditorState& state, const DispatchFn* dispatch, F&& f) {
  const Selection& sel = state.selection;
  if (sel.part_count() == 1) {
    Selection next = f(sel);
    if (!next || next.eq(sel)) return false;
    if (dispatch) {
      Transaction tr = state.tr();
      tr.set_selection(next);
      send(dispatch, tr);
    }
    return true;
  }
  Array<Selection> out;
  bool moved = false;
  for (u32 i = 0; i < sel.part_count(); i++) {
    Selection next = f(sel.part(i));
    if (next && !next.eq(sel.part(i))) {
      if (!dispatch) return true;
      moved = true;
      out.push(next);
    } else {
      out.push(sel.part(i));
    }
  }
  if (!moved) return false;
  Transaction tr = state.tr();
  tr.set_selection(multi_selection(out.slice(), (i32)sel.primary()));
  send(dispatch, tr);
  return true;
}

bool move_caret(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  i32 dir = self.a;
  CaretUnit unit = (self.b & 0xFF) == (i32)StepUnit::Word ? CaretUnit::Word : CaretUnit::Char;
  bool extend = (self.b & 0x100) != 0;
  WordStyle style = (WordStyle)self.c;
  return move_parts(state, dispatch, [&](const Selection& part) {
    MoveCtx ctx{&state, &part, dir, unit, extend, style, view};
    return hooked_move(ctx);
  });
}

bool arrow(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  i32 ltr = self.a < 0 ? -1 : 1;
  CaretUnit unit = (self.b & 0xFF) == (i32)StepUnit::Word ? CaretUnit::Word : CaretUnit::Char;
  bool extend = (self.b & 0x100) != 0;
  WordStyle style = (WordStyle)self.c;
  return move_parts(state, dispatch, [&](const Selection& part) {
    i32 dir = view && view->rtl_at && view->rtl_at(view, part.head()) ? -ltr : ltr;
    MoveCtx ctx{&state, &part, dir, unit, extend, style, view};
    return hooked_move(ctx);
  });
}

bool move_vertically(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  i32 dir = self.a;
  bool extend = self.b != 0;
  return move_parts(state, dispatch, [&](const Selection& part) {
    MoveCtx ctx{&state, &part, dir, CaretUnit::Line, extend, kDefaultWordStyle, view};
    return hooked_move(ctx);
  });
}

bool move_line_boundary(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  i32 dir = self.a;
  bool extend = self.b != 0;
  return move_parts(state, dispatch, [&](const Selection& part) {
    MoveCtx ctx{&state, &part, dir, CaretUnit::LineBoundary, extend, kDefaultWordStyle, view};
    return hooked_move(ctx);
  });
}

bool move_doc_boundary(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  i32 dir = self.a;
  bool extend = self.b != 0;
  const Selection& sel = state.selection;
  const Node* doc = state.doc.get();
  Selection target;
  if (extend) {
    const Selection& main = sel.main();
    const ResolvedPos& anchor = main.is_text() ? main.anchor_pos() : dir > 0 ? main.from_pos() : main.to_pos();
    target = text_between(anchor, resolve(doc, dir > 0 ? doc->content_size() : 0));
  } else {
    target = dir > 0 ? selection_at_end(doc) : selection_at_start(doc);
  }
  if (target.eq(sel)) return false;
  if (dispatch) {
    Transaction tr = state.tr();
    tr.set_selection(target);
    send(dispatch, tr);
  }
  return true;
}

bool add_cursor_vertical(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  i32 dir = self.a;
  const Selection& sel = state.selection;
  const Selection& main = sel.main();
  Selection from = main.is_text() && !main.empty() ? text_selection(main.head_pos()) : main;
  MoveCtx ctx{&state, &from, dir, CaretUnit::Line, false, kDefaultWordStyle, view};
  Selection moved = hooked_move(ctx);
  if (!moved || moved.eq(from)) return false;
  if (dispatch) {
    Array<Selection> parts;
    for (u32 i = 0; i < sel.part_count(); i++) parts.push(sel.part(i));
    parts.push(moved);
    Transaction tr = state.tr();
    tr.set_selection(multi_selection(parts.slice(), (i32)sel.part_count()));
    send(dispatch, tr);
  }
  return true;
}

}  // namespace cmd

const NodeType* default_block_at(const ContentMatch* match) {
  for (const ContentEdge& e : match->edges)
    if (e.type->is_textblock && !e.type->has_required_attrs()) return e.type;
  return nullptr;
}

Selection vertical_step(const Selection& sel, i32 dir, bool extend) {
  const Node* doc = sel.doc();
  if (sel.is_all()) return extend ? Selection() : dir > 0 ? selection_at_end(doc) : selection_at_start(doc);
  bool text = sel.is_text();
  const ResolvedPos& pos = text ? sel.head_pos() : dir > 0 ? sel.to_pos() : sel.from_pos();
  const ResolvedPos& anchor = text ? sel.anchor_pos() : dir > 0 ? sel.from_pos() : sel.to_pos();
  i32 depth = is_caret_pos(pos) ? textblock_depth(pos) : -1;
  if (depth < 0) {
    Selection next = block_stop(pos, dir, sel.is_gap(), extend);
    if (!next) return Selection();
    return extend ? text_between(anchor, next.head_pos()) : next;
  }
  Selection next = block_stop(resolve(doc, dir > 0 ? pos.after(depth) : pos.before(depth)), dir, false, extend);
  ResolvedPos target;
  if (!next) {
    target = resolve(doc, dir > 0 ? pos.end(depth) : pos.start(depth));
  } else if (next.is_text()) {
    const ResolvedPos& n = next.head_pos();
    i32 column = pos.pos - pos.start(depth);
    target = snap_caret(resolve(doc, n.start() + min(column, n.parent()->content_size())), -1);
  } else {
    return next;
  }
  if (extend) return text_between(anchor, target);
  return text_selection(target);
}

}  // namespace iw::model
