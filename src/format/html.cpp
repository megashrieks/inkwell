// HTML format: parse rules, the context-stack parser, source cleanup, the string writer, slices
// and clipboard text (see html.h).
#include "format/html.h"
#include "model/serialize.h"

namespace iw::format {

using namespace model;

// ---------------------------------------------------------------------------------------------
// Helpers

static IW_INLINE bool html_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
static IW_INLINE char html_lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static bool html_ieq(Str a, Str b) {
  if (a.len() != b.len()) return false;
  for (usize i = 0; i < a.len(); i++)
    if (html_lower(a[i]) != html_lower(b[i])) return false;
  return true;
}

// Case-insensitive search (needle in lowercase).
static isize html_ifind(Str s, Str needle, usize from = 0) {
  if (needle.len() > s.len()) return -1;
  for (usize i = from; i + needle.len() <= s.len(); i++) {
    usize k = 0;
    while (k < needle.len() && html_lower(s[i + k]) == needle[k]) k++;
    if (k == needle.len()) return (isize)i;
  }
  return -1;
}

static Str html_trim(Str s) {
  usize a = 0, b = s.len();
  while (a < b && html_space(s[a])) a++;
  while (b > a && html_space(s[b - 1])) b--;
  return sub(s, a, b - a);
}

static bool html_in(Str name, Slice<const Str> list) {
  for (Str s : list)
    if (s == name) return true;
  return false;
}

// Elements that end a run of inline content (the HTML spec's block-level list).
static const Str kHtmlBlockTags[] = {"address", "article", "aside",  "blockquote", "canvas", "dd",     "details", "div",     "dl",
                                     "dt",      "fieldset", "figcaption", "figure", "footer", "form",   "h1",      "h2",      "h3",
                                     "h4",      "h5",      "h6",     "header",     "hgroup", "hr",     "li",      "main",    "nav",
                                     "ol",      "output",  "p",      "pre",        "section", "summary", "table",  "tbody",   "td",
                                     "tfoot",   "th",      "thead",  "tr",         "ul"};
// Never parsed, whatever the rules say.
static const Str kHtmlDropTags[] = {"script", "style", "template", "noscript", "head", "title", "meta", "link", "base"};
// Skipped unless a rule claims them.
static const Str kHtmlIgnoreTags[] = {"object", "embed", "iframe", "frame", "svg", "math", "button", "select",
                                      "input",  "textarea", "canvas", "audio", "video", "map"};
static const Str kHtmlUrlAttrs[] = {"href", "src", "xlink:href", "action", "formaction", "poster", "cite", "background", "srcset", "data"};
// CSS values that do not override inherited formatting.
static const Str kHtmlNeutralValues[] = {"inherit", "initial", "unset", "revert", ""};

static bool html_block_tag(Str tag) { return html_in(tag, {kHtmlBlockTags, IW_COUNT(kHtmlBlockTags)}); }

bool unsafe_url(Str value) {
  char buf[16];
  u32 n = 0;
  for (usize i = 0; i < value.len() && n < sizeof(buf); i++) {
    u8 c = (u8)value[i];
    if (c <= 0x20 || c == 0x7F) continue;
    buf[n++] = html_lower((char)c);
  }
  Str v(buf, n);
  if (starts_with(v, "javascript:") || starts_with(v, "vbscript:") || starts_with(v, "livescript:")) return true;
  return starts_with(v, "data:") && !starts_with(v, "data:image/");
}

void parse_style(Str style, Array<StyleDecl>& out) {
  usize i = 0;
  const usize n = style.len();
  while (i < n) {
    // One declaration: up to a ';' outside quotes and parentheses.
    usize start = i;
    char quote = 0;
    i32 parens = 0;
    while (i < n) {
      char c = style[i];
      if (quote) {
        if (c == '\\' && i + 1 < n) i++;
        else if (c == quote) quote = 0;
      } else if (c == '"' || c == '\'') {
        quote = c;
      } else if (c == '(') {
        parens++;
      } else if (c == ')') {
        if (parens) parens--;
      } else if (c == ';' && !parens) {
        break;
      }
      i++;
    }
    Str decl = sub(style, start, i - start);
    if (i < n) i++;
    isize colon = find(decl, ':');
    if (colon <= 0) continue;
    Str prop = html_trim(sub(decl, 0, (usize)colon));
    usize p = prop.len();
    while (p > 0 && (prop[p - 1] == '-' || prop[p - 1] == '_' || (prop[p - 1] >= '0' && prop[p - 1] <= '9') ||
                     (html_lower(prop[p - 1]) >= 'a' && html_lower(prop[p - 1]) <= 'z')))
      p--;
    prop = sub(prop, p);
    if (!prop.len()) continue;
    Str value = html_trim(sub(decl, (usize)colon + 1));
    isize bang = html_ifind(value, "!important");
    if (bang >= 0 && html_trim(sub(value, (usize)bang + 10)).len() == 0) value = html_trim(sub(value, 0, (usize)bang));
    out.push({prop, value});
  }
}

Str style_value(const DomNode* el, Str prop) {
  const Str* style = el->attr("style");
  if (!style) return Str();
  Array<StyleDecl> decls;
  parse_style(*style, decls);
  Str found;
  for (const StyleDecl& d : decls)
    if (html_ieq(d.prop, prop)) found = d.value;
  return found;
}

void value_text(String& out, const Value& v) {
  switch (v.kind) {
    case ValueKind::Null: break;
    case ValueKind::Bool: out.append(v.b ? Str("true") : Str("false")); break;
    case ValueKind::Number: json::write_number(out, v.num); break;
    case ValueKind::String: out.append(v.str()); break;
    default: write_value_json(out, v); break;
  }
}

bool parse_int(Str s, f64* out) {
  usize i = 0;
  while (i < s.len() && (html_space(s[i]) || s[i] == '\v')) i++;
  bool neg = i < s.len() && s[i] == '-';
  if (i < s.len() && (s[i] == '-' || s[i] == '+')) i++;
  usize start = i;
  // Cap at IEEE-754 exact integer range (2^53 - 1) so huge attributes never yield Inf.
  constexpr u64 kMaxSafeInt = 9007199254740991ULL;
  u64 n = 0;
  while (i < s.len() && s[i] >= '0' && s[i] <= '9') {
    u64 d = (u64)(s[i++] - '0');
    if (n > (kMaxSafeInt - d) / 10) return false;
    n = n * 10 + d;
  }
  if (i == start) return false;
  *out = neg ? -(f64)n : (f64)n;
  return true;
}

void DomWriter::attr_value(Str name, const Value& v) {
  if (v.kind == ValueKind::Null || (v.kind == ValueKind::Bool && !v.b)) return;
  if (v.kind == ValueKind::Bool) {
    flag(name);
    return;
  }
  String text;
  value_text(text, v);
  attr(name, text.str());
}

// ---------------------------------------------------------------------------------------------
// Rules

namespace {

struct HtmlAlt {
  Str tag;                     // lowercase tag, or empty for any
  const DomSelector* selector;  // the whole alternative when it has more than a tag
  bool invalid;                 // unsupported selector: never matches
};

struct HtmlTagRule {
  const ParseRule* rule;
  const NodeType* node;
  const MarkType* mark;
  Slice<const HtmlAlt> alts;
};

struct HtmlStyleRule {
  const ParseRule* rule;
  const MarkType* mark;
  Str prop;   // lowercase
  Str value;  // lowercase; empty with any_value
  bool any_value;
};

struct HtmlRules {
  Arena arena{};
  Array<HtmlTagRule> tag_rules;          // priority order
  HashMap<Str, Array<u32>> by_tag;       // tag -> tag_rules indices (wildcard rules merged in)
  Array<u32> wild;
  Array<HtmlStyleRule> styles;
  ~HtmlRules() { arena_destroy(arena); }
};

const char kHtmlRulesKey = 0;

// Placeholders written by the unknown types and by the JSON fallback.
bool html_unknown_attrs(const DomNode* el, Str, Array<AttrInit>& out) {
  const Str* text = el->attr("data-json");
  if (!text) return false;
  Arena& a = scratch();
  ArenaScope scope(a);
  json::Value v;
  if (!json::parse(*text, a, &v) || !v.is_object() || !v.find("type").is_string()) return false;
  f64 version = 1;
  if (const Str* ver = el->attr("data-version")) {
    f64 n = 0;
    usize i = 0;
    while (i < ver->len() && (*ver)[i] >= '0' && (*ver)[i] <= '9' && n < 4294967295.0) n = n * 10 + ((*ver)[i++] - '0');
    if (i && n >= 1 && n <= 4294967295.0) version = n;
  }
  out.push({"json", value_from_json(v)});
  out.push({"version", Value(version)});
  return true;
}

const ParseRule kHtmlUnknownBlockRule = {.tag = "div[data-unknown]", .get_attrs = html_unknown_attrs};
const ParseRule kHtmlUnknownInlineRule = {.tag = "span[data-unknown]", .get_attrs = html_unknown_attrs};

Str html_arena_lower(Arena& a, Str s) {
  char* p = arena_array<char>(a, s.len() ? s.len() : 1);
  for (usize i = 0; i < s.len(); i++) p[i] = html_lower(s[i]);
  return Str(p, s.len());
}

const HtmlRules* html_rules(const Schema* schema) {
  if (HtmlRules* cached = (HtmlRules*)schema->cached(&kHtmlRulesKey)) return cached;
  HtmlRules* r = heap_new<HtmlRules>();
  struct Entry {
    const ParseRule* rule;
    const NodeType* node;
    const MarkType* mark;
    i32 priority;
  };
  Array<Entry> entries;
  for (const MarkType* m : schema->marks)
    for (const ParseRule& rule : m->parse_dom) entries.push({&rule, nullptr, m, rule.priority});
  for (const NodeType* t : schema->nodes) {
    if (t->name == kUnknownBlock) entries.push({&kHtmlUnknownBlockRule, t, nullptr, 50});
    else if (t->name == kUnknownInline) entries.push({&kHtmlUnknownInlineRule, t, nullptr, 50});
    for (const ParseRule& rule : t->parse_dom) entries.push({&rule, t, nullptr, rule.priority});
  }
  // Stable sort, highest priority first.
  for (u32 i = 1; i < entries.len; i++) {
    Entry e = entries[i];
    u32 j = i;
    while (j > 0 && entries[j - 1].priority < e.priority) {
      entries[j] = entries[j - 1];
      j--;
    }
    entries[j] = e;
  }
  Arena& a = r->arena;
  for (const Entry& e : entries) {
    const ParseRule& rule = *e.rule;
    if (rule.tag.len()) {
      Array<HtmlAlt> alts;
      for (usize i = 0; i <= rule.tag.len();) {
        isize comma = find(rule.tag, ',', i);
        usize end = comma < 0 ? rule.tag.len() : (usize)comma;
        Str sel = html_trim(sub(rule.tag, i, end - i));
        i = end + 1;
        if (!sel.len()) continue;
        usize k = 0;
        if (html_lower(sel[0]) >= 'a' && html_lower(sel[0]) <= 'z') {
          k = 1;
          while (k < sel.len() && (sel[k] == '_' || sel[k] == '-' || sel[k] == ':' || (sel[k] >= '0' && sel[k] <= '9') ||
                                 (html_lower(sel[k]) >= 'a' && html_lower(sel[k]) <= 'z')))
            k++;
        }
        HtmlAlt alt{k ? html_arena_lower(a, sub(sel, 0, k)) : Str(), nullptr, false};
        if (k != sel.len()) {
          alt.selector = dom_selector(sel, a);
          alt.invalid = alt.selector == nullptr;
        }
        alts.push(alt);
      }
      HtmlAlt* stored = arena_array<HtmlAlt>(a, alts.len ? alts.len : 1);
      for (u32 i = 0; i < alts.len; i++) stored[i] = alts[i];
      r->tag_rules.push({&rule, e.node, e.mark, Slice<const HtmlAlt>(stored, alts.len)});
    } else if (rule.style.len() && e.mark) {
      isize eq = find(rule.style, '=');
      Str prop = html_trim(eq < 0 ? rule.style : sub(rule.style, 0, (usize)eq));
      Str value = eq < 0 ? Str() : html_trim(sub(rule.style, (usize)eq + 1));
      r->styles.push({&rule, e.mark, html_arena_lower(a, prop), html_arena_lower(a, value), eq < 0});
    }
  }
  for (u32 i = 0; i < r->tag_rules.len; i++) {
    bool wild = false;
    for (const HtmlAlt& alt : r->tag_rules[i].alts) {
      if (!alt.tag.len()) {
        wild = true;
        continue;
      }
      Array<u32>& list = r->by_tag.get_or_add(alt.tag);
      if (!list.len || list.last() != i) list.push(i);
    }
    if (wild) r->wild.push(i);
  }
  // Keep the global priority order when a tag also has wildcard rules.
  if (r->wild.len) {
    r->by_tag.each([&](const Str&, Array<u32>& list) {
      Array<u32> merged;
      u32 a1 = 0, b1 = 0;
      while (a1 < list.len || b1 < r->wild.len) {
        u32 next = b1 >= r->wild.len || (a1 < list.len && list[a1] < r->wild[b1]) ? list[a1++] : r->wild[b1++];
        if (!merged.len || merged.last() != next) merged.push(next);
      }
      list = move(merged);
    });
  }
  schema->set_cached(&kHtmlRulesKey, r, [](void* p) { heap_delete((HtmlRules*)p); });
  return r;
}

bool html_matches_alt(const DomNode* el, const HtmlAlt& alt) {
  if (alt.invalid) return false;
  if (alt.tag.len() && alt.tag != el->name) return false;
  return !alt.selector || dom_matches(el, alt.selector);
}

// ---------------------------------------------------------------------------------------------
// Cleanup and sanitizing

void html_sanitize(DomNode* root) {
  for (DomNode* n = root; n;) {
    if (n->is_element()) {
      for (u32 j = n->attr_count; j > 0; j--) {
        const DomAttr& at = n->attrs[j - 1];
        bool on = at.name.len() >= 2 && at.name[0] == 'o' && at.name[1] == 'n';
        if (on || (html_in(at.name, {kHtmlUrlAttrs, IW_COUNT(kHtmlUrlAttrs)}) && unsafe_url(at.value))) dom_remove_attr(n, at.name);
      }
    }
    if (n->first) {
      n = n->first;
      continue;
    }
    while (n && n != root && !n->next) n = n->parent;
    n = n && n != root ? n->next : nullptr;
  }
}

// "mso-list:" followed by optional spaces and word, anywhere in style.
bool html_mso_list_is(Str style, Str word) {
  for (isize at = html_ifind(style, "mso-list:"); at >= 0; at = html_ifind(style, "mso-list:", (usize)at + 1)) {
    usize i = (usize)at + 9;
    while (i < style.len() && html_space(style[i])) i++;
    if (html_ifind(sub(style, i, word.len()), word) == 0) return true;
  }
  return false;
}

// The level of an "mso-list: l<n> level<m>" declaration, or 0.
i32 html_mso_level(Str style) {
  for (isize at = html_ifind(style, "mso-list:"); at >= 0; at = html_ifind(style, "mso-list:", (usize)at + 1)) {
    usize i = (usize)at + 9;
    while (i < style.len() && html_space(style[i])) i++;
    if (i >= style.len() || html_lower(style[i]) != 'l') continue;
    usize d = ++i;
    while (i < style.len() && style[i] >= '0' && style[i] <= '9') i++;
    if (i == d) continue;
    usize s = i;
    while (i < style.len() && html_space(style[i])) i++;
    if (i == s || html_ifind(sub(style, i, 5), "level") != 0) continue;
    i += 5;
    i32 level = 0;
    usize ld = i;
    while (i < style.len() && style[i] >= '0' && style[i] <= '9' && level < 1000) level = level * 10 + (style[i++] - '0');
    if (i > ld) return level;
  }
  return 0;
}

// Whether a Word list marker is a number or letter ("1.", "(a)", "iv.").
bool html_ordered_marker(Str m) {
  if (m.len() && m[0] == '(') m = sub(m, 1);
  if (m.len() < 2 || (m[m.len() - 1] != '.' && m[m.len() - 1] != ')')) return false;
  Str body = sub(m, 0, m.len() - 1);
  bool digits = true, letters = true, roman = true;
  for (char c : body) {
    char l = html_lower(c);
    digits = digits && c >= '0' && c <= '9';
    letters = letters && l >= 'a' && l <= 'z';
    roman = roman && (l == 'i' || l == 'v' || l == 'x' || l == 'l' || l == 'c');
  }
  return digits || (letters && body.len() <= 3) || roman;
}

// Word processor list paragraphs (mso-list styles with a bullet span) into real lists.
void html_word_lists(DomNode* root, Arena& a) {
  Array<DomNode*> paras;
  root->query_all("p[style*=\"mso-list\"], p[class^=\"MsoList\"]", paras);
  struct Open {
    i32 level;
    DomNode* list;
  };
  Array<Open> lists;
  DomNode* prev = nullptr;
  String marker;
  Array<DomNode*> ignores;
  for (DomNode* p : paras) {
    Str style = p->attr_or("style");
    i32 level = html_mso_level(style);
    if (!level || !p->parent) continue;
    marker.clear();
    ignores.clear();
    p->query_all("[style*=\"mso-list\"]", ignores);
    for (DomNode* ignore : ignores) {
      if (!html_mso_list_is(ignore->attr_or("style"), "ignore")) continue;
      ignore->text_content(marker);
      dom_remove(ignore);
    }
    String compact;
    Str m = marker.str();
    for (usize i = 0; i < m.len(); i++) {
      if (html_space(m[i]) || m[i] == '\v') continue;
      if ((u8)m[i] == 0xC2 && i + 1 < m.len() && (u8)m[i + 1] == 0xA0) {
        i++;
        continue;
      }
      compact.append(m[i]);
    }
    bool ordered = html_ordered_marker(compact.str());
    if (!prev || prev->next_element() != p) lists.clear();
    while (lists.len && lists.last().level > level) lists.pop();
    if (!lists.len || lists.last().level < level) {
      DomNode* list = dom_element(a, ordered ? Str("ol") : Str("ul"));
      DomNode* host = lists.len ? (DomNode*)lists.last().list->last : nullptr;
      while (host && !host->is_element()) host = host->prev;
      if (host) dom_insert_before(host, list, nullptr);
      else dom_insert_before(p->parent, list, p);
      lists.push({level, list});
    }
    DomNode* li = dom_element(a, "li");
    dom_insert_before(lists.last().list, li, nullptr);
    dom_insert_before(li, p, nullptr);
    dom_remove_attr(p, "style");
    // The paragraph moved into the list; the next one is a sibling of the list now.
    prev = lists[0].list;
  }
}

void html_cleanup(DomNode* root, Str source, Arena& a) {
  // Online document editors wrap everything in <b style="font-weight:normal" id="docs-internal-guid-...">.
  Array<DomNode*> found;
  root->query_all("b[id^=\"docs-internal-guid\"]", found);
  for (DomNode* b : found) dom_unwrap(b);
  if (html_ifind(source, "urn:schemas-microsoft-com") >= 0 || html_ifind(source, "class=\"mso") >= 0 || html_ifind(source, "class=mso") >= 0 ||
      html_ifind(source, "mso-") >= 0) {
    html_word_lists(root, a);
    found.clear();
    root->query_all("[style*=\"mso-list\"]", found);
    for (DomNode* el : found)
      if (html_mso_list_is(el->attr_or("style"), "ignore")) dom_remove(el);
  }
}

// The body of html, sanitized and cleaned up (in arena).
DomNode* html_root(Str html, bool cleanup, Arena& a) {
  DomNode* root = dom_parse(html, a);
  html_sanitize(root);
  if (cleanup) html_cleanup(root, html, a);
  return root;
}

// ---------------------------------------------------------------------------------------------
// Parsing

constexpr u8 kWsNormal = 0;
constexpr u8 kWsPreserve = 1;
constexpr u8 kWsFull = 2;
// DOM levels the parser follows; deeper content is dropped (with a loss).
constexpr u32 kHtmlMaxDepth = 256;

struct HtmlPlace {
  NodeRef fill;
  TypeList wrap;
  i32 cost = -1;  // -1: no place
};

struct HtmlCx {
  u32 id;
  const NodeType* type;
  AttrsRef attrs;
  bool solid;  // opened for an element (an implicit wrapper closes more easily)
  u8 ws;
  Array<NodeRef> content;
  u32 child_count = 0;  // joined child count, matching loss paths before Fragment::from_array joins runs
  const ContentMatch* match;
  bool soft_end = false;  // the last text ends in collapsible whitespace

