// Markdown engine: syntax helpers, the compiled contributions, the writer, the block and inline
// parsers and the codec (see markdown_format.h).
#include "format/markdown_format.h"
#include "format/html.h"
#include "model/regex.h"

namespace iw::format {

using namespace model;

// ---------------------------------------------------------------------------------------------
// Characters

static IW_INLINE bool md_sp(char c) { return c == ' ' || c == '\t'; }
static IW_INLINE bool md_digit(char c) { return c >= '0' && c <= '9'; }
static IW_INLINE bool md_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

bool md_punct(char c) {
  return (c >= '!' && c <= '/') || (c >= ':' && c <= '@') || (c >= '[' && c <= '`') || (c >= '{' && c <= '~');
}

// The code point that starts at i (0xFFFD for a broken sequence), and the one that ends at i.
static u32 md_cp_at(Str s, usize i) {
  u8 c = (u8)s[i];
  if (c < 0x80) return c;
  u32 n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
  if (n == 1 || i + n > s.len()) return 0xFFFD;
  u32 cp = c & (0xFF >> (n + 1));
  for (u32 k = 1; k < n; k++) cp = (cp << 6) | ((u8)s[i + k] & 0x3F);
  return cp;
}

static u32 md_cp_before(Str s, usize i) {
  usize k = i - 1;
  while (k > 0 && i - k < 4 && ((u8)s[k] & 0xC0) == 0x80) k--;
  return md_cp_at(s, k);
}

// JavaScript's \s.
static IW_INLINE bool md_space(u32 cp) { return js_space(cp); }

bool md_blank(Str line) {
  for (char c : line)
    if (!md_sp(c)) return false;
  return true;
}

Str md_trim(Str s) {
  usize a = 0, b = s.len();
  while (a < b && md_sp(s[a])) a++;
  while (b > a && md_sp(s[b - 1])) b--;
  return sub(s, a, b - a);
}

u32 md_indent_of(Str line) {
  u32 n = 0;
  for (char c : line) {
    if (c == ' ') n++;
    else if (c == '\t') n += 4 - (n % 4);
    else break;
  }
  return n;
}

Str md_dedent(Str line, u32 n) {
  u32 col = 0;
  usize i = 0;
  while (i < line.len() && col < n) {
    if (line[i] == ' ') col++;
    else if (line[i] == '\t') col += 4 - (col % 4);
    else break;
    i++;
  }
  return sub(line, i);
}

void md_unescape(Str text, String& out) {
  usize run = 0;
  for (usize i = 0; i + 1 < text.len(); i++) {
    if (text[i] == '\\' && md_punct(text[i + 1])) {
      out.append(sub(text, run, i - run));
      run = i + 1;
      i++;
    }
  }
  out.append(sub(text, run));
}

bool md_any_line(Str text, bool (*test)(Str line)) {
  for (usize i = 0; i <= text.len();) {
    isize nl = find(text, '\n', i);
    usize end = nl < 0 ? text.len() : (usize)nl;
    if (test(sub(text, i, end - i))) return true;
    if (nl < 0) return false;
    i = end + 1;
  }
  return false;
}

bool md_has_pair(Str text, Str delim) {
  for (isize at = find(text, delim); at >= 0; at = find(text, delim, (usize)at + 1)) {
    usize i = (usize)at + delim.len();
    if (i >= text.len() || md_sp(text[i]) || text[i] == '\n' || text[i] == delim[0]) continue;
    for (usize k = i + 1; k + delim.len() <= text.len() && text[k] != '\n'; k++) {
      if (starts_with(sub(text, k), delim) && !md_sp(text[k - 1]) && text[k - 1] != delim[0]) return true;
    }
  }
  return false;
}

void md_uri_encode(Str text, String& out) {
  static const char kHex[] = "0123456789ABCDEF";
  for (char c : text) {
    bool keep = md_alpha(c) || md_digit(c) || c == '-' || c == '_' || c == '.' || c == '!' || c == '~' || c == '*' || c == '\'' ||
                c == '(' || c == ')';
    if (keep) {
      out.append(c);
      continue;
    }
    char esc[3] = {'%', kHex[(u8)c >> 4], kHex[(u8)c & 15]};
    out.append(Str(esc, 3));
  }
}

bool md_uri_decode(Str text, String& out) {
  usize start = out.len();
  for (usize i = 0; i < text.len(); i++) {
    if (text[i] != '%') {
      out.append(text[i]);
      continue;
    }
    i32 v = 0;
    for (usize k = 1; k <= 2; k++) {
      if (i + k >= text.len()) return false;
      char c = text[i + k];
      i32 d = md_digit(c) ? c - '0' : ((c | 32) >= 'a' && (c | 32) <= 'f') ? (c | 32) - 'a' + 10 : -1;
      if (d < 0) return false;
      v = v * 16 + d;
    }
    out.append((char)v);
    i += 2;
  }
  return utf8_valid(sub(out.str(), start));
}

static void md_put_utf8(String& out, u32 cp) {
  char b[4];
  u32 n = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
  if (n == 1) b[0] = (char)cp;
  else if (n == 2) b[0] = (char)(0xC0 | (cp >> 6));
  else if (n == 3) b[0] = (char)(0xE0 | (cp >> 12));
  else b[0] = (char)(0xF0 | (cp >> 18));
  for (u32 k = 1; k < n; k++) b[k] = (char)(0x80 | ((cp >> (6 * (n - 1 - k))) & 0x3F));
  out.append(Str(b, n));
}

struct MdNamed {
  Str name;
  Str text;
};
static const MdNamed kMdNamed[] = {{"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", "\xC2\xA0"}};

// A character reference at src[i] (&name; &#123; &#x1F;): its length, its text in out. 0 when there
// is none. strict: only references to valid code points (attribute values keep the others as is).
static usize md_entity(Str src, usize i, String& out, bool strict) {
  usize n = src.len();
  if (i + 2 >= n || src[i] != '&') return 0;
  usize k = i + 1;
  if (src[k] == '#') {
    k++;
    bool hex = k < n && (src[k] == 'x' || src[k] == 'X');
    if (hex) k++;
    usize start = k;
    u32 code = 0;
    while (k < n && k - start < 8) {
      char c = src[k];
      i32 v = md_digit(c) ? c - '0' : hex && ((c | 32) >= 'a' && (c | 32) <= 'f') ? (c | 32) - 'a' + 10 : -1;
      if (v < 0) break;
      code = code * (hex ? 16 : 10) + (u32)v;
      k++;
    }
    usize digits = k - start;
    if (!digits || digits > (hex ? 6u : 7u) || k >= n || src[k] != ';') return 0;
    if (strict) {
      if (code == 0 || code > 0x10FFFF) return 0;
    } else {
      if (code > 0x10FFFF) code = 0x10FFFF;
    }
    if (!code || (code >= 0xD800 && code <= 0xDFFF)) code = 0xFFFD;
    md_put_utf8(out, code);
    return k + 1 - i;
  }
  usize start = k;
  while (k < n && md_alpha(src[k])) k++;
  if (k == start || k >= n || src[k] != ';') return 0;
  Str name = sub(src, start, k - start);
  for (const MdNamed& e : kMdNamed) {
    if (e.name == name) {
      out.append(e.text);
      return k + 1 - i;
    }
  }
  return 0;
}

static void md_decode_attr(Str value, String& out) {
  for (usize i = 0; i < value.len();) {
    if (value[i] == '&') {
      usize n = md_entity(value, i, out, true);
      if (n) {
        i += n;
        continue;
      }
    }
    out.append(value[i++]);
  }
}

static void md_html_attr(String& out, Str value) {
  usize run = 0;
  for (usize i = 0; i < value.len(); i++) {
    char c = value[i];
    const char* rep = c == '&' ? "&amp;" : c == '"' ? "&quot;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : nullptr;
    if (!rep) continue;
    out.append(sub(value, run, i - run));
    out.append(cstr(rep));
    run = i + 1;
  }
  out.append(sub(value, run));
}

// ---------------------------------------------------------------------------------------------
// Links and attribute blocks

// One link destination part: [^\s()\\] or an escape. Returns the index after it, or i.
static usize md_dest_char(Str s, usize i) {
  if (i >= s.len()) return i;
  char c = s[i];
  if (c == '\\') return i + 1 < s.len() ? i + 2 : i;
  if (c == '(' || c == ')' || md_space(md_cp_at(s, i))) return i;
  u8 b = (u8)c;
  usize n = b < 0x80 ? 1 : b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : 2;
  return min(i + n, s.len());
}

bool md_link(Str src, usize at, MdLink* out) {
  if (at >= src.len() || src[at] != '[') return false;
  i32 depth = 0;
  usize i = at;
  for (; i < src.len(); i++) {
    char ch = src[i];
    if (ch == '\\') i++;
    else if (ch == '[') depth++;
    else if (ch == ']' && --depth == 0) break;
  }
  if (i >= src.len() || i + 1 >= src.len() || src[i + 1] != '(') return false;
  // \(\s*(<...>|dest)(?:\s+(title))?\s*\)
  usize k = i + 2;
  auto skip_space = [&](usize p) {
    while (p < src.len() && md_space(md_cp_at(src, p)))
      p += src[p] & 0x80 ? (((u8)src[p] >= 0xF0) ? 4 : ((u8)src[p] >= 0xE0) ? 3 : 2) : 1;
    return min(p, src.len());
  };
  k = skip_space(k);
  Str href;
  if (k < src.len() && src[k] == '<') {
    usize e = k + 1;
    while (e < src.len() && src[e] != '>' && src[e] != '\n') {
      if (src[e] == '\\') {
        if (e + 1 >= src.len()) return false;
        e += 2;
      } else {
        e++;
      }
    }
    if (e >= src.len() || src[e] != '>') return false;
    href = sub(src, k + 1, e - k - 1);
    k = e + 1;
  } else {
    usize s = k;
    for (;;) {
      usize n = md_dest_char(src, k);
      if (n > k) {
        k = n;
        continue;
      }
      // A balanced (...) group inside the destination.
      if (k < src.len() && src[k] == '(') {
        usize g = k + 1;
        for (;;) {
          usize m = md_dest_char(src, g);
          if (m == g) break;
          g = m;
        }
        if (g < src.len() && src[g] == ')') {
          k = g + 1;
          continue;
        }
      }
      break;
    }
    href = sub(src, s, k - s);
  }
  usize after_dest = k;
  usize t = skip_space(k);
  Str title;
  bool has_title = false;
  if (t > after_dest && t < src.len() && (src[t] == '"' || src[t] == '\'' || src[t] == '(')) {
    char close = src[t] == '(' ? ')' : src[t];
    usize e = t + 1;
    while (e < src.len() && src[e] != close) {
      if (src[e] == '\\' && e + 1 < src.len()) e++;
      e++;
    }
    if (e < src.len() && src[e] == close) {
      title = sub(src, t + 1, e - t - 1);
      has_title = true;
      k = e + 1;
    }
  }
  k = skip_space(k);
  if (k >= src.len() || src[k] != ')') return false;
  out->text = sub(src, at + 1, i - at - 1);
  out->href.clear();
  md_unescape(href, out->href);
  out->has_title = has_title;
  out->title.clear();
  if (has_title) md_unescape(title, out->title);
  out->end = k + 1;
  return true;
}

const MdAttr* MdAttrBlock::find(Str key) const {
  for (const MdAttr& a : attrs)
    if (a.key == key) return &a;
  return nullptr;
}

bool MdAttrBlock::has_class(Str cls) const {
  for (Str c : classes)
    if (c == cls) return true;
  return false;
}

static bool md_word_char(char c) { return md_alpha(c) || md_digit(c) || c == '_' || c == '-'; }

bool md_attr_block(Str src, usize pos, MdAttrBlock* out) {
  if (pos >= src.len() || src[pos] != '{') return false;
  out->attrs.clear();
  out->classes.clear();
  usize i = pos + 1;
  for (;;) {
    while (i < src.len() && md_space(md_cp_at(src, i)) && (u8)src[i] < 0x80) i++;
    if (i >= src.len()) return false;
    if (src[i] == '}') {
      out->end = i + 1;
      return true;
    }
    if (src[i] == '.') {
      usize s = ++i;
      while (i < src.len() && md_word_char(src[i])) i++;
      if (i == s) return false;
      out->classes.push(sub(src, s, i - s));
      continue;
    }
    usize s = i;
    while (i < src.len() && md_word_char(src[i])) i++;
    if (i == s || i >= src.len() || src[i] != '=') return false;
    Str key = sub(src, s, i - s);
    i++;
    Value value;
    if (i < src.len() && src[i] == '"') {
      usize e = i + 1;
      while (e < src.len() && src[e] != '"') e += src[e] == '\\' ? 2 : 1;
      if (e >= src.len()) return false;
      Arena& a = scratch();
      ArenaScope scope(a);
      json::Value v;
      if (!json::parse(sub(src, i, e + 1 - i), a, &v) || !v.is_string()) return false;
      value = Value::string(v.string());
      i = e + 1;
    } else {
      usize v = i;
      while (i < src.len() && !md_sp(src[i]) && src[i] != '}' && src[i] != '"' && src[i] != '\n') i++;
      if (i == v) return false;
      Str raw = sub(src, v, i - v);
      if (raw == Str("true") || raw == Str("false")) {
        value = Value(raw == Str("true"));
      } else if (raw == Str("null")) {
        value = Value();
      } else {
        // -?\d+(?:\.\d+)?(?:e[+-]?\d+)?
        usize k = 0;
        if (k < raw.len() && raw[k] == '-') k++;
        usize d = k;
        while (k < raw.len() && md_digit(raw[k])) k++;
        bool number = k > d;
        if (number && k < raw.len() && raw[k] == '.') {
          usize f = ++k;
          while (k < raw.len() && md_digit(raw[k])) k++;
          number = k > f;
        }
        if (number && k < raw.len() && (raw[k] | 32) == 'e') {
          k++;
          if (k < raw.len() && (raw[k] == '+' || raw[k] == '-')) k++;
          usize e = k;
          while (k < raw.len() && md_digit(raw[k])) k++;
          number = k > e;
        }
        if (number && k == raw.len()) {
          Arena& a = scratch();
          ArenaScope scope(a);
          json::Value v;
          number = json::parse(raw, a, &v) && v.is_number();
          if (number) value = Value(v.num);
        }
        if (!number) value = Value::string(raw);
      }
    }
    MdAttr* existing = nullptr;
    for (MdAttr& at : out->attrs)
      if (at.key == key) existing = &at;
    if (existing) existing->value = move(value);
    else out->attrs.push({key, move(value)});
  }
}

// ---------------------------------------------------------------------------------------------
// Engine: the compiled contributions for one schema

namespace {

struct MdNodeEntry {
  MdNodeWriteFn write;
  const void* user;
};

struct MdMarkEntry {
  const MdMarkSyntax* syntax;
  const void* user;
};

struct MdBlockEntry {
  const MdBlockRule* rule;
  const void* user;
};

struct MdInlineEntry {
  const MdInlineRule* rule;
  const void* user;
};

struct MdEscapeEntry {
  MdEscapeFn fn;
  const void* user;
};

struct MdUnderlineEntry {
  MdUnderlineFn fn;
  const void* user;
};

bool md_fallback_start(Str line, MdBlockParser&);
bool md_fallback_parse(MdBlockParser& p, Array<NodeRef>& out);
const MdBlockRule kMdFallbackRule = {
    .name = "inkwell", .priority = 0x7FFFFFFF, .start = md_fallback_start, .parse = md_fallback_parse};
bool md_html_block_start(Str line, MdBlockParser&);
bool md_html_tag_start(Str line, MdBlockParser&);
bool md_html_block_parse(MdBlockParser& p, Array<NodeRef>& out);
// Below every plugin rule: syntax that starts with '<' (toggles, autolinks) is theirs first.
const MdBlockRule kMdHtmlBlockRule = {
    .name = "html", .priority = -0x40000000, .start = md_html_block_start, .parse = md_html_block_parse};
const MdBlockRule kMdHtmlTagRule = {
    .name = "html_tag", .priority = -0x40000000, .start = md_html_tag_start, .interrupts = false, .parse = md_html_block_parse};

template<typename T> void md_sort(Array<T>& list) {
  for (u32 i = 1; i < list.len; i++) {
    T v = list[i];
    u32 j = i;
    while (j > 0 && list[j - 1].rule->priority < v.rule->priority) {
      list[j] = list[j - 1];
      j--;
    }
    list[j] = v;
  }
}

}  // namespace

struct MdEngine {
  const Schema* schema;
  const NodeType* paragraph_type;
  const NodeType* linebreak;
  HashMap<Str, MdNodeEntry> node_writers;
  HashMap<Str, MdMarkEntry> mark_writers;
  Array<MdBlockEntry> blocks;
  Array<MdBlockEntry> interrupting;
  Array<MdInlineEntry> inlines;
  Array<u16> by_char[128];  // inline rules by trigger, in priority order
  Array<MdUnderlineEntry> underlines;
  Array<MdEscapeEntry> escapes;
  Array<MdHintFn> hints;

