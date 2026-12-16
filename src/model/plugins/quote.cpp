// Blockquotes and horizontal rules (port of inkwell-ts plugins/quote-divider).
#include "model/plugins/quote.h"
#include "format/html.h"
#include "format/markdown_format.h"
#include "model/keymap.h"

namespace iw::model {

// ------------------------------------------------------------------------------------------
// Blockquote

bool is_blockquote_pair(const Node* before, const Node*) { return before->type->name == "blockquote"; }

static bool is_type(const Node* node, const void* type) { return node->type == type; }

namespace cmd {

bool toggle_blockquote_inner(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const NodeType* type = state.schema()->node_type("blockquote");
  if (!type) return false;
  const ResolvedPos& from = state.selection.from_pos();
  bool in_quote = false;
  for (i32 d = from.depth; d > 0 && !in_quote; d--) in_quote = from.node(d)->type == type;
  if (in_quote) {
    NodeRange range;
    i32 target;
    if (!block_range(from, state.selection.to_pos(), &range, is_type, type) || !lift_target(range, &target)) return false;
    return commit(state, dispatch, [&](Transaction& tr) { return tr.lift(range, target); });
  }
  return model::wrap_in(type)(state, dispatch, view);
}

}  // namespace cmd

static void blockquote_dom(const Node*, format::DomWriter& w) {
  w.open("blockquote");
  w.attr("class", "ink-blockquote");
  w.hole();
  w.close();
}
static const ParseRule kBlockquoteParse[] = {{.tag = "blockquote"}};

// Markdown: "> " on every line, lazy continuation lines accepted when reading.
static bool blockquote_md_quote(Str line, usize* after) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  if (k >= line.len() || line[k] != '>') return false;
  *after = k + 1;
  return true;
}

static bool blockquote_md_start(Str line, format::MdBlockParser&) {
  usize after;
  return blockquote_md_quote(line, &after);
}