  HtmlPlace place(const NodeType* t) const {
    HtmlPlace p;
    if (!match) return p;
    if (match->match_type(t)) {
      p.cost = 0;
      return p;
    }
    for (const ContentEdge& e : match->edges) {
      if (e.type->is_text || e.type->has_required_attrs() || !e.next->match_type(t)) continue;
      NodeRef filler = e.type->create_and_fill();
      if (filler) {
        p.fill = move(filler);
        p.cost = 1;
        return p;
      }
    }
    TypeList wrap;
    if (match->find_wrapping(t, &wrap)) {
      for (i32 i = 0; i < wrap.count; i++)
        if (wrap[i]->has_required_attrs()) return p;
      p.wrap = wrap;
      p.cost = wrap.count;
    }
    return p;
  }

  void push(NodeRef node) {
    soft_end = false;
    if (match) match = match->match_type(node->type);
    if (!(node->is_text() && content.len && content.last()->is_text() && same_set(content.last()->marks, node->marks)))
      child_count++;
    content.push(move(node));
  }
};

struct HtmlParser {
  const Schema* schema;
  const HtmlRules* rules;
  Array<HtmlCx> stack;
  const NodeType* linebreak;
  i32 ws_override = -1;  // whitespace mode forced by a white-space style on an enclosing element
  LossLog* losses;
  u32 next_id = 1;
  u32 depth = 0;
  String text_buf;
  Array<AttrInit> attr_buf;

