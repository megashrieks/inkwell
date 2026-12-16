#include "model/serialize.h"

#include "format/json.h"

namespace iw::model {

// ------------------------------------------------------------------------------------------
// Values

void value_to_json(json::Writer& w, const Value& v) {
  switch (v.kind) {
    case ValueKind::Null: w.null(); break;
    case ValueKind::Bool: w.boolean(v.b); break;
    case ValueKind::Number: w.number(v.num); break;
    case ValueKind::String: w.string(v.str()); break;
    case ValueKind::Array:
      w.begin_array();
      for (const Value& item : v.items()) value_to_json(w, item);
      w.end_array();
      break;
    case ValueKind::Object:
      w.begin_object();
      for (const ValueMember& m : v.members()) {
        w.key(m.key.str());
        value_to_json(w, m.value);
      }
      w.end_object();
      break;
  }
}

Value value_from_json(const json::Value& v) {
  switch (v.type) {
    case json::Type::Null: return Value();
    case json::Type::Bool: return Value(v.boolean);
    case json::Type::Number: return Value(v.num);
    case json::Type::String: return Value::string(v.string());
    case json::Type::Array: {
      Array<Value> items;
      items.reserve(v.len);
      for (const json::Value& item : v.array()) items.push(value_from_json(item));
      return Value::array(items.slice());
    }
    case json::Type::Object: {
      Array<ValueMember> members;
      members.reserve(v.len);
      for (const json::Member& m : v.object()) members.push({Value::string(m.key), value_from_json(m.value)});
      value_members_unique(members);
      return Value::object(members.slice());
    }
  }
  return Value();
}

// ------------------------------------------------------------------------------------------
// Writing

static void attrs_to_json(json::Writer& w, Slice<const AttrDef> defs, const Attrs* attrs) {
  if (!attrs || !defs.len) return;
  w.key("attrs");
  w.begin_object();
  for (u32 i = 0; i < defs.len; i++) {
    w.key(defs[i].name);
    value_to_json(w, (*attrs)[i]);
  }
  w.end_object();
}

void mark_to_json(json::Writer& w, const Mark* mark) {
  w.begin_object();
  w.key("type");
  w.string(mark->type->name);
  attrs_to_json(w, mark->type->attrs, mark->attrs);
  w.end_object();
}

void node_to_json(json::Writer& w, const Node* node) {
  w.begin_object();
  w.key("type");
  w.string(node->type->name);
  attrs_to_json(w, node->type->attrs, node->attrs());
  if (node->is_text()) {
    w.key("text");
    w.string(node->text());
  } else if (node->content_size()) {
    w.key("content");
    fragment_to_json(w, node->content());
  }
  if (u32 n = set_count(node->marks)) {
    w.key("marks");
    w.begin_array();
    for (u32 i = 0; i < n; i++) mark_to_json(w, (*node->marks)[i]);
    w.end_array();
  }
  w.end_object();
}

void fragment_to_json(json::Writer& w, const Fragment& content) {
  w.begin_array();
  content.for_each([&](const Node* child, i32, i32) { node_to_json(w, child); });
  w.end_array();
}

void slice_to_json(json::Writer& w, const DocSlice& slice) {
  if (!slice.content.size()) {
    w.null();
    return;
  }
  w.begin_object();
  w.key("content");
  fragment_to_json(w, slice.content);
  if (slice.open_start > 0) {
    w.key("open_start");
    w.number(slice.open_start);
  }
  if (slice.open_end > 0) {
    w.key("open_end");
    w.number(slice.open_end);
  }
  w.end_object();
}

static void key_number(json::Writer& w, Str key, i32 n) {
  w.key(key);
  w.number(n);
}

void step_to_json(json::Writer& w, const Step& step) {
  const StepData& s = *step.d;
  w.begin_object();
  w.key("step");
  switch (s.kind) {
    case StepKind::Replace:
    case StepKind::ReplaceAround:
      w.string(s.kind == StepKind::Replace ? Str("replace") : Str("replace_around"));
      key_number(w, "from", s.from);
      key_number(w, "to", s.to);
      if (s.kind == StepKind::ReplaceAround) {
        key_number(w, "gap_from", s.gap_from);
        key_number(w, "gap_to", s.gap_to);
        key_number(w, "insert", s.insert);
      }
      if (s.slice.content.size()) {
        w.key("slice");
        slice_to_json(w, s.slice);
      }
      if (s.structure) {
        w.key("structure");
        w.boolean(true);
      }
      break;
    case StepKind::AddMark:
    case StepKind::RemoveMark:
      w.string(s.kind == StepKind::AddMark ? Str("add_mark") : Str("remove_mark"));
      w.key("mark");
      mark_to_json(w, s.mark.get());
      key_number(w, "from", s.from);
      key_number(w, "to", s.to);
      break;
    case StepKind::AddNodeMark:
    case StepKind::RemoveNodeMark:
      w.string(s.kind == StepKind::AddNodeMark ? Str("add_node_mark") : Str("remove_node_mark"));
      key_number(w, "pos", s.from);
      w.key("mark");
      mark_to_json(w, s.mark.get());
      break;
    case StepKind::SetNodeMarks:
      w.string("set_node_marks");
      key_number(w, "pos", s.from);
      w.key("marks");
      w.begin_array();
      for (u32 i = 0; i < set_count(s.marks.get()); i++) mark_to_json(w, (*s.marks)[i]);
      w.end_array();
      break;
    case StepKind::Attr:
      w.string("attr");
      key_number(w, "pos", s.from);
      w.key("attr");
      w.string(s.attr.str());
      w.key("value");
      value_to_json(w, s.value);
      break;
    case StepKind::DocAttr:
      w.string("doc_attr");
      w.key("attr");
      w.string(s.attr.str());
      w.key("value");
      value_to_json(w, s.value);
      break;
  }
  w.end_object();
}

String node_json(const Node* node) {
  String out;
  json::Writer w{&out};
  node_to_json(w, node);
  return out;
}

// ------------------------------------------------------------------------------------------
// Parsing

static bool fail(const char** err, const char* message) {
  if (err) *err = message;
  return false;
}

// Attributes from a JSON object: known names only (unknown ones are dropped, as in the TS
// version), defaults for the rest, then validation.
template<typename T> static bool attrs_from_json(const T* type, const json::Value& v, AttrsRef* out, const char** err) {
  if (!v.is_null() && !v.is_object()) return fail(err, "attrs must be an object");
  if (!type->attrs.len) {
    *out = AttrsRef();
    return true;
  }
  // Known names are distinct, so a type never needs more inits than it has attributes.
  AttrInit stack_init[16];
  Array<AttrInit> heap_init;
  AttrInit* init = stack_init;
  if (type->attrs.len > IW_COUNT(stack_init)) {
    heap_init.resize((u32)type->attrs.len);
    init = heap_init.data;
  }
  u32 n = 0;
  for (const json::Member& m : v.object()) {
    if (type->attr_index(m.key) < 0) continue;
    bool dup = false;
    for (u32 i = 0; i < n; i++) dup = dup || init[i].name == m.key;
    if (dup) continue;  // the first of duplicate keys wins (as json::Value::find)
    init[n++] = {m.key, value_from_json(m.value)};
  }
  const char* e = nullptr;
  *out = type->compute_attrs(Slice<const AttrInit>(init, n), &e);
  if (e) return fail(err, e);
  return true;
}

MarkRef mark_from_json(const Schema* schema, const json::Value& v, const char** err) {
  const MarkType* type = v.is_object() ? schema->mark_type(v.find("type").string()) : nullptr;
  if (!type) {
    fail(err, "unknown or missing mark type");
    return MarkRef();
  }
  AttrsRef attrs;
  if (!attrs_from_json(type, v.find("attrs"), &attrs, err)) return MarkRef();
  return type->create(attrs.get());
}

static bool marks_from_json(const Schema* schema, const json::Value& v, MarkSetRef* out, const char** err) {
  if (v.is_null()) return true;
  if (!v.is_array()) return fail(err, "marks must be an array");
  MarkSetRef set;
  for (const json::Value& m : v.array()) {
    MarkRef mark = mark_from_json(schema, m, err);
    if (!mark) return false;
    set = add_to_set(mark.get(), set.get());
  }
  *out = move(set);
  return true;
}

static NodeRef parse_node(const Schema* schema, const json::Value& v, const char** err, bool strict);

// strict: every node must have valid content (documents). Otherwise content is checked afterwards
// by check_slice_content (slices may hold partial nodes).
static bool parse_fragment(const Schema* schema, const json::Value& v, Fragment* out, const char** err, bool strict) {
  if (v.is_null()) {
    *out = Fragment();
    return true;
  }
  if (!v.is_array()) return fail(err, "content must be an array");
  Array<NodeRef> nodes;
  nodes.reserve(v.len);
  for (const json::Value& item : v.array()) {
    NodeRef n = parse_node(schema, item, err, strict);
    if (!n) return false;
    nodes.push(move(n));
  }
  *out = Fragment::from_array(Slice<const Node* const>((const Node* const*)nodes.data, nodes.len));
  return true;
}

bool fragment_from_json(const Schema* schema, const json::Value& v, Fragment* out, const char** err) {
  return parse_fragment(schema, v, out, err, true);
}

NodeRef node_from_json(const Schema* schema, const json::Value& v, const char** err) { return parse_node(schema, v, err, true); }

static NodeRef parse_node(const Schema* schema, const json::Value& v, const char** err, bool strict) {
  if (!v.is_object()) {
    fail(err, "a node must be an object");
    return NodeRef();
  }
  // One pass over the members (the first of duplicate keys wins, as json::Value::find).
  const json::Value* fields[5] = {&json::kNull, &json::kNull, &json::kNull, &json::kNull, &json::kNull};
  enum { kType, kText, kAttrs, kContent, kMarks };
  bool seen[5] = {};
  for (const json::Member& m : v.object()) {
    Str k = m.key;
    i32 f = k == Str("type") ? kType : k == Str("text") ? kText : k == Str("attrs") ? kAttrs : k == Str("content") ? kContent
          : k == Str("marks") ? kMarks : -1;
    if (f >= 0 && !seen[f]) {
      seen[f] = true;
      fields[f] = &m.value;
    }
  }
  const NodeType* type = schema->node_type(fields[kType]->string());
  if (!type) {
    fail(err, "unknown or missing node type");
    return NodeRef();
  }
  MarkSetRef marks;
  if (!marks_from_json(schema, *fields[kMarks], &marks, err)) return NodeRef();
  if (type->is_text) {
    Str text = fields[kText]->string();
    if (!fields[kText]->is_string() || !text.len()) {
      fail(err, "a text node needs non-empty text");
      return NodeRef();
    }
    return text_node(schema, text, marks.get());
  }
  AttrsRef attrs;
  if (!attrs_from_json(type, *fields[kAttrs], &attrs, err)) return NodeRef();
  Fragment content;
  if (!parse_fragment(schema, *fields[kContent], &content, err, strict)) return NodeRef();
  if (type->is_leaf && content.size()) {
    fail(err, "a leaf node cannot have content");
    return NodeRef();
  }
  if (!strict) return type->create(attrs.get(), &content, marks.get());
  NodeRef node = type->create_checked(attrs.get(), content, marks.get());
  if (!node) fail(err, "invalid content for the node type");
  return node;
}

// Whether type's content expression accepts child anywhere (any state reachable from the start).
static bool accepts_child_somewhere(const NodeType* type, const NodeType* child) {
  Array<const ContentMatch*> seen;
  Array<const ContentMatch*> todo;
  todo.push(type->content_match);
  while (todo.len) {
    const ContentMatch* m = todo.last();
    todo.pop();
    bool known = false;
    for (const ContentMatch* s : seen) known = known || s == m;
    if (known) continue;
    seen.push(m);
    for (const ContentEdge& e : m->edges) {
      if (e.type == child) return true;
      todo.push(e.next);
    }
  }
  return false;
}

// Validates the nodes of a parsed slice (pos: where content starts, in slice coordinates). Nodes
// on the open edges and the parent of a ReplaceAround insert position hold partial content, which
// the replace validates when it places the slice: their children only need to be allowed somewhere
// in them. Every other node must have valid content.
static bool check_slice_content(const Fragment& content, i32 pos, i32 open_start, i32 open_end, i32 insert, const char** err) {
  i32 n = content.child_count();
  for (i32 i = 0; i < n; i++) {
    const Node* child = content.child(i);
    i32 os = i == 0 ? open_start : 0, oe = i == n - 1 ? open_end : 0;
    if (!child->is_text() && !child->is_leaf()) {
      i32 start = pos + 1, end = start + child->content_size();
      bool insert_parent = insert >= start && insert <= end;
      if (insert_parent) {
        i32 p = start;
        child->for_each([&](const Node* g, i32, i32) {
          if (insert > p && insert < p + g->node_size()) insert_parent = false;
          p += g->node_size();
        });
      }
      if (os > 0 || oe > 0 || insert_parent) {
        for (i32 k = 0, m = child->child_count(); k < m; k++) {
          const Node* g = child->child(k);
          if (!accepts_child_somewhere(child->type, g->type) || !child->type->allows_marks(g->marks))
            return fail(err, "invalid content for the node type");
        }
      } else if (!child->type->valid_content(child->content())) {
        return fail(err, "invalid content for the node type");
      }
      if (!check_slice_content(child->content(), start, max(0, os - 1), max(0, oe - 1), insert, err)) return false;
    }
    pos += child->node_size();
  }
  return true;
}

// insert: the ReplaceAround insert position (-1 for plain slices).
static bool parse_slice(const Schema* schema, const json::Value& v, DocSlice* out, const char** err, i32 insert) {
  *out = DocSlice();
  if (v.is_null()) return true;
  if (!v.is_object()) return fail(err, "a slice must be an object or null");
  f64 os = v.find("open_start").number_or(0), oe = v.find("open_end").number_or(0);
  if (!(os >= 0 && os <= 1024 && oe >= 0 && oe <= 1024) || os != (f64)(i32)os || oe != (f64)(i32)oe) return fail(err, "invalid open depth");
  Fragment content;
  if (!parse_fragment(schema, v.find("content"), &content, err, false)) return false;
  // Each open side must have that many nodes to open.
  i32 depth = 0;
  for (const Node* n = content.first_child(); n && !n->is_leaf() && depth < (i32)os; n = n->first_child()) depth++;
  if (depth < (i32)os) return fail(err, "open_start deeper than the content");
  depth = 0;
  for (const Node* n = content.last_child(); n && !n->is_leaf() && depth < (i32)oe; n = n->last_child()) depth++;
  if (depth < (i32)oe) return fail(err, "open_end deeper than the content");
  if (!check_slice_content(content, 0, (i32)os, (i32)oe, insert, err)) return false;
  out->content = move(content);
  out->open_start = (i32)os;
  out->open_end = (i32)oe;
  return true;
}

bool slice_from_json(const Schema* schema, const json::Value& v, DocSlice* out, const char** err) {
  return parse_slice(schema, v, out, err, -1);
}
static bool json_int(const json::Value& v, i32* out) {
  if (!v.is_number() || v.num < 0 || v.num > 2147483647.0 || v.num != (f64)(i64)v.num) return false;
  *out = (i32)v.num;
  return true;
}

Step step_from_json(const Schema* schema, const json::Value& v, const char** err) {
  if (!v.is_object()) {
    fail(err, "a step must be an object");
    return Step();
  }
  Str kind = v.find("step").string();
  i32 from = 0, to = 0;
  if (kind == "replace" || kind == "replace_around") {
    DocSlice slice;
    if (!json_int(v.find("from"), &from) || !json_int(v.find("to"), &to) || from > to) {
      fail(err, "invalid step range");
      return Step();
    }
    bool structure = v.find("structure").bool_or(false);
    if (kind == "replace") {
      if (!slice_from_json(schema, v.find("slice"), &slice, err)) return Step();
      return replace_step(from, to, slice, structure);
    }
    i32 gap_from, gap_to, insert;
    if (!json_int(v.find("gap_from"), &gap_from) || !json_int(v.find("gap_to"), &gap_to) ||
        !json_int(v.find("insert"), &insert) || gap_from < from || gap_to < gap_from || to < gap_to) {
      fail(err, "invalid replace_around gap");
      return Step();
    }
    // The gap goes in at insert (counted from the slice's open start).
    f64 os = v.find("slice").find("open_start").number_or(0);
    i32 at = os >= 0 && os <= 1024 && insert <= 0x7FFFFFFF - 1024 ? insert + (i32)os : -1;
    if (!parse_slice(schema, v.find("slice"), &slice, err, at)) return Step();
    if (insert > slice.size()) {
      fail(err, "invalid replace_around gap");
      return Step();
    }
    return replace_around_step(from, to, gap_from, gap_to, slice, insert, structure);
  }
  if (kind == "add_mark" || kind == "remove_mark") {
    if (!json_int(v.find("from"), &from) || !json_int(v.find("to"), &to) || from > to) {
      fail(err, "invalid step range");
      return Step();
    }
    MarkRef mark = mark_from_json(schema, v.find("mark"), err);
    if (!mark) return Step();
    return kind == "add_mark" ? add_mark_step(from, to, mark.get()) : remove_mark_step(from, to, mark.get());
  }
  if (kind == "add_node_mark" || kind == "remove_node_mark") {
    if (!json_int(v.find("pos"), &from)) {
      fail(err, "invalid step position");
      return Step();
    }
    MarkRef mark = mark_from_json(schema, v.find("mark"), err);
    if (!mark) return Step();
    return kind == "add_node_mark" ? add_node_mark_step(from, mark.get()) : remove_node_mark_step(from, mark.get());
  }
  if (kind == "set_node_marks") {
    if (!json_int(v.find("pos"), &from)) {
      fail(err, "invalid step position");
      return Step();
    }
    const json::Value& mv = v.find("marks");
    if (!mv.is_array()) {
      fail(err, "marks must be an array");
      return Step();
    }
    MarkSetRef marks;
    if (!marks_from_json(schema, mv, &marks, err)) return Step();
    return set_node_marks_step(from, marks.get());
  }
  if (kind == "attr" || kind == "doc_attr") {
    const json::Value& attr = v.find("attr");
    if (!attr.is_string()) {
      fail(err, "attr steps need an attribute name");
      return Step();
    }
    Value value = value_from_json(v.find("value"));
    if (kind == "doc_attr") return doc_attr_step(attr.string(), value);
    if (!json_int(v.find("pos"), &from)) {
      fail(err, "invalid step position");
      return Step();
    }
    return attr_step(from, attr.string(), value);
  }
  fail(err, "unknown step type");
  return Step();
}

NodeRef node_from_json_text(const Schema* schema, Str text, const char** err) {
  Arena& arena = scratch();
  ArenaScope scope(arena);
  json::Value v;
  json::Error e;
  if (!json::parse(text, arena, &v, &e)) {
    fail(err, e.message);
    return NodeRef();
  }
  return node_from_json(schema, v, err);
}

// ------------------------------------------------------------------------------------------
// Editor state

static bool reserved_field(Str name) { return name == "doc" || name == "selection" || name == "storedMarks"; }

void state_to_json(json::Writer& w, const EditorState& state, Slice<const FieldName> fields) {
  w.begin_object();
  w.key("doc");
  node_to_json(w, state.doc.get());
  w.key("selection");
  selection_to_json(w, state.selection);
  if (state.has_stored_marks) {
    w.key("storedMarks");
    w.begin_array();
    for (u32 i = 0; i < set_count(state.stored_marks.get()); i++) mark_to_json(w, (*state.stored_marks)[i]);
    w.end_array();
  }
  for (const FieldName& f : fields) {
    IW_CHECK(!reserved_field(f.name));  // "doc", "selection" and "storedMarks" are reserved
    if (!f.plugin->spec.state.to_json) continue;
    w.key(f.name);
    f.plugin->spec.state.to_json(f.plugin, state.field(f.plugin->key()), w);
  }
  w.end_object();
}

StateRef state_from_json(const StateConfig& config, const json::Value& v, Slice<const FieldName> fields, const char** err) {
  const Schema* schema = config.schema;
  if (!schema || !v.is_object()) {
    fail(err, !schema ? "state_from_json needs a schema" : "a state must be an object");
    return StateRef();
  }
  NodeRef doc = node_from_json(schema, v.find("doc"), err);
  if (!doc) return StateRef();
  if (doc->type != schema->top_node_type) {
    fail(err, "the document is not of the top node type");
    return StateRef();
  }
  Selection selection = selection_from_json(doc.get(), v.find("selection"), err);
  if (!selection) return StateRef();
  MarkSetRef stored;
  bool has_stored = v.find("storedMarks").is_array();
  if (has_stored && !marks_from_json(schema, v.find("storedMarks"), &stored, err)) return StateRef();
  ConfigRef c = configuration_create(config.plugins, schema);
  if (!c) {
    fail(err, "invalid plugin configuration");
    return StateRef();
  }
  EditorState* s = heap_new<EditorState>();
  StateRef ref = StateRef::adopt(s);
  s->config = c;
  s->doc = doc;
  s->selection = selection;
  s->stored_marks = stored;
  s->has_stored_marks = has_stored;
  StateInit init{schema, doc.get(), &s->selection};
  for (const Plugin* p : c->field_plugins) {
    const json::Value* field = nullptr;
    if (p->spec.state.from_json)
      for (const FieldName& f : fields)
        if (f.plugin->key() == p->key() && v.has(f.name)) {
          field = &v.find(f.name);
          break;
        }
    RcRef value = field ? p->spec.state.from_json(p, init, *field, *s) : p->spec.state.init(p, init, *s);
    s->fields.push(move(value));
  }
  return ref;
}

}  // namespace iw::model
