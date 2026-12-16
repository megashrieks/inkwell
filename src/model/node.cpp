// Nodes, slices, resolved positions and the replace algorithm.
#include "model/model.h"

#include <stddef.h>

namespace iw::model {

bool attrs_eq(const Attrs* a, const Attrs* b);

static constexpr usize kTextOffset = offsetof(Node, attrs_);

// ------------------------------------------------------------------------------------------
// Allocation

void retain(const Node* n) { n->rc++; }

void release(const Node* n) {
  if (--n->rc) return;
#if IW_DEBUG
  n->type->schema->live_nodes--;
#endif
  if (n->marks) release(n->marks);
  if (n->type->is_text) {
    mem_free((void*)n, kTextOffset + n->size_);
    return;
  }
  if (n->attrs_) release(n->attrs_);
  n->content_.~Fragment();
  mem_free((void*)n, sizeof(Node));
}

static NodeRef make_node(const NodeType* type, const Attrs* attrs, const Fragment& content, const MarkSet* marks) {
  Node* n = (Node*)mem_alloc(sizeof(Node));
  n->rc = 1;
  n->type = type;
  n->marks = marks;
  if (marks) retain(marks);
  n->attrs_ = attrs;
  if (attrs) retain(attrs);
  IW_NEW(&n->content_) Fragment(content);
  n->size_ = type->is_leaf ? 1u : (u32)content.size() + 2;
  perf_count(Counter::Node);
#if IW_DEBUG
  type->schema->live_nodes++;
#endif
  return NodeRef::adopt(n);
}

// A text node with len bytes of text for the caller to fill.
static Node* alloc_text(const NodeType* type, usize len, const MarkSet* marks) {
  IW_CHECK(len > 0 && len < 0x7FFFFFFF);
  Node* n = (Node*)mem_alloc(kTextOffset + len);
  n->rc = 1;
  n->size_ = (u32)len;
  n->type = type;
  n->marks = marks;
  if (marks) retain(marks);
  perf_count(Counter::Node);
  perf_count(Counter::TextBytes, len);
#if IW_DEBUG
  type->schema->live_nodes++;
#endif
  return n;
}

static NodeRef make_text(const NodeType* type, Str text, const MarkSet* marks) {
  Node* n = alloc_text(type, text.len(), marks);
  memcpy((char*)n + kTextOffset, text.ptr, text.len());
  return NodeRef::adopt(n);
}

NodeRef node_with_text(const Node* node, Str text) {
  if (node->text() == text) return NodeRef(node);
  return make_text(node->type, text, node->marks);
}

// One text node with the text of run (text nodes with the markup of run[0]), copied once.
NodeRef node_joined_text(Slice<const Node* const> run) {
  u64 len = 0;
  for (const Node* t : run) len += t->size_;
  IW_CHECK(len < 0x7FFFFFFF);
  Node* n = alloc_text(run[0]->type, (usize)len, run[0]->marks);
  char* out = (char*)n + kTextOffset;
  for (const Node* t : run) {
    Str text = t->text();
    memcpy(out, text.ptr, text.len());
    out += text.len();
  }
  return NodeRef::adopt(n);
}

NodeRef node_with_attrs(const Node* node, const Attrs* attrs) { return make_node(node->type, attrs, node->content_, node->marks); }

NodeRef text_node(const Schema* schema, Str text, const MarkSet* marks) { return make_text(schema->text_type, text, marks); }

const Fragment& Node::empty_fragment() {
  static const Fragment empty;
  return empty;
}

// ------------------------------------------------------------------------------------------
// NodeType constructors

NodeRef NodeType::create(const Attrs* a, const Fragment* content, const MarkSet* m) const {
  IW_CHECK(!is_text);  // use text_node
  if (!a) {
    if (attrs.len && !default_attrs) IW_PANIC("node type %.*s has required attributes", (int)name.len(), name.ptr);
    a = default_attrs;
  }
  return make_node(this, a, content ? *content : Node::empty_fragment(), m);
}

NodeRef NodeType::create_with(const Attrs* a, const Node* child, const MarkSet* m) const {
  Fragment content = Fragment::from_node(child);
  return create(a, &content, m);
}

NodeRef NodeType::create_checked(const Attrs* a, const Fragment& content, const MarkSet* m) const {
  if (!valid_content(content)) return NodeRef();
  return create(a, &content, m);
}

NodeRef NodeType::create_and_fill(const Attrs* a, const Fragment* content, const MarkSet* m) const {
  if (!a && attrs.len > 0 && !default_attrs) return NodeRef();
  Fragment filled;
  const ContentMatch* tail_match = content_match;
  if (content && content->size() > 0) {
    Fragment prefix;
    if (!content_match->fill_before(*content, false, 0, nullptr, &prefix)) return NodeRef();
    filled = prefix.empty() ? *content : prefix.append(*content);
    tail_match = content_match->match_fragment(filled);
    if (!tail_match) return NodeRef();
  }
  if (!tail_match->valid_end) {
    Fragment suffix;
    if (!tail_match->fill_before(Fragment(), true, 0, nullptr, &suffix)) return NodeRef();
    filled = filled.empty() ? move(suffix) : filled.append(suffix);
  }
  return create(a, &filled, m);
}

// ------------------------------------------------------------------------------------------
// Node

Str Node::text() const {
  IW_ASSERT(type->is_text);
  return Str((const char*)this + kTextOffset, size_);
}

const Value& Node::attr(Str n) const {
  i32 i = type->attr_index(n);
  const Attrs* a = attrs();
  return i >= 0 && a ? a->values()[i] : kNullValue;
}

void Node::append_text_content(String& out) const {
  if (is_text()) {
    out.append(text());
  } else if (is_leaf() && type->to_text) {
    type->to_text(this, out);
  } else {
    bool first = true;
    content_.append_text_between(out, 0, content_.size(), Str(), Str(), &first);
  }
}

String Node::text_content() const {
  String s;
  append_text_content(s);
  return s;
}

String Node::text_between(i32 from, i32 to, Str block_separator, Str leaf_text) const {
  if (is_text()) return String(sub(text(), (usize)from, (usize)max(0, to - from)));
  return content_.text_between(from, to, block_separator, leaf_text);
}

bool Node::same_markup(const Node* other) const {
  return type == other->type && marks == other->marks && attrs_eq(attrs(), other->attrs());
}

bool Node::eq(const Node* other) const {
  if (this == other) return true;
  if (!same_markup(other)) return false;
  return is_text() ? text() == other->text() : content_.eq(other->content_);
}

bool Node::has_markup(const NodeType* t, const Attrs* a, const MarkSet* m) const {
  return type == t && attrs_eq(attrs(), a ? a : t->default_attrs) && marks == m;
}

NodeRef Node::copy(const Fragment& content) const {
  if (is_text() || content.root == content_.root) return NodeRef(this);
  return make_node(type, attrs_, content, marks);
}

NodeRef Node::mark(const MarkSet* m) const {
  if (m == marks) return NodeRef(this);
  if (is_text()) return make_text(type, text(), m);
  return make_node(type, attrs_, content_, m);
}

NodeRef Node::with_text(Str t) const { return node_with_text(this, t); }

NodeRef Node::cut(i32 from, i32 to) const {
  if (is_text()) {
    i32 end = min(to, (i32)size_);
    if (from == 0 && end == (i32)size_) return NodeRef(this);
    // Positions come from carets, selections and steps, which stay on character boundaries
    // (untrusted steps are checked when applied): a cut inside a UTF-8 sequence is a caller bug.
    Str t = text();
    IW_ASSERT((from <= 0 || ((u8)t[(usize)from] & 0xC0) != 0x80) && (end >= (i32)t.len() || ((u8)t[(usize)end] & 0xC0) != 0x80));
    return with_text(sub(t, (usize)from, (usize)(end - from)));
  }
  i32 end = min(to, content_.size());
  if (from == 0 && end == content_.size()) return NodeRef(this);
  return copy(content_.cut(from, end));
}

const Node* Node::node_at(i32 pos) const {
  const Node* cur = this;
  for (;;) {
    if (pos < 0 || pos >= cur->content_size()) return nullptr;
    IndexOffset found = cur->content().find_index(pos);
    if (found.index >= cur->child_count()) return nullptr;
    const Node* ch = cur->child(found.index);
    if (found.offset == pos || ch->is_text()) return ch;
    cur = ch;
    pos = pos - found.offset - 1;
  }
}

Node::ChildAt Node::child_after(i32 pos) const {
  if (pos == content_size()) return ChildAt{nullptr, child_count(), pos};
  IndexOffset found = content().find_index(pos);
  return ChildAt{child(found.index), found.index, found.offset};
}

Node::ChildAt Node::child_before(i32 pos) const {
  if (pos == 0) return ChildAt{nullptr, 0, 0};
  IndexOffset found = content().find_index(pos);
  if (found.offset < pos) return ChildAt{child(found.index), found.index, found.offset};
  const Node* ch = child(found.index - 1);
  return ChildAt{ch, found.index - 1, found.offset - ch->node_size()};
}

bool Node::range_has_mark(i32 from, i32 to, const MarkType* t) const {
  bool found = false;
  if (to > from) {
    nodes_between(from, to, [&](const Node* n, i32, const Node*, i32) {
      if (t->is_in_set(n->marks)) found = true;
      return !found;
    });
  }
  return found;
}

bool Node::range_has_mark(i32 from, i32 to, const Mark* m) const {
  bool found = false;
  if (to > from) {
    nodes_between(from, to, [&](const Node* n, i32, const Node*, i32) {
      if (is_in_set(m, n->marks)) found = true;
      return !found;
    });
  }
  return found;
}

const ContentMatch* Node::content_match_at(i32 index) const {
  const ContentMatch* m = type->content_match->match_trusted(content(), 0, index);
  IW_CHECK(m);  // the node's content is invalid
  return m;
}

bool Node::can_replace(i32 from, i32 to, const Fragment& replacement, i32 start, i32 end) const {
  if (end < 0) end = replacement.child_count();
  const ContentMatch* cur = content_match_at(from);
  if (!cur) return false;
  cur = cur->match_fragment(replacement, start, end);
  if (!cur) return false;
  const ContentMatch* tail = cur->match_tail(content(), to, content_match_at(to));
  if (!tail || !tail->valid_end) return false;
  if (!type->all_marks) {
    for (i32 i = start; i < end; i++)
      if (!type->allows_marks(replacement.child(i)->marks)) return false;
  }
  return true;
}

bool Node::can_replace_with(i32 from, i32 to, const NodeType* child_type, const MarkSet* child_marks) const {
  if (child_marks && !type->allows_marks(child_marks)) return false;
  const ContentMatch* cur = content_match_at(from);
  if (!cur) return false;
  cur = cur->match_type(child_type);
  if (!cur) return false;
  const ContentMatch* tail = cur->match_tail(content(), to, content_match_at(to));
  return tail != nullptr && tail->valid_end;
}

bool Node::can_append(const Node* other) const {
  if (other->content_size()) return can_replace(child_count(), child_count(), other->content());
  return type->compatible_content(other->type);
}

const char* Node::check() const {
  if (!is_text() && !type->valid_content(content_)) return "invalid content";
  const char* err = nullptr;
  if (!is_text() && !type->check_attrs(attrs_, &err)) return err;
  MarkSetRef copy;
  for (u32 i = 0, n = set_count(marks); i < n; i++) copy = add_to_set(marks->items()[i], copy.get());
  if (copy.get() != marks) return "invalid collection of marks";
  if (is_text()) {
    if (size_ == 0) return "empty text node";
    return nullptr;
  }
  const Node* prev = nullptr;
  const char* bad = nullptr;
  content_.for_each([&](const Node* child, i32, i32) {
    if (bad) return;
    if (prev && prev->is_text() && child->is_text() && prev->same_markup(child)) {
      bad = "adjacent text nodes with equal marks (fragment not normalized)";
      return;
    }
    bad = child->check();
    prev = child;
  });
  return bad;
}

static void append_quoted(String& out, Str s) {
  out.append('"');
  for (char c : s) {
    switch (c) {
      case '"': out.append("\\\""); break;
      case '\\': out.append("\\\\"); break;
      case '\n': out.append("\\n"); break;
      case '\r': out.append("\\r"); break;
      case '\t': out.append("\\t"); break;
      default:
        if ((u8)c < 0x20) out.appendf("\\u%04x", (u32)(u8)c);
        else out.append(c);
    }
  }
  out.append('"');
}

void Node::append_string(String& out) const {
  u32 nm = set_count(marks);
  for (u32 i = nm; i > 0; i--) {
    Str name = marks->items()[i - 1]->type->name;
    out.append(name);
    out.append('(');
  }
  if (is_text()) {
    append_quoted(out, text());
  } else {
    out.append(type->name);
    if (content_.size()) {
      out.append('(');
      content_.append_string(out);
      out.append(')');
    }
  }
  for (u32 i = 0; i < nm; i++) out.append(')');
}

String Node::to_string() const {
  String s;
  append_string(s);
  return s;
}

// ------------------------------------------------------------------------------------------
// DocSlice

namespace {

struct SliceDescentFrame {
  const Fragment* parent_frag = nullptr;
  const Node* child = nullptr;
  i32 child_index = 0;
};

struct SliceFrameStack {
  static constexpr u32 kInlineCap = 32;
  SliceDescentFrame inline_buf[kInlineCap];
  SliceDescentFrame* data = inline_buf;
  u32 len = 0;
  u32 cap = kInlineCap;