  HtmlParser(const Schema* s, const NodeType* top, u8 ws, LossLog* log) : schema(s), rules(html_rules(s)), linebreak(s->linebreak_replacement), losses(log) {
    HtmlCx& cx = stack.emplace();
    cx.id = next_id++;
    cx.type = top;
    cx.solid = true;
    cx.ws = ws;
    cx.match = top->content_match;
  }

  HtmlCx& top() { return stack.last(); }

  void loss(Str type, Str reason, Str fallback = Str()) {
    if (!losses) return;
    Array<i32> path;
    for (const HtmlCx& cx : stack) path.push((i32)cx.child_count);
    losses->add(path.slice(), type, reason, fallback);
  }

  void add_all(const DomNode* parent, const MarkSet* marks) {
    for (const DomNode* child = parent->first; child; child = child->next) {
      if (child->is_text()) add_text(child, marks);
      else add_element(child, marks);
    }
  }

  bool inline_context(const DomNode* dom) {
    HtmlCx& t = top();
    if (t.type->inline_content) return true;
    const DomNode* parent = dom->parent;
    return parent && parent->is_element() && !html_block_tag(parent->name) && t.content.len && t.content[0]->is_inline();
  }

  bool code_context() { return top().type->pre_whitespace; }

  void add_text(const DomNode* dom, const MarkSet* marks) {
    Str value = dom->value;
    HtmlCx& t = top();
    u8 ws = t.type->pre_whitespace ? kWsFull : ws_override >= 0 ? (u8)ws_override : t.ws;
    bool blank = true;
    for (char c : value) blank = blank && html_space(c);
    if (blank && !inline_context(dom) && ws != kWsFull) return;
    bool soft = false;
    String& buf = text_buf;
    buf.clear();
    if (ws == kWsFull) {
      for (usize i = 0; i < value.len(); i++) {
        if (value[i] == '\r') {
          buf.append('\n');
          if (i + 1 < value.len() && value[i + 1] == '\n') i++;
        } else {
          buf.append(value[i]);
        }
      }
    } else if (ws == kWsPreserve) {
      for (usize i = 0; i < value.len(); i++) {
        if (value[i] == '\r') {
          buf.append(' ');
          if (i + 1 < value.len() && value[i + 1] == '\n') i++;
        } else {
          buf.append(value[i] == '\n' ? ' ' : value[i]);
        }
      }
    } else {
      bool space = false;
      for (char c : value) {
        if (html_space(c)) {
          if (!space) buf.append(' ');
          space = true;
        } else {
          buf.append(c);
          space = false;
        }
      }
      Str v = buf.str();
      usize from = 0;
      if (v.len() && v[0] == ' ') {
        const Node* last = t.type->inline_content && t.content.len ? t.content.last().get() : nullptr;
        if (!last || (last->is_text() && ends_with(last->text(), " ")) || last->type == linebreak) from = 1;
      }
      soft = v.len() > from && v[v.len() - 1] == ' ';
      String clean;
      for (usize i = from; i < v.len(); i++) {
        if ((u8)v[i] == 0xC2 && i + 1 < v.len() && (u8)v[i + 1] == 0xA0) {
          clean.append(' ');
          i++;
        } else {
          clean.append(v[i]);
        }
      }
      buf = move(clean);
    }
    Str v = buf.str();
    if (!v.len()) return;
    if (find(v, '\n') >= 0 && !code_context()) {
      String copy(v);
      Str all = copy.str();
      for (usize i = 0, line = 0; i <= all.len(); line++) {
        isize nl = find(all, '\n', i);
        usize end = nl < 0 ? all.len() : (usize)nl;
        if (line) add_break(marks);
        if (end > i) insert(text_node(schema, sub(all, i, end - i)), marks);
        if (nl < 0) break;
        i = end + 1;
      }
      return;
    }
    if (insert(text_node(schema, v), marks)) top().soft_end = soft;
  }

