// Basic plugins (port of inkwell-ts plugins/blocks, marks, mention, images and md-shortcuts).
#include "model/plugins/basics.h"
#include "format/html.h"
#include "format/markdown_format.h"
#include "model/keymap.h"
#include "model/regex.h"

namespace iw::model {

// ------------------------------------------------------------------------------------------
// Blocks

static void hard_break_text(const Node*, String& out) { out.append('\n'); }

// HTML (format/html.h).
static void blocks_paragraph_dom(const Node*, format::DomWriter& w) { w.wrap("p"); }
static void blocks_heading_dom(const Node* node, format::DomWriter& w) {
  f64 level = node->attr("level").number_or(1);
  char tag[2] = {'h', (char)('0' + (level >= 1 && level <= 9 ? (i32)level : 1))};
  w.wrap(Str(tag, 2));
}
static bool blocks_heading_attrs(const format::DomNode* el, Str, Array<AttrInit>& out) {
  out.push({"level", Value((i32)(el->name[1] - '0'))});
  return true;
}
static void blocks_hard_break_dom(const Node*, format::DomWriter& w) {
  w.open("br");
  w.close();
}
static const ParseRule kBlocksParagraphParse[] = {{.tag = "p"}};
static const ParseRule kBlocksBreakParse[] = {{.tag = "br"}};

namespace cmd {

bool insert_hard_break_node(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const NodeType* type = state.schema()->node_type("hard_break");
  if (!type || !state.selection.from_pos().parent()->inline_content()) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    NodeRef node = type->create();
    tr.replace_selection_with(node.get());
    return true;
  });
}

bool set_heading(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const NodeType* type = state.schema()->node_type("heading");
  if (!type) return false;
  AttrInit init[] = {{"level", Value(self.a)}};
  const char* err = nullptr;
  AttrsRef attrs = type->compute_attrs({init, 1}, &err);
  if (err) return false;
  Command set = model::set_block_type(type, attrs.get());
  return set(state, dispatch, view);
}

bool toggle_heading(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike* view) {
  const Node* parent = state.selection.from_pos().parent();
  const Value& level = parent->type->name == "heading" ? parent->attr("level") : kNullValue;
  if (level.is_number() && level.num == self.a) return run_command(set_paragraph(), state, dispatch, view);
  return run_command(model::set_heading(self.a), state, dispatch, view);
}

}  // namespace cmd

namespace {

struct BlocksData {
  OwnedRules rules;
  AttrSpec heading_attrs[1];
  NodeSpec nodes[5];
  String heading_tags;  // "h1, h2, ..." for the levels in use
  ParseRule heading_parse[1];
  u32 level_mask = 0;  // bit per heading level in use
  format::MarkdownContribution md;
  PluginExtension extensions[1];
};

AttrsRef heading_level_from_match(const InputRule*, const NodeType* type, Str, const RegexMatch& m) {
  return attrs(type, "level", m.end[1] - m.start[1]);
}

// Markdown: ATX headings (## Title) when writing, ATX and setext (a line underlined with === or
// ---) when reading. Hard breaks inside a heading are written as <br> (a heading is one line).
bool blocks_md_allowed(const void* user, f64 level) {
  return level >= 1 && level <= 6 && level == (f64)(i32)level && (((const BlocksData*)user)->level_mask >> (i32)level) & 1;
}

// The level of an ATX heading line (0: none) and where its text starts.
i32 blocks_md_atx(Str line, usize* text_at) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  usize s = k;
  while (k < line.len() && line[k] == '#') k++;
  if (k == s || k - s > 6 || (k < line.len() && line[k] != ' ' && line[k] != '\t')) return 0;
  *text_at = k;
  return (i32)(k - s);
}

bool blocks_md_start(Str line, format::MdBlockParser&) {
  usize at = 0;
  return blocks_md_atx(line, &at) > 0;
}

NodeRef blocks_md_heading_node(format::MdBlockParser& p, i32 level, Str text) {
  Array<NodeRef> content;
  p.parse_inline(text, content);
  AttrInit a[] = {{"level", Value(level)}};
  return p.make("heading", {a, 1}, content.slice());
}

bool blocks_md_parse(format::MdBlockParser& p, Array<NodeRef>& out) {
  usize at = 0;
  Str line = p.lines[p.pos];
  i32 level = blocks_md_atx(line, &at);
  if (!blocks_md_allowed(p.user, level)) return false;
  // The optional closing sequence: spaces and #s at the end (an escaped \# is content).
  Str text = sub(line, at);
  usize e = text.len();
  while (e > 0 && (text[e - 1] == ' ' || text[e - 1] == '\t')) e--;
  usize h = e;
  while (h > 0 && text[h - 1] == '#') h--;
  if (h < e && (h == 0 || text[h - 1] == ' ' || text[h - 1] == '\t')) {
    while (h > 0 && (text[h - 1] == ' ' || text[h - 1] == '\t')) h--;
    text = sub(text, 0, h);
  }
  p.pos++;
  NodeRef node = blocks_md_heading_node(p, level, js_trim(text));
  if (!node) return false;
  out.push(move(node));
  return true;
}

NodeRef blocks_md_setext(Str line, Str text, format::MdBlockParser& p) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  if (k >= line.len() || (line[k] != '=' && line[k] != '-')) return NodeRef();
  char c = line[k];
  while (k < line.len() && line[k] == c) k++;
  if (!format::md_blank(sub(line, k))) return NodeRef();
  i32 level = c == '=' ? 1 : 2;
  if (!blocks_md_allowed(p.user, level)) return NodeRef();
  return blocks_md_heading_node(p, level, text);
}

bool blocks_md_heading(const Node* node, format::MdWriter& w, const Node*, i32, String& out) {
  const Value& level = node->attr("level");
  static const Str handled[] = {"level"};
  if (!level.is_number() || !blocks_md_allowed(w.user, level.num) || !w.defaults_except(node, {handled, 1})) return false;
  for (i32 i = 0; i < (i32)level.num; i++) out.append('#');
  if (!node->content_size()) return true;
  String text;
  w.inline_content(node, text, {.hard_break = "<br>"});
  // A trailing run of #s would read as the closing sequence.
  Str t = text.str();
  usize h = t.len();
  while (h > 0 && t[h - 1] == '#') h--;
  out.append(' ');
  if (h < t.len() && (h == 0 || t[h - 1] == ' ' || t[h - 1] == '\t')) {
    out.append(sub(t, 0, h));
    out.append('\\');
    out.append(sub(t, h));
  } else {
    out.append(t);
  }
  return true;
}

bool blocks_md_hint_line(Str line) {
  usize k = 0;
  while (k < line.len() && line[k] == '#') k++;
  if (!k || k > 6 || k >= line.len() || (line[k] != ' ' && line[k] != '\t')) return false;
  return !format::md_blank(sub(line, k));
}
bool blocks_md_hint(Str text) { return format::md_any_line(text, blocks_md_hint_line); }

const format::MdNodeSyntax kBlocksMdNodes[] = {{"heading", blocks_md_heading}};
const format::MdBlockRule kBlocksMdBlocks[] = {{.name = "heading", .priority = 20, .start = blocks_md_start, .parse = blocks_md_parse}};
const format::MdUnderlineFn kBlocksMdUnderlines[] = {blocks_md_setext};
const format::MdHintFn kBlocksMdHints[] = {blocks_md_hint};

}  // namespace

