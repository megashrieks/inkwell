// Editor state, transactions, plugins and configurations (port of inkwell-ts state.ts, plugin.ts).
#include "model/state.h"
#include "format/json.h"
#include "model/perf.h"

namespace iw::model {

const PluginKey kMetaForce{"force"};
const PluginKey kMetaExternal{"external"};
const PluginKey kMetaAppended{"appendedTransaction"};
const PluginKey kMetaAddToHistory{"addToHistory"};
const PluginKey kMetaComposition{"composition"};
const PluginKey kMetaUiEvent{"uiEvent"};
const PluginKey kMetaCloseHistory{"closeHistory"};

void retain(const RcObject* o) { o->rc++; }

void release(const RcObject* o) {
  if (--o->rc == 0 && o->destroy) o->destroy(o);
}

// ------------------------------------------------------------------------------------------
// Transaction

enum : u32 { kUpdatedSel = 1, kUpdatedMarks = 2, kUpdatedScroll = 4 };

Transaction::Transaction(const EditorState& from) : Transform(from.doc.get()) {
  time = time_ns() / 1000000;
  cur_selection = from.selection;
  stored = from.stored_marks;
  stored_present = from.has_stored_marks;
  state = &from;
}

const Selection& Transaction::selection() {
  if (cur_selection_for < steps.len) {
    cur_selection = cur_selection.map(doc.get(), mapping.view(cur_selection_for));
    cur_selection_for = steps.len;
  }
  return cur_selection;
}

Transaction& Transaction::set_selection(const Selection& sel) {
  IW_CHECK(sel.doc() == doc.get());  // the selection must point at the current document
  cur_selection = sel;
  cur_selection_for = steps.len;
  updated = (updated | kUpdatedSel) & ~(u32)kUpdatedMarks;
  stored_present = false;
  stored = MarkSetRef();
  return *this;
}

bool Transaction::selection_set() const { return (updated & kUpdatedSel) != 0; }

Transaction& Transaction::set_stored_marks(const MarkSet* marks) {
  stored = MarkSetRef(marks);
  stored_present = true;
  stored_for = steps.len;
  updated |= kUpdatedMarks;
  return *this;
}

Transaction& Transaction::clear_stored_marks() {
  stored = MarkSetRef();
  stored_present = false;
  stored_for = steps.len;
  updated |= kUpdatedMarks;
  return *this;
}

bool Transaction::stored_marks_set() const { return (updated & kUpdatedMarks) && stored_for == steps.len; }

Transaction& Transaction::ensure_marks(const MarkSet* marks) {
  MarkSetRef current = has_stored_marks() ? stored : selection().from_pos().marks();
  if (current.get() != marks) set_stored_marks(marks);
  return *this;
}

Transaction& Transaction::add_stored_mark(const Mark* mark) {
  MarkSetRef base = has_stored_marks() ? stored : selection().head_pos().marks();
  MarkSetRef next = add_to_set(mark, base.get());
  return ensure_marks(next.get());
}

Transaction& Transaction::remove_stored_mark(const Mark* mark) {
  MarkSetRef base = has_stored_marks() ? stored : selection().head_pos().marks();
  MarkSetRef next = remove_from_set(mark, base.get());
  return ensure_marks(next.get());
}

Transaction& Transaction::remove_stored_mark(const MarkType* type) {
  MarkSetRef base = has_stored_marks() ? stored : selection().head_pos().marks();
  MarkSetRef next = type->remove_from_set(base.get());
  return ensure_marks(next.get());
}

Transaction& Transaction::replace_selection(const DocSlice& slice) {
  Selection sel = selection();
  sel.replace(*this, slice);
  return *this;
}

MarkSetRef insert_marks(const ResolvedPos& from, const ResolvedPos& to) {
  if (from.pos == to.pos) return from.marks();
  MarkSetRef m;
  if (from.marks_across(to, &m)) return m;
  return MarkSetRef();
}

// insert_marks' rule, except that empty means Selection::empty() (every range of a custom
// selection), not from == to.
static MarkSetRef marks_at(const Selection& sel) {
  if (sel.empty()) return sel.from_pos().marks();
  MarkSetRef m;
  if (sel.from_pos().marks_across(sel.to_pos(), &m)) return m;
  return MarkSetRef();
}

Transaction& Transaction::replace_selection_with(const Node* node, bool inherit_marks) {
  Selection sel = selection();
  bool inherit = inherit_marks && node->is_inline();
  if (sel.is_multi()) {
    bool has = has_stored_marks();
    MarkSetRef st = stored;
    each_part(sel, *this, [&](const Selection& part, u32) {
      if (!inherit) {
        part.replace_with(*this, node);
        return;
      }
      MarkSetRef m = has ? st : marks_at(part);
      NodeRef marked = node->mark(m.get());
      part.replace_with(*this, marked.get());
    });
  } else if (inherit) {
    MarkSetRef m = has_stored_marks() ? stored : marks_at(sel);
    NodeRef marked = node->mark(m.get());
    sel.replace_with(*this, marked.get());
  } else {
    sel.replace_with(*this, node);
  }
  return *this;
}

Transaction& Transaction::delete_selection() {
  Selection sel = selection();
  sel.replace(*this);
  return *this;
}

Transaction& Transaction::insert_text(Str text) {
  if (!text.len()) return delete_selection();
  NodeRef t = text_node(doc->type->schema, text);
  return replace_selection_with(t.get(), true);
}

Transaction& Transaction::insert_text(Str text, i32 from, i32 to) {
  if (to < 0) to = from;
  if (!text.len()) {
    delete_range(from, to);
    return *this;
  }
  MarkSetRef marks;
  if (has_stored_marks()) {
    marks = stored;
  } else {
    const ResolvedPos f = resolve(doc.get(), from);
    marks = to == from ? insert_marks(f, f) : insert_marks(f, resolve(doc.get(), to));
  }
  NodeRef t = text_node(doc->type->schema, text, marks.get());
  replace_range_with(from, to, t.get());
  const Selection& sel = selection();
  if (!sel.empty() && !sel.is_multi()) set_selection(selection_near(sel.to_pos()));
  return *this;
}

static MetaValue& meta_slot(Array<Transaction::Meta>& meta, const void* key) {
  for (Transaction::Meta& m : meta)
    if (m.key == key) return m.value;
  Transaction::Meta& m = meta.emplace();
  m.key = key;
  return m.value;
}

Transaction& Transaction::set_meta(const void* key, i64 num) {
  MetaValue& v = meta_slot(meta, key);
  v.set = true;
  v.num = num;
  return *this;
}

Transaction& Transaction::set_meta_ptr(const void* key, const void* ptr) {
  MetaValue& v = meta_slot(meta, key);
  v.set = true;
  v.ptr = ptr;
  v.num = ptr != nullptr;
  return *this;
}

Transaction& Transaction::set_meta_obj(const void* key, RcRef obj) {
  MetaValue& v = meta_slot(meta, key);
  v.set = true;
  v.num = obj ? 1 : 0;
  v.obj = move(obj);
  return *this;
}

const MetaValue* Transaction::get_meta(const void* key) const {
  for (const Meta& m : meta)
    if (m.key == key) return &m.value;
  return nullptr;
}

Transaction& Transaction::scroll_into_view() {
  updated |= kUpdatedScroll;
  return *this;
}

bool Transaction::scrolled_into_view() const { return (updated & kUpdatedScroll) != 0; }

void Transaction::adopt_meta(const Transaction& other) {
  for (const Meta& m : other.meta) meta_slot(meta, m.key) = m.value;
  updated |= other.updated & kUpdatedScroll;
}

void view_apply_dispatch(ViewLike* view, Transaction& tr) { view->state = view->state->apply(tr); }

bool dispatch_key_down(ViewLike& view, const KeyEvent& event) {
  PerfScope span("keydown");
  ConfigRef config = view.state->config;  // hooks may replace the state
  for (const Plugin* p : config->key_down[view.editable ? 0 : 1])
    if (p->spec.props.handle_key_down(p, view, event)) return true;
  return false;
}

bool dispatch_text_input(ViewLike& view, i32 from, i32 to, Str text) {
  PerfScope span("textinput");
  ConfigRef config = view.state->config;
  for (const Plugin* p : config->text_input[view.editable ? 0 : 1])
    if (p->spec.props.handle_text_input(p, view, from, to, text)) return true;
  return false;
}

// ------------------------------------------------------------------------------------------
// Plugins

void retain(const Plugin* p) { p->rc++; }

void release(const Plugin* p) {
  if (--p->rc) return;
  if (p->spec.destroy_data) p->spec.destroy_data(p->spec.data);
  heap_delete((Plugin*)p);
}

PluginRef plugin_create(const PluginSpec& spec) {
  Plugin* p = heap_new<Plugin>();
  p->rc = 1;
  p->spec = spec;
  for (const PluginRef& b : spec.plugins) p->bundled.push(b);
  p->spec.plugins = Slice<const PluginRef>(p->bundled.data, p->bundled.len);
  for (const NamedCommand& c : spec.commands) p->commands.push(c);
  p->spec.commands = Slice<const NamedCommand>(p->commands.data, p->commands.len);
  for (const PluginExtension& e : spec.extensions) p->extensions.push(e);
  p->spec.extensions = Slice<const PluginExtension>(p->extensions.data, p->extensions.len);
  return PluginRef::adopt(p);
}

// ------------------------------------------------------------------------------------------
// Configuration

void retain(const Configuration* c) { c->rc++; }

void release(const Configuration* c) {
  if (--c->rc == 0) heap_delete((Configuration*)c);
}

Configuration::~Configuration() {
  for (Schema::CacheSlot& c : cache) {
    Schema::CacheSlot slot = c;
    c = Schema::CacheSlot{};
    if (slot.key && slot.free) slot.free(slot.data);
  }
}

void* Configuration::cached(const void* key) const {
  for (const Schema::CacheSlot& c : cache)
    if (c.key == key) return c.data;
  return nullptr;
}

void Configuration::set_cached(const void* key, void* data, void (*free_fn)(void* data)) const {
  Schema::CacheSlot* slot = nullptr;
  for (Schema::CacheSlot& c : cache) {
    if (c.key == key) {
      slot = &c;
      break;
    }
    if (!slot && !c.key) slot = &c;
  }
  IW_CHECK(slot);
  if (slot->key && slot->free) slot->free(slot->data);
  *slot = Schema::CacheSlot{key, data, free_fn};
}

i32 Configuration::field_index(const void* key) const {
  for (u32 i = 0; i < field_plugins.len; i++)
    if (field_plugins[i]->key() == key) return (i32)i;
  return -1;
}

const Plugin* Configuration::plugin_by_key(const void* key) const {
  for (const PluginRef& p : plugins)
    if (p->key() == key) return p.get();
  return nullptr;
}

const Command* Configuration::command(Str name) const {
  for (const PluginRef& p : plugins)
    for (const NamedCommand& c : p->spec.commands)
      if (c.name == name) return &c.command;
  return nullptr;
}

void Configuration::extensions(const void* key, Array<const void*>& out, bool read_only) const {
  for (const PluginRef& p : plugins) {
    if (read_only) {
      bool only = false;
      for (const Plugin* e : edit_only) only = only || e == p.get();
      if (only) continue;
    }
    for (const PluginExtension& e : p->spec.extensions)
      if (e.key == key) out.push(e.data);
  }
}

// Breadth first: top-level plugins come before (and win over) the plugins they bundle. Duplicate
// keys keep the first.
static void flatten_plugins(Slice<const PluginRef> top, Array<PluginRef>& out, Array<const Plugin*>& edit_only) {
  Array<const Plugin*> inherited;
  Array<PluginRef> level;
  for (const PluginRef& p : top) level.push(p);
  while (level.len) {
    Array<PluginRef> next;
    for (const PluginRef& p : level) {
      bool seen = false;
      for (const PluginRef& q : out) seen = seen || q->key() == p->key();
      if (seen) continue;
      out.push(p);
      bool only = p->spec.edit_only;
      for (const Plugin* i : inherited) only = only || i == p.get();
      if (only) edit_only.push(p.get());
      for (const PluginRef& sub : p->spec.plugins) {
        next.push(sub);
        if (only) inherited.push(sub.get());
      }
    }
    level = move(next);
  }
}

// Placeholders for content whose plugin is not installed (inkwell-ts unknown.ts).
static const AttrSpec kUnknownAttrs[] = {{.name = "json"}, {.name = "version", .default_value = 1}};

static SchemaRef build_schema(Slice<const PluginRef> plugins, String* err) {
  Array<NodeSpec> nodes;
  Array<MarkSpec> marks;
  Str top;
  auto has_node = [&](Str name) {
    for (const NodeSpec& n : nodes)
      if (n.name == name) return true;
    return false;
  };
  auto has_mark = [&](Str name) {
    for (const MarkSpec& m : marks)
      if (m.name == name) return true;
    return false;
  };
  for (const PluginRef& p : plugins) {
    const SchemaContribution& c = p->spec.schema;
    for (const NodeSpec& n : c.nodes)
      if (!has_node(n.name)) nodes.push(n);
    for (const MarkSpec& m : c.marks)
      if (!has_mark(m.name)) marks.push(m);
    if (!top.len() && c.top_node.len()) top = c.top_node;
  }
  if (!top.len()) top = "doc";
  if (!has_node(top) || !has_node("text")) {
    Array<NodeSpec> ordered;
    if (!has_node(top)) {
      ordered.push(NodeSpec{.name = top, .content = "block+"});
      if (!has_node("paragraph")) ordered.push(NodeSpec{.name = "paragraph", .content = "inline*", .group = "block"});
    }
    if (!has_node("text")) ordered.push(NodeSpec{.name = "text", .group = "inline"});
    for (const NodeSpec& n : nodes) ordered.push(n);
    nodes = move(ordered);
  }
  if (!has_node("unknown_block"))
    nodes.push(NodeSpec{.name = "unknown_block", .group = "block", .attrs = {kUnknownAttrs, 2}, .atomic = true, .selectable = true, .draggable = true});
  if (!has_node("unknown_inline"))
    nodes.push(NodeSpec{.name = "unknown_inline", .group = "inline", .inline_ = true, .attrs = {kUnknownAttrs, 2}, .atomic = true});
  if (!has_mark("unknown_mark")) marks.push(MarkSpec{.name = "unknown_mark", .attrs = {kUnknownAttrs, 2}, .inclusive = false, .excludes = ""});
  for (u32 i = plugins.len; i > 0; i--) {
    const Plugin* p = plugins[i - 1].get();
    if (p->spec.schema.extend_node)
      for (NodeSpec& n : nodes) p->spec.schema.extend_node(p, &n);
    if (p->spec.schema.extend_mark)
      for (MarkSpec& m : marks) p->spec.schema.extend_mark(p, &m);
  }
  return schema_create({.nodes = {nodes.data, nodes.len}, .marks = {marks.data, marks.len}, .top_node = top}, err);
}

ConfigRef configuration_create(Slice<const PluginRef> plugins, const Schema* schema, String* err) {
  Configuration* c = heap_new<Configuration>();
  ConfigRef ref = ConfigRef::adopt(c);
  Array<PluginRef> flat;
  flatten_plugins(plugins, flat, c->edit_only);
  // Stable sort by priority, highest first.
  for (u32 i = 1; i < flat.len; i++) {
    PluginRef v = flat[i];
    u32 j = i;
    while (j > 0 && flat[j - 1]->spec.priority < v->spec.priority) {
      flat[j] = flat[j - 1];
      j--;
    }
    flat[j] = v;
  }
  c->plugins = move(flat);
  if (schema) {
    c->schema = SchemaRef(schema);
  } else {
    c->schema = build_schema(c->plugins.slice(), err);
    if (!c->schema) return ConfigRef();
  }
  for (const PluginRef& p : c->plugins) {
    const PluginSpec& s = p->spec;
    if (s.state.init) c->field_plugins.push(p.get());
    if (s.filter_transaction) c->filters.push(p.get());
    if (s.append_transaction) c->appenders.push(p.get());
    bool only = false;
    for (const Plugin* e : c->edit_only) only = only || e == p.get();
    for (u32 ro = 0; ro < 2; ro++) {
      if (ro && only) continue;
      if (s.props.handle_key_down) c->key_down[ro].push(p.get());
      if (s.props.handle_text_input) c->text_input[ro].push(p.get());
      if (s.props.caret_move) c->caret_move[ro].push(p.get());
    }
    for (const InputRule* r : s.props.input_rules) c->input_rules.push(r);
  }
  for (const NodeType* t : c->schema->nodes) {
    if (!t->deletable) {
      c->undeletable.push(t);
      if (t->is_inline()) c->inline_undeletable = true;
    }
    if (!t->editable) {
      c->uneditable.push(t);
      if (t->is_inline()) c->inline_uneditable = true;
    }
  }
  return ref;
}

static bool type_in(const Array<const NodeType*>& types, const NodeType* t) {
  for (const NodeType* x : types)
    if (x == t) return true;
  return false;
}

// Whether replacing [from, to) removes a node of one of the types (deletes it or one of its boundaries).
static bool removes_type(const Node* doc, i32 from, i32 to, const Array<const NodeType*>& types, bool inline_types) {
  if (from >= to) return false;
  bool found = false;
  doc->nodes_between(from, to, [&](const Node* node, i32 pos, const Node*, i32) {
    if (found) return false;
    if (type_in(types, node->type) && (pos >= from || pos + node->node_size() <= to)) {
      found = true;
      return false;
    }
    return inline_types || !node->inline_content();
  });
  return found;
}

static bool contains_type(const Node* doc, i32 from, i32 to, const Array<const NodeType*>& types, bool inline_types) {
  bool found = false;
  doc->nodes_between(from, to, [&](const Node* node, i32, const Node*, i32) {
    if (found) return false;
    if (type_in(types, node->type)) {
      found = true;
      return false;
    }
    return inline_types || !node->inline_content();
  });
  return found;
}

static bool inside_type(const ResolvedPos& pos, const Array<const NodeType*>& types) {
  for (i32 d = pos.depth; d > 0; d--)
    if (type_in(types, pos.node(d)->type)) return true;
  return false;
}

bool Configuration::guard(const Transaction& tr) const {
  if (!has_guard() || tr.meta_num(&kMetaForce)) return true;
  for (u32 i = 0; i < tr.steps.len; i++) {
    const StepData& s = *tr.steps[i].d;
    const Node* doc = tr.docs[i].get();
    bool del = undeletable.len > 0, edit = uneditable.len > 0;
    switch (s.kind) {
      case StepKind::Replace:
        if (del && removes_type(doc, s.from, s.to, undeletable, inline_undeletable)) return false;
        if (edit && (inside_type(resolve(doc, s.from), uneditable) || inside_type(resolve(doc, s.to), uneditable))) return false;
        break;
      case StepKind::ReplaceAround:
        if (del && (removes_type(doc, s.from, s.gap_from, undeletable, inline_undeletable) ||
                    removes_type(doc, s.gap_to, s.to, undeletable, inline_undeletable)))
          return false;
        if (edit && (inside_type(resolve(doc, s.from), uneditable) || inside_type(resolve(doc, s.to), uneditable))) return false;
        break;
      case StepKind::AddMark:
      case StepKind::RemoveMark:
        if (edit && (inside_type(resolve(doc, s.from), uneditable) || contains_type(doc, s.from, s.to, uneditable, inline_uneditable)))
          return false;
        break;
      case StepKind::Attr:
      case StepKind::AddNodeMark:
      case StepKind::RemoveNodeMark:
      case StepKind::SetNodeMarks:
        if (edit && inside_type(resolve(doc, s.from), uneditable)) return false;
        break;
      case StepKind::DocAttr: break;
    }
  }
  return true;
}

// ------------------------------------------------------------------------------------------
// EditorState

void retain(const EditorState* s) { s->rc++; }

void release(const EditorState* s) {
  if (--s->rc == 0) heap_delete((EditorState*)s);
}

const RcObject* EditorState::field(const void* key) const {
  i32 i = config->field_index(key);
  return i < 0 ? nullptr : fields[(u32)i].get();
}

bool EditorState::filter_transaction(const Transaction& tr, const Plugin* ignore) const {
  if (tr.steps.len && !config->guard(tr)) return false;
  for (const Plugin* p : config->filters)
    if (p != ignore && !p->spec.filter_transaction(p, tr, *this)) return false;
  return true;
}

// Stored marks only survive on cursor selections.
static bool keeps_stored_marks(const Selection& sel) {
  if (sel.is_text()) return sel.empty();
  if (!sel.is_multi() || !sel.empty()) return false;
  for (u32 i = 0; i < sel.part_count(); i++)
    if (!sel.part(i).is_text()) return false;
  return true;
}

static StateRef apply_inner(const EditorState& old, Transaction& tr) {
  IW_CHECK(tr.before() == old.doc.get() || tr.before()->eq(old.doc.get()));  // a mismatched transaction
  perf_count(Counter::StateApply);
  EditorState* s = heap_new<EditorState>();
  StateRef ref = StateRef::adopt(s);
  s->config = old.config;
  s->doc = tr.doc;
  s->selection = tr.selection();
  if (tr.has_stored_marks() && keeps_stored_marks(s->selection)) {
    s->stored_marks = tr.stored;
    s->has_stored_marks = true;
  }
  s->scroll_to_selection = old.scroll_to_selection + (tr.scrolled_into_view() ? 1 : 0);
  const Array<const Plugin*>& plugins = old.config->field_plugins;
  s->fields.resize(plugins.len);
  for (u32 i = 0; i < plugins.len; i++) {
    const Plugin* p = plugins[i];
    s->fields[i] = p->spec.state.apply(p, tr, old.fields[i].get(), old, *s);
  }
  return ref;
}

static constexpr u32 kMaxAppendRounds = 100;

ApplyResult EditorState::apply_transaction(Transaction&& root) const {
  PerfScope span("state.apply");
  ApplyResult result;
  if (!filter_transaction(root)) {
    result.state = StateRef(this);
    return result;
  }
  result.transactions.push(heap_new<Transaction>(move(root)));
  result.state = apply_inner(*this, *result.transactions[0]);
  const Array<const Plugin*>& appenders = config->appenders;
  if (!appenders.len) return result;
  // Per appender: the state and transaction count it has seen.
  struct Seen {
    StateRef state;
    u32 n;
  };
  Array<Seen> seen;
  bool have_seen = false;
  for (u32 round = 0;; round++) {
    IW_CHECK(round < kMaxAppendRounds);  // plugins keep appending transactions
    bool have_new = false;
    for (u32 i = 0; i < appenders.len; i++) {
      const Plugin* plugin = appenders[i];
      u32 n = have_seen ? seen[i].n : 0;
      const EditorState& old_state = have_seen ? *seen[i].state : *this;
      Transaction tr;
      bool made = false;
      if (n < result.transactions.len) {
        Array<const Transaction*> trs;
        for (u32 k = n; k < result.transactions.len; k++) trs.push(result.transactions[k]);
        made = plugin->spec.append_transaction(plugin, trs.slice(), old_state, *result.state, &tr);
      }
      if (made && result.state->filter_transaction(tr, plugin)) {
        if (!have_seen) {
          have_seen = true;
          for (u32 j = 0; j < appenders.len; j++) {
            if (j < i) seen.push({result.state, result.transactions.len});
            else seen.push({StateRef(this), 0});
          }
        }
        Transaction& added = *result.transactions.push(heap_new<Transaction>(move(tr)));
        added.time = result.transactions[0]->time;
        added.set_meta_ptr(&kMetaAppended, result.transactions[0]);
        result.state = apply_inner(*result.state, added);
        have_new = true;
      }
      if (have_seen) seen[i] = {result.state, result.transactions.len};
    }
    if (!have_new) return result;
  }
}

StateRef EditorState::apply(Transaction& tr) const {
  ApplyResult r = apply_transaction(move(tr));
  if (r.transactions.len) tr = move(*r.transactions[0]);
  return r.state;
}

StateRef EditorState::scoped(const Node* d, const Selection& sel, const MarkSet* stored, bool has_stored) const {
  EditorState* s = heap_new<EditorState>();
  s->config = config;
  s->doc = NodeRef(d);
  s->selection = sel;
  s->stored_marks = MarkSetRef(stored);
  s->has_stored_marks = has_stored;
  s->scroll_to_selection = scroll_to_selection;
  for (const RcRef& f : fields) s->fields.push(f);
  return StateRef::adopt(s);
}

StateRef EditorState::reconfigure(Slice<const PluginRef> plugins) const {
  ConfigRef c = configuration_create(plugins, schema());
  EditorState* s = heap_new<EditorState>();
  StateRef ref = StateRef::adopt(s);
  s->config = c;
  s->doc = doc;
  s->selection = selection;
  s->stored_marks = stored_marks;
  s->has_stored_marks = has_stored_marks;
  s->scroll_to_selection = scroll_to_selection;
  StateInit init{schema(), doc.get(), &selection};
  for (const Plugin* p : c->field_plugins) {
    i32 old = config->field_index(p->key());
    s->fields.push(old >= 0 ? fields[(u32)old] : p->spec.state.init(p, init, *s));
  }
  return ref;
}

StateRef state_create(const StateConfig& cfg, String* err) {
  const Schema* schema = cfg.schema ? cfg.schema : cfg.doc ? cfg.doc->type->schema : nullptr;
  ConfigRef c = configuration_create(cfg.plugins, schema, err);
  if (!c) return StateRef();
  NodeRef doc = cfg.doc ? NodeRef(cfg.doc) : c->schema->top_node_type->create_and_fill();
  if (!doc) {
    if (err) err->append("could not create a default document for the schema");
    return StateRef();
  }
  IW_CHECK(doc->type->schema == c->schema.get());  // the document must belong to the configured schema
  EditorState* s = heap_new<EditorState>();
  StateRef ref = StateRef::adopt(s);
  s->config = c;
  s->doc = doc;
  s->selection = cfg.selection ? *cfg.selection : selection_at_start(doc.get());
  s->stored_marks = MarkSetRef(cfg.stored_marks);
  s->has_stored_marks = cfg.has_stored_marks;
  StateInit init{c->schema.get(), doc.get(), &s->selection};
  for (const Plugin* p : c->field_plugins) s->fields.push(p->spec.state.init(p, init, *s));
  return ref;
}

}  // namespace iw::model
