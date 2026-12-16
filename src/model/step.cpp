// Steps and position mapping.
#include "model/step.h"

namespace iw::model {

bool attrs_eq(const Attrs* a, const Attrs* b);
Attrs* attrs_alloc(u32 count);
Value* attrs_values(Attrs* a);
NodeRef node_with_attrs(const Node* node, const Attrs* attrs);

// ------------------------------------------------------------------------------------------
// StepMap

// A recover value names one edit of the map (low 16 bits) and a distance into its old range (the bits above).
struct EditOffset {
  u32 edit = 0;
  i32 into = 0;

  static EditOffset unpack(i64 value) { return {(u32)(value & 0xFFFF), (i32)(value >> 16)}; }
  i64 pack() const { return (i64)edit | ((i64)into << 16); }
};

i32 StepMap::recover(i64 value) const {
  EditOffset at = EditOffset::unpack(value);
  IW_ASSERT(at.edit < 2);
  // Edits past count are read too: they hold zeros, or what invert() made of them.
  i32 out = ranges[at.edit * 3] + at.into;
  for (u32 j = 0; j < at.edit; j++) out += ranges[j * 3 + 2] - ranges[j * 3 + 1];
  return out;
}

MapResult StepMap::map_result(i32 pos, i32 assoc) const {
  bool to_left = assoc < 0;
  i32 drift = 0;
  for (u32 j = 0; j < count; j++) {
    i32 first = ranges[j * 3], removed = ranges[j * 3 + 1], added = ranges[j * 3 + 2];
    i32 last = first + removed;
    if (first > pos) break;
    if (last < pos) {
      drift += added - removed;
      continue;
    }
    i32 out_first = first + drift, out_last = out_first + added;
    bool inserted_only = removed == 0;
    bool on_open = !inserted_only && pos == first;
    bool on_close = !inserted_only && pos == last;
    bool inside = !inserted_only && !on_open && !on_close;
    bool side_lost = inside || (on_open && !to_left) || (on_close && to_left);
    MapResult r;
    r.pos = on_open || (!on_close && to_left) ? out_first : out_last;
    r.del_info = inserted_only || on_open ? kDelAfter : on_close ? kDelBefore : kDelAcross;
    if (side_lost) {
      r.del_info = (u8)(r.del_info | kDelSide);
      r.recover = EditOffset{j, pos - first}.pack();
    }
    return r;
  }
  MapResult r;
  r.pos = pos + drift;
  return r;
}

i32 StepMap::map(i32 pos, i32 assoc) const { return map_result(pos, assoc).pos; }

bool StepMap::touches(i32 pos, i64 value) const {
  u32 wanted = EditOffset::unpack(value).edit;
  for (u32 j = 0; j < count; j++) {
    i32 first = ranges[j * 3];
    if (first > pos) return false;
    if (j == wanted && pos <= first + ranges[j * 3 + 1]) return true;
  }
  return false;
}

// ------------------------------------------------------------------------------------------
// Mapping

i32 MapView::get_mirror(u32 n) const {
  for (u32 i = 0; i < mirror_len; i++)
    if (mirror[i] == (i32)n) return mirror[i ^ 1];
  return -1;
}

MapResult MapView::map_result(i32 pos, i32 assoc) const {
  u8 del_info = 0;
  for (u32 i = from; i < to; i++) {
    MapResult r = maps[i].map_result(pos, assoc);
    if (r.recover >= 0) {
      // A later map in this view that undoes this one puts the position back where it was.
      i32 partner = get_mirror(i);
      if (partner > (i32)i && partner < (i32)to) {
        pos = maps[partner].recover(r.recover);
        i = (u32)partner;
        continue;
      }
    }
    del_info |= r.del_info;
    pos = r.pos;
  }
  MapResult r;
  r.pos = pos;
  r.del_info = del_info;
  return r;
}

i32 MapView::map(i32 pos, i32 assoc) const { return map_result(pos, assoc).pos; }

Mapping Mapping::clone() const {
  Mapping m;
  m.maps.append(maps.data, maps.len);
  m.mirror.append(mirror.data, mirror.len);
  return m;
}

void Mapping::append_map(const StepMap& map, i32 mirrors) {
  maps.push(map);
  if (mirrors >= 0) set_mirror(maps.len - 1, (u32)mirrors);
}

void Mapping::append_mapping(const MapView& other) {
  u32 base = maps.len;
  for (u32 i = other.from; i < other.to; i++) {
    i32 partner = other.get_mirror(i);
    bool inside = partner >= (i32)other.from && partner < (i32)i;
    append_map(other.maps[i], inside ? (i32)(base + (u32)partner - other.from) : -1);
  }
}

void Mapping::append_mapping_inverted(const MapView& other) {
  u32 base = maps.len;
  for (u32 i = other.to; i-- > other.from;) {
    i32 partner = other.get_mirror(i);
    bool inside = partner > (i32)i && partner < (i32)other.to;
    append_map(other.maps[i].invert(), inside ? (i32)(base + other.to - 1 - (u32)partner) : -1);
  }
}

Mapping Mapping::invert() const {
  Mapping m;
  m.append_mapping_inverted(view());
  return m;
}

// ------------------------------------------------------------------------------------------
// Step data

void retain(const StepData* s) { s->rc++; }

void release(const StepData* s) {
  if (--s->rc) return;
  s->~StepData();
  mem_free((void*)s, sizeof(StepData));
}

static StepData* step_alloc(StepKind kind) {
  StepData* s = IW_NEW(mem_alloc(sizeof(StepData))) StepData();
  s->rc = 1;
  s->kind = kind;
  s->structure = false;
  s->from = s->to = s->gap_from = s->gap_to = s->insert = 0;
  return s;
}

static Step step_adopt(StepData* s) { return Step{Ref<const StepData>::adopt(s)}; }

Step replace_step(i32 from, i32 to, const DocSlice& slice, bool structure) {
  StepData* s = step_alloc(StepKind::Replace);
  s->from = from;
  s->to = to;
  s->slice = slice;
  s->structure = structure;
  return step_adopt(s);
}

Step replace_around_step(i32 from, i32 to, i32 gap_from, i32 gap_to, const DocSlice& slice, i32 insert, bool structure) {
  StepData* s = step_alloc(StepKind::ReplaceAround);
  s->from = from;
  s->to = to;
  s->gap_from = gap_from;
  s->gap_to = gap_to;
  s->slice = slice;
  s->insert = insert;
  s->structure = structure;
  return step_adopt(s);
}

static Step mark_step(StepKind kind, i32 from, i32 to, const Mark* mark) {
  StepData* s = step_alloc(kind);
  s->from = from;
  s->to = to;
  s->mark = MarkRef(mark);
  return step_adopt(s);
}

Step add_mark_step(i32 from, i32 to, const Mark* mark) { return mark_step(StepKind::AddMark, from, to, mark); }
Step remove_mark_step(i32 from, i32 to, const Mark* mark) { return mark_step(StepKind::RemoveMark, from, to, mark); }
Step add_node_mark_step(i32 pos, const Mark* mark) { return mark_step(StepKind::AddNodeMark, pos, pos, mark); }
Step remove_node_mark_step(i32 pos, const Mark* mark) { return mark_step(StepKind::RemoveNodeMark, pos, pos, mark); }

Step set_node_marks_step(i32 pos, const MarkSet* marks) {
  StepData* s = step_alloc(StepKind::SetNodeMarks);
  s->from = s->to = pos;
  s->marks = MarkSetRef(set_count(marks) ? marks : nullptr);
  return step_adopt(s);
}

Step attr_step(i32 pos, Str attr, const Value& value) {
  StepData* s = step_alloc(StepKind::Attr);
  s->from = s->to = pos;
  s->attr = Value::string(attr);
  s->value = value;
  return step_adopt(s);
}

Step doc_attr_step(Str attr, const Value& value) {
  StepData* s = step_alloc(StepKind::DocAttr);
  s->attr = Value::string(attr);
  s->value = value;
  return step_adopt(s);
}

// ------------------------------------------------------------------------------------------
// Helpers

StepResult step_result_from_replace(const Node* doc, i32 from, i32 to, const DocSlice& slice) {
  const char* err = nullptr;
  NodeRef d = node_replace(doc, from, to, slice, &err);
  StepResult r;
  if (d) r.doc = move(d);
  else r.failed = err ? err : "replace failed";
  return r;
}

static StepResult ok(const Node* doc) { return StepResult{NodeRef(doc), nullptr}; }
static StepResult fail(const char* msg) { return StepResult{NodeRef(), msg}; }

// Whether a structure step that removes [from, to) would drop content. The to - from tokens
// are read from `from`, or from just past the text node that `from` cuts. A closing token is
// allowed only while no token has opened a node, and never where the document's own content ends.
// An opening token must open a node that is not a leaf, and once a token has opened a node, the
// next token must open that node's first child. A token that breaks these rules means content.
static bool range_has_content(const Node* doc, i32 from, i32 to) {
  ResolvedPos start = resolve(doc, from);
  i32 level = start.depth;
  i32 index = start.index_after(level);
  const Node* opened = nullptr;
  for (i32 read = 0; read < to - from; read++) {
    const Node* entered;
    if (opened) {
      entered = opened->first_child();
    } else if (index < start.node(level)->child_count()) {
      entered = start.node(level)->child(index);
    } else if (level > 0) {
      level--;
      index = start.index_after(level);
      continue;
    } else {
      return true;
    }
    if (!entered || entered->is_leaf()) return true;
    opened = entered;
  }
  return false;
}

static Fragment fragment_from_refs(const Array<NodeRef>& nodes) {
  return Fragment::from_array(Slice<const Node* const>((const Node* const*)nodes.data, nodes.len));
}

// content with a mark added to (or removed from) its inline nodes, deepest first; parent holds
// content. Sets *changed when some node differs (unchanged nodes and sets keep their pointers).
static Fragment remark_children(const Fragment& content, const Node* parent, const Mark* mark, bool adding, bool* changed) {
  Array<NodeRef> nodes;
  nodes.reserve((u32)content.child_count());
  bool differs = false;
  content.for_each([&](const Node* child, i32, i32) {
    NodeRef node(child);
    if (child->content_size() > 0) {
      bool inner = false;
      Fragment rebuilt = remark_children(child->content(), child, mark, adding, &inner);
      if (inner) node = child->copy(rebuilt);
    }
    if (node->is_inline()) {
      if (!adding) node = node->mark(remove_from_set(mark, node->marks).get());
      else if (node->is_atom() && parent->type->allows_mark_type(mark->type))
        node = node->mark(add_to_set(mark, node->marks).get());
    }
    if (node.get() != child) differs = true;
    nodes.push(move(node));
  });
  if (!differs) return content;
  *changed = true;
  return fragment_from_refs(nodes);
}

static NodeRef replace_node_at(const Node* doc, i32 pos, const Node* updated) {
  ResolvedPos p = resolve(doc, pos);
  NodeRef node(updated);
  for (i32 d = p.depth; d >= 0; d--) {
    const Node* parent = p.node(d);
    node = parent->copy(parent->content().replace_child(p.index(d), node.get()));
  }
  return node;
}

// Attrs of node with one attribute changed: the same pointer when unchanged, null with err set
// when the attribute is unknown or the value invalid.
static AttrsRef with_attr(const Node* node, Str name, const Value& value, const char** err) {
  i32 i = node->type->attr_index(name);
  if (i < 0) {
    *err = "the node type has no such attribute";
    return AttrsRef();
  }
  const Attrs* a = node->attrs();
  if (a->values()[i] == value) return AttrsRef(a);
  const AttrDef& def = node->type->attrs[(u32)i];
  if (def.validate && !(def.validate & (1u << (u32)value.kind))) {
    *err = "invalid attribute value type";
    return AttrsRef();
  }
  Attrs* copy = attrs_alloc(a->count);
  Value* v = attrs_values(copy);
  for (u32 k = 0; k < a->count; k++) v[k] = (i32)k == i ? value : a->values()[k];
  return AttrsRef::adopt(copy);
}

// ------------------------------------------------------------------------------------------
// Step

StepResult Step::apply(const Node* doc) const {
  const StepData& s = *d;
  i32 size = doc->content_size();
  switch (s.kind) {
    case StepKind::Replace:
      if (s.from < 0 || s.to < s.from || s.to > size) return fail("position out of range");
      if (s.structure && range_has_content(doc, s.from, s.to)) return fail("structure replace would overwrite content");
      return step_result_from_replace(doc, s.from, s.to, s.slice);
    case StepKind::ReplaceAround: {
      if (s.from < 0 || s.from > s.gap_from || s.gap_from > s.gap_to || s.gap_to > s.to || s.to > size)
        return fail("position out of range");
      if (s.insert < 0 || s.insert > s.slice.size()) return fail("insert position out of range");
      if (s.structure && (range_has_content(doc, s.from, s.gap_from) || range_has_content(doc, s.gap_to, s.to)))
        return fail("structure gap-replace would overwrite content");
      if (inside_char(resolve(doc, s.gap_from)) || inside_char(resolve(doc, s.gap_to)))
        return fail("position inside a UTF-8 character");
      DocSlice gap = node_slice(doc, s.gap_from, s.gap_to);
      if (gap.open_start || gap.open_end) return fail("gap is not a flat range");
      DocSlice filled;
      if (!s.slice.insert_at(s.insert, gap.content, &filled)) return fail("content does not fit in gap");
      return step_result_from_replace(doc, s.from, s.to, filled);
    }
    case StepKind::AddMark:
    case StepKind::RemoveMark: {
      if (s.from < 0 || s.to < s.from || s.to > size) return fail("position out of range");
      ResolvedPos start = resolve(doc, s.from);
      if (inside_char(start) || inside_char(resolve(doc, s.to))) return fail("position inside a UTF-8 character");
      DocSlice old = node_slice(doc, s.from, s.to);
      const Node* parent = start.node(start.shared_depth(s.to));
      bool changed = false;
      Fragment content = remark_children(old.content, parent, s.mark.get(), s.kind == StepKind::AddMark, &changed);
      if (!changed) return ok(doc);
      return step_result_from_replace(doc, s.from, s.to, DocSlice{move(content), old.open_start, old.open_end});
    }
    case StepKind::AddNodeMark:
    case StepKind::RemoveNodeMark: {
      bool adding = s.kind == StepKind::AddNodeMark;
      if (s.from < 0 || s.from > size) return fail("position out of range");
      const Node* node = doc->node_at(s.from);
      if (!node) return fail("no node at mark step's position");
      if (node->is_text()) return fail(adding ? "use add_mark_step to mark text" : "use remove_mark_step to unmark text");
      MarkSetRef updated = adding ? add_to_set(s.mark.get(), node->marks) : remove_from_set(s.mark.get(), node->marks);
      if (updated.get() == node->marks) return ok(doc);
      if (adding && !resolve(doc, s.from).parent()->type->allows_marks(updated.get())) return fail("mark is not allowed here");
      NodeRef marked = node->mark(updated.get());
      return StepResult{replace_node_at(doc, s.from, marked.get()), nullptr};
    }
    case StepKind::SetNodeMarks: {
      if (s.from < 0 || s.from > size) return fail("position out of range");
      const Node* node = doc->node_at(s.from);
      if (!node) return fail("no node at mark step's position");
      if (node->is_text()) return fail("cannot set marks on a text node");
      if (s.marks.get() == node->marks) return ok(doc);
      if (s.marks && !resolve(doc, s.from).parent()->type->allows_marks(s.marks.get())) return fail("mark is not allowed here");
      NodeRef marked = node->mark(s.marks.get());
      return StepResult{replace_node_at(doc, s.from, marked.get()), nullptr};
    }
    case StepKind::Attr: {
      if (s.from < 0 || s.from > size) return fail("position out of range");
      const Node* node = doc->node_at(s.from);
      if (!node) return fail("no node at attribute step's position");
      if (node->is_text()) return fail("the node type has no such attribute");
      const char* err = nullptr;
      AttrsRef attrs = with_attr(node, s.attr.str(), s.value, &err);
      if (!attrs) return fail(err);
      if (attrs.get() == node->attrs()) return ok(doc);
      NodeRef updated = node_with_attrs(node, attrs.get());
      return StepResult{replace_node_at(doc, s.from, updated.get()), nullptr};
    }
    case StepKind::DocAttr: {
      const char* err = nullptr;
      AttrsRef attrs = with_attr(doc, s.attr.str(), s.value, &err);
      if (!attrs) return fail(err);
      if (attrs.get() == doc->attrs()) return ok(doc);
      return StepResult{node_with_attrs(doc, attrs.get()), nullptr};
    }
  }
  return fail("unknown step");
}

StepMap Step::get_map() const {
  const StepData& s = *d;
  if (s.kind == StepKind::Replace) return StepMap::make(s.from, s.to - s.from, s.slice.size());
  if (s.kind == StepKind::ReplaceAround)
    return StepMap::make2(s.from, s.gap_from - s.from, s.insert, s.gap_to, s.to - s.gap_to, s.slice.size() - s.insert);
  return StepMap();
}

Step Step::invert(const Node* doc) const {
  const StepData& s = *d;
  switch (s.kind) {
    case StepKind::Replace: return replace_step(s.from, s.from + s.slice.size(), node_slice(doc, s.from, s.to));
    case StepKind::ReplaceAround: {
      i32 gap = s.gap_to - s.gap_from;
      DocSlice outside;
      bool flat = node_slice(doc, s.from, s.to).remove_between(s.gap_from - s.from, s.gap_to - s.from, &outside);
      IW_CHECK(flat);  // cannot fail when doc is the document this step was applied to
      return replace_around_step(s.from, s.from + s.slice.size() + gap, s.from + s.insert, s.from + s.insert + gap, outside,
                                 s.gap_from - s.from, s.structure);
    }
    case StepKind::AddMark: return remove_mark_step(s.from, s.to, s.mark.get());
    case StepKind::RemoveMark: return add_mark_step(s.from, s.to, s.mark.get());
    case StepKind::AddNodeMark: {
      const Node* node = doc->node_at(s.from);
      if (node && !node->is_text()) {
        MarkSetRef updated = add_to_set(s.mark.get(), node->marks);
        if (updated.get() == node->marks) return add_node_mark_step(s.from, s.mark.get());
        u32 displaced = 0;
        const Mark* only_displaced = nullptr;
        for (u32 i = 0, n = set_count(node->marks); i < n; i++) {
          const Mark* m = node->marks->items()[i];
          if (!is_in_set(m, updated.get())) {
            only_displaced = m;
            displaced++;
          }
        }
        if (displaced == 0) return remove_node_mark_step(s.from, s.mark.get());
        if (displaced == 1 && add_to_set(only_displaced, updated.get()).get() == node->marks)
          return add_node_mark_step(s.from, only_displaced);
        // Asymmetric or multi-mark exclusion cannot be undone by adding one mark back; restore the
        // node's original mark set directly.
        return set_node_marks_step(s.from, node->marks);
      }
      return remove_node_mark_step(s.from, s.mark.get());
    }
    case StepKind::RemoveNodeMark: {
      const Node* node = doc->node_at(s.from);
      if (!node || !is_in_set(s.mark.get(), node->marks)) return *this;
      return add_node_mark_step(s.from, s.mark.get());
    }
    case StepKind::SetNodeMarks: {
      const Node* node = doc->node_at(s.from);
      return set_node_marks_step(s.from, node && !node->is_text() ? node->marks : nullptr);
    }
    case StepKind::Attr: {
      const Node* node = doc->node_at(s.from);
      return attr_step(s.from, s.attr.str(), node ? node->attr(s.attr.str()) : kNullValue);
    }
    case StepKind::DocAttr: return doc_attr_step(s.attr.str(), doc->attr(s.attr.str()));
  }
  return Step();
}

Step Step::map(const MapView& mapping) const {
  const StepData& s = *d;
  switch (s.kind) {
    case StepKind::Replace: {
      MapResult from = mapping.map_result(s.from, 1), to = mapping.map_result(s.to, -1);
      if (from.deleted_across() && to.deleted_across()) return Step();
      return replace_step(from.pos, max(from.pos, to.pos), s.slice, s.structure);
    }
    case StepKind::ReplaceAround: {
      MapResult from = mapping.map_result(s.from, 1), to = mapping.map_result(s.to, -1);
      if (from.deleted_across() && to.deleted_across()) return Step();
      i32 gap_from = s.gap_from == s.from ? from.pos : mapping.map(s.gap_from, -1);
      i32 gap_to = s.gap_to == s.to ? to.pos : mapping.map(s.gap_to, 1);
      if (gap_from < from.pos || gap_to > to.pos) return Step();
      return replace_around_step(from.pos, to.pos, gap_from, gap_to, s.slice, s.insert, s.structure);
    }
    case StepKind::AddMark:
    case StepKind::RemoveMark: {
      MapResult from = mapping.map_result(s.from, 1), to = mapping.map_result(s.to, -1);
      if ((from.deleted() && to.deleted()) || from.pos >= to.pos) return Step();
      return mark_step(s.kind, from.pos, to.pos, s.mark.get());
    }
    case StepKind::AddNodeMark:
    case StepKind::RemoveNodeMark:
    case StepKind::SetNodeMarks:
    case StepKind::Attr: {
      MapResult at = mapping.map_result(s.from, 1);
      if (at.deleted()) return Step();
      if (s.kind == StepKind::Attr) return attr_step(at.pos, s.attr.str(), s.value);
      if (s.kind == StepKind::SetNodeMarks) return set_node_marks_step(at.pos, s.marks.get());
      return mark_step(s.kind, at.pos, at.pos, s.mark.get());
    }
    case StepKind::DocAttr: return *this;
  }
  return Step();
}

Step Step::merge(const Step& other) const {
  const StepData& a = *d;
  const StepData& b = *other.d;
  if (a.kind == StepKind::Replace && b.kind == StepKind::Replace) {
    if (a.structure || b.structure) return Step();
    bool both_empty = a.slice.size() == 0 && b.slice.size() == 0;
    if (a.from + a.slice.size() == b.from && !a.slice.open_end && !b.slice.open_start) {
      DocSlice joined =
          both_empty ? DocSlice() : DocSlice{a.slice.content.append(b.slice.content), a.slice.open_start, b.slice.open_end};
      return replace_step(a.from, a.to + (b.to - b.from), joined);
    }
    if (b.to == a.from && !a.slice.open_start && !b.slice.open_end) {
      DocSlice joined =
          both_empty ? DocSlice() : DocSlice{b.slice.content.append(a.slice.content), b.slice.open_start, a.slice.open_end};
      return replace_step(b.from, a.to, joined);
    }
    return Step();
  }
  bool mark_kind = a.kind == StepKind::AddMark || a.kind == StepKind::RemoveMark;
  if (mark_kind && b.kind == a.kind && a.mark.get() == b.mark.get() && a.from <= b.to && a.to >= b.from)
    return mark_step(a.kind, min(a.from, b.from), max(a.to, b.to), a.mark.get());
  return Step();
}

void Step::append_string(String& out) const {
  const StepData& s = *d;
  static const char* names[] = {"replace",          "replace_around", "add_mark", "remove_mark", "add_node_mark",
                                "remove_node_mark", "set_node_marks", "attr",     "doc_attr"};
  out.append(cstr(names[(u32)s.kind]));
  switch (s.kind) {
    case StepKind::Replace:
      out.appendf("(%d,%d,", s.from, s.to);
      s.slice.append_string(out);
      out.append(s.structure ? Str(",structure)") : Str(")"));
      break;
    case StepKind::ReplaceAround:
      out.appendf("(%d,%d,%d,%d,", s.from, s.to, s.gap_from, s.gap_to);
      s.slice.append_string(out);
      out.appendf(",%d%s)", s.insert, s.structure ? ",structure" : "");
      break;
    case StepKind::AddMark:
    case StepKind::RemoveMark:
      out.appendf("(%d,%d,", s.from, s.to);
      out.append(s.mark->type->name);
      out.append(')');
      break;
    case StepKind::AddNodeMark:
    case StepKind::RemoveNodeMark:
      out.appendf("(%d,", s.from);
      out.append(s.mark->type->name);
      out.append(')');
      break;
    case StepKind::SetNodeMarks:
      out.appendf("(%d", s.from);
      for (u32 i = 0; i < set_count(s.marks.get()); i++) {
        out.append(',');
        out.append((*s.marks)[i]->type->name);
      }
      out.append(')');
      break;
    case StepKind::Attr:
      out.appendf("(%d,", s.from);
      out.append(s.attr.str());
      out.append('=');
      append_value(out, s.value);
      out.append(')');
      break;
    case StepKind::DocAttr:
      out.append('(');
      out.append(s.attr.str());
      out.append('=');
      append_value(out, s.value);
      out.append(')');
      break;
  }
}

}  // namespace iw::model