  MdEngine(const Schema* s, Slice<const void* const> contributions) : schema(s) {
    paragraph_type = s->node_type("paragraph");
    linebreak = s->linebreak_replacement;
    blocks.push({&kMdFallbackRule, nullptr});
    blocks.push({&kMdHtmlBlockRule, nullptr});
    blocks.push({&kMdHtmlTagRule, nullptr});
    for (const void* p : contributions) {
      const MarkdownContribution& c = *(const MarkdownContribution*)p;
      for (const MdNodeSyntax& n : c.nodes)
        if (!node_writers.find(n.type)) node_writers.set(n.type, {n.write, c.user});
      for (const MdMarkSyntax& m : c.marks)
        if (!mark_writers.find(m.type)) mark_writers.set(m.type, {&m, c.user});
      for (const MdBlockRule& r : c.blocks) blocks.push({&r, c.user});
      for (const MdInlineRule& r : c.inlines) inlines.push({&r, c.user});
      for (MdUnderlineFn u : c.underlines) underlines.push({u, c.user});
      if (c.escape) escapes.push({c.escape, c.user});
      for (MdHintFn h : c.hints) hints.push(h);
    }
    md_sort(blocks);
    for (const MdBlockEntry& b : blocks)
      if (b.rule->interrupts) interrupting.push(b);
    md_sort(inlines);
    for (u32 i = 0; i < inlines.len; i++)
      for (char ch : inlines[i].rule->triggers)
        if ((u8)ch < 128) by_char[(u8)ch].push((u16)i);
  }

  bool has_rules(char c) const { return (u8)c < 128 && by_char[(u8)c].len; }

  // Length of the text at text[i] to escape (the core escapes, then the contributions').
  usize escape_at(Str text, usize i) const {
    char c = text[i];
    if (c == '\\' || c == '<') return 1;
    if (c == '&') {
      // &(?=#?[a-zA-Z0-9]+;)
      usize k = i + 1;
      if (k < text.len() && text[k] == '#') k++;
      usize s = k;
      while (k < text.len() && (md_alpha(text[k]) || md_digit(text[k]))) k++;
      if (k > s && k < text.len() && text[k] == ';') return 1;
    }
    for (const MdEscapeEntry& e : escapes)
      if (usize n = e.fn(text, i, e.user)) return n;
    return 0;
  }