  // A line break: a newline in code, the schema's hard break elsewhere, or a space.
  void add_break(const MarkSet* marks) {
    if (code_context()) insert(text_node(schema, "\n"), marks);
    else if (linebreak) insert(linebreak->create(), marks);
    else insert(text_node(schema, " "), marks);
  }

  // The first rule from index from that matches el (attributes in attr_buf), or -1.
  i32 match_tag(const DomNode* el, u32 from) {
    const Array<u32>* list = rules->by_tag.find(el->name);
    if (!list) list = &rules->wild;
    for (u32 i = from; i < list->len; i++) {
      const HtmlTagRule& r = rules->tag_rules[(*list)[i]];
      bool any = false;
      for (const HtmlAlt& alt : r.alts) any = any || html_matches_alt(el, alt);
      if (!any) continue;
      attr_buf.clear();
      if (r.rule->get_attrs && !r.rule->get_attrs(el, Str(), attr_buf)) continue;
      return (i32)i;
    }
    return -1;
  }

  const HtmlTagRule& tag_rule(const DomNode* el, i32 index) {
    const Array<u32>* list = rules->by_tag.find(el->name);
    if (!list) list = &rules->wild;
    return rules->tag_rules[(*list)[(u32)index]];
  }

  template<typename T> AttrsRef compute(const T* type, bool* ok) {
    Array<AttrInit> known;
    for (AttrInit& a : attr_buf)
      if (type->attr_index(a.name) >= 0) known.push(a);
    const char* err = nullptr;
    AttrsRef attrs = type->compute_attrs(known.slice(), &err);
    *ok = err == nullptr;
    return attrs;
  }

  MarkSetRef add_mark(const MarkType* type, const MarkSet* marks) {
    bool ok = true;
    AttrsRef attrs = compute(type, &ok);
    if (!ok) {
      loss(type->name, "Invalid attributes");
      return MarkSetRef(marks);
    }
    MarkRef mark = type->create(attrs.get());
    return add_to_set(mark.get(), marks);
  }

