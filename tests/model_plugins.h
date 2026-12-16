#pragma once
// The real plugins (src/model/plugins: blocks, marks, links, mention, lists, quote-divider,
// code-block, images, tables, toggle-callout, markdown shortcuts) as the full configuration, a
// headless editor and builders for plugin tests, and a generator of random valid documents for any
// schema (driven by the content automata).
#include "model_state_util.h"
#include "model/history.h"
#include "model/plugins/basics.h"
#include "model/plugins/code.h"
#include "model/plugins/links.h"
#include "model/plugins/lists.h"
#include "model/plugins/quote.h"
#include "model/plugins/tables.h"
#include "model/plugins/toggle.h"

namespace iw::test_model {

// The real plugins (src/model/plugins) plus history: the full editing configuration.
inline void real_plugins(Array<PluginRef>& out, bool with_history = true) {
  // The order and mention triggers of the inkwell-ts playground.
  static const MentionTrigger kTriggers[] = {{.trigger = "@", .kind = "user"}, {.trigger = "#", .kind = "tag"}};
  out.push(blocks_plugin());
  out.push(marks_plugin());
  if (with_history) out.push(history_plugin());
  out.push(markdown_shortcuts_plugin());
  out.push(lists_plugin());
  out.push(quote_divider_plugin());
  out.push(code_block_plugin());
  out.push(toggle_callout_plugin());
  out.push(images_plugin());
  out.push(tables_plugin());
  out.push(links_plugin());
  out.push(mention_plugin({.triggers = {kTriggers, 2}}));
}

// The schema of real_plugins (built once, released at exit).
inline const Schema* real_schema() {
  static SchemaRef schema;
  if (!schema) {
    Array<PluginRef> plugins;
    real_plugins(plugins, false);
    String err;
    ConfigRef c = configuration_create(plugins.slice(), nullptr, &err);
    if (!c) IW_PANIC("real schema: %s", err.c_str());
    schema = c->schema;
    static_schemas().push(schema.get());
  }
  return schema.get();
}

// ------------------------------------------------------------------------------------------
// Plugin tests: builders over the real schema and a headless editor

constexpr u8 kModKey = kMacKeys ? platform::ModSuper : platform::ModCtrl;

// Selects the real schema for the builders (doc, p, ul...) in a scope.
#define REAL_SCHEMA() ::iw::test_model::BuilderSchema real_schema_scope_(::iw::test_model::real_schema())

template<typename... A> Tagged ol_from(i32 start, A&&... a) {
  return build(nt("ordered_list"), attrs(nt("ordered_list"), "start", start).get(), forward<A>(a)...);
}
template<typename... A> Tagged tl(A&&... a) { return build(nt("task_list"), nullptr, forward<A>(a)...); }
template<typename... A> Tagged ti(bool checked, A&&... a) {
  return build(nt("task_item"), attrs(nt("task_item"), "checked", checked).get(), forward<A>(a)...);
}
template<typename... A> Tagged pre_lang(const char* language, A&&... a) {
  return build(nt("code_block"), attrs(nt("code_block"), "language", Value::string(cstr(language))).get(), forward<A>(a)...);
}

template<typename... A> Tagged tog(bool open, A&&... a) { return build(nt("toggle"), attrs(nt("toggle"), "open", open).get(), forward<A>(a)...); }
template<typename... A> Tagged summary(A&&... a) { return build(nt("toggle_summary"), nullptr, forward<A>(a)...); }
template<typename... A> Tagged callout(const char* variant, A&&... a) {
  return build(nt("callout"), attrs(nt("callout"), "variant", Value::string(cstr(variant))).get(), forward<A>(a)...);
}

template<typename... A> Tagged table(A&&... a) { return build(nt("table"), nullptr, forward<A>(a)...); }
template<typename... A> Tagged trow(A&&... a) { return build(nt("table_row"), nullptr, forward<A>(a)...); }
template<typename... A> Tagged td(A&&... a) { return build(nt("table_cell"), nullptr, forward<A>(a)...); }
template<typename... A> Tagged th(A&&... a) { return build(nt("table_header"), nullptr, forward<A>(a)...); }
// A cell spanning colspan x rowspan slots.
template<typename... A> Tagged tdx(i32 colspan, i32 rowspan, A&&... a) {
  return build(nt("table_cell"), attrs(nt("table_cell"), "colspan", colspan, "rowspan", rowspan).get(), forward<A>(a)...);
}
// The position before the cell around a position.
inline i32 cell_pos(const Node* doc, i32 pos) {
  ResolvedPos cell;
  if (!cell_around(resolve(doc, pos), &cell)) IW_PANIC("no cell around %d", pos);
  return cell.pos;
}

// A headless editor over the real plugins (with history): keys go through the plugins' keymaps,
// typed text through the input rules (inserted when no rule takes it).
struct Editor : TestView {
  explicit Editor(const Tagged& d, const Selection* sel = nullptr) : TestView(make(d, sel)) { now = 1000; }
  explicit Editor(StateRef s) : TestView(move(s)) { now = 1000; }
  static StateRef make(const Tagged& d, const Selection* sel) {
    Array<PluginRef> plugins;
    real_plugins(plugins);
    Selection tagged;
    if (!sel && d.has("a")) {
      tagged = d.has("b") ? text_selection(d.get(), d.tag("a"), d.tag("b")) : text_selection(d.get(), d.tag("a"));
      sel = &tagged;
    }
    String err;
    StateRef s = state_create({.schema = real_schema(), .doc = d.get(), .selection = sel, .plugins = plugins.slice()}, &err);
    if (!s) IW_PANIC("editor: %s", err.c_str());
    return s;
  }
  void type(Str text) {
    for (usize i = 0; i < text.len();) {
      u32 cp;
      u32 n = utf8_decode(text.ptr + i, text.len() - i, &cp);
      Str ch = sub(text, i, n);
      i += n;
      now += 20;
      i32 from = state->selection.from(), to = state->selection.to();
      if (!dispatch_text_input(*this, from, to, ch)) {
        Transaction tr = state->tr();
        tr.insert_text(ch);
        tr.set_meta_ptr(&kMetaUiEvent, "input");
        dispatch(this, tr);
      }
    }
  }
  bool key(Key k, u8 mods = 0) {
    now += 20;
    return dispatch_key_down(*this, KeyEvent{k, mods});
  }
  bool run(const Command& c) {
    ViewLike* self = this;
    DispatchFn d = [self](Transaction& tr) { self->dispatch(self, tr); };
    return run_command(c, *state, &d, this);
  }
  bool can(const Command& c) { return run_command(c, *state, nullptr, this); }
  void select(const Selection& s) {
    Transaction tr = state->tr();
    tr.set_selection(s);
    dispatch(this, tr);
  }
  void caret(i32 pos) { select(text_selection(doc(), pos)); }
  const Node* doc() const { return state->doc.get(); }
  const Selection& sel() const { return state->selection; }
};

// ------------------------------------------------------------------------------------------
// Random valid documents for any schema

struct Rng {
  u64 s;
  u32 next() {
    s = s * 6364136223846793005ull + 1442695040888963407ull;
    return (u32)(s >> 33);
  }
  u32 below(u32 n) { return n ? next() % n : 0; }
  bool chance(u32 percent) { return below(100) < percent; }
};

inline Str random_text(Rng& r) {
  static const Str samples[] = {"ab",     "c d",  "x\U0001F44D\U0001F3FD", "e\u0301f", "word two", " ",  "\u4F60\u597D",
                                "\u05E9\u05DC\u05D5\u05DD", "1.", "**", "\U0001F1FA\U0001F1F8", "q"};
  return samples[r.below(IW_COUNT(samples))];
}

inline MarkSetRef random_marks(Rng& r, const NodeType* parent) {
  const Schema* s = parent->schema;
  MarkSetRef set;
  if (r.chance(55)) return set;
  for (u32 n = 1 + r.below(2); n > 0; n--) {
    const MarkType* t = s->marks[r.below((u32)s->marks.len)];
    if (!parent->allows_mark_type(t) || t->name == "unknown_mark") continue;
    MarkRef m = t->instance ? MarkRef(t->instance) : t->create(attrs(t, "href", "https://x.org").get());
    set = add_to_set(m.get(), set.get());
  }
  return set;
}

inline bool generatable(const NodeType* t) { return !t->has_required_attrs() && !starts_with(t->name, "unknown_"); }

inline NodeRef random_node(Rng& r, const NodeType* type, i32 depth, const NodeType* parent = nullptr);

// Content for type: random edges of its content automaton, preferring to stop when deep.
inline Fragment random_content(Rng& r, const NodeType* type, i32 depth) {
  Array<NodeRef> kids;
  const ContentMatch* match = type->content_match;
  u32 max_kids = depth > 3 ? 2 : 5;
  for (u32 guard = 0; guard < 12; guard++) {
    if (match->valid_end && (kids.len >= max_kids || r.chance(depth > 2 ? 60 : 25))) break;
    Array<const ContentEdge*> options;
    for (const ContentEdge& e : match->edges)
      if (generatable(e.type)) options.push(&e);
    if (!options.len) break;
    const ContentEdge* pick = options[r.below(options.len)];
    if (depth > 3 && !match->valid_end) {
      // Deep: the simplest way to satisfy the expression.
      for (const ContentEdge* e : options)
        if (e->type->is_textblock || e->type->is_leaf) {
          pick = e;
          break;
        }
    }
    NodeRef child = random_node(r, pick->type, depth + 1, type);
    if (!child) break;
    kids.push(move(child));
    match = pick->next;
  }
  Array<const Node*> raw;
  for (const NodeRef& k : kids) raw.push(k.get());
  return Fragment::from_array(raw.slice());
}

inline NodeRef random_node(Rng& r, const NodeType* type, i32 depth, const NodeType* parent) {
  if (type->is_text) {
    // One RNG draw per statement: argument evaluation order differs between ABIs.
    Str text = random_text(r);
    MarkSetRef marks = parent ? random_marks(r, parent) : MarkSetRef();
    return text_node(type->schema, text, marks.get());
  }
  AttrsRef a;
  if (type->name == "heading") a = attrs(type, "level", (i32)(1 + r.below(3)));
  if (type->name == "task_item") a = attrs(type, "checked", r.chance(50));
  if (type->is_leaf) return type->create(a.get());
  Fragment content = random_content(r, type, depth);
  NodeRef n = type->create_checked(a.get(), content);
  if (!n) n = type->create_and_fill(a.get(), &content);
  if (!n) n = type->create_and_fill(a.get());
  return n;
}

inline NodeRef random_doc_for(const Schema* schema, Rng& r) {
  NodeRef d = random_node(r, schema->top_node_type, 0);
  IW_CHECK(d && d->check() == nullptr);
  return d;
}

}  // namespace iw::test_model
