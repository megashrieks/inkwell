// Toggle blocks and callouts (port of inkwell-ts plugins/toggle-callout, state-level parts).
#include "model/plugins/toggle.h"
#include "format/html.h"
#include "format/markdown_format.h"
#include "model/keymap.h"
#include "model/regex.h"

namespace iw::model {

// ------------------------------------------------------------------------------------------
// Toggle helpers

static bool is_toggle(const Node* node) { return node && node->type->name == Str("toggle"); }
static bool is_summary(const Node* node) { return node && node->type->name == Str("toggle_summary"); }

i32 hidden_toggle_depth(const ResolvedPos& pos) {
  for (i32 d = 1; d <= pos.depth; d++) {
    const Node* node = pos.node(d);
    if (is_toggle(node) && !node->attr("open").truthy() && pos.index(d) >= 1) return d;
  }
  return -1;
}

// Depth of the innermost toggle around pos, or -1.
static i32 toggle_depth(const ResolvedPos& pos) {
  for (i32 d = pos.depth; d > 0; d--)
    if (is_toggle(pos.node(d))) return d;
  return -1;
}

// End of the summary of the toggle at toggle_pos (a caret position).
static i32 summary_end(const Node* doc, i32 toggle_pos) {
  const Node* toggle = doc->node_at(toggle_pos);
  return toggle_pos + 1 + toggle->first_child()->node_size() - 1;
}

// Where a selection end inside a hidden body goes: the summary end, or past the toggle when moving forward.
static i32 escape_hidden(const Node* doc, const ResolvedPos& pos, bool forward) {
  i32 depth = hidden_toggle_depth(pos);
  i32 toggle_pos = pos.before(depth);
  if (forward) {
    Selection next = find_selection_from(resolve(doc, pos.after(depth)), 1, true);
    if (next) return next.head();
  }
  return summary_end(doc, toggle_pos);
}

Selection visible_selection(const EditorState& state, i32 prev_head) {
  const Selection& sel = state.selection;
  const Node* doc = state.doc.get();
  bool head_hidden = hidden_toggle_depth(sel.head_pos()) >= 0;
  bool anchor_hidden = hidden_toggle_depth(sel.anchor_pos()) >= 0;
  if (!head_hidden && !anchor_hidden) return Selection();
  bool forward = sel.head() > prev_head;
  i32 head = head_hidden ? escape_hidden(doc, sel.head_pos(), forward) : sel.head();
  if (sel.is_node() || !sel.head_pos().parent()->inline_content() || anchor_hidden) return text_selection(doc, head);
  return text_selection(doc, sel.anchor(), head);
}

// An open toggle with content as its summary and an empty body paragraph (so the body can be clicked into).
static NodeRef create_toggle(const Schema* schema, const Fragment* content, bool open) {
  const NodeType* toggle = schema->node_type("toggle");
  const NodeType* summary = schema->node_type("toggle_summary");
  const NodeType* para = schema->node_type("paragraph");
  AttrsRef attrs = toggle->with_attr(nullptr, "open", open);
  NodeRef s = summary->create(nullptr, content);
  Fragment kids = Fragment::from_node(s.get());
  if (para) {
    NodeRef p = para->create();
    kids = kids.add_to_end(p.get());
  }
  return toggle->create(attrs.get(), &kids);
}

static bool unwrap_toggle_at(const EditorState& state, const DispatchFn* dispatch, i32 pos) {
  const NodeType* para = state.schema()->node_type("paragraph");
  if (pos < 0) {
    i32 depth = toggle_depth(state.selection.head_pos());
    if (depth < 0) return false;
    pos = state.selection.head_pos().before(depth);
  }
  const Node* node = pos <= state.doc->content_size() ? state.doc->node_at(pos) : nullptr;
  if (!para || !is_toggle(node)) return false;
  ResolvedPos rpos = resolve(state.doc.get(), pos);
  Array<NodeRef> blocks;
  blocks.push(para->create(nullptr, &node->first_child()->content()));
  for (i32 i = 1; i < node->child_count(); i++) blocks.push(NodeRef(node->child(i)));
  Array<const Node*> raw;
  for (const NodeRef& b : blocks) raw.push(b.get());
  Fragment replacement = Fragment::from_array(raw.slice());
  if (!rpos.parent()->can_replace(rpos.index(), rpos.index() + 1, replacement)) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    i32 anchor = state.selection.anchor(), head = state.selection.head();
    i32 end = pos + node->node_size();
    if (!tr.replace_with(pos, end, replacement)) return false;
    // Everything inside shifts left by one (the toggle's opening token is gone).
    auto inside = [&](i32 p) { return p > pos && p < end ? p - 1 : tr.mapping.map(p); };
    ResolvedPos h = resolve(tr.doc.get(), inside(head));
    ResolvedPos a = resolve(tr.doc.get(), inside(anchor));
    tr.set_selection(h.parent()->inline_content() && a.parent()->inline_content() ? text_selection(a, h) : selection_near(h));
    return true;
  });
}