  // Marks (and whitespace mode) from an element's inline style.
  MarkSetRef read_styles(const DomNode* el, const MarkSet* marks, i32* ws) {
    *ws = -1;
    MarkSetRef set(marks);
    const Str* style = el->attr("style");
    if (!style) return set;
    Array<StyleDecl> decls;
    parse_style(*style, decls);
    String lower;
    for (const StyleDecl& d : decls) {
      lower.clear();
      for (char c : d.value) lower.append(html_lower(c));
      Str value = lower.str();
      if (html_ieq(d.prop, "white-space")) {
        if (value == Str("pre") || value == Str("pre-wrap") || value == Str("break-spaces")) *ws = kWsFull;
        else if (value == Str("normal") || value == Str("nowrap")) *ws = kWsNormal;
        continue;
      }
      bool known = false, matched = false, stop = false;
      for (const HtmlStyleRule& s : rules->styles) {
        if (!html_ieq(s.prop, d.prop)) continue;
        known = true;
        if (stop) continue;
        if (!s.any_value && s.value != value) {
          bool word = false;
          for (usize i = 0; i < value.len() && !word;) {
            while (i < value.len() && html_space(value[i])) i++;
            usize j = i;
            while (j < value.len() && !html_space(value[j])) j++;
            word = j > i && sub(value, i, j - i) == s.value;
            i = j;
          }
          if (!word) continue;
        }
        attr_buf.clear();
        if (s.rule->get_attrs && !s.rule->get_attrs(nullptr, d.value, attr_buf)) continue;
        set = add_mark(s.mark, set.get());
        matched = true;
        if (s.rule->consuming) stop = true;
      }
      // An explicit value no rule takes (font-weight: normal) cancels the marks the property can express.
      if (known && !matched && !html_in(value, {kHtmlNeutralValues, IW_COUNT(kHtmlNeutralValues)}))
        for (const HtmlStyleRule& s : rules->styles)
          if (html_ieq(s.prop, d.prop)) set = s.mark->remove_from_set(set.get());
    }
    return set;
  }

  void add_element(const DomNode* el, const MarkSet* in_marks) {
    Str tag = el->name;
    if (html_in(tag, {kHtmlDropTags, IW_COUNT(kHtmlDropTags)})) return;
    if (depth >= kHtmlMaxDepth) {
      loss(tag, "Too deeply nested");
      return;
    }
    MarkSetRef marks(in_marks);
    const HtmlTagRule* node_rule = nullptr;
    Array<AttrInit> node_attrs;
    bool skip = false, matched_any = false;
    for (u32 from = 0;;) {
      i32 found = match_tag(el, from);
      if (found < 0) break;
      matched_any = true;
      const HtmlTagRule& r = tag_rule(el, found);
      if (r.rule->ignore) return;
      if (r.rule->skip) {
        skip = true;
        break;
      }
      if (r.node) {
        node_rule = &r;
        node_attrs = move(attr_buf);
        break;
      }
      marks = add_mark(r.mark, marks.get());
      if (r.rule->consuming) break;
      from = (u32)found + 1;
    }
    if (!matched_any && html_in(tag, {kHtmlIgnoreTags, IW_COUNT(kHtmlIgnoreTags)})) {
      loss(tag, "Unsupported element");
      return;
    }
    if (tag == Str("br") && !node_rule) {
      // Chrome marks the end of a copied selection with a break that renders nothing.
      if (!el->has_class("Apple-interchange-newline") && top().type->inline_content) add_break(marks.get());
      return;
    }
    i32 style_ws = -1;
    if (!skip) marks = read_styles(el, marks.get(), &style_ws);
    depth++;
    if (node_rule) {
      attr_buf = move(node_attrs);
      add_node_element(el, *node_rule->rule, node_rule->node, marks.get(), style_ws);
      depth--;
      return;
    }
    i32 prev_ws = ws_override;
    if (style_ws >= 0) ws_override = style_ws;
    if (html_block_tag(tag)) {
      u32 start = block_start();
      add_all(el, marks.get());
      sync(start);
    } else {
      add_all(el, marks.get());
    }
    ws_override = prev_ws;
    depth--;
  }

  // Attributes are in attr_buf.
  void add_node_element(const DomNode* el, const ParseRule& rule, const NodeType* type, const MarkSet* marks, i32 style_ws) {
    if (type->is_leaf) {
      if (type == linebreak && code_context()) {
        insert(text_node(schema, "\n"), marks);
        return;
      }
      bool ok = true;
      AttrsRef attrs = compute(type, &ok);
      if (!ok) {
        loss(type->name, "Invalid attributes");
        return;
      }
      insert(type->create(attrs.get()), marks);
      return;
    }
    bool ok = true;
    AttrsRef attrs = compute(type, &ok);
    if (!find_place(type)) {
      // No place for the node: keep its content.
      loss(type->name, "No place for this node", "content");
      add_all(el, marks);
      return;
    }
    u8 ws = type->pre_whitespace || rule.preserve_whitespace == 2 ? kWsFull
            : rule.preserve_whitespace                             ? kWsPreserve
            : style_ws >= 0                                        ? (u8)style_ws
            : ws_override >= 0                                     ? (u8)ws_override
                                                                   : top().ws;
    if (!ok) {
      loss(type->name, "Invalid attributes", "content");
      add_all(el, marks);
      return;
    }
    u32 id = enter(type, move(attrs), true, ws);
    const DomNode* content = el;
    if (rule.content_element.len()) {
      const DomNode* inner = el->query(rule.content_element);
      if (inner) content = inner;
    }
    i32 prev_ws = ws_override;
    ws_override = -1;
    add_all(content, marks);
    ws_override = prev_ws;
    i32 index = index_of(id);
    if (index >= 0) sync_to((u32)index + 1, true);
  }

