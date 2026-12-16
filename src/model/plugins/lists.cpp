// Lists, state-level parts.
#include "model/plugins/lists.h"
#include "format/html.h"
#include "format/markdown_format.h"
#include "model/keymap.h"

namespace iw::model {

// ------------------------------------------------------------------------------------------
// Helpers

bool is_list(const Node* node) {
  if (!node) return false;
  Str n = node->type->name;
  return n == Str("bullet_list") || n == Str("ordered_list") || n == Str("task_list");
}

bool is_list_item(const Node* node) {
  if (!node) return false;
  Str n = node->type->name;
  return n == Str("list_item") || n == Str("task_item");
}

const NodeType* item_type_for(const NodeType* list_type) {
  return list_type->schema->node_type(list_type->name == Str("task_list") ? Str("task_item") : Str("list_item"));
}

// New items: task items start unchecked.
static AttrsRef item_attrs_for(const NodeType* item_type) {
  if (item_type->name != Str("task_item")) return AttrsRef();
  return item_type->with_attr(nullptr, "checked", false);
}

static bool is_list_pair(const Node* before, const Node*) { return is_list(before); }

// Block range predicate: lists (a parent whose first child is an item).
static bool list_range(const Node* node, const void*) { return node->child_count() > 0 && is_list_item(node->first_child()); }

static NodeRange node_range(const ResolvedPos& from, const ResolvedPos& to, i32 depth) {
  NodeRange r;
  r.from = from;
  r.to = to;
  r.depth = depth;
  return r;
}

bool in_list_item(const EditorState& state) {
  const ResolvedPos& head = state.selection.head_pos();
  for (i32 d = head.depth; d > 0; d--)
    if (is_list_item(head.node(d))) return true;
  return false;
}

// ------------------------------------------------------------------------------------------
// Moving a run of nodes

// How many nodes deep an empty chain is (each node the only child of the one above).
static i32 chain_depth(const Node* chain) {
  i32 depth = 0;
  for (; chain; chain = chain->first_child()) depth++;
  return depth;
}

// Moves the run of siblings [run_from, run_to) back to `at`, in one step that only moves node
// boundaries: it fails when anything but boundaries lies between `at` and the run. The run goes to
// the end of the node at depth `level` around `at`, into `wrapper` when there is one (an empty
// chain of nodes; the run goes into the innermost). The nodes around `at` below that level close
// before the run, and what follows the run stays in the node at the run's depth around `at`. False
// when `level` is not between the run's depth and `at`'s. Example: `at` at the end of the item
// before a run of items, `level` that item's depth and a list as the wrapper: the run becomes a list
// nested at the end of that item.
static bool move_run(Transaction& tr, i32 at, i32 run_from, i32 run_to, i32 level, const Node* wrapper = nullptr) {
  ResolvedPos dest = resolve(tr.doc.get(), at);
  i32 run_depth = resolve(tr.doc.get(), run_from).depth;
  if (level < run_depth || level > dest.depth) return false;
  // The slice holds the nodes around `at` below the run's depth, open at its start (the step keeps
  // the document's own nodes there), and the wrapper at `level`.
  Fragment content;
  for (i32 d = dest.depth;; d--) {
    if (d == level && wrapper) content = content.append(Fragment::from_node(wrapper));
    if (d == run_depth) break;
    NodeRef copy = dest.node(d)->copy(content);
    content = Fragment::from_node(copy.get());
  }
  i32 insert = dest.depth - level + chain_depth(wrapper);
  return tr.step(replace_around_step(at, run_to, run_from, run_to, DocSlice{content, dest.depth - run_depth, 0}, insert, true));
}

bool wrap_in_list(const EditorState& state, const DispatchFn* dispatch, const NodeType* list_type, const Attrs* attrs) {
  const ResolvedPos& from = state.selection.from_pos();
  const ResolvedPos& to = state.selection.to_pos();
  NodeRange blocks;
  if (!block_range(from, to, &blocks)) return false;
  i32 depth = blocks.depth;
  i32 dest_pos = blocks.start();
  NodeRange wrap_site = blocks;
  if (depth >= 2 && blocks.start_index() == 0 && from.node(depth - 1)->type->compatible_content(list_type)) {
    if (from.index(depth - 1) == 0) return false;
    dest_pos = blocks.start() - 2;
    ResolvedPos prev_end = resolve(state.doc.get(), dest_pos);
    if (prev_end.depth < depth) return false;
    wrap_site = node_range(prev_end, prev_end, depth);
    blocks = node_range(from, resolve(state.doc.get(), to.end(depth)), depth);
  }
  Array<Wrapper> wrappers;
  if (!find_wrapping(wrap_site, list_type, attrs, wrappers, &blocks)) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    NodeRef shell;
    for (usize i = wrappers.len; i-- > 0;) {
      shell = shell ? wrappers[i].type->create_with(wrappers[i].attrs.get(), shell.get())
                    : wrappers[i].type->create(wrappers[i].attrs.get());
    }
    if (!move_run(tr, dest_pos, blocks.start(), blocks.end(), depth, shell.get())) return false;
    i32 entry_levels = 0;
    for (usize i = wrappers.len; i-- > 0 && wrappers[i].type != list_type;) entry_levels++;
    if (entry_levels > 0 && blocks.start_index() + 1 < blocks.end_index()) {
      const NodeType* entry_type = wrappers[wrappers.len - (usize)entry_levels].type;
      Wrapper entry_wrap{entry_type, item_attrs_for(entry_type)};
      Slice<const Wrapper> entry_spec(&entry_wrap, 1);
      i32 mapped = 0;
      for (i32 i = blocks.start_index(); i + 1 < blocks.end_index(); i++) {
        i32 sz = blocks.parent()->child(i)->node_size();
        mapped = (i == blocks.start_index()) ? tr.mapping.map(blocks.start() + sz) : mapped + sz;
        if (can_split(tr.doc.get(), mapped, entry_levels)) {
          u32 before = tr.mapping.len();
          tr.split(mapped, entry_levels, entry_spec);
          mapped = tr.mapping.view(before).map(mapped);
        }
      }
    }
    return true;
  });
}