  void push(SliceDescentFrame frame, Arena& overflow) {
    if (len == cap) {
      u32 next_cap = cap * 2;
      SliceDescentFrame* grown = arena_array<SliceDescentFrame>(overflow, next_cap);
      memcpy(grown, data, len * sizeof(SliceDescentFrame));
      data = grown;
      cap = next_cap;
    }
    data[len++] = frame;
  }
};

Fragment rebuild_slice_path(const SliceFrameStack& frames, Fragment leaf) {
  for (u32 i = frames.len; i > 0; i--) {
    const SliceDescentFrame& frame = frames.data[i - 1];
    NodeRef updated_child = frame.child->copy(leaf);
    leaf = frame.parent_frag->replace_child(frame.child_index, updated_child.get());
  }
  return leaf;
}

}  // namespace

bool DocSlice::insert_at(i32 pos, const Fragment& fragment, DocSlice* out) const {
  i32 rem_offset = pos + open_start;
  if (rem_offset < 0 || rem_offset > content.size()) return false;

  ArenaScope scope(scratch());
  SliceFrameStack frames;
  const Fragment* cur_frag = &content;
  const Node* enclosing = nullptr;
  i32 rem_open_start = open_start;
  i32 rem_open_end = open_end;

  Fragment leaf;
  for (;;) {
    IndexOffset slot = cur_frag->find_index(rem_offset);
    const Node* child = cur_frag->maybe_child(slot.index);
    bool at_boundary = (slot.offset == rem_offset);
    if (at_boundary || (child && child->is_text())) {
      if (!at_boundary && child && child->is_text()) {
        i32 byte_offset = rem_offset - slot.offset;
        if (((u8)child->text()[(usize)byte_offset] & 0xC0) == 0x80) return false;
      }
      if (enclosing && !enclosing->can_replace(slot.index, slot.index, fragment)) return false;
      leaf = cur_frag->cut(0, rem_offset).append(fragment).append(cur_frag->cut(rem_offset));
      break;
    }
    if (!child) return false;

    bool at_start = (slot.index == 0);
    bool at_end = (slot.index == cur_frag->child_count() - 1);
    bool child_is_open = (at_start && rem_open_start > 0) || (at_end && rem_open_end > 0);
    frames.push(SliceDescentFrame{cur_frag, child, slot.index}, scratch());

    enclosing = child_is_open ? nullptr : child;
    rem_open_start = (at_start && rem_open_start > 0) ? (rem_open_start - 1) : 0;
    rem_open_end = (at_end && rem_open_end > 0) ? (rem_open_end - 1) : 0;
    rem_offset -= slot.offset + 1;
    cur_frag = &child->content();
  }

  Fragment updated = rebuild_slice_path(frames, move(leaf));
  if (out) *out = DocSlice{move(updated), open_start, open_end};
  return true;
}

bool DocSlice::remove_between(i32 from, i32 to, DocSlice* out) const {
  i32 start_offset = from + open_start;
  i32 end_offset = to + open_start;
  if (start_offset < 0 || end_offset < 0 || start_offset > content.size() || end_offset > content.size()) {
    return false;
  }

  ArenaScope scope(scratch());
  SliceFrameStack frames;
  const Fragment* cur_frag = &content;

  Fragment leaf;
  for (;;) {
    IndexOffset start_slot = cur_frag->find_index(start_offset);
    const Node* start_child = cur_frag->maybe_child(start_slot.index);
    IndexOffset end_slot = cur_frag->find_index(end_offset);
    bool start_at_boundary = (start_slot.offset == start_offset);
    if (start_at_boundary || (start_child && start_child->is_text())) {
      const Node* end_child = cur_frag->maybe_child(end_slot.index);
      if (end_slot.offset != end_offset && (!end_child || !end_child->is_text())) return false;
      leaf = cur_frag->cut(0, start_offset).append(cur_frag->cut(end_offset));
      break;
    }
    if (!start_child || start_slot.index != end_slot.index) return false;

    frames.push(SliceDescentFrame{cur_frag, start_child, start_slot.index}, scratch());
    start_offset -= start_slot.offset + 1;
    end_offset -= start_slot.offset + 1;
    cur_frag = &start_child->content();
  }

  Fragment updated = rebuild_slice_path(frames, move(leaf));
  if (out) *out = DocSlice{move(updated), open_start, open_end};
  return true;
}

DocSlice DocSlice::max_open(const Fragment& fragment, bool open_isolating) {
  i32 open_start = 0;
  const Node* edge = fragment.first_child();
  while (edge && !edge->is_leaf() && (open_isolating || !edge->type->isolating)) {
    open_start++;
    edge = edge->first_child();
  }
  i32 open_end = 0;
  edge = fragment.last_child();
  while (edge && !edge->is_leaf() && (open_isolating || !edge->type->isolating)) {
    open_end++;
    edge = edge->last_child();
  }
  return DocSlice{fragment, open_start, open_end};
}

void DocSlice::append_string(String& out) const {
  out.append('<');
  content.append_string(out);
  out.appendf(">(%d,%d)", open_start, open_end);
}

// ------------------------------------------------------------------------------------------
// ResolvedPos

void retain(const PathBlock* b) { b->rc++; }

void release(const PathBlock* b) {
  if (--b->rc == 0) mem_free((void*)b, sizeof(PathBlock) + (usize)b->count * sizeof(PathLevel));
}

ResolvedPos resolve(const Node* doc, i32 pos) {
  perf_count(Counter::Resolve);
  IW_CHECK(pos >= 0 && pos <= doc->content_size());

  PathLevel stack_buf[64];
  ArenaScope scope(scratch());
  PathLevel* levels = stack_buf;
  u32 cap = 64;
  u32 count = 0;

  const Node* cur = doc;
  i32 start = 0;
  i32 parent_offset = pos;
  for (;;) {
    IndexOffset found = cur->content().find_index(parent_offset);
    if (count == cap) {
      u32 ncap = cap * 2;
      PathLevel* nbuf = arena_array<PathLevel>(scratch(), ncap);
      memcpy(nbuf, levels, sizeof(PathLevel) * count);
      levels = nbuf;
      cap = ncap;
    }
    levels[count++] = PathLevel{cur, found.index, start + found.offset};
    if (found.offset == parent_offset) break;
    const Node* ch = cur->child(found.index);
    if (ch->is_text()) break;
    cur = ch;
    start += found.offset + 1;
    parent_offset -= found.offset + 1;
  }

  ResolvedPos r;
  r.pos = pos;
  r.depth = (i32)count - 1;
  r.parent_offset = parent_offset;
  if (count <= (u32)ResolvedPos::kInline) {
    memcpy(r.inline_levels, levels, sizeof(PathLevel) * count);
  } else {
    PathBlock* blk = (PathBlock*)mem_alloc(sizeof(PathBlock) + sizeof(PathLevel) * count);
    blk->rc = 1;
    blk->count = count;
    memcpy(blk->levels(), levels, sizeof(PathLevel) * count);
    r.deep = Ref<const PathBlock>::adopt(blk);
  }
  return r;
}

i32 ResolvedPos::index_after(i32 d) const {
  d = resolve_depth(d);
  i32 idx = level(d).index;
  if (d == depth && text_offset() == 0) return idx;
  return idx + 1;
}

i32 ResolvedPos::start(i32 d) const {
  d = resolve_depth(d);
  if (d == 0) return 0;
  return level(d - 1).offset + 1;
}

i32 ResolvedPos::end(i32 d) const {
  d = resolve_depth(d);
  return start(d) + level(d).node->content_size();
}

i32 ResolvedPos::before(i32 d) const {
  d = resolve_depth(d);
  IW_CHECK(d > 0);
  if (d == depth + 1) return pos;
  return level(d - 1).offset;
}

i32 ResolvedPos::after(i32 d) const {
  d = resolve_depth(d);
  IW_CHECK(d > 0);
  if (d == depth + 1) return pos;
  return level(d - 1).offset + level(d).node->node_size();
}

NodeRef ResolvedPos::node_after() const {
  const Node* p = parent();
  i32 idx = index();
  if (idx == p->child_count()) return NodeRef();
  const Node* ch = p->child(idx);
  i32 off = text_offset();
  return off ? ch->cut(off) : NodeRef(ch);
}

NodeRef ResolvedPos::node_before() const {
  const Node* p = parent();
  i32 off = text_offset();
  if (off) return p->child(index())->cut(0, off);
  i32 idx = index();
  return idx > 0 ? NodeRef(p->child(idx - 1)) : NodeRef();
}

const Node* ResolvedPos::child_after() const {
  const Node* p = parent();
  i32 idx = index();
  return idx < p->child_count() ? p->child(idx) : nullptr;
}

const Node* ResolvedPos::child_before() const {
  const Node* p = parent();
  i32 idx = index();
  if (text_offset() > 0) return p->child(idx);
  return idx > 0 ? p->child(idx - 1) : nullptr;
}

i32 ResolvedPos::pos_at_index(i32 idx, i32 d) const {
  d = resolve_depth(d);
  return start(d) + level(d).node->content().offset_at(idx);
}

namespace {

MarkSetRef drop_non_inclusive_boundary_marks(const MarkSet* source_marks, const Node* neighbor) {
  if (!source_marks) return MarkSetRef();
  MarkSetRef filtered(source_marks);
  const Mark* const* entries = source_marks->items();
  for (u32 i = 0; i < source_marks->count; i++) {
    const Mark* entry = entries[i];
    bool shared_with_neighbor = neighbor && is_in_set(entry, neighbor->marks);
    if (!entry->type->inclusive && !shared_with_neighbor) {
      filtered = remove_from_set(entry, filtered.get());
    }
  }
  return filtered;
}

}  // namespace

MarkSetRef ResolvedPos::marks() const {
  const Node* container = parent();
  if (container->content_size() == 0) return MarkSetRef();
  i32 child_idx = index();
  if (text_offset() > 0) return MarkSetRef(container->child(child_idx)->marks);

  const Node* primary = child_idx > 0 ? container->child(child_idx - 1) : nullptr;
  const Node* adjacent = child_idx < container->child_count() ? container->child(child_idx) : nullptr;
  if (!primary) {
    primary = adjacent;
    adjacent = nullptr;
  }
  return drop_non_inclusive_boundary_marks(primary->marks, adjacent);
}

bool ResolvedPos::marks_across(const ResolvedPos& other, MarkSetRef* out) const {
  const Node* first_inline = parent()->maybe_child(index());
  if (!first_inline || !first_inline->is_inline()) return false;
  MarkSetRef active = drop_non_inclusive_boundary_marks(first_inline->marks, other.child_after());
  if (out) *out = move(active);
  return true;
}

i32 ResolvedPos::shared_depth(i32 other_pos) const {
  for (i32 d = depth; d > 0; d--)
    if (start(d) <= other_pos && end(d) >= other_pos) return d;
  return 0;
}

void ResolvedPos::append_string(String& out) const {
  for (i32 i = 1; i <= depth; i++) {
    if (i > 1) out.append('/');
    out.append(node(i)->type->name);
    out.appendf("_%d", index(i - 1));
  }
  out.appendf(":%d", parent_offset);
}

bool block_range(const ResolvedPos& from, const ResolvedPos& to, NodeRange* out, NodePred pred, const void* ctx) {
  const ResolvedPos* lo = &from;
  const ResolvedPos* hi = &to;
  if (hi->pos < lo->pos) {
    lo = &to;
    hi = &from;
  }
  i32 d = lo->depth;
  if (lo->parent()->inline_content() || lo->pos == hi->pos) d--;
  for (; d >= 0; d--) {
    if (hi->pos <= lo->end(d) && (!pred || pred(lo->node(d), ctx))) {
      if (out) {
        out->from = *lo;
        out->to = *hi;
        out->depth = d;
      }
      return true;
    }
  }
  return false;
}

DocSlice node_slice(const Node* node, i32 from, i32 to, bool include_parents) {
  if (from == to) return DocSlice();
  ResolvedPos f = resolve(node, from);
  ResolvedPos t = resolve(node, to);
  i32 depth = include_parents ? 0 : f.shared_depth(to);
  i32 start = f.start(depth);
  const Node* n = f.node(depth);
  return DocSlice{n->content().cut(f.pos - start, t.pos - start), f.depth - depth, t.depth - depth};
}

// ------------------------------------------------------------------------------------------
// Replace algorithm
//
// Replacement content is collected in a builder
// that keeps runs of untouched children as index ranges into their source fragment. The usual
// result is a single persistent splice of the original fragment, and schema validation only
// looks at the nodes that were actually added when the content expression allows it.

namespace {

struct Piece {
  NodeRef node;                 // a single node, or null for a range
  const Node* source = nullptr;  // range: children [from, to) of source
  i32 from = 0, to = 0;
  bool trusted = false;
  bool is_range() const { return source != nullptr; }
};

struct ReplaceCtx {
  const Node* root;
  const char* error = nullptr;
};

struct Builder {
  Array<Piece> pieces;

