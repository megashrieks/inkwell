// Code blocks (port of inkwell-ts plugins/code-block, state-level parts).
#include "model/plugins/code.h"
#include "format/html.h"
#include "format/markdown_format.h"
#include "model/keymap.h"

namespace iw::model {

// ------------------------------------------------------------------------------------------
// Languages

String normalize_language(Str name) {
  static const struct {
    Str alias, id;
  } kAliases[] = {
      {"js", "javascript"}, {"jsx", "javascript"}, {"mjs", "javascript"}, {"cjs", "javascript"}, {"node", "javascript"},
      {"ts", "typescript"}, {"mts", "typescript"}, {"jsonc", "json"},     {"json5", "json"},     {"scss", "css"},
      {"less", "css"},      {"htm", "html"},       {"vue", "html"},       {"svelte", "html"},    {"svg", "xml"},
      {"xhtml", "xml"},     {"py", "python"},      {"python3", "python"}, {"sh", "bash"},        {"shell", "bash"},
      {"zsh", "bash"},      {"console", "bash"},   {"text", "plain"},     {"txt", "plain"},      {"plaintext", "plain"},
  };
  if (!name.len()) return String(Str("plain"));
  String lower;
  for (char c : js_trim(name)) lower.append(c >= 'A' && c <= 'Z' ? (char)(c + 32) : c);
  for (const auto& a : kAliases)
    if (a.alias == lower.str()) return String(a.id);
  return lower;
}

Value language_attr(Str language) {
  if (!language.len()) return Value();
  String id = normalize_language(language);
  return id.str() == Str("plain") ? Value() : Value::string(id.str());
}

bool in_code(const EditorState& state) {
  const ResolvedPos& head = state.selection.head_pos();
  return head.parent()->type->code && head.same_parent(state.selection.anchor_pos());
}

// ------------------------------------------------------------------------------------------
// Helpers

static Str param(const Command& self, Str fallback = Str()) { return self.p ? cstr((const char*)self.p) : fallback; }

// The start of the line containing offset (just after the previous newline).
static i32 line_start(Str text, i32 offset) {
  for (i32 i = offset; i > 0; i--)
    if (text[(usize)i - 1] == '\n') return i;
  return 0;
}

static AttrsRef code_attrs(const NodeType* type, Str language, bool* ok) {
  AttrInit init[] = {{"language", language_attr(language)}};
  const char* err = nullptr;
  AttrsRef attrs = type->compute_attrs({init, 1}, &err);
  *ok = err == nullptr;
  return attrs;
}

// The code lines the selection touches: their start offsets in the block text.
struct CodeLines {
  i32 start = 0;  // position of the block's content
  Array<i32> lines;
  String text;
};

static bool selected_lines(const EditorState& state, CodeLines* out) {
  if (!in_code(state)) return false;
  const ResolvedPos& from = state.selection.from_pos();
  const ResolvedPos& to = state.selection.to_pos();
  out->text = from.parent()->text_content();
  Str text = out->text.str();
  i32 pos = line_start(text, from.parent_offset);
  for (;;) {
    out->lines.push(pos);
    isize nl = find(text, '\n', (usize)pos);
    if (nl < 0 || nl >= to.parent_offset) break;
    pos = (i32)nl + 1;
  }
  out->start = from.start();
  return true;
}

// ------------------------------------------------------------------------------------------
// Commands

namespace cmd {

bool set_code_block(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const NodeType* type = state.schema()->node_type("code_block");
  if (!type) return false;
  bool ok;
  AttrsRef attrs = code_attrs(type, param(self), &ok);
  if (!ok) return false;
  const Selection& sel = state.selection;
  NodeRange range;
  if (block_range(sel.from_pos(), sel.to_pos(), &range) && range.end_index() - range.start_index() > 1 && range.parent()->child_count()) {
    String text;
    for (i32 i = range.start_index(); i < range.end_index(); i++) {
      const Node* child = range.parent()->child(i);
      if (!child->is_textblock()) return model::set_block_type(type, attrs.get())(state, dispatch, view);
      if (i > range.start_index()) text.append('\n');
      child->append_text_content(text);
    }
    if (!range.parent()->can_replace_with(range.start_index(), range.end_index(), type)) return false;
    return commit(state, dispatch, [&](Transaction& tr) {
      Fragment content;
      if (text.len()) {
        NodeRef t = text_node(state.schema(), text.str());
        content = Fragment::from_node(t.get());
      }
      NodeRef block = type->create(attrs.get(), &content);
      if (!tr.replace_with(range.start(), range.end(), block.get())) return false;
      tr.set_selection(text_selection(tr.doc.get(), range.start() + 1, range.start() + 1 + (i32)text.len()));
      return true;
    });
  }
  return model::set_block_type(type, attrs.get())(state, dispatch, view);
}

bool toggle_code_block(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const NodeType* type = state.schema()->node_type("code_block");
  const NodeType* para = state.schema()->node_type("paragraph");
  if (!type || !para) return false;
  const ResolvedPos& from = state.selection.from_pos();
  if (from.parent()->type != type) return set_code_block(self, state, dispatch, view);
  return commit(state, dispatch, [&](Transaction& tr) {
    const Node* block = from.parent();
    i32 start = from.before();
    String text = block->text_content();
    Array<Str> lines;
    Str rest = text.str();
    for (;;) {
      isize nl = find(rest, '\n');
      if (nl < 0) break;
      lines.push(sub(rest, 0, (usize)nl));
      rest = sub(rest, (usize)nl + 1);
    }
    lines.push(rest);
    Array<NodeRef> paras;
    Array<const Node*> raw;
    for (Str line : lines) {
      Fragment content;
      if (line.len()) {
        NodeRef t = text_node(state.schema(), line);
        content = Fragment::from_node(t.get());
      }
      paras.push(para->create(nullptr, &content));
      raw.push(paras.last().get());
    }
    if (!tr.replace_with(start, start + block->node_size(), Fragment::from_array(raw.slice()))) return false;
    // The caret stays on the same line and column.
    i32 offset = from.parent_offset, pos = start + 1, seen = 0;
    for (Str line : lines) {
      if (offset <= seen + (i32)line.len()) {
        pos += offset - seen;
        break;
      }
      seen += (i32)line.len() + 1;
      pos += (i32)line.len() + 2;
    }
    tr.set_selection(text_selection(tr.doc.get(), min(pos, tr.doc->content_size())));
    return true;
  });
}

bool set_code_language(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  return model::set_code_language(state, dispatch, param(self));
}

bool code_newline(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  if (!in_code(state)) return false;
  Str unit = param(self, "  ");
  return commit(state, dispatch, [&](Transaction& tr) {
    const Selection& sel = state.selection;
    const ResolvedPos& from = sel.from_pos();
    String block_text = from.parent()->text_content();
    Str text = block_text.str();
    i32 off = from.parent_offset;
    Str head = sub(text, (usize)line_start(text, off), (usize)(off - line_start(text, off)));
    usize lead_len = 0;
    while (lead_len < head.len() && (head[lead_len] == ' ' || head[lead_len] == '\t')) lead_len++;
    Str lead = sub(head, 0, lead_len);
    Str trimmed = js_trim_end(head);
    char last = trimmed.len() ? trimmed[trimmed.len() - 1] : 0;
    i32 to_off = sel.to_pos().parent_offset;
    char next = to_off < (i32)text.len() ? text[(usize)to_off] : 0;
    bool python = normalize_language(from.parent()->attr("language").str()).str() == Str("python");
    char closer = last == '{' ? '}' : last == '[' ? ']' : last == '(' ? ')' : 0;
    String insert("\n");
    insert.append(lead);
    i32 caret = (i32)insert.len();
    if (closer) {
      insert.append(unit);
      caret = (i32)insert.len();
      if (next == closer) {
        insert.append('\n');
        insert.append(lead);
      }
    } else if (python && last == ':') {
      insert.append(unit);
      caret = (i32)insert.len();
    }
    tr.insert_text(insert.str(), sel.from(), sel.to());
    tr.set_selection(text_selection(tr.doc.get(), sel.from() + caret));
    return true;
  });
}

bool exit_on_triple_enter(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  if (!sel.empty() || !in_code(state)) return false;
  const ResolvedPos& head = sel.head_pos();
  String block_text = head.parent()->text_content();
  Str text = block_text.str();
  if (js_trim(sub(text, (usize)head.parent_offset)).len()) return false;
  // /\n[ \t]*\n[ \t]*$/ before the caret: the last two newlines, with only spaces and tabs after them.
  i32 i = head.parent_offset;
  for (i32 newlines = 0; newlines < 2; newlines++) {
    while (i > 0 && (text[(usize)i - 1] == ' ' || text[(usize)i - 1] == '\t')) i--;
    if (i == 0 || text[(usize)i - 1] != '\n') return false;
    i--;
  }
  i32 start = head.start();
  Transaction tr = state.tr();
  tr.delete_(start + i, start + (i32)text.len());
  // Then exit_code from the shortened block.
  ResolvedPos h = resolve(tr.doc.get(), start + i);
  const Node* above = h.node(-1);
  i32 after = h.index_after(-1);
  const NodeType* type = default_block_at(above->content_match_at(after));
  if (!type || !above->can_replace_with(after, after, type)) return false;
  i32 pos = h.after();
  NodeRef block = type->create_and_fill();
  if (!block || !tr.replace_with(pos, pos, block.get())) return false;
  tr.set_selection(selection_near(resolve(tr.doc.get(), pos), 1));
  return commit_built(state, dispatch, tr);
}

bool indent_code(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  CodeLines info;
  if (!selected_lines(state, &info)) return false;
  Str unit = param(self, "  ");
  return commit(state, dispatch, [&](Transaction& tr) {
    const Selection& sel = state.selection;
    if (sel.empty()) {
      tr.insert_text(unit, sel.from());
      return true;
    }
    for (u32 i = info.lines.len; i > 0; i--) tr.insert_text(unit, info.start + info.lines[i - 1]);
    // A selection starting at a line start keeps covering that line's new indentation.
    bool at_line_start = false;
    for (i32 l : info.lines) at_line_start = at_line_start || l == sel.from() - info.start;
    i32 from = at_line_start ? sel.from() : tr.mapping.map(sel.from());
    i32 to = tr.mapping.map(sel.to());
    tr.set_selection(sel.head() == sel.to() ? text_selection(tr.doc.get(), from, to) : text_selection(tr.doc.get(), to, from));
    return true;
  });
}

bool dedent_code(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  CodeLines info;
  if (!selected_lines(state, &info)) return false;
  Str unit = param(self, "  ");
  Str text = info.text.str();
  Transaction tr = state.tr();
  for (u32 i = info.lines.len; i > 0; i--) {
    i32 at = info.lines[i - 1];
    i32 n = 0;
    if (at < (i32)text.len() && text[(usize)at] == '\t') {
      n = 1;
    } else {
      while (n < (i32)unit.len() && at + n < (i32)text.len() && text[(usize)(at + n)] == ' ') n++;
    }
    if (n) tr.delete_(info.start + at, info.start + at + n);
  }
  // Shift-Tab in code never leaves it, even when there is nothing to dedent.
  if (!tr.doc_changed()) return true;
  return commit_built(state, dispatch, tr);
}

bool clear_empty_code(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const Selection& sel = state.selection;
  const NodeType* para = state.schema()->node_type("paragraph");
  if (!sel.empty() || !in_code(state) || !para) return false;
  const ResolvedPos& head = sel.head_pos();
  if (head.parent_offset != 0 || head.parent()->content_size() != 0) return false;
  return model::set_block_type(para)(state, dispatch, view);
}

bool select_code_content(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  if (!in_code(state)) return false;
  const ResolvedPos& from = state.selection.from_pos();
  i32 start = from.start(), end = from.end();
  if (state.selection.from() == start && state.selection.to() == end) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    tr.set_selection(text_selection(state.doc.get(), start, end));
    return true;
  });
}