// Changes the kind of the list at pos, converting its direct items (bullet to task and back).
static bool convert_list(const EditorState& state, const DispatchFn* dispatch, i32 pos, const NodeType* list_type, const Attrs* attrs) {
  const Node* list = state.doc->node_at(pos);
  if (!list) return false;
  const NodeType* item_type = item_type_for(list_type);
  if (!item_type) return false;
  AttrsRef new_item_attrs = item_attrs_for(item_type);
  Array<NodeRef> items;
  Array<const Node*> raw;
  list->for_each([&](const Node* item, i32, i32) {
    items.push(item_type->create(item->type == item_type ? item->attrs() : new_item_attrs.get(), &item->content(), item->marks));
    raw.push(items.last().get());
  });
  AttrsRef list_attrs(attrs);
  if (!attrs && list_type->has_required_attrs()) return false;
  NodeRef next = list_type->create_checked(list_attrs.get(), Fragment::from_array(raw.slice()), list->marks);
  if (!next) return false;
  ResolvedPos rpos = resolve(state.doc.get(), pos);
  if (!rpos.parent()->can_replace_with(rpos.index(), rpos.index() + 1, list_type)) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    if (!tr.replace_with(pos, pos + list->node_size(), next.get())) return false;
    // The new list has the same size and structure: the selection's positions are still valid.
    tr.set_selection(state.selection.bookmark().resolve(tr.doc.get()));
    return true;
  });
}

// Lifts a nested run of entries into an enclosing outer list, carrying trailing sibling entries
// inside the last lifted entry and joining adjacent same-type sublists at the seam.
static bool lists_elevate_run(Transaction& tr, const NodeRange& run) {
  i32 list_end = run.to.end(run.depth);
  i32 tail_dest = run.end() - 1;
  bool moved_tail = run.end() < list_end;
  if (moved_tail) {
    NodeRef shell = run.parent()->copy(Node::empty_fragment());
    if (!move_run(tr, tail_dest, run.end(), list_end, run.depth + 1, shell.get())) return false;
  }
  NodeRange current = moved_tail ? node_range(resolve(tr.doc.get(), run.from.pos), resolve(tr.doc.get(), run.to.pos), run.depth)
                                 : run;
  i32 target = 0;
  if (!lift_target(current, &target)) return false;
  u32 before_lift = tr.mapping.len();
  if (!tr.lift(current, target)) return false;
  if (moved_tail) {
    ResolvedPos seam = resolve(tr.doc.get(), tr.mapping.view(before_lift).map(tail_dest));
    const Node* left = seam.child_before();
    const Node* right = seam.child_after();
    if (left && right && left->type == right->type && can_join(tr.doc.get(), seam.pos)) {
      tr.join(seam.pos);
    }
  }
  return true;
}

// Unwraps a run of entries out of a list into its non-entry parent, merging multi-entry runs
// before lifting so the enclosing list splits cleanly around the unwrapped blocks.
static bool lists_unwrap_run(Transaction& tr, const NodeRange& run) {
  const Node* list = run.parent();
  i32 start_idx = run.start_index();
  i32 end_idx = run.end_index();
  if (end_idx - start_idx > 1) {
    i32 seam = run.end();
    for (i32 i = end_idx - 1; i > start_idx; i--) {
      seam -= list->child(i)->node_size();
      if (!tr.maybe_step(replace_step(seam - 1, seam + 1, DocSlice(), true)).ok()) {
        tr.delete_(seam - 1, seam + 1);
      }
    }
  }
  i32 entry_start = run.start();
  const Node* merged = tr.doc->node_at(entry_start);
  if (!merged || tr.mapping.map(run.end()) != entry_start + merged->node_size()) return false;
  ResolvedPos at = resolve(tr.doc.get(), entry_start);
  const Node* parent = at.node(-1);
  i32 idx = at.index(-1);
  const ContentMatch* cur = parent->content_match_at(idx);
  if (!cur) return false;
  if (start_idx > 0) {
    cur = cur->match_type(list->type);
    if (!cur || (!parent->type->all_marks && !parent->type->allows_marks(list->marks))) return false;
  }
  cur = cur->match_fragment(merged->content());
  if (!cur) return false;
  if (end_idx < list->child_count()) {
    cur = cur->match_type(list->type);
    if (!cur || (!parent->type->all_marks && !parent->type->allows_marks(list->marks))) return false;
  }
  const ContentMatch* tail = cur->match_tail(parent->content(), idx + 1, parent->content_match_at(idx + 1));
  if (!tail || !tail->valid_end) return false;
  if (!parent->type->all_marks) {
    bool marks_ok = true;
    merged->for_each([&](const Node* child, i32, i32) {
      if (!parent->type->allows_marks(child->marks)) marks_ok = false;
    });
    if (!marks_ok) return false;
  }
  i32 entry_end = entry_start + merged->node_size();
  NodeRange interior =
      node_range(resolve(tr.doc.get(), entry_start + 1), resolve(tr.doc.get(), entry_end - 1), run.depth + 1);
  return tr.lift(interior, run.depth - 1);
}

