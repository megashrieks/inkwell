#pragma once
// Helpers for the editor state, command, input rule and history tests.
#include "model_builder.h"
#include "model/inputrules.h"
#include "model/keymap.h"
#include "model/serialize.h"
#include "format/json.h"

namespace iw::test_model {

using platform::Key;

// A state over the document's schema. The selection comes from the <a> (and <b>) tags unless given.
inline StateRef make_state(const Node* d, Slice<const PluginRef> plugins = {}, const Selection* sel = nullptr) {
  String err;
  StateRef st = state_create({.schema = d->type->schema, .doc = d, .selection = sel, .plugins = plugins}, &err);
  if (!st) IW_PANIC("state: %s", err.c_str());
  return st;
}
inline StateRef make_state(const Tagged& d, Slice<const PluginRef> plugins = {}, const Selection* sel = nullptr) {
  Selection tagged;
  if (!sel && d.has("a")) {
    tagged = d.has("b") ? text_selection(d.get(), d.tag("a"), d.tag("b")) : text_selection(d.get(), d.tag("a"));
    sel = &tagged;
  }
  return make_state(d.get(), plugins, sel);
}
inline StateRef with_plugin(const Tagged& d, const PluginRef& plugin, const Selection* sel = nullptr) {
  return make_state(d, Slice<const PluginRef>(&plugin, 1), sel);
}

// A multi selection of cursors at tags, the first one primary.
template<typename... N> Selection cursors(const Tagged& d, N... names) {
  const char* list[] = {names...};
  Array<Selection> parts;
  for (const char* n : list) parts.push(text_selection(d.get(), d.tag(n)));
  return multi_selection(parts.slice(), 0);
}

// A view that applies what is dispatched to its own state. With now set, that is the time of every
// transaction it dispatches (the history groups changes by time, so tests control undo events).
struct TestView : ViewLike {
  u64 now = 0;
  explicit TestView(StateRef s) {
    state = move(s);
    dispatch = [](ViewLike* v, Transaction& tr) {
      u64 now = static_cast<TestView*>(v)->now;
      if (now) tr.time = now;
      v->state = v->state->apply(tr);
    };
  }
};

struct ExecResult {
  bool ok;
  StateRef state;
};
// Runs a command (once per cursor unless it is multi), applying what it dispatches.
inline ExecResult exec(const Command& cmd, const StateRef& state, ViewLike* view = nullptr) {
  ExecResult r{false, state};
  StateRef* out = &r.state;
  DispatchFn dispatch = [out](Transaction& tr) { *out = (*out)->apply(tr); };
  r.ok = run_command(cmd, *state, &dispatch, view);
  return r;
}

// The Windows/Linux base keymap, for platform-independent key tests.
inline const Keymap& pc_keys() {
  static Keymap* keys = nullptr;
  if (!keys) {
    keys = heap_new<Keymap>();
    String err;
    if (!keys->build(pc_base_keymap(), &err, false)) IW_PANIC("%s", err.c_str());
  }
  return *keys;
}
inline StateRef press(const StateRef& state, Key key, u8 mods = 0) {
  TestView view(state);
  keymap_handle(pc_keys(), view, KeyEvent{key, mods});
  return view.state;
}
inline StateRef backspace(const StateRef& s) { return press(s, Key::Backspace); }
inline StateRef del(const StateRef& s) { return press(s, Key::Delete); }
inline StateRef enter(const StateRef& s) { return press(s, Key::Enter); }

template<typename... I> void expect_heads(const char* file, int line, const StateRef& s, I... want) {
  i32 expected[] = {(i32)want...};
  const Selection& sel = s->selection;
  bool ok = sel.part_count() == sizeof...(I);
  for (u32 i = 0; ok && i < sel.part_count(); i++) ok = sel.part(i).head() == expected[i];
  if (ok) return;
  String got, w;
  for (u32 i = 0; i < sel.part_count(); i++) got.appendf("%s%d", i ? ", " : "", sel.part(i).head());
  for (u32 i = 0; i < sizeof...(I); i++) w.appendf("%s%d", i ? ", " : "", expected[i]);
  ::iw::test::fail(file, line, "selection heads [%s], want [%s]", got.c_str(), w.c_str());
}
#define EXPECT_HEADS(state, ...) ::iw::test_model::expect_heads(__FILE__, __LINE__, (state), __VA_ARGS__)

// "Node@3": selection kind and from, as in the TS tests' `${sel.constructor.name}@${sel.from}`.
// Custom selections show their type name ("cell@3").
inline String describe(const Selection& sel) {
  static const char* const kinds[] = {"Text", "Node", "All", "Gap", "Multi", "Custom"};
  String s;
  if (sel.is_custom()) s.append(sel.custom_type()->name);
  else s.append(cstr(kinds[(u32)sel.kind()]));
  s.appendf("@%d", sel.from());
  return s;
}
#define EXPECT_SEL(sel, kind, from) EXPECT_EQ(::iw::test_model::describe(sel).str(), cstr(kind "@" #from))

// Every part of the selection is valid for the document: inside it, carets in inline content and
// outside atoms, node selections on selectable nodes outside atoms. Null when valid.
inline const char* selection_problem(const Selection& sel, const Node* doc) {
  if (sel.doc() != doc && !sel.doc()->eq(doc)) return "selection belongs to another document";
  for (u32 i = 0; i < sel.part_count(); i++) {
    const Selection& part = sel.part(i);
    if (part.from() < 0 || part.to() > doc->content_size() || part.from() > part.to()) return "selection out of range";
    if (part.is_text()) {
      const ResolvedPos* ends[2] = {&part.anchor_pos(), &part.head_pos()};
      for (const ResolvedPos* p : ends) {
        if (!p->parent()->inline_content()) return "text caret outside inline content";
        if (atom_depth(*p) >= 0) return "text caret inside an atom";
        i32 offset = p->text_offset();
        if (offset > 0) {
          const Node* t = p->parent()->child(p->index());
          if (t->is_text() && !is_grapheme_boundary(t->text(), (u32)offset)) return "text caret inside a grapheme cluster";
        }
      }
    }
    if (part.is_node()) {
      if (atom_depth(part.from_pos()) >= 0) return "node selection inside an atom";
      if (!part.node()) return "node selection without a node";
    }
    if (part.is_gap() && !gap_valid(part.from_pos())) return "invalid gap cursor";
    if (part.is_custom()) {
      i32 last = 0;
      for (u32 r = 0; r < part.range_count(); r++) {
        SelRange range = part.range(r);
        if (range.from < last || range.from > range.to || range.to > doc->content_size()) return "custom selection ranges out of order";
        last = range.to;
      }
      // The type must build the same selection from its anchor and head.
      Selection again = part.custom_type()->from_positions(doc, part.anchor(), part.head());
      if (!again || !again.eq(part)) return "custom selection not rebuilt by its type";
    }
  }
  return nullptr;
}

}  // namespace iw::test_model
