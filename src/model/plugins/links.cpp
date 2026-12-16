// Links (port of inkwell-ts plugins/links, state-level parts).
#include "model/plugins/links.h"
#include "format/html.h"
#include "format/markdown_format.h"
#include "model/keymap.h"

#include <string.h>

namespace iw::model {

const PluginKey kLinksKey = {"links"};

// ------------------------------------------------------------------------------------------
// Character helpers (ASCII, case-insensitive where the TS regexes use the i flag)

static bool url_alpha(u32 c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool url_digit(u32 c) { return c >= '0' && c <= '9'; }
static bool url_alnum(u32 c) { return url_alpha(c) || url_digit(c); }
static char url_lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static bool url_in_set(char c, const char* set) { return c && strchr(set, c) != nullptr; }

static bool url_iprefix(Str s, Str prefix) {
  if (s.len() < prefix.len()) return false;
  for (usize i = 0; i < prefix.len(); i++)
    if (url_lower(s[i]) != url_lower(prefix[i])) return false;
  return true;
}

static bool url_ieq(Str a, Str b) { return a.len() == b.len() && url_iprefix(a, b); }

static usize count_char(Str s, char c) {
  usize n = 0;
  for (char x : s) n += x == c;
  return n;
}

// Code points, and UTF-16 units (inkwell-ts string lengths).
static usize codepoints(Str s) {
  usize n = 0;
  for (char c : s) n += ((u8)c & 0xC0) != 0x80;
  return n;
}

static usize utf16_units(Str s) {
  usize n = 0;
  for (usize i = 0; i < s.len();) {
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    n += cp >= 0x10000 ? 2 : 1;
  }
  return n;
}

// Byte offset of code point index k.
static usize cp_offset(Str s, usize k) {
  usize i = 0;
  while (i < s.len() && k) {
    i++;
    while (i < s.len() && ((u8)s[i] & 0xC0) == 0x80) i++;
    k--;
  }
  return i;
}

static String concat(Str a, Str b) {
  String s(a);
  s.append(b);
  return s;
}

// ------------------------------------------------------------------------------------------
// URL helpers

String url_scheme(Str href) {
  // ^([a-z][a-z0-9+.-]*): once control characters and spaces are removed.
  String scheme;
  for (usize i = 0; i < href.len();) {
    u32 cp;
    i += utf8_decode(href.ptr + i, href.len() - i, &cp);
    if (cp <= 0x20 || (cp >= 0x7F && cp <= 0x9F)) continue;
    if (!scheme.len()) {
      if (!url_alpha(cp)) return String();
      scheme.append(url_lower((char)cp));
    } else if (cp == ':') {
      return scheme;
    } else if (url_alnum(cp) || cp == '+' || cp == '.' || cp == '-') {
      scheme.append(url_lower((char)cp));
    } else {
      return String();
    }
  }
  return String();
}

// ^data:image\/(?:png|gif|jpe?g|webp|avif|bmp|x-icon);  (case-insensitive)
static bool safe_data_url(Str value) {
  static const Str kTypes[] = {"png;", "gif;", "jpg;", "jpeg;", "webp;", "avif;", "bmp;", "x-icon;"};
  if (!url_iprefix(value, "data:image/")) return false;
  Str rest = sub(value, 11);
  for (Str t : kTypes)
    if (url_iprefix(rest, t)) return true;
  return false;
}

bool sanitize_href(Str href, Slice<const Str> protocols, String* out) {
  static const Str kBlocked[] = {"javascript", "vbscript", "file"};
  static const Str kDefault[] = {"http", "https", "mailto", "tel", "sms", "ftp"};
  Str value = js_trim(href);
  if (!value.len()) return false;
  String scheme = url_scheme(value);
  bool ok = false;
  if (!scheme.len()) {
    ok = true;
  } else {
    for (Str b : kBlocked)
      if (scheme.str() == b) return false;
    if (scheme.str() == Str("data")) {
      ok = safe_data_url(value);
    } else {
      for (Str d : kDefault) ok = ok || scheme.str() == d;
      for (Str p : protocols) {
        Str name = p.len() && p[p.len() - 1] == ':' ? sub(p, 0, p.len() - 1) : p;
        ok = ok || url_ieq(name, scheme.str());
      }
    }
  }
  if (ok && out) *out = String(value);
  return ok;
}

// A domain label: [a-z0-9](?:[a-z0-9-]*[a-z0-9])?
static bool label_ok(Str l) {
  if (!l.len() || !url_alnum((u8)l[0]) || !url_alnum((u8)l[l.len() - 1])) return false;
  for (char c : l)
    if (!url_alnum((u8)c) && c != '-') return false;
  return true;
}

// The email pattern of inkwell-ts: local@label(.label)*.tld, the tld letters only (2 or more).
static bool is_email(Str s) {
  isize at = find(s, '@');
  if (at <= 0) return false;
  for (isize i = 0; i < at; i++)
    if (!url_alnum((u8)s[(usize)i]) && !url_in_set(s[(usize)i], ".!#$%&'*+/=?^_`{|}~-")) return false;
  Str domain = sub(s, (usize)at + 1);
  u32 labels = 0;
  for (;;) {
    isize dot = find(domain, '.');
    if (dot < 0) break;
    if (!label_ok(sub(domain, 0, (usize)dot))) return false;
    labels++;
    domain = sub(domain, (usize)dot + 1);
  }
  if (!labels || domain.len() < 2) return false;
  for (char c : domain)
    if (!url_alpha((u8)c)) return false;
  return true;
}

// ^((?:label\.)+([a-z]{2,24}))(?::\d{2,5})?(?:[/?#]\S*)?$  (case-insensitive): the host and its tld.
static bool match_domain(Str s, Str* host_out, Str* tld_out) {
  usize i = 0;
  while (i < s.len() && (url_alnum((u8)s[i]) || s[i] == '.' || s[i] == '-')) i++;
  Str host = sub(s, 0, i);
  isize last_dot = -1;
  for (usize k = 0; k < host.len(); k++)
    if (host[k] == '.') last_dot = (isize)k;
  if (last_dot <= 0) return false;
  Str tld = sub(host, (usize)last_dot + 1);
  if (tld.len() < 2 || tld.len() > 24) return false;
  for (char c : tld)
    if (!url_alpha((u8)c)) return false;
  Str labels = sub(host, 0, (usize)last_dot);
  for (;;) {
    isize dot = find(labels, '.');
    if (!label_ok(dot < 0 ? labels : sub(labels, 0, (usize)dot))) return false;
    if (dot < 0) break;
    labels = sub(labels, (usize)dot + 1);
  }
  usize j = i;
  if (j < s.len() && s[j] == ':') {
    usize k = j + 1;
    while (k < s.len() && url_digit((u8)s[k])) k++;
    if (k - j - 1 >= 2 && k - j - 1 <= 5) j = k;
  }
  if (j < s.len()) {
    if (!url_in_set(s[j], "/?#")) return false;
    for (usize k = j + 1; k < s.len();) {
      u32 cp;
      k += utf8_decode(s.ptr + k, s.len() - k, &cp);
      if (js_space(cp)) return false;
    }
  }
  if (host_out) *host_out = host;
  if (tld_out) *tld_out = tld;
  return true;
}

String normalize_href(Str input) {
  Str value = js_trim(input);
  if (!value.len() || url_in_set(value[0], "/#?") || starts_with(value, "./") || starts_with(value, "../")) return String(value);
  // host:port
  usize i = 0;
  while (i < value.len() && (url_alnum((u8)value[i]) || value[i] == '.' || value[i] == '-')) i++;
  if (i > 0 && i < value.len() && value[i] == ':') {
    usize j = i + 1;
    while (j < value.len() && url_digit((u8)value[j])) j++;
    if (j > i + 1 && (j == value.len() || url_in_set(value[j], "/?#"))) return concat("https://", value);
  }
  if (url_scheme(value).len()) return String(value);
  if (is_email(value)) return concat("mailto:", value);
  if (url_iprefix(value, "localhost")) {
    usize k = 9;
    if (k < value.len() && value[k] == ':') {
      usize j = k + 1;
      while (j < value.len() && url_digit((u8)value[j])) j++;
      if (j > k + 1) k = j;
    }
    if (k == value.len() || url_in_set(value[k], "/?#")) return concat("https://", value);
  }
  // ^[^\s/]+\.[^\s/]+ : a dot inside the first run of characters that are neither spaces nor slashes.
  usize run = 0;
  while (run < value.len()) {
    u32 cp;
    u32 n = utf8_decode(value.ptr + run, value.len() - run, &cp);
    if (js_space(cp) || cp == '/') break;
    run += n;
  }
  for (usize k = 1; k + 1 < run; k++)
    if (value[k] == '.') return concat("https://", value);
  return String(value);
}

Str trim_url(Str w) {
  for (;;) {
    if (!w.len()) return w;
    char last = w[w.len() - 1];
    if (url_in_set(last, ".,;:!?'\"*_~]}>") || (last == ')' && count_char(w, '(') < count_char(w, ')'))) {
      w = sub(w, 0, w.len() - 1);
    } else {
      return w;
    }
  }
}

// The hostname of a special URL (http, https, ftp), lowercased, like the WHATWG URL parser for
// the URL-like words autolinking sees: false when the URL would not parse (no host, a bad port,
// forbidden host characters). Percent-encoded and international hosts are not decoded.
static bool url_hostname(Str url, String* host) {
  isize colon = find(url, ':');
  if (colon < 0) return false;
  Str rest = sub(url, (usize)colon + 1);
  usize i = 0;
  while (i < rest.len() && (rest[i] == '/' || rest[i] == '\\')) i++;
  usize end = i;
  while (end < rest.len() && !url_in_set(rest[end], "/\\?#")) end++;
  Str auth = sub(rest, i, end - i);
  isize at = -1;
  for (usize k = 0; k < auth.len(); k++)
    if (auth[k] == '@') at = (isize)k;
  if (at >= 0) auth = sub(auth, (usize)at + 1);
  Str h = auth, port;
  if (auth.len() && auth[0] == '[') {
    isize close = find(auth, ']');
    if (close < 0) return false;
    h = sub(auth, 0, (usize)close + 1);
    Str after = sub(auth, (usize)close + 1);
    if (after.len() && after[0] != ':') return false;
    if (after.len()) port = sub(after, 1);
  } else {
    isize pc = find(auth, ':');
    if (pc >= 0) {
      h = sub(auth, 0, (usize)pc);
      port = sub(auth, (usize)pc + 1);
    }
    for (char c : h)
      if ((u8)c <= 0x20 || c == 0x7F || url_in_set(c, "#%/:<>?@[\\]^|")) return false;
  }
  u32 port_value = 0;
  for (char c : port) {
    if (!url_digit((u8)c)) return false;
    port_value = min(port_value * 10 + (u32)(c - '0'), 100000u);
  }
  if (port_value > 65535 || !h.len()) return false;
  host->clear();
  for (char c : h) host->append(url_lower(c));
  return true;
}

static bool known_tld(Str tld) {
  static const char kTlds[] =
      " com net org edu gov mil int io dev app ai co me info biz xyz tech us uk ca au de fr jp cn in nl br es it ch se no eu "
      "tv gg ly fm so site online store shop blog cloud page news design art studio ru kr nz ie at be dk fi cz il sg hk tw "
      "mx ar za gl to vc pt gr hu ro ua tr id my ph vn th sk si lt lv ee is lu nyc london berlin wiki email live life world "
      "today run build tools codes software systems team space works network digital agency media social video games ";
  if (tld.len() > 24) return false;
  char key[28];
  key[0] = ' ';
  for (usize i = 0; i < tld.len(); i++) key[i + 1] = url_lower(tld[i]);
  key[tld.len() + 1] = ' ';
  key[tld.len() + 2] = 0;
  return strstr(kTlds, key) != nullptr;
}

bool autolink_href(Str word, String* out) {
  usize len = utf16_units(word);
  if (len < 4 || len > 2048) return false;
  if (url_iprefix(word, "http://") || url_iprefix(word, "https://") || url_iprefix(word, "ftp://")) {
    String host;
    if (!url_hostname(word, &host)) return false;
    if (find(host.str(), '.') < 0 && host.str() != Str("localhost")) return false;
    *out = String(word);
    return true;
  }
  if (url_iprefix(word, "mailto:")) {
    if (!is_email(sub(word, 7))) return false;
    *out = String(word);
    return true;
  }
  if (is_email(word)) {
    *out = concat("mailto:", word);
    return true;
  }
  if (url_iprefix(word, "www.")) {
    if (!match_domain(word, nullptr, nullptr)) return false;
    *out = concat("https://", word);
    return true;
  }
  Str host, tld;
  if (!match_domain(word, &host, &tld) || !known_tld(tld)) return false;
  // Not an IP address (^\d+(\.\d+)+$).
  bool numeric = true;
  for (char c : host) numeric = numeric && (url_digit((u8)c) || c == '.');
  if (numeric) return false;
  *out = concat("https://", word);
  return true;
}

String display_url(Str href, i32 max) {
  Str s = href;
  if (url_iprefix(s, "http://")) s = sub(s, 7);
  else if (url_iprefix(s, "https://")) s = sub(s, 8);
  if (url_iprefix(s, "www.")) s = sub(s, 4);
  if (url_iprefix(s, "mailto:")) s = sub(s, 7);
  if (s.len() && s[s.len() - 1] == '/') s = sub(s, 0, s.len() - 1);
  usize n = codepoints(s);
  if (max <= 0 || n <= (usize)max) return String(s);
  usize head = (usize)((max * 6 + 9) / 10);  // ceil(max * 0.6)
  usize tail_start = n - (usize)(max * 4 / 10) + 1;
  String out(sub(s, 0, cp_offset(s, head)));
  out.append("\u2026");
  out.append(sub(s, cp_offset(s, tail_start)));
  return out;
}

// ------------------------------------------------------------------------------------------
// Plugin data and state

namespace {

struct LinksData {
  OwnedRules rules;
  Array<String> protocol_names;
  Array<Str> protocols;
  LinksOptions options;
  format::MarkdownContribution md;
  PluginExtension extensions[1];
};

}  // namespace

static const LinksData* links_data(const EditorState& state) {
  const Plugin* p = state.config->plugin_by_key(&kLinksKey);
  return p ? (const LinksData*)p->spec.data : nullptr;
}

static Slice<const Str> protocols_of(const EditorState& state) {
  const LinksData* d = links_data(state);
  return d ? Slice<const Str>(d->protocols.data, d->protocols.len) : Slice<const Str>();
}

static void link_state_destroy(const RcObject* o) {
  const LinkState* s = (const LinkState*)o;
  s->~LinkState();
  mem_free((void*)s, sizeof(LinkState));
}

static RcRef make_link_state(bool editing, i32 from, i32 to) {
  LinkState* s = IW_NEW(mem_alloc(sizeof(LinkState))) LinkState();
  s->destroy = link_state_destroy;
  s->editing = editing;
  s->from = from;
  s->to = to;
  return RcRef::adopt(s);
}

const LinkState* link_state(const EditorState& state) { return (const LinkState*)state.field(&kLinksKey); }

static RcRef link_state_init(const Plugin*, const StateInit&, const EditorState&) { return make_link_state(false, 0, 0); }

static RcRef link_state_apply(const Plugin*, const Transaction& tr, const RcObject* value, const EditorState&, const EditorState&) {
  const MetaValue* meta = tr.get_meta(&kLinksKey);
  if (meta && meta->obj) return meta->obj;
  const LinkState* s = (const LinkState*)value;
  if (!s->editing || !tr.doc_changed()) return RcRef(value);
  i32 from = tr.mapping.map(s->from, 1);
  i32 to = max(from, tr.mapping.map(s->to, -1));
  return make_link_state(true, from, to);
}

// ------------------------------------------------------------------------------------------
// Queries

static const MarkType* link_type(const EditorState& state) { return state.schema()->mark_type("link"); }

bool link_range_at(const EditorState& state, i32 pos, LinkRange* out) {
  const MarkType* type = link_type(state);
  if (!type) return false;
  ResolvedPos rpos = resolve(state.doc.get(), pos);
  const Node* parent = rpos.parent();
  if (!parent->inline_content()) return false;
  Node::ChildAt at = parent->child_after(rpos.parent_offset);
  const Node* node = at.node;
  i32 index = at.index;
  const Mark* mark = node ? type->is_in_set(node->marks) : nullptr;
  if (!mark && index > 0) {
    Node::ChildAt before = parent->child_before(rpos.parent_offset);
    node = before.node;
    index = before.index;
    mark = node ? type->is_in_set(node->marks) : nullptr;
  }
  if (!node || !mark) return false;
  i32 from = rpos.start();
  for (i32 i = 0; i < index; i++) from += parent->child(i)->node_size();
  i32 to = from + node->node_size();
  for (i32 i = index - 1; i >= 0; i--) {
    const Node* child = parent->child(i);
    if (!is_in_set(mark, child->marks)) break;
    from -= child->node_size();
  }
  for (i32 i = index + 1; i < parent->child_count(); i++) {
    const Node* child = parent->child(i);
    if (!is_in_set(mark, child->marks)) break;
    to += child->node_size();
  }
  out->from = from;
  out->to = to;
  out->mark = MarkRef(mark);
  return true;
}

bool link_at_caret(const EditorState& state, LinkRange* out) {
  const MarkType* type = link_type(state);
  const Selection& sel = state.selection;
  if (!type || !sel.empty()) return false;
  MarkSetRef marks = sel.head_pos().marks();
  if (!type->is_in_set(marks.get())) return false;
  return link_range_at(state, sel.head(), out);
}

const Mark* active_link(const EditorState& state) {
  const MarkType* type = link_type(state);
  if (!type) return nullptr;
  const Selection& sel = state.selection;
  if (sel.empty()) {
    // The marks at a position come from the text around it, which keeps them alive.
    MarkSetRef marks = sel.head_pos().marks();
    return type->is_in_set(marks.get());
  }
  const Mark* found = nullptr;
  state.doc->nodes_between(sel.from(), sel.to(), [&](const Node* node, i32, const Node*, i32) {
    if (found) return false;
    if (node->is_inline()) found = type->is_in_set(node->marks);
    return !found;
  });
  return found;
}

// ------------------------------------------------------------------------------------------
// Commands

static MarkRef link_mark(const EditorState& state, const LinkAttrs& attrs) {
  const MarkType* type = link_type(state);
  if (!type) return MarkRef();
  String href;
  if (!sanitize_href(attrs.href, protocols_of(state), &href)) return MarkRef();
  AttrInit init[] = {
      {"href", Value::string(href.str())},
      {"title", attrs.title.len() ? Value::string(attrs.title) : Value()},
      {"target", attrs.target.len() ? Value::string(attrs.target) : Value()},
  };
  const char* err = nullptr;
  AttrsRef a = type->compute_attrs({init, 3}, &err);
  return err ? MarkRef() : type->create(a.get());
}

static MarkRef href_mark(const MarkType* type, Str href) {
  AttrInit init[] = {{"href", Value::string(href)}};
  const char* err = nullptr;
  AttrsRef a = type->compute_attrs({init, 1}, &err);
  return err ? MarkRef() : type->create(a.get());
}

bool set_link(const EditorState& state, const DispatchFn* dispatch, const LinkAttrs& attrs) {
  MarkRef mark = link_mark(state, attrs);
  if (!mark) return false;
  const Selection& sel = state.selection;
  LinkRange range;
  if (sel.empty()) {
    if (!link_at_caret(state, &range)) return false;
  } else {
    range.from = sel.from();
    range.to = sel.to();
  }
  return commit(state, dispatch, [&](Transaction& tr) {
    tr.remove_mark(range.from, range.to, mark->type);
    return tr.add_mark(range.from, range.to, mark.get());
  });
}

bool toggle_link(const EditorState& state, const DispatchFn* dispatch, const LinkAttrs& attrs) {
  if (active_link(state)) return cmd::unset_link(unset_link(), state, dispatch, nullptr);
  return set_link(state, dispatch, attrs);
}

namespace cmd {

bool unset_link(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const MarkType* type = link_type(state);
  if (!type) return false;
  const Selection& sel = state.selection;
  LinkRange range;
  if (sel.empty()) {
    if (!link_at_caret(state, &range)) return false;
  } else {
    range.from = sel.from();
    range.to = sel.to();
  }
  if (!state.doc->range_has_mark(range.from, range.to, type)) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    tr.remove_mark(range.from, range.to, type);
    tr.remove_stored_mark(type);
    return true;
  });
}

bool open_link_editor(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const MarkType* type = link_type(state);
  if (!type || !link_state(state)) return false;
  const Selection& sel = state.selection;
  const ResolvedPos& from = sel.from_pos();
  if (!from.parent()->inline_content() || from.parent()->type->code) return false;
  if (sel.empty()) {
    MarkSetRef marks = from.marks();
    for (u32 i = 0; i < set_count(marks.get()); i++)
      if ((*marks)[i]->type->code) return false;
  }
  LinkRange range;
  if (!sel.empty() || !link_at_caret(state, &range)) {
    range.from = sel.from();
    range.to = sel.to();
  }
  return commit(state, dispatch, [&](Transaction& tr) {
    tr.set_meta_obj(&kLinksKey, make_link_state(true, range.from, range.to));
    return true;
  });
}

bool close_link_editor(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const LinkState* s = link_state(state);
  if (!s || !s->editing) return false;
  return commit(state, dispatch, [&](Transaction& tr) {
    tr.set_meta_obj(&kLinksKey, make_link_state(false, 0, 0));
    return true;
  });
}

bool autolink_before_caret(const Command&, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  const Selection& sel = state.selection;
  if (!sel.is_text() || !sel.empty()) return false;
  i32 from, to;
  String href;
  if (dispatch && url_before(state, sel.head(), &from, &to, &href)) {
    const MarkType* type = link_type(state);
    MarkRef mark = href_mark(type, href.str());
    if (mark) {
      Transaction tr = state.tr();
      tr.remove_mark(from, to, type);
      tr.add_mark(from, to, mark.get());
      (*dispatch)(tr);
    }
  }
  // Never consumes the key: Enter goes on to split the block.
  return false;
}

}  // namespace cmd