// ------------------------------------------------------------------------------------------
// Enter

// What Enter does in a list item.
enum class ItemEnter { Refuse, Split, LeaveNested };

// Enter splits the item at the selection, except in an empty block that ends its item. There, in
// the last item of a list nested in an item, the empty block leaves the nested list; elsewhere
// Enter is refused here and lift_list_item takes the item out of its list.
static ItemEnter classify_enter(const Selection& sel) {
  const ResolvedPos& from = sel.from_pos();
  if (sel.is_node() && sel.node()->is_block()) return ItemEnter::Refuse;
  if (from.depth < 2 || !from.same_parent(sel.to_pos())) return ItemEnter::Refuse;
  const Node* block = from.parent();
  if (!block->is_textblock() || block->type->code || !is_list_item(from.node(-1))) return ItemEnter::Refuse;
  if (block->content_size() > 0 || from.index_after(-1) < from.node(-1)->child_count()) return ItemEnter::Split;
  bool nested = from.depth >= 4 && is_list_item(from.node(-3));
  bool last_item = from.index_after(-2) == from.node(-2)->child_count();
  return nested && last_item ? ItemEnter::LeaveNested : ItemEnter::Refuse;
}

// Exits a nested list from an empty trailing textblock into a fresh outer entry, moving any
// trailing sibling blocks of the enclosing entry after the fresh entry's default leading block.
static bool lists_exit_nested(Transaction& tr, const ResolvedPos& from) {
  i32 depth = from.depth;
  i32 outer_depth = depth - 3;
  const Node* outer_entry = from.node(outer_depth);

  i32 drop_depth = depth;
  while (drop_depth > depth - 2 && from.node(drop_depth - 1)->child_count() == 1) {
    drop_depth--;
  }

  AttrsRef fresh_attrs = item_attrs_for(outer_entry->type);
  NodeRef fresh = outer_entry->type->create_and_fill(fresh_attrs.get());
  if (!fresh) return false;

  Fragment close_tail;
  i32 fill_size = 0;
  if (drop_depth == depth - 2 && !outer_entry->content_match_at(from.index(outer_depth))->valid_end) {
    if (!outer_entry->content_match_at(from.index(outer_depth))->fill_before(Node::empty_fragment(), true, &close_tail))
      return false;
    fill_size = close_tail.size();
  }

  NodeRef outer_close;
  for (i32 d = drop_depth - 1; d >= outer_depth; d--) {
    outer_close = outer_close ? from.node(d)->copy(Fragment::from_node(outer_close.get()))
                              : from.node(d)->copy(close_tail);
  }
  const Node* pair[2] = {outer_close.get(), fresh.get()};
  i32 open_start = drop_depth - outer_depth;
  DocSlice slice{Fragment::from_array({pair, 2}), open_start, 0};

  i32 replace_from = from.before(drop_depth);
  i32 replace_to = from.after(outer_depth);
  i32 gap_from = from.after(depth - 2);
  i32 gap_to = from.end(outer_depth);
  if (gap_from == gap_to) {
    if (!tr.step(replace_step(replace_from, replace_to, slice))) return false;
  } else {
    if (!tr.step(replace_around_step(replace_from, replace_to, gap_from, gap_to, slice, slice.size() - 1, false)))
      return false;
  }

  i32 fresh_pos = replace_from + open_start + fill_size;
  tr.set_selection(selection_near(resolve(tr.doc.get(), fresh_pos + 1), 1));
  return true;
}

// Splits a list entry at the text selection, resetting checked state on the fresh entry.
static bool lists_divide_entry(const EditorState& state, const DispatchFn* dispatch) {
  const ResolvedPos& from = state.selection.from_pos();
  const ResolvedPos& to = state.selection.to_pos();
  const Node* entry = from.node(-1);
  bool at_end = to.pos == from.end();
  bool at_start = !at_end && from.parent_offset == 0 && from.index(-1) == 0;
  bool is_task = entry->type->name == Str("task_item");
  bool checked = is_task && entry->attr("checked").bool_or(false);

  Wrapper lower[2];
  lower[0].type = entry->type;
  if (checked && !at_start) {
    lower[0].attrs = entry->type->with_attr(entry->attrs(), "checked", false);
  } else {
    lower[0].attrs = AttrsRef(entry->attrs());
  }
  if (at_end) {
    lower[1].type = entry->content_match_at(0)->default_type();
  }
  Slice<const Wrapper> types_after(lower, 2);

  if (from.pos == to.pos) {
    if (!can_split(state.doc.get(), from.pos, 2, types_after)) return false;
    if (!dispatch && !state.config->has_guard()) return true;
  }

  Transaction tr = state.tr();
  if (from.pos != to.pos) {
    if (!tr.delete_(from.pos, to.pos)) return false;
    if (!can_split(tr.doc.get(), from.pos, 2, types_after)) return false;
    if (!dispatch && !state.config->has_guard()) return true;
  }
  if (!tr.split(from.pos, 2, types_after)) return false;
  if (checked && at_start) {
    tr.set_node_attribute(from.before(-1), "checked", false);
  }
  return commit_built(state, dispatch, tr);
}

// ------------------------------------------------------------------------------------------
// Commands

