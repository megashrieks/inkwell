// Light HTML DOM: tree builder, selectors, character references and the toDOM writer (see dom.h).
#include "format/dom.h"
#include "format/json.h"

namespace iw::format {

// ---------------------------------------------------------------------------------------------
// Characters and names

static IW_INLINE bool dom_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
static IW_INLINE bool dom_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static IW_INLINE bool dom_digit(char c) { return c >= '0' && c <= '9'; }
static IW_INLINE bool dom_word(char c) { return dom_alpha(c) || dom_digit(c) || c == '_' || c == '-'; }
static IW_INLINE char dom_lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static bool dom_ieq(Str a, Str b) {
  if (a.len() != b.len()) return false;
  for (usize i = 0; i < a.len(); i++)
    if (dom_lower(a[i]) != dom_lower(b[i])) return false;
  return true;
}

static bool dom_in(Str name, Slice<const Str> list) {
  for (Str s : list)
    if (s == name) return true;
  return false;
}

static Str dom_copy(Arena& a, Str s) {
  if (!s.len()) return Str();
  char* p = arena_array<char>(a, s.len());
  memcpy(p, s.ptr, s.len());
  return Str(p, s.len());
}

// s in lowercase (s itself when it has no uppercase letters).
static Str dom_lowercase(Arena& a, Str s) {
  usize i = 0;
  while (i < s.len() && !(s[i] >= 'A' && s[i] <= 'Z')) i++;
  if (i == s.len()) return s;
  char* p = arena_array<char>(a, s.len());
  for (usize k = 0; k < s.len(); k++) p[k] = dom_lower(s[k]);
  return Str(p, s.len());
}

static const Str kDomVoid[] = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "param", "source", "track", "wbr"};
static const Str kDomRaw[] = {"script", "style", "textarea", "title", "xmp", "noscript", "iframe", "noembed", "noframes"};
static const Str kDomTransparent[] = {"html", "head", "body"};
// Start tags that close an open <p>.
static const Str kDomClosesP[] = {"address", "article", "aside", "blockquote", "details", "div",  "dl", "fieldset", "figcaption", "figure",
                                  "footer",  "form",    "h1",    "h2",         "h3",      "h4",   "h5", "h6",       "header",     "hr",
                                  "li",      "main",    "nav",   "ol",         "p",       "pre",  "section", "table", "ul"};
// Elements an implied end tag search does not cross.
static const Str kDomScope[] = {"body", "div", "td", "th", "table", "blockquote", "section", "article", "aside", "details", "figure", "button", "template"};

// ---------------------------------------------------------------------------------------------
// Character references

struct DomEntity {
  Str name;
  Str text;
};

static const DomEntity kDomEntities[] = {
    {"amp", "&"},           {"lt", "<"},            {"gt", ">"},            {"quot", "\""},         {"apos", "'"},
    {"nbsp", "\xC2\xA0"},   {"copy", "\xC2\xA9"},   {"reg", "\xC2\xAE"},    {"trade", "\xE2\x84\xA2"}, {"hellip", "\xE2\x80\xA6"},
    {"mdash", "\xE2\x80\x94"}, {"ndash", "\xE2\x80\x93"}, {"lsquo", "\xE2\x80\x98"}, {"rsquo", "\xE2\x80\x99"}, {"ldquo", "\xE2\x80\x9C"},
    {"rdquo", "\xE2\x80\x9D"}, {"bull", "\xE2\x80\xA2"}, {"middot", "\xC2\xB7"}, {"times", "\xC3\x97"},  {"divide", "\xC3\xB7"},
    {"laquo", "\xC2\xAB"},  {"raquo", "\xC2\xBB"},  {"deg", "\xC2\xB0"},    {"euro", "\xE2\x82\xAC"}, {"pound", "\xC2\xA3"},
    {"yen", "\xC2\xA5"},    {"cent", "\xC2\xA2"},   {"sect", "\xC2\xA7"},   {"para", "\xC2\xB6"},    {"shy", "\xC2\xAD"},
    {"zwj", "\xE2\x80\x8D"}, {"zwnj", "\xE2\x80\x8C"}, {"ensp", "\xE2\x80\x82"}, {"emsp", "\xE2\x80\x83"}, {"thinsp", "\xE2\x80\x89"},
};