bool exit_code_at_end(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const Selection& sel = state.selection;
  if (!sel.empty() || !in_code(state)) return false;
  const ResolvedPos& head = sel.head_pos();
  if (head.parent_offset != head.parent()->content_size() || head.depth != 1) return false;
  if (head.index(0) != state.doc->child_count() - 1) return false;
  return model::exit_code()(state, dispatch, view);
}

// "```" or "```lang" (word characters and + # . -): the language, or false.
static bool fence_language(Str text, Str* language) {
  if (!starts_with(text, "```")) return false;
  Str lang = sub(text, 3);
  for (char c : lang) {
    bool word = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    if (!word && c != '+' && c != '#' && c != '.' && c != '-') return false;
  }
  *language = lang;
  return true;
}

bool fence_on_enter(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  const NodeType* type = state.schema()->node_type("code_block");
  if (!type || !sel.empty()) return false;
  const ResolvedPos& head = sel.head_pos();
  if (head.parent()->type->name != "paragraph" || head.parent_offset != head.parent()->content_size()) return false;
  String text = head.parent()->text_content();
  Str language;
  if (!fence_language(text.str(), &language)) return false;
  i32 index = head.index(-1);
  if (!head.node(-1)->can_replace_with(index, index + 1, type)) return false;
  bool ok;
  AttrsRef attrs = code_attrs(type, language, &ok);
  if (!ok) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    i32 start = head.start();
    tr.delete_(start, head.pos);
    if (!tr.set_block_type(start, start, type, attrs.get())) return false;
    tr.set_selection(text_selection(tr.doc.get(), start));
    return true;
  });
}