namespace cmd {

bool wrap_in_list(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const NodeType* type = state.schema()->node_type(cstr((const char*)self.p));
  return type && model::wrap_in_list(state, dispatch, type, (const Attrs*)self.q);
}

static bool toggle_list_inner(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const NodeType* list_type = state.schema()->node_type(cstr((const char*)self.p));
  if (!list_type) return false;
  const Attrs* attrs = (const Attrs*)self.q;
  const ResolvedPos& from = state.selection.from_pos();
  NodeRange range;
  if (!block_range(from, state.selection.to_pos(), &range)) return false;
  i32 list_depth = -1;
  for (i32 d = range.depth; d >= 0; d--) {
    if (is_list(from.node(d))) {
      list_depth = d;
      break;
    }
  }
  if (list_depth >= 0 && range.depth - list_depth <= 1) {
    if (from.node(list_depth)->type == list_type) return lift_list_item(self, state, dispatch, view);
    return convert_list(state, dispatch, from.before(list_depth), list_type, attrs);
  }
  return model::wrap_in_list(state, dispatch, list_type, attrs);
}

bool toggle_list(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  Command inner{.run = toggle_list_inner, .p = self.p, .q = self.q};
  AutoJoin join{&inner, is_list_pair};
  return model::auto_join(&join)(state, dispatch, view);
}

bool split_list_item(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  switch (classify_enter(state.selection)) {
    case ItemEnter::Refuse: return false;
    case ItemEnter::LeaveNested:
      return commit(state, dispatch, [&](Transaction& tr) { return lists_exit_nested(tr, state.selection.from_pos()); });
    case ItemEnter::Split: return lists_divide_entry(state, dispatch);
  }
  return false;
}

bool lift_list_item(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const ResolvedPos& from = state.selection.from_pos();
  NodeRange run;
  if (!block_range(from, state.selection.to_pos(), &run, list_range) || run.depth == 0) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    return is_list_item(from.node(run.depth - 1)) ? lists_elevate_run(tr, run) : lists_unwrap_run(tr, run);
  });
}

bool sink_list_item(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const ResolvedPos& from = state.selection.from_pos();
  NodeRange run;
  if (!block_range(from, state.selection.to_pos(), &run, list_range)) return false;
  if (run.start_index() == 0) return false;
  const Node* list = run.parent();
  const Node* host = list->child(run.start_index() - 1);
  if (!is_list_item(host)) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    const Node* tail = host->last_child();
    i32 host_end = run.start() - 1;
    if (tail && tail->type == list->type) {
      i32 tail_end = host_end - 1;
      if (!move_run(tr, tail_end, run.start(), run.end(), run.depth + 2)) return false;
    } else {
      NodeRef nested;
      if (!list->type->attrs.len || list->type->default_attrs) {
        nested = list->type->create(nullptr);
      } else {
        AttrsRef nested_attrs(list->attrs());
        if (list->type->attr_index("start") >= 0) {
          AttrsRef reset = list->type->with_attr(nested_attrs.get(), "start", 1);
          if (reset) nested_attrs = move(reset);
        }
        nested = list->type->create(nested_attrs.get());
      }
      if (!move_run(tr, host_end, run.start(), run.end(), run.depth + 1, nested.get())) return false;
    }
    return true;
  });
}

bool lift_empty_list_item(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const Selection& sel = state.selection;
  if (!sel.is_text() || !sel.empty()) return false;
  const ResolvedPos& c = sel.from_pos();
  if (c.depth < 2 || c.parent()->content_size() || !c.parent()->is_textblock() || c.parent()->type->code || !is_list_item(c.node(-1)))
    return false;
  return lift_list_item(self, state, dispatch, view);
}

bool backspace_list_item(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const Selection& sel = state.selection;
  if (!sel.is_text() || !sel.empty()) return false;
  const ResolvedPos& c = sel.from_pos();
  if (c.parent_offset > 0 || c.depth < 2 || c.parent()->type->code || !c.parent()->is_textblock()) return false;
  if (!is_list_item(c.node(-1)) || c.index(-1) != 0) return false;
  if (c.index(-2) == 0) return lift_list_item(self, state, dispatch, view);
  return model::join_textblock_backward()(state, dispatch, view);
}

bool toggle_task_checked(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  Array<i32> positions;
  auto add = [&](i32 pos) {
    for (i32 p : positions)
      if (p == pos) return;
    positions.push(pos);
  };
  const Selection& sel = state.selection;
  for (u32 r = 0; r < sel.range_count(); r++) {
    SelRange range = sel.range(r);
    ResolvedPos from = resolve(state.doc.get(), range.from);
    for (i32 d = from.depth; d > 0; d--) {
      if (from.node(d)->type->name == Str("task_item")) {
        add(from.before(d));
        break;
      }
    }
    state.doc->nodes_between(range.from, range.to, [&](const Node* node, i32 pos, const Node*, i32) {
      if (node->type->name == Str("task_item") && pos >= range.from) add(pos);
      return true;
    });
  }
  if (!positions.len) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    bool target = !state.doc->node_at(positions[0])->attr("checked").truthy();
    for (i32 pos : positions) tr.set_node_attribute(pos, "checked", target);
    return true;
  });
}

bool tab_in_list(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  bool moved = self.a > 0 ? sink_list_item(self, state, dispatch, view) : lift_list_item(self, state, dispatch, view);
  return moved || in_list_item(state);
}

}  // namespace cmd

// ------------------------------------------------------------------------------------------
// Input rules