  bool looks_like(Str text) const {
    // A line that opens the JSON fallback fence.
    for (usize i = 0; i < text.len();) {
      isize nl = find(text, '\n', i);
      usize end = nl < 0 ? text.len() : (usize)nl;
      Str line = sub(text, i, end - i);
      usize k = 0;
      while (k < line.len() && k < 3 && line[k] == ' ') k++;
      if (starts_with(sub(line, k), "```inkwell") && md_blank(sub(line, k + 10))) return true;
      if (nl < 0) break;
      i = end + 1;
    }
    for (MdHintFn h : hints)
      if (h(text)) return true;
    return false;
  }
};

// ---------------------------------------------------------------------------------------------
// Raw HTML (CommonMark HTML blocks and inline tags)

namespace {

const Str kMdHtmlRaw[] = {"pre", "script", "style", "textarea"};  // HTML block type 1
const Str kMdHtmlBlock[] = {"address",  "article",  "aside",    "base",       "basefont", "blockquote", "body",   "caption",
                            "center",   "col",      "colgroup", "dd",         "details",  "dialog",     "dir",    "div",
                            "dl",       "dt",       "fieldset", "figcaption", "figure",   "footer",     "form",   "frame",
                            "frameset", "h1",       "h2",       "h3",         "h4",       "h5",         "h6",     "head",
                            "header",   "hr",       "html",     "iframe",     "legend",   "li",         "link",   "main",
                            "menu",     "menuitem", "nav",      "noframes",   "ol",       "optgroup",   "option", "p",
                            "param",    "search",   "section",  "summary",    "table",    "tbody",      "td",     "tfoot",
                            "th",       "thead",    "title",    "tr",         "track",    "ul"};  // type 6
const Str kMdHtmlVoid[] = {"area",  "base", "br",   "col",   "embed",  "hr",    "img",
                           "input", "link", "meta", "param", "source", "track", "wbr"};

IW_INLINE char md_lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

bool md_name_is(Str name, Str lower) {
  if (name.len() != lower.len()) return false;
  for (usize k = 0; k < name.len(); k++)
    if (md_lower(name[k]) != lower[k]) return false;
  return true;
}

template<usize N> bool md_name_in(Str name, const Str (&list)[N]) {
  for (Str s : list)
    if (md_name_is(name, s)) return true;
  return false;
}

u64 md_name_hash(Str name) {
  u64 h = 1469598103934665603ull;
  for (char c : name) h = (h ^ (u8)md_lower(c)) * 1099511628211ull;
  return h;
}

struct MdHtmlTag {
  Str name;
  usize end = 0;  // index after the tag
  bool close = false;
  bool self_closing = false;
};

// A CommonMark open or closing tag at s[i], on one line and without '<' in quoted values (so a scan
// never passes the next '<').
bool md_html_tag(Str s, usize i, MdHtmlTag* tag) {
  usize n = s.len();
  if (i + 1 >= n || s[i] != '<') return false;
  usize k = i + 1;
  bool close = s[k] == '/';
  if (close) k++;
  usize name_start = k;
  if (k >= n || !md_alpha(s[k])) return false;
  while (k < n && (md_alpha(s[k]) || md_digit(s[k]) || s[k] == '-')) k++;
  Str name = sub(s, name_start, k - name_start);
  if (close) {
    while (k < n && md_sp(s[k])) k++;
    if (k >= n || s[k] != '>') return false;
    *tag = {name, k + 1, true, false};
    return true;
  }
  for (;;) {
    usize ws = k;
    while (k < n && md_sp(s[k])) k++;
    if (k >= n) return false;
    if (s[k] == '>') {
      *tag = {name, k + 1, false, false};
      return true;
    }
    if (s[k] == '/') {
      if (k + 1 >= n || s[k + 1] != '>') return false;
      *tag = {name, k + 2, false, true};
      return true;
    }
    char c = s[k];
    if (k == ws || !(md_alpha(c) || c == '_' || c == ':')) return false;
    while (k < n && (md_alpha(s[k]) || md_digit(s[k]) || s[k] == '_' || s[k] == '.' || s[k] == ':' || s[k] == '-')) k++;
    usize after_name = k;
    while (k < n && md_sp(s[k])) k++;
    if (k >= n || s[k] != '=') {
      k = after_name;
      continue;
    }
    k++;
    while (k < n && md_sp(s[k])) k++;
    if (k >= n) return false;
    char q = s[k];
    if (q == '"' || q == '\'') {
      for (k++; k < n && s[k] != q; k++)
        if (s[k] == '<' || s[k] == '\n') return false;
      if (k >= n) return false;
      k++;
    } else {
      usize value_start = k;
      while (k < n && !md_sp(s[k]) && s[k] != '"' && s[k] != '\'' && s[k] != '=' && s[k] != '<' && s[k] != '>' && s[k] != '`' &&
             s[k] != '\n')
        k++;
      if (k == value_start) return false;
    }
  }
}

// The CommonMark HTML block type (1 to 7) that line starts, or 0. A lone <br> is left to paragraphs
// (it is how a paragraph holding only a hard break is written).
u32 md_html_block_kind(Str line) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  Str s = sub(line, k);
  if (s.len() < 2 || s[0] != '<') return 0;
  if (starts_with(s, "<!--")) return 2;
  if (s[1] == '?') return 3;
  if (starts_with(s, "<![CDATA[")) return 5;
  if (s[1] == '!') return s.len() > 2 && md_alpha(s[2]) ? 4 : 0;
  usize a = s[1] == '/' ? 2 : 1;
  usize e = a;
  while (e < s.len() && (md_alpha(s[e]) || md_digit(s[e]))) e++;
  Str name = sub(s, a, e - a);
  bool ends = e == s.len() || md_sp(s[e]) || s[e] == '>';
  if (a == 1 && ends && md_name_in(name, kMdHtmlRaw)) return 1;
  if ((ends || starts_with(sub(s, e), "/>")) && md_name_in(name, kMdHtmlBlock)) return 6;
  MdHtmlTag tag;
  if (md_html_tag(s, 0, &tag) && md_blank(sub(s, tag.end)) && !md_name_in(tag.name, kMdHtmlRaw) && !md_name_is(tag.name, "br"))
    return 7;
  return 0;
}

// Whether line holds the end of an HTML block of type 1 to 5.
bool md_html_block_ends(u32 kind, Str line) {
  if (kind == 2) return find(line, "-->") >= 0;
  if (kind == 3) return find(line, "?>") >= 0;
  if (kind == 4) return find(line, '>') >= 0;
  if (kind == 5) return find(line, "]]>") >= 0;
  for (isize at = find(line, "</"); at >= 0; at = find(line, "</", (usize)at + 2)) {
    usize e = (usize)at + 2;
    while (e < line.len() && md_alpha(line[e])) e++;
    if (e < line.len() && line[e] == '>' && md_name_in(sub(line, (usize)at + 2, e - (usize)at - 2), kMdHtmlRaw)) return true;
  }
  return false;
}

bool md_html_block_start(Str line, MdBlockParser&) {
  u32 kind = md_html_block_kind(line);
  return kind && kind != 7;
}

bool md_html_tag_start(Str line, MdBlockParser&) { return md_html_block_kind(line) == 7; }

// Markdown reads these in inline HTML text, so they are written as character references.
bool md_html_inline_ref(const MdEngine* engine, char c) {
  if (c == '&' || c == '#' || c == ';' || !md_punct(c)) return false;
  return engine->has_rules(c) || c == '\\' || c == '`' || c == '*' || c == '_' || c == '[' || c == ']' || c == '~' || c == '|' ||
         c == '!' || c == '<' || c == '>';
}

// Rendered HTML on one line: line breaks in text and attribute values become character references
// (an HTML block ends at a blank line). With engine (inline HTML), so does markdown punctuation.
void md_html_pack(Str html, const MdEngine* engine, String& out) {
  bool in_tag = false;
  char quote = 0;
  for (usize i = 0; i < html.len(); i++) {
    char c = html[i];
    if (in_tag && !quote) {
      if (c == '>') in_tag = false;
      else if (c == '"' || c == '\'') quote = c;
      out.append(c == '\n' || c == '\r' || c == '\t' ? ' ' : c);
      continue;
    }
    if (quote && c == quote) {
      quote = 0;
      out.append(c);
      continue;
    }
    if (!in_tag && c == '<') {
      in_tag = true;
      out.append(c);
      continue;
    }
    if (c == '\n' || c == '\r' || (engine && md_html_inline_ref(engine, c))) out.appendf("&#%d;", (int)(u8)c);
    else out.append(c);
  }
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Writing

namespace {

// Escapes a line start that would read as block syntax.
void md_escape_line_start(Str line, String& out) {
  usize at = 0;
  while (at < line.len() && md_sp(line[at])) at++;
  isize off = -1;
  if (at < line.len()) {
    char c = line[at];
    auto ends = [&](usize k) { return k >= line.len() || md_sp(line[k]); };
    if (c == '#') {
      usize k = at;
      while (k < line.len() && line[k] == '#') k++;
      if (k - at <= 6 && ends(k)) off = (isize)at;
    } else if ((c == '>' || c == '+' || c == '-') && ends(at + 1)) {
      off = (isize)at;
    } else if (md_digit(c)) {
      usize k = at;
      while (k < line.len() && md_digit(line[k])) k++;
      if (k - at <= 9 && k < line.len() && (line[k] == '.' || line[k] == ')') && ends(k + 1)) off = (isize)k;
    }
    if (off < 0 && (c == '-' || c == '*' || c == '_')) {
      u32 count = 0;
      bool ok = true;
      for (usize k = at; k < line.len() && ok; k++) {
        if (line[k] == c) count++;
        else ok = md_sp(line[k]);
      }
      if (ok && count >= 3) off = (isize)at;
    }
    if (off < 0 && c == '=') {
      usize k = at;
      while (k < line.len() && line[k] == '=') k++;
      if (md_blank(sub(line, k))) off = (isize)at;
    }
    if (off < 0 && starts_with(sub(line, at), "```")) {
      usize k = at;
      while (k < line.len() && line[k] == '`') k++;
      if (find(sub(line, k), '`') < 0) off = (isize)at;
    }
    if (off < 0 && starts_with(sub(line, at), "~~~")) off = (isize)at;
  }
  if (off < 0) {
    out.append(line);
    return;
  }
  out.append(sub(line, 0, (usize)off));
  out.append('\\');
  out.append(sub(line, (usize)off));
}

// Whitespace written as character references (it would otherwise collapse or block a delimiter).
void md_edge_space(Str ws, String& out) {
  for (char c : ws) out.append(c == '\t' ? Str("&#9;") : Str("&#32;"));
}

bool md_refilled(const Node* parent, i32 index) {
  Array<const Node*> rest;
  parent->for_each([&](const Node* child, i32, i32 i) {
    if (i != index) rest.push(child);
  });
  Fragment frag = Fragment::from_array(Slice<const Node* const>(rest.data, rest.len));
  return !parent->type->valid_content(frag);
}

}  // namespace

struct MdWriterImpl {
  const MdEngine* engine;
  Array<i32> path;
  struct Entry {
    Array<i32> path;
    String type;
    String reason;
    String fallback;
  };
  Array<Entry> losses;
  // Set by blocks() for the next block() when a blank line (or the end of the container) follows
  // it, which an HTML block needs.
  bool html_block = false;
};

// Whether md parses back to exactly node (one block, or one inline node) without losses.
static bool md_html_reads_back(const MdEngine* engine, Str md, const Node* node);

namespace {

// node as a raw HTML block (its toDOM markup) that reads back as the same node, or false.
bool md_block_html(const MdEngine* engine, const Node* node, String& out) {
  if (is_unknown(node)) return false;
  LossLog log;
  String html;
  render_html_fragment(html, Fragment::from_node(node), engine->schema, &log);
  if (log.list.len || !html.len()) return false;
  String packed;
  md_html_pack(html.str(), nullptr, packed);
  Str s = packed.str();
  MdHtmlTag tag;
  // <details lines count as toggle nesting inside toggle bodies.
  if (!md_html_tag(s, 0, &tag) || tag.close || md_name_is(tag.name, "details")) return false;
  String md;
  if (md_name_in(tag.name, kMdHtmlRaw)) {
    if (!md_html_block_ends(1, s)) return false;
    md.append(s);
  } else if (md_name_in(tag.name, kMdHtmlBlock) || tag.end == s.len()) {
    md.append(s);
  } else {
    // Any other element starts a block only as a lone open tag on the first line.
    Str rest = sub(s, tag.end);
    if (starts_with(rest, "<details")) return false;
    md.append(sub(s, 0, tag.end));
    md.append('\n');
    md.append(rest);
  }
  isize nl = find(md.str(), '\n');
  if (!md_html_block_kind(nl < 0 ? md.str() : sub(md.str(), 0, (usize)nl)) || !md_html_reads_back(engine, md.str(), node))
    return false;
  out.append(md.str());
  return true;
}

// An inline node (or text with the marks it keeps) as one inline HTML element that reads back as
// the same node, or false.
bool md_inline_html(const MdEngine* engine, const Node* node, String& out) {
  if (!node->is_text() && is_unknown(node)) return false;
  LossLog log;
  String html;
  render_html_fragment(html, Fragment::from_node(node), engine->schema, &log);
  if (log.list.len || !html.len()) return false;
  String packed;
  md_html_pack(html.str(), engine, packed);
  Str s = packed.str();
  MdHtmlTag tag;
  // Block names would start an HTML block at a line start.
  if (!md_html_tag(s, 0, &tag) || tag.close || md_name_is(tag.name, "br") || md_name_in(tag.name, kMdHtmlRaw) ||
      md_name_in(tag.name, kMdHtmlBlock))
    return false;
  if (!md_html_reads_back(engine, s, node)) return false;
  out.append(s);
  return true;
}

}  // namespace

void MdWriter::loss(Str type, Str reason, Str fallback) {
  MdWriterImpl::Entry& e = impl->losses.emplace();
  e.path.append(impl->path.data, impl->path.len);
  e.type.append(type);
  e.reason.append(reason);
  e.fallback.append(fallback);
}

bool MdWriter::defaults_except(const Node* node, Slice<const Str> handled) {
  Slice<const AttrDef> defs = node->type->attrs;
  for (u32 i = 0; i < defs.len; i++) {
    bool skip = false;
    for (Str h : handled) skip = skip || h == defs[i].name;
    if (skip) continue;
    const Attrs* a = node->attrs();
    if (!defs[i].has_default || (a && (*a)[i] != defs[i].default_value)) return false;
  }
  return true;
}

void MdWriter::blocks(const Node* parent, String& out, bool tight) {
  i32 n = parent->child_count();
  for (i32 i = 0; i < n; i++) {
    if (i) out.append(tight ? Str("\n") : Str("\n\n"));
    impl->html_block = !tight || i == n - 1;
    block(parent->child(i), parent, i, out);
  }
}

void MdWriter::block(const Node* node, const Node* parent, i32 index, String& out) {
  Array<i32>& path = impl->path;
  u32 depth = path.len;
  path.push(index);
  bool html_ok = impl->html_block;
  impl->html_block = false;
  u32 mark = impl->losses.len;
  const MdEngine* engine = impl->engine;
  const MdNodeEntry* writer = engine->node_writers.find(node->type->name);
  usize start = out.len();
  bool ok = false;
  if (node->type == engine->paragraph_type && !writer) {
    if (defaults_except(node, {})) {
      inline_content(node, out);
      ok = true;
      if (out.len() == start && !md_refilled(parent, index)) loss(node->type->name, "Empty paragraphs are not kept in markdown");
    }
  } else if (writer && !node->is_inline()) {
    const void* saved = user;
    user = writer->user;
    ok = writer->write(node, *this, parent, index, out);
    user = saved;
    if (!ok) {
      while (impl->losses.len > mark) impl->losses.pop();
      out.buf.resize(start ? (u32)start + 1 : 0);
      if (start) out.buf[(u32)start] = 0;
    }
  }
  path.resize(depth + 1);
  if (!ok && html_ok && md_block_html(engine, node, out)) {
    loss(node->type->name,
         writer ? Str("Not representable in markdown, written as HTML") : Str("No markdown syntax, written as HTML"), "html");
  } else if (!ok) {
    loss(node->type->name, writer ? Str("Not representable in markdown") : Str("No markdown syntax"), "json");
    out.append("```inkwell\n");
    write_node_json(out, node);
    out.append("\n```");
  }
  path.resize(depth);
}

void MdWriter::escape(Str text, String& out) {
  const MdEngine* engine = impl->engine;
  usize run = 0;
  for (usize i = 0; i < text.len();) {
    u8 c = (u8)text[i];
    usize n = engine->escape_at(text, i);
    if (n) {
      out.append(sub(text, run, i - run));
      out.append('\\');
      out.append(sub(text, i, n));
      i += n;
      run = i;
      continue;
    }
    // Whitespace other than space and tab (no-break space, em space...) stays visible and exact.
    if (c != ' ' && c != '\t' && (c < 0x80 ? (c == '\n' || c == '\r' || c == '\v' || c == '\f') : md_space(md_cp_at(text, i)))) {
      u32 cp = md_cp_at(text, i);
      usize len = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
      out.append(sub(text, run, i - run));
      if (cp == 0xA0) out.append("&nbsp;");
      else out.appendf("&#x%x;", cp);
      i += len;
      run = i;
      continue;
    }
    i++;
  }
  out.append(sub(text, run));
}

void MdWriter::indent(Str text, Str first, Str rest, String& out) {
  out.append(first);
  for (usize i = 0;;) {
    isize nl = find(text, '\n', i);
    usize end = nl < 0 ? text.len() : (usize)nl;
    if (i) {
      out.append('\n');
      if (end > i) out.append(rest);
    }
    out.append(sub(text, i, end - i));
    if (nl < 0) return;
    i = end + 1;
  }
}

void MdWriter::url(Str href, String& out) {
  bool plain = href.len() > 0;
  for (usize i = 0; i < href.len() && plain; i++) {
    char c = href[i];
    plain = !(c == '(' || c == ')' || c == '<' || c == '>' || c == '\\' || md_space(md_cp_at(href, i)));
  }
  if (plain) {
    out.append(href);
    return;
  }
  out.append('<');
  for (char c : href) {
    if (c == '<' || c == '>' || c == '\\') out.append('\\');
    if (c == '\n') out.append("%0A");
    else if (c == '\r') out.append("%0D");
    else out.append(c);
  }
  out.append('>');
}

void MdWriter::title(const Value& t, String& out) {
  if (t.is_null()) return;
  String text;
  if (t.is_string()) text.append(t.str());
  else append_value(text, t);
  if (!text.len()) return;
  out.append(" \"");
  for (char c : text.str()) {
    if (c == '"' || c == '\\') out.append('\\');
    out.append(c);
  }
  out.append('"');
}

// A value in an attribute block: bare when it reads back as the same string.
static void md_attr_value(const Value& v, String& out) {
  if (v.kind == ValueKind::Number || v.kind == ValueKind::Bool || v.kind == ValueKind::Null) {
    write_value_json(out, v);
    return;
  }
  Str s = v.str();
  bool bare = s.len() && (md_alpha(s[0]) || s[0] == '_') && s != Str("true") && s != Str("false") && s != Str("null");
  for (usize i = 1; i < s.len() && bare; i++) {
    char c = s[i];
    bare = md_alpha(c) || md_digit(c) || c == '_' || c == '.' || c == ':' || c == '/' || c == '#' || c == '-';
  }
  if (bare) out.append(s);
  else json::write_string(out, s);
}

void MdWriter::attrs(Slice<const MdAttr> values, Str cls, String& out) {
  if (!values.len && !cls.len()) return;
  out.append('{');
  bool first = true;
  if (cls.len()) {
    out.append('.');
    out.append(cls);
    first = false;
  }
  for (const MdAttr& a : values) {
    if (!first) out.append(' ');
    first = false;
    out.append(a.key);
    out.append('=');
    md_attr_value(a.value, out);
  }
  out.append('}');
}

namespace {

// Inline fallback, as HTML when it reads back, else JSON; keep: the marks the fallback holds (the
// others are written by the syntax around it).
void md_inline_fallback(MdWriter& w, const Node* node, const MarkSet* keep, Str reason, String& out) {
  Str type = keep ? (*keep)[0]->type->name : node->type->name;
  NodeRef kept = node->mark(keep);
  if (md_inline_html(w.impl->engine, kept.get(), out)) {
    String why(reason);
    why.append(", written as HTML");
    w.loss(type, why.str(), "html");
    return;
  }
  w.loss(type, reason, "json");
  String json;
  write_node_json(json, kept.get());
  String label;
  if (node->is_text()) label.append(node->text());
  else if (node->type->to_text) node->type->to_text(node, label);
  out.append("<span data-inkwell=\"");
  md_html_attr(out, json.str());
  out.append("\">");
  String escaped;
  w.escape(label.str(), escaped);
  for (char c : escaped.str()) out.append(c == '\n' ? ' ' : c);
  out.append("</span>");
}

}  // namespace

void MdWriter::inline_content(const Node* parent, String& final_out, const MdInlineOptions& options) {
  const MdEngine* engine = impl->engine;
  Array<i32>& path = impl->path;
  u32 depth = path.len;
  String out;
  Array<const Mark*> open;
  Array<String> closes;
  // Trailing whitespace of the previous text, written once it is known whether its marks close.
  String pending_ws;
  i32 n = parent->child_count();
  auto at_line_start = [&]() { return !out.len() || out.str()[out.len() - 1] == '\n'; };
  auto close_to = [&](u32 keep) {
    while (open.len > keep) {
      open.pop();
      out.append(closes.last().str());
      closes.pop();
    }
  };
  Array<const Mark*> delims, text_marks, fresh;
  Array<const Mark*> raw;
  String body;
  for (i32 i = 0; i < n; i++) {
    const Node* child = parent->child(i);
    path.push(i);
    delims.clear();
    text_marks.clear();
    raw.clear();
    for (u32 k = 0; k < set_count(child->marks); k++) {
      const Mark* m = (*child->marks)[k];
      const MdMarkEntry* w = engine->mark_writers.find(m->type->name);
      if (!w) raw.push(m);
      else if (w->syntax->text && child->is_text()) text_marks.push(m);
      else delims.push(m);
    }
    bool is_break = child->type == engine->linebreak;
    if (child->is_text() && !child->marks && md_blank(child->text())) {
      // Unmarked whitespace ends every open mark; it is written once the next child is known.
      if (open.len) {
        if (pending_ws.len()) md_edge_space(pending_ws.str(), out);
        pending_ws.clear();
        close_to(0);
      }
      pending_ws.append(child->text());
      path.pop();
      continue;
    }
    u32 keep = 0;
    auto in = [](const Array<const Mark*>& list, const Mark* m) {
      for (const Mark* x : list)
        if (x == m) return true;
      return false;
    };
    while (keep < open.len && in(delims, open[keep])) keep++;
    // Whitespace next to a delimiter would stop it from opening or closing, so whitespace at the edge
    // of a mark is written as character references inside the delimiters.
    if (pending_ws.len() && open.len > keep) {
      md_edge_space(pending_ws.str(), out);
      pending_ws.clear();
    }
    close_to(keep);
    body.clear();
    Str lead, trail;
    if (raw.len) {
      MarkSetRef keep_set = mark_set_from(Slice<const Mark* const>(raw.data, raw.len));
      md_inline_fallback(*this, child, keep_set.get(), "Mark has no markdown syntax", body);
    } else if (child->is_text()) {
      Str text = child->text();
      if (text_marks.len) {
        String cur(text);
        for (const Mark* m : text_marks) {
          const MdMarkEntry* w = engine->mark_writers.find(m->type->name);
          String next;
          const void* saved = user;
          user = w->user;
          w->syntax->text(cur.str(), m, *this, next);
          user = saved;
          cur = move(next);
        }
        body.append(cur.str());
      } else if (md_blank(text)) {
        md_edge_space(text, body);
      } else {
        usize s = 0, e = text.len();
        while (s < e && md_sp(text[s])) s++;
        while (e > s && md_sp(text[e - 1])) e--;
        lead = sub(text, 0, s);
        trail = sub(text, e);
        escape(sub(text, s, e - s), body);
      }
    } else if (is_break) {
      body.append(i == n - 1 || options.hard_break.len() ? (options.hard_break.len() ? options.hard_break : Str("<br>"))
                                                         : Str("\\\n"));
    } else {
      const MdNodeEntry* writer = engine->node_writers.find(child->type->name);
      u32 mark = impl->losses.len;
      bool ok = false;
      if (writer) {
        const void* saved = user;
        user = writer->user;
        ok = writer->write(child, *this, parent, i, body);
        user = saved;
      }
      if (!ok) {
        while (impl->losses.len > mark) impl->losses.pop();
        body.clear();
        md_inline_fallback(*this, child, nullptr, writer ? Str("Not representable in markdown") : Str("No markdown syntax"),
                           body);
      }
    }
    fresh.clear();
    for (const Mark* m : delims)
      if (!in(open, m)) fresh.push(m);
    // Whitespace at a line start or before a backslash break would be dropped by readers.
    bool backslash_break = is_break && body.str() == Str("\\\n");
    auto plain_ws = [&](Str ws) {
      if (at_line_start() || backslash_break) md_edge_space(ws, out);
      else out.append(ws);
    };
    if (pending_ws.len()) plain_ws(pending_ws.str());
    pending_ws.clear();
    if (fresh.len) {
      if (fresh.len > 1) {
        // Longer-running marks open first (outside), then by rank.
        auto extent = [&](const Mark* m) {
          i32 k = i + 1;
          while (k < n && is_in_set(m, parent->child(k)->marks)) k++;
          return k;
        };
        auto rank = [&](const Mark* m) { return engine->mark_writers.find(m->type->name)->syntax->rank; };
        for (u32 a = 1; a < fresh.len; a++) {
          const Mark* v = fresh[a];
          u32 b = a;
          while (b > 0 &&
                 (extent(fresh[b - 1]) < extent(v) || (extent(fresh[b - 1]) == extent(v) && rank(fresh[b - 1]) > rank(v)))) {
            fresh[b] = fresh[b - 1];
            b--;
          }
          fresh[b] = v;
        }
      }
      for (const Mark* m : fresh) {
        const MdMarkEntry* w = engine->mark_writers.find(m->type->name);
        const void* saved = user;
        user = w->user;
        if (w->syntax->open_fn) w->syntax->open_fn(m, *this, out);
        else out.append(w->syntax->open);
        String& close = closes.emplace();
        if (w->syntax->close_fn) w->syntax->close_fn(m, *this, close);
        else close.append(w->syntax->close);
        user = saved;
        open.push(m);
      }
      if (lead.len()) md_edge_space(lead, out);
    } else if (lead.len()) {
      plain_ws(lead);
    }
    out.append(body.str());
    pending_ws.append(trail);
    path.resize(depth);
  }
  if (pending_ws.len() && open.len) {
    md_edge_space(pending_ws.str(), out);
    pending_ws.clear();
  }
  close_to(0);
  if (pending_ws.len()) md_edge_space(pending_ws.str(), out);
  // Lines that start with block syntax get escaped (the first line, and lines after hard breaks).
  Str all = out.str();
  for (usize i = 0; i < all.len();) {
    isize nl = find(all, '\n', i);
    usize end = nl < 0 ? all.len() : (usize)nl;
    if (i) final_out.append('\n');
    md_escape_line_start(sub(all, i, end - i), final_out);
    if (nl < 0) break;
    i = end + 1;
  }
}

// ---------------------------------------------------------------------------------------------
// Parsing

// Raw inline HTML elements of the source being parsed: one scan matches open and closing tags (nested
// parses of substrings reuse it), and each element's parse is kept.
struct MdHtmlMemo {
  Str base;
  bool valid = false;
  HashMap<u64, u32> ends;    // open tag offset in base: the offset after its element
  HashMap<u64, i32> parsed;  // open tag offset: index in frags, -1 when it does not read as inline content
  Array<Fragment> frags;
  usize budget = 0;  // bytes left for parsing elements (bounds nested elements that do not read)
};

constexpr u32 kMdMaxBlockDepth = 64;
constexpr u32 kMdMaxInlineDepth = 64;

struct MdContext {
  const MdEngine* engine;
  LossLog losses;
  i32 index = 0;
  const Str* top_lines = nullptr;
  // Where each top-level block starts: its first line and the count of nodes made before it.
  struct TopBlock {
    u32 line;
    u32 nodes;
  };
  Array<TopBlock>* top_blocks = nullptr;
  Arena arena{};  // text kept for the parse
  MdContext* probe_ctx = nullptr;
  MdInlineParser* probe_parser = nullptr;
  MdContext* owner = nullptr;  // for a probe's context: the context it looks ahead for
  u32 block_depth = 0;
  u32 inline_depth = 0;  // inline parses running (the HTML memo is reset when the outermost starts)
  MdHtmlMemo html;

  explicit MdContext(const MdEngine* e) : engine(e) {}
  ~MdContext() {
    if (probe_parser) heap_delete(probe_parser);
    if (probe_ctx) heap_delete(probe_ctx);
    arena_destroy(arena);
  }

  MdContext* root() {
    MdContext* c = this;
    while (c->owner) c = c->owner;
    return c;
  }

  // A parser for looking ahead: its output and losses are thrown away.
  MdInlineParser& probe() {
    if (!probe_parser) {
      probe_ctx = heap_new<MdContext>(engine);
      probe_ctx->owner = this;
      probe_parser = heap_new<MdInlineParser>();
      probe_parser->schema = engine->schema;
      probe_parser->ctx = probe_ctx;
    }
    return *probe_parser;
  }
};

namespace {

// Lines of text: \r\n, \r and \n end a line.
void md_split_lines(Str text, Array<Str>& out) {
  usize start = 0;
  for (usize i = 0; i < text.len(); i++) {
    if (text[i] != '\n' && text[i] != '\r') continue;
    out.push(sub(text, start, i - start));
    if (text[i] == '\r' && i + 1 < text.len() && text[i + 1] == '\n') i++;
    start = i + 1;
  }
  out.push(sub(text, start));
}

bool md_fallback_start(Str line, MdBlockParser&) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  return starts_with(sub(line, k), "```inkwell") && md_blank(sub(line, k + 10));
}

bool md_fence_close(Str line) {
  usize k = 0;
  while (k < line.len() && k < 3 && line[k] == ' ') k++;
  return starts_with(sub(line, k), "```") && md_blank(sub(line, k + 3));
}

bool md_fallback_parse(MdBlockParser& p, Array<NodeRef>& out) {
  u32 i = p.pos + 1;
  String body;
  while (i < p.lines.len && !md_fence_close(p.lines[i])) {
    body.append(p.lines[i++]);
    body.append('\n');
  }
  if (i >= p.lines.len) return false;
  Arena& a = scratch();
  ArenaScope scope(a);
  json::Value json;
  if (!json::parse(body.str(), a, &json)) return false;
  NodeRef node = load_node_json(p.schema, json, false, &p.ctx->losses);
  if (!node) return false;
  p.pos = i + 1;
  out.push(move(node));
  return true;
}

// Raw HTML up to the end of its block, read with the schema's parse rules.
bool md_html_block_parse(MdBlockParser& p, Array<NodeRef>& out) {
  u32 kind = md_html_block_kind(p.lines[p.pos]);
  if (!kind) return false;
  String html;
  u32 i = p.pos;
  if (kind <= 5) {
    while (i < p.lines.len) {
      Str line = p.lines[i++];
      html.append(line);
      html.append('\n');
      if (md_html_block_ends(kind, line)) break;
    }
  } else {
    for (; i < p.lines.len && !md_blank(p.lines[i]); i++) {
      html.append(p.lines[i]);
      html.append('\n');
    }
  }
  p.pos = i;
  LossLog log;
  Fragment content = parse_html_fragment(html.str(), p.schema, {.losses = &log});
  for (const Loss& l : log.list) p.loss(l.type.str(), l.reason.str(), l.fallback.str());
  content.for_each([&](const Node* node, i32, i32) { out.push(NodeRef(node)); });
  return true;
}
// Places content that does not match type directly: fills, wraps, or unwraps what does not fit.
struct MdFit {
  MdBlockParser& p;
  const NodeType* type;
  Array<NodeRef> out;
  const ContentMatch* match;

  void place(const Node* node) {
    if (const ContentMatch* next = match->match_type(node->type)) {
      out.push(NodeRef(node));
      match = next;
      return;
    }
    Fragment one = Fragment::from_node(node);
    Fragment fill;
    if (match->fill_before(one, false, &fill)) {
      Fragment all = fill.append(one);
      if (const ContentMatch* next = match->match_fragment(all)) {
        fill.for_each([&](const Node* f, i32, i32) { out.push(NodeRef(f)); });
        out.push(NodeRef(node));
        match = next;
        return;
      }
    }
    TypeList wrap;
    if (match->find_wrapping(node->type, &wrap)) {
      NodeRef wrapped(node);
      for (i32 i = wrap.count - 1; i >= 0 && wrapped; i--) {
        Fragment f = Fragment::from_node(wrapped.get());
        wrapped = wrap[i]->create_and_fill(nullptr, &f);
      }
      const ContentMatch* next = wrapped ? match->match_type(wrapped->type) : nullptr;
      if (next) {
        out.push(move(wrapped));
        match = next;
        return;
      }
    }
    String reason("Not allowed in ");
    reason.append(type->name);
    if (!node->is_leaf() && !node->is_text()) {
      p.loss(node->type->name, reason.str(), "content");
      node->for_each([&](const Node* child, i32, i32) { place(child); });
    } else {
      p.loss(node->type->name, reason.str());
    }
  }
};

}  // namespace

void MdBlockParser::loss(Str type, Str reason, Str fallback) {
  i32 path[1] = {ctx->index};
  ctx->losses.add({path, 1}, type, reason, fallback);
}

Str MdBlockParser::keep(Str text) {
  if (!text.len()) return Str();
  char* p = arena_array<char>(ctx->arena, text.len());
  memcpy(p, text.ptr, text.len());
  return Str(p, text.len());
}

static void md_run_blocks(MdBlockParser& p, Array<NodeRef>& out);

void MdBlockParser::parse_blocks(Slice<const Str> sub_lines, Array<NodeRef>& out) {
  MdBlockParser nested;
  nested.schema = schema;
  nested.lines = sub_lines;
  nested.ctx = ctx;
  md_run_blocks(nested, out);
}

void MdBlockParser::parse_inline(Str text, Array<NodeRef>& out, const MarkSet* marks) {
  MdInlineParser p;
  p.schema = schema;
  p.ctx = ctx;
  p.parse(text, marks);
  for (NodeRef& n : p.out) out.push(move(n));
}

bool MdBlockParser::interrupts(Str line) {
  const void* saved = user;
  bool found = false;
  for (const MdBlockEntry& e : ctx->engine->interrupting) {
    user = e.user;
    if (e.rule->start(line, *this)) {
      found = true;
      break;
    }
  }
  user = saved;
  return found;
}

NodeRef MdBlockParser::make(Str type, Slice<const AttrInit> attrs, Slice<const NodeRef> content) {
  const NodeType* t = schema->node_type(type);
  return t ? make(t, attrs, content) : NodeRef();
}

NodeRef MdBlockParser::make(const NodeType* t, Slice<const AttrInit> attrs, Slice<const NodeRef> content) {
  if (!t) return NodeRef();
  Array<AttrInit> known;
  for (const AttrInit& a : attrs)
    if (t->attr_index(a.name) >= 0) known.push(a);
  const char* err = nullptr;
  AttrsRef computed = t->compute_attrs(known.slice(), &err);
  if (err) return NodeRef();
  Fragment frag = Fragment::from_array(Slice<const Node* const>((const Node* const*)content.data, content.len));
  NodeRef node = t->create_and_fill(computed.get(), &frag);
  if (node || !content.len) return node;
  MdFit fit{*this, t, {}, t->content_match};
  for (const NodeRef& n : content) fit.place(n.get());
  Fragment fitted = Fragment::from_array(Slice<const Node* const>((const Node* const*)fit.out.data, fit.out.len));
  return t->create_and_fill(computed.get(), &fitted);
}

NodeRef MdBlockParser::paragraph(Slice<const NodeRef> content) {
  const NodeType* type = ctx->engine->paragraph_type;
  if (!type) {
    if (content.len) loss("paragraph", "No paragraph type");
    return NodeRef();
  }
  return make(type, {}, content);
}

static void md_paragraph_block(MdBlockParser& p, Array<NodeRef>& out) {
  const MdEngine* engine = p.ctx->engine;
  String text(p.lines[p.pos++]);
  while (p.pos < p.lines.len) {
    Str line = p.lines[p.pos];
    if (md_blank(line)) break;
    NodeRef under;
    for (const MdUnderlineEntry& u : engine->underlines) {
      p.user = u.user;
      under = u.fn(line, md_trim(text.str()), p);
      if (under) break;
    }
    p.user = nullptr;
    if (under) {
      p.pos++;
      out.push(move(under));
      return;
    }
    if (p.interrupts(line)) break;
    text.append('\n');
    text.append(line);
    p.pos++;
  }
  Array<NodeRef> content;
  p.parse_inline(md_trim(text.str()), content);
  NodeRef para = p.paragraph(content.slice());
  if (para) out.push(move(para));
}

static void md_run_blocks(MdBlockParser& p, Array<NodeRef>& out) {
  MdContext* root = p.ctx->root();
  const MdEngine* engine = p.ctx->engine;
  bool top = p.lines.data == p.ctx->top_lines;
  if (root->block_depth >= kMdMaxBlockDepth) {
    while (p.pos < p.lines.len) {
      if (md_blank(p.lines[p.pos])) {
        p.pos++;
        continue;
      }
      if (top) p.ctx->index = (i32)out.len;
      String text;
      while (p.pos < p.lines.len && !md_blank(p.lines[p.pos])) {
        Str trimmed = md_trim(p.lines[p.pos++]);
        if (text.len()) text.append(' ');
        text.append(trimmed);
      }
      NodeRef t = text_node(p.schema, text.str());
      NodeRef para = p.paragraph(Slice<const NodeRef>(&t, 1));
      if (para) out.push(move(para));
    }
    return;
  }
  root->block_depth++;
  while (p.pos < p.lines.len) {
    Str line = p.lines[p.pos];
    if (md_blank(line)) {
      p.pos++;
      continue;
    }
    if (top) {
      p.ctx->index = (i32)out.len;
      if (p.ctx->top_blocks) p.ctx->top_blocks->push({p.pos, out.len});
    }
    bool done = false;
    for (const MdBlockEntry& e : engine->blocks) {
      p.user = e.user;
      if (!e.rule->start(line, p)) continue;
      u32 save = p.pos;
      u32 count = out.len;
      bool ok = e.rule->parse(p, out);
      if (ok && p.pos > save) {
        done = true;
        break;
      }
      p.pos = save;
      while (out.len > count) out.pop();
    }
    p.user = nullptr;
    if (!done) md_paragraph_block(p, out);
  }
  root->block_depth--;
}

// ---------------------------------------------------------------------------------------------
// Inline parsing

void MdInlineParser::loss(Str type, Str reason, Str fallback) {
  i32 path[1] = {ctx->index};
  ctx->losses.add({path, 1}, type, reason, fallback);
}

void MdInlineParser::flush_text() {
  if (!open_text.len()) return;
  out.push(text_node(schema, open_text.str(), open_marks.get()));
  open_text.clear();
  open_marks = MarkSetRef();
}

void MdInlineParser::text(Str value, const MarkSet* marks) {
  if (!value.len()) return;
  if (open_text.len() && open_marks.get() != marks) flush_text();
  if (!open_text.len()) open_marks = MarkSetRef(marks);
  open_text.append(value);
}

void MdInlineParser::push(const Node* node, const MarkSet* marks) {
  MarkSetRef set(node->marks);
  for (u32 i = 0; i < set_count(marks); i++) set = add_to_set((*marks)[i], set.get());
  if (node->is_text()) {
    text(node->text(), set.get());
    return;
  }
  flush_text();
  out.push(set.get() == node->marks ? NodeRef(node) : node->mark(set.get()));
}

void MdInlineParser::plain(Str src, String& result) {
  if (ctx->owner) {
    result.append(src);
    return;
  }
  MdInlineParser p;
  p.schema = schema;
  p.ctx = ctx;
  p.parse(src, nullptr);
  for (const NodeRef& n : p.out) n->append_text_content(result);
}

bool MdInlineParser::mark(Str name, Slice<const AttrInit> attrs, const MarkSet* marks, MarkSetRef* result) {
  const MarkType* type = schema->mark_type(name);
  if (!type) return false;
  Array<AttrInit> known;
  for (const AttrInit& a : attrs)
    if (type->attr_index(a.name) >= 0) known.push(a);
  const char* err = nullptr;
  AttrsRef computed = type->compute_attrs(known.slice(), &err);
  if (err) return false;
  MarkRef m = type->create(computed.get());
  *result = add_to_set(m.get(), marks);
  return true;
}

void MdInlineParser::hard_break(const MarkSet* marks) {
  const NodeType* br = ctx->engine->linebreak;
  if (br) {
    flush_text();
    out.push(br->create(nullptr, nullptr, marks));
  } else {
    text(" ", marks);
  }
}

isize MdInlineParser::html(Str src, usize i, const MarkSet* marks, Str plain_text) {
  // <br\s*\/?> (any case)
  if (i + 3 <= src.len() && src[i] == '<' && (src[i + 1] | 32) == 'b' && (src[i + 2] | 32) == 'r') {
    usize k = i + 3;
    while (k < src.len() && md_space(md_cp_at(src, k)) && (u8)src[k] < 0x80) k++;
    if (k < src.len() && src[k] == '/') k++;
    if (k < src.len() && src[k] == '>') {
      text(plain_text, marks);
      hard_break(marks);
      return (isize)(k + 1);
    }
  }
  Str head = "<span data-inkwell=\"";
  if (!starts_with(sub(src, i), head)) return -1;
  usize vs = i + head.len();
  isize q = find(src, '"', vs);
  if (q < 0 || (usize)q + 1 >= src.len() || src[(usize)q + 1] != '>') return -1;
  isize close = find(src, "</span>", (usize)q + 2);
  if (close < 0) return -1;
  String decoded;
  md_decode_attr(sub(src, vs, (usize)q - vs), decoded);
  Arena& a = scratch();
  ArenaScope scope(a);
  json::Value json;
  if (!json::parse(decoded.str(), a, &json)) return -1;
  NodeRef node = load_node_json(schema, json, true, &ctx->losses);
  if (!node || !node->is_inline()) return -1;
  text(plain_text, marks);
  push(node.get(), marks);
  return close + 7;
}

namespace {

// Matches the open and closing tags of src (per tag name, innermost first) into memo.
void md_html_scan(MdHtmlMemo& memo, Str src) {
  memo.base = src;
  memo.valid = true;
  memo.ends = HashMap<u64, u32>();
  memo.parsed = HashMap<u64, i32>();
  memo.frags = Array<Fragment>();
  memo.budget = src.len() * 8 + 4096;
  struct Open {
    u32 at;
    u32 prev;  // 1 + the index of the enclosing open tag of the same name, 0 for none
  };
  Array<Open> opens;
  HashMap<u64, u32> heads;  // tag name: 1 + the index of its innermost open tag
  usize n = src.len();
  for (usize i = 0; i < n;) {
    char c = src[i];
    if (c == '\\' && i + 1 < n && md_punct(src[i + 1])) {
      i += 2;
      continue;
    }
    MdHtmlTag tag;
    if (c != '<' || !md_html_tag(src, i, &tag)) {
      i++;
      continue;
    }
    if (tag.close) {
      u32* head = heads.find(md_name_hash(tag.name));
      if (head && *head) {
        const Open& o = opens[*head - 1];
        memo.ends.set(o.at, (u32)tag.end);
        *head = o.prev;
      }
    } else if (tag.self_closing || md_name_in(tag.name, kMdHtmlVoid)) {
      memo.ends.set(i, (u32)tag.end);
    } else {
      u32& head = heads.get_or_add(md_name_hash(tag.name));
      opens.push({(u32)i, head});
      head = opens.len;
    }
    i = tag.end;
  }
}

// The end of the raw HTML element at src[i] when it reads as inline content (its nodes in *nodes),
// or -1.
isize md_html_element(MdInlineParser& p, Str src, usize i, const Fragment** nodes) {
  MdHtmlMemo& memo = p.ctx->root()->html;
  const char* base = memo.base.ptr;
  if (!memo.valid || src.ptr < base || src.ptr + src.len() > base + memo.base.len()) {
    md_html_scan(memo, src);
    base = src.ptr;
  }
  usize offset = (usize)(src.ptr - base);
  u64 at = offset + i;
  const u32* end = memo.ends.find(at);
  if (!end || *end > offset + src.len()) return -1;
  usize len = *end - at;
  i32 index = -1;
  if (const i32* known = memo.parsed.find(at)) {
    index = *known;
  } else {
    const NodeType* para = p.ctx->engine->paragraph_type;
    if (para && memo.budget >= len) {
      memo.budget -= len;
      LossLog log;
      Fragment content = parse_html_fragment(sub(src, i, len), p.schema, {.top_node = para, .losses = &log});
      bool ok = !log.list.len && content.child_count();
      content.for_each([&](const Node* node, i32, i32) { ok = ok && node->is_inline(); });
      if (ok) {
        memo.frags.push(move(content));
        index = (i32)memo.frags.len - 1;
      }
    }
    memo.parsed.set(at, index);
  }
  if (index < 0) return -1;
  *nodes = &memo.frags[(u32)index];
  return (isize)(i + len);
}

}  // namespace

isize MdInlineParser::skip(Str src, usize i) {
  MdContext* root = ctx->root();
  if (root->inline_depth >= kMdMaxInlineDepth) return -1;
  if (memo_src.ptr != src.ptr || memo_src.len() != src.len()) {
    memo_src = src;
    skip_memo.clear();
    no_closer.clear();
  }
  if (const isize* known = skip_memo.find(i)) return *known;
  root->inline_depth++;
  MdInlineParser& probe = ctx->probe();
  probe.out.clear();
  probe.open_text.clear();
  probe.open_marks = MarkSetRef();
  isize end = -1;
  if (src[i] == '<') end = probe.html(src, i, nullptr, Str());
  if (end <= (isize)i) {
    end = -1;
    const MdEngine* engine = ctx->engine;
    if ((u8)src[i] < 128) {
      for (u16 r : engine->by_char[(u8)src[i]]) {
        const MdInlineEntry& e = engine->inlines[r];
        probe.user = e.user;
        isize got = e.rule->parse(probe, src, i, nullptr);
        if (got > (isize)i) {
          end = got;
          break;
        }
      }
    }
  }
  if (end < 0 && src[i] == '<') {
    const Fragment* nodes = nullptr;
    end = md_html_element(*this, src, i, &nodes);
  }
  probe.out.clear();
  probe.open_text.clear();
  probe.open_marks = MarkSetRef();
  root->inline_depth--;
  skip_memo.set(i, end);
  return end;
}

isize MdInlineParser::closer(Str src, usize from, Str delim, u32 min_run) {
  // A small delimiter stack for runs of the delimiter character. Other inline syntax (code spans,
  // links, HTML, other delimiters) is skipped whole, so delimiters inside it never count.
  char d = delim[0];
  usize dl = delim.len();
  const MdEngine* engine = ctx->engine;
  if (memo_src.ptr != src.ptr || memo_src.len() != src.len()) {
    memo_src = src;
    skip_memo.clear();
    no_closer.clear();
  }
  u64 key = ((u64)(u8)d << 40) | ((u64)dl << 20) | min_run;
  const usize* bound = no_closer.find(key);
  if (bound && from >= *bound) return -1;
  Array<usize> stack;
  usize n = src.len();
  bool saw_close = false;
  usize i = from;
  while (i < n) {
    char c = src[i];
    if (c == '\\') {
      i += 2;
      continue;
    }
    if (c != d) {
      if (c == '<' || engine->has_rules(c)) {
        isize s = skip(src, i);
        if (s > (isize)i) {
          i = (usize)s;
          continue;
        }
      }
      i++;
      continue;
    }
    usize run_end = i + 1;
    while (run_end < n && src[run_end] == d) run_end++;
    usize len = run_end - i;
    if (len < min_run) {
      i = run_end;
      continue;
    }
    bool has_before = i > 0, has_after = run_end < n;
    bool before_space = has_before && md_space(md_cp_before(src, i));
    bool before_punct = has_before && md_punct(src[i - 1]);
    bool after_space = has_after && md_space(md_cp_at(src, run_end));
    bool after_punct = has_after && md_punct(src[run_end]);
    bool can_close = i > from && !before_space && (d != '_' || !has_after || after_space || after_punct);
    bool can_open = has_after && !after_space && (d != '_' || before_space || before_punct);
    usize rem = len;
    if (can_close) {
      if (len >= dl) saw_close = true;
      // Close inner openers first (innermost first), then this delimiter.
      while (rem > 0 && stack.len) {
        usize top = stack.last();
        stack.pop();
        if (top > rem) {
          stack.push(top - rem);
          rem = 0;
        } else {
          rem -= top;
        }
      }
      if (!stack.len && rem >= dl) {
        usize at = run_end - rem;
        if (rem == dl) return (isize)at;
        // A longer run that can also open: CommonMark's rule of 3 keeps `*a**b` an opener; otherwise
        // it closes with its first characters when the rest can open (`**a***b*`), else with its last.
        bool rule_of_3 = can_open && rem == len && (dl + len) % 3 == 0 && !(dl % 3 == 0 && len % 3 == 0);
        if (!rule_of_3) return can_open ? (isize)at : (isize)(run_end - dl);
      }
    }
    if (rem > 0 && can_open) stack.push(rem);
    i = run_end;
  }
  if (!saw_close && (!bound || from < *bound)) no_closer.set(key, from);
  return -1;
}

isize MdInlineParser::delimited(Str src, usize pos, Str delim, const MarkSet* inner, u32 min_run) {
  if (ctx->root()->inline_depth >= kMdMaxInlineDepth) return -1;
  usize len = delim.len();
  if (pos + len >= src.len() || md_space(md_cp_at(src, pos + len))) return -1;
  if (delim[0] == '_' && pos > 0 && !md_space(md_cp_before(src, pos)) && !md_punct(src[pos - 1])) return -1;
  isize end = closer(src, pos + len, delim, min_run);
  if (end <= (isize)(pos + len)) return -1;
  if (!ctx->owner) parse(sub(src, pos + len, (usize)end - pos - len), inner);
  return end + (isize)len;
}

void MdInlineParser::parse(Str src, const MarkSet* marks) {
  if (ctx->owner) return;
  const MdEngine* engine = ctx->engine;
  MdContext* root = ctx->root();
  if (root->inline_depth >= kMdMaxInlineDepth) {
    text(src, marks);
    if (!parse_depth) flush_text();
    return;
  }
  if (!root->inline_depth++) root->html.valid = false;
  parse_depth++;
  String plain_text;
  usize n = src.len();
  usize i = 0;
  while (i < n) {
    char ch = src[i];
    if (ch == '\\') {
      if (i + 1 < n && src[i + 1] == '\n') {
        text(plain_text.str(), marks);
        plain_text.clear();
        hard_break(marks);
        i += 2;
        while (i < n && md_sp(src[i])) i++;
        continue;
      }
      if (i + 1 < n && md_punct(src[i + 1])) {
        plain_text.append(src[i + 1]);
        i += 2;
        continue;
      }
    } else if (ch == '\n') {
      Str p = plain_text.str();
      usize k = p.len();
      while (k > 0 && md_sp(p[k - 1])) k--;
      bool hard = p.len() - k >= 2;
      if (k < p.len()) {
        plain_text.buf.resize((u32)(k + 1));
        plain_text.buf[(u32)k] = 0;
      }
      if (hard) {
        text(plain_text.str(), marks);
        plain_text.clear();
        hard_break(marks);
      } else {
        plain_text.append(' ');
      }
      i++;
      while (i < n && md_sp(src[i])) i++;
      continue;
    } else if (ch == '&') {
      usize len = md_entity(src, i, plain_text, false);
      if (len) {
        i += len;
        continue;
      }
    } else if (ch == '<') {
      isize end = html(src, i, marks, plain_text.str());
      if (end > (isize)i) {
        plain_text.clear();
        i = (usize)end;
        continue;
      }
    }
    if ((u8)ch < 128 && engine->by_char[(u8)ch].len) {
      if (plain_text.len()) {
        text(plain_text.str(), marks);
        plain_text.clear();
      }
      isize end = -1;
      const void* saved = user;
      for (u16 r : engine->by_char[(u8)ch]) {
        const MdInlineEntry& e = engine->inlines[r];
        user = e.user;
        end = e.rule->parse(*this, src, i, marks);
        if (end > (isize)i) break;
      }
      user = saved;
      if (end > (isize)i) {
        i = (usize)end;
        continue;
      }
    }
    if (ch == '<') {
      const Fragment* nodes = nullptr;
      isize end = md_html_element(*this, src, i, &nodes);
      if (end > (isize)i) {
        text(plain_text.str(), marks);
        plain_text.clear();
        nodes->for_each([&](const Node* node, i32, i32) { push(node, marks); });
        i = (usize)end;
        continue;
      }
    }
    plain_text.append(ch);
    i++;
  }
  text(plain_text.str(), marks);
  parse_depth--;
  if (!parse_depth) flush_text();
  root->inline_depth--;
}

static bool md_html_reads_back(const MdEngine* engine, Str md, const Node* node) {
  MdContext ctx(engine);
  Array<NodeRef> out;
  if (node->is_inline()) {
    MdInlineParser p;
    p.schema = engine->schema;
    p.ctx = &ctx;
    p.parse(md, nullptr);
    out = move(p.out);
  } else {
    Array<Str> lines;
    md_split_lines(md, lines);
    ctx.top_lines = lines.data;
    MdBlockParser p;
    p.schema = engine->schema;
    p.lines = lines.slice();
    p.ctx = &ctx;
    md_run_blocks(p, out);
  }
  return out.len == 1 && !ctx.losses.list.len && out[0]->eq(node);
}

// ---------------------------------------------------------------------------------------------
// Codec and format

namespace {

IW_INLINE bool md_eol(char c) { return c == '\n' || c == '\r'; }

// The first line end in text, or \n when it has none.
Str md_line_end(Str text) {
  for (usize i = 0; i < text.len(); i++) {
    if (text[i] == '\n') return "\n";
    if (text[i] == '\r') return i + 1 < text.len() && text[i + 1] == '\n' ? Str("\r\n") : Str("\r");
  }
  return "\n";
}

// md with each \n written as nl.
void md_append_lines(String& out, Str md, Str nl) {
  usize run = 0;
  if (nl != Str("\n")) {
    for (usize i = 0; i < md.len(); i++) {
      if (md[i] != '\n') continue;
      out.append(sub(md, run, i - run));
      out.append(nl);
      run = i + 1;
    }
  }
  out.append(sub(md, run));
}

// A blank line before the next block, unless out is empty.
void md_separate(String& out, Str nl) {
  if (!out.len()) return;
  out.append(nl);
  out.append(nl);
}

// The start of the first line of text[a, b) that is not blank, or b.
usize md_gap_from(Str text, usize a, usize b) {
  usize from = a;
  while (from < b && (md_sp(text[from]) || md_eol(text[from]))) from++;
  if (from == b) return b;
  while (from > a && !md_eol(text[from - 1])) from--;
  return from;
}

// The lines of text[a, b) from the first to the last that is not blank, without the line end after
// the last (empty when all are blank).
Str md_gap_core(Str text, usize a, usize b) {
  usize from = md_gap_from(text, a, b);
  if (from == b) return Str();
  usize to = b;
  while (md_sp(text[to - 1]) || md_eol(text[to - 1])) to--;
  while (to < b && !md_eol(text[to])) to++;
  return sub(text, from, to - from);
}

// The block whose first node is child i, or -1.
i32 md_block_at(Slice<const MdSourceBlock> blocks, u32 i) {
  u32 lo = 0, hi = (u32)blocks.len;
  while (lo < hi) {
    u32 mid = lo + (hi - lo) / 2;
    if (blocks[mid].first < i) lo = mid + 1;
    else hi = mid;
  }
  return lo < blocks.len && blocks[lo].first == i ? (i32)lo : -1;
}

void md_source_index(MdSource& s, const Node* doc) {
  s.at.clear();
  s.at.reserve((u32)doc->child_count());
  doc->for_each([&](const Node* child, i32, i32 i) { s.at.set(child, (u32)i); });
}

// s for a parse of text: each top-level block that made nodes, when the document's first children
// are the nodes parsed (s is left without a doc otherwise).
void md_source_fill(MdSource& s, const Node* doc, Str text, Slice<const Str> lines, Slice<const MdContext::TopBlock> tops,
                    Slice<const NodeRef> nodes) {
  s.doc = NodeRef();
  s.text = String(text);
  s.blocks.clear();
  s.at.clear();
  if (!doc || doc->inline_content() || text.len() > 0xFFFFFFFFu || (usize)doc->child_count() < nodes.len) return;
  for (u32 i = 0; i < nodes.len; i++)
    if (doc->child((i32)i) != nodes[i].get()) return;
  u32 line_count = (u32)lines.len, node_count = (u32)nodes.len;
  for (u32 k = 0; k < tops.len; k++) {
    u32 line = tops[k].line, first = tops[k].nodes;
    u32 next_line = k + 1 < tops.len ? tops[k + 1].line : line_count;
    u32 next_first = k + 1 < tops.len ? tops[k + 1].nodes : node_count;
    if (next_line <= line || next_line > line_count || next_first < first || next_first > node_count) {
      s.blocks.clear();
      return;
    }
    if (next_first == first) continue;
    while (next_line > line + 1 && md_blank(lines[next_line - 1])) next_line--;
    Str a = lines[line], b = lines[next_line - 1];
    s.blocks.push({(u32)(a.ptr - text.ptr), (u32)(b.ptr + b.len() - text.ptr), first, next_first - first});
  }
  md_source_index(s, doc);
  s.doc = NodeRef(doc);
}

// Child j of doc through the writer, into md (cleared first).
void md_write_block(MdWriter& w, const Node* doc, u32 j, String& md) {
  md.clear();
  w.impl->html_block = true;
  w.block(doc->child((i32)j), doc, (i32)j, md);
}

Array<Loss> md_writer_losses(const MdWriterImpl& impl) {
  LossLog log;
  for (const MdWriterImpl::Entry& l : impl.losses) log.add(l.path.slice(), l.type.str(), l.reason.str(), l.fallback.str());
  return move(log.list);
}

struct MdCodec final : Codec {
  MdEngine engine;