// ------------------------------------------------------------------------------------------
// Autolinking

static bool has_code_mark(const MarkSet* marks) {
  for (u32 i = 0; i < set_count(marks); i++)
    if ((*marks)[i]->type->code) return true;
  return false;
}

bool url_before(const EditorState& state, i32 end, i32* out_from, i32* out_to, String* out_href) {
  constexpr i32 kMaxWord = 2048;
  const MarkType* type = link_type(state);
  if (!type) return false;
  ResolvedPos rend = resolve(state.doc.get(), end);
  const Node* parent = rend.parent();
  if (!parent->inline_content() || parent->type->code) return false;
  i32 offset = rend.parent_offset;
  String window = parent->text_between(max(0, offset - kMaxWord), offset, Str(), "\uFFFC");
  Str text = window.str();
  // [^\s\u00a0\ufffc]+$: the last run of non-space characters (inline nodes count as spaces).
  usize start = text.len();
  while (start > 0) {
    usize prev = start - 1;
    while (prev > 0 && ((u8)text[prev] & 0xC0) == 0x80 && start - prev < 4) prev--;
    u32 cp;
    utf8_decode(text.ptr + prev, start - prev, &cp);
    if (js_space(cp) || cp == 0xFFFC) break;
    start = prev;
  }
  // A window that starts inside a character.
  while (start < text.len() && ((u8)text[start] & 0xC0) == 0x80) start++;
  if (start == text.len()) return false;
  Str run = sub(text, start);
  usize lead = 0;
  while (lead < run.len() && url_in_set(run[lead], "(<[{\"'")) lead++;
  Str word = trim_url(sub(run, lead));
  String href;
  if (!autolink_href(word, &href) || !sanitize_href(href.str(), protocols_of(state), nullptr)) return false;
  // The run is plain text up to end, so its length in bytes is its length in positions.
  i32 from = end - (i32)run.len() + (i32)lead;
  i32 to = from + (i32)word.len();
  // Code blocks the autolink. So does a link the user made; a link that is itself an autolink of
  // its text (made when a ')' or ',' was typed mid-URL) is replaced by the longer one.
  bool blocked = false, same = false;
  state.doc->nodes_between(from, to, [&](const Node* node, i32 pos, const Node*, i32) {
    if (blocked || !node->is_inline()) return !blocked;
    for (u32 i = 0; i < set_count(node->marks); i++) {
      const Mark* mark = (*node->marks)[i];
      if (mark->type->code) {
        blocked = true;
      } else if (mark->type == type) {
        LinkRange r;
        String text_href;
        Str mark_href = mark->attr("href").str();
        if (!link_range_at(state, max(pos, from), &r) || r.from < from || r.to > to ||
            !autolink_href(state.doc->text_between(r.from, r.to).str(), &text_href) || text_href.str() != mark_href) {
          blocked = true;
        } else if (r.from == from && r.to == to && mark_href == href.str()) {
          same = true;
        }
      }
    }
    return !blocked;
  });
  if (blocked || same) return false;
  *out_from = from;
  *out_to = to;
  *out_href = move(href);
  return true;
}