// After wrapping at pos, joins the list of type around it with same-kind lists before and after.
static void join_around(Transaction& tr, i32 pos, const NodeType* type, const Value* before_count_plus_start = nullptr) {
  ResolvedPos in = resolve(tr.doc.get(), pos);
  for (i32 d = in.depth; d > 0; d--) {
    if (in.node(d)->type != type) continue;
    i32 list_start = in.before(d), list_end = in.after(d);
    const Node* after = resolve(tr.doc.get(), list_end).child_after();
    if (after && after->type == type && can_join(tr.doc.get(), list_end)) tr.join(list_end);
    const Node* before = resolve(tr.doc.get(), list_start).child_before();
    bool join_ok = !before_count_plus_start ||
                   (before && before->child_count() + before->attr("start").number_or(0) == before_count_plus_start->num);
    if (before && before->type == type && can_join(tr.doc.get(), list_start) && join_ok) tr.join(list_start);
    return;
  }
}

static bool parse_digits(Str s, f64* out) {
  if (!s.len()) return false;
  f64 v = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return false;
    v = v * 10 + (c - '0');
  }
  *out = v;
  return true;
}

// "- ", "+ ", "* " (bullet) or "3. " (ordered, starting at 3): wraps the textblock in a list and
// joins it with same-kind lists around it (an ordered list only when the numbers continue).
static bool list_rule(const InputRule* rule, const EditorState& state, Str text, const RegexMatch& m, i32 start, i32 end, Transaction* out) {
  Str type_name = cstr((const char*)rule->data);
  bool ordered = type_name == Str("ordered_list");
  const NodeType* type = state.schema()->node_type(type_name);
  if (!type) return false;
  AttrsRef attrs;
  Value number;
  if (ordered) {
    f64 n;
    if (!parse_digits(m.group(text, 1), &n)) return false;
    number = Value(n);
    attrs = type->with_attr(nullptr, "start", number);
    if (!attrs) return false;
  }
  Transaction tr = state.tr();
  tr.delete_(start, end);
  ResolvedPos p = resolve(tr.doc.get(), start);
  NodeRange range;
  Array<Wrapper> wrapping;
  if (!block_range(p, p, &range) || !find_wrapping(range, type, attrs.get(), wrapping)) return false;
  if (!tr.wrap(range, wrapping.slice())) return false;
  join_around(tr, tr.mapping.map(start), type, ordered ? &number : nullptr);
  *out = move(tr);
  return true;
}

// "[ ] " or "[x] ": a task item. At the start of a bullet or ordered item, that list becomes a task list.
static bool task_rule(const InputRule*, const EditorState& state, Str text, const RegexMatch& m, i32 start, i32 end, Transaction* out) {
  const NodeType* task_list = state.schema()->node_type("task_list");
  const NodeType* task_item = state.schema()->node_type("task_item");
  if (!task_list || !task_item) return false;
  bool checked = m.has(1) && m.group(text, 1) != Str(" ");
  ResolvedPos rstart = resolve(state.doc.get(), start);
  Transaction tr = state.tr();
  tr.delete_(start, end);
  if (rstart.depth >= 3 && rstart.parent_offset == 0 && rstart.index(-1) == 0) {
    Str list_name = rstart.node(-2)->type->name;
    if (rstart.node(-1)->type->name == Str("list_item") && (list_name == Str("bullet_list") || list_name == Str("ordered_list"))) {
      i32 list_pos = rstart.before(-2);
      i32 current = rstart.index(-2);
      const Node* list = tr.doc->node_at(list_pos);
      Array<NodeRef> items;
      Array<const Node*> raw;
      bool ok = true;
      list->for_each([&](const Node* child, i32, i32 index) {
        AttrsRef a = task_item->with_attr(nullptr, "checked", index == current ? checked : false);
        if (!a) ok = false;
        items.push(task_item->create(a.get(), &child->content()));
        raw.push(items.last().get());
      });
      if (!ok) return false;
      Fragment content = Fragment::from_array(raw.slice());
      NodeRef new_list = task_list->create(nullptr, &content);
      if (!tr.replace_with(list_pos, list_pos + list->node_size(), new_list.get())) return false;
      // Same structure and size, so the cursor position is still right.
      tr.set_selection(text_selection(tr.doc.get(), start));
      join_around(tr, start, task_list);
      *out = move(tr);
      return true;
    }
  }
  ResolvedPos p = resolve(tr.doc.get(), start);
  NodeRange range;
  Array<Wrapper> wrapping;
  if (!block_range(p, p, &range) || !find_wrapping(range, task_list, nullptr, wrapping)) return false;
  if (!tr.wrap(range, wrapping.slice())) return false;
  ResolvedPos in = resolve(tr.doc.get(), tr.mapping.map(start));
  if (checked) {
    for (i32 d = in.depth; d > 0; d--) {
      if (in.node(d)->type == task_item) {
        tr.set_node_attribute(in.before(d), "checked", true);
        break;
      }
    }
  }
  join_around(tr, in.pos, task_list);
  *out = move(tr);
  return true;
}

// ------------------------------------------------------------------------------------------
// Plugin