PluginRef blocks_plugin(const BlocksOptions& options) {
  static const i32 kAllLevels[] = {1, 2, 3, 4, 5, 6};
  Slice<const i32> levels = options.heading_levels.len ? options.heading_levels : Slice<const i32>(kAllLevels, 6);
  BlocksData* data = heap_new<BlocksData>();
  data->heading_attrs[0] = {.name = "level", .default_value = levels.len ? levels[0] : 1, .validate = "number"};
  data->nodes[0] = {.name = "doc", .content = "block+"};
  data->nodes[1] = {.name = "paragraph", .content = "inline*", .group = "block"};
  data->nodes[2] = {.name = "heading", .content = "inline*", .group = "block", .attrs = {data->heading_attrs, 1}, .defining = true};
  data->nodes[3] = {.name = "text", .group = "inline"};
  data->nodes[4] = {.name = "hard_break",
                    .group = "inline",
                    .inline_ = true,
                    .selectable = false,
                    .linebreak_replacement = true,
                    .to_text = hard_break_text};
  for (i32 l : levels) {
    if (l >= 1 && l <= 9) data->level_mask |= 1u << l;
    if (l < 1 || l > 9) continue;
    if (data->heading_tags.len()) data->heading_tags.append(", ");
    data->heading_tags.appendf("h%d", l);
  }
  data->md = {.nodes = {kBlocksMdNodes, 1},
              .blocks = {kBlocksMdBlocks, 1},
              .underlines = {kBlocksMdUnderlines, 1},
              .hints = {kBlocksMdHints, 1},
              .user = data};
  data->extensions[0] = {&format::kMarkdownKey, &data->md};
  data->heading_parse[0] = {.tag = data->heading_tags.str(), .get_attrs = blocks_heading_attrs};
  data->nodes[1].to_dom = blocks_paragraph_dom;
  data->nodes[1].parse_dom = {kBlocksParagraphParse, 1};
  data->nodes[2].to_dom = blocks_heading_dom;
  data->nodes[2].parse_dom = {data->heading_parse, data->heading_tags.len() ? 1u : 0u};
  data->nodes[4].to_dom = blocks_hard_break_dom;
  data->nodes[4].parse_dom = {kBlocksBreakParse, 1};

  // Keys: Mod-Alt-<level> toggles that heading.
  Array<KeyBinding> keys;
  keys.push({"Shift-Enter", insert_hard_break()});
  keys.push({"Mod-Alt-0", set_paragraph()});
  String names[16];
  for (u32 i = 0; i < levels.len && i < IW_COUNT(names); i++) {
    names[i].appendf("Mod-Alt-%d", levels[i]);
    keys.push({names[i].str(), toggle_heading(levels[i])});
  }
  PluginRef bundled[2] = {keymap_plugin(keys.slice(), {.name = "blocks-keymap", .edit_only = true})};
  u32 bundled_count = 1;
  if (options.base_keymap) bundled[bundled_count++] = base_keymap_plugin();

  // "## " makes a level 2 heading. Longest alternatives first, so "###" is not read as "#".
  Array<i32> sorted;
  for (i32 l : levels) sorted.push(l);
  for (u32 i = 1; i < sorted.len; i++)
    for (u32 j = i; j > 0 && sorted[j - 1] < sorted[j]; j--) {
      i32 v = sorted[j];
      sorted[j] = sorted[j - 1];
      sorted[j - 1] = v;
    }
  String pattern("^(");
  for (u32 i = 0; i < sorted.len; i++) {
    if (i) pattern.append('|');
    for (i32 k = 0; k < sorted[i]; k++) pattern.append('#');
  }
  pattern.append(")\\s$");
  InputRuleRef rules[] = {textblock_type_input_rule(pattern.str(), "heading", heading_level_from_match)};

  PluginSpec spec{.name = "blocks", .plugins = {bundled, bundled_count}};
  spec.schema = {.nodes = {data->nodes, IW_COUNT(data->nodes)}, .top_node = "doc"};
  spec.extensions = {data->extensions, 1};
  data->rules.contribute(spec, {rules, 1});
  spec.data = data;
  spec.destroy_data = [](void* d) { heap_delete((BlocksData*)d); };
  return plugin_create(spec);
}

// ------------------------------------------------------------------------------------------
// Marks