// Typing a space, closing punctuation or a newline after a URL links it.
static bool autolink_append(const Plugin* plugin, Slice<const Transaction* const> trs, const EditorState&, const EditorState& state,
                            Transaction* out) {
  const LinksData* data = (const LinksData*)plugin->spec.data;
  if (!data->options.autolink || !trs.len) return false;
  const Transaction* last = trs[trs.len - 1];
  const MetaValue* ui = last->get_meta(&kMetaUiEvent);
  if (!last->doc_changed() || !ui || !ui->ptr || cstr((const char*)ui->ptr) != Str("input")) return false;
  const Selection& sel = state.selection;
  if (!sel.is_text() || !sel.empty()) return false;
  const ResolvedPos& head = sel.head_pos();
  i32 off = head.parent_offset;
  const Node* parent = head.parent();
  if (off < 2 || !parent->inline_content()) return false;
  // The character before the caret: [\s\u00a0,;!?)\]}>]
  Node::ChildAt before = parent->child_before(off);
  if (!before.node || !before.node->is_text()) return false;
  Str t = before.node->text();
  usize end = (usize)(off - before.offset);
  usize start = end - 1;
  while (start > 0 && ((u8)t[start] & 0xC0) == 0x80) start--;
  u32 cp;
  utf8_decode(t.ptr + start, end - start, &cp);
  if (!js_space(cp) && !(cp < 0x80 && url_in_set((char)cp, ",;!?)]}>"))) return false;
  i32 from, to;
  String href;
  if (!url_before(state, head.pos - (i32)(end - start), &from, &to, &href)) return false;
  const MarkType* type = link_type(state);
  MarkRef mark = href_mark(type, href.str());
  if (!mark) return false;
  *out = state.tr();
  out->remove_mark(from, to, type);
  out->add_mark(from, to, mark.get());
  return true;
}