static bool blockquote_md_parse(format::MdBlockParser& p, Array<NodeRef>& out) {
  Array<Str> inner;
  bool lazy = false;
  while (p.pos < p.lines.len) {
    Str line = p.lines[p.pos];
    usize after;
    if (blockquote_md_quote(line, &after)) {
      Str rest = sub(line, after);
      if (rest.len() && rest[0] == ' ') {
        rest = sub(rest, 1);
      } else if (rest.len() && rest[0] == '\t') {
        String two("  ");
        two.append(sub(rest, 1));
        rest = p.keep(two.str());
      }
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
  NodeRef node = p.make("blockquote", {}, content.slice());
  if (!node) return false;
  out.push(move(node));
  return true;
}

static bool blockquote_md_write(const Node* node, format::MdWriter& w, const Node*, i32, String& out) {
  if (!w.defaults_except(node, {})) return false;
  String body;
  w.blocks(node, body);
  Str b = body.str();
  for (usize start = 0;;) {
    isize nl = find(b, '\n', start);
    usize end = nl < 0 ? b.len() : (usize)nl;
    if (start) out.append('\n');
    if (end > start) {
      out.append("> ");
      out.append(sub(b, start, end - start));
    } else {
      out.append('>');
    }
    if (nl < 0) return true;
    start = end + 1;
  }
}

static bool blockquote_md_hint_line(Str line) {
  usize after;
  return blockquote_md_quote(line, &after) && after < line.len() && line[after] == ' ';
}
static bool blockquote_md_hint(Str text) { return format::md_any_line(text, blockquote_md_hint_line); }

static const format::MdNodeSyntax kBlockquoteMdNodes[] = {{"blockquote", blockquote_md_write}};
static const format::MdBlockRule kBlockquoteMdBlocks[] = {{.name = "blockquote", .priority = 10, .start = blockquote_md_start, .parse = blockquote_md_parse}};
static const format::MdHintFn kBlockquoteMdHints[] = {blockquote_md_hint};
static const format::MarkdownContribution kBlockquoteMarkdown = {
    .nodes = {kBlockquoteMdNodes, 1}, .blocks = {kBlockquoteMdBlocks, 1}, .hints = {kBlockquoteMdHints, 1}};
static const PluginExtension kBlockquoteExtensions[] = {{&format::kMarkdownKey, &kBlockquoteMarkdown}};

PluginRef blockquote_plugin() {
  static const NodeSpec nodes[] = {
      {.name = "blockquote", .content = "block+", .group = "block", .defining = true, .to_dom = blockquote_dom, .parse_dom = {kBlockquoteParse, 1}}};
  static const KeyBinding keys[] = {{"Mod-Shift-b", toggle_blockquote()}};
  static const NamedCommand commands[] = {{"toggleBlockquote", toggle_blockquote()}};
  PluginRef keymap = keymap_plugin({keys, 1}, {.name = "blockquote-keymap", .priority = 105, .edit_only = true});
  PluginSpec spec{.name = "blockquote", .plugins = {&keymap, 1}, .commands = {commands, 1}};
  spec.schema.nodes = {nodes, 1};
  spec.extensions = {kBlockquoteExtensions, 1};
  InputRuleRef rules[] = {wrapping_input_rule(R"re(^\s*>\s$)re", "blockquote")};
  contribute_input_rules(spec, {rules, 1});
  return plugin_create(spec);
}

// ------------------------------------------------------------------------------------------
// Horizontal rule

static bool can_insert_before(const ResolvedPos& pos, const NodeType* type) {
  i32 index = pos.index(-1);
  return pos.node(-1)->can_replace_with(index, index, type);
}

namespace cmd {

bool insert_horizontal_rule(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const NodeType* type = state.schema()->node_type("horizontal_rule");
  if (!type) return false;
  const Selection& sel = state.selection;
  NodeRef rule = type->create();
  const ResolvedPos& sfrom = sel.from_pos();
  if (sel.is_text() && sfrom.parent()->is_textblock() && !sfrom.parent()->type->code && sfrom.same_parent(sel.to_pos())) {
    Transaction tr = state.tr();
    tr.delete_selection();
    ResolvedPos pos = resolve(tr.doc.get(), tr.mapping.map(sel.from()));
    if (pos.depth < 1 || !can_insert_before(pos, type)) return false;
    if (!dispatch && !state.config->has_guard()) return true;
    const Node* parent = pos.parent();
    if (pos.parent_offset == 0) {
      tr.insert(pos.before(), rule.get());
    } else if (pos.parent_offset == parent->content_size()) {
      i32 after = pos.after();
      const NodeType* para = state.schema()->node_type("paragraph");
      const Node* next = resolve(tr.doc.get(), after).child_after();
      tr.insert(after, rule.get());
      if (next && next->is_textblock() && !next->type->code) {
        tr.set_selection(text_selection(tr.doc.get(), after + rule->node_size() + 1));
      } else if (para) {
        NodeRef p = para->create();
        tr.insert(after + rule->node_size(), p.get());
        tr.set_selection(text_selection(tr.doc.get(), after + rule->node_size() + 1));
      }
    } else {
      tr.split(pos.pos);
      tr.insert(pos.pos + 1, rule.get());
      tr.set_selection(text_selection(tr.doc.get(), pos.pos + 1 + rule->node_size() + 1));
    }
    return commit_built(state, dispatch, tr);
  }
  return commit(state, dispatch, [&](Transaction& tr) {
    tr.replace_selection_with(rule.get());
    return true;
  });
}

}  // namespace cmd

static void rule_text(const Node*, String& out) { out.append("---"); }

// "---", "*** " or "___ " at the start of a paragraph: a rule before it, the caret stays in the paragraph.
static bool rule_rule(const InputRule*, const EditorState& state, Str, const RegexMatch&, i32 start, i32 end, Transaction* out) {
  const NodeType* type = state.schema()->node_type("horizontal_rule");
  if (!type) return false;
  ResolvedPos rstart = resolve(state.doc.get(), start);
  if (rstart.depth < 1 || rstart.parent()->type->name != "paragraph" || !can_insert_before(rstart, type)) return false;
  Transaction tr = state.tr();
  tr.delete_(start, end);
  NodeRef rule = type->create();
  tr.insert(rstart.before(), rule.get());
  *out = move(tr);
  return true;
}

static void horizontal_rule_dom(const Node*, format::DomWriter& w) {
  w.open("hr");
  w.attr("class", "ink-horizontal-rule");
  w.close();
}
static const ParseRule kHorizontalRuleParse[] = {{.tag = "hr"}};

// Markdown: ---, also *** and ___ when reading: ^ {0,3}([-*_])(?:[ \t]*\1){2,}[ \t]*$
static bool horizontal_rule_md_start(Str line, format::MdBlockParser&) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  if (k >= line.len() || (line[k] != '-' && line[k] != '*' && line[k] != '_')) return false;
  char c = line[k];
  u32 count = 0;
  for (; k < line.len(); k++) {
    if (line[k] == c) count++;
    else if (line[k] != ' ' && line[k] != '\t') return false;
  }
  return count >= 3;
}

static bool horizontal_rule_md_parse(format::MdBlockParser& p, Array<NodeRef>& out) {
  p.pos++;
  NodeRef node = p.make("horizontal_rule");
  if (!node) return false;
  out.push(move(node));
  return true;
}

static bool horizontal_rule_md_write(const Node*, format::MdWriter&, const Node*, i32, String& out) {
  out.append("---");
  return true;
}

static const format::MdNodeSyntax kHorizontalRuleMdNodes[] = {{"horizontal_rule", horizontal_rule_md_write}};
static const format::MdBlockRule kHorizontalRuleMdBlocks[] = {
    {.name = "horizontal_rule", .priority = 40, .start = horizontal_rule_md_start, .parse = horizontal_rule_md_parse}};
static const format::MarkdownContribution kHorizontalRuleMarkdown = {.nodes = {kHorizontalRuleMdNodes, 1}, .blocks = {kHorizontalRuleMdBlocks, 1}};
static const PluginExtension kHorizontalRuleExtensions[] = {{&format::kMarkdownKey, &kHorizontalRuleMarkdown}};

PluginRef horizontal_rule_plugin() {
  static const NodeSpec nodes[] = {{.name = "horizontal_rule",
                                    .group = "block",
                                    .atomic = true,
                                    .selectable = true,
                                    .draggable = true,
                                    .to_text = rule_text,
                                    .to_dom = horizontal_rule_dom,
                                    .parse_dom = {kHorizontalRuleParse, 1}}};
  static const NamedCommand commands[] = {{"insertHorizontalRule", insert_horizontal_rule()}};
  PluginSpec spec{.name = "horizontalRule", .commands = {commands, 1}};
  spec.schema.nodes = {nodes, 1};
  spec.extensions = {kHorizontalRuleExtensions, 1};
  InputRuleRef rules[] = {input_rule(R"re(^(?:---|\*\*\*\s|___\s)$)re", rule_rule)};
  contribute_input_rules(spec, {rules, 1});
  return plugin_create(spec);
}

PluginRef quote_divider_plugin(const QuoteDividerOptions& options) {
  PluginRef plugins[2];
  u32 n = 0;
  if (options.blockquote) plugins[n++] = blockquote_plugin();
  if (options.horizontal_rule) plugins[n++] = horizontal_rule_plugin();
  return plugin_create({.name = "quoteDivider", .plugins = {plugins, n}});
}

}  // namespace iw::model