static bool toggle_open_at(const EditorState& state, const DispatchFn* dispatch, i32 pos) {
  if (pos < 0) {
    i32 depth = toggle_depth(state.selection.head_pos());
    if (depth < 0) return false;
    pos = state.selection.head_pos().before(depth);
  }
  const Node* node = pos <= state.doc->content_size() ? state.doc->node_at(pos) : nullptr;
  if (!is_toggle(node)) return false;
  return commit(state, dispatch, [&](Transaction& tr) { return tr.set_node_attribute(pos, "open", !node->attr("open").truthy()); });
}

// ------------------------------------------------------------------------------------------
// Toggle commands

namespace cmd {

bool toggle_open(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  return toggle_open_at(state, dispatch, self.a);
}

bool insert_toggle(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const NodeType* toggle = state.schema()->node_type("toggle");
  const NodeType* summary = state.schema()->node_type("toggle_summary");
  if (!toggle || !summary) return false;
  bool open = self.a != 0;
  const ResolvedPos& from = state.selection.from_pos();
  const Node* parent = from.parent();
  if (from.depth >= 1 && parent->is_textblock() && !parent->type->code) {
    i32 index = from.index(-1);
    if (!from.node(-1)->can_replace_with(index, index + 1, toggle)) return false;
    return commit(state, dispatch, [&](Transaction& tr) {
      i32 start = from.before();
      NodeRef node = create_toggle(state.schema(), &parent->content(), open);
      if (!tr.replace_with(start, start + parent->node_size(), node.get())) return false;
      tr.set_selection(text_selection(tr.doc.get(), start + 2 + from.parent_offset));
      return true;
    });
  }
  return commit(state, dispatch, [&](Transaction& tr) {
    NodeRef node = create_toggle(state.schema(), nullptr, open);
    tr.replace_selection_with(node.get());
    return true;
  });
}

bool unwrap_toggle(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  return unwrap_toggle_at(state, dispatch, self.a);
}

bool enter_in_summary(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  const ResolvedPos& from = sel.from_pos();
  const ResolvedPos& to = sel.to_pos();
  if (!is_summary(from.parent()) || !from.same_parent(to)) return false;
  const NodeType* para = state.schema()->node_type("paragraph");
  if (!para) return false;
  const Node* toggle = from.node(-1);
  i32 toggle_pos = from.before(-1);
  bool open = toggle->attr("open").truthy();
  // An empty toggle (empty summary, no body text) turns back into a paragraph.
  if (!from.parent()->content_size() && toggle->child_count() <= 2 &&
      (toggle->child_count() == 1 || (toggle->child(1)->is_textblock() && !toggle->child(1)->content_size())))
    return unwrap_toggle_at(state, dispatch, toggle_pos);
  // At the summary end with an empty first body block: move into it instead of adding another.
  const Node* first = toggle->child_count() > 1 ? toggle->child(1) : nullptr;
  if (sel.empty() && from.parent_offset == from.parent()->content_size() && first && first->is_textblock() && !first->content_size()) {
    return commit(state, dispatch, [&](Transaction& tr) {
      if (!open) tr.set_node_attribute(toggle_pos, "open", true);
      tr.set_selection(text_selection(tr.doc.get(), from.after() + 1));
      return true;
    });
  }
  return commit(state, dispatch, [&](Transaction& tr) {
    if (!sel.empty()) tr.delete_(from.pos, to.pos);
    i32 caret = from.pos;
    ResolvedPos rcaret = resolve(tr.doc.get(), caret);
    Fragment rest = rcaret.parent()->content().cut(rcaret.parent_offset);
    i32 end = rcaret.end();
    if (end > caret) tr.delete_(caret, end);
    i32 body_start = resolve(tr.doc.get(), caret).after();
    NodeRef p = para->create(nullptr, &rest);
    if (!tr.insert(body_start, p.get())) return false;
    if (!open) tr.set_node_attribute(toggle_pos, "open", true);
    tr.set_selection(text_selection(tr.doc.get(), body_start + 1));
    return true;
  });
}

bool backspace_in_summary(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  const ResolvedPos& head = sel.head_pos();
  if (!sel.empty() || !is_summary(head.parent()) || head.parent_offset != 0) return false;
  return unwrap_toggle_at(state, dispatch, head.before(-1));
}

bool backspace_after_closed_toggle(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  const ResolvedPos& head = sel.head_pos();
  if (!sel.empty() || !head.parent()->is_textblock() || head.parent_offset != 0 || head.depth < 1) return false;
  i32 index = head.index(-1);
  if (index == 0) return false;
  const Node* prev = head.node(-1)->child(index - 1);
  if (!is_toggle(prev) || prev->attr("open").truthy()) return false;
  const Node* summary = prev->first_child();
  const Node* block = head.parent();
  if (!summary->can_replace(summary->child_count(), summary->child_count(), block->content())) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    i32 block_start = head.before();
    i32 end_of_summary = block_start - prev->node_size() + summary->node_size();
    tr.delete_(block_start, block_start + block->node_size());
    if (!tr.insert(end_of_summary, block->content())) return false;
    tr.set_selection(text_selection(tr.doc.get(), end_of_summary));
    return true;
  });
}