bool link_on_paste(const EditorState& state, Str pasted, Transaction* out) {
  const LinksData* data = links_data(state);
  const MarkType* type = link_type(state);
  Str text = js_trim(pasted);
  if (!data || !data->options.link_on_paste || !type || !text.len()) return false;
  for (usize i = 0; i < text.len();) {
    u32 cp;
    i += utf8_decode(text.ptr + i, text.len() - i, &cp);
    if (js_space(cp)) return false;
  }
  const Selection& sel = state.selection;
  const ResolvedPos& from = sel.from_pos();
  MarkSetRef at = from.marks();
  if (from.parent()->type->code || has_code_mark(at.get())) return false;
  String href;
  if (!autolink_href(text, &href)) {
    // ^[a-z][a-z0-9+.-]*:\/\/\S+$
    usize i = 0;
    if (!text.len() || !url_alpha((u8)text[0])) return false;
    while (i < text.len() && (url_alnum((u8)text[i]) || url_in_set(text[i], "+.-"))) i++;
    if (!starts_with(sub(text, i), "://") || i + 3 >= text.len()) return false;
    href = String(text);
  }
  String safe;
  if (!sanitize_href(href.str(), protocols_of(state), &safe)) return false;
  MarkRef mark = href_mark(type, safe.str());
  if (!mark) return false;
  if (!sel.empty()) {
    if (!from.same_parent(sel.to_pos())) return false;
    *out = state.tr();
    out->remove_mark(sel.from(), sel.to(), type);
    out->add_mark(sel.from(), sel.to(), mark.get());
    out->set_meta_ptr(&kMetaUiEvent, "paste");
    return true;
  }
  MarkSetRef base = type->remove_from_set(state.has_stored_marks ? state.stored_marks.get() : at.get());
  MarkSetRef marks = add_to_set(mark.get(), base.get());
  NodeRef node = text_node(state.schema(), text, marks.get());
  *out = state.tr();
  out->replace_selection_with(node.get(), false);
  out->remove_stored_mark(type);
  out->scroll_into_view();
  out->set_meta_ptr(&kMetaUiEvent, "paste");
  return true;
}