// HTML.
static void lists_bullet_dom(const Node*, format::DomWriter& w) {
  w.open("ul");
  w.attr("class", "ink-lists-bullet");
  w.hole();
  w.close();
}
// A ul that is a task list is not a bullet list.
static bool lists_bullet_attrs(const format::DomNode* el, Str, Array<AttrInit>&) {
  return !(el->attr_or("data-type") == Str("taskList") || el->has_class("contains-task-list"));
}
static void lists_ordered_dom(const Node* n, format::DomWriter& w) {
  w.open("ol");
  w.attr("class", "ink-lists-ordered");
  const Value& start = n->attr("start");
  if (!(start.is_number() && start.num == 1)) w.attr_value("start", start);
  w.hole();
  w.close();
}
static bool lists_ordered_attrs(const format::DomNode* el, Str, Array<AttrInit>& out) {
  f64 start = 1;
  const Str* s = el->attr("start");
  if (!s || !format::parse_int(*s, &start)) start = 1;
  out.push({"start", Value(start)});
  return true;
}
static void lists_item_dom(const Node*, format::DomWriter& w) {
  w.open("li");
  w.attr("class", "ink-lists-item");
  w.hole();
  w.close();
}
static void lists_task_list_dom(const Node*, format::DomWriter& w) {
  w.open("ul");
  w.attr("data-type", "taskList");
  w.attr("class", "ink-lists-tasks");
  w.hole();
  w.close();
}
static void lists_task_item_dom(const Node* n, format::DomWriter& w) {
  bool checked = n->attr("checked").truthy();
  w.open("li");
  w.attr("class", "ink-lists-task");
  w.attr("data-type", "taskItem");
  w.attr("data-checked", checked ? Str("true") : Str("false"));
  w.open("label");
  w.attr("class", "ink-lists-check");
  w.attr("contenteditable", "false");
  w.open("input");
  w.attr("class", "ink-lists-checkbox");
  w.attr("type", "checkbox");
  if (checked) w.attr("checked", "");
  w.close();
  w.close();
  w.open("div");
  w.attr("class", "ink-lists-task-content");
  w.hole();
  w.close();
  w.close();
}
static bool lists_task_checked_attr(const format::DomNode* el, Str, Array<AttrInit>& out) {
  out.push({"checked", Value(el->attr_or("data-checked") == Str("true"))});
  return true;
}
// GitHub's task list items: <li class="task-list-item"><input type="checkbox" checked>.
static bool lists_github_checked(const format::DomNode* el, Str, Array<AttrInit>& out) {
  const format::DomNode* box = el->query("input[type=checkbox]");
  out.push({"checked", Value(box && box->has_attr("checked"))});
  return true;
}
static const ParseRule kListsBulletParse[] = {{.tag = "ul", .get_attrs = lists_bullet_attrs}};
static const ParseRule kListsOrderedParse[] = {{.tag = "ol", .get_attrs = lists_ordered_attrs}};
static const ParseRule kListsItemParse[] = {{.tag = "li"}};
static const ParseRule kListsTaskListParse[] = {{.tag = "ul[data-type=taskList]", .priority = 60}, {.tag = "ul.contains-task-list", .priority = 60}};
static const ParseRule kListsTaskItemParse[] = {{.tag = "li[data-checked]", .get_attrs = lists_task_checked_attr, .priority = 60},
                                                {.tag = "li.task-list-item", .get_attrs = lists_github_checked, .priority = 60},
                                                {.tag = "input[type=checkbox]", .ignore = true}};

// Markdown: "- " bullets, "1. " ordered items (the first number is the start) and GFM task items
// "- [ ] " / "- [x] ". Item content is indented by the marker width. Adjacent lists alternate their
// marker (- / *, . / )) so they stay separate lists when read back, and a list ends where items
// switch between task and plain. A list is written tight (no blank lines) when every item holds a
// paragraph optionally followed by nested lists.
struct ListsMdItem {
  usize indent = 0;
  char bullet = 0;  // or ordered:
  Str digits;
  char delim = 0;
  usize end = 0;  // where the content starts
};

// ^( {0,3})(?:([-+*])|(\d{1,9})([.)]))(?:[ \t]+|$)
static bool lists_md_item(Str line, ListsMdItem* m) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  *m = ListsMdItem{};
  m->indent = k;
  if (k < line.len() && (line[k] == '-' || line[k] == '+' || line[k] == '*')) {
    m->bullet = line[k++];
  } else {
    usize s = k;
    while (k < line.len() && line[k] >= '0' && line[k] <= '9') k++;
    if (k == s || k - s > 9 || k >= line.len() || (line[k] != '.' && line[k] != ')')) return false;
    m->digits = sub(line, s, k - s);
    m->delim = line[k++];
  }
  if (k < line.len()) {
    if (line[k] != ' ' && line[k] != '\t') return false;
    while (k < line.len() && (line[k] == ' ' || line[k] == '\t')) k++;
  }
  m->end = k;
  return true;
}

// ^\[([ xX])\](?:[ \t]+|$): the box character, and where the text starts.
static bool lists_md_task(Str rest, char* box, usize* end) {
  if (rest.len() < 3 || rest[0] != '[' || rest[2] != ']' || (rest[1] != ' ' && rest[1] != 'x' && rest[1] != 'X')) return false;
  usize k = 3;
  if (k < rest.len()) {
    if (rest[k] != ' ' && rest[k] != '\t') return false;
    while (k < rest.len() && (rest[k] == ' ' || rest[k] == '\t')) k++;
  }
  *box = rest[1];
  *end = k;
  return true;
}

static bool lists_md_start(Str line, format::MdBlockParser&) {
  ListsMdItem m;
  return lists_md_item(line, &m);
}