bool delete_at_closed_summary_end(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  const ResolvedPos& head = sel.head_pos();
  if (!sel.empty() || !is_summary(head.parent()) || head.parent_offset != head.parent()->content_size()) return false;
  const Node* toggle = head.node(-1);
  if (toggle->attr("open").truthy()) return false;
  i32 after = head.before(-1) + toggle->node_size();
  const Node* next = resolve(state.doc.get(), after).child_after();
  const Node* summary = head.parent();
  if (next && next->is_textblock() && summary->can_replace(summary->child_count(), summary->child_count(), next->content())) {
    return commit(state, dispatch, [&](Transaction& tr) {
      tr.delete_(after, after + next->node_size());
      return tr.insert(head.pos, next->content());
    });
  }
  if (next && node_selectable(next)) {
    return commit(state, dispatch, [&](Transaction& tr) {
      tr.set_selection(node_selection(state.doc.get(), after));
      return true;
    });
  }
  // Swallowed: the hidden body is never pulled up.
  return true;
}

bool toggle_from_summary(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const ResolvedPos& head = state.selection.head_pos();
  if (!is_summary(head.parent())) return false;
  return toggle_open_at(state, dispatch, head.before(-1));
}

}  // namespace cmd

// ">> " at the start of a paragraph.
static bool toggle_rule(const InputRule*, const EditorState& state, Str, const RegexMatch&, i32 start, i32 end, Transaction* out) {
  const NodeType* toggle = state.schema()->node_type("toggle");
  const NodeType* summary = state.schema()->node_type("toggle_summary");
  if (!toggle || !summary) return false;
  ResolvedPos rstart = resolve(state.doc.get(), start);
  if (rstart.parent()->type->name != Str("paragraph") || rstart.depth < 1) return false;
  i32 index = rstart.index(-1);
  if (!rstart.node(-1)->can_replace_with(index, index + 1, toggle)) return false;
  Transaction tr = state.tr();
  tr.delete_(start, end);
  i32 block_start = rstart.before();
  const Node* para = tr.doc->node_at(block_start);
  NodeRef node = create_toggle(state.schema(), &para->content(), true);
  if (!tr.replace_with(block_start, block_start + para->node_size(), node.get())) return false;
  tr.set_selection(text_selection(tr.doc.get(), block_start + 2));
  *out = move(tr);
  return true;
}

static bool toggle_append(const Plugin*, Slice<const Transaction* const> trs, const EditorState& old_state, const EditorState& new_state,
                          Transaction* out) {
  bool any = false;
  for (const Transaction* tr : trs) any = any || tr->doc_changed() || tr->selection_set();
  if (!any) return false;
  Selection fixed = visible_selection(new_state, old_state.selection.head());
  if (!fixed) return false;
  *out = new_state.tr();
  out->set_selection(fixed);
  return true;
}

// HTML: <details data-type="toggle" open><summary>.
static void toggle_dom(const Node* n, format::DomWriter& w) {
  bool open = n->attr("open").truthy();
  w.open("details");
  w.attr("class", "ink-toggle");
  w.attr("data-type", "toggle");
  w.attr("data-open", open ? Str("true") : Str("false"));
  if (open) w.attr("open", "");
  w.hole();
  w.close();
}
static bool toggle_attrs_from_dom(const format::DomNode* el, Str, Array<AttrInit>& out) {
  out.push({"open", Value(el->has_attr("open"))});
  return true;
}
static void toggle_summary_dom(const Node*, format::DomWriter& w) {
  w.open("summary");
  w.attr("class", "ink-toggle-summary");
  w.hole();
  w.close();
}
static const ParseRule kToggleParse[] = {{.tag = "details", .get_attrs = toggle_attrs_from_dom}};
static const ParseRule kToggleSummaryParse[] = {{.tag = "summary"}};