// [text](url) right before the caret.
static bool markdown_link_rule(const InputRule*, const EditorState& state, Str text, const RegexMatch& m, i32 start, i32 end, Transaction* out) {
  const MarkType* type = link_type(state);
  if (!type) return false;
  String href;
  if (!sanitize_href(normalize_href(m.group(text, 2)).str(), protocols_of(state), &href)) return false;
  MarkRef mark = href_mark(type, href.str());
  if (!mark) return false;
  MarkSetRef at = resolve(state.doc.get(), start).marks();
  MarkSetRef base = type->remove_from_set(at.get());
  MarkSetRef marks = add_to_set(mark.get(), base.get());
  NodeRef node = text_node(state.schema(), m.group(text, 1), marks.get());
  Transaction tr = state.tr();
  if (!tr.replace_with(start, end, node.get())) return false;
  tr.remove_stored_mark(type);
  *out = move(tr);
  return true;
}

// HTML: <a href title target rel class="ink-link">. Hrefs go through sanitize_href with the default
// protocols (the plugin's extra protocols are not known to the schema).
static void link_dom(const Mark* m, format::DomWriter& w) {
  String href;
  w.open("a");
  if (sanitize_href(m->attr("href").str(), {}, &href)) w.attr("href", href.str());
  w.attr_value("title", m->attr("title"));
  w.attr_value("target", m->attr("target"));
  w.attr("rel", "noopener noreferrer nofollow");
  w.attr("class", "ink-link");
  w.hole();
  w.close();
}