// The lines of one item starting at p.pos (its marker matched, content indented by width).
static void lists_md_item_lines(format::MdBlockParser& p, Str first, u32 width, Array<Str>& inner) {
  inner.push(first);
  bool lazy = !format::md_blank(first);
  p.pos++;
  while (p.pos < p.lines.len) {
    Str line = p.lines[p.pos];
    if (format::md_blank(line)) {
      u32 next = p.pos + 1;
      while (next < p.lines.len && format::md_blank(p.lines[next])) next++;
      if (next >= p.lines.len || format::md_indent_of(p.lines[next]) < width) break;
      for (; p.pos < next; p.pos++) inner.push(Str());
      lazy = false;
      continue;
    }
    if (format::md_indent_of(line) >= width) {
      inner.push(format::md_dedent(line, width));
      lazy = true;
    } else if (lazy && !p.interrupts(line)) {
      inner.push(line);
    } else {
      break;
    }
    p.pos++;
  }
  while (inner.len && format::md_blank(inner.last())) inner.pop();
}

static bool lists_md_parse(format::MdBlockParser& p, Array<NodeRef>& out) {
  bool tasks = *(const bool*)p.user;
  ListsMdItem first;
  lists_md_item(p.lines[p.pos], &first);
  char box = ' ';
  usize box_end;
  bool is_task = first.bullet && tasks && lists_md_task(sub(p.lines[p.pos], first.end), &box, &box_end);
  Str list_type = is_task ? Str("task_list") : first.bullet ? Str("bullet_list") : Str("ordered_list");
  Str item_type = is_task ? Str("task_item") : Str("list_item");
  Array<NodeRef> items;
  while (p.pos < p.lines.len) {
    Str line = p.lines[p.pos];
    ListsMdItem m;
    if (!lists_md_item(line, &m) || m.bullet != first.bullet || m.delim != first.delim) break;
    Str rest = sub(line, m.end);
    u32 width = (u32)(format::md_blank(rest) ? m.indent + (m.bullet ? 1 : m.digits.len() + 1) + 1 : m.end);
    bool t = m.bullet && tasks && lists_md_task(rest, &box, &box_end);
    if (t != is_task) break;
    if (t) rest = sub(rest, box_end);
    Array<Str> inner;
    lists_md_item_lines(p, rest, width, inner);
    Array<NodeRef> content;
    p.parse_blocks(inner.slice(), content);
    AttrInit checked[] = {{"checked", Value(box != ' ')}};
    NodeRef item = p.make(item_type, {checked, t ? 1u : 0u}, content.slice());
    if (item) items.push(move(item));
    // Blank lines between items keep the list going when another item of the same kind follows.
    u32 next = p.pos;
    while (next < p.lines.len && format::md_blank(p.lines[next])) next++;
    ListsMdItem n;
    if (next >= p.lines.len || !lists_md_item(p.lines[next], &n) || n.bullet != first.bullet || n.delim != first.delim) break;
    p.pos = next;
  }
  f64 start = 1;
  if (first.delim) format::parse_int(first.digits, &start);
  AttrInit attrs[] = {{"start", Value(start)}};
  NodeRef list = p.make(list_type, {attrs, first.delim ? 1u : 0u}, items.slice());
  if (!list) return false;
  out.push(move(list));
  return true;
}

static bool lists_md_is_list(const Node* n) {
  Str name = n->type->name;
  return name == Str("bullet_list") || name == Str("ordered_list") || name == Str("task_list");
}

static bool lists_md_write_list(const Node* node, format::MdWriter& w, const Node* parent, i32 index, String& out) {
  bool ordered = node->type->name == Str("ordered_list");
  f64 start = 1;
  if (ordered) {
    const Value& s = node->attr("start");
    start = s.number_or(-1);
    if (!s.is_number() || start != (f64)(i64)start || start < 0 || start + node->child_count() > 999999999) return false;
  } else if (!w.defaults_except(node, {})) {
    return false;
  }
  // Odd counts of lists of the same family right before this one switch the marker.
  u32 count = 0;
  for (i32 i = index - 1; i >= 0; i--) {
    Str name = parent->child(i)->type->name;
    if (ordered ? name != Str("ordered_list") : name != Str("bullet_list") && name != Str("task_list")) break;
    count++;
  }
  bool alt = count % 2 == 1;
  bool tight = true;
  node->for_each([&](const Node* item, i32, i32) {
    for (i32 j = 1; j < item->child_count(); j++) tight = tight && lists_md_is_list(item->child(j));
  });
  i32 n = node->child_count();
  for (i32 i = 0; i < n; i++) {
    w.list_marker.clear();
    if (ordered) w.list_marker.appendf("%lld%c ", (long long)start + i, alt ? ')' : '.');
    else w.list_marker.append(alt ? Str("* ") : Str("- "));
    w.list_tight = tight;
    if (i) out.append(tight ? Str("\n") : Str("\n\n"));
    w.block(node->child(i), node, i, out);
  }
  return true;
}

static bool lists_md_write_item(const Node* node, format::MdWriter& w, const Node*, i32, String& out) {
  bool task = node->type->name == Str("task_item");
  static const Str handled[] = {"checked"};
  if (!w.defaults_except(node, {handled, task ? 1u : 0u})) return false;
  String mark(w.list_marker.str());
  bool tight = w.list_tight;
  String prefix(mark.str());
  if (task) prefix.append(node->attr("checked").truthy() ? Str("[x] ") : Str("[ ] "));
  String body;
  w.blocks(node, body, tight);
  char box = ' ';
  usize box_end;
  if (lists_md_task(body.str(), &box, &box_end)) {
    String escaped("\\");
    escaped.append(body.str());
    body = move(escaped);
  }
  if (!body.len()) {
    Str p = prefix.str();
    while (p.len() && p[p.len() - 1] == ' ') p = sub(p, 0, p.len() - 1);
    out.append(p);
    return true;
  }
  String rest;
  for (usize i = 0; i < mark.len(); i++) rest.append(' ');
  format::MdWriter::indent(body.str(), prefix.str(), rest.str(), out);
  return true;
}