// Markdown: a GitHub style HTML disclosure, the body as markdown between blank lines:
//   <details open>
//   <summary>Summary text</summary>
//
//   body blocks
//
//   </details>
static Str toggle_md_lead(Str line) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  return sub(line, k);
}

// ^ {0,3}<details( open)?>[ \t]*$; open says which.
static bool toggle_md_open(Str line, bool* open) {
  Str s = toggle_md_lead(line);
  if (!starts_with(s, "<details")) return false;
  s = sub(s, 8);
  *open = starts_with(s, " open>");
  if (*open) s = sub(s, 6);
  else if (starts_with(s, ">")) s = sub(s, 1);
  else return false;
  return format::md_blank(s);
}

static bool toggle_md_any(Str line) {
  Str s = toggle_md_lead(line);
  if (!starts_with(s, "<details") || s.len() == 8) return false;
  char c = s[8];
  return c == '>' || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

static bool toggle_md_close(Str line) {
  Str s = toggle_md_lead(line);
  return starts_with(s, "</details>") && format::md_blank(sub(s, 10));
}

static bool toggle_md_summary(Str line, Str* text) {
  Str s = toggle_md_lead(line);
  if (!starts_with(s, "<summary>")) return false;
  usize e = s.len();
  while (e > 0 && (s[e - 1] == ' ' || s[e - 1] == '\t')) e--;
  if (e < 19 || !ends_with(sub(s, 0, e), "</summary>")) return false;
  *text = sub(s, 9, e - 10 - 9);
  return true;
}

static bool toggle_md_start(Str line, format::MdBlockParser&) {
  bool open;
  return toggle_md_open(line, &open);
}

static bool toggle_md_parse(format::MdBlockParser& p, Array<NodeRef>& out) {
  bool open = false;
  toggle_md_open(p.lines[p.pos], &open);
  u32 i = p.pos + 1;
  Str summary_text;
  bool has_summary = i < p.lines.len && toggle_md_summary(p.lines[i], &summary_text);
  if (has_summary) i++;
  Array<Str> body;
  i32 depth = 1;
  for (; i < p.lines.len; i++) {
    Str line = p.lines[i];
    if (toggle_md_any(line)) depth++;
    else if (toggle_md_close(line) && --depth == 0) break;
    body.push(line);
  }
  if (depth) return false;
  p.pos = i + 1;
  Array<NodeRef> inline_content;
  if (has_summary) p.parse_inline(js_trim(summary_text), inline_content);
  NodeRef summary = p.make("toggle_summary", {}, inline_content.slice());
  Array<NodeRef> content;
  if (summary) {
    content.push(move(summary));
    p.parse_blocks(body.slice(), content);
  }
  AttrInit attrs[] = {{"open", Value(open)}};
  NodeRef node = p.make("toggle", {attrs, 1}, content.slice());
  if (!node) return false;
  out.push(move(node));
  return true;
}

static bool toggle_md_write(const Node* node, format::MdWriter& w, const Node*, i32, String& out) {
  static const Str handled[] = {"open"};
  const Value& open = node->attr("open");
  if (!w.defaults_except(node, {handled, 1}) || open.kind != ValueKind::Bool) return false;
  const Node* summary = node->first_child();
  if (!summary || !w.defaults_except(summary, {})) return false;
  out.append(open.b ? Str("<details open>\n<summary>") : Str("<details>\n<summary>"));
  w.inline_content(summary, out, {.hard_break = "<br>"});
  out.append("</summary>");
  for (i32 i = 1; i < node->child_count(); i++) {
    out.append("\n\n");
    w.block(node->child(i), node, i, out);
  }
  out.append("\n\n</details>");
  return true;
}

static bool toggle_md_hint_line(Str line) {
  bool open;
  return toggle_md_open(line, &open);
}
static bool toggle_md_hint(Str text) { return format::md_any_line(text, toggle_md_hint_line); }

static const format::MdNodeSyntax kToggleMdNodes[] = {{"toggle", toggle_md_write}};
static const format::MdBlockRule kToggleMdBlocks[] = {{.name = "toggle", .priority = 30, .start = toggle_md_start, .parse = toggle_md_parse}};
static const format::MdHintFn kToggleMdHints[] = {toggle_md_hint};
static const format::MarkdownContribution kToggleMarkdown = {.nodes = {kToggleMdNodes, 1}, .blocks = {kToggleMdBlocks, 1}, .hints = {kToggleMdHints, 1}};
static const PluginExtension kToggleExtensions[] = {{&format::kMarkdownKey, &kToggleMarkdown}};

PluginRef toggle_plugin(const ToggleOptions& options) {
  static const AttrSpec toggle_attrs[] = {{.name = "open", .default_value = true}};
  static const NodeSpec nodes[] = {
      {.name = "toggle",
       .content = "toggle_summary block*",
       .group = "block",
       .attrs = {toggle_attrs, 1},
       .defining = true,
       .to_dom = toggle_dom,
       .parse_dom = {kToggleParse, 1}},
      {.name = "toggle_summary", .content = "inline*", .defining = true, .to_dom = toggle_summary_dom, .parse_dom = {kToggleSummaryParse, 1}},
  };
  static const Command kBackspace[] = {backspace_in_summary(), backspace_after_closed_toggle()};
  static const KeyBinding keys[] = {
      {"Enter", enter_in_summary()},
      {"Backspace", chain_commands(kBackspace)},
      {"Delete", delete_at_closed_summary_end()},
      {"Mod-Enter", toggle_from_summary()},
  };
  static const NamedCommand commands[] = {{"insertToggle", insert_toggle()}, {"toggleOpen", toggle_open()}, {"unwrapToggle", unwrap_toggle()}};
  PluginRef keymap = keymap_plugin({keys, IW_COUNT(keys)}, {.name = "toggle-keymap", .priority = 105, .edit_only = true});
  PluginSpec spec{.name = "toggle", .plugins = {&keymap, 1}, .commands = {commands, IW_COUNT(commands)}};
  spec.schema.nodes = {nodes, IW_COUNT(nodes)};
  spec.extensions = {kToggleExtensions, 1};
  spec.append_transaction = toggle_append;
  if (options.input_rules) {
    InputRuleRef rules[] = {input_rule(R"re(^\s*>>\s$)re", toggle_rule)};
    contribute_input_rules(spec, {rules, 1});
  }
  return plugin_create(spec);
}

// ------------------------------------------------------------------------------------------
// Callouts

static const Str kCalloutVariants[] = {"info", "warning", "success", "error", "note"};

Str callout_variant(Str name) {
  static const struct {
    Str alias, variant;
  } kAliases[] = {
      {"info", "info"},       {"important", "info"}, {"information", "info"}, {"warning", "warning"}, {"warn", "warning"},
      {"attention", "warning"}, {"success", "success"}, {"tip", "success"},   {"hint", "success"},    {"check", "success"},
      {"done", "success"},    {"error", "error"},    {"danger", "error"},     {"caution", "error"},   {"bug", "error"},
      {"failure", "error"},   {"note", "note"},      {"quote", "note"},
  };
  Str trimmed = js_trim(name);
  if (!trimmed.len() || trimmed.len() > 32) return Str();
  char lower[32];
  for (usize i = 0; i < trimmed.len(); i++) lower[i] = trimmed[i] >= 'A' && trimmed[i] <= 'Z' ? (char)(trimmed[i] + 32) : trimmed[i];
  Str key(lower, trimmed.len());
  for (const auto& a : kAliases)
    if (a.alias == key) return a.variant;
  return Str();
}

static i32 callout_depth(const ResolvedPos& pos, const NodeType* type) {
  for (i32 d = pos.depth; d > 0; d--)
    if (pos.node(d)->type == type) return d;
  return -1;
}

static Value str_or_null(Str s) { return s.len() ? Value::string(s) : Value(); }

namespace cmd {

bool set_callout(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const NodeType* type = state.schema()->node_type("callout");
  if (!type) return false;
  Str variant = callout_variant(self.p ? cstr((const char*)self.p) : Str());
  if (!variant.len()) variant = "info";
  const char* icon = (const char*)self.q;
  const ResolvedPos& from = state.selection.from_pos();
  i32 depth = callout_depth(from, type);
  if (depth > 0) {
    return commit(state, dispatch, [&](Transaction& tr) {
      i32 pos = from.before(depth);
      if (!tr.set_node_attribute(pos, "variant", Value::string(variant))) return false;
      if (icon) tr.set_node_attribute(pos, "icon", str_or_null(cstr(icon)));
      return true;
    });
  }
  AttrInit init[] = {{"variant", Value::string(variant)}, {"icon", str_or_null(icon ? cstr(icon) : Str())}};
  const char* err = nullptr;
  AttrsRef attrs = type->compute_attrs({init, 2}, &err);
  NodeRange range;
  Array<Wrapper> wrapping;
  if (err || !block_range(from, state.selection.to_pos(), &range) || !find_wrapping(range, type, attrs.get(), wrapping)) return false;
  return commit(state, dispatch, [&](Transaction& tr) { return tr.wrap(range, wrapping.slice()); });
}

bool unset_callout(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const NodeType* type = state.schema()->node_type("callout");
  if (!type) return false;
  const ResolvedPos& from = state.selection.from_pos();
  i32 depth = callout_depth(from, type);
  if (depth < 0) return false;
  NodeRange range;
  range.from = resolve(state.doc.get(), from.start(depth));
  range.to = resolve(state.doc.get(), from.end(depth));
  range.depth = depth;
  i32 target;
  if (!lift_target(range, &target)) return false;
  return commit(state, dispatch, [&](Transaction& tr) { return tr.lift(range, target); });
}

bool cycle_callout(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  i32 pos = self.a;
  const Node* node = pos >= 0 && pos <= state.doc->content_size() ? state.doc->node_at(pos) : nullptr;
  if (!node || node->type->name != Str("callout")) return false;
  i32 index = -1;
  Str current = node->attr("variant").str();
  for (i32 i = 0; i < (i32)IW_COUNT(kCalloutVariants); i++)
    if (node->attr("variant").is_string() && kCalloutVariants[i] == current) index = i;
  i32 n = (i32)IW_COUNT(kCalloutVariants);
  Str next = kCalloutVariants[((index + self.b) % n + n) % n];
  return commit(state, dispatch, [&](Transaction& tr) { return tr.set_node_attribute(pos, "variant", Value::string(next)); });
}

}  // namespace cmd

// Wraps the textblock at start (after deleting the match) in a callout of the matched variant.
static bool wrap_in_callout(const EditorState& state, Str variant, i32 start, i32 end, Transaction* out) {
  const NodeType* type = state.schema()->node_type("callout");
  if (!type || !variant.len()) return false;
  AttrsRef attrs = type->with_attr(nullptr, "variant", Value::string(variant));
  if (!attrs) return false;
  Transaction tr = state.tr();
  tr.delete_(start, end);
  ResolvedPos p = resolve(tr.doc.get(), start);
  NodeRange range;
  Array<Wrapper> wrapping;
  if (!block_range(p, p, &range) || !find_wrapping(range, type, attrs.get(), wrapping)) return false;
  if (!tr.wrap(range, wrapping.slice())) return false;
  *out = move(tr);
  return true;
}

// ":::info " (and ">[!note] " typed in one go) at the start of a paragraph.
static bool callout_fence_rule(const InputRule*, const EditorState& state, Str text, const RegexMatch& m, i32 start, i32 end, Transaction* out) {
  return wrap_in_callout(state, callout_variant(m.group(text, 1)), start, end, out);
}

// "[!note] " at the start of the first paragraph of a blockquote (GitHub alerts): the quote becomes a callout.
static bool alert_in_quote_rule(const InputRule*, const EditorState& state, Str text, const RegexMatch& m, i32 start, i32 end, Transaction* out) {
  const NodeType* type = state.schema()->node_type("callout");
  Str variant = callout_variant(m.group(text, 1));
  if (!type || !variant.len()) return false;
  ResolvedPos rstart = resolve(state.doc.get(), start);
  if (rstart.depth < 2 || rstart.index(-1) != 0) return false;
  if (rstart.node(-1)->type->name != Str("blockquote")) return false;
  i32 quote_pos = rstart.before(-1);
  ResolvedPos quote = resolve(state.doc.get(), quote_pos);
  if (!quote.parent()->can_replace_with(quote.index(), quote.index() + 1, type)) return false;
  AttrsRef attrs = type->with_attr(nullptr, "variant", Value::string(variant));
  if (!attrs) return false;
  Transaction tr = state.tr();
  tr.delete_(start, end);
  if (!tr.set_node_markup(quote_pos, type, attrs.get())) return false;
  *out = move(tr);
  return true;
}

namespace {

struct CalloutData {
  OwnedRules rules;
  AttrSpec attrs[2];
  NodeSpec nodes[1];
};

}  // namespace

// HTML: <aside class="ink-callout" data-callout data-variant data-icon>; GitHub's rendered alerts
// (<div class="markdown-alert markdown-alert-note">) parse too.
static void callout_dom(const Node* n, format::DomWriter& w) {
  String variant;
  format::value_text(variant, n->attr("variant"));
  w.open("aside");
  w.attr("class", "ink-callout");
  w.attr("data-callout", variant.str());
  w.attr("data-variant", variant.str());
  if (n->attr("icon").truthy()) w.attr_value("data-icon", n->attr("icon"));
  w.hole();
  w.close();
}
static bool callout_attrs_from_dom(const format::DomNode* el, Str, Array<AttrInit>& out) {
  Str variant = callout_variant(el->attr_or("data-callout"));
  if (variant.len()) out.push({"variant", Value::string(variant)});
  Str icon = el->attr_or("data-icon");
  out.push({"icon", icon.len() ? Value::string(icon) : Value()});
  return true;
}
static bool callout_alert_attrs(const format::DomNode* el, Str, Array<AttrInit>& out) {
  Str cls = el->attr_or("class");
  isize at = find(cls, "markdown-alert-");
  if (at >= 0) {
    usize i = (usize)at + 15, j = i;
    while (j < cls.len() && (cls[j] == '_' || (cls[j] >= '0' && cls[j] <= '9') || ((cls[j] | 32) >= 'a' && (cls[j] | 32) <= 'z'))) j++;
    Str variant = callout_variant(sub(cls, i, j - i));
    if (variant.len()) out.push({"variant", Value::string(variant)});
  }
  return true;
}
static const ParseRule kCalloutParse[] = {{.tag = "div[data-callout], aside[data-callout]", .get_attrs = callout_attrs_from_dom},
                                          {.tag = "div.markdown-alert", .get_attrs = callout_alert_attrs}};

// Markdown: a GitHub alert, "> [!note]" then the body quoted; an icon goes in {icon=...} after it.
// ^ {0,3}> ?\[!(\w+)\][ \t]*(\{.*\})?[ \t]*$
static bool callout_md_alert(Str line, Str* name, Str* attrs) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  if (k >= line.len() || line[k] != '>') return false;
  k++;
  if (k < line.len() && line[k] == ' ') k++;
  if (!starts_with(sub(line, k), "[!")) return false;
  k += 2;
  usize s = k;
  while (k < line.len() && (line[k] == '_' || (line[k] >= '0' && line[k] <= '9') || ((line[k] | 32) >= 'a' && (line[k] | 32) <= 'z'))) k++;
  if (k == s || k >= line.len() || line[k] != ']') return false;
  *name = sub(line, s, k - s);
  k++;
  while (k < line.len() && (line[k] == ' ' || line[k] == '\t')) k++;
  usize e = line.len();
  while (e > k && (line[e - 1] == ' ' || line[e - 1] == '\t')) e--;
  *attrs = sub(line, k, e - k);
  return !attrs->len() || (attrs->len() >= 2 && (*attrs)[0] == '{' && (*attrs)[attrs->len() - 1] == '}');
}