namespace {

struct MarkDef {
  MarkSpec spec;
  Str key;
  Str rules[2];
};

void marks_strong_dom(const Mark*, format::DomWriter& w) { w.wrap("strong"); }
void marks_em_dom(const Mark*, format::DomWriter& w) { w.wrap("em"); }
void marks_underline_dom(const Mark*, format::DomWriter& w) { w.wrap("u"); }
void marks_strike_dom(const Mark*, format::DomWriter& w) { w.wrap("s"); }
void marks_code_dom(const Mark*, format::DomWriter& w) {
  w.open("code");
  w.attr("class", "ink-code");
  w.hole();
  w.close();
}
void marks_highlight_dom(const Mark*, format::DomWriter& w) {
  w.open("mark");
  w.attr("class", "ink-highlight");
  w.hole();
  w.close();
}
void marks_sub_dom(const Mark*, format::DomWriter& w) { w.wrap("sub"); }
void marks_sup_dom(const Mark*, format::DomWriter& w) { w.wrap("sup"); }
// font-weight: bold, bolder or 500 to 999.
bool marks_bold_weight(const format::DomNode*, Str v, Array<AttrInit>&) {
  if (v == Str("bold") || v == Str("bolder")) return true;
  return v.len() == 3 && v[0] >= '5' && v[0] <= '9' && v[1] >= '0' && v[1] <= '9' && v[2] >= '0' && v[2] <= '9';
}
const ParseRule kMarksStrongParse[] = {{.tag = "strong"}, {.tag = "b"}, {.style = "font-weight", .get_attrs = marks_bold_weight}};
const ParseRule kMarksEmParse[] = {{.tag = "em"}, {.tag = "i"}, {.style = "font-style=italic"}};
const ParseRule kMarksUnderlineParse[] = {{.tag = "u"}, {.style = "text-decoration=underline"}};
const ParseRule kMarksStrikeParse[] = {{.tag = "s"}, {.tag = "del"}, {.tag = "strike"}, {.style = "text-decoration=line-through"}};
const ParseRule kMarksCodeParse[] = {{.tag = "code"}};
const ParseRule kMarksHighlightParse[] = {{.tag = "mark"}};
const ParseRule kMarksSubParse[] = {{.tag = "sub"}};
const ParseRule kMarksSupParse[] = {{.tag = "sup"}};

const MarkDef kMarkDefs[] = {
    {{.name = "strong", .to_dom = marks_strong_dom, .parse_dom = {kMarksStrongParse, 3}},
     "Mod-b",
     {R"re((?<![\*\w])\*\*([^\*\s](?:[^\*]*[^\*\s])?)\*\*$)re", R"re((?<![_\w])__([^_\s](?:[^_]*[^_\s])?)__$)re"}},
    {{.name = "em", .to_dom = marks_em_dom, .parse_dom = {kMarksEmParse, 3}},
     "Mod-i",
     {R"re((?<![\*\w])\*([^\*\s](?:[^\*]*[^\*\s])?)\*$)re", R"re((?<![_\w])_([^_\s](?:[^_]*[^_\s])?)_$)re"}},
    {{.name = "underline", .to_dom = marks_underline_dom, .parse_dom = {kMarksUnderlineParse, 2}}, "Mod-u", {}},
    {{.name = "strike", .to_dom = marks_strike_dom, .parse_dom = {kMarksStrikeParse, 4}}, "Mod-Shift-s", {R"re((?<![~\w])~~([^~\s](?:[^~]*[^~\s])?)~~$)re"}},
    {{.name = "code", .excludes = "_", .code = true, .to_dom = marks_code_dom, .parse_dom = {kMarksCodeParse, 1}}, "Mod-e", {R"re((?<!`)`([^`]+)`$)re"}},
    {{.name = "highlight", .to_dom = marks_highlight_dom, .parse_dom = {kMarksHighlightParse, 1}},
     "Mod-Shift-h",
     {R"re((?<![=\w])==([^=\s](?:[^=]*[^=\s])?)==$)re"}},
    {{.name = "subscript", .excludes = "superscript", .to_dom = marks_sub_dom, .parse_dom = {kMarksSubParse, 1}}, "Mod-,", {}},
    {{.name = "superscript", .excludes = "subscript", .to_dom = marks_sup_dom, .parse_dom = {kMarksSupParse, 1}}, "Mod-.", {}},
};

struct MarksData {
  OwnedRules rules;
  Array<MarkSpec> specs;
  // Markdown syntax for the configured marks.
  struct Md {
    bool strong = false, em = false, strike = false, sub = false, sup = false, highlight = false, underline = false, code = false;
  } has;
  char run_triggers[8] = {};
  Array<format::MdMarkSyntax> md_marks;
  Array<format::MdInlineRule> md_inlines;
  Array<format::MdHintFn> md_hints;
  format::MarkdownContribution md;
  PluginExtension extensions[1];
};

// Markdown: **strong**, *em*, ~~strike~~, `code`, ==highlight==, ~sub~, ^sup^ and <u>underline</u>
// (markdown has no underline, so the HTML tag is used). Delimiter runs are read by length: *** is
// strong and em together, ~~~ strike and subscript.
struct MarksRun {
  u32 len;
  Str names[2];
};

isize marks_md_runs(format::MdInlineParser& p, Str src, usize pos, const MarkSet* marks) {
  const MarksData::Md& f = *(const MarksData::Md*)p.user;
  char ch = src[pos];
  MarksRun runs[3];
  u32 count = 0;
  if (ch == '*' || ch == '_') {
    if (f.strong && f.em) runs[count++] = {3, {"strong", "em"}};
    if (f.strong) runs[count++] = {2, {"strong"}};
    if (f.em) runs[count++] = {1, {"em"}};
  } else if (ch == '~') {
    if (f.strike && f.sub) runs[count++] = {3, {"strike", "subscript"}};
    if (f.strike) runs[count++] = {2, {"strike"}};
    if (f.sub) runs[count++] = {1, {"subscript"}};
  } else if (ch == '=') {
    if (f.highlight) runs[count++] = {2, {"highlight"}};
  } else if (ch == '^') {
    if (f.sup) runs[count++] = {1, {"superscript"}};
  }
  if (!count) return -1;
  u32 min_run = runs[count - 1].len;
  usize n = 1;
  while (pos + n < src.len() && src[pos + n] == ch) n++;
  const char delim[3] = {ch, ch, ch};
  for (u32 r = 0; r < count; r++) {
    if (runs[r].len > n) continue;
    MarkSetRef inner(marks);
    bool ok = true;
    for (Str name : runs[r].names) {
      if (!name.len() || !ok) continue;
      MarkSetRef next;
      ok = p.mark(name, {}, inner.get(), &next);
      inner = move(next);
    }
    if (!ok) continue;
    isize end = p.delimited(src, pos, Str(delim, runs[r].len), inner.get(), min_run);
    if (end > (isize)pos) return end;
  }
  p.text(sub(src, pos, n), marks);
  return (isize)(pos + n);
}

usize marks_md_backtick_run(Str text) {
  usize longest = 0, run = 0;
  for (char c : text) {
    run = c == '`' ? run + 1 : 0;
    longest = max(longest, run);
  }
  return longest;
}

void marks_md_code_span(Str text, const Mark*, format::MdWriter&, String& out) {
  usize fence = marks_md_backtick_run(text) + 1;
  bool pad = text.len() && (text[0] == '`' || text[text.len() - 1] == '`' || (text[0] == ' ' && text[text.len() - 1] == ' ' && js_trim(text).len()));
  for (usize i = 0; i < fence; i++) out.append('`');
  if (pad) out.append(' ');
  out.append(text);
  if (pad) out.append(' ');
  for (usize i = 0; i < fence; i++) out.append('`');
}

isize marks_md_code(format::MdInlineParser& p, Str src, usize pos, const MarkSet* marks) {
  usize n = 1;
  while (pos + n < src.len() && src[pos + n] == '`') n++;
  Str fence = sub(src, pos, n);
  isize end = find(src, fence, pos + n);
  while (end >= 0 && (usize)end + n < src.len() && src[(usize)end + n] == '`') {
    while ((usize)end < src.len() && src[(usize)end] == '`') end++;
    end = find(src, fence, (usize)end);
  }
  MarkSetRef inner;
  if (end < 0 || !p.mark("code", {}, marks, &inner)) {
    p.text(fence, marks);
    return (isize)(pos + n);
  }
  String code;
  for (char c : sub(src, pos + n, (usize)end - pos - n)) code.append(c == '\n' ? ' ' : c);
  Str c = code.str();
  if (c.len() > 2 && c[0] == ' ' && c[c.len() - 1] == ' ' && js_trim(c).len()) c = sub(c, 1, c.len() - 2);
  p.text(c, inner.get());
  return end + (isize)n;
}

// The </u> closing an underline, skipping escapes and code spans; -1 when there is none.
isize marks_md_underline_end(Str src, usize from) {
  for (usize i = from; i < src.len();) {
    char c = src[i];
    if (c == '\\') {
      i += 2;
    } else if (c == '`') {
      usize run = i + 1;
      while (run < src.len() && src[run] == '`') run++;
      Str fence = sub(src, i, run - i);
      isize end = find(src, fence, run);
      while (end >= 0 && (usize)end + fence.len() < src.len() && src[(usize)end + fence.len()] == '`') {
        usize k = (usize)end;
        while (k < src.len() && src[k] == '`') k++;
        end = find(src, fence, k);
      }
      i = end < 0 ? run : (usize)end + fence.len();
    } else if (c == '<' && starts_with(sub(src, i), "</u>")) {
      return (isize)i;
    } else {
      i++;
    }
  }
  return -1;
}

isize marks_md_underline(format::MdInlineParser& p, Str src, usize pos, const MarkSet* marks) {
  if (!starts_with(sub(src, pos), "<u>")) return -1;
  isize close = marks_md_underline_end(src, pos + 3);
  MarkSetRef inner;
  if (close < 0 || !p.mark("underline", {}, marks, &inner)) return -1;
  p.parse(sub(src, pos + 3, (usize)close - pos - 3), inner.get());
  return close + 4;
}

usize marks_md_escape(Str text, usize i, const void* user) {
  const MarksData::Md& f = *(const MarksData::Md*)user;
  char c = text[i];
  if ((c == '*' || c == '_') && (f.strong || f.em)) return 1;
  if (c == '~' && (f.strike || f.sub)) return 1;
  if (c == '=' && f.highlight && i + 1 < text.len() && text[i + 1] == '=') return 1;
  if ((c == '^' && f.sup) || (c == '`' && f.code)) return 1;
  return 0;
}

bool marks_md_hint_emphasis(Str text) { return format::md_has_pair(text, "**") || format::md_has_pair(text, "__"); }
bool marks_md_hint_strike(Str text) { return format::md_has_pair(text, "~~"); }
bool marks_md_hint_code(Str text) {
  for (isize at = find(text, '`'); at >= 0; at = find(text, '`', (usize)at + 1)) {
    usize k = (usize)at + 1;
    while (k < text.len() && text[k] != '`' && text[k] != '\n') k++;
    if (k > (usize)at + 1 && k < text.len() && text[k] == '`') return true;
  }
  return false;
}

}  // namespace

