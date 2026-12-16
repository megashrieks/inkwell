// Selections (port of inkwell-ts selection.ts).
#include "model/caret.h"
#include "model/state.h"
#include "format/json.h"

namespace iw::model {

void retain(const SelectionData* s) { s->rc++; }

void release(const SelectionData* s) {
  if (--s->rc) return;
  s->~SelectionData();
  mem_free((void*)s, sizeof(SelectionData));
}

static SelectionData* sel_alloc(SelKind kind, const Node* doc) {
  SelectionData* s = IW_NEW(mem_alloc(sizeof(SelectionData))) SelectionData();
  s->rc = 1;
  s->kind = kind;
  s->doc = NodeRef(doc);
  return s;
}

static Selection sel_adopt(SelectionData* s) { return Selection{Ref<const SelectionData>::adopt(s)}; }

void retain(const CustomSelectionData* c) { c->rc++; }

void release(const CustomSelectionData* c) {
  if (--c->rc) return;
  c->~CustomSelectionData();
  mem_free((void*)c, sizeof(CustomSelectionData));
}

// Registered custom selection types (selection_from_json looks them up by name).
static const SelectionType* g_selection_types[16];
static u32 g_selection_type_count;

void register_selection_type(const SelectionType* type) {
  for (u32 i = 0; i < g_selection_type_count; i++)
    if (g_selection_types[i] == type) return;
  IW_CHECK(g_selection_type_count < IW_COUNT(g_selection_types));
  g_selection_types[g_selection_type_count++] = type;
}

static const SelectionType* find_selection_type(Str name) {
  for (u32 i = 0; i < g_selection_type_count; i++)
    if (g_selection_types[i]->name == name) return g_selection_types[i];
  return nullptr;
}

// ------------------------------------------------------------------------------------------
// Positions

i32 atom_depth(const ResolvedPos& pos) {
  for (i32 d = 1; d <= pos.depth; d++)
    if (pos.node(d)->type->atomic) return d;
  return -1;
}

bool is_caret_pos(const ResolvedPos& pos) { return pos.parent()->inline_content() && atom_depth(pos) < 0; }

ResolvedPos exit_atom(const ResolvedPos& pos, i32 dir) {
  i32 d = atom_depth(pos);
  if (d < 0) return pos;
  return resolve(pos.doc(), dir > 0 ? pos.after(d) : pos.before(d));
}

bool node_selectable(const Node* node) { return !node->is_text() && node->type->selectable; }

// ------------------------------------------------------------------------------------------
// Constructors

Selection text_selection(const ResolvedPos& anchor, const ResolvedPos& head) {
  SelectionData* s = sel_alloc(SelKind::Text, anchor.doc());
  s->anchor = anchor;
  s->head = head;
  return sel_adopt(s);
}

Selection text_selection(const ResolvedPos& cursor) { return text_selection(cursor, cursor); }

Selection text_selection(const Node* doc, i32 anchor, i32 head) {
  ResolvedPos a = resolve(doc, anchor);
  return text_selection(a, head == anchor ? a : resolve(doc, head));
}

Selection node_selection(const ResolvedPos& pos) {
  const Node* node = pos.child_after();
  IW_CHECK(node && !pos.text_offset());
  SelectionData* s = sel_alloc(SelKind::Node, pos.doc());
  s->anchor = pos;
  s->head = resolve(pos.doc(), pos.pos + node->node_size());
  return sel_adopt(s);
}

Selection node_selection(const Node* doc, i32 pos) { return node_selection(resolve(doc, pos)); }

Selection all_selection(const Node* doc) {
  SelectionData* s = sel_alloc(SelKind::All, doc);
  s->anchor = resolve(doc, 0);
  s->head = resolve(doc, doc->content_size());
  return sel_adopt(s);
}

Selection gap_selection(const ResolvedPos& pos) {
  SelectionData* s = sel_alloc(SelKind::Gap, pos.doc());
  s->anchor = pos;
  s->head = pos;
  return sel_adopt(s);
}

Selection custom_selection(const SelectionType* type, const ResolvedPos& anchor, const ResolvedPos& head, Slice<const SelRange> ranges) {
  IW_CHECK(ranges.len > 0);
  CustomSelectionData* c = IW_NEW(mem_alloc(sizeof(CustomSelectionData))) CustomSelectionData();
  c->rc = 1;
  c->type = type;
  c->ranges.reserve((u32)ranges.len);
  for (const SelRange& r : ranges) c->ranges.push(r);
  c->from = resolve(anchor.doc(), ranges[0].from);
  c->to = ranges[0].to == ranges[0].from ? c->from : resolve(anchor.doc(), ranges[0].to);
  SelectionData* s = sel_alloc(SelKind::Custom, anchor.doc());
  s->anchor = anchor;
  s->head = head;
  s->custom = Ref<const CustomSelectionData>::adopt(c);
  return sel_adopt(s);
}

// ------------------------------------------------------------------------------------------
// Accessors

const ResolvedPos& Selection::from_pos() const {
  if (d->kind == SelKind::Multi) return d->parts[d->primary].from_pos();
  if (d->kind == SelKind::Custom) return d->custom->from;
  return d->head.pos < d->anchor.pos ? d->head : d->anchor;
}

const ResolvedPos& Selection::to_pos() const {
  if (d->kind == SelKind::Multi) return d->parts[d->primary].to_pos();
  if (d->kind == SelKind::Custom) return d->custom->to;
  return d->head.pos > d->anchor.pos ? d->head : d->anchor;
}

bool Selection::empty() const {
  if (d->kind == SelKind::Multi) {
    for (const Selection& p : d->parts)
      if (!p.empty()) return false;
    return true;
  }
  if (d->kind == SelKind::Custom) {
    for (const SelRange& r : d->custom->ranges)
      if (r.from != r.to) return false;
    return true;
  }
  return d->anchor.pos == d->head.pos;
}

const Node* Selection::node() const { return d->kind == SelKind::Node ? d->anchor.child_after() : nullptr; }

SelRange Selection::range(u32 i) const {
  if (d->kind == SelKind::Multi) return d->parts[i].range(0);
  if (d->kind == SelKind::Custom) return d->custom->ranges[i];
  return SelRange{from(), to()};
}

const Selection& Selection::part(u32 i) const { return d->kind == SelKind::Multi ? d->parts[i] : *this; }

bool Selection::eq(const Selection& o) const {
  if (d.get() == o.d.get()) return true;
  if (d->kind != o.d->kind) return false;
  switch (d->kind) {
    case SelKind::Text: return anchor() == o.anchor() && head() == o.head();
    case SelKind::Node: return anchor() == o.anchor();
    case SelKind::All: return true;
    case SelKind::Gap: return head() == o.head();
    case SelKind::Custom: return d->custom->type == o.d->custom->type && anchor() == o.anchor() && head() == o.head();
    case SelKind::Multi: {
      if (d->primary != o.d->primary || d->parts.len != o.d->parts.len) return false;
      for (u32 i = 0; i < d->parts.len; i++)
        if (!d->parts[i].eq(o.d->parts[i])) return false;
      return true;
    }
  }
  return false;
}

void Selection::append_string(String& out) const {
  switch (d->kind) {
    case SelKind::Text: out.appendf("text(%d,%d)", anchor(), head()); break;
    case SelKind::Node: out.appendf("node(%d)", anchor()); break;
    case SelKind::All: out.append("all"); break;
    case SelKind::Gap: out.appendf("gap(%d)", head()); break;
    case SelKind::Custom: out.appendf("%.*s(%d,%d)", (int)d->custom->type->name.len(), d->custom->type->name.ptr, anchor(), head()); break;
    case SelKind::Multi:
      out.appendf("multi(%u:", d->primary);
      for (u32 i = 0; i < d->parts.len; i++) {
        if (i) out.append(' ');
        d->parts[i].append_string(out);
      }
      out.append(')');
      break;
  }
}

// ------------------------------------------------------------------------------------------
// Finding selections

static Selection find_selection_in(const Node* doc, const Node* node, i32 pos, i32 index, i32 dir, bool text_only) {
  if (node->inline_content()) return text_selection(doc, pos);
  for (i32 i = index - (dir > 0 ? 0 : 1); dir > 0 ? i < node->child_count() : i >= 0; i += dir) {
    const Node* child = node->child(i);
    if (!child->type->atomic) {
      Selection inner = find_selection_in(doc, child, pos + dir, dir < 0 ? child->child_count() : 0, dir, text_only);
      if (inner) return inner;
    } else if (!text_only && node_selectable(child)) {
      return node_selection(doc, pos - (dir < 0 ? child->node_size() : 0));
    }
    pos += child->node_size() * dir;
  }
  return Selection();
}

Selection find_selection_from(const ResolvedPos& start, i32 dir, bool text_only) {
  ResolvedPos pos = exit_atom(start, dir);
  const Node* doc = pos.doc();
  Selection inner = pos.parent()->inline_content() ? text_selection(pos)
                                                    : find_selection_in(doc, pos.parent(), pos.pos, pos.index(), dir, text_only);
  if (inner) return inner;
  for (i32 depth = pos.depth - 1; depth >= 0; depth--) {
    Selection found = dir < 0 ? find_selection_in(doc, pos.node(depth), pos.before(depth + 1), pos.index(depth), dir, text_only)
                              : find_selection_in(doc, pos.node(depth), pos.after(depth + 1), pos.index(depth) + 1, dir, text_only);
    if (found) return found;
  }
  return Selection();
}

Selection selection_near(const ResolvedPos& pos, i32 bias) {
  Selection s = find_selection_from(pos, bias);
  if (!s) s = find_selection_from(pos, -bias);
  if (!s) s = all_selection(pos.doc());
  return s;
}

Selection selection_at_start(const Node* doc) {
  Selection s = find_selection_in(doc, doc, 0, 0, 1, false);
  return s ? s : all_selection(doc);
}

Selection selection_at_end(const Node* doc) {
  Selection s = find_selection_in(doc, doc, doc->content_size(), doc->child_count(), -1, false);
  return s ? s : all_selection(doc);
}

Selection text_between(const ResolvedPos& anchor_in, const ResolvedPos& head_in, i32 bias) {
  i32 dpos = anchor_in.pos - head_in.pos;
  if (!bias || dpos) bias = dpos >= 0 ? 1 : -1;
  ResolvedPos head, anchor;
  // A selection never ends inside an atom: an end that falls inside one grows to cover it.
  if (dpos) {
    head = exit_atom(head_in, -bias);
    anchor = exit_atom(anchor_in, bias);
  } else {
    head = exit_atom(head_in, bias);
    anchor = head;
  }
  if (!is_caret_pos(head)) {
    Selection found = find_selection_from(head, bias, true);
    if (!found) found = find_selection_from(head, -bias, true);
    if (!found) return selection_near(head, bias);
    head = found.head_pos();
  }
  if (!is_caret_pos(anchor)) {
    if (dpos == 0) {
      anchor = head;
    } else {
      Selection found = find_selection_from(anchor, -bias, true);
      if (!found) found = find_selection_from(anchor, bias, true);
      anchor = found ? found.anchor_pos() : head;
      if ((anchor.pos < head.pos) != (dpos < 0)) anchor = head;
    }
  }
  return text_selection(anchor, head);
}

// ------------------------------------------------------------------------------------------
// Gap cursors

static bool closed_before(const ResolvedPos& pos) {
  for (i32 d = pos.depth; d >= 0; d--) {
    i32 index = pos.index(d);
    const Node* parent = pos.node(d);
    if (index == 0) {
      if (parent->type->isolating) return true;
      continue;
    }
    for (const Node* before = parent->child(index - 1); before; before = before->last_child()) {
      if ((before->child_count() == 0 && !before->inline_content()) || before->type->atomic || before->type->isolating) return true;
      if (before->inline_content()) return false;
    }
  }
  return true;
}

static bool closed_after(const ResolvedPos& pos) {
  for (i32 d = pos.depth; d >= 0; d--) {
    i32 index = pos.index_after(d);
    const Node* parent = pos.node(d);
    if (index == parent->child_count()) {
      if (parent->type->isolating) return true;
      continue;
    }
    for (const Node* after = parent->child(index); after; after = after->first_child()) {
      if ((after->child_count() == 0 && !after->inline_content()) || after->type->atomic || after->type->isolating) return true;
      if (after->inline_content()) return false;
    }
  }
  return true;
}

bool gap_valid(const ResolvedPos& pos) {
  const Node* parent = pos.parent();
  if (parent->inline_content() || atom_depth(pos) >= 0 || !closed_before(pos) || !closed_after(pos)) return false;
  if (parent->type->allow_gap_cursor >= 0) return parent->type->allow_gap_cursor != 0;
  const NodeType* deflt = parent->content_match_at(pos.index())->default_type();
  return deflt && deflt->is_textblock;
}

bool find_gap(const ResolvedPos& start, i32 dir, bool must_move, ResolvedPos* out) {
  ResolvedPos pos = start;
  for (;;) {
    if (!must_move && gap_valid(pos)) {
      *out = pos;
      return true;
    }
    i32 p = pos.pos;
    const Node* next = nullptr;
    for (i32 d = pos.depth;; d--) {
      const Node* parent = pos.node(d);
      if (dir > 0 ? pos.index_after(d) < parent->child_count() : pos.index(d) > 0) {
        next = parent->child(dir > 0 ? pos.index_after(d) : pos.index(d) - 1);
        break;
      } else if (d == 0) {
        return false;
      }
      p += dir;
      ResolvedPos cur = resolve(pos.doc(), p);
      if (gap_valid(cur)) {
        *out = cur;
        return true;
      }
    }
    bool restart = false;
    for (;;) {
      const Node* inside = dir > 0 ? next->first_child() : next->last_child();
      if (!inside || next->type->atomic) {
        if (next->type->atomic && !next->is_text() && !node_selectable(next)) {
          pos = resolve(pos.doc(), p + next->node_size() * dir);
          must_move = false;
          restart = true;
        }
        break;
      }
      next = inside;
      p += dir;
      ResolvedPos cur = resolve(pos.doc(), p);
      if (gap_valid(cur)) {
        *out = cur;
        return true;
      }
    }
    if (!restart) return false;
  }
}

// ------------------------------------------------------------------------------------------
// Multi selections

static Selection merge_two(const Selection& a, const Selection& b, bool prefer_b) {
  if (a.eq(b)) return prefer_b ? b : a;
  if (!prefer_b && a.from() <= b.from() && a.to() >= b.to()) return a;
  if (prefer_b && b.from() <= a.from() && b.to() >= a.to()) return b;
  const Node* doc = a.doc();
  i32 from = min(a.from(), b.from()), to = max(a.to(), b.to());
  const Selection& lead = prefer_b ? b : a;
  bool backward = lead.head() < lead.anchor();
  return text_between(resolve(doc, backward ? to : from), resolve(doc, backward ? from : to));
}

Selection multi_selection(Slice<const Selection> selections, i32 primary) {
  if (primary < 0) primary = (i32)selections.len - 1;
  Array<Selection> flat;
  const SelectionData* main = nullptr;
  for (u32 i = 0; i < selections.len; i++) {
    const Selection& sel = selections[i];
    if (sel.is_multi()) {
      for (u32 j = 0; j < sel.d->parts.len; j++) {
        flat.push(sel.d->parts[j]);
        if ((i32)i == primary && j == sel.d->primary) main = sel.d->parts[j].d.get();
      }
    } else {
      flat.push(sel);
      if ((i32)i == primary) main = sel.d.get();
    }
  }
  IW_CHECK(flat.len > 0);
  if (!main) main = flat.last().d.get();
  if (flat.len == 1) return flat[0];
  // Stable sort by (from, to).
  for (u32 i = 1; i < flat.len; i++) {
    Selection v = flat[i];
    u32 j = i;
    while (j > 0 && (flat[j - 1].from() > v.from() || (flat[j - 1].from() == v.from() && flat[j - 1].to() > v.to()))) {
      flat[j] = flat[j - 1];
      j--;
    }
    flat[j] = v;
  }
  Array<Selection> merged;
  u32 primary_index = 0;
  bool last_has_main = false;
  for (const Selection& sel : flat) {
    bool is_main = sel.d.get() == main;
    if (!merged.empty()) {
      Selection& last = merged.last();
      if (sel.from() < last.to() || (sel.from() == last.to() && (sel.empty() || last.empty()))) {
        last = merge_two(last, sel, is_main);
        last_has_main = last_has_main || is_main;
        if (last_has_main) primary_index = merged.len - 1;
        continue;
      }
    }
    merged.push(sel);
    last_has_main = is_main;
    if (last_has_main) primary_index = merged.len - 1;
  }
  if (merged.len == 1) return merged[0];
  SelectionData* s = sel_alloc(SelKind::Multi, merged[0].doc());
  s->primary = primary_index;
  s->anchor = merged[primary_index].anchor_pos();
  s->head = merged[primary_index].head_pos();
  s->parts = move(merged);
  return sel_adopt(s);
}

// ------------------------------------------------------------------------------------------
// Mapping, content, bookmarks

Selection Selection::map(const Node* doc, const MapView& mapping) const {
  switch (d->kind) {
    case SelKind::Text: {
      // Text inserted before a combining mark joins it into one cluster: the ends go after it.
      ResolvedPos h = resolve(doc, mapping.map(head()));
      if (!is_caret_pos(h)) return selection_near(h);
      if (h.text_offset()) h = snap_caret(h, 1);
      i32 a = mapping.map(anchor());
      if (a == h.pos) return text_selection(h);
      ResolvedPos ar = resolve(doc, a);
      if (!is_caret_pos(ar)) return text_selection(h);
      if (ar.text_offset()) ar = snap_caret(ar, 1);
      return ar.pos == h.pos ? text_selection(h) : text_selection(ar, h);
    }
    case SelKind::Node: {
      MapResult r = mapping.map_result(anchor());
      ResolvedPos p = resolve(doc, r.pos);
      if (r.deleted() || !p.child_after() || p.text_offset() || atom_depth(p) >= 0) return selection_near(p);
      return node_selection(p);
    }
    case SelKind::All: return all_selection(doc);
    case SelKind::Gap: {
      ResolvedPos p = resolve(doc, mapping.map(head()));
      return gap_valid(p) ? gap_selection(p) : selection_near(p);
    }
    case SelKind::Multi: {
      Array<Selection> mapped;
      for (const Selection& part : d->parts) mapped.push(part.map(doc, mapping));
      return multi_selection(mapped.slice(), (i32)d->primary);
    }
    case SelKind::Custom: return d->custom->type->map(*this, doc, mapping);
  }
  return *this;
}

DocSlice Selection::content() const {
  switch (d->kind) {
    case SelKind::Node: return DocSlice{Fragment::from_node(node()), 0, 0};
    case SelKind::Gap: return DocSlice();
    case SelKind::Multi: return main().content();
    case SelKind::Custom: return d->custom->type->content(*this);
    default: return node_slice(doc(), from(), to(), true);
  }
}

Bookmark Bookmark::clone() const {
  Bookmark b;
  b.kind = kind;
  b.type = type;
  b.anchor = anchor;
  b.head = head;
  b.primary = primary;
  for (const Bookmark& p : parts) b.parts.push(p.clone());
  return b;
}

Bookmark Selection::bookmark() const {
  Bookmark b;
  switch (d->kind) {
    case SelKind::Text:
      b.kind = SelKind::Text;
      b.anchor = anchor();
      b.head = head();
      break;
    case SelKind::Node:
      b.kind = SelKind::Node;
      b.anchor = b.head = anchor();
      break;
    case SelKind::All: b.kind = SelKind::All; break;
    case SelKind::Gap:
      b.kind = SelKind::Gap;
      b.anchor = b.head = head();
      break;
    case SelKind::Multi:
      b.kind = SelKind::Multi;
      b.primary = d->primary;
      for (const Selection& p : d->parts) b.parts.push(p.bookmark());
      break;
    case SelKind::Custom:
      b.kind = SelKind::Custom;
      b.type = d->custom->type;
      b.anchor = anchor();
      b.head = head();
      break;
  }
  return b;
}

Bookmark Bookmark::map(const MapView& mapping) const {
  Bookmark b;
  b.kind = kind;
  b.type = type;
  b.primary = primary;
  switch (kind) {
    case SelKind::Text:
    case SelKind::Custom:
      b.anchor = mapping.map(anchor);
      b.head = mapping.map(head);
      break;
    case SelKind::Node: {
      MapResult r = mapping.map_result(anchor);
      if (r.deleted()) b.kind = SelKind::Text;
      b.anchor = b.head = r.pos;
      break;
    }
    case SelKind::All: break;
    case SelKind::Gap: b.anchor = b.head = mapping.map(head); break;
    case SelKind::Multi:
      for (const Bookmark& p : parts) b.parts.push(p.map(mapping));
      break;
  }
  return b;
}

Selection Bookmark::resolve(const Node* doc) const {
  i32 size = doc->content_size();
  i32 a = clamp(anchor, 0, size), h = clamp(head, 0, size);
  switch (kind) {
    case SelKind::Text: return text_between(model::resolve(doc, a), model::resolve(doc, h));
    case SelKind::Node: {
      ResolvedPos p = model::resolve(doc, a);
      const Node* node = p.text_offset() ? nullptr : p.child_after();
      if (node && node_selectable(node)) return node_selection(p);
      return selection_near(p);
    }
    case SelKind::All: return all_selection(doc);
    case SelKind::Gap: {
      ResolvedPos p = model::resolve(doc, h);
      return gap_valid(p) ? gap_selection(p) : selection_near(p);
    }
    case SelKind::Multi: {
      Array<Selection> resolved;
      for (const Bookmark& p : parts) resolved.push(p.resolve(doc));
      if (resolved.empty()) return selection_at_start(doc);
      return multi_selection(resolved.slice(), (i32)primary);
    }
    case SelKind::Custom: {
      Selection s = type->from_positions(doc, a, h);
      return s ? s : selection_near(model::resolve(doc, h), 1);
    }
  }
  return selection_at_start(doc);
}

// ------------------------------------------------------------------------------------------
// Replacing

static void selection_to_insertion_end(Transaction& tr, u32 start_len, i32 bias) {
  if (tr.steps.len == 0 || tr.steps.len - 1 < start_len) return;
  u32 last = tr.steps.len - 1;
  StepKind k = tr.steps[last].kind();
  if (k != StepKind::Replace && k != StepKind::ReplaceAround) return;
  i32 end = -1;
  tr.mapping.maps[last].for_each([&](i32, i32, i32, i32 new_to) {
    if (end < 0) end = new_to;
  });
  if (end >= 0) {
    // Inserted text can join the characters after it into one cluster: the caret goes after it.
    ResolvedPos at = resolve(tr.doc.get(), end);
    if (at.text_offset() && at.parent()->inline_content()) at = snap_caret(at, 1);
    tr.set_selection(selection_near(at, bias));
  }
}

static bool slice_empty(const DocSlice& s) { return s.content.empty() && s.open_start == 0 && s.open_end == 0; }

void Selection::replace(Transaction& tr, const DocSlice& content) const {
  if (d->kind == SelKind::Multi) {
    each_part(*this, tr, [&](const Selection& part, u32) { part.replace(tr, content); });
    return;
  }
  if (d->kind == SelKind::Custom) {
    d->custom->type->replace(*this, tr, content);
    return;
  }
  if (d->kind == SelKind::All && slice_empty(content)) {
    tr.delete_(0, tr.doc->content_size());
    Selection alt = selection_at_start(tr.doc.get());
    if (!alt.eq(tr.selection())) tr.set_selection(alt);
    return;
  }
  const Node* last_node = content.content.last_child();
  const Node* last_parent = nullptr;
  for (i32 i = 0; i < content.open_end && last_node; i++) {
    last_parent = last_node;
    last_node = last_node->last_child();
  }
  u32 map_from = tr.steps.len;
  MarkSetRef across;
  bool has_across = d->kind == SelKind::Text && slice_empty(content) && from_pos().marks_across(to_pos(), &across);
  MapView m = tr.mapping.view(map_from);
  tr.replace_range(m.map(from()), m.map(to()), content);
  selection_to_insertion_end(tr, map_from, (last_node ? last_node->is_inline() : last_parent && last_parent->is_textblock()) ? -1 : 1);
  if (has_across) tr.ensure_marks(across.get());
}

void Selection::replace_with(Transaction& tr, const Node* node) const {
  if (d->kind == SelKind::Multi) {
    each_part(*this, tr, [&](const Selection& part, u32) { part.replace_with(tr, node); });
    return;
  }
  if (d->kind == SelKind::Custom) {
    d->custom->type->replace_with(*this, tr, node);
    return;
  }
  u32 map_from = tr.steps.len;
  MapView m = tr.mapping.view(map_from);
  tr.replace_range_with(m.map(from()), m.map(to()), node);
  selection_to_insertion_end(tr, map_from, node->is_inline() ? -1 : 1);
}

// ------------------------------------------------------------------------------------------
// JSON

void selection_to_json(json::Writer& w, const Selection& sel) {
  w.begin_object();
  w.key("type");
  switch (sel.kind()) {
    case SelKind::Text:
      w.string("text");
      w.key("anchor");
      w.number(sel.anchor());
      w.key("head");
      w.number(sel.head());
      break;
    case SelKind::Node:
      w.string("node");
      w.key("anchor");
      w.number(sel.anchor());
      break;
    case SelKind::All: w.string("all"); break;
    case SelKind::Gap:
      w.string("gap");
      w.key("pos");
      w.number(sel.head());
      break;
    case SelKind::Multi:
      w.string("multi");
      w.key("primary");
      w.number(sel.primary());
      w.key("parts");
      w.begin_array();
      for (u32 i = 0; i < sel.part_count(); i++) selection_to_json(w, sel.part(i));
      w.end_array();
      break;
    case SelKind::Custom:
      w.string(sel.custom_type()->name);
      w.key("anchor");
      w.number(sel.anchor());
      w.key("head");
      w.number(sel.head());
      break;
  }
  w.end_object();
}

static bool json_pos(const json::Value& v, const Node* doc, i32* out) {
  if (!v.is_number()) return false;
  f64 n = v.num;
  if (!(n >= 0 && n <= doc->content_size()) || n != (f64)(i32)n) return false;
  *out = (i32)n;
  return true;
}

// Untrusted input: carets move out of atoms and onto grapheme boundaries, node and gap selections
// must be valid where they are.
static Selection single_from_json(const Node* doc, const json::Value& v, const char** e) {
  Str type = v.find("type").string();
  i32 a = 0, h = 0;
  if (type == Str("text")) {
    if (!json_pos(v.find("anchor"), doc, &a) || !json_pos(v.find("head"), doc, &h)) {
      *e = "invalid text selection";
      return Selection();
    }
    ResolvedPos ra = snap_caret(resolve(doc, a), a <= h ? -1 : 1), rh = snap_caret(resolve(doc, h), a <= h ? 1 : -1);
    return text_between(ra, rh);
  }
  if (type == Str("node")) {
    if (json_pos(v.find("anchor"), doc, &a)) {
      ResolvedPos p = resolve(doc, a);
      const Node* node = p.text_offset() ? nullptr : p.child_after();
      if (node && node_selectable(node) && atom_depth(p) < 0) return node_selection(p);
    }
    *e = "invalid node selection";
    return Selection();
  }
  if (type == Str("all")) return all_selection(doc);
  if (type == Str("gap")) {
    if (json_pos(v.find("pos"), doc, &a)) {
      ResolvedPos p = resolve(doc, a);
      if (gap_valid(p)) return gap_selection(p);
    }
    *e = "invalid gap selection";
    return Selection();
  }
  if (const SelectionType* custom = find_selection_type(type)) {
    Selection s;
    if (json_pos(v.find("anchor"), doc, &a) && json_pos(v.find("head"), doc, &h)) s = custom->from_positions(doc, a, h);
    if (!s) *e = "invalid custom selection";
    return s;
  }
  *e = "unknown selection type";
  return Selection();
}

Selection selection_from_json(const Node* doc, const json::Value& v, const char** err) {
  const char* e = nullptr;
  Selection result;
  if (v.find("type").string() == Str("multi")) {
    const json::Value& parts = v.find("parts");
    if (!parts.is_array() || !parts.len) {
      e = "invalid multi selection";
    } else {
      Array<Selection> list;
      for (const json::Value& p : parts.array()) {
        Selection s = single_from_json(doc, p, &e);
        if (!s) break;
        list.push(s);
      }
      f64 primary = v.find("primary").number_or(0);
      if (!e) result = multi_selection(list.slice(), primary >= 0 && primary < list.len ? (i32)primary : 0);
    }
  } else {
    result = single_from_json(doc, v, &e);
  }
  if (err) *err = e;
  return e ? Selection() : result;
}

}  // namespace iw::model