  MdCodec(const Schema* s, Slice<const void* const> contributions) : engine(s, contributions) {}

  Encoded encode(const Node* doc) override {
    Encoded e;
    MdWriterImpl impl{&engine};
    MdWriter w;
    w.schema = engine.schema;
    w.impl = &impl;
    if (doc->inline_content()) w.inline_content(doc, e.data);
    else w.blocks(doc, e.data);
    e.losses = md_writer_losses(impl);
    return e;
  }

  void parse(Str markdown, Array<NodeRef>& nodes, MdContext& ctx, Array<Str>& lines) {
    md_split_lines(markdown, lines);
    ctx.top_lines = lines.data;
    MdBlockParser p;
    p.schema = engine.schema;
    p.lines = lines.slice();
    p.ctx = &ctx;
    md_run_blocks(p, nodes);
  }

  Decoded decode(Str data) override { return decode_source(data, nullptr); }

  Decoded decode_source(Str data, MdSource* source) {
    Decoded d;
    String clean;
    if (!utf8_valid(data)) {
      utf8_scrub(clean, data);
      data = clean.str();
    }
    MdContext ctx(&engine);
    Array<MdContext::TopBlock> tops;
    if (source) ctx.top_blocks = &tops;
    Array<Str> lines;
    Array<NodeRef> nodes;
    parse(data, nodes, ctx, lines);
    const NodeType* top = engine.schema->top_node_type;
    MdBlockParser p;
    p.schema = engine.schema;
    p.ctx = &ctx;
    d.doc = p.make(top, {}, nodes.slice());
    if (!d.doc) d.doc = top->create_and_fill();
    if (!d.doc) d.error = "The schema cannot make an empty document";
    d.losses = move(ctx.losses.list);
    if (source) md_source_fill(*source, d.doc.get(), data, lines.slice(), tops.slice(), nodes.slice());
    return d;
  }