PluginRef marks_plugin(const MarksOptions& options) {
  MarksData* data = heap_new<MarksData>();
  Array<KeyBinding> keys;
  Array<InputRuleRef> rules;
  bool has_code = false;
  u32 count = options.marks.len ? (u32)options.marks.len : IW_COUNT(kMarkDefs);
  for (u32 i = 0; i < count; i++) {
    const MarkDef* def = nullptr;
    if (!options.marks.len) {
      def = &kMarkDefs[i];
    } else {
      for (const MarkDef& d : kMarkDefs)
        if (d.spec.name == options.marks[i]) def = &d;
      if (!def) IW_PANIC("marks plugin: unknown mark %.*s", (int)options.marks[i].len(), options.marks[i].ptr);
    }
    data->specs.push(def->spec);
    keys.push({def->key, toggle_mark(def->spec.name.ptr)});
    for (Str r : def->rules)
      if (r.len()) rules.push(mark_input_rule(r, def->spec.name, nullptr, "d"));
    has_code = has_code || def->spec.name == "code";
  }
  if (has_code) keys.push({"Mod-`", toggle_mark("code")});
  // Markdown for the configured marks.
  MarksData::Md& has = data->has;
  for (const MarkSpec& s : data->specs) {
    Str n = s.name;
    if (n == Str("strong")) has.strong = true;
    else if (n == Str("em")) has.em = true;
    else if (n == Str("strike")) has.strike = true;
    else if (n == Str("subscript")) has.sub = true;
    else if (n == Str("superscript")) has.sup = true;
    else if (n == Str("highlight")) has.highlight = true;
    else if (n == Str("underline")) has.underline = true;
    else if (n == Str("code")) has.code = true;
  }
  if (has.strong) data->md_marks.push({.type = "strong", .open = "**", .close = "**"});
  if (has.em) data->md_marks.push({.type = "em", .open = "*", .close = "*"});
  if (has.strike) data->md_marks.push({.type = "strike", .open = "~~", .close = "~~"});
  if (has.sub) data->md_marks.push({.type = "subscript", .open = "~", .close = "~"});
  if (has.highlight) data->md_marks.push({.type = "highlight", .open = "==", .close = "=="});
  if (has.sup) data->md_marks.push({.type = "superscript", .open = "^", .close = "^"});
  if (has.underline) data->md_marks.push({.type = "underline", .open = "<u>", .close = "</u>", .rank = 40});
  if (has.code) data->md_marks.push({.type = "code", .rank = 100, .text = marks_md_code_span});
  u32 nt = 0;
  if (has.strong || has.em) {
    data->run_triggers[nt++] = '*';
    data->run_triggers[nt++] = '_';
    data->md_hints.push(marks_md_hint_emphasis);
  }
  if (has.strike || has.sub) {
    data->run_triggers[nt++] = '~';
    data->md_hints.push(marks_md_hint_strike);
  }
  if (has.highlight) data->run_triggers[nt++] = '=';
  if (has.sup) data->run_triggers[nt++] = '^';
  if (nt) data->md_inlines.push({.name = "marks", .triggers = Str(data->run_triggers, nt), .parse = marks_md_runs});
  if (has.underline) data->md_inlines.push({.name = "underline", .triggers = "<", .parse = marks_md_underline});
  if (has.code) {
    data->md_inlines.push({.name = "code", .triggers = "`", .parse = marks_md_code});
    data->md_hints.push(marks_md_hint_code);
  }
  data->md = {.marks = data->md_marks.slice(),
              .inlines = data->md_inlines.slice(),
              .escape = marks_md_escape,
              .hints = data->md_hints.slice(),
              .user = &data->has};
  data->extensions[0] = {&format::kMarkdownKey, &data->md};
  PluginRef keymap = keymap_plugin(keys.slice(), {.name = "marks-keymap", .edit_only = true});
  PluginSpec spec{.name = "marks", .plugins = {&keymap, 1}};
  spec.schema.marks = {data->specs.data, data->specs.len};
  spec.extensions = {data->extensions, 1};
  data->rules.contribute(spec, rules.slice());
  spec.data = data;
  spec.destroy_data = [](void* d) { heap_delete((MarksData*)d); };
  return plugin_create(spec);
}

// ------------------------------------------------------------------------------------------
// Mentions

const PluginKey kMentionKey = {"mention"};

static void mention_text(const Node* n, String& out) {
  out.append(n->attr("char").str());
  out.append(n->attr("label").str());
}

// HTML: <span class="ink-mention" data-mention data-label data-char data-kind>.
static void mention_dom(const Node* n, format::DomWriter& w) {
  String id, label, ch;
  format::value_text(id, n->attr("id"));
  format::value_text(label, n->attr("label"));
  if (n->attr("char").is_null()) ch.append('@');
  else format::value_text(ch, n->attr("char"));
  w.open("span");
  w.attr("class", "ink-mention");
  w.attr("data-mention", id.str());
  w.attr("data-label", label.str());
  w.attr("data-char", ch.str());
  if (!n->attr("kind").is_null()) {
    String kind;
    format::value_text(kind, n->attr("kind"));
    w.attr("data-kind", kind.str());
  }
  w.open("span");
  w.attr("class", "ink-mention-char");
  w.text(ch.str());
  w.close();
  w.text(label.str());
  w.close();
}

static bool mention_attrs_from_dom(const format::DomNode* el, Str, Array<AttrInit>& out) {
  Str ch = el->attr_or("data-char", "@");
  String text;
  Str label;
  if (const Str* l = el->attr("data-label")) {
    label = *l;
  } else {
    el->text_content(text);
    label = js_trim(text.str());
    if (starts_with(label, ch)) label = sub(label, ch.len());
  }
  Str id = el->attr_or("data-mention");
  const Str* kind = el->attr("data-kind");
  out.push({"id", id.len() ? Value::string(id) : Value()});
  out.push({"label", Value::string(label)});
  out.push({"char", Value::string(ch)});
  out.push({"kind", kind ? Value::string(*kind) : Value()});
  return true;
}

static const ParseRule kMentionParse[] = {{.tag = "span[data-mention]", .get_attrs = mention_attrs_from_dom}};

// Markdown: a link with the mention: scheme whose text is the trigger char and the label,
// [@Ada](mention:42?kind=user). The query holds char when it is not "@" and kind when it is set. Its
// rule runs before the link rule, so the mention: scheme never becomes a link.

// Text for a link label: brackets escaped (other escapes through the writer).
static void md_label(Str text, format::MdWriter& w, String& out) {
  usize from = 0;
  for (usize i = 0; i < text.len(); i++) {
    if (text[i] != '[' && text[i] != ']') continue;
    w.escape(sub(text, from, i - from), out);
    out.append('\\');
    out.append(text[i]);
    from = i + 1;
  }
  w.escape(sub(text, from), out);
}

static bool mention_md_write(const Node* node, format::MdWriter& w, const Node*, i32, String& out) {
  const Value& id = node->attr("id");
  const Value& label = node->attr("label");
  const Value& ch = node->attr("char");
  const Value& kind = node->attr("kind");
  if ((!id.is_null() && !id.is_string()) || (id.is_string() && !id.str().len()) || !label.is_string() || !ch.is_string() || !ch.str().len()) return false;
  if (!kind.is_null() && !kind.is_string()) return false;
  String text(ch.str());
  text.append(label.str());
  if (find(text.str(), '\n') >= 0 || find(text.str(), '\r') >= 0) return false;
  out.append('[');
  md_label(text.str(), w, out);
  out.append("](mention:");
  if (id.is_string()) format::md_uri_encode(id.str(), out);
  bool query = false;
  if (ch.str() != Str("@")) {
    out.append("?char=");
    format::md_uri_encode(ch.str(), out);
    query = true;
  }
  if (kind.is_string()) {
    out.append(query ? Str("&kind=") : Str("?kind="));
    format::md_uri_encode(kind.str(), out);
  }
  out.append(')');
  return true;
}

static isize mention_md_parse(format::MdInlineParser& p, Str src, usize pos, const MarkSet* marks) {
  format::MdLink link;
  if (!format::md_link(src, pos, &link) || !starts_with(link.href.str(), "mention:") || link.has_title) return -1;
  Str href = link.href.str();
  isize q = find(href, '?');
  String id, ch("@"), kind;
  bool has_kind = false;
  if (!format::md_uri_decode(sub(href, 8, q < 0 ? href.len() - 8 : (usize)q - 8), id)) return -1;
  if (q >= 0) {
    Str query = sub(href, (usize)q + 1);
    for (usize i = 0; i <= query.len();) {
      isize amp = find(query, '&', i);
      usize end = amp < 0 ? query.len() : (usize)amp;
      Str part = sub(query, i, end - i);
      isize eq = find(part, '=');
      String value;
      if (eq < 0 || !format::md_uri_decode(sub(part, (usize)eq + 1), value)) return -1;
      Str key = sub(part, 0, (usize)eq);
      if (key == Str("char")) ch = move(value);
      else if (key == Str("kind")) {
        kind = move(value);
        has_kind = true;
      }
      if (amp < 0) break;
      i = end + 1;
    }
  }
  const NodeType* type = p.schema->node_type("mention");
  if (!type) return -1;
  String text;
  p.plain(link.text, text);
  Str label = starts_with(text.str(), ch.str()) ? sub(text.str(), ch.len()) : text.str();
  AttrInit a[] = {{"id", id.len() ? Value::string(id.str()) : Value()},
                  {"label", Value::string(label)},
                  {"char", Value::string(ch.str())},
                  {"kind", has_kind ? Value::string(kind.str()) : Value()}};
  const char* err = nullptr;
  AttrsRef attrs = type->compute_attrs({a, 4}, &err);
  if (err) return -1;
  NodeRef node = type->create(attrs.get());
  p.push(node.get(), marks);
  return (isize)link.end;
}

static usize md_escape_brackets(Str text, usize i, const void*) { return text[i] == '[' || text[i] == ']' ? 1 : 0; }