bool code_enter(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  if (fence_on_enter(self, state, dispatch, view)) return true;
  if (self.a && exit_on_triple_enter(self, state, dispatch, view)) return true;
  return code_newline(self, state, dispatch, view);
}

}  // namespace cmd

bool set_code_language(const EditorState& state, const DispatchFn* dispatch, Str language) {
  const ResolvedPos& from = state.selection.from_pos();
  if (!from.parent()->type->code || from.depth < 1) return false;
  return commit(state, dispatch, [&](Transaction& tr) { return tr.set_node_attribute(from.before(), "language", language_attr(language)); });
}

// ------------------------------------------------------------------------------------------
// Plugin

static bool fence_rule(const InputRule*, const EditorState& state, Str text, const RegexMatch& m, i32 start, i32 end, Transaction* out) {
  const NodeType* type = state.schema()->node_type("code_block");
  if (!type) return false;
  ResolvedPos rstart = resolve(state.doc.get(), start);
  if (rstart.parent()->type->name != "paragraph") return false;
  i32 index = rstart.index(-1);
  if (!rstart.node(-1)->can_replace_with(index, index + 1, type)) return false;
  bool ok;
  AttrsRef attrs = code_attrs(type, m.group(text, 1), &ok);
  if (!ok) return false;
  Transaction tr = state.tr();
  tr.delete_(start, end);
  if (!tr.set_block_type(start, start, type, attrs.get())) return false;
  *out = move(tr);
  return true;
}