static bool callout_md_start(Str line, format::MdBlockParser&) {
  Str name, attrs;
  return callout_md_alert(line, &name, &attrs);
}

static bool callout_md_parse(format::MdBlockParser& p, Array<NodeRef>& out) {
  Str name, braces;
  callout_md_alert(p.lines[p.pos], &name, &braces);
  Value icon;
  if (braces.len()) {
    format::MdAttrBlock block;
    if (!format::md_attr_block(braces, 0, &block) || block.end != braces.len()) return false;
    if (const format::MdAttr* a = block.find("icon")) icon = a->value;
  }
  p.pos++;
  Array<Str> inner;
  bool lazy = false;
  while (p.pos < p.lines.len) {
    Str line = p.lines[p.pos];
    usize k = 0;
    while (k < line.len() && k < 3 && line[k] == ' ') k++;
    if (k < line.len() && line[k] == '>') {
      Str rest = sub(line, k + 1);
      if (rest.len() && rest[0] == ' ') rest = sub(rest, 1);
      inner.push(rest);
      lazy = !format::md_blank(rest);
    } else if (lazy && !format::md_blank(line) && !p.interrupts(line)) {
      inner.push(line);
    } else {
      break;
    }
    p.pos++;
  }
  Array<NodeRef> content;
  p.parse_blocks(inner.slice(), content);
  Str variant = callout_variant(name);
  AttrInit attrs[] = {{"icon", move(icon)}, {"variant", Value::string(variant)}};
  NodeRef node = p.make("callout", {attrs, variant.len() ? 2u : 1u}, content.slice());
  if (!node) return false;
  out.push(move(node));
  return true;
}

