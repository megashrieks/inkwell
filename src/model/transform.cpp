// Document transforms.
#include "model/transform.h"

namespace iw::model {

// ------------------------------------------------------------------------------------------
// Transform core

StepResult Transform::maybe_step(const Step& s) {
  StepResult r = s.apply(doc.get());
  if (r.ok()) add_step(s, r.doc);
  return r;
}

bool Transform::step(const Step& s) {
  StepResult r = maybe_step(s);
  if (!r.ok()) {
    error = r.failed;
    return false;
  }
  return true;
}

void Transform::add_step(const Step& s, NodeRef new_doc) {
  docs.push(move(doc));
  steps.push(s);
  mapping.append_map(s.get_map());
  doc = move(new_doc);
}

bool Transform::replace(i32 from, i32 to, const DocSlice& slice) {
  Step s = replace_step_fitted(doc.get(), from, to, slice);
  if (s) return step(s);
  return true;
}

bool Transform::replace_with(i32 from, i32 to, const Fragment& content) { return replace(from, to, DocSlice{content, 0, 0}); }

bool Transform::replace_with(i32 from, i32 to, const Node* node) { return replace(from, to, DocSlice{Fragment::from_node(node), 0, 0}); }

bool Transform::delete_(i32 from, i32 to) { return replace(from, to, DocSlice()); }

bool Transform::insert(i32 pos, const Fragment& content) { return replace_with(pos, pos, content); }

bool Transform::insert(i32 pos, const Node* node) { return replace_with(pos, pos, node); }

bool Transform::set_node_attribute(i32 pos, Str attr, const Value& value) { return step(attr_step(pos, attr, value)); }

bool Transform::set_doc_attribute(Str attr, const Value& value) { return step(doc_attr_step(attr, value)); }

bool Transform::add_node_mark(i32 pos, const Mark* mark) { return step(add_node_mark_step(pos, mark)); }

bool Transform::set_node_marks(i32 pos, const MarkSet* marks) { return step(set_node_marks_step(pos, marks)); }

bool Transform::remove_node_mark(i32 pos, const Mark* mark) {
  const Node* node = doc->node_at(pos);
  if (!node) {
    error = "no node at position";
    return false;
  }
  if (!is_in_set(mark, node->marks)) return true;
  return step(remove_node_mark_step(pos, mark));
}

bool Transform::remove_node_mark(i32 pos, const MarkType* type) {
  const Node* node = doc->node_at(pos);
  if (!node) {
    error = "no node at position";
    return false;
  }
  // node stays alive in docs while the steps replace doc.
  for (u32 i = set_count(node->marks); i-- > 0;) {
    const Mark* m = node->marks->items()[i];
    if (m->type == type && !step(remove_node_mark_step(pos, m))) return false;
  }
  return true;
}

// ------------------------------------------------------------------------------------------
// Structure helpers

bool lift_target(const NodeRange& range, i32* target) {
  const Fragment& content = range.parent()->content();
  i32 first = range.start_index(), last = range.end_index();
  for (i32 d = range.depth;; d--) {
    const Node* node = range.from.node(d);
    i32 index = range.from.index(d), end_index = range.to.index_after(d), count = node->child_count();
    if (d < range.depth && node->can_replace(index, end_index, content, first, last)) {
      *target = d;
      return true;
    }
    // Going further up cuts node out of its parent: both halves must stay valid.
    if (d == 0 || node->type->isolating) return false;
    if (index > 0 && !node->can_replace(index, count)) return false;
    if (end_index < count && !node->can_replace(0, end_index)) return false;
  }
}

bool Transform::lift(const NodeRange& range, i32 target) {
  const ResolvedPos& from = range.from;
  const ResolvedPos& to = range.to;
  i32 start = range.start(), end = range.end();
  Fragment before, after;
  i32 open_start = 0, open_end = 0;
  bool cut = false;
  for (i32 d = range.depth; d > target; d--) {
    cut = cut || from.index(d) > 0;
    if (cut) {
      NodeRef shell = from.node(d)->copy(before);
      before = Fragment::from_node(shell.get());
      open_start++;
    } else {
      start--;
    }
  }
  cut = false;
  for (i32 d = range.depth; d > target; d--) {
    cut = cut || to.after(d + 1) < to.end(d);
    if (cut) {
      NodeRef shell = to.node(d)->copy(after);
      after = Fragment::from_node(shell.get());
      open_end++;
    } else {
      end++;
    }
  }
  i32 insert = before.size() - open_start;
  return step(replace_around_step(start, end, range.start(), range.end(), DocSlice{before.append(after), open_start, open_end},
                                  insert, true));
}

// On success out lists the nodes to put around the range, outermost first: the types the range's
// parent needs around a node of type (null attrs), then type with attrs, then the types a node of
// type needs around the first node of inner_range, or of the range (null attrs). On failure out
// keeps what it held.
bool find_wrapping(const NodeRange& range, const NodeType* type, const Attrs* attrs, Array<Wrapper>& out,
                   const NodeRange* inner_range) {
  const NodeRange& span = inner_range ? *inner_range : range;
  const Node* owner = span.parent();
  TypeList inside;
  if (!type->content_match->find_wrapping(owner->child(span.start_index())->type, &inside)) return false;
  const NodeType* innermost = inside.count ? inside[inside.count - 1] : type;
  const ContentMatch* end_state =
      innermost->content_match->match_fragment(owner->content(), span.start_index(), span.end_index());
  if (!end_state || !end_state->valid_end) return false;

  const Node* parent = range.parent();
  TypeList outside;
  if (!parent->content_match_at(range.start_index())->find_wrapping(type, &outside)) return false;
  const NodeType* outermost = outside.count ? outside[0] : type;
  if (!parent->can_replace_with(range.start_index(), range.end_index(), outermost)) return false;

  out.clear();
  auto add_bare = [&out](const TypeList& types) {
    for (i32 n = 0; n < types.count; n++) out.push(Wrapper{types[n], AttrsRef()});
  };
  add_bare(outside);
  out.push(Wrapper{type, AttrsRef(attrs)});
  add_bare(inside);
  return true;
}

// The node of wrappers[k] holding the node of wrappers[k + 1], and so on; the last one is empty.
static NodeRef nest_wrappers(Slice<const Wrapper> wrappers, usize k) {
  const Wrapper& w = wrappers[k];
  if (k + 1 == wrappers.len) return w.type->create(w.attrs.get());
  NodeRef held = nest_wrappers(wrappers, k + 1);
  return w.type->create_with(w.attrs.get(), held.get());
}

bool Transform::wrap(const NodeRange& range, Slice<const Wrapper> wrappers) {
  for (usize k = 0; k + 1 < wrappers.len; k++) {
    const ContentMatch* past_next = wrappers[k].type->content_match->match_type(wrappers[k + 1].type);
    if (!past_next || !past_next->valid_end) {
      error = "wrapper type does not form valid content of its parent wrapper";
      return false;
    }
  }
  Fragment shell;
  if (wrappers.len) shell = Fragment::from_node(nest_wrappers(wrappers, 0).get());
  i32 from = range.start(), to = range.end();
  return step(replace_around_step(from, to, from, to, DocSlice{shell, 0, 0}, (i32)wrappers.len, true));
}

// Every "\r\n", "\n" or "\r" in text: f(offset, length).
template<typename F> static void each_newline(Str text, F&& f) {
  for (usize i = 0; i < text.len(); i++) {
    if (text[i] == '\r') {
      usize n = i + 1 < text.len() && text[i + 1] == '\n' ? 2 : 1;
      f((i32)i, (i32)n);
      i += n - 1;
    } else if (text[i] == '\n') {
      f((i32)i, 1);
    }
  }
}

static bool replace_newlines(Transform& tr, const Node* node, i32 pos, u32 map_from) {
  const NodeType* linebreak = node->type->schema->linebreak_replacement;
  bool ok = true;
  node->for_each([&](const Node* child, i32 offset, i32) {
    if (!ok || !child->is_text()) return;
    each_newline(child->text(), [&](i32 at, i32 len) {
      if (!ok) return;
      i32 start = tr.mapping.view(map_from).map(pos + 1 + offset + at);
      NodeRef br = linebreak->create();
      ok = tr.replace_with(start, start + len, br.get());
    });
  });
  return ok;
}

static bool replace_linebreaks(Transform& tr, const Node* node, i32 pos, u32 map_from) {
  const NodeType* linebreak = node->type->schema->linebreak_replacement;
  bool ok = true;
  node->for_each([&](const Node* child, i32 offset, i32) {
    if (!ok || child->type != linebreak) return;
    i32 start = tr.mapping.view(map_from).map(pos + 1 + offset);
    NodeRef nl = text_node(node->type->schema, "\n");
    ok = tr.replace_with(start, start + 1, nl.get());
  });
  return ok;
}

bool Transform::set_block_type(i32 from, i32 to, const NodeType* type, const Attrs* attrs) {
  if (!type->is_textblock) {
    error = "type given to set_block_type should be a textblock";
    return false;
  }
  u32 map_from = steps.len;
  const Node* start_doc = doc.get();  // stays alive in docs
  const NodeType* linebreak = type->schema->linebreak_replacement;
  bool pre = type->pre_whitespace;
  bool takes_breaks = linebreak && type->content_match->match_type(linebreak);
  bool breaks_to_text = linebreak && pre && !takes_breaks;
  bool text_to_breaks = linebreak && !pre && takes_breaks;
  bool ok = true;
  start_doc->nodes_between(from, to, [&](const Node* node, i32 pos, const Node*, i32) -> bool {
    if (!ok) return false;
    if (!node->is_textblock()) return !node->type->atomic;
    if (node->has_markup(type, attrs)) return true;
    ResolvedPos here = resolve(doc.get(), mapping.view(map_from).map(pos, 1));
    if (!here.parent()->can_replace_with(here.index(), here.index() + 1, type)) return true;
    if (breaks_to_text && !replace_linebreaks(*this, node, pos, map_from)) return ok = false;
    if (!clear_incompatible(mapping.view(map_from).map(pos, 1), type, nullptr, !breaks_to_text && !text_to_breaks))
      return ok = false;
    MapView m = mapping.view(map_from);
    i32 start = m.map(pos, 1), end = m.map(pos + node->node_size(), 1);
    NodeRef shell = type->create(attrs, nullptr, node->marks);
    if (!step(replace_around_step(start, end, start + 1, end - 1, DocSlice{Fragment::from_node(shell.get()), 0, 0}, 1, true)))
      return ok = false;
    if (text_to_breaks && !replace_newlines(*this, node, pos, map_from)) return ok = false;
    return false;
  });
  return ok;
}

bool Transform::set_node_markup(i32 pos, const NodeType* type, const Attrs* attrs, const MarkSet* marks, bool keep_marks) {
  const Node* node = doc->node_at(pos);
  if (!node) {
    error = "no node at given position";
    return false;
  }
  const NodeType* new_type = type ? type : node->type;
  NodeRef updated = new_type->create(attrs, nullptr, keep_marks ? node->marks : marks);
  i32 end = pos + node->node_size();
  if (node->is_leaf()) return replace_with(pos, end, updated.get());
  if (new_type != node->type && !new_type->valid_content(node->content())) {
    error = "invalid content for node type";
    return false;
  }
  return step(replace_around_step(pos, end, pos + 1, end - 1, DocSlice{Fragment::from_node(updated.get()), 0, 0}, 1, true));
}

// The types_after entry for the node at depth base + 1 + k, or null when it gives no type.
static const Wrapper* split_override(Slice<const Wrapper> types_after, i32 k) {
  if (k < 0 || (usize)k >= types_after.len || !types_after[(usize)k].type) return nullptr;
  return &types_after[(usize)k];
}

bool can_split(const Node* doc, i32 pos, i32 depth, Slice<const Wrapper> types_after) {
  ResolvedPos p = resolve(doc, pos);
  i32 base = p.depth - depth;
  if (base < 0) return false;
  const Node* parent = p.parent();
  if (parent->type->isolating || parent->type->atomic || !parent->type->splittable) return false;
  i32 index = p.index(), count = parent->child_count();
  if (!parent->can_replace(index, count)) return false;
  const Wrapper* innermost = types_after.len ? split_override(types_after, (i32)types_after.len - 1) : nullptr;
  if (!(innermost ? innermost->type : parent->type)->valid_content(parent->content().slice_children(index, count))) return false;
  for (i32 d = p.depth - 1; d > base; d--) {
    const Node* node = p.node(d);
    if (node->type->isolating || node->type->atomic || !node->type->splittable) return false;
    i32 at = p.index(d), n = node->child_count();
    if (!node->can_replace(at + 1, n)) return false;
    Fragment rest = node->content().slice_children(at, n);
    if (const Wrapper* below = split_override(types_after, d - base)) {
      NodeRef replacement = below->type->create(below->attrs.get());
      rest = rest.replace_child(0, replacement.get());
    }
    const Wrapper* own = split_override(types_after, d - base - 1);
    if (!(own ? own->type : node->type)->valid_content(rest)) return false;
  }
  const Wrapper* outermost = split_override(types_after, 0);
  i32 after = p.index_after(base);
  return p.node(base)->can_replace_with(after, after, outermost ? outermost->type : p.node(base + 1)->type);
}

bool Transform::split(i32 pos, i32 depth, Slice<const Wrapper> types_after) {
  ResolvedPos p = resolve(doc.get(), pos);
  Fragment before, after;
  for (i32 d = p.depth, k = depth - 1; d > p.depth - depth; d--, k--) {
    NodeRef left = p.node(d)->copy(before);
    before = Fragment::from_node(left.get());
    const Wrapper* w = split_override(types_after, k);
    NodeRef right = w ? w->type->create(w->attrs.get(), &after) : p.node(d)->copy(after);
    after = Fragment::from_node(right.get());
  }
  return step(replace_step(pos, pos, DocSlice{before.append(after), depth, depth}, true));
}

// Whether b's content can be appended to a's (the two nodes around a join).
static bool can_merge_nodes(const Node* a, const Node* b) {
  if (!a || a->is_leaf() || !b) return false;
  if (b->content_size() == 0) return a->type->compatible_content(b->type);
  const Fragment& tail = b->content();
  const ContentMatch* match = a->content_match_at(a->child_count());
  if (!a->type->inline_content) {
    match = match->match_tail(tail, 0, b->type->content_match);
    if (!match || !match->valid_end) return false;
    if (a->type->allows_marks_of(b->type)) return true;
    bool marks_ok = true;
    tail.for_each([&](const Node* child, i32, i32) { marks_ok = marks_ok && a->type->allows_marks(child->marks); });
    return marks_ok;
  }
  const Schema* schema = a->type->schema;
  const NodeType* linebreak = schema->linebreak_replacement;
  tail.for_each([&](const Node* child, i32, i32) {
    if (!match) return;
    match = match->match_type(linebreak && child->type == linebreak ? schema->text_type : child->type);
    if (match && !a->type->allows_marks(child->marks)) match = nullptr;
  });
  return match && match->valid_end;
}

bool can_join(const Node* doc, i32 pos) {
  ResolvedPos p = resolve(doc, pos);
  if (p.text_offset() > 0) return false;
  i32 index = p.index();
  return can_merge_nodes(p.child_before(), p.child_after()) && p.parent()->can_replace(index, index + 1);
}

bool join_point(const Node* doc, i32 pos, i32 dir, i32* out) {
  ResolvedPos p = resolve(doc, pos);
  for (i32 d = p.depth;; d--) {
    const Node* before;
    const Node* after;
    i32 index, boundary;
    if (d == p.depth) {
      before = p.child_before();
      after = p.child_after();
      index = p.index();
      boundary = pos;
    } else if (dir > 0) {
      before = p.node(d + 1);
      index = p.index(d) + 1;
      after = p.node(d)->maybe_child(index);
      boundary = p.after(d + 1);
    } else {
      index = p.index(d);
      before = p.node(d)->maybe_child(index - 1);
      after = p.node(d + 1);
      boundary = p.before(d + 1);
    }
    if (before && !before->is_textblock() && can_merge_nodes(before, after) && p.node(d)->can_replace(index, index + 1)) {
      *out = boundary;
      return true;
    }
    if (d == 0) return false;
  }
}

bool Transform::join(i32 pos, i32 depth) {
  // Nodes of earlier documents stay alive in docs while steps are added.
  u32 map_from = steps.len;
  const Node* before_node = resolve(doc.get(), pos - depth).parent();
  const NodeType* joined_as = before_node->type;
  const NodeType* linebreak = joined_as->schema->linebreak_replacement;
  bool breaks_to_text = false, text_to_breaks = false;
  if (linebreak && joined_as->inline_content) {
    bool takes_breaks = joined_as->content_match->match_type(linebreak) != nullptr;
    breaks_to_text = joined_as->pre_whitespace && !takes_breaks;
    text_to_breaks = !joined_as->pre_whitespace && takes_breaks;
  }
  if (breaks_to_text) {
    ResolvedPos right = resolve(doc.get(), pos + depth);
    if (!replace_linebreaks(*this, right.parent(), right.before(), map_from)) return false;
  }
  if (joined_as->inline_content &&
      !clear_incompatible(pos + depth - 1, joined_as, before_node->content_match_at(before_node->child_count()),
                          !breaks_to_text && !text_to_breaks))
    return false;
  MapView m = mapping.view(map_from);
  i32 start = m.map(pos - depth, 1);
  if (!step(replace_step(start, m.map(pos + depth, -1), DocSlice(), true))) return false;
  if (text_to_breaks) {
    ResolvedPos joined = resolve(doc.get(), start);
    return replace_newlines(*this, joined.parent(), joined.before(), steps.len);
  }
  return true;
}

bool insert_point(const Node* doc, i32 pos, const NodeType* type, i32* out) {
  ResolvedPos p = resolve(doc, pos);
  if (p.parent()->can_replace_with(p.index(), p.index(), type)) {
    *out = pos;
    return true;
  }
  if (p.parent_offset == 0) {
    for (i32 d = p.depth - 1; d >= 0; d--) {
      i32 index = p.index(d);
      if (p.node(d)->can_replace_with(index, index, type)) {
        *out = p.before(d + 1);
        return true;
      }
      if (index > 0) return false;
    }
  }
  if (p.parent_offset == p.parent()->content_size()) {
    for (i32 d = p.depth - 1; d >= 0; d--) {
      i32 index = p.index_after(d);
      if (p.node(d)->can_replace_with(index, index, type)) {
        *out = p.after(d + 1);
        return true;
      }
      if (index < p.node(d)->child_count()) return false;
    }
  }
  return false;
}

bool drop_point(const Node* doc, i32 pos, const DocSlice& slice, i32* out) {
  if (slice.content.empty()) {
    *out = pos;
    return true;
  }
  ResolvedPos p = resolve(doc, pos);
  Fragment content = slice.content;
  for (i32 i = 0; i < slice.open_start; i++) content = content.first_child()->content();
  i32 passes = slice.open_start == 0 && slice.size() != 0 ? 2 : 1;
  for (i32 pass = 1; pass <= passes; pass++) {
    for (i32 d = p.depth; d >= 0; d--) {
      i32 side = d == p.depth ? 0 : p.pos <= (p.start(d + 1) + p.end(d + 1)) / 2 ? -1 : 1;
      i32 index = p.index(d) + (side > 0 ? 1 : 0);
      const Node* parent = p.node(d);
      bool fits;
      if (pass == 1) {
        fits = parent->can_replace(index, index, content);
      } else {
        TypeList wrapping;
        fits = parent->content_match_at(index)->find_wrapping(content.first_child()->type, &wrapping) && wrapping.count > 0 &&
               parent->can_replace_with(index, index, wrapping[0]);
      }
      if (fits) {
        *out = side == 0 ? pos : side < 0 ? p.before(d + 1) : p.after(d + 1);
        return true;
      }
    }
  }
  return false;
}

// ------------------------------------------------------------------------------------------
// Fitting a slice between two positions

// The content `depth` levels down frag's first-child chain (empty where the chain ends).
static const Fragment& descend_first(const Fragment& frag, i32 depth) {
  const Fragment* at = &frag;
  for (i32 k = 0; k < depth; k++) {
    const Node* first = at->first_child();
    if (!first) return Node::empty_fragment();
    at = &first->content();
  }
  return *at;
}

// frag without the first count children of its content `depth` levels down the first-child chain.
static Fragment trim_left(const Fragment& frag, i32 depth, i32 count) {
  if (depth == 0) return frag.slice_children(count, frag.child_count());
  const Node* first = frag.first_child();
  NodeRef shorter = first->copy(trim_left(first->content(), depth - 1, count));
  return frag.replace_child(0, shorter.get());
}

// frag with nodes appended to its content `depth` levels down the last-child chain.
static Fragment extend_right(const Fragment& frag, i32 depth, const Fragment& nodes) {
  if (depth == 0) return frag.append(nodes);
  const Node* last = frag.last_child();
  NodeRef longer = last->copy(extend_right(last->content(), depth - 1, nodes));
  return frag.replace_child(frag.child_count() - 1, longer.get());
}

// The part of the slice that is not in the output yet. Layer k is its content entered k times
// through the first child.
struct PendingSlice {
  DocSlice slice;