namespace {

struct CodeData {
  OwnedRules rules;
  AttrSpec attrs[1];
  NodeSpec nodes[1];
};

}  // namespace

// HTML: <pre data-language><code class="language-x">.
static void code_block_dom(const Node* n, format::DomWriter& w) {
  Str lang = n->attr("language").str();
  w.open("pre");
  if (lang.len()) w.attr("data-language", lang);
  w.open("code");
  if (lang.len()) {
    String cls("language-");
    cls.append(lang);
    w.attr("class", cls.str());
  }
  w.hole();
  w.close();
  w.close();
}

// The language of a class list ("language-js", "lang-js").
static Str code_class_language(Str cls) {
  for (usize i = 0; i < cls.len(); i++) {
    if (i && cls[i - 1] != ' ' && cls[i - 1] != '\t' && cls[i - 1] != '\n') continue;
    usize j = starts_with(sub(cls, i), "language-") ? i + 9 : starts_with(sub(cls, i), "lang-") ? i + 5 : 0;
    if (!j) continue;
    usize k = j;
    while (k < cls.len() && (cls[k] == '_' || cls[k] == '+' || cls[k] == '#' || cls[k] == '.' || cls[k] == '-' || (cls[k] >= '0' && cls[k] <= '9') ||
                           ((cls[k] | 32) >= 'a' && (cls[k] | 32) <= 'z')))
      k++;
    if (k > j) return sub(cls, j, k - j);
  }
  return Str();
}