static bool mention_md_hint(Str text) {
  for (isize at = find(text, "](mention:"); at >= 0; at = find(text, "](mention:", (usize)at + 1)) {
    isize open = (isize)at - 1;
    while (open >= 0 && text[(usize)open] != '[' && text[(usize)open] != '\n' && text[(usize)open] != ']') open--;
    if (open < 0 || text[(usize)open] != '[' || open + 1 == at) continue;
    usize k = (usize)at + 10;
    while (k < text.len() && text[k] != ')' && text[k] != ' ' && text[k] != '\n' && text[k] != '\t') k++;
    if (k < text.len() && text[k] == ')') return true;
  }
  return false;
}

static const format::MdNodeSyntax kMentionMdNodes[] = {{"mention", mention_md_write}};
static const format::MdInlineRule kMentionMdInlines[] = {{.name = "mention", .triggers = "[", .priority = 10, .parse = mention_md_parse}};
static const format::MdHintFn kMentionMdHints[] = {mention_md_hint};
static const format::MarkdownContribution kMentionMarkdown = {
    .nodes = {kMentionMdNodes, 1}, .inlines = {kMentionMdInlines, 1}, .escape = md_escape_brackets, .hints = {kMentionMdHints, 1}};
static const PluginExtension kMentionExtensions[] = {{&format::kMarkdownKey, &kMentionMarkdown}};

namespace {

struct MentionTriggerData {
  String trigger;
  String kind;
  const Plugin* suggest = nullptr;  // owned by the mention plugin (bundled)
};

struct MentionData {
  Array<MentionTriggerData> triggers;
  String suffix;
};

}  // namespace

static bool mention_can_start(const EditorState& state, i32 from, i32, const void*) {
  if (!state.schema()->node_type("mention")) return false;
  ResolvedPos rfrom = resolve(state.doc.get(), from);
  if (!can_hold_mention(rfrom.parent())) return false;
  MarkSetRef marks = rfrom.marks();
  for (u32 i = 0; i < set_count(marks.get()); i++)
    if ((*marks)[i]->type->code) return false;
  return true;
}

PluginRef mention_plugin(const MentionOptions& options) {
  static const AttrSpec attrs[] = {
      {.name = "id", .default_value = Value()},
      {.name = "label", .default_value = Value::string("")},
      {.name = "char", .default_value = Value::string("@")},
      {.name = "kind", .default_value = Value()},
  };
  static const NodeSpec nodes[] = {{.name = "mention",
                                    .group = "inline",
                                    .inline_ = true,
                                    .attrs = {attrs, IW_COUNT(attrs)},
                                    .atomic = true,
                                    .selectable = true,
                                    .to_text = mention_text,
                                    .to_dom = mention_dom,
                                    .parse_dom = {kMentionParse, 1}}};
  MentionData* data = heap_new<MentionData>();
  data->suffix.append(options.suffix);
  Array<PluginRef> suggest;
  for (u32 i = 0; i < options.triggers.len; i++) {
    const MentionTrigger& t = options.triggers[i];
    MentionTriggerData& td = data->triggers.emplace();
    td.trigger.append(t.trigger);
    td.kind.append(t.kind.len() ? t.kind : t.trigger);
    String name;
    name.appendf("mention-suggest-%u", i);
    PluginRef p = suggest_plugin(
        {.trigger = t.trigger, .name = name.str(), .allow_spaces = t.allow_spaces, .max_query = t.max_query, .allow = mention_can_start});
    td.suggest = p.get();
    suggest.push(move(p));
  }
  PluginRef bundled;
  if (suggest.len) bundled = plugin_create({.name = "mention-suggest", .plugins = suggest.slice(), .edit_only = true});
  PluginSpec spec{.name = "mention", .key = &kMentionKey, .plugins = {&bundled, bundled ? 1u : 0u}};
  spec.schema.nodes = {nodes, 1};
  spec.extensions = {kMentionExtensions, 1};
  spec.data = data;
  spec.destroy_data = [](void* d) { heap_delete((MentionData*)d); };
  return plugin_create(spec);
}

const Plugin* mention_suggest_plugin(const EditorState& state, Str trigger) {
  const Plugin* p = state.config->plugin_by_key(&kMentionKey);
  if (!p) return nullptr;
  for (const MentionTriggerData& t : ((const MentionData*)p->spec.data)->triggers)
    if (t.trigger.str() == trigger) return t.suggest;
  return nullptr;
}

bool choose_mention(const EditorState& state, const DispatchFn* dispatch, Str trigger, Str id, Str label) {
  const Plugin* p = state.config->plugin_by_key(&kMentionKey);
  if (!p) return false;
  const MentionData* data = (const MentionData*)p->spec.data;
  for (const MentionTriggerData& t : data->triggers) {
    if (t.trigger.str() != trigger) continue;
    const SuggestState* s = suggest_state(state, t.suggest);
    if (!s || !s->open()) return false;
    AttrInit a[] = {{"id", Value::string(id)}, {"label", Value::string(label)}, {"char", Value::string(trigger)}, {"kind", Value::string(t.kind.str())}};
    return insert_mention(state, dispatch, {a, 4}, s->from, s->to, data->suffix.str());
  }
  return false;
}

bool can_hold_mention(const Node* parent) {
  const NodeType* type = parent->type->schema->node_type("mention");
  return type && parent->inline_content() && !parent->type->code && parent->type->content_match->match_type(type);
}

bool insert_mention(const EditorState& state, const DispatchFn* dispatch, Slice<const AttrInit> attrs, i32 from, i32 to, Str suffix) {
  const NodeType* type = state.schema()->node_type("mention");
  if (!type) return false;
  if (from < 0) from = state.selection.from();
  if (to < 0) to = state.selection.to();
  ResolvedPos rfrom = resolve(state.doc.get(), from);
  if (!can_hold_mention(rfrom.parent())) return false;
  const char* err = nullptr;
  AttrsRef a = type->compute_attrs(attrs, &err);
  if (err) return false;
  MarkSetRef marks = rfrom.marks();
  NodeRef node = type->create(a.get(), nullptr, marks.get());
  return commit(state, dispatch, [&](Transaction& tr) {
    if (!tr.replace_with(from, to, node.get())) return false;
    i32 end = from + node->node_size();
    if (suffix.len()) {
      // No double space when one already follows.
      ResolvedPos after = resolve(tr.doc.get(), end);
      const Node* parent = after.parent();
      String next = parent->text_between(after.parent_offset, min(parent->content_size(), after.parent_offset + 1), Str(), "\uFFFC");
      if (!(suffix == Str(" ") && next.str() == Str(" "))) tr.insert_text(suffix, end);
      end += (i32)suffix.len();
    }
    tr.set_selection(text_selection(tr.doc.get(), end));
    return true;
  });
}

// ------------------------------------------------------------------------------------------
// Images and attachments

const PluginKey kImagesKey = {"images"};

static void image_text(const Node* n, String& out) { out.append(n->attr("alt").str()); }
static void attachment_text(const Node* n, String& out) { out.append(n->attr("name").str()); }

// HTML: images as <figure data-align><img></figure> (a bare <img> parses too), attachments as
// <a data-attachment download>.
// javascript:, vbscript: and data: URLs that are not images.
static bool images_bad_url(Str url) {
  Str s = js_trim_start(url);
  char low[11];
  u32 n = 0;
  for (; n < s.len() && n < sizeof(low); n++) low[n] = s[n] >= 'A' && s[n] <= 'Z' ? (char)(s[n] + 32) : s[n];
  Str l(low, n);
  if (starts_with(l, "javascript") || starts_with(l, "vbscript")) return true;
  return starts_with(l, "data:") && !starts_with(l, "data:image/");
}

// A positive integer attribute ("12", not "50%"), like inkwell-ts intAttr.
static bool images_int_attr(const Str* v, f64* out) {
  f64 n = 0;
  if (!v || !v->len() || find(*v, '%') >= 0 || !format::parse_int(*v, &n) || n <= 0) return false;
  *out = n;
  return true;
}