  // Inserts a leaf or text node, opening wrappers as needed.
  bool insert(NodeRef node, const MarkSet* marks) {
    if (!find_place(node->type)) {
      if (losses) {
        bool blank = node->is_text();
        if (blank)
          for (char c : node->text()) blank = blank && (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v');
        if (!blank) loss(node->type->name, "No place for this content");
      }
      return false;
    }
    HtmlCx& t = top();
    MarkSetRef set = t.type->allowed_marks(marks);
    // Code drops the marks of its markup (<pre><code>) by design: not a loss.
    if (set_count(set.get()) != set_count(marks) && losses && !t.type->pre_whitespace) {
      for (u32 i = 0; i < set_count(marks); i++) {
        const Mark* m = (*marks)[i];
        if (is_in_set(m, set.get())) continue;
        String reason("Mark not allowed in ");
        reason.append(t.type->name);
        loss(m->type->name, reason.str());
      }
    }
    for (u32 i = 0; i < set_count(node->marks); i++) set = add_to_set((*node->marks)[i], set.get());
    if (set.get() != node->marks) node = node->mark(set.get());
    top().push(move(node));
    return true;
  }

  // Makes the top context accept type, closing contexts and opening wrappers. False when it fits nowhere.
  bool find_place(const NodeType* type) {
    HtmlPlace best;
    i32 at = -1;
    i32 penalty = 0;
    for (u32 d = stack.len; d > 0; d--) {
      HtmlCx& cx = stack[d - 1];
      HtmlPlace found = cx.place(type);
      if (found.cost >= 0 && (best.cost < 0 || best.cost > found.cost + penalty)) {
        best = move(found);
        at = (i32)d - 1;
        if (!best.cost) break;
      }
      if (cx.solid) penalty += 2;
    }
    if (best.cost < 0) return false;
    sync_to((u32)at + 1);
    u8 ws = top().ws;
    if (best.fill) top().push(move(best.fill));
    for (i32 i = 0; i < best.wrap.count; i++) enter(best.wrap[i], AttrsRef(), false, ws);
    return true;
  }

  u32 enter(const NodeType* type, AttrsRef attrs, bool solid, u8 ws) {
    HtmlCx& t = top();
    if (t.match) t.match = t.match->match_type(type);
    HtmlCx& cx = stack.emplace();
    cx.id = next_id++;
    cx.type = type;
    cx.attrs = move(attrs);
    cx.solid = solid;
    cx.ws = ws;
    cx.match = type->content_match;
    return cx.id;
  }

  i32 index_of(u32 id) {
    for (u32 i = stack.len; i > 0; i--)
      if (stack[i - 1].id == id) return (i32)i - 1;
    return -1;
  }

  // Closes implicit textblocks so block-level content starts fresh. Returns the context to sync back to.
  u32 block_start() {
    while (stack.len > 1) {
      HtmlCx& t = top();
      if (t.solid || !t.type->inline_content) break;
      close_top();
    }
    return top().id;
  }

  void sync(u32 id) {
    i32 index = index_of(id);
    if (index >= 0) sync_to((u32)index + 1);
  }

  void sync_to(u32 length, bool inclusive = false) {
    u32 target = inclusive ? length - 1 : length;
    if (target < 1) target = 1;
    while (stack.len > target) close_top();
  }

  void close_top() {
    NodeRef node = build(stack.last());
    Str name = stack.last().type->name;
    stack.pop();
    if (!node) {
      loss(name, "Invalid content");
      return;
    }
    // The parent's match already advanced when the context was entered.
    top().soft_end = false;
    top().child_count++;
    top().content.push(move(node));
  }

  NodeRef build(HtmlCx& cx) {
    Array<NodeRef>& content = cx.content;
    if (cx.type->inline_content && cx.ws == kWsNormal && content.len && cx.soft_end) {
      const Node* last = content.last().get();
      if (last->is_text()) {
        Str t = last->text();
        if (t.len() && t[t.len() - 1] == ' ') {
          if (t.len() == 1) content.pop();
          else content.last() = last->with_text(sub(t, 0, t.len() - 1));
        }
      }
    }
    // A trailing <br> renders nothing (Chrome's <p><br></p> is an empty paragraph).
    if (cx.type->inline_content && linebreak && content.len && content.last()->type == linebreak) content.pop();
    Fragment frag = Fragment::from_array(Slice<const Node* const>((const Node* const*)content.data, content.len));
    if (cx.match) {
      Fragment end;
      if (cx.match->fill_before(Fragment(), true, &end)) {
        if (end.size()) frag = frag.append(end);
        return cx.type->create(cx.attrs.get(), &frag);
      }
    }
    return cx.type->create_and_fill(cx.attrs.get(), &frag);
  }

  Fragment finish() {
    sync_to(1);
    HtmlCx& root = stack[0];
    return Fragment::from_array(Slice<const Node* const>((const Node* const*)root.content.data, root.content.len));
  }
};

u8 html_ws(HtmlWhitespace w) { return w == HtmlWhitespace::Full ? kWsFull : w == HtmlWhitespace::Preserve ? kWsPreserve : kWsNormal; }

// html as valid UTF-8 (in buf when it had to be scrubbed).
Str html_clean_input(Str html, String& buf) {
  if (utf8_valid(html)) return html;
  utf8_scrub(buf, html);
  return buf.str();
}

bool html_open_depth_valid(const Fragment& frag, i32 depth, bool end) {
  const Node* node = end ? frag.last_child() : frag.first_child();
  for (i32 d = 0; d < depth; d++) {
    if (!node || node->is_leaf()) return false;
    node = end ? node->last_child() : node->first_child();
  }
  return true;
}

}  // namespace

NodeRef parse_html(Str html, const Schema* schema, const HtmlParseOptions& options) {
  String buf;
  html = html_clean_input(html, buf);
  Arena& a = scratch();
  ArenaScope scope(a);
  const DomNode* root = html_root(html, options.cleanup, a);
  const NodeType* top = options.top_node ? options.top_node : schema->top_node_type;
  HtmlParser parser(schema, top, html_ws(options.whitespace), options.losses);
  parser.add_all(root, nullptr);
  parser.sync_to(1);
  NodeRef doc = parser.build(parser.stack[0]);
  return doc ? doc : top->create_and_fill();
}

Fragment parse_html_fragment(Str html, const Schema* schema, const HtmlParseOptions& options) {
  String buf;
  html = html_clean_input(html, buf);
  Arena& a = scratch();
  ArenaScope scope(a);
  const DomNode* root = html_root(html, options.cleanup, a);
  HtmlParser parser(schema, options.top_node ? options.top_node : schema->top_node_type, html_ws(options.whitespace), options.losses);
  parser.add_all(root, nullptr);
  return parser.finish();
}

DocSlice parse_html_slice(Str html, const Schema* schema, const HtmlParseOptions& options) {
  String buf;
  html = html_clean_input(html, buf);
  Arena& a = scratch();
  ArenaScope scope(a);
  const DomNode* root = html_root(html, options.cleanup, a);
  const DomNode* marker = root->query("[data-ink-slice]");
  i32 open[2] = {-1, -1};
  if (marker) {
    Str v = marker->attr_or(kSliceAttr);
    isize sp = find(v, ' ');
    if (sp > 0 && (usize)sp + 1 < v.len()) {
      i32 n[2] = {0, 0};
      bool ok = true;
      Str parts[2] = {sub(v, 0, (usize)sp), sub(v, (usize)sp + 1)};
      for (u32 k = 0; k < 2; k++)
        for (char c : parts[k]) {
          ok = ok && c >= '0' && c <= '9' && n[k] < 100000;
          if (ok) n[k] = n[k] * 10 + (c - '0');
        }
      if (ok) {
        open[0] = n[0];
        open[1] = n[1];
      }
    }
  }
  u8 ws = open[0] >= 0 ? kWsPreserve : html_ws(options.whitespace);
  HtmlParser parser(schema, options.top_node ? options.top_node : schema->top_node_type, ws, options.losses);
  parser.add_all(root, nullptr);
  Fragment frag = parser.finish();
  if (!frag.size()) return DocSlice();
  if (open[0] >= 0 && html_open_depth_valid(frag, open[0], false) && html_open_depth_valid(frag, open[1], true))
    return DocSlice{move(frag), open[0], open[1]};
  return DocSlice::max_open(frag, false);
}

// ---------------------------------------------------------------------------------------------
// Restoring JSON fallbacks

static bool html_known_payload(const Schema* schema, const Value& json) {
  Str type = json.get("type").str();
  if (json.kind != ValueKind::Object || !type.len()) return false;
  if (type == Str("text")) return true;
  return schema->node_type(type) && type != kUnknownBlock && type != kUnknownInline;
}

static NodeRef html_restore(const Node* node, const Schema* schema, LossLog* losses) {
  Array<NodeRef> children;
  bool changed = false;
  i32 n = node->child_count();
  for (i32 i = 0; i < n; i++) {
    const Node* child = node->child(i);
    NodeRef next(child);
    if (is_unknown(child)) {
      const Value& json = child->attr("json");
      if (html_known_payload(schema, json)) {
        Arena& a = scratch();
        ArenaScope scope(a);
        NodeRef loaded = load_node_json(schema, value_to_dom(json, a), child->is_inline(), losses);
        if (loaded) next = move(loaded);
      }
    } else if (!child->is_leaf()) {
      next = html_restore(child, schema, losses);
    }
    if (next.get() != child && !changed) {
      changed = true;
      for (i32 j = 0; j < i; j++) children.push(NodeRef(node->child(j)));
    }
    if (changed) children.push(move(next));
  }
  if (!changed) return NodeRef(node);
  Fragment content = Fragment::from_array(Slice<const Node* const>((const Node* const*)children.data, children.len));
  return node->type->valid_content(content) ? node->copy(content) : NodeRef(node);
}

NodeRef decode_html(Str html, const Schema* schema, LossLog* losses) {
  NodeRef doc = parse_html(html, schema, {.losses = losses});
  if (find(html, "data-unknown") >= 0) doc = html_restore(doc.get(), schema, losses);
  return doc;
}

// ---------------------------------------------------------------------------------------------
// Writing

namespace {

struct HtmlMarkPiece {
  String before;
  String after;
  bool ok = false;
};

struct HtmlWriter {
  String& out;
  LossLog* losses;
  const NodeType* linebreak;
  Array<i32> path;
  Array<String> levels;  // node markup per nesting level
  u32 depth = 0;
  Array<HtmlMarkPiece> mark_pieces;
  HashMap<const Mark*, u32> mark_index;
  String json;