static bool callout_md_write(const Node* node, format::MdWriter& w, const Node*, i32, String& out) {
  const Value& v = node->attr("variant");
  const Value& icon = node->attr("icon");
  static const Str handled[] = {"variant", "icon"};
  if (!v.is_string() || callout_variant(v.str()) != v.str() || !w.defaults_except(node, {handled, 2})) return false;
  if (!icon.is_null() && (!icon.is_string() || !icon.str().len() || find(icon.str(), '\n') >= 0 || find(icon.str(), '\r') >= 0)) return false;
  out.append("> [!");
  out.append(v.str());
  out.append(']');
  if (!icon.is_null()) {
    out.append(' ');
    format::MdAttr a[] = {{"icon", icon}};
    format::MdWriter::attrs({a, 1}, Str(), out);
  }
  String body;
  w.blocks(node, body);
  Str b = body.str();
  for (usize i = 0;;) {
    isize nl = find(b, '\n', i);
    usize end = nl < 0 ? b.len() : (usize)nl;
    out.append(end > i ? Str("\n> ") : Str("\n>"));
    out.append(sub(b, i, end - i));
    if (nl < 0) return true;
    i = end + 1;
  }
}

// [ that would read as an alert marker: \[(?=!\w+\])
static usize callout_md_escape(Str text, usize i, const void*) {
  if (text[i] != '[' || i + 1 >= text.len() || text[i + 1] != '!') return 0;
  usize k = i + 2, s = k;
  while (k < text.len() && (text[k] == '_' || (text[k] >= '0' && text[k] <= '9') || ((text[k] | 32) >= 'a' && (text[k] | 32) <= 'z'))) k++;
  return k > s && k < text.len() && text[k] == ']' ? 1 : 0;
}