  void add_node(NodeRef child) {
    if (!pieces.empty() && child->is_text()) {
      Piece& prev = pieces.last();
      if (prev.is_range()) {
        const Node* last_child = prev.source->child(prev.to - 1);
        if (last_child->is_text() && last_child->same_markup(child.get())) {
          if (--prev.to == prev.from) pieces.pop();
          String t(last_child->text());
          t.append(child->text());
          Piece p;
          p.node = last_child->with_text(t.str());
          pieces.push(move(p));
          return;
        }
      } else if (prev.node->is_text() && prev.node->same_markup(child.get())) {
        String t(prev.node->text());
        t.append(child->text());
        prev.node = prev.node->with_text(t.str());
        return;
      }
    }
    Piece p;
    p.node = move(child);
    pieces.push(move(p));
  }

  void add_range(const Node* source, i32 from, i32 to, bool trusted) {
    if (from >= to) return;
    if (!pieces.empty()) {
      Piece& prev = pieces.last();
      const Node* first = source->child(from);
      if (prev.is_range()) {
        if (prev.source->content().root == source->content().root && prev.to == from && prev.trusted == trusted) {
          prev.to = to;
          return;
        }
        const Node* prev_last = prev.source->child(prev.to - 1);
        if (prev_last->is_text() && first->is_text() && prev_last->same_markup(first)) {
          if (--prev.to == prev.from) pieces.pop();
          String t(prev_last->text());
          t.append(first->text());
          Piece p;
          p.node = prev_last->with_text(t.str());
          pieces.push(move(p));
          from++;
        }
      } else if (prev.node->is_text() && first->is_text() && prev.node->same_markup(first)) {
        String t(prev.node->text());
        t.append(first->text());
        prev.node = prev.node->with_text(t.str());
        from++;
      }
      if (from >= to) return;
    }
    Piece p;
    p.source = source;
    p.from = from;
    p.to = to;
    p.trusted = trusted;
    pieces.push(move(p));
  }