static void dom_put_utf8(String& out, u32 cp) {
  char b[4];
  u32 n;
  if (cp < 0x80) {
    b[0] = (char)cp;
    n = 1;
  } else if (cp < 0x800) {
    b[0] = (char)(0xC0 | (cp >> 6));
    b[1] = (char)(0x80 | (cp & 0x3F));
    n = 2;
  } else if (cp < 0x10000) {
    b[0] = (char)(0xE0 | (cp >> 12));
    b[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    b[2] = (char)(0x80 | (cp & 0x3F));
    n = 3;
  } else {
    b[0] = (char)(0xF0 | (cp >> 18));
    b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    b[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    b[3] = (char)(0x80 | (cp & 0x3F));
    n = 4;
  }
  out.append(Str(b, n));
}

static i32 dom_hex(char c) {
  if (dom_digit(c)) return c - '0';
  c = dom_lower(c);
  return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

void decode_entities(String& out, Str text) {
  usize i = 0;
  const usize n = text.len();
  while (i < n) {
    isize amp = find(text, '&', i);
    if (amp < 0) {
      out.append(sub(text, i));
      return;
    }
    out.append(sub(text, i, (usize)amp - i));
    usize j = (usize)amp + 1;
    bool done = false;
    if (j < n && text[j] == '#') {
      usize k = j + 1;
      bool hex = k < n && (text[k] == 'x' || text[k] == 'X');
      if (hex) k++;
      usize start = k;
      u32 code = 0;
      while (k < n && (hex ? dom_hex(text[k]) >= 0 : dom_digit(text[k]))) {
        if (k - start < 8) code = code * (hex ? 16 : 10) + (u32)(hex ? dom_hex(text[k]) : text[k] - '0');
        k++;
      }
      usize digits = k - start;
      if (digits >= 1 && digits <= (hex ? 6u : 7u) && k < n && text[k] == ';') {
        bool ok = code > 0 && code <= 0x10FFFF && (code < 0xD800 || code > 0xDFFF);
        dom_put_utf8(out, ok ? code : 0xFFFD);
        i = k + 1;
        done = true;
      }
    } else if (j < n && dom_alpha(text[j])) {
      usize k = j + 1;
      while (k < n && (dom_alpha(text[k]) || dom_digit(text[k]))) k++;
      usize len = k - j;
      if (len >= 2 && len <= 32 && k < n && text[k] == ';') {
        Str name = sub(text, j, len);
        for (const DomEntity& e : kDomEntities) {
          if (e.name == name) {
            out.append(e.text);
            i = k + 1;
            done = true;
            break;
          }
        }
      }
    }
    if (!done) {
      out.append('&');
      i = j;
    }
  }
}

void escape_html(String& out, Str text) {
  usize run = 0;
  for (usize i = 0; i < text.len(); i++) {
    char c = text[i];
    const char* rep = c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : nullptr;
    if (!rep) continue;
    out.append(sub(text, run, i - run));
    out.append(cstr(rep));
    run = i + 1;
  }
  out.append(sub(text, run));
}

void escape_attr(String& out, Str text) {
  usize run = 0;
  for (usize i = 0; i < text.len(); i++) {
    char c = text[i];
    const char* rep = c == '&' ? "&amp;" : c == '"' ? "&quot;" : c == '<' ? "&lt;" : nullptr;
    if (!rep) continue;
    out.append(sub(text, run, i - run));
    out.append(cstr(rep));
    run = i + 1;
  }
  out.append(sub(text, run));
}

// ---------------------------------------------------------------------------------------------
// Nodes

const Str* DomNode::attr(Str key) const {
  for (u32 i = 0; i < attr_count; i++)
    if (attrs[i].name == key) return &attrs[i].value;
  return nullptr;
}

bool DomNode::has_class(Str cls) const {
  const Str* v = attr("class");
  if (!v || !cls.len()) return false;
  Str s = *v;
  for (usize i = 0; i < s.len();) {
    while (i < s.len() && dom_space(s[i])) i++;
    usize j = i;
    while (j < s.len() && !dom_space(s[j])) j++;
    if (j > i && sub(s, i, j - i) == cls) return true;
    i = j;
  }
  return false;
}

const DomNode* DomNode::first_element() const {
  const DomNode* c = first;
  while (c && !c->is_element()) c = c->next;
  return c;
}

const DomNode* DomNode::next_element() const {
  const DomNode* c = next;
  while (c && !c->is_element()) c = c->next;
  return c;
}

// The node after n in document order inside root, or null.
static const DomNode* dom_following(const DomNode* n, const DomNode* root) {
  if (n->first) return n->first;
  while (n && n != root) {
    if (n->next) return n->next;
    n = n->parent;
  }
  return nullptr;
}

void DomNode::text_content(String& out) const {
  if (is_text()) {
    out.append(value);
    return;
  }
  for (const DomNode* n = first; n; n = dom_following(n, this))
    if (n->is_text()) out.append(n->value);
}

DomNode* dom_element(Arena& a, Str tag) {
  DomNode* el = arena_new<DomNode>(a);
  el->name = tag;
  return el;
}

static DomNode* dom_text_node(Arena& a, Str value) {
  DomNode* t = arena_new<DomNode>(a);
  t->kind = DomKind::Text;
  t->value = value;
  return t;
}

void dom_remove(DomNode* n) {
  DomNode* p = n->parent;
  if (!p) return;
  if (n->prev) n->prev->next = n->next;
  else p->first = n->next;
  if (n->next) n->next->prev = n->prev;
  else p->last = n->prev;
  n->parent = n->next = n->prev = nullptr;
}

void dom_insert_before(DomNode* parent, DomNode* child, DomNode* ref) {
  dom_remove(child);
  child->parent = parent;
  child->next = ref;
  child->prev = ref ? ref->prev : parent->last;
  if (child->prev) child->prev->next = child;
  else parent->first = child;
  if (ref) ref->prev = child;
  else parent->last = child;
}

void dom_unwrap(DomNode* el) {
  DomNode* parent = el->parent;
  if (!parent) return;
  while (el->first) dom_insert_before(parent, el->first, el);
  dom_remove(el);
}

void dom_set_attr(Arena& a, DomNode* el, Str name, Str value) {
  for (u32 i = 0; i < el->attr_count; i++) {
    if (el->attrs[i].name == name) {
      el->attrs[i].value = value;
      return;
    }
  }
  if (el->attr_count == el->attr_cap) {
    u32 cap = el->attr_cap ? el->attr_cap * 2 : 4;
    DomAttr* next = arena_array<DomAttr>(a, cap);
    if (el->attr_count) memcpy(next, el->attrs, el->attr_count * sizeof(DomAttr));
    el->attrs = next;
    el->attr_cap = cap;
  }
  el->attrs[el->attr_count++] = {name, value};
}

void dom_remove_attr(DomNode* el, Str name) {
  for (u32 i = 0; i < el->attr_count; i++) {
    if (el->attrs[i].name == name) {
      memmove(el->attrs + i, el->attrs + i + 1, (el->attr_count - i - 1) * sizeof(DomAttr));
      el->attr_count--;
      return;
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Selectors

namespace {

struct DomSelAttr {
  Str name;
  char op;  // 0: present, '=', '^', '$', '*', '~', '|'
  Str value;
};

struct DomCompound {
  Str tag;  // empty: any
  Slice<const Str> ids;
  Slice<const Str> classes;
  Slice<const DomSelAttr> attrs;
  char combinator;  // ' ' descendant or '>' child of the compound before it
};

}  // namespace

struct DomSelector {
  Slice<const Slice<const DomCompound>> alts;
};

namespace {

struct DomCompoundBuild {
  Str tag;
  Array<Str> ids;
  Array<Str> classes;
  Array<DomSelAttr> attrs;
  char combinator = ' ';
};

template<typename T> Slice<const T> dom_freeze(Arena& a, const Array<T>& list) {
  if (!list.len) return {};
  T* p = arena_array<T>(a, list.len);
  for (u32 i = 0; i < list.len; i++) p[i] = list[i];
  return Slice<const T>(p, list.len);
}

Slice<const DomCompound> dom_freeze_chain(Arena& a, Array<DomCompoundBuild>& chain) {
  DomCompound* p = arena_array<DomCompound>(a, chain.len);
  for (u32 i = 0; i < chain.len; i++) {
    DomCompoundBuild& b = chain[i];
    p[i] = {b.tag, dom_freeze(a, b.ids), dom_freeze(a, b.classes), dom_freeze(a, b.attrs), b.combinator};
  }
  return Slice<const DomCompound>(p, chain.len);
}

}  // namespace

const DomSelector* dom_selector(Str source, Arena& a) {
  Array<Slice<const DomCompound>> alts;
  Array<DomCompoundBuild> chain;
  bool open = false;  // the last compound of chain takes more simple selectors
  char combinator = ' ';
  const usize n = source.len();
  auto compound = [&]() -> DomCompoundBuild& {
    if (!open) {
      DomCompoundBuild& c = chain.emplace();
      c.combinator = chain.len > 1 ? combinator : ' ';
      combinator = ' ';
      open = true;
    }
    return chain.last();
  };
  auto ident = [&](usize& i) -> Str {
    usize s = i;
    while (i < n && dom_word(source[i])) i++;
    return sub(source, s, i - s);
  };
  for (usize i = 0; i < n;) {
    char c = source[i];
    if (dom_space(c)) {
      i++;
      open = false;
    } else if (c == ',') {
      if (!chain.len) return nullptr;
      alts.push(dom_freeze_chain(a, chain));
      chain.clear();
      open = false;
      combinator = ' ';
      i++;
    } else if (c == '>') {
      if (!chain.len) return nullptr;
      open = false;
      combinator = '>';
      i++;
    } else if (dom_alpha(c) || c == '*') {
      if (open) return nullptr;
      Str tag;
      if (c == '*') {
        i++;
      } else {
        tag = dom_lowercase(a, ident(i));
      }
      compound().tag = tag;
    } else if (c == '#' || c == '.') {
      i++;
      Str name = ident(i);
      if (!name.len()) return nullptr;
      if (c == '#') compound().ids.push(name);
      else compound().classes.push(name);
    } else if (c == '[') {
      i++;
      while (i < n && dom_space(source[i])) i++;
      usize s = i;
      while (i < n && (dom_word(source[i]) || source[i] == ':')) i++;
      if (i == s) return nullptr;
      DomSelAttr at{dom_lowercase(a, sub(source, s, i - s)), 0, Str()};
      while (i < n && dom_space(source[i])) i++;
      if (i < n && source[i] != ']') {
        char op = source[i];
        if (op == '=') {
          at.op = '=';
          i++;
        } else if ((op == '~' || op == '^' || op == '$' || op == '*' || op == '|') && i + 1 < n && source[i + 1] == '=') {
          at.op = op;
          i += 2;
        } else {
          return nullptr;
        }
        while (i < n && dom_space(source[i])) i++;
        if (i < n && (source[i] == '"' || source[i] == '\'')) {
          isize close = find(source, source[i], i + 1);
          if (close < 0) return nullptr;
          at.value = sub(source, i + 1, (usize)close - i - 1);
          i = (usize)close + 1;
        } else {
          usize v = i;
          while (i < n && source[i] != ']' && !dom_space(source[i])) i++;
          at.value = sub(source, v, i - v);
        }
        while (i < n && dom_space(source[i])) i++;
      }
      if (i >= n || source[i] != ']') return nullptr;
      i++;
      compound().attrs.push(at);
    } else {
      return nullptr;
    }
  }
  if (!chain.len) return nullptr;
  alts.push(dom_freeze_chain(a, chain));
  DomSelector* sel = arena_new<DomSelector>(a);
  sel->alts = dom_freeze(a, alts);
  return sel;
}

static bool dom_has_word(Str list, Str word) {
  for (usize i = 0; i < list.len();) {
    while (i < list.len() && dom_space(list[i])) i++;
    usize j = i;
    while (j < list.len() && !dom_space(list[j])) j++;
    if (j > i && sub(list, i, j - i) == word) return true;
    i = j;
  }
  return false;
}

static bool dom_match_compound(const DomNode* el, const DomCompound& c) {
  if (c.tag.len() && el->name != c.tag) return false;
  for (Str id : c.ids) {
    const Str* v = el->attr("id");
    if (!v || *v != id) return false;
  }
  for (Str cls : c.classes)
    if (!el->has_class(cls)) return false;
  for (const DomSelAttr& a : c.attrs) {
    const Str* v = el->attr(a.name);
    if (!v) return false;
    switch (a.op) {
      case 0: break;
      case '=':
        if (*v != a.value) return false;
        break;
      case '^':
        if (!a.value.len() || !starts_with(*v, a.value)) return false;
        break;
      case '$':
        if (!a.value.len() || !ends_with(*v, a.value)) return false;
        break;
      case '*':
        if (!a.value.len() || find(*v, a.value) < 0) return false;
        break;
      case '~':
        if (!dom_has_word(*v, a.value)) return false;
        break;
      case '|':
        if (*v != a.value && !(starts_with(*v, a.value) && v->len() > a.value.len() && (*v)[a.value.len()] == '-')) return false;
        break;
    }
  }
  return true;
}

static bool dom_match_chain(const DomNode* el, Slice<const DomCompound> chain, usize index) {
  if (!dom_match_compound(el, chain[index])) return false;
  if (index == 0) return true;
  char combinator = chain[index].combinator;
  for (const DomNode* p = el->parent; p && p->is_element(); p = p->parent) {
    if (dom_match_chain(p, chain, index - 1)) return true;
    if (combinator == '>') return false;
  }
  return false;
}

bool dom_matches(const DomNode* el, const DomSelector* sel) {
  if (!sel || !el->is_element()) return false;
  for (Slice<const DomCompound> chain : sel->alts)
    if (dom_match_chain(el, chain, chain.len - 1)) return true;
  return false;
}

bool DomNode::matches(Str selector) const {
  Arena& a = scratch();
  ArenaScope scope(a);
  return dom_matches(this, dom_selector(selector, a));
}

const DomNode* DomNode::query(Str selector) const {
  Arena& a = scratch();
  ArenaScope scope(a);
  const DomSelector* sel = dom_selector(selector, a);
  if (!sel) return nullptr;
  for (const DomNode* n = first; n; n = dom_following(n, this))
    if (n->is_element() && dom_matches(n, sel)) return n;
  return nullptr;
}

void DomNode::query_all(Str selector, Array<DomNode*>& out) const {
  Arena& a = scratch();
  ArenaScope scope(a);
  const DomSelector* sel = dom_selector(selector, a);
  if (!sel) return;
  for (const DomNode* n = first; n; n = dom_following(n, this))
    if (n->is_element() && dom_matches(n, sel)) out.push((DomNode*)n);
}

// ---------------------------------------------------------------------------------------------
// Tree builder

namespace {

struct DomBuilder {
  Arena& a;
  Str html;
  Array<DomNode*> stack;
  String decoded;
  DomNode* pending_parent = nullptr;
  Str pending_slice;   // zero-copy first chunk when pending_buf is empty
  String pending_buf;  // accumulates entity-decoded or multi-chunk text in O(N)

  DomNode* top() { return stack.last(); }

  void flush_text() {
    if (!pending_parent) return;
    Str value = pending_buf.len() ? dom_copy(a, pending_buf.str()) : pending_slice;
    if (value.len()) dom_insert_before(pending_parent, dom_text_node(a, value), nullptr);
    pending_parent = nullptr;
    pending_slice = Str();
    pending_buf.clear();
  }

  // Text (character references decoded when decode), coalesced until the parent changes or an element starts.
  void text(Str value, bool decode) {
    if (!value.len()) return;
    DomNode* parent = top();
    if (pending_parent && pending_parent != parent) flush_text();
    bool has_entity = decode && find(value, '&') >= 0;
    if (!pending_parent) {
      if (!has_entity) {
        pending_parent = parent;
        pending_slice = value;
        return;
      }
      pending_buf.clear();
      decode_entities(pending_buf, value);
      if (!pending_buf.len()) return;
      pending_parent = parent;
      return;
    }
    if (!pending_buf.len()) {
      pending_buf.append(pending_slice);
      pending_slice = Str();
    }
    if (has_entity) decode_entities(pending_buf, value);
    else pending_buf.append(value);
  }

  // Closes the nearest open element named in names, unless a scope boundary (or stop) comes first.
  void close_implied(Slice<const Str> names, Slice<const Str> stop) {
    for (u32 d = stack.len - 1; d > 0; d--) {
      Str name = stack[d]->name;
      if (dom_in(name, names)) {
        stack.resize(d);
        return;
      }
      if (dom_in(name, stop) || dom_in(name, {kDomScope, IW_COUNT(kDomScope)})) return;
    }
  }

  void parse() {
    const usize n = html.len();
    usize i = 0;
    while (i < n) {
      isize lt = find(html, '<', i);
      usize end = lt < 0 ? n : (usize)lt;
      if (end > i) text(sub(html, i, end - i), true);
      if (lt < 0) break;
      i = end;
      char next = i + 1 < n ? html[i + 1] : 0;
      if (starts_with(sub(html, i), "<!--")) {
        isize close = find(html, "-->", i + 4);
        i = close < 0 ? n : (usize)close + 3;
        continue;
      }
      if (next == '!' || next == '?') {
        isize close = find(html, '>', i);
        i = close < 0 ? n : (usize)close + 1;
        continue;
      }
      if (next == '/') {
        // </name ...>
        usize k = i + 2;
        if (k < n && dom_alpha(html[k])) {
          usize s = k;
          while (k < n && !dom_space(html[k]) && html[k] != '/' && html[k] != '>') k++;
          isize gt = find(html, '>', k);
          if (gt >= 0) {
            Str name = dom_lowercase(a, sub(html, s, k - s));
            i = (usize)gt + 1;
            if (dom_in(name, {kDomTransparent, IW_COUNT(kDomTransparent)})) continue;
            for (u32 d = stack.len - 1; d > 0; d--) {
              if (stack[d]->name == name) {
                flush_text();
                stack.resize(d);
                break;
              }
            }
            continue;
          }
        }
        isize close = find(html, '>', i);
        i = close < 0 ? n : (usize)close + 1;
        continue;
      }
      if (!dom_alpha(next)) {
        text("<", false);
        i++;
        continue;
      }
      usize k = i + 1;
      while (k < n && !dom_space(html[k]) && html[k] != '/' && html[k] != '>') k++;
      Str name = dom_lowercase(a, sub(html, i + 1, k - i - 1));
      i = k;
      DomNode* el = dom_element(a, name);
      attributes(el, i);
      bool self_closing = false;
      while (i < n && html[i] != '>') {
        if (html[i] == '/') self_closing = true;
        i++;
      }
      if (i < n) i++;
      if (dom_in(name, {kDomTransparent, IW_COUNT(kDomTransparent)})) continue;
      flush_text();
      static const Str p[] = {"p"}, li[] = {"li"}, lists[] = {"ul", "ol"}, dtdd[] = {"dt", "dd"}, dl[] = {"dl"};
      static const Str row[] = {"tr", "td", "th"}, sections[] = {"tbody", "thead", "tfoot"}, cells[] = {"td", "th"}, tr[] = {"tr"};
      static const Str option[] = {"option"}, select[] = {"select"};
      if (dom_in(name, {kDomClosesP, IW_COUNT(kDomClosesP)})) close_implied({p, 1}, {});
      if (name == Str("li")) close_implied({li, 1}, {lists, 2});
      else if (name == Str("dt") || name == Str("dd")) close_implied({dtdd, 2}, {dl, 1});
      else if (name == Str("tr")) close_implied({row, 3}, {sections, 3});
      else if (name == Str("td") || name == Str("th")) close_implied({cells, 2}, {tr, 1});
      else if (name == Str("option")) close_implied({option, 1}, {select, 1});
      else if (name == Str("tbody") || name == Str("thead") || name == Str("tfoot")) close_implied({sections, 3}, {});
      dom_insert_before(top(), el, nullptr);
      if (dom_in(name, {kDomVoid, IW_COUNT(kDomVoid)}) || self_closing) continue;
      if (dom_in(name, {kDomRaw, IW_COUNT(kDomRaw)})) {
        // Raw text up to </name (any case).
        usize close = n;
        for (usize s = i; s + 2 + name.len() <= n; s++) {
          if (html[s] == '<' && html[s + 1] == '/' && dom_ieq(sub(html, s + 2, name.len()), name)) {
            close = s;
            break;
          }
        }
        Str body = sub(html, i, close - i);
        if (body.len()) {
          stack.push(el);
          text(body, name == Str("textarea") || name == Str("title"));
          flush_text();
          stack.pop();
        }
        if (close == n) {
          i = n;
        } else {
          isize gt = find(html, '>', close);
          i = gt < 0 ? n : (usize)gt + 1;
        }
        continue;
      }
      stack.push(el);
    }
    flush_text();
  }

  // Attributes after a start tag name; i ends where they end.
  void attributes(DomNode* el, usize& i) {
    const usize n = html.len();
    for (;;) {
      usize k = i;
      while (k < n && (dom_space(html[k]) || html[k] == '/')) k++;
      usize s = k;
      while (k < n && !dom_space(html[k]) && html[k] != '"' && html[k] != '\'' && html[k] != '>' && html[k] != '/' && html[k] != '=') k++;
      if (k == s) return;
      Str name = dom_lowercase(a, sub(html, s, k - s));
      Str value;
      usize m = k;
      while (m < n && dom_space(html[m])) m++;
      if (m < n && html[m] == '=') {
        m++;
        while (m < n && dom_space(html[m])) m++;
        isize close = m < n && (html[m] == '"' || html[m] == '\'') ? find(html, html[m], m + 1) : -1;
        if (close >= 0) {
          value = sub(html, m + 1, (usize)close - m - 1);
          k = (usize)close + 1;
        } else {
          usize v = m;
          while (m < n && !dom_space(html[m]) && html[m] != '>') m++;
          value = sub(html, v, m - v);
          k = m;
        }
      }
      i = k;
      if (el->has_attr(name)) continue;
      if (find(value, '&') >= 0) {
        decoded.clear();
        decode_entities(decoded, value);
        value = dom_copy(a, decoded.str());
      }
      dom_set_attr(a, el, name, value);
    }
  }
};

}  // namespace

DomNode* dom_parse(Str html, Arena& a) {
  DomBuilder b{a, html, {}, {}};
  DomNode* body = dom_element(a, "body");
  b.stack.push(body);
  b.parse();
  return body;
}

// ---------------------------------------------------------------------------------------------
// DomWriter

static const Str kDomWriteVoid[] = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"};

static bool dom_tag_name_ok(Str t) {
  if (!t.len() || !dom_alpha(t[0])) return false;
  for (char c : t)
    if (!(dom_alpha(c) || dom_digit(c) || c == ':' || c == '-')) return false;
  return true;
}

static bool dom_attr_name_ok(Str t) {
  if (!t.len()) return false;
  for (char c : t)
    if (dom_space(c) || c == '"' || c == '\'' || c == '<' || c == '>' || c == '/' || c == '=') return false;
  return true;
}

// A name without its "namespace " prefix.
static Str dom_local(Str name) {
  isize sp = find(name, ' ');
  return sp > 0 ? sub(name, (usize)sp + 1) : name;
}

void DomWriter::end_tag() {
  if (!in_tag) return;
  out->append('>');
  in_tag = false;
}

bool DomWriter::child() {
  if (depth == 0) {
    if (roots++) failed = true;
    return !failed;
  }
  Level& l = stack[depth - 1];
  if (l.is_void || l.hole) {
    failed = true;
    return false;
  }
  end_tag();
  l.children = true;
  return true;
}

void DomWriter::open(Str tag) {
  if (failed) return;
  tag = dom_local(tag);
  if (!dom_tag_name_ok(tag) || depth == IW_COUNT(stack)) {
    failed = true;
    return;
  }
  if (!child()) return;
  out->append('<');
  out->append(tag);
  bool is_void = false;
  for (Str v : kDomWriteVoid) is_void = is_void || dom_ieq(v, tag);
  stack[depth++] = {tag, false, false, is_void};
  in_tag = true;
}

void DomWriter::attr(Str name, Str value) {
  if (failed) return;
  if (!in_tag) {
    failed = true;
    return;
  }
  name = dom_local(name);
  if ((name.len() >= 2 && dom_lower(name[0]) == 'o' && dom_lower(name[1]) == 'n') || !dom_attr_name_ok(name)) return;
  out->append(' ');
  out->append(name);
  out->append("=\"");
  escape_attr(*out, value);
  out->append('"');
}

void DomWriter::attr(Str name, f64 value) {
  String num;
  json::write_number(num, value);
  attr(name, num.str());
}

void DomWriter::flag(Str name) {
  if (failed) return;
  if (!in_tag) {
    failed = true;
    return;
  }
  name = dom_local(name);
  if ((name.len() >= 2 && dom_lower(name[0]) == 'o' && dom_lower(name[1]) == 'n') || !dom_attr_name_ok(name)) return;
  out->append(' ');
  out->append(name);
}

void DomWriter::text(Str s) {
  if (failed || !child()) return;
  escape_html(*out, s);
}

void DomWriter::hole() {
  if (failed) return;
  if (depth == 0 || hole_at != (usize)-1) {
    failed = true;
    return;
  }
  Level& l = stack[depth - 1];
  if (l.is_void || l.children) {
    failed = true;
    return;
  }
  end_tag();
  l.children = l.hole = true;
  hole_at = out->len();
}

void DomWriter::close() {
  if (failed) return;
  if (depth == 0) {
    failed = true;
    return;
  }
  end_tag();
  Level l = stack[--depth];
  if (l.is_void) return;
  if (implicit_hole && depth == 0 && hole_at == (usize)-1) hole_at = out->len();
  out->append("</");
  out->append(l.tag);
  out->append('>');
}

bool DomWriter::finish() {
  if (depth) failed = true;
  return !failed;
}

}  // namespace iw::format