  // The writer's markdown for doc's blocks separated by blank lines, with nl line ends, no empty
  // blocks and a final line end when final_nl; spans gets where each child went.
  void write_plain(const Node* doc, Str nl, bool final_nl, String& out, Array<MdSourceBlock>& spans, Array<Loss>& losses) {
    MdWriterImpl impl{&engine};
    MdWriter w;
    w.schema = engine.schema;
    w.impl = &impl;
    String md;
    u32 count = (u32)doc->child_count();
    for (u32 j = 0; j < count; j++) {
      md_write_block(w, doc, j, md);
      if (!md.len()) continue;
      md_separate(out, nl);
      u32 start = (u32)out.len();
      md_append_lines(out, md.str(), nl);
      spans.push({start, (u32)out.len(), j, 1});
    }
    if (final_nl && out.len()) out.append(nl);
    losses = md_writer_losses(impl);
  }

  // r.encoded.data and spans for doc with src's bytes for each block doc holds (see
  // markdown_encode_source), and r.kept and r.replaced. With in_place, a changed child after the one
  // holding the block before a one-node block is written in that block's place, after its gap, and
  // the text of a source with no block goes before the children (else after them). Returns whether
  // either was.
  bool keep_blocks(const Node* doc, const MdSource& src, Str nl, bool final_nl, bool in_place, MdWriterImpl& impl,
                   MdSourceSave& r, Array<MdSourceBlock>& spans) {
    const Node* old = src.doc.get();
    Str text = src.text.str();
    Slice<const MdSourceBlock> blocks = src.blocks.slice();
    u32 n = (u32)blocks.len, count = (u32)doc->child_count();
    // unit[j]: the block child j is written as or in place of (-1: none). used[b]: 1 when its bytes
    // are kept, 2 when a changed child takes its place.
    Array<i32> unit;
    unit.resize(count);
    Array<u8> used;
    used.resize(n);
    for (u32 j = 0; j < count; j++) unit[j] = -1;
    // A block whose nodes doc holds in order. src holds the loaded document, so a child at a loaded
    // node's address is that node.
    for (u32 j = 0; j < count; j++) {
      const u32* i = src.at.find(doc->child((i32)j));
      i32 b = i ? md_block_at(blocks, *i) : -1;
      if (b < 0 || used[(u32)b] || count - j < blocks[(u32)b].count) continue;
      const MdSourceBlock& block = blocks[(u32)b];
      bool all = true;
      for (u32 k = 1; all && k < block.count; k++) {
        const u32* m = src.at.find(doc->child((i32)(j + k)));
        all = m && *m == block.first + k;
      }
      if (!all) continue;
      used[(u32)b] = 1;
      for (u32 k = 0; k < block.count; k++) unit[j + k] = b;
      j += block.count - 1;
    }
    // A child after the one holding block b - 1 (the first child for b = 0), with b a one-node block
    // doc does not hold: kept when equal to b's node (as after an undo), else written in b's place.
    bool placed = false;
    for (u32 j = 0; j < count; j++) {
      if (unit[j] >= 0 || (j && unit[j - 1] < 0)) continue;
      u32 b = j ? (u32)unit[j - 1] + 1 : 0;
      if (b >= n || used[b] || blocks[b].count != 1) continue;
      bool same = doc->child((i32)j)->eq(old->child((i32)blocks[b].first));
      if (!same && !in_place) continue;
      used[b] = same ? 1 : 2;
      unit[j] = (i32)b;
      placed = placed || !same;
    }

    String& out = r.encoded.data;
    // The gaps of the blocks from b on that doc does not hold, up to the next block it does (comments
    // stay after the block before them).
    auto carry = [&](u32 b) {
      for (; b < n && !used[b]; b++) {
        Str core = md_gap_core(text, b ? blocks[b - 1].end : 0, blocks[b].start);
        if (!core.len()) continue;
        md_separate(out, nl);
        out.append(core);
      }
    };
    // With no block the text is one gap: with in_place it goes before the first child written, as a
    // gap before block 0 would (a file's leading comments stay first), else it is the tail.
    Str head = !n && in_place ? md_gap_core(text, 0, text.len()) : Str();
    usize tail = n ? blocks[n - 1].end : 0;
    MdWriter w;
    w.schema = engine.schema;
    w.impl = &impl;
    String md;
    i32 last = -1;  // the block written last, when what follows it in the source may follow (else -2)
    carry(0);
    for (u32 j = 0; j < count; j++) {
      i32 u = unit[j];
      if (u >= 0 && j && unit[j - 1] == u) continue;  // the other nodes of a kept block
      bool keep = u >= 0 && used[(u32)u] == 1;
      if (!keep) md_write_block(w, doc, j, md);
      if (!keep && !md.len()) {
        if (u < 0) continue;
        Str core = md_gap_core(text, u ? blocks[(u32)u - 1].end : 0, blocks[(u32)u].start);
        if (core.len()) {
          md_separate(out, nl);
          out.append(core);
        }
        last = -2;
        carry((u32)u + 1);
        continue;
      }
      if (u < 0) {
        if (head.len()) {
          out.append(head);
          head = Str();
          tail = text.len();
          placed = true;  // after the children instead when this does not read back
        }
        md_separate(out, nl);
      } else {
        usize from = u ? blocks[(u32)u - 1].end : 0, to = blocks[(u32)u].start;
        if (last != u - 1) {
          md_separate(out, nl);
          from = md_gap_from(text, from, to);
        }
        out.append(sub(text, from, to - from));
      }
      u32 start = (u32)out.len();
      if (keep) out.append(sub(text, blocks[(u32)u].start, blocks[(u32)u].end - blocks[(u32)u].start));
      else md_append_lines(out, md.str(), nl);
      spans.push({start, (u32)out.len(), j, keep ? blocks[(u32)u].count : 1});
      last = u < 0 ? -2 : u;
      if (u >= 0) carry((u32)u + 1);
    }
    if (last == (i32)n - 1) {
      out.append(sub(text, tail));
    } else {
      Str core = md_gap_core(text, tail, text.len());
      if (core.len()) {
        md_separate(out, nl);
        out.append(core);
      }
      if (final_nl && out.len()) out.append(nl);
    }
    r.kept = 0;
    r.replaced.clear();
    for (u32 b = 0; b < n; b++) {
      if (used[b] == 1) r.kept++;
      else r.replaced.push(b);
    }
    return placed;
  }