static bool images_attrs(const format::DomNode* img, const format::DomNode* wrapper, Str caption, Array<AttrInit>& out) {
  Str src = img->attr_or("src");
  if (!src.len() || images_bad_url(src)) return false;
  const Str* align = wrapper ? wrapper->attr("data-align") : nullptr;
  if (!align) align = img->attr("data-align");
  if (!align) align = img->attr("align");
  Str alt = img->attr_or("alt");
  const Str* title = img->attr("title");
  out.push({"src", Value::string(src)});
  out.push({"alt", Value::string(alt.len() ? alt : caption)});
  out.push({"title", title ? Value::string(*title) : Value()});
  f64 width = 0;
  Value w;
  if (images_int_attr(img->attr("width"), &width)) {
    w = Value(width);
  } else {
    Str style_width = format::style_value(img, "width");
    usize d = 0;
    while (d < style_width.len() && style_width[d] >= '0' && style_width[d] <= '9') d++;
    Str unit = sub(style_width, d);
    if (d && unit.len() == 2 && (unit[0] | 32) == 'p' && (unit[1] | 32) == 'x' && format::parse_int(sub(style_width, 0, d), &width)) w = Value(width);
  }
  out.push({"width", move(w)});
  if (align && (*align == Str("left") || *align == Str("right") || *align == Str("center"))) out.push({"align", Value::string(*align)});
  const Str* id = img->attr("data-attachment-id");
  if (!id && wrapper) id = wrapper->attr("data-attachment-id");
  out.push({"id", id ? Value::string(*id) : Value()});
  return true;
}

// A figure around a single image (ours, or from other editors); its caption becomes the alt text
// when there is none.
static bool images_figure_attrs(const format::DomNode* el, Str, Array<AttrInit>& out) {
  Array<format::DomNode*> imgs;
  el->query_all("img", imgs);
  if (imgs.len != 1) return false;
  String caption;
  if (const format::DomNode* cap = el->query("figcaption")) cap->text_content(caption);
  return images_attrs(imgs[0], el, js_trim(caption.str()), out);
}

static bool images_img_attrs(const format::DomNode* el, Str, Array<AttrInit>& out) { return images_attrs(el, nullptr, Str(), out); }

static void images_image_dom(const Node* n, format::DomWriter& w) {
  w.open("figure");
  w.attr("class", "ink-images-image");
  w.attr_value("data-align", n->attr("align"));
  w.open("img");
  w.attr("class", "ink-images-img");
  if (n->attr("src").truthy()) w.attr_value("src", n->attr("src"));
  w.attr_value("alt", n->attr("alt"));
  w.attr_value("title", n->attr("title"));
  if (n->attr("width").truthy()) w.attr_value("width", n->attr("width"));
  w.attr_value("data-attachment-id", n->attr("id"));
  w.close();
  w.close();
}

static bool images_attachment_attrs(const format::DomNode* el, Str, Array<AttrInit>& out) {
  Str href = el->attr_or("href");
  Str name = el->attr_or("download");
  String text;
  if (!name.len()) {
    el->text_content(text);
    name = js_trim(text.str());
  }
  f64 size = 0;
  const Str* id = el->attr("data-attachment-id");
  out.push({"href", Value::string(images_bad_url(href) ? Str() : href)});
  out.push({"name", Value::string(name)});
  out.push({"size", images_int_attr(el->attr("data-size"), &size) ? Value(size) : Value()});
  out.push({"mime", Value::string(el->attr_or("data-mime"))});
  out.push({"id", id ? Value::string(*id) : Value()});
  return true;
}

static void images_attachment_dom(const Node* n, format::DomWriter& w) {
  String name;
  if (n->attr("name").truthy()) format::value_text(name, n->attr("name"));
  w.open("a");
  if (n->attr("href").truthy()) w.attr_value("href", n->attr("href"));
  w.attr("download", name.str());
  w.attr("data-attachment", "");
  if (!n->attr("size").is_null()) {
    String size;
    format::value_text(size, n->attr("size"));
    w.attr("data-size", size.str());
  }
  if (n->attr("mime").truthy()) w.attr_value("data-mime", n->attr("mime"));
  w.attr_value("data-attachment-id", n->attr("id"));
  w.text(name.len() ? name.str() : Str("file"));
  w.close();
}

static const ParseRule kImagesImageParse[] = {{.tag = "figure", .get_attrs = images_figure_attrs, .priority = 60},
                                              {.tag = "img[src]", .get_attrs = images_img_attrs}};
static const ParseRule kImagesAttachmentParse[] = {{.tag = "a[data-attachment]", .get_attrs = images_attachment_attrs, .priority = 60}};

// Markdown: images and attachments, block nodes alone on their line: ![alt](src "title") and
// [name](href){.attachment}. Attributes markdown has no syntax for (width, align, id, size, mime) go
// in a trailing {key=value} block when they differ from their default.

// A link label (brackets escaped), false when the text spans lines.
static bool images_md_label(const Value& v, format::MdWriter& w, String& out) {
  String text;
  format::value_text(text, v);
  Str t = text.str();
  if (find(t, '\n') >= 0 || find(t, '\r') >= 0) return false;
  usize from = 0;
  for (usize i = 0; i < t.len(); i++) {
    if (t[i] != '[' && t[i] != ']') continue;
    w.escape(sub(t, from, i - from), out);
    out.append('\\');
    out.append(t[i]);
    from = i + 1;
  }
  w.escape(sub(t, from), out);
  return true;
}

// The {...} block for the attributes in keys that are not at their default; false when one is not a
// plain value.
static bool images_md_extras(const Node* node, Slice<const Str> keys, Str cls, String& out) {
  Array<format::MdAttr> values;
  for (Str key : keys) {
    i32 index = node->type->attr_index(key);
    if (index < 0) continue;
    const Value& v = (*node->attrs())[(u32)index];
    if (v == node->type->attrs[(u32)index].default_value) continue;
    if (v.kind == ValueKind::Array || v.kind == ValueKind::Object) return false;
    if (v.kind == ValueKind::Number && !(v.num - v.num == 0)) return false;
    values.push({key, v});
  }
  format::MdWriter::attrs(values.slice(), cls, out);
  return true;
}

static const Str kImagesMdImageExtras[] = {"width", "align", "id"};
static const Str kImagesMdAttachmentExtras[] = {"size", "mime", "id"};

static bool images_md_image(const Node* node, format::MdWriter& w, const Node*, i32, String& out) {
  const Value& src = node->attr("src");
  const Value& title = node->attr("title");
  String alt, rest;
  if (!src.is_string() || (title.is_string() && !title.str().len()) || !images_md_label(node->attr("alt"), w, alt) ||
      !images_md_extras(node, {kImagesMdImageExtras, 3}, Str(), rest))
    return false;
  out.append("![");
  out.append(alt.str());
  out.append("](");
  format::MdWriter::url(src.str(), out);
  format::MdWriter::title(title, out);
  out.append(')');
  out.append(rest.str());
  return true;
}

static bool images_md_attachment(const Node* node, format::MdWriter& w, const Node*, i32, String& out) {
  const Value& href = node->attr("href");
  String name, rest;
  if (!href.is_string() || !images_md_label(node->attr("name"), w, name) ||
      !images_md_extras(node, {kImagesMdAttachmentExtras, 3}, "attachment", rest))
    return false;
  out.append('[');
  out.append(name.str());
  out.append("](");
  format::MdWriter::url(href.str(), out);
  out.append(')');
  out.append(rest.str());
  return true;
}

struct ImagesMdLine {
  String text;
  format::MdLink link;
  format::MdAttrBlock block;
  bool has_block = false;
};

// [label](href "title"){attrs} filling the rest of the line from at.
static bool images_md_link_line(format::MdBlockParser& p, Str line, usize at, ImagesMdLine* out) {
  if (!format::md_link(line, at, &out->link)) return false;
  usize end = out->link.end;
  out->has_block = format::md_attr_block(line, end, &out->block);
  if (out->has_block) end = out->block.end;
  if (!format::md_blank(sub(line, end))) return false;
  Array<NodeRef> nodes;
  p.parse_inline(out->link.text, nodes);
  for (const NodeRef& n : nodes) n->append_text_content(out->text);
  return true;
}

static void images_md_pick(const ImagesMdLine& m, Slice<const Str> keys, Array<AttrInit>& into) {
  if (!m.has_block) return;
  for (Str key : keys)
    if (const format::MdAttr* a = m.block.find(key)) into.push({key, a->value});
}

static bool images_md_image_start(Str line, format::MdBlockParser&) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  return starts_with(sub(line, k), "![");
}