static bool code_block_attrs_from_dom(const format::DomNode* el, Str, Array<AttrInit>& out) {
  const Str* data = el->attr("data-language");
  Str direct = data ? *data : code_class_language(el->attr_or("class"));
  Value lang;
  if (direct.len()) {
    lang = language_attr(direct);
  } else if (const format::DomNode* inner = el->query("code")) {
    const Str* inner_data = inner->attr("data-language");
    lang = language_attr(inner_data ? *inner_data : code_class_language(inner->attr_or("class")));
  }
  if (!lang.is_null()) out.push({"language", move(lang)});
  return true;
}

static const ParseRule kCodeBlockParse[] = {{.tag = "pre", .get_attrs = code_block_attrs_from_dom, .preserve_whitespace = 2}};

// Markdown: fenced blocks (``` or ~~~, the info string is the language) and indented code when
// reading; fences when writing, long enough never to close inside the code. The language inkwell is
// reserved for the format's JSON fallback, so such blocks are written that way.

// A fence line: ( {0,3})(`{3,}|~{3,})[ \t]*([^\s`]*)[^`]*$
static bool code_md_fence(Str line, usize* indent, char* ch, usize* len, Str* info) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  if (k >= line.len() || (line[k] != '`' && line[k] != '~')) return false;
  char c = line[k];
  usize s = k;
  while (k < line.len() && line[k] == c) k++;
  if (k - s < 3) return false;
  usize rest = k;
  while (rest < line.len() && (line[rest] == ' ' || line[rest] == '\t')) rest++;
  usize e = rest;
  while (e < line.len() && line[e] != ' ' && line[e] != '\t' && line[e] != '`' && line[e] != '\n' && line[e] != '\r' && line[e] != '\v' && line[e] != '\f') e++;
  if (find(sub(line, k), '`') >= 0) return false;
  *indent = s;
  *ch = c;
  *len = k - s;
  *info = sub(line, rest, e - rest);
  return true;
}

static bool code_md_fence_start(Str line, format::MdBlockParser&) {
  usize indent, len;
  char ch;
  Str info;
  return code_md_fence(line, &indent, &ch, &len, &info);
}

// ^ {0,3}<ch>{len,}[ \t]*$
static bool code_md_fence_close(Str line, char ch, usize len) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  usize s = k;
  while (k < line.len() && line[k] == ch) k++;
  return k - s >= len && format::md_blank(sub(line, k));
}

static bool code_md_fence_parse(format::MdBlockParser& p, Array<NodeRef>& out) {
  usize indent, len;
  char ch;
  Str info;
  code_md_fence(p.lines[p.pos], &indent, &ch, &len, &info);
  u32 i = p.pos + 1;
  String text;
  bool first = true;
  while (i < p.lines.len && !code_md_fence_close(p.lines[i], ch, len)) {
    if (!first) text.append('\n');
    text.append(format::md_dedent(p.lines[i++], (u32)indent));
    first = false;
  }
  p.pos = i + 1;
  AttrInit attrs[] = {{"language", info.len() ? language_attr(info) : Value()}};
  NodeRef t = text.len() ? text_node(p.schema, text.str()) : NodeRef();
  NodeRef node = p.make("code_block", {attrs, 1}, {&t, t ? 1u : 0u});
  if (!node) return false;
  out.push(move(node));
  return true;
}

static bool code_md_indented_start(Str line, format::MdBlockParser&) { return format::md_indent_of(line) >= 4; }

static bool code_md_indented_parse(format::MdBlockParser& p, Array<NodeRef>& out) {
  Array<Str> body;
  while (p.pos < p.lines.len && (format::md_indent_of(p.lines[p.pos]) >= 4 || format::md_blank(p.lines[p.pos])))
    body.push(format::md_dedent(p.lines[p.pos++], 4));
  while (body.len && format::md_blank(body.last())) body.pop();
  String text;
  for (u32 i = 0; i < body.len; i++) {
    if (i) text.append('\n');
    text.append(body[i]);
  }
  AttrInit attrs[] = {{"language", Value()}};
  NodeRef t = text.len() ? text_node(p.schema, text.str()) : NodeRef();
  NodeRef node = p.make("code_block", {attrs, 1}, {&t, t ? 1u : 0u});
  if (!node) return false;
  out.push(move(node));
  return true;
}