  void loss(Str type, Str reason) {
    if (losses) losses->add(path.slice(), type, reason, "json");
  }

  // Renders node's markup into levels[depth]; *hole is where its content goes. False (with a loss)
  // when the node must fall back to JSON.
  bool node_piece(const Node* node, usize* hole) {
    const NodeType* type = node->type;
    if (!type->to_dom) {
      loss(type->name, "No HTML rendering (toDOM)");
      return false;
    }
    if (!type->parse_dom.len) {
      loss(type->name, "No HTML parse rule (parseDOM)");
      return false;
    }
    while (levels.len <= depth) levels.emplace();
    String& buf = levels[depth];
    buf.clear();
    DomWriter w{&buf};
    type->to_dom(node, w);
    if (!w.finish() || !w.roots) {
      loss(type->name, "toDOM output cannot be written as HTML");
      return false;
    }
    *hole = w.hole_at == (usize)-1 ? buf.len() : w.hole_at;
    return true;
  }

  bool mark_piece(const Mark* mark, u32* out) {
    if (const u32* at = mark_index.find(mark)) {
      if (!mark_pieces[*at].ok) return false;
      *out = *at;
      return true;
    }
    u32 idx = mark_pieces.len;
    mark_pieces.emplace();
    mark_index.set(mark, idx);
    const MarkType* type = mark->type;
    if (!type->to_dom || !type->parse_dom.len) return false;
    String buf;
    DomWriter w{&buf};
    w.implicit_hole = true;
    type->to_dom(mark, w);
    if (!w.finish() || !w.roots) return false;
    usize hole = w.hole_at == (usize)-1 ? buf.len() : w.hole_at;
    HtmlMarkPiece& p = mark_pieces[idx];
    p.before.append(sub(buf.str(), 0, hole));
    p.after.append(sub(buf.str(), hole));
    p.ok = true;
    *out = idx;
    return true;
  }

  // Unknown placeholders render like the inkwell-ts unknown types (and parse back to placeholders).
  void placeholder(const Node* node) {
    const Value& payload = node->attr("json");
    Str label = payload.get("type").str();
    if (!label.len()) label = "unknown";
    bool block = node->is_block();
    out.append(block ? Str("<div") : Str("<span"));
    out.append(" class=\"ink-unknown\" data-unknown=\"");
    escape_attr(out, label);
    out.append("\" data-json=\"");
    json.clear();
    write_value_json(json, payload);
    escape_attr(out, json.str());
    out.append("\" data-version=\"");
    json.clear();
    json::write_number(json, node->attr("version").number_or(1));
    out.append(json.str());
    out.append("\" contenteditable=\"false\">");
    if (block) out.append("Unsupported content: ");
    escape_html(out, label);
    out.append(block ? Str("</div>") : Str("</span>"));
  }

  // A node written as its JSON, in the shape of the unknown placeholders.
  void json_fallback(const Node* node, bool is_inline) {
    out.append(is_inline ? Str("<span") : Str("<div"));
    out.append(" data-unknown=\"");
    escape_attr(out, node->type->name);
    out.append("\" data-json=\"");
    json.clear();
    write_node_json(json, node);
    escape_attr(out, json.str());
    out.append("\">");
    if (node->is_text()) {
      escape_html(out, node->text());
    } else {
      String text = node->text_content();
      escape_html(out, text.str());
    }
    out.append(is_inline ? Str("</span>") : Str("</div>"));
  }

  void content(const Node* parent) {
    if (parent->inline_content()) {
      inline_content(parent);
      return;
    }
    parent->for_each([&](const Node* child, i32, i32 i) {
      path.push(i);
      block(child);
      path.pop();
    });
  }

  void fragment(const Fragment& frag) {
    frag.for_each([&](const Node* child, i32, i32 i) {
      path.push(i);
      if (child->is_block()) block(child);
      else inline_node(child, i, frag.child_count() - 1);
      path.pop();
    });
  }

  void block(const Node* node) {
    if (is_unknown(node)) {
      placeholder(node);
      return;
    }
    usize hole = 0;
    if (!node_piece(node, &hole)) {
      json_fallback(node, false);
      return;
    }
    u32 d = depth;
    out.append(sub(levels[d].str(), 0, hole));
    if (!node->is_leaf()) {
      depth++;
      content(node);
      depth--;
    }
    out.append(sub(levels[d].str(), hole));
  }

  // An inline node outside a textblock (a fragment of inline content).
  void inline_node(const Node* node, i32, i32) {
    bool collapses = false;
    Array<u32> closes;
    write_inline(node, true, true, collapses, nullptr, closes);
    while (closes.len) {
      out.append(mark_pieces[closes.last()].after.str());
      closes.pop();
    }
  }

  void inline_content(const Node* parent) {
    bool pre = parent->type->pre_whitespace;
    Array<const Mark*> open;
    Array<u32> closes;
    // Whether a space here would collapse into the previous character (or the textblock start).
    bool collapses = true;
    i32 last = parent->child_count() - 1;
    parent->for_each([&](const Node* child, i32, i32 i) {
      path.push(i);
      write_inline(child, pre, i == last, collapses, &open, closes);
      path.pop();
    });
    while (closes.len) {
      out.append(mark_pieces[closes.last()].after.str());
      closes.pop();
    }
  }