  void materialize(u32 from, u32 to, Array<const Node*>& out) const {
    for (u32 i = from; i < to; i++) {
      const Piece& p = pieces[i];
      if (p.is_range()) p.source->content().collect(p.from, p.to, out);
      else out.push(p.node.get());
    }
  }

  // When the outer pieces are a prefix and suffix of one fragment, this is a single splice.
  Fragment finish() const {
    u32 n = pieces.len;
    if (n == 0) return Fragment();
    const Piece& first = pieces[0];
    const Piece& last = pieces[n - 1];
    Array<const Node*> mid;
    if (first.is_range() && first.from == 0) {
      const Fragment& frag = first.source->content();
      if (n == 1 && first.to == frag.child_count()) return frag;
      if (n > 1 && last.is_range() && last.source->content().root == frag.root && last.to == frag.child_count() && first.to <= last.from) {
        materialize(1, n - 1, mid);
        return frag.splice(first.to, last.from, mid.slice());
      }
      materialize(1, n, mid);
      return frag.splice(first.to, frag.child_count(), mid.slice());
    }
    if (last.is_range() && last.to == last.source->child_count()) {
      materialize(0, n - 1, mid);
      return last.source->content().splice(0, last.from, mid.slice());
    }
    materialize(0, n, mid);
    return Fragment::from_array(mid.slice());
  }
};

bool check_repeat_child(const NodeType* type, const ContentMatch* repeat, const Node* child) {
  return repeat->match_type(child->type) && type->allows_marks(child->marks);
}

// Validates and builds a node from collected content. For S* / S+ content expressions only the
// pieces that did not come from an equally typed node of the current document are checked.
NodeRef close_built(const Node* node, Builder& b, ReplaceCtx& ctx) {
  if (ctx.error) return NodeRef();
  Fragment content = b.finish();
  const NodeType* type = node->type;
  const ContentMatch* start = type->content_match;
  const ContentMatch* repeat = start->repeat_state;
  if (repeat) {
    if (content.child_count() < start->repeat_min) {
      ctx.error = "invalid content: must not be empty";
      return NodeRef();
    }
    for (const Piece& p : b.pieces) {
      if (p.is_range()) {
        if (p.trusted && type->same_content_rules(p.source->type)) continue;
        for (i32 i = p.from; i < p.to; i++) {
          if (!check_repeat_child(type, repeat, p.source->child(i))) {
            ctx.error = "invalid content: node type not allowed";
            return NodeRef();
          }
        }
      } else if (!check_repeat_child(type, repeat, p.node.get())) {
        ctx.error = "invalid content: node type not allowed";
        return NodeRef();
      }
    }
  } else if (!type->valid_content(content)) {
    ctx.error = "invalid content";
    return NodeRef();
  }
  return node->copy(content);
}

struct SliceLevel {
  const Fragment* frag = nullptr;
  const Node* owner = nullptr;  // nullptr only at k == 0 (top of slice.content)
  const Node* child = nullptr;  // open wrapper entered at this level (nullptr at deepest level)
  i32 index = 0;
};

struct SliceEdge {
  i32 d_min = 0;
  i32 open = 0;
  i32 depth = 0;
  SliceLevel inline_levels[64];
  SliceLevel* levels = nullptr;