static bool link_attrs_from_dom(const format::DomNode* el, Str, Array<AttrInit>& out) {
  String href;
  if (!sanitize_href(el->attr_or("href"), {}, &href)) return false;
  const Str* title = el->attr("title");
  const Str* target = el->attr("target");
  out.push({"href", Value::string(href.str())});
  out.push({"title", title ? Value::string(*title) : Value()});
  out.push({"target", target ? Value::string(*target) : Value()});
  return true;
}

static const ParseRule kLinkParse[] = {{.tag = "a[href]", .get_attrs = link_attrs_from_dom}};

// Markdown: [text](href "title"), with a {target=...} block when the link has a target. Reading
// also accepts autolinks (<https://...>) and bare http(s) and www. URLs. Hrefs go through
// sanitize_href, so pasted markdown cannot create javascript: links. Text that would read as a bare
// URL is written with an escape (https\://, www\.).
static Slice<const Str> links_md_protocols(const void* user) {
  const LinksData* d = (const LinksData*)user;
  return d ? d->options.protocols : Slice<const Str>();
}

static isize links_md_link(format::MdInlineParser& p, Str src, usize pos, const MarkSet* marks) {
  format::MdLink syntax;
  String href;
  if (!format::md_link(src, pos, &syntax) || !sanitize_href(syntax.href.str(), links_md_protocols(p.user), &href)) return -1;
  usize end = syntax.end;
  Value target;
  format::MdAttrBlock block;
  if (format::md_attr_block(src, end, &block) && !block.classes.len) {
    bool only_target = true;
    for (const format::MdAttr& a : block.attrs) only_target = only_target && a.key == Str("target");
    if (only_target) {
      if (const format::MdAttr* t = block.find("target")) target = t->value;
      end = block.end;
    }
  }
  AttrInit attrs[] = {{"href", Value::string(href.str())},
                      {"title", syntax.has_title ? Value::string(syntax.title.str()) : Value()},
                      {"target", move(target)}};
  MarkSetRef inner;
  if (!p.mark("link", {attrs, 3}, marks, &inner)) return -1;
  p.parse(syntax.text, inner.get());
  return (isize)end;
}