  const Fragment& layer(i32 k) const { return descend_first(slice.content, k); }
  // The node whose content is layer k (none for layer 0).
  const Node* owner(i32 k) const { return k > 0 ? layer(k - 1).first_child() : nullptr; }
  // How many tokens of the content come after layer k: the owners' closing tokens and the nodes
  // that follow each owner.
  i32 trailing(i32 k) const {
    i32 tokens = 0;
    const Fragment* at = &slice.content;
    for (i32 j = 0; j < k && at->child_count() > 0; j++) {
      const Node* first = at->first_child();
      tokens += at->size() - first->node_size() + 1;
      at = &first->content();
    }
    return tokens;
  }
  // Whether each layer above k holds a single node.
  bool lone_chain(i32 k) const {
    const Fragment* at = &slice.content;
    for (i32 j = 0; j < k; j++) {
      if (at->child_count() != 1) return false;
      at = &at->first_child()->content();
    }
    return true;
  }
  void peel(i32 k, i32 count) { slice.content = trim_left(slice.content, k, count); }
  // Opens the start one level deeper. When the open end reaches past all that follows the new layer,
  // the end is opened at least as deep.
  bool deepen() {
    i32 depth = slice.open_start;
    const Node* first = layer(depth).first_child();
    if (!first || first->is_leaf()) return false;
    if (trailing(depth) <= slice.open_end) slice.open_end = max(slice.open_end, depth + 1);
    slice.open_start = depth + 1;
    return true;
  }
  // Drops the first node at the open start: the owner of the open layer when that layer has at most
  // one node, else the layer's first node.
  void shed() {
    i32 depth = slice.open_start;
    if (depth > 0 && layer(depth).child_count() <= 1) {
      if (lone_chain(depth)) slice.open_end = depth - 1;
      peel(depth - 1, 1);
      slice.open_start = depth - 1;
    } else {
      peel(depth, 1);
    }
  }
};

// An open node on the right side of the output, and the state its children have reached.
struct OpenFrame {
  const NodeType* type;
  const ContentMatch* progress;
};

// The output: a fragment whose last-child chain holds the open frames (frame 0 is the fragment).
struct OpenTree {
  Fragment frag;
  Array<OpenFrame> frames;