  const SliceLevel& at(i32 d) const { return levels[d - d_min]; }
};

bool init_slice_edge(const Fragment& content, i32 d_min, i32 open, bool is_end, SliceEdge& edge, Arena& tmp) {
  edge.d_min = d_min;
  edge.open = open;
  edge.depth = d_min + open;
  u32 count = (u32)(open + 1);
  edge.levels = count <= 64 ? edge.inline_levels : arena_array<SliceLevel>(tmp, count);

  const Fragment* cur_frag = &content;
  const Node* owner = nullptr;
  for (i32 k = 0; k < open; k++) {
    i32 n = cur_frag->child_count();
    if (n == 0) return false;
    i32 idx = is_end ? n - 1 : 0;
    const Node* ch = cur_frag->child(idx);
    if (ch->is_text()) return false;
    edge.levels[k] = SliceLevel{cur_frag, owner, ch, idx};
    owner = ch;
    cur_frag = &ch->content();
  }
  i32 final_idx = is_end ? cur_frag->child_count() : 0;
  edge.levels[open] = SliceLevel{cur_frag, owner, nullptr, final_idx};
  return true;
}

void add_doc_left(Builder& b, const ResolvedPos& p, i32 d) {
  const Node* n = p.node(d);
  i32 idx = p.index(d);
  b.add_range(n, 0, idx, true);
  if (p.depth == d && p.text_offset() > 0) b.add_node(p.node_before());
}

void add_doc_right(Builder& b, const ResolvedPos& p, i32 d) {
  const Node* n = p.node(d);
  i32 idx = p.index(d);
  if (p.depth > d) {
    idx++;
  } else if (p.text_offset() > 0) {
    b.add_node(p.node_after());
    idx++;
  }
  b.add_range(n, idx, n->child_count(), true);
}

void add_slice_range(Builder& b, const SliceLevel& lv, i32 from_idx, i32 to_idx) {
  if (from_idx >= to_idx) return;
  if (lv.owner) {
    b.add_range(lv.owner, from_idx, to_idx, false);
  } else {
    for (i32 i = from_idx; i < to_idx; i++) b.add_node(NodeRef(lv.frag->child(i)));
  }
}

NodeRef splice_empty_level(const ResolvedPos& f, const ResolvedPos& t, i32 d, ReplaceCtx& ctx) {
  Builder b;
  add_doc_left(b, f, d);
  if (f.depth > d && t.depth > d) {
    if (!t.node(d + 1)->type->compatible_content(f.node(d + 1)->type)) {
      ctx.error = "nodes at a joined level have incompatible content";
      return NodeRef();
    }
    NodeRef joined = splice_empty_level(f, t, d + 1, ctx);
    if (!joined) return NodeRef();
    b.add_node(move(joined));
  }
  add_doc_right(b, t, d);
  return close_built(f.node(d), b, ctx);
}

// Typing fast path: replacing a range inside (or at the edge of) one text node with text of the
// same marks rewrites that single text node. Validity is unchanged, so nothing is re-checked.
NodeRef replace_within_text(const ResolvedPos& from, const ResolvedPos& to, const Fragment& content) {
  if (content.child_count() != 1) return NodeRef();
  const Node* ins = content.child(0);
  if (!ins->is_text()) return NodeRef();
  const Node* parent = from.parent();
  i32 index = from.index();
  i32 start = from.pos - from.text_offset();
  if (!from.text_offset() && from.pos == to.pos && index > 0) {
    const Node* before = parent->child(index - 1);
    if (before->is_text() && before->same_markup(ins)) {
      index--;
      start -= before->node_size();
    }
  }
  const Node* target = parent->maybe_child(index);
  if (!target || !target->is_text() || to.pos > start + target->node_size() || !target->same_markup(ins)) return NodeRef();
  Str old = target->text();
  String text;
  text.buf.reserve((u32)(old.len() + ins->size_ + 1));
  text.append(sub(old, 0, (usize)(from.pos - start)));
  text.append(ins->text());
  text.append(sub(old, (usize)(to.pos - start)));
  NodeRef updated = target->with_text(text.str());
  return parent->copy(parent->content().replace_child(index, updated.get()));
}

NodeRef splice_left_level(const ResolvedPos& f, const SliceEdge& s, i32 d, ReplaceCtx& ctx) {
  Builder b;
  add_doc_left(b, f, d);
  const SliceLevel& sl = s.at(d);
  bool join_left = f.depth > d && s.depth > d;
  if (join_left) {
    if (!sl.child->type->compatible_content(f.node(d + 1)->type)) {
      ctx.error = "nodes at a joined level have incompatible content";
      return NodeRef();
    }
    NodeRef joined = splice_left_level(f, s, d + 1, ctx);
    if (!joined) return NodeRef();
    b.add_node(move(joined));
  }
  i32 start_idx = sl.index + (join_left ? 1 : 0);
  add_slice_range(b, sl, start_idx, sl.frag->child_count());
  return close_built(f.node(d), b, ctx);
}

NodeRef splice_right_level(const SliceEdge& e, const ResolvedPos& t, i32 d, ReplaceCtx& ctx) {
  Builder b;
  const SliceLevel& el = e.at(d);
  add_slice_range(b, el, 0, el.index);
  bool join_right = t.depth > d && e.depth > d;
  if (join_right) {
    if (!t.node(d + 1)->type->compatible_content(el.child->type)) {
      ctx.error = "nodes at a joined level have incompatible content";
      return NodeRef();
    }
    NodeRef joined = splice_right_level(e, t, d + 1, ctx);
    if (!joined) return NodeRef();
    b.add_node(move(joined));
  }
  add_doc_right(b, t, d);
  return close_built(el.owner, b, ctx);
}

NodeRef splice_both_level(const ResolvedPos& f, const SliceEdge& s, const SliceEdge& e, const ResolvedPos& t, i32 d,
                          ReplaceCtx& ctx) {
  Builder b;
  if (d < s.d_min) {
    if (!t.node(d + 1)->type->compatible_content(f.node(d + 1)->type)) {
      ctx.error = "nodes at a joined level have incompatible content";
      return NodeRef();
    }
    add_doc_left(b, f, d);
    NodeRef inner = splice_both_level(f, s, e, t, d + 1, ctx);
    if (!inner) return NodeRef();
    b.add_node(move(inner));
    add_doc_right(b, t, d);
    return close_built(f.node(d), b, ctx);
  }

  const SliceLevel& sl = s.at(d);
  const SliceLevel& el = e.at(d);
  bool join_left = f.depth > d && s.depth > d;
  bool join_right = t.depth > d && e.depth > d;

  if (join_left && !sl.child->type->compatible_content(f.node(d + 1)->type)) {
    ctx.error = "nodes at a joined level have incompatible content";
    return NodeRef();
  }
  if (join_right && !t.node(d + 1)->type->compatible_content(el.child->type)) {
    ctx.error = "nodes at a joined level have incompatible content";
    return NodeRef();
  }

  add_doc_left(b, f, d);
  if (join_left && join_right && sl.index == el.index) {
    if (!el.child->type->compatible_content(f.node(d + 1)->type)) {
      ctx.error = "nodes at a joined level have incompatible content";
      return NodeRef();
    }
    NodeRef inner = splice_both_level(f, s, e, t, d + 1, ctx);
    if (!inner) return NodeRef();
    b.add_node(move(inner));
  } else {
    if (join_left) {
      NodeRef left = splice_left_level(f, s, d + 1, ctx);
      if (!left) return NodeRef();
      b.add_node(move(left));
    }
    i32 mid_from = sl.index + (join_left ? 1 : 0);
    add_slice_range(b, sl, mid_from, el.index);
    if (join_right) {
      NodeRef right = splice_right_level(e, t, d + 1, ctx);
      if (!right) return NodeRef();
      b.add_node(move(right));
    }
  }
  add_doc_right(b, t, d);
  return close_built(f.node(d), b, ctx);
}

// Whether the text at an edge of the slice was cut inside a UTF-8 sequence (a slice taken at
// positions inside a character).
bool edge_char_cut(const DocSlice& slice) {
  const Node* first = slice.content.first_child();
  while (first && !first->is_text() && first->child_count()) first = first->first_child();
  if (first && first->is_text() && ((u8)first->text()[0] & 0xC0) == 0x80) return true;
  const Node* last = slice.content.last_child();
  while (last && !last->is_text() && last->child_count()) last = last->last_child();
  if (!last || !last->is_text()) return false;
  Str t = last->text();
  usize lead = t.len() - 1;
  while (lead > 0 && t.len() - lead < 4 && ((u8)t[lead] & 0xC0) == 0x80) lead--;
  u8 b = (u8)t[lead];
  usize want = b < 0x80 ? 1 : b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1;
  return t.len() - lead < want;
}

}  // namespace

bool inside_char(const ResolvedPos& p) {
  i32 off = p.text_offset();
  if (!off) return false;
  Str t = p.parent()->child(p.index())->text();
  return ((u8)t[(usize)off] & 0xC0) == 0x80;
}

NodeRef node_replace(const Node* doc, i32 from, i32 to, const DocSlice& slice, const char** err) {
  if (err) *err = nullptr;
  auto fail = [&](const char* msg) -> NodeRef {
    if (err) *err = msg;
    return NodeRef();
  };
  if (from < 0 || to < from || to > doc->content_size()) return fail("position out of range");

  ResolvedPos f = resolve(doc, from);
  ResolvedPos t = (to == from) ? f : resolve(doc, to);

  if (slice.open_start < 0 || slice.open_end < 0) return fail("the slice's open depths do not match the positions");
  if (slice.open_start > f.depth) return fail("the slice is open deeper than the insertion point");
  if (f.depth - slice.open_start != t.depth - slice.open_end) return fail("the slice's open depths do not match the positions");
  if (inside_char(f) || (to != from && inside_char(t))) return fail("position inside a UTF-8 character");
  if (edge_char_cut(slice)) return fail("inserted text cut inside a UTF-8 character");

  i32 d_min = f.depth - slice.open_start;
  i32 d_top = 0;
  while (d_top < d_min && f.index(d_top) == t.index(d_top)) d_top++;

  ReplaceCtx ctx{doc, nullptr};
  NodeRef replaced;

  if (slice.content.size() == 0) {
    replaced = splice_empty_level(f, t, d_top, ctx);
  } else if (slice.open_start == 0 && slice.open_end == 0 && d_top == d_min) {
    replaced = replace_within_text(f, t, slice.content);
    if (!replaced) {
      Builder b;
      add_doc_left(b, f, d_top);
      for (i32 i = 0, n = slice.content.child_count(); i < n; i++) b.add_node(NodeRef(slice.content.child(i)));
      add_doc_right(b, t, d_top);
      replaced = close_built(f.node(d_top), b, ctx);
    }
  } else {
    ArenaScope scope(scratch());
    SliceEdge s_edge;
    SliceEdge e_edge;
    if (!init_slice_edge(slice.content, d_min, slice.open_start, false, s_edge, scratch()) ||
        !init_slice_edge(slice.content, d_min, slice.open_end, true, e_edge, scratch())) {
      return fail("replace failed");
    }
    replaced = splice_both_level(f, s_edge, e_edge, t, d_top, ctx);
  }

  if (!replaced) return fail(ctx.error ? ctx.error : "replace failed");

  for (i32 d = d_top - 1; d >= 0; d--) {
    const Node* anc = f.node(d);
    replaced = anc->copy(anc->content().replace_child(f.index(d), replaced.get()));
  }
  return replaced;
}

}  // namespace iw::model