static bool links_md_text(format::MdInlineParser& p, Str text, Str href, const MarkSet* marks) {
  AttrInit attrs[] = {{"href", Value::string(href)}};
  MarkSetRef inner;
  if (!p.mark("link", {attrs, 1}, marks, &inner)) return false;
  p.text(text, inner.get());
  return true;
}

// <scheme:...>: [a-zA-Z][a-zA-Z0-9+.-]{1,31}:[^\s<>]*
static isize links_md_autolink(format::MdInlineParser& p, Str src, usize pos, const MarkSet* marks) {
  usize k = pos + 1;
  if (k >= src.len() || !(((src[k] | 32) >= 'a' && (src[k] | 32) <= 'z'))) return -1;
  usize s = k++;
  while (k < src.len() && (((src[k] | 32) >= 'a' && (src[k] | 32) <= 'z') || (src[k] >= '0' && src[k] <= '9') || src[k] == '+' || src[k] == '.' || src[k] == '-'))
    k++;
  if (k - s < 2 || k - s > 32 || k >= src.len() || src[k] != ':') return -1;
  while (k < src.len() && src[k] != '<' && src[k] != '>' && src[k] != ' ' && src[k] != '\t' && src[k] != '\n' && src[k] != '\r' && src[k] != '\f' && src[k] != '\v') k++;
  if (k >= src.len() || src[k] != '>') return -1;
  Str url = sub(src, pos + 1, k - pos - 1);
  String href;
  if (!sanitize_href(url, links_md_protocols(p.user), &href) || !links_md_text(p, url, href.str(), marks)) return -1;
  return (isize)(k + 1);
}

// Bare http(s):// and www. URLs.
static isize links_md_bare(format::MdInlineParser& p, Str src, usize pos, const MarkSet* marks) {
  if (pos > 0) {
    char b = src[pos - 1];
    if (b == '\\' || b == '_' || (b >= '0' && b <= '9') || ((b | 32) >= 'a' && (b | 32) <= 'z')) return -1;
  }
  Str rest = sub(src, pos);
  char low[8];
  usize n = min<usize>(8, rest.len());
  for (usize i = 0; i < n; i++) low[i] = (char)(rest[i] >= 'A' && rest[i] <= 'Z' ? rest[i] + 32 : rest[i]);
  Str l(low, n);
  if (!starts_with(l, "http://") && !starts_with(l, "https://") && !starts_with(l, "www.")) return -1;
  usize k = 0;
  while (k < rest.len() && rest[k] != '<' && rest[k] != ' ' && rest[k] != '\t' && rest[k] != '\n' && rest[k] != '\r' && rest[k] != '\f' && rest[k] != '\v') k++;
  Str word = trim_url(sub(rest, 0, k));
  String auto_href, href;
  if (!word.len() || !autolink_href(word, &auto_href) || !sanitize_href(auto_href.str(), links_md_protocols(p.user), &href)) return -1;
  if (!links_md_text(p, word, href.str(), marks)) return -1;
  return (isize)(pos + word.len());
}