static bool code_md_write(const Node* node, format::MdWriter& w, const Node*, i32, String& out) {
  Str language = node->attr("language").str();
  static const Str handled[] = {"language"};
  if (language == Str("inkwell") || !w.defaults_except(node, {handled, 1})) return false;
  if (!node->attr("language").is_null() && !node->attr("language").is_string()) return false;
  for (char c : language)
    if (c == '`' || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') return false;
  String text = node->text_content();
  usize longest = 0, run = 0;
  for (char c : text.str()) {
    run = c == '`' ? run + 1 : 0;
    longest = max(longest, run);
  }
  usize fence = max<usize>(3, longest + 1);
  for (usize i = 0; i < fence; i++) out.append('`');
  out.append(language);
  out.append('\n');
  if (text.len()) {
    out.append(text.str());
    out.append('\n');
  }
  for (usize i = 0; i < fence; i++) out.append('`');
  return true;
}

static bool code_md_hint_line(Str line) {
  usize k = 0;
  while (k < line.len() && k < 3 && (line[k] == ' ' || line[k] == '\t')) k++;
  return starts_with(sub(line, k), "```") || starts_with(sub(line, k), "~~~");
}
static bool code_md_hint(Str text) { return format::md_any_line(text, code_md_hint_line); }

static const format::MdNodeSyntax kCodeMdNodes[] = {{"code_block", code_md_write}};
static const format::MdBlockRule kCodeMdBlocks[] = {
    {.name = "code_block", .priority = 30, .start = code_md_fence_start, .parse = code_md_fence_parse},
    {.name = "indented_code", .start = code_md_indented_start, .interrupts = false, .parse = code_md_indented_parse}};
static const format::MdHintFn kCodeMdHints[] = {code_md_hint};
static const format::MarkdownContribution kCodeMarkdown = {.nodes = {kCodeMdNodes, 1}, .blocks = {kCodeMdBlocks, 2}, .hints = {kCodeMdHints, 1}};
static const PluginExtension kCodeExtensions[] = {{&format::kMarkdownKey, &kCodeMarkdown}};

PluginRef code_block_plugin(const CodeBlockOptions& options) {
  static const char kSpaces[] = "                ";
  const char* unit = options.indent_text ? options.indent_text : kSpaces + 16 - clamp(options.indent, 0, 16);
  CodeData* data = heap_new<CodeData>();
  data->attrs[0] = {.name = "language", .default_value = language_attr(cstr(options.default_language))};
  data->nodes[0] = {.name = "code_block",
                    .content = "text*",
                    .marks = "",
                    .group = "block",
                    .attrs = {data->attrs, 1},
                    .code = true,
                    .defining = true,
                    .whitespace = Whitespace::Pre};
  data->nodes[0].to_dom = code_block_dom;
  data->nodes[0].parse_dom = {kCodeBlockParse, 1};
  const KeyBinding keys[] = {
      {"Enter", code_enter(unit, options.exit_on_triple_enter)},
      {"Shift-Enter", code_newline(unit)},
      {"Mod-Enter", exit_code()},
      {"Tab", indent_code(unit)},
      {"Shift-Tab", dedent_code(unit)},
      {"Backspace", clear_empty_code()},
      {"Mod-a", select_code_content()},
      {"ArrowDown", exit_code_at_end()},
      {"Mod-Alt-c", toggle_code_block(options.default_language)},
  };
  const NamedCommand commands[] = {
      {"setCodeBlock", set_code_block(options.default_language)},
      {"toggleCodeBlock", toggle_code_block(options.default_language)},
      {"exitCode", exit_code()},
      {"indentCode", indent_code(unit)},
      {"dedentCode", dedent_code(unit)},
  };
  PluginRef keymap = keymap_plugin({keys, IW_COUNT(keys)}, {.name = "code-block-keymap", .priority = 110});
  PluginSpec spec{.name = "codeBlock", .plugins = {&keymap, 1}, .commands = {commands, IW_COUNT(commands)}};
  spec.schema.nodes = {data->nodes, 1};
  spec.extensions = {kCodeExtensions, 1};
  InputRuleRef rules[] = {input_rule(R"re(^```([\w+#.-]*)\s$)re", fence_rule)};
  data->rules.contribute(spec, {rules, 1});
  spec.data = data;
  spec.destroy_data = [](void* d) { heap_delete((CodeData*)d); };
  return plugin_create(spec);
}

}  // namespace iw::model