  void write_inline(const Node* child, bool pre, bool at_end, bool& collapses, Array<const Mark*>* open, Array<u32>& closes) {
    const MarkSet* marks = child->marks;
    u32 count = set_count(marks);
    u32 pieces[64];
    bool fallback = false;
    if (count > IW_COUNT(pieces)) fallback = true;
    for (u32 m = 0; m < count && !fallback; m++) {
      if (!mark_piece((*marks)[m], &pieces[m])) {
        loss((*marks)[m]->type->name, "Mark cannot be written as HTML");
        fallback = true;
      }
    }
    usize hole = 0;
    bool unknown = !child->is_text() && is_unknown(child);
    bool own = false;
    if (!fallback && !child->is_text() && !unknown) {
      own = node_piece(child, &hole);
      if (!own) fallback = true;
    }
    if (fallback) count = 0;
    u32 keep = 0;
    if (open) {
      while (keep < open->len && keep < count && (*open)[keep] == (*marks)[keep] && (*marks)[keep]->type->spanning) keep++;
      while (open->len > keep) {
        open->pop();
        out.append(mark_pieces[closes.last()].after.str());
        closes.pop();
      }
    }
    for (u32 m = keep; m < count; m++) {
      out.append(mark_pieces[pieces[m]].before.str());
      if (open) open->push((*marks)[m]);
      closes.push(pieces[m]);
    }
    if (fallback) {
      json_fallback(child, true);
      collapses = false;
    } else if (child->is_text()) {
      Str text = child->text();
      if (pre) {
        escape_html(out, text);
      } else {
        spaced(text, collapses, at_end);
        collapses = text.len() && text[text.len() - 1] == ' ';
      }
    } else if (unknown) {
      placeholder(child);
      collapses = false;
    } else {
      u32 d = depth;
      out.append(sub(levels[d].str(), 0, hole));
      if (!child->is_leaf()) {
        depth++;
        content(child);
        depth--;
      }
      out.append(sub(levels[d].str(), hole));
      collapses = child->type == linebreak;
      // A trailing break renders nothing in HTML: written twice so one survives parsing.
      if (at_end && collapses) out.append(levels[d].str());
    }
  }

  // Text with the spaces HTML would collapse written as &nbsp;.
  void spaced(Str text, bool collapses, bool at_end) {
    usize n = text.len();
    if (!n) return;
    bool last_space = text[n - 1] == ' ';
    if (!(collapses && text[0] == ' ') && !(at_end && last_space) && find(text, "  ") < 0) {
      escape_html(out, text);
      return;
    }
    bool prev = collapses;
    usize run = 0;
    for (usize i = 0; i < n; i++) {
      char c = text[i];
      if (c == ' ' && (prev || (at_end && i == n - 1))) {
        escape_html(out, sub(text, run, i - run));
        out.append("&nbsp;");
        run = i + 1;
      }
      prev = c == ' ';
    }
    escape_html(out, sub(text, run));
  }
};

}  // namespace

void render_html(String& out, const Node* node, LossLog* losses) {
  HtmlWriter w{out, losses, node->type->schema->linebreak_replacement};
  w.content(node);
}

void render_html_fragment(String& out, const Fragment& content, const Schema* schema, LossLog* losses) {
  HtmlWriter w{out, losses, schema->linebreak_replacement};
  bool is_inline = content.child_count() && content.first_child()->is_inline();
  if (is_inline) {
    // Inline content shares mark elements like a textblock's.
    Array<const Mark*> open;
    Array<u32> closes;
    bool collapses = true;
    i32 last = content.child_count() - 1;
    content.for_each([&](const Node* child, i32, i32 i) {
      w.path.push(i);
      if (child->is_block()) {
        while (closes.len) {
          out.append(w.mark_pieces[closes.last()].after.str());
          closes.pop();
        }
        open.clear();
        w.block(child);
      } else {
        w.write_inline(child, false, i == last, collapses, &open, closes);
      }
      w.path.pop();
    });
    while (closes.len) {
      out.append(w.mark_pieces[closes.last()].after.str());
      closes.pop();
    }
    return;
  }
  w.fragment(content);
}

void slice_to_html(String& out, const DocSlice& slice, const Schema* schema, LossLog* losses) {
  String body;
  render_html_fragment(body, slice.content, schema, losses);
  Str html = body.str();
  if (!html.len()) return;
  String attr;
  attr.appendf(" %.*s=\"%d %d\"", (int)kSliceAttr.len(), kSliceAttr.ptr, slice.open_start, slice.open_end);
  if (html[0] == '<') {
    usize k = 1;
    while (k < html.len() && html[k] != ' ' && html[k] != '>' && html[k] != '/') k++;
    out.append(sub(html, 0, k));
    out.append(attr.str());
    out.append(sub(html, k));
    return;
  }
  out.append("<span");
  out.append(attr.str());
  out.append('>');
  out.append(html);
  out.append("</span>");
}

// ---------------------------------------------------------------------------------------------
// Clipboard text

namespace {

struct HtmlTextWriter {
  String& out;
  String inline_text;
  bool any = false;
  bool prev_tight = false;

  void push(Str text, bool tight) {
    if (any) out.append(tight && prev_tight ? Str("\n") : Str("\n\n"));
    out.append(text);
    any = true;
    prev_tight = tight;
  }

  void flush_inline() {
    if (!inline_text.len()) return;
    String text = move(inline_text);
    inline_text = String();
    push(text.str(), false);
  }

  static void leaf_text(const Node* node, String& out) {
    if (node->type->to_text) node->type->to_text(node, out);
  }

  void walk(const Fragment& frag, bool tight) {
    frag.for_each([&](const Node* node, i32, i32) {
      if (node->is_inline()) {
        if (node->is_text()) inline_text.append(node->text());
        else leaf_text(node, inline_text);
        return;
      }
      flush_inline();
      if (node->is_textblock()) {
        String text = node->text_between(0, node->content_size());
        push(text.str(), tight);
      } else if (node->is_leaf()) {
        String text;
        leaf_text(node, text);
        if (text.len()) push(text.str(), tight);
      } else {
        walk(node->content(), tight || ends_with(node->type->name, "item"));
      }
    });
  }
};

}  // namespace

void fragment_to_text(String& out, const Fragment& fragment) {
  HtmlTextWriter w{out};
  w.walk(fragment, false);
  w.flush_inline();
}

// ---------------------------------------------------------------------------------------------
// The format

namespace {

struct HtmlCodec final : Codec {
  const Schema* schema = nullptr;

  Encoded encode(const Node* doc) override {
    Encoded e;
    LossLog losses;
    render_html(e.data, doc, &losses);
    e.losses = move(losses.list);
    return e;
  }

  Decoded decode(Str data) override {
    Decoded d;
    LossLog losses;
    d.doc = decode_html(data, schema, &losses);
    d.losses = move(losses.list);
    return d;
  }
};

Codec* format_create_html(const Format*, const FormatContext& context) {
  HtmlCodec* c = heap_new<HtmlCodec>();
  c->schema = context.schema;
  return c;
}

}  // namespace

const Format kHtmlFormat = {.name = "html", .create = format_create_html};

}  // namespace iw::format
