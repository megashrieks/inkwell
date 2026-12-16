// docsite check: reads the written site back from disk and follows it as a reader would. Each
// relative href and src must name a file of the site, each fragment an id of its page ("#top" is
// always there), and no page may repeat an id. Each entry of the search index must point at a page
// and an id there. Each PNG under img/ must be shown by a page, and (check_images) have the key that
// its code and the files it renders from give in img/keys.txt. Without images (build.bat docs
// noimages), neither is checked and a link into img/ is not followed: the images were not rendered.
// inventory_site (docsite check --inventory) checks nothing: it counts what a reader meets on each
// page, its code blocks, the words after them, its images and the names its prose leaves out.
#include "docsite.h"
#include "image_key.h"

namespace iw::docsite {

using format::DomNode;

struct CheckPage {
  Str path;  // in the site: "api/base-array.html"
  String html;
  DomNode* body = nullptr;
};

// A file of the site.
struct CheckFile {
  u32 page = kNone;     // its index among the pages, kNone for other files
  bool linked = false;  // a page links to it or shows it
};

// Calls f on each element below root in document order, without recursion.
template<typename F> static void each_element(const DomNode* root, F&& f) {
  const DomNode* n = root->first;
  while (n) {
    if (n->is_element()) f(n);
    if (n->first) {
      n = n->first;
      continue;
    }
    while (n != root && !n->next) n = n->parent;
    n = n == root ? nullptr : n->next;
  }
}

// "page#id" in the arena: the key of an id in the site.
static Str anchor_key(Arena& a, Str page, Str id) {
  usize n = page.len() + 1 + id.len();
  char* p = arena_array<char>(a, n);
  memcpy(p, page.ptr, page.len());
  p[page.len()] = '#';
  memcpy(p + page.len() + 1, id.ptr, id.len());
  return Str(p, n);
}

static bool has_space(Str s) {
  for (char ch : s)
    if (space_char(ch) || ch == '\f') return true;
  return false;
}

// One href or src of page: a file of the site, then an id of the target page.
static void check_link(Site& s, Str dir, bool images, const CheckPage& page, Str value, HashMap<Str, CheckFile>& files,
                       const HashMap<Str, u32>& anchors, const Array<CheckPage>& pages, CheckCounts& counts) {
  auto fail = [&](const char* why) {
    String file(dir);
    file.append('/');
    file.append(page.path);
    report(s.log, file.str(), 0, "%.*s: %s", (int)value.len(), value.ptr, why);
  };
  Str scheme = url_scheme(value);
  if (scheme.len()) {
    if (ascii_ieq(scheme, "http") || ascii_ieq(scheme, "https") || ascii_ieq(scheme, "mailto")) counts.external++;
    else fail("links use http, https, mailto or a path in the site");
    return;
  }
  if (!value.len()) return fail("an empty link");
  if (value[0] == '/') return fail("a path from the root does not work from disk");
  if (find(value, '?') >= 0) return fail("a query does not work from disk");
  counts.links++;
  Str path = value, frag;
  isize hash = find(value, '#');
  if (hash >= 0) {
    path = sub(value, 0, (usize)hash);
    frag = sub(value, (usize)hash + 1);
  }
  Str target = page.path;
  String decoded, resolved;
  if (path.len()) {
    percent_decode(decoded, path);
    if (!resolve_path(dir_of(page.path), decoded.str(), resolved)) return fail("leaves the site");
    target = resolved.str();
    if (!images && starts_with(target, "img/")) return;
    CheckFile* f = files.find(target);
    if (!f) return fail("no such file");
    f->linked = true;
  }
  if (hash < 0) return;
  String fragment;
  percent_decode(fragment, frag);
  if (!fragment.len()) return fail("an empty fragment");
  u32 t = files.find(target)->page;
  if (t == kNone) return fail("a fragment on a file that is not a page");
  counts.anchors++;
  if (fragment.str() == "top") return;
  ArenaScope scope(scratch());
  if (!anchors.find(anchor_key(scratch(), pages[t].path, fragment.str()))) return fail("no element has that id");
}

// search-index.js (search.cpp): JSON after "self.IW_SEARCH = ", each page a page of the site and each
// entry's anchor an id on its page.
static void check_search(Site& s, Str dir, const HashMap<Str, CheckFile>& files, const HashMap<Str, u32>& anchors,
                         CheckCounts& counts) {
  String file(dir), text;
  file.append("/search-index.js");
  if (!fs_read(file.str(), &text)) return report(s.log, file.str(), 0, "cannot read the search index");
  constexpr Str kPrefix = "self.IW_SEARCH = ", kSuffix = ";\n";
  Str t = text.str();
  if (!starts_with(t, kPrefix) || !ends_with(t, kSuffix) || t.len() < kPrefix.len() + kSuffix.len())
    return report(s.log, file.str(), 0, "the search index is not self.IW_SEARCH = {...};");
  json::Value doc;
  json::Error err;
  if (!json::parse(sub(t, kPrefix.len(), t.len() - kPrefix.len() - kSuffix.len()), s.arena, &doc, &err))
    return report(s.log, file.str(), err.line, "%s", err.message);
  const json::Value &pages = doc.find("pages"), &entries = doc.find("entries");
  if (doc.find("v").number_or(0) != 1 || !pages.is_array() || !entries.is_array())
    return report(s.log, file.str(), 0, "the search index is not {\"v\": 1, \"pages\": [...], \"entries\": [...]}");
  Array<Str> urls;  // empty for a page reported
  for (u32 i = 0; i < pages.len; i++) {
    const json::Value& p = pages[i];
    bool shape = p.is_array() && p.len == 3 && p[0].is_string() && p[1].is_string() && p[2].is_string();
    const CheckFile* f = shape ? files.find(p[0].string()) : nullptr;
    urls.push(f && f->page != kNone ? p[0].string() : Str());
    if (!shape) report(s.log, file.str(), 0, "page %u is not [url, title, section]", i);
    else if (!urls.last().len())
      report(s.log, file.str(), 0, "page %u is %.*s, not a page of the site", i, (int)p[0].len, p[0].str);
  }
  for (u32 i = 0; i < entries.len; i++) {
    const json::Value& e = entries[i];
    f64 page = e[0].number_or(-1), kind = e[2].number_or(-1);
    if (!e.is_array() || e.len != 5 || page < 0 || page >= pages.len || page != (u32)page || kind < 0 || kind > 3 ||
        kind != (u32)kind || !e[1].is_string() || !e[3].is_string() || !e[3].len || !e[4].is_string()) {
      report(s.log, file.str(), 0, "entry %u is not [page, anchor, kind, title, text]", i);
      continue;
    }
    Str url = urls[(u32)page], anchor = e[1].string();
    if (!url.len()) continue;
    counts.entries++;
    ArenaScope scope(scratch());
    if (anchor.len() && !anchors.find(anchor_key(scratch(), url, anchor)))
      report(s.log, file.str(), 0, "entry %u points at %.*s#%.*s, no such anchor", i, (int)url.len(), url.ptr, (int)anchor.len(),
             anchor.ptr);
  }
}

bool check_site(Site& s, Str dir, bool images, CheckCounts& counts) {
  Array<String> paths, links;
  if (!fs_list(dir, &paths, &links)) {
    report(s.log, dir, 0, "cannot list the site's files");
    return false;
  }
  report_links(s.log, dir, links);
  Array<CheckPage> pages;
  HashMap<Str, CheckFile> files;
  HashMap<Str, u32> anchors;
  for (const String& path : paths) {
    u32 page = kNone;
    if (ends_with(path.str(), ".html")) {
      String file(dir);
      file.append('/');
      file.append(path.str());
      CheckPage p;
      p.path = path.str();
      if (!fs_read(file.str(), &p.html)) {
        report(s.log, file.str(), 0, "cannot read the page");
        continue;
      }
      page = pages.len;
      pages.push(move(p));
    }
    files.get_or_add(path.str()).page = page;
  }
  // Ids first: a link can point at any page.
  for (CheckPage& p : pages) {
    p.body = format::dom_parse(p.html.str(), s.arena);
    each_element(p.body, [&](const DomNode* n) {
      const Str* id = n->attr("id");
      if (!id) return;
      String file(dir);
      file.append('/');
      file.append(p.path);
      if (!id->len() || has_space(*id)) {
        report(s.log, file.str(), 0, "<%.*s id=\"%.*s\">: an id needs a character and no spaces", (int)n->name.len(), n->name.ptr,
               (int)id->len(), id->ptr);
        return;
      }
      bool added = false;
      anchors.get_or_add(anchor_key(s.arena, p.path, *id), &added);
      if (!added) report(s.log, file.str(), 0, "the id %.*s is on more than one element", (int)id->len(), id->ptr);
    });
  }
  counts.pages = pages.len;
  counts.files = paths.len;
  static constexpr Str kLinkAttrs[] = {"href", "src"};
  for (const CheckPage& p : pages) {
    each_element(p.body, [&](const DomNode* n) {
      for (Str name : kLinkAttrs)
        if (const Str* v = n->attr(name)) check_link(s, dir, images, p, *v, files, anchors, pages, counts);
    });
  }
  check_search(s, dir, files, anchors, counts);
  // An image no page shows is one a fence no longer has (docsite pages removes those) or one put there by hand.
  for (const String& path : paths) {
    if (!images || !starts_with(path.str(), "img/") || !ends_with(path.str(), ".png")) continue;
    if (files.find(path.str())->linked) continue;
    String file(dir);
    file.append('/');
    file.append(path.str());
    report(s.log, file.str(), 0, "no page shows this image");
  }
  return s.log.errors == 0;
}

bool check_images(Site& s, Str dir, const ImageStamps& stamps, CheckCounts& counts) {
  u32 shots = 0;
  for (const Page& p : s.pages)
    for (const Fence& f : p.fences) shots += f.shots.len;
  if (!shots) return s.log.errors == 0;
  String keys_path(dir), text;
  keys_path.append("/img/keys.txt");
  if (!fs_read(keys_path.str(), &text)) {
    report(s.log, keys_path.str(), 0, "cannot read the images' keys, which docshot writes (build.bat docs)");
    return false;
  }
  HashMap<u64, u64> keys;
  image_key::read_keys(text.str(), keys);
  String rel, file;
  for (u32 pi = 0; pi < s.pages.len; pi++) {
    const Page& p = s.pages[pi];
    u64 unit = pi < stamps.units.len ? stamps.units[pi] : 0;
    u64 page_key = 0;  // page_code_key(p), at the page's first image
    bool keyed = false;
    for (const Fence& f : p.fences)
      for (const Shot& shot : f.shots) {
        if (!keyed) {
          page_key = page_code_key(p);
          keyed = true;
        }
        u64 code = shot_code_key(page_key, p, f, shot);
        for (u32 mode = 0; mode < 2; mode++) {
          bool dark = mode == 1;
          shot_file(p, shot, dark, rel);
          file.clear();
          file.append(dir);
          file.append('/');
          file.append(rel.str());
          // keys.txt holds the paths in img/.
          const u64* have = keys.find(hash_of(sub(rel.str(), 4)));
          if (!have) report(s.log, file.str(), 0, "img/keys.txt has no key for this image: docshot did not render it");
          else if (*have != image_key::key(code, stamps.env, unit, dark))
            report(s.log, file.str(), 0, "img/keys.txt has another key for this image: docshot rendered it from other files");
          else counts.images++;
        }
      }
  }
  return s.log.errors == 0;
}

// ---------------------------------------------------------------------------------------------
// docsite check --inventory (#395)

// Calls f on each node below root in document order; f returns false to leave out the node's children.
template<typename F> static void each_node(const DomNode* root, F&& f) {
  const DomNode* n = root->first;
  while (n) {
    if (f(n) && n->first) {
      n = n->first;
      continue;
    }
    while (n != root && !n->next) n = n->parent;
    n = n == root ? nullptr : n->next;
  }
}

// The parts of a page's content that are not its prose: the pager and the page foot of the frame, a code block's bar
// (its label and Copy), the images above a block with their captions, a mistake's compiler errors and a heading's link
// sign.
static bool not_prose(const DomNode* n) {
  static constexpr Str kClasses[] = {"pager", "page-foot", "code-bar", "code-gutter", "stage", "shots", "diag", "anchor"};
  for (Str c : kClasses)
    if (n->has_class(c)) return true;
  return false;
}

static bool any_space(Str t, usize i) { return space_char(t[i]) || t[i] == '\f' || t[i] == '\v'; }

// The elements that sit in a line of text: a word runs on through them ("the <code>Switch</code>." is two words).
static bool inline_element(Str name) {
  static constexpr Str kInline[] = {"a", "abbr", "b",     "code", "em",     "i",   "kbd", "mark", "q",
                                    "s", "samp", "small", "span", "strong", "sub", "sup", "u",    "var"};
  for (Str e : kInline)
    if (name == e) return true;
  return false;
}

// The box text is laid out in: its nearest ancestor that is not inline. No word runs from one box into another.
static const DomNode* text_box(const DomNode* text) {
  const DomNode* p = text->parent;
  while (p && p->is_element() && inline_element(p->name)) p = p->parent;
  return p;
}

// The words that start in text, between spaces (a no-break space among them). in_word says the text before ended in a
// word, which the first letters of text continue; it is left saying whether text ends in one.
static u32 count_words(Str t, bool& in_word) {
  u32 n = 0;
  for (usize i = 0; i < t.len(); i++) {
    bool space = any_space(t, i);
    if (!space && (u8)t[i] == 0xC2 && i + 1 < t.len() && (u8)t[i + 1] == 0xA0) {
      space = true;
      i++;
    }
    n += !space && !in_word;
    in_word = !space;
  }
  return n;
}

static constexpr Str kUiBuilders[] = {
    "div",     "el",     "txt", "txt_region_runs", "icon", "fragment", "component",
    "provide", "portal", "map", "repeat",          "once", "clone",
};
static constexpr Str kUiHelpers[] = {
    "fmt", "str", "alloc", "children", "current_ui", "document",
};

static bool preceded_by_member(Str code, usize i) {
  while (i > 0 && space_char(code[i - 1])) i--;
  return i > 0 && (code[i - 1] == '.' || (code[i - 1] == '>' && i > 1 && code[i - 2] == '-'));
}

static Str after_template_args(Str s) {
  s = skip_spaces(s);
  if (!s.len() || s[0] != '<') return s;
  u32 depth = 1;
  usize k = 1;
  for (; k < s.len() && depth; k++) {
    if (s[k] == '<') depth++;
    else if (s[k] == '>') depth--;
    else if (s[k] == ';' || s[k] == '{' || s[k] == '}' || s[k] == '\n') return Str();
  }
  return depth ? Str() : skip_spaces(sub(s, k));
}

bool draws_ui(Str code) {
  static constexpr Str kValueTypes[] = {
      "Arena",   "ArenaScope", "Array",   "Color",   "Context",  "Date",   "Document", "Event",  "Fn",
      "HashMap", "HookScope",  "Layout",  "Node",    "OnceSite", "PaintRef", "Rect",   "Reducer", "Ref",
      "Route",   "Router",     "Runtime", "Screen",  "Site",     "Slice",  "Span",     "StateHandle", "Str",
      "String",  "Style",      "Theme",   "Ui",      "V2",       "V4",
  };
  for (usize i = 0; i < code.len(); i++) {
    if (i > 0 && word_char(code[i - 1])) continue;
    if (preceded_by_member(code, i)) continue;
    Str rest = sub(code, i);
    Str name = word_at(rest);
    if (!name.len()) continue;
    Str call = after_template_args(sub(rest, name.len()));
    if (!call.len() || call[0] != '(') continue;
    for (Str b : kUiBuilders)
      if (name == b) return true;
    if (name[0] >= 'A' && name[0] <= 'Z') {
      bool has_lower = false;
      for (char ch : name) has_lower = has_lower || (ch >= 'a' && ch <= 'z');
      if (!has_lower) continue;
      bool value_type = false;
      for (Str v : kValueTypes) value_type = value_type || (name == v);
      if (!value_type) return true;
    }
  }
  return false;
}

// s with its spaces made single, and none next to a character that is not a word's: "const Node *" reads
// "const Node*", "decltype( auto )" reads "decltype(auto)".
static void tight(Str s, String& out) {
  out.clear();
  for (usize i = 0; i < s.len(); i++) {
    if (!space_char(s[i])) {
      out.append(s[i]);
      continue;
    }
    while (i + 1 < s.len() && space_char(s[i + 1])) i++;
    if (out.len() && word_char(out.str()[out.len() - 1]) && i + 1 < s.len() && word_char(s[i + 1])) out.append(' ');
  }
}

void bare_code(Str code, String& out) {
  Array<syntax::Span> spans;
  syntax::highlight(syntax::Lang::Cpp, code, &spans);
  out.clear();
  u32 at = 0;
  for (const syntax::Span& sp : spans) {
    if ((sp.tok != syntax::Tok::Comment && sp.tok != syntax::Tok::String) || sp.from < at || sp.to > code.len()) continue;
    out.append(sub(code, at, sp.from - at));
    for (u32 i = sp.from; i < sp.to; i++) out.append(' ');
    at = sp.to;
  }
  out.append(sub(code, at));
}

bool example_fn(Str code, String& ret, Str& body) {
  ret.clear();
  body = Str();
  // The search reads the code bare, whose bytes are the code's at the same offsets.
  String bare_text, params;
  bare_code(code, bare_text);
  Str bare = bare_text.str();
  for (usize i = 0; i < bare.len(); i++) {
    if ((i > 0 && word_char(bare[i - 1])) || !keyword(sub(bare, i), "example")) continue;
    Str open = skip_spaces(sub(bare, i + 7));
    usize line = i;
    while (line > 0 && bare[line - 1] != '\n') line--;
    Str type = trim(sub(bare, line, i - line));
    // A call at the start of its line, example(), has no return type.
    if (!open.len() || open[0] != '(' || !type.len()) continue;
    usize from = (usize)(open.ptr - bare.ptr) + 1, close = from;
    for (u32 depth = 1; close < bare.len(); close++) {
      if (bare[close] == '(') depth++;
      else if (bare[close] == ')' && !--depth) break;
    }
    if (close == bare.len()) continue;
    tight(sub(bare, from, close - from), params);
    if (params.len() && params.str() != "void") continue;
    // Its block opens at the first { after the parameters; a ; before it ends a declaration, which has none.
    usize first = close + 1;
    while (first < bare.len() && bare[first] != '{' && bare[first] != ';') first++;
    if (first == bare.len() || bare[first] == ';') continue;
    usize last = first + 1;
    for (u32 depth = 1; last < bare.len(); last++) {
      if (bare[last] == '{') depth++;
      else if (bare[last] == '}' && !--depth) {
        last++;
        break;
      }
    }
    tight(type, ret);
    body = sub(code, first, last - first);
    return true;
  }
  return false;
}

// The names in code that a reader must know, left to right: a free UI builder/helper call (div, txt, component,
// current_ui...), a host Ui call (ui.mount), a hook (use_state), a capitalized function called (Switch) and a props
// type (RowProps).
static void code_names(Str code, Array<Str>& out) {
  auto lower_end = [](Str s, usize i) {
    while (i < s.len() && ((s[i] >= 'a' && s[i] <= 'z') || s[i] == '_')) i++;
    return i;
  };
  auto word_ends = [](Str s, usize i) { return i == s.len() || !word_char(s[i]); };
  for (usize i = 0; i < code.len();) {
    Str rest = sub(code, i);
    usize len = 0;
    if (i == 0 || !word_char(code[i - 1])) {
      if (starts_with(rest, "ui.") || starts_with(rest, "use_")) {
        usize from = rest[1] == 'i' ? 3 : 4, end = lower_end(rest, from);
        if (end > from && word_ends(rest, end)) len = end;
      } else if (rest[0] >= 'a' && rest[0] <= 'z' && !preceded_by_member(code, i)) {
        Str name = word_at(rest);
        bool known = false;
        for (Str b : kUiBuilders) known = known || (name == b);
        for (Str h : kUiHelpers) known = known || (name == h);
        if (known) {
          Str call = after_template_args(sub(rest, name.len()));
          if (call.len() && call[0] == '(') len = name.len();
        }
      } else if (rest[0] >= 'A' && rest[0] <= 'Z') {
        usize end = 1;
        while (end < rest.len() && word_char(rest[end]) && rest[end] != '_') end++;
        usize paren = end;
        while (paren < rest.len() && any_space(rest, paren)) paren++;
        bool call = end >= 2 && paren < rest.len() && rest[paren] == '(';
        bool props = end > 5 && ends_with(sub(rest, 0, end), "Props") && word_ends(rest, end);
        if (call || props) len = end;
      }
    }
    if (len) out.push(sub(rest, 0, len));
    i += len ? len : 1;
  }
}

struct InventoryName {
  String name;
  u32 block = 0;  // the first block that uses it
};

// The line of one page (path in the site, body its parsed HTML), its numbers added to counts.
static void inventory_page(Str path, const DomNode* body, String& out, InventoryCounts& counts) {
  const DomNode* content = body->query("main.doc");
  if (!content) content = body;
  u32 words = 0, images = 0, thin = 0, ui = 0, ui_no_image = 0;
  Array<u32> after;        // by block, the words of prose after it
  Array<usize> starts;     // by block, the length of the prose before it
  Array<InventoryName> names;
  Array<Str> found;
  String prose, code, bare;        // the prose's text, a space between its boxes; a block's code and its bare form
  bool open = false;               // words still go to the last block: no heading since
  bool in_word = false;            // the prose ends in a word that the next text can continue
  const DomNode* box = nullptr;    // the box of the last text
  auto end_word = [&] {
    in_word = false;
    if (prose.len() && prose.str()[prose.len() - 1] != ' ') prose.append(' ');
  };
  each_element(content, [&](const DomNode* n) { images += n->name == "img"; });
  each_node(content, [&](const DomNode* n) {
    if (n->is_text()) {
      const DomNode* b = text_box(n);
      if (b != box) end_word();
      box = b;
      u32 w = count_words(n->value, in_word);
      words += w;
      if (open) after.last() += w;
      prose.append(n->value);
      return false;
    }
    if (!n->is_element()) return false;
    bool skip = not_prose(n);
    if (skip || !inline_element(n->name)) end_word();
    if (skip) return false;
    if (n->name == "pre") {
      code.clear();
      n->text_content(code);
      bool image = false;
      for (const DomNode* a = n->parent; a && a != content; a = a->parent) image = image || a->has_class("example");
      bare_code(code.str(), bare);
      if (draws_ui(bare.str())) {
        ui++;
        ui_no_image += !image;
      }
      found.clear();
      code_names(bare.str(), found);
      for (Str f : found) {
        bool seen = false;
        for (const InventoryName& name : names) seen = seen || name.name.str() == f;
        if (!seen) names.push({String(f), after.len});
      }
      starts.push(prose.len());
      after.push(0);
      open = true;
      return false;
    }
    if (n->name.len() == 2 && n->name[0] == 'h' && n->name[1] >= '1' && n->name[1] <= '6') open = false;
    return true;
  });
  for (u32 w : after) thin += w < kExplained;
  Array<u32> unexplained, late;
  for (u32 i = 0; i < names.len; i++) {
    isize at = find(prose.str(), names[i].name.str());
    if (at < 0) unexplained.push(i);
    else if ((usize)at >= starts[names[i].block]) late.push(i);
  }
  auto by_name = [&](u32 a, u32 b) { return str_less(names[a].name.str(), names[b].name.str()); };
  sort_indices(unexplained, by_name);
  sort_indices(late, by_name);
  out.appendf("%.*s\tblocks=%u\tthin=%u\tui=%u\tui_no_image=%u\timages=%u\twords=%u\tunexplained=", (int)path.len(), path.ptr,
              after.len, thin, ui, ui_no_image, images, words);
  for (u32 i = 0; i < unexplained.len; i++) {
    if (i) out.append(' ');
    out.append(names[unexplained[i]].name.str());
  }
  out.append("\tlate=");
  for (u32 i = 0; i < late.len; i++) {
    if (i) out.append(' ');
    out.append(names[late[i]].name.str());
  }
  out.append('\n');
  counts.pages++;
  counts.blocks += after.len;
  counts.thin += thin;
  counts.ui += ui;
  counts.ui_no_image += ui_no_image;
  counts.words += words;
  if (after.len) {
    counts.code_pages++;
    counts.code_pages_no_image += !images;
  }
  if (unexplained.len) {
    counts.unexplained_pages++;
    counts.unexplained += unexplained.len;
  }
  if (late.len) {
    counts.late_pages++;
    counts.late += late.len;
  }
}

bool inventory_site(Site& s, Str dir, String& out, InventoryCounts& counts) {
  Array<String> paths;
  if (!fs_list(dir, &paths)) {
    report(s.log, dir, 0, "cannot list the site's files");
    return false;
  }
  Array<u32> pages;
  for (u32 i = 0; i < paths.len; i++)
    if (ends_with(paths[i].str(), ".html")) pages.push(i);
  sort_indices(pages, [&](u32 a, u32 b) { return str_less(paths[a].str(), paths[b].str()); });
  for (u32 i : pages) {
    String file(dir), html;
    file.append('/');
    file.append(paths[i].str());
    if (!fs_read(file.str(), &html)) {
      report(s.log, file.str(), 0, "cannot read the page");
      continue;
    }
    ArenaScope scope(scratch());
    inventory_page(paths[i].str(), format::dom_parse(html.str(), scratch()), out, counts);
  }
  return s.log.errors == 0;
}

}  // namespace iw::docsite