static void links_md_close(const Mark* mark, format::MdWriter&, String& out) {
  out.append("](");
  format::MdWriter::url(mark->attr("href").str(), out);
  format::MdWriter::title(mark->attr("title"), out);
  out.append(')');
  const Value& target = mark->attr("target");
  if (!target.is_null()) {
    format::MdAttr a[] = {{"target", target}};
    format::MdWriter::attrs({a, 1}, Str(), out);
  }
}

// [ and ], and the : of http:// and the . of www. so text does not read as a bare URL.
static usize links_md_escape(Str text, usize i, const void*) {
  char c = text[i];
  if (c == '[' || c == ']') return 1;
  auto word_start = [&](usize at) {
    if (at == 0) return true;
    char b = text[at - 1];
    return !(b == '_' || (b >= '0' && b <= '9') || ((b | 32) >= 'a' && (b | 32) <= 'z'));
  };
  auto ieq = [&](usize at, Str w) {
    if (at + w.len() > text.len()) return false;
    for (usize k = 0; k < w.len(); k++)
      if ((text[at + k] | 32) != w[k]) return false;
    return true;
  };
  if (c == ':' && i + 2 < text.len() && text[i + 1] == '/' && text[i + 2] == '/') {
    if (i >= 4 && ieq(i - 4, "http") && word_start(i - 4)) return 1;
    if (i >= 5 && ieq(i - 5, "https") && word_start(i - 5)) return 1;
  }
  if (c == '.' && i >= 3 && ieq(i - 3, "www") && word_start(i - 3)) return 1;
  return 0;
}

static bool links_md_hint(Str text) {
  for (isize at = find(text, "]("); at >= 0; at = find(text, "](", (usize)at + 1)) {
    isize open = at - 1;
    while (open >= 0 && text[(usize)open] != '[' && text[(usize)open] != ']' && text[(usize)open] != '\n') open--;
    if (open < 0 || text[(usize)open] != '[' || open + 1 == at) continue;
    usize k = (usize)at + 2;
    usize s = k;
    while (k < text.len() && text[k] != ')' && text[k] != ' ' && text[k] != '\t' && text[k] != '\n') k++;
    if (k > s && k < text.len() && text[k] == ')') return true;
  }
  return false;
}

static const format::MdMarkSyntax kLinksMdMarks[] = {{.type = "link", .open = "[", .close_fn = links_md_close, .rank = 0}};
static const format::MdInlineRule kLinksMdInlines[] = {{.name = "link", .triggers = "[", .parse = links_md_link},
                                                       {.name = "autolink", .triggers = "<", .parse = links_md_autolink},
                                                       {.name = "bare_url", .triggers = "hHwW", .priority = -10, .parse = links_md_bare}};
static const format::MdHintFn kLinksMdHints[] = {links_md_hint};

PluginRef links_plugin(const LinksOptions& options) {
  static const AttrSpec link_attrs[] = {
      {.name = "href", .required = true, .validate = "string"},
      {.name = "title", .default_value = Value()},
      {.name = "target", .default_value = Value()},
  };
  static const MarkSpec marks[] = {{.name = "link", .attrs = {link_attrs, 3}, .inclusive = false, .to_dom = link_dom, .parse_dom = {kLinkParse, 1}}};
  static const KeyBinding keys[] = {{"Mod-k", open_link_editor()}, {"Enter", autolink_before_caret()}};
  static const NamedCommand commands[] = {
      {"unsetLink", unset_link()}, {"openLinkEditor", open_link_editor()}, {"closeLinkEditor", close_link_editor()}};
  LinksData* data = heap_new<LinksData>();
  data->options = options;
  for (Str p : options.protocols) data->protocol_names.push(String(p));
  for (const String& p : data->protocol_names) data->protocols.push(p.str());
  data->options.protocols = {data->protocols.data, data->protocols.len};
  data->md = {.marks = {kLinksMdMarks, 1}, .inlines = {kLinksMdInlines, 3}, .escape = links_md_escape, .hints = {kLinksMdHints, 1}, .user = data};
  data->extensions[0] = {&format::kMarkdownKey, &data->md};
  PluginRef keymap = keymap_plugin({keys, IW_COUNT(keys)}, {.name = "links-keymap", .priority = 150, .edit_only = true});
  PluginSpec spec{.name = "links", .key = &kLinksKey, .plugins = {&keymap, 1}, .commands = {commands, IW_COUNT(commands)}};
  spec.schema.marks = {marks, 1};
  spec.extensions = {data->extensions, 1};
  spec.state.init = link_state_init;
  spec.state.apply = link_state_apply;
  spec.append_transaction = autolink_append;
  InputRuleRef rules[] = {input_rule(R"re(\[([^\]\n]+)\]\(([^()\s]+)\)$)re", markdown_link_rule, nullptr, Str(), {.in_code_mark = false})};
  data->rules.contribute(spec, {rules, 1});
  spec.data = data;
  spec.destroy_data = [](void* d) { heap_delete((LinksData*)d); };
  return plugin_create(spec);
}

}  // namespace iw::model