static bool images_md_image_parse(format::MdBlockParser& p, Array<NodeRef>& out) {
  Str line = p.lines[p.pos];
  ImagesMdLine m;
  if (!images_md_link_line(p, line, (usize)find(line, '['), &m)) return false;
  Array<AttrInit> attrs;
  attrs.push({"src", Value::string(m.link.href.str())});
  attrs.push({"alt", Value::string(m.text.str())});
  attrs.push({"title", m.link.has_title ? Value::string(m.link.title.str()) : Value()});
  images_md_pick(m, {kImagesMdImageExtras, 3}, attrs);
  NodeRef node = p.make("image", attrs.slice());
  if (!node) return false;
  p.pos++;
  out.push(move(node));
  return true;
}

static bool images_md_attachment_start(Str line, format::MdBlockParser&) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  if (k >= line.len() || line[k] != '[') return false;
  isize close = find(line, "](", k);
  isize brace = close < 0 ? -1 : find(line, '{', (usize)close);
  isize cls = brace < 0 ? -1 : find(line, ".attachment", (usize)brace);
  if (cls < 0) return false;
  usize after = (usize)cls + 11;
  if (after >= line.len()) return true;
  char c = line[after];
  return !(c == '_' || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z'));
}

static bool images_md_attachment_parse(format::MdBlockParser& p, Array<NodeRef>& out) {
  Str line = p.lines[p.pos];
  ImagesMdLine m;
  if (!images_md_link_line(p, line, (usize)find(line, '['), &m) || !m.has_block || !m.block.has_class("attachment") || m.link.has_title) return false;
  Array<AttrInit> attrs;
  attrs.push({"href", Value::string(m.link.href.str())});
  attrs.push({"name", Value::string(m.text.str())});
  images_md_pick(m, {kImagesMdAttachmentExtras, 3}, attrs);
  NodeRef node = p.make("attachment", attrs.slice());
  if (!node) return false;
  p.pos++;
  out.push(move(node));
  return true;
}

static usize images_md_escape(Str text, usize i, const void*) { return text[i] == '!' && i + 1 < text.len() && text[i + 1] == '[' ? 1 : 0; }

static bool images_md_hint_line(Str line) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  if (!starts_with(sub(line, k), "![")) return false;
  isize close = find(line, "](", k + 2);
  return close >= 0 && find(line, ')', (usize)close + 2) >= 0;
}
static bool images_md_hint(Str text) { return format::md_any_line(text, images_md_hint_line); }

static const format::MdNodeSyntax kImagesMdNodes[] = {{"image", images_md_image}, {"attachment", images_md_attachment}};
static const format::MdBlockRule kImagesMdBlocks[] = {
    {.name = "image", .priority = 25, .start = images_md_image_start, .parse = images_md_image_parse},
    {.name = "attachment", .priority = 25, .start = images_md_attachment_start, .parse = images_md_attachment_parse}};
static const format::MdHintFn kImagesMdHints[] = {images_md_hint};
static const format::MarkdownContribution kImagesMarkdown = {
    .nodes = {kImagesMdNodes, 2}, .blocks = {kImagesMdBlocks, 2}, .escape = images_md_escape, .hints = {kImagesMdHints, 1}};
static const PluginExtension kImagesExtensions[] = {{&format::kMarkdownKey, &kImagesMarkdown}};

namespace {

struct ImagesData {
  AttrSpec image_attrs[6];
  NodeSpec nodes[2];
  Array<String> accept;
  i64 max_size = -1;
  bool attachments = true;
};

}  // namespace

PluginRef images_plugin(const ImagesOptions& options) {
  static const AttrSpec attachment_attrs[] = {
      {.name = "href", .default_value = Value::string("")}, {.name = "name", .default_value = Value::string("")},
      {.name = "size", .default_value = Value()},            {.name = "mime", .default_value = Value::string("")},
      {.name = "id", .default_value = Value()},
  };
  ImagesData* data = heap_new<ImagesData>();
  data->image_attrs[0] = {.name = "src", .default_value = Value::string("")};
  data->image_attrs[1] = {.name = "alt", .default_value = Value::string("")};
  data->image_attrs[2] = {.name = "title", .default_value = Value()};
  data->image_attrs[3] = {.name = "width", .default_value = Value()};
  data->image_attrs[4] = {.name = "align", .default_value = Value::string(options.default_align)};
  data->image_attrs[5] = {.name = "id", .default_value = Value()};
  data->nodes[0] = {.name = "image",
                    .group = "block",
                    .attrs = {data->image_attrs, 6},
                    .atomic = true,
                    .selectable = true,
                    .draggable = true,
                    .to_text = image_text};
  data->nodes[1] = {.name = "attachment",
                    .group = "block",
                    .attrs = {attachment_attrs, IW_COUNT(attachment_attrs)},
                    .atomic = true,
                    .selectable = true,
                    .draggable = true,
                    .to_text = attachment_text};
  data->nodes[0].to_dom = images_image_dom;
  data->nodes[0].parse_dom = {kImagesImageParse, IW_COUNT(kImagesImageParse)};
  data->nodes[1].to_dom = images_attachment_dom;
  data->nodes[1].parse_dom = {kImagesAttachmentParse, 1};
  for (Str a : options.accept) data->accept.emplace(a);
  data->max_size = options.max_size;
  data->attachments = options.attachments;
  PluginSpec spec{.name = "images", .key = &kImagesKey, .priority = 100};
  spec.schema.nodes = {data->nodes, 2};
  spec.extensions = {kImagesExtensions, 1};
  spec.data = data;
  spec.destroy_data = [](void* d) { heap_delete((ImagesData*)d); };
  return plugin_create(spec);
}

bool insert_image(const EditorState& state, const DispatchFn* dispatch, Slice<const AttrInit> attrs) {
  const NodeType* type = state.schema()->node_type("image");
  if (!type) return false;
  const char* err = nullptr;
  AttrsRef a = type->compute_attrs(attrs, &err);
  if (err) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    NodeRef node = type->create(a.get());
    tr.replace_selection_with(node.get());
    return true;
  });
}

void set_known_attrs(Transaction& tr, i32 pos, const Node* node, Slice<const AttrInit> attrs) {
  for (const AttrInit& a : attrs) {
    if (node->type->attr_index(a.name) < 0 || node->attr(a.name) == a.value) continue;
    tr.set_node_attribute(pos, a.name, a.value);
  }
}

bool set_image_attrs(const EditorState& state, const DispatchFn* dispatch, Slice<const AttrInit> attrs) {
  const Selection& sel = state.selection;
  if (!sel.is_node()) return false;
  const Node* node = sel.node();
  if (node->type->name != "image" && node->type->name != "attachment") return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    set_known_attrs(tr, sel.from(), node, attrs);
    return true;
  });
}

void find_attachments(const Node* doc, Str id, Array<i32>& out) {
  doc->descendants([&](const Node* node, i32 pos, const Node*, i32) {
    if ((node->type->name == "image" || node->type->name == "attachment") && node->attr("id").is_string() && node->attr("id").str() == id)
      out.push(pos);
    return !node->is_textblock() && !node->is_leaf();
  });
}

static char media_lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static bool media_alnum(char c) { return (c >= '0' && c <= '9') || (media_lower(c) >= 'a' && media_lower(c) <= 'z'); }

// ASCII case-insensitive comparisons (URL schemes, extensions, MIME types).
static bool media_ieq(Str a, Str b) {
  if (a.len() != b.len()) return false;
  for (usize i = 0; i < a.len(); i++)
    if (media_lower(a[i]) != media_lower(b[i])) return false;
  return true;
}
static bool media_iprefix(Str s, Str prefix) { return s.len() >= prefix.len() && media_ieq(sub(s, 0, prefix.len()), prefix); }
static bool media_isuffix(Str s, Str suffix) { return s.len() >= suffix.len() && media_ieq(sub(s, s.len() - suffix.len()), suffix); }