static bool callout_md_hint_line(Str line) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  if (k >= line.len() || line[k] != '>') return false;
  k++;
  if (k < line.len() && line[k] == ' ') k++;
  return callout_md_escape(line, k, nullptr) == 1;
}
static bool callout_md_hint(Str text) { return format::md_any_line(text, callout_md_hint_line); }

static const format::MdNodeSyntax kCalloutMdNodes[] = {{"callout", callout_md_write}};
static const format::MdBlockRule kCalloutMdBlocks[] = {{.name = "callout", .priority = 12, .start = callout_md_start, .parse = callout_md_parse}};
static const format::MdHintFn kCalloutMdHints[] = {callout_md_hint};
static const format::MarkdownContribution kCalloutMarkdown = {
    .nodes = {kCalloutMdNodes, 1}, .blocks = {kCalloutMdBlocks, 1}, .escape = callout_md_escape, .hints = {kCalloutMdHints, 1}};
static const PluginExtension kCalloutExtensions[] = {{&format::kMarkdownKey, &kCalloutMarkdown}};

PluginRef callout_plugin(const CalloutOptions& options) {
  CalloutData* data = heap_new<CalloutData>();
  Str fallback = callout_variant(cstr(options.default_variant));
  data->attrs[0] = {.name = "variant", .default_value = Value::string(fallback.len() ? fallback : Str("info"))};
  data->attrs[1] = {.name = "icon", .default_value = Value()};
  data->nodes[0] = {.name = "callout",
                    .content = "block+",
                    .group = "block",
                    .attrs = {data->attrs, 2},
                    .defining = true,
                    .to_dom = callout_dom,
                    .parse_dom = {kCalloutParse, IW_COUNT(kCalloutParse)}};
  static const NamedCommand commands[] = {{"setCallout", set_callout()}, {"unsetCallout", unset_callout()}};
  PluginSpec spec{.name = "callout", .commands = {commands, IW_COUNT(commands)}};
  spec.schema.nodes = {data->nodes, 1};
  spec.extensions = {kCalloutExtensions, 1};
  if (options.input_rules) {
    InputRuleRef rules[] = {
        input_rule(R"re(^\s*:::(\w+)\s$)re", callout_fence_rule),
        input_rule(R"re(^\[!(\w+)\]\s$)re", alert_in_quote_rule),
        input_rule(R"re(^\s*>\s?\[!(\w+)\]\s$)re", callout_fence_rule),
    };
    data->rules.contribute(spec, {rules, IW_COUNT(rules)});
  }
  spec.data = data;
  spec.destroy_data = [](void* d) { heap_delete((CalloutData*)d); };
  return plugin_create(spec);
}

PluginRef toggle_callout_plugin(const ToggleCalloutOptions& options) {
  PluginRef plugins[2];
  u32 n = 0;
  if (options.toggle) plugins[n++] = toggle_plugin(options.toggle_options);
  if (options.callout) plugins[n++] = callout_plugin(options.callout_options);
  return plugin_create({.name = "toggleCallout", .plugins = {plugins, n}});
}

}  // namespace iw::model