  // encode_source with a source document. The result must read back as doc, or as the writer's
  // markdown for doc does (an empty paragraph reads back from neither); a changed block written in
  // another block's place is tried first, then after a blank line, then the writer's markdown. So is
  // the text of a source with no block before the children, then after them (an unclosed comment
  // takes in what follows it).
  void keep_source(const Node* doc, const MdSource& src, Str nl, bool final_nl, MdSourceSave& r, Array<MdSourceBlock>& spans) {
    String plain;
    Array<MdSourceBlock> plain_spans;
    Array<Loss> plain_losses;
    Decoded want;
    bool wrote_plain = false;
    for (u32 attempt = 0; attempt < 2; attempt++) {
      MdWriterImpl impl{&engine};
      r.encoded.data.clear();
      spans.clear();
      bool placed = keep_blocks(doc, src, nl, final_nl, attempt == 0, impl, r, spans);
      Decoded back = decode(r.encoded.data.str());
      bool ok = back.doc && back.doc->eq(doc);
      if (!ok && back.doc) {
        if (!wrote_plain) {
          write_plain(doc, nl, final_nl, plain, plain_spans, plain_losses);
          want = decode(plain.str());
          wrote_plain = true;
        }
        ok = want.doc && back.doc->eq(want.doc.get());
      }
      if (ok) {
        r.encoded.losses = md_writer_losses(impl);
        return;
      }
      if (!placed) break;
    }
    if (!wrote_plain) write_plain(doc, nl, final_nl, plain, plain_spans, plain_losses);
    r.encoded.data = move(plain);
    spans = move(plain_spans);
    r.encoded.losses = move(plain_losses);
    r.plain = true;
    r.kept = 0;
    r.replaced.clear();
  }