bool is_image_url(Str text) {
  if (media_iprefix(text, "data:image/")) {
    // data:image/<type>;base64,<data>
    usize i = 11, type_start = i;
    while (i < text.len() && (media_alnum(text[i]) || text[i] == '+' || text[i] == '.' || text[i] == '-')) i++;
    if (i == type_start || !media_iprefix(sub(text, i), ";base64,")) return false;
    i += 8;
    usize data_start = i;
    while (i < text.len() && (media_alnum(text[i]) || text[i] == '+' || text[i] == '/' || text[i] == '=')) i++;
    return i > data_start && i == text.len();
  }
  Str rest;
  if (media_iprefix(text, "https://")) rest = sub(text, 8);
  else if (media_iprefix(text, "http://")) rest = sub(text, 7);
  else return false;
  // No whitespace, quotes or angle brackets anywhere.
  for (usize i = 0; i < rest.len();) {
    u32 cp;
    i += utf8_decode(rest.ptr + i, rest.len() - i, &cp);
    if (js_space(cp) || cp == '"' || cp == '\'' || cp == '<' || cp == '>') return false;
  }
  // Something, a dot and an image extension, then the end, a query or a fragment.
  static const Str kImageExtensions[] = {"png", "jpg", "jpeg", "gif", "webp", "avif", "svg", "bmp", "ico"};
  for (usize dot = 1; dot < rest.len(); dot++) {
    if (rest[dot] != '.') continue;
    for (Str ext : kImageExtensions) {
      usize end = dot + 1 + ext.len();
      if (end <= rest.len() && media_ieq(sub(rest, dot + 1, ext.len()), ext) && (end == rest.len() || rest[end] == '?' || rest[end] == '#'))
        return true;
    }
  }
  return false;
}

bool image_on_paste(const EditorState& state, Str text, const Str* html_text, Transaction* out) {
  const NodeType* type = state.schema()->node_type("image");
  if (!type || state.selection.from_pos().parent()->type->code) return false;
  Str url = js_trim(text);
  if (!is_image_url(url) || (html_text && js_trim(*html_text) != url)) return false;
  AttrInit init[] = {{"src", Value::string(url)}};
  AttrsRef a = type->compute_attrs({init, 1});
  NodeRef image = type->create(a.get());
  *out = state.tr();
  out->replace_selection_with(image.get());
  out->scroll_into_view();
  out->set_meta_ptr(&kMetaUiEvent, "paste");
  return true;
}

static bool file_accepted(const FileInfo& file, Slice<const String> accept) {
  for (const String& pattern : accept) {
    Str p = js_trim(pattern.str());
    if (!p.len()) continue;
    if (p[0] == '.') {
      if (media_isuffix(file.name, p)) return true;
    } else if (p == Str("*") || p == Str("*/*")) {
      return true;
    } else if (ends_with(p, "/*")) {
      if (media_iprefix(file.mime, sub(p, 0, p.len() - 1))) return true;
    } else if (media_ieq(file.mime, p)) {
      return true;
    }
  }
  return false;
}

FileUse classify_file(const EditorState& state, const FileInfo& file) {
  const Plugin* plugin = state.config->plugin_by_key(&kImagesKey);
  const ImagesData* data = plugin ? (const ImagesData*)plugin->spec.data : nullptr;
  if (data && data->accept.len && !file_accepted(file, data->accept.slice())) return FileUse::RejectedType;
  if (data && data->max_size >= 0 && file.size > data->max_size) return FileUse::RejectedSize;
  if (media_iprefix(file.mime, "image/") && state.schema()->node_type("image")) return FileUse::Image;
  if ((data && !data->attachments) || !state.schema()->node_type("attachment")) return FileUse::RejectedType;
  return FileUse::Attachment;
}

// A file name without its extension (".png", up to five letters and digits): the alt text of an image.
static Str file_name_stem(Str name) {
  for (usize n = 1; n <= 5 && n < name.len(); n++) {
    char c = name[name.len() - n];
    if (c == '.') return sub(name, 0, name.len() - n);
    if (!media_alnum(c)) break;
  }
  return name;
}

bool insert_files(const EditorState& state, Slice<const FileInfo> files, i32 pos, const char* ui_event, Transaction* out) {
  const Schema* schema = state.schema();
  Array<NodeRef> nodes;
  for (const FileInfo& f : files) {
    FileUse use = classify_file(state, f);
    if (use == FileUse::Image) {
      const NodeType* type = schema->node_type("image");
      AttrInit init[] = {{"id", Value::string(f.id)}, {"alt", Value::string(file_name_stem(f.name))}};
      AttrsRef a = type->compute_attrs({init, 2});
      nodes.push(type->create(a.get()));
    } else if (use == FileUse::Attachment) {
      const NodeType* type = schema->node_type("attachment");
      AttrInit init[] = {{"id", Value::string(f.id)}, {"name", Value::string(f.name)}, {"size", Value(f.size)}, {"mime", Value::string(f.mime)}};
      AttrsRef a = type->compute_attrs({init, 4});
      nodes.push(type->create(a.get()));
    }
  }
  if (!nodes.len) return false;
  Array<const Node*> raw;
  for (const NodeRef& n : nodes) raw.push(n.get());
  DocSlice slice{Fragment::from_array(raw.slice()), 0, 0};
  Transaction tr = state.tr();
  if (pos < 0) {
    tr.replace_selection(slice);
    // Inserted at the end of a container, the new node ends up selected and the next paste would
    // replace it: give the caret a fresh textblock after it instead.
    Selection sel = tr.selection();
    bool ours = false;
    if (sel.is_node())
      for (const FileInfo& f : files) ours = ours || (sel.node()->attr("id").is_string() && sel.node()->attr("id").str() == f.id);
    if (ours) {
      i32 to = sel.to();
      ResolvedPos after = resolve(tr.doc.get(), to);
      const NodeType* type = default_block_at(after.parent()->content_match_at(after.index()));
      if (type && type->is_textblock && after.index() == after.parent()->child_count()) {
        NodeRef block = type->create();
        tr.insert(to, block.get());
        tr.set_selection(text_selection(tr.doc.get(), to + 1));
      }
    }
  } else {
    i32 target;
    if (!drop_point(state.doc.get(), pos, slice, &target)) target = pos;
    tr.replace_range(target, target, slice);
    i32 at = tr.mapping.map(target, 1) - slice.size();
    const Node* node = at >= 0 ? tr.doc->node_at(at) : nullptr;
    if (node && nodes.len == 1 && node->type == nodes[0]->type) tr.set_selection(node_selection(tr.doc.get(), at));
  }
  tr.scroll_into_view();
  tr.set_meta_ptr(&kMetaUiEvent, ui_event);
  *out = move(tr);
  return true;
}

// ------------------------------------------------------------------------------------------
// Markdown shortcuts

PluginRef markdown_shortcuts_plugin(const MarkdownShortcutsOptions& options) {
  Array<InputRuleRef> rules;
  for (const InputRuleRef& r : options.rules) rules.push(r);
  if (options.typography) {
    rules.push(input_rule(R"re(\.\.\.$)re", "\u2026"));
    rules.push(input_rule("->$", "\u2192"));
    rules.push(input_rule("<-$", "\u2190"));
    rules.push(input_rule("=>$", "\u21D2"));
    rules.push(input_rule(R"re(\(c\)$)re", "\u00A9", "i"));
    rules.push(input_rule(R"re(\(r\)$)re", "\u00AE", "i"));
    rules.push(input_rule(R"re(\(tm\)$)re", "\u2122", "i"));
    rules.push(input_rule(R"re((?<!\d)1\/2$)re", "\u00BD"));
    rules.push(input_rule("!=$", "\u2260"));
    rules.push(input_rule("<=$", "\u2264"));
    rules.push(input_rule(">=$", "\u2265"));
  }
  if (options.smart_quotes) {
    rules.push(input_rule(R"re((?:^|[\s{[(<'"\u2018\u201C])(")$)re", "\u201C"));
    rules.push(input_rule(R"re("$)re", "\u201D"));
    rules.push(input_rule(R"re((?:^|[\s{[(<'"\u2018\u201C])(')$)re", "\u2018"));
    rules.push(input_rule("'$", "\u2019"));
  }
  static const KeyBinding undo_keys[] = {{"Backspace", undo_input_rule()}};
  // Above the editing keymaps, so Backspace reverts a shortcut before it deletes anything.
  PluginRef bundled[] = {
      input_rules_plugin({.rules = rules.slice(), .collect = true}),
      keymap_plugin({undo_keys, 1}, {.name = "undoInputRule", .priority = 150}),
  };
  PluginSpec spec{.name = "markdownShortcuts", .plugins = {bundled, 2}, .edit_only = true};
  return plugin_create(spec);
}

}  // namespace iw::model