static bool lists_md_hint_line(Str line) {
  ListsMdItem m;
  if (!lists_md_item(line, &m) || m.end >= line.len()) return false;
  usize k = m.indent + (m.bullet ? 1 : m.digits.len() + 1);
  return k < line.len() && line[k] == ' ';
}
static bool lists_md_hint(Str text) { return format::md_any_line(text, lists_md_hint_line); }

static const bool kListsTasks = true, kListsNoTasks = false;
static const format::MdNodeSyntax kListsMdNodes[] = {{"bullet_list", lists_md_write_list},
                                                     {"ordered_list", lists_md_write_list},
                                                     {"list_item", lists_md_write_item},
                                                     {"task_list", lists_md_write_list},
                                                     {"task_item", lists_md_write_item}};
static const format::MdBlockRule kListsMdBlocks[] = {{.name = "list", .priority = 15, .start = lists_md_start, .parse = lists_md_parse}};
static const format::MdHintFn kListsMdHints[] = {lists_md_hint};
static const format::MarkdownContribution kListsMarkdown[2] = {
    {.nodes = {kListsMdNodes, 3}, .blocks = {kListsMdBlocks, 1}, .hints = {kListsMdHints, 1}, .user = &kListsNoTasks},
    {.nodes = {kListsMdNodes, 5}, .blocks = {kListsMdBlocks, 1}, .hints = {kListsMdHints, 1}, .user = &kListsTasks}};
static const PluginExtension kListsExtensions[2] = {{&format::kMarkdownKey, &kListsMarkdown[0]}, {&format::kMarkdownKey, &kListsMarkdown[1]}};

PluginRef lists_plugin(const ListsOptions& options) {
  static const AttrSpec ordered_attrs[] = {{.name = "start", .default_value = 1, .validate = "number"}};
  static const AttrSpec task_attrs[] = {{.name = "checked", .default_value = false, .validate = "boolean"}};
  static const NodeSpec nodes[] = {
      {.name = "bullet_list", .content = "list_item+", .group = "block list", .to_dom = lists_bullet_dom, .parse_dom = {kListsBulletParse, 1}},
      {.name = "ordered_list",
       .content = "list_item+",
       .group = "block list",
       .attrs = {ordered_attrs, 1},
       .to_dom = lists_ordered_dom,
       .parse_dom = {kListsOrderedParse, 1}},
      {.name = "list_item", .content = "paragraph block*", .defining = true, .to_dom = lists_item_dom, .parse_dom = {kListsItemParse, 1}},
      {.name = "task_list", .content = "task_item+", .group = "block list", .to_dom = lists_task_list_dom, .parse_dom = {kListsTaskListParse, 2}},
      {.name = "task_item",
       .content = "paragraph block*",
       .attrs = {task_attrs, 1},
       .defining = true,
       .to_dom = lists_task_item_dom,
       .parse_dom = {kListsTaskItemParse, 3}},
  };
  static const Command kEnter[] = {split_list_item(), lift_empty_list_item()};
  Array<KeyBinding> keys;
  keys.push({"Enter", chain_commands(kEnter)});
  keys.push({"Backspace", backspace_list_item()});
  keys.push({"Tab", tab_in_list(1)});
  keys.push({"Shift-Tab", tab_in_list(-1)});
  keys.push({"Mod-Shift-8", toggle_bullet_list()});
  keys.push({"Mod-Shift-7", toggle_ordered_list()});
  if (options.tasks) {
    keys.push({"Mod-Shift-9", toggle_task_list()});
    keys.push({"Mod-Enter", toggle_task_checked()});
  }
  static const NamedCommand commands[] = {
      {"toggleBulletList", toggle_bullet_list()}, {"toggleOrderedList", toggle_ordered_list()},
      {"toggleTaskList", toggle_task_list()},     {"sinkListItem", sink_list_item()},
      {"liftListItem", lift_list_item()},         {"splitListItem", split_list_item()},
      {"toggleTaskChecked", toggle_task_checked()},
  };
  PluginRef keymap = keymap_plugin(keys.slice(), {.name = "lists-keymap", .edit_only = true});
  PluginSpec spec{.name = "lists", .plugins = {&keymap, 1}, .commands = {commands, IW_COUNT(commands)}};
  spec.schema.nodes = {nodes, options.tasks ? 5u : 3u};
  spec.extensions = {&kListsExtensions[options.tasks ? 1 : 0], 1};
  if (options.input_rules) {
    Array<InputRuleRef> rules;
    if (options.tasks) rules.push(input_rule(R"re(^\s*\[( |x|X)?\]\s$)re", task_rule));
    rules.push(input_rule(R"re(^\s*([-+*])\s$)re", list_rule, "bullet_list"));
    rules.push(input_rule(R"re(^(\d+)\.\s$)re", list_rule, "ordered_list"));
    contribute_input_rules(spec, rules.slice());
  }
  return plugin_create(spec);
}

}  // namespace iw::model