  MdSourceSave encode_source(const Node* doc, const MdSource& src, MdSource* saved) {
    MdSourceSave r;
    MdSource next;
    Str text = src.text.str();
    Str nl = md_line_end(text);
    bool final_nl = text.len() && md_eol(text[text.len() - 1]);
    const Node* old = src.doc.get();
    String& out = r.encoded.data;
    if (doc->inline_content()) {
      Encoded e = encode(doc);
      md_append_lines(out, e.data.str(), nl);
      if (final_nl && out.len()) out.append(nl);
      r.encoded.losses = move(e.losses);
      r.plain = true;
    } else if (old && doc->eq(old)) {
      out.append(text);
      r.kept = src.blocks.len;
      next.blocks.append(src.blocks.data, src.blocks.len);
    } else if (!old) {
      write_plain(doc, nl, final_nl, out, next.blocks, r.encoded.losses);
      r.plain = true;
    } else {
      keep_source(doc, src, nl, final_nl, r, next.blocks);
    }
    if (saved) {
      next.doc = NodeRef(doc);
      next.text = out.clone();
      if (!doc->inline_content()) md_source_index(next, doc);
      *saved = move(next);
    }
    return r;
  }

  Fragment fragment(Str markdown, LossLog* losses) {
    String clean;
    if (!utf8_valid(markdown)) {
      utf8_scrub(clean, markdown);
      markdown = clean.str();
    }
    MdContext ctx(&engine);
    Array<Str> lines;
    Array<NodeRef> nodes;
    parse(markdown, nodes, ctx, lines);
    if (losses) losses->add_all(ctx.losses);
    return Fragment::from_array(Slice<const Node* const>((const Node* const*)nodes.data, nodes.len));
  }
};

Codec* format_create_markdown(const Format*, const FormatContext& context) {
  return heap_new<MdCodec>(context.schema, context.contributions);
}

}  // namespace

const FormatKey kMarkdownKey = {"markdown"};
const Format kMarkdownFormat = {.name = "markdown", .key = &kMarkdownKey, .create = format_create_markdown};

Encoded markdown_from_fragment(const Configuration* config, const Fragment& fragment) {
  MdCodec* codec = (MdCodec*)codec_for(config, &kMarkdownFormat);
  const Schema* schema = codec->engine.schema;
  const Node* first = fragment.first_child();
  NodeRef holder;
  if (first && first->is_inline() && codec->engine.paragraph_type)
    holder = codec->engine.paragraph_type->create(nullptr, &fragment);
  if (!holder) holder = schema->top_node_type->create(nullptr, first && first->is_inline() ? nullptr : &fragment);
  return codec->encode(holder.get());
}

Fragment markdown_to_fragment(const Configuration* config, Str markdown, LossLog* losses) {
  return ((MdCodec*)codec_for(config, &kMarkdownFormat))->fragment(markdown, losses);
}

DocSlice markdown_to_slice(const Configuration* config, Str markdown) {
  Fragment content = markdown_to_fragment(config, markdown);
  return content.size() ? DocSlice::max_open(content, false) : DocSlice();
}

bool looks_like_markdown(const Configuration* config, Str text) {
  return ((MdCodec*)codec_for(config, &kMarkdownFormat))->engine.looks_like(text);
}

Decoded markdown_decode_source(const Configuration* config, Str markdown, MdSource* source) {
  return ((MdCodec*)codec_for(config, &kMarkdownFormat))->decode_source(markdown, source);
}

MdSourceSave markdown_encode_source(const Configuration* config, const Node* doc, const MdSource& source, MdSource* saved) {
  return ((MdCodec*)codec_for(config, &kMarkdownFormat))->encode_source(doc, source, saved);
}

}  // namespace iw::format