  i32 deepest() const { return (i32)frames.len - 1; }
  void put(i32 depth, const Fragment& nodes) {
    if (nodes.child_count() > 0) frag = extend_right(frag, depth, nodes);
  }
  // Closes every frame deeper than depth, adding what its content needs to end validly.
  void unwind(i32 depth) {
    while (deepest() > depth) {
      const ContentMatch* progress = frames.last().progress;
      frames.pop();
      Fragment closers;
      if (progress->fill_before(Fragment(), true, &closers)) put(deepest() + 1, closers);
    }
  }
  // On a true return, a frame for a node of type has been pushed, the frame that was the deepest
  // has its state moved past type, and the node, made from attrs and content, has been appended at
  // that frame's depth. A return of false has changed neither the frames nor the output.
  bool nest(const NodeType* type, const Attrs* attrs, const Fragment& content) {
    i32 holder = deepest();
    if (const ContentMatch* past = frames[holder].progress->match_type(type)) {
      frames.push(OpenFrame{type, type->content_match});
      frames[holder].progress = past;
      put(holder, Fragment::from_node(type->create(attrs, &content).get()));
      return true;
    }
    return false;
  }
};

// node, cut open cut_start levels deep at its start, made whole there: the content gets what its
// type needs in front, the first child is mended one level less deep, and when the end is not open
// (cut_end <= 0) the content also gets what it needs to end validly.
static NodeRef mend_cut(const Node* node, i32 cut_start, i32 cut_end) {
  if (cut_start <= 0) return NodeRef(node);
  i32 levels = 1;
  const Node* down = node;
  while (levels < cut_start && down->child_count() > 0) {
    down = down->first_child();
    levels++;
  }
  NodeRef mended;
  for (i32 level = levels - 1; level >= 0; level--) {
    const Node* at = node;
    i32 open_end = cut_end;
    for (i32 k = 0; k < level; k++) {
      open_end = at->child_count() == 1 ? open_end - 1 : 0;
      at = at->first_child();
    }
    const Fragment& kids = at->content();
    const ContentMatch* start = at->type->content_match;
    Fragment lead;
    if (!start->fill_before(kids, false, &lead)) lead = Fragment();
    Fragment trail;
    if (open_end <= 0) {
      const ContentMatch* after_lead = start->match_fragment(lead);
      const ContentMatch* after_kids = after_lead ? after_lead->match_fragment(kids) : nullptr;
      if (!after_kids || !after_kids->fill_before(Fragment(), true, &trail)) trail = Fragment();
    }
    Fragment middle = mended ? kids.replace_child(0, mended.get()) : kids;
    mended = at->copy(lead.append(middle).append(trail));
  }
  return mended;
}

// Whether frame f takes the layer that starts with lead (null: the layer is empty) inside owner.
// Without nesting: f accepts lead, maybe after padding, or the layer is empty and f's type has
// content compatible with owner's. With nesting: lead fits inside new nodes of the found types.
static bool frame_takes(const OpenFrame& f, const Node* owner, const Node* lead, bool with_nesting, Fragment* padding,
                        TypeList* nesting) {
  if (with_nesting) return lead && f.progress->find_wrapping(lead->type, nesting);
  if (!lead) return owner && f.type->compatible_content(owner->type);
  return f.progress->match_type(lead->type) || f.progress->fill_before(Fragment::from_node(lead), false, padding);
}

// The deepest layer tried without nesting. An isolating node cut open at the slice's start is kept
// whole there unless the end is open through it too.
static i32 plain_ceiling(const PendingSlice& p) {
  const DocSlice& s = p.slice;
  bool branched = false;
  const Fragment* here = &s.content;
  for (i32 k = 0; k < s.open_start; k++) {
    const Node* first = here->first_child();
    if (!first) break;
    branched = branched || here->child_count() > 1;
    if (first->type->isolating && (s.open_end <= k || branched)) return k;
    here = &first->content();
  }
  return s.open_start;
}

// Puts layer k of the pending slice into frame d, after closing the deeper frames and opening nodes of
// the nesting types (when given): the padding first, then the layer's nodes for as long as the frame
// accepts them. What was put is taken off the pending slice.
static void lay_into(PendingSlice& p, OpenTree& t, i32 k, i32 d, const Fragment& padding, const TypeList* nesting) {
  t.unwind(d);
  for (i32 n = 0; nesting && n < nesting->count; n++) {
    bool opened = t.nest((*nesting)[n], nullptr, Fragment());
    IW_CHECK(opened);
  }
  const Node* owner = p.owner(k);
  const Fragment& source = p.layer(k);
  // How deep the first node is cut at its start, and how many levels of the last node stay open at
  // its end (below 0: none, and owner closes too).
  i32 start_cut = p.slice.open_start - k;
  i32 end_open = p.slice.open_end - p.trailing(k);
  const NodeType* type = t.frames[(usize)d].type;
  const ContentMatch* progress = t.frames[(usize)d].progress->match_fragment(padding);
  Fragment nodes = padding;
  i32 count = source.child_count(), used = 0;
  for (; used < count; used++) {
    const Node* child = source.child(used);
    const ContentMatch* next = progress->match_type(child->type);
    if (!next) break;
    // An empty node cut open at its start has nothing to put.
    if (used == 0 && start_cut > 0 && child->content().size() == 0) continue;
    progress = next;
    MarkSetRef allowed = type->allowed_marks(child->marks);
    NodeRef legal = child->mark(allowed.get());
    NodeRef whole = mend_cut(legal.get(), used == 0 ? start_cut : 0, used == count - 1 ? end_open : -1);
    nodes = nodes.add_to_end(whole.get());
  }
  bool all = used == count;
  if (!all) end_open = -1;
  t.put(d, nodes);
  t.frames[(usize)d].progress = progress;
  if (all && end_open < 0 && owner && owner->type == t.frames.last().type && t.deepest() > 0) t.unwind(t.deepest() - 1);
  const Node* open_node = source.last_child();
  for (i32 n = 0; n < end_open && open_node; n++, open_node = open_node->last_child())
    t.frames.push({open_node->type, open_node->content_match_at(open_node->child_count())});
  if (!all) {
    if (used > 0) p.peel(k, used);
  } else if (k == 0) {
    p.slice = DocSlice();
  } else {
    p.peel(k - 1, 1);
    p.slice.open_start = k - 1;
    if (end_open >= 0) p.slice.open_end = k - 1;
  }
}

// Puts the next part of the pending slice into the output. The tries without nesting go first, from
// the ceiling layer out to layer 0, then the tries with nesting from the open start out; at each
// layer the frames from the deepest. False when no frame takes any layer.
static bool settle_next(PendingSlice& p, OpenTree& t) {
  i32 first_layer[2] = {plain_ceiling(p), p.slice.open_start};
  for (i32 round = 0; round < 2; round++) {
    for (i32 k = first_layer[round]; k >= 0; k--) {
      const Node* owner = p.owner(k);
      const Node* lead = p.layer(k).first_child();
      for (i32 d = t.deepest(); d >= 0; d--) {
        const OpenFrame& f = t.frames[(usize)d];
        Fragment padding;
        TypeList nesting;
        if (frame_takes(f, owner, lead, round == 1, &padding, &nesting)) {
          lay_into(p, t, k, d, padding, round == 1 ? &nesting : nullptr);
          return true;
        }
        // A frame that accepts owner itself ends the tries at this layer.
        if (owner && f.progress->match_type(owner->type)) break;
      }
    }
  }
  return false;
}

// Whether frame f can take node's children from index `from` on and then end validly, after the
// padding it gets in front of them. f's type must also allow those children's marks.
static bool frame_absorbs(const OpenFrame& f, const Node* node, i32 from, Fragment* padding) {
  i32 count = node->child_count();
  if (from == count && !f.type->compatible_content(node->type)) return false;
  if (!f.type->allows_marks_of(node->type))
    for (i32 c = from; c < count; c++)
      if (!f.type->allows_marks(node->child(c)->marks)) return false;
  return f.progress->fill_before(node->content(), true, from, node->content_match_at(from), padding);
}

// Whether only closing tokens lie between pos and the end of the content of pos.node(depth + 1).
static bool only_closers_after(const ResolvedPos& pos, i32 depth) {
  if (depth >= pos.depth || pos.pos != pos.end()) return false;
  for (i32 d = depth + 1; d < pos.depth; d++)
    if (pos.index(d) != pos.node(d)->child_count() - 1) return false;
  return true;
}

// The depth at which the output can end so that the document goes on with what follows pos, or -1.
// padding gets the nodes that go in front of that, step_out whether the output then ends after
// pos.node(depth + 1) instead of at pos.
static i32 end_depth(const OpenTree& t, const ResolvedPos& pos, Fragment* padding, bool* step_out) {
  i32 high = min(t.deepest(), pos.depth);
  // Every frame below the chosen depth must take what follows its child on pos's path as it is.
  i32 bare = 0;
  while (bare < high) {
    Fragment extra;
    if (!frame_absorbs(t.frames[(usize)bare], pos.node(bare), pos.index_after(bare), &extra) || extra.child_count() > 0) break;
    bare++;
  }
  for (i32 d = high; d >= 0; d--) {
    bool out = only_closers_after(pos, d);
    Fragment extra;
    if (d <= bare && frame_absorbs(t.frames[(usize)d], pos.node(d), out ? pos.index_after(d) : pos.index(d), &extra)) {
      *padding = extra;
      *step_out = out;
      return d;
    }
  }
  return -1;
}

// Closes the output against pos: the frames deeper than the end depth close, the padding goes in,
// and nodes like pos's ancestors below the end depth open, each holding only what its type needs in
// front of the children that follow, so the output ends where pos is. stop gets that position. False
// when there is no end depth or something does not fit.
static bool shut_at(OpenTree& t, const Node* doc, const ResolvedPos& pos, ResolvedPos* stop) {
  Fragment padding;
  bool step_out = false;
  i32 depth = end_depth(t, pos, &padding, &step_out);
  if (depth < 0) return false;
  t.unwind(depth);
  t.put(depth, padding);
  const ContentMatch* moved = t.frames[(usize)depth].progress->match_fragment(padding);
  if (!moved) return false;
  t.frames[(usize)depth].progress = moved;
  *stop = step_out ? resolve(doc, pos.after(depth + 1)) : pos;
  for (i32 d = depth + 1; d <= stop->depth; d++) {
    const Node* node = stop->node(d);
    i32 index = stop->index(d);
    Fragment lead_in;
    if (!node->type->content_match->fill_before(node->content(), true, index, node->content_match_at(index), &lead_in))
      lead_in = Fragment();
    if (!t.nest(node->type, node->attrs(), lead_in)) return false;
  }
  return true;
}

// Whether replace_step can take the slice exactly as given: from and to share a parent, that parent
// accepts the slice's content instead of the children between them, and the slice is closed at
// both ends.
static bool can_replace_verbatim(const ResolvedPos& from, const ResolvedPos& to, const DocSlice& slice) {
  if (!from.same_parent(to) || !from.parent()->can_replace(from.index(), to.index(), slice.content)) return false;
  return slice.open_start == 0 && slice.open_end == 0;
}

Step replace_step_fitted(const Node* doc, i32 from, i32 to, const DocSlice& slice) {
  if (from == to && slice.size() == 0) return Step();
  ResolvedPos rfrom = resolve(doc, from), rto = resolve(doc, to);
  if (can_replace_verbatim(rfrom, rto, slice)) return replace_step(from, to, slice);

  // The output starts as empty copies of from's ancestors, each open where from is.
  OpenTree out;
  for (i32 d = rfrom.depth; d > 0; d--) out.frag = Fragment::from_node(rfrom.node(d)->copy(out.frag).get());
  for (i32 d = 0; d <= rfrom.depth; d++)
    out.frames.push({rfrom.node(d)->type, rfrom.node(d)->content_match_at(rfrom.index_after(d))});
  PendingSlice pending{slice};
  while (pending.slice.size() != 0) {
    if (!settle_next(pending, out) && !pending.deepen()) pending.shed();
  }

  // The text after `to` moves into the output's last textblock when that can take it, unless the
  // output can end against `to` right there. The step then also covers to's textblock and the
  // closing tokens right after it, and keeps that text as its gap.
  i32 deepest = out.deepest();
  const OpenFrame& last = out.frames.last();
  bool around = false;
  if (rto.parent()->is_textblock() && last.type->is_textblock) {
    Fragment unused;
    bool step_out = false;
    around = frame_absorbs(last, rto.parent(), rto.index(), &unused) &&
             !(rto.depth == deepest && end_depth(out, rto, &unused, &step_out) == deepest);
  }
  i32 cover_to = 0;
  if (around) {
    i32 k = rto.depth;
    while (k > 1 && rto.index(k - 1) == rto.node(k - 1)->child_count() - 1) k--;
    cover_to = rto.after(k);
  }
  // Where the deepest frame's content ends, before the open frames' closing tokens, counted from the
  // end of the opening tokens of from's ancestors.
  i32 gap_at = out.frag.size() - deepest - rfrom.depth;
  ResolvedPos stop;
  if (!shut_at(out, doc, around ? resolve(doc, cover_to) : rto, &stop)) return Step();
  DocSlice result{out.frag, rfrom.depth, stop.depth};
  while (result.open_start > 0 && result.open_end > 0 && result.content.child_count() == 1) {
    Fragment inner = result.content.first_child()->content();
    result.content = move(inner);
    result.open_start--;
    result.open_end--;
  }
  if (around) return replace_around_step(from, cover_to, to, rto.end(), result, gap_at);
  if (result.size() != 0 || from != to) return replace_step(from, stop.pos, result);
  return Step();
}

// ------------------------------------------------------------------------------------------
// replace_range / delete_range

static bool at_level_start(const ResolvedPos& r, i32 d) { return r.start(d) == r.pos - (r.depth - d); }

static bool at_level_end(const ResolvedPos& r, i32 d) { return r.end(d) == r.pos + (r.depth - d); }

// The first depth from d toward the root whose node [from, to) spans completely, or -1 when the
// walk stops first.
static i32 next_spanned(const ResolvedPos& from, const ResolvedPos& to, i32 d) {
  for (; d >= 0; d--) {
    if (!at_level_start(from, d) || !at_level_end(to, d) || from.node(d)->type->isolating || to.node(d)->type->isolating)
      return -1;
    i32 start = from.start(d);
    if (start == to.start(d)) return d;
    if (d == from.depth && d == to.depth && d > 0 && from.parent()->inline_content() && to.parent()->inline_content() &&
        to.start(d - 1) == start - 1)
      return d;
  }
  return -1;
}

// slice content whose first-child chain, open open_from levels deep, is completed with the nodes its
// levels below open_to need in front of and after them.
static Fragment complete_prefix(const Fragment& content, i32 level, i32 open_from, i32 open_to, const Node* holder) {
  Fragment out = content;
  if (level < open_from) {
    const Node* first = out.first_child();
    NodeRef updated = first->copy(complete_prefix(first->content(), level + 1, open_from, open_to, first));
    out = out.replace_child(0, updated.get());
  }
  if (level > open_to) {
    const ContentMatch* start = holder->content_match_at(0);
    Fragment front;
    if (start->fill_before(out, false, &front)) out = front.append(out);
    const ContentMatch* end = start->match_fragment(out);
    Fragment back;
    if (end && end->fill_before(Fragment(), true, &back)) out = out.append(back);
  }
  return out;
}

bool Transform::replace_range(i32 from, i32 to, const DocSlice& slice) {
  if (slice.size() == 0) return delete_range(from, to);
  ResolvedPos rfrom = resolve(doc.get(), from), rto = resolve(doc.get(), to);
  if (can_replace_verbatim(rfrom, rto, slice)) return step(replace_step(from, to, slice));

  // Positive d: replace from before(d) to after(d). Negative -d: from before(d) to `to`.
  Array<i32> targets;
  targets.push(-(rfrom.depth + 1));
  for (i32 d = next_spanned(rfrom, rto, min(rfrom.depth, rto.depth)); d >= 0; d = d > 0 ? next_spanned(rfrom, rto, d - 1) : -1)
    targets.push(d);
  if (targets.last() == 0) targets.pop();
  i32 pivot_entry = -(rfrom.depth + 1);
  for (i32 d = rfrom.depth; d > 0; d--) {
    const NodeType* type = rfrom.node(d)->type;
    if (type->defining_as_context || type->isolating) break;
    bool already_in = false;
    for (u32 i = 0; i < targets.len && !already_in; i++) already_in = targets[i] == d;
    if (already_in) pivot_entry = d;
    else if (at_level_start(rfrom, d)) targets.insert(1, -d);
  }
  u32 rotate_by = 0;
  while (targets[rotate_by] != pivot_entry) rotate_by++;

  i32 open_start = slice.open_start;
  Array<const Node*> chain;
  chain.reserve((u32)open_start + 1);
  for (const Fragment* level = &slice.content;;) {
    const Node* first = level->first_child();
    chain.push(first);
    if ((i32)chain.len > open_start) break;
    level = &first->content();
  }
  // The start levels of the slice that stay open in the first try; a defining node that differs from
  // the context is kept whole.
  i32 stay_open = open_start;
  const Node* context = rfrom.node((pivot_entry < 0 ? -pivot_entry : pivot_entry) - 1);
  for (i32 k = open_start - 1; k >= 0; k--) {
    const Node* node = chain[(u32)k];
    bool defines = node->type->defining_for_content;
    if (defines && !node->same_markup(context)) stay_open = k;
    else if (defines || !node->is_textblock()) break;
  }

  for (i32 attempt = 0; attempt <= open_start; attempt++) {
    i32 n = stay_open - attempt;
    if (n < 0) n += open_start + 1;
    const Node* lead = chain[(u32)n];
    if (!lead) continue;
    for (u32 i = 0; i < targets.len; i++) {
      i32 target = targets[(i + rotate_by) % targets.len];
      i32 depth = target < 0 ? -target : target;
      const Node* parent = rfrom.node(depth - 1);
      i32 index = rfrom.index(depth - 1);
      if (parent->can_replace_with(index, index, lead->type, lead->marks)) {
        DocSlice adjusted{complete_prefix(slice.content, 0, open_start, n, nullptr), n, slice.open_end};
        return replace(rfrom.before(depth), target > 0 ? rto.after(depth) : to, adjusted);
      }
    }
  }

  u32 len_before = steps.len;
  i32 range_from = from, range_to = to;
  for (u32 i = targets.len; i-- > 0;) {
    if (!replace(range_from, range_to, slice)) return false;
    if (steps.len > len_before) break;
    i32 depth = targets[i];
    if (depth < 0) continue;
    range_from = rfrom.before(depth);
    range_to = rto.after(depth);
  }
  return true;
}

bool Transform::replace_range_with(i32 from, i32 to, const Node* node) {
  if (!node->is_inline() && from == to && resolve(doc.get(), from).parent()->content_size() > 0) {
    i32 point;
    if (insert_point(doc.get(), from, node->type, &point)) from = to = point;
  }
  return replace_range(from, to, DocSlice{Fragment::from_node(node), 0, 0});
}

bool Transform::delete_range(i32 from, i32 to) {
  ResolvedPos rfrom = resolve(doc.get(), from), rto = resolve(doc.get(), to);
  for (i32 d = next_spanned(rfrom, rto, min(rfrom.depth, rto.depth)); d >= 0;) {
    i32 next = d > 0 ? next_spanned(rfrom, rto, d - 1) : -1;
    bool last = next < 0;
    if ((last && d == 0) || rfrom.node(d)->type->content_match->valid_end) return delete_(rfrom.start(d), rto.end(d));
    if (d > 0 && (last || rfrom.node(d - 1)->can_replace(rfrom.index(d - 1), rto.index_after(d - 1))))
      return delete_(rfrom.before(d), rto.after(d));
    d = next;
  }
  for (i32 d = 1; d <= rfrom.depth && d <= rto.depth; d++) {
    if (at_level_start(rfrom, d) && to > rfrom.end(d) && !at_level_end(rto, d) && rfrom.start(d - 1) == rto.start(d - 1) &&
        rfrom.node(d - 1)->can_replace(rfrom.index(d - 1), rto.index(d - 1)))
      return delete_(rfrom.before(d), to);
  }
  return delete_(from, to);
}

// ------------------------------------------------------------------------------------------
// Marks

// A range of a mark to add or remove; last_inline numbers the inline node that last grew it.
struct MarkRun {
  i32 from;
  i32 to;
  const Mark* mark;
  i32 last_inline;
};

bool Transform::add_mark(i32 from, i32 to, const Mark* mark) {
  Array<MarkRun> removals, additions;
  u32 last_removal = 0;
  const Node* start_doc = doc.get();  // stays alive in docs
  start_doc->nodes_between(from, to, [&](const Node* node, i32 pos, const Node* parent, i32) -> bool {
    if (!node->is_inline()) return true;
    const MarkSet* marks = node->marks;
    if (is_in_set(mark, marks) || !parent->type->allows_mark_type(mark->type)) return true;
    i32 start = max(pos, from), end = min(pos + node->node_size(), to);
    MarkSetRef updated = add_to_set(mark, marks);
    for (u32 i = 0; i < set_count(marks); i++) {
      const Mark* old = marks->items()[i];
      if (is_in_set(old, updated.get())) continue;
      if (removals.len && removals[last_removal].to == start && removals[last_removal].mark == old) {
        removals[last_removal].to = end;
      } else {
        last_removal = removals.len;
        removals.push(MarkRun{start, end, old, 0});
      }
    }
    if (is_in_set(mark, updated.get()) && !is_in_set(mark, marks)) {
      if (additions.len && additions.last().to == start) additions.last().to = end;
      else additions.push(MarkRun{start, end, mark, 0});
    }
    return true;
  });
  for (const MarkRun& run : removals)
    if (!step(remove_mark_step(run.from, run.to, run.mark))) return false;
  for (const MarkRun& run : additions)
    if (!step(add_mark_step(run.from, run.to, run.mark))) return false;
  return true;
}

// Removes from [from, to) the marks of type (when set), else mark (when set), else every mark.
static bool strip_marks(Transform& tr, i32 from, i32 to, const Mark* mark, const MarkType* type) {
  Array<MarkRun> runs;
  i32 inline_count = 0;
  const Node* start_doc = tr.doc.get();  // stays alive in docs
  start_doc->nodes_between(from, to, [&](const Node* node, i32 pos, const Node*, i32) -> bool {
    if (!node->is_inline()) return true;
    i32 number = ++inline_count;
    i32 end = min(pos + node->node_size(), to);
    auto take = [&](const Mark* m) {
      for (MarkRun& run : runs) {
        if (run.mark == m && run.last_inline == number - 1) {
          run.to = end;
          run.last_inline = number;
          return;
        }
      }
      runs.push(MarkRun{max(pos, from), end, m, number});
    };
    const MarkSet* marks = node->marks;
    if (type) {
      for (u32 i = 0; i < set_count(marks); i++)
        if (marks->items()[i]->type == type) take(marks->items()[i]);
    } else if (mark) {
      if (is_in_set(mark, marks)) take(mark);
    } else {
      for (u32 i = 0; i < set_count(marks); i++) take(marks->items()[i]);
    }
    return true;
  });
  for (const MarkRun& run : runs)
    if (!tr.step(remove_mark_step(run.from, run.to, run.mark))) return false;
  return true;
}

bool Transform::remove_mark(i32 from, i32 to, const Mark* mark) { return strip_marks(*this, from, to, mark, nullptr); }

bool Transform::remove_mark(i32 from, i32 to, const MarkType* type) { return strip_marks(*this, from, to, nullptr, type); }

bool Transform::clear_incompatible(i32 pos, const NodeType* parent_type, const ContentMatch* match, bool clear_newlines) {
  const Node* node = doc->node_at(pos);  // stays alive in docs
  if (!node) {
    error = "no node at position";
    return false;
  }
  const ContentMatch* state = match ? match : parent_type->content_match;
  // Deletions and newline replacements run last, from the end, so earlier positions stay valid.
  Array<Step> later;
  i32 cur = pos + 1;
  bool ok = true;
  node->for_each([&](const Node* child, i32, i32) {
    if (!ok) return;
    i32 start = cur, end = cur + child->node_size();
    cur = end;
    const ContentMatch* next = state->match_type(child->type);
    if (!next) {
      later.push(replace_step(start, end, DocSlice()));
      return;
    }
    state = next;
    for (u32 i = 0; i < set_count(child->marks) && ok; i++) {
      const Mark* m = child->marks->items()[i];
      if (!parent_type->allows_mark_type(m->type)) ok = step(remove_mark_step(start, end, m));
    }
    if (!ok || !clear_newlines || !child->is_text() || parent_type->pre_whitespace) return;
    MarkSetRef kept;
    each_newline(child->text(), [&](i32 at, i32 len) {
      if (!kept) kept = parent_type->allowed_marks(child->marks);
      NodeRef space = text_node(parent_type->schema, " ", kept.get());
      later.push(replace_step(start + at, start + at + len, DocSlice{Fragment::from_node(space.get()), 0, 0}));
    });
  });
  if (!ok) return false;
  if (!state->valid_end) {
    Fragment fill;
    if (state->fill_before(Fragment(), true, &fill) && !replace(cur, cur, DocSlice{fill, 0, 0})) return false;
  }
  for (u32 i = later.len; i-- > 0;)
    if (!step(later[i])) return false;
  return true;
}

}  // namespace iw::model
