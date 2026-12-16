// Markdown pages. scan_page (pass 1) reads every page's title, lead and heading ids before
// render_page (pass 2) writes any page, so a link's #fragment can be checked against its target.
#include "docsite.h"

namespace iw::docsite {

static u32 node_line(const Ctx& c, const md::Node* n) { return line_of(c.page->text.str(), n->start); }

// The comment of an HTML block: "<!-- docsite: cards -->" gives *name "cards". False for other HTML,
// and for a block with more after its first "-->": the repository's view shows the text of
// "<!-- a --> text <!-- b -->". That "-->" may share dashes with "<!--": HTML reads "<!-->" and
// "<!--->" as whole comments, so it shows the text after them too (#392 review 2, L3).
bool html_comment(const md::Node* n, Str* name) {
  Str t = trim(n->text);
  *name = Str();
  if (!starts_with(t, "<!--") || t.len() < 7 || find(t, "-->", 2) != (isize)(t.len() - 3)) return false;
  t = trim(sub(t, 4, t.len() - 7));
  if (starts_with(t, "docsite:")) *name = trim(sub(t, 8));
  return true;
}

void scan_page(Site& s, Page& p) {
  p.doc = parse_md(s, p.text.str());
  Str src = p.src.str();
  const md::Node* first = p.doc->root->first_child;
  Str name;
  while (first && first->kind == md::Kind::HtmlBlock && html_comment(first, &name) && !name.len()) first = first->next;
  if (!first || first->kind != md::Kind::Heading || first->level != 1)
    report(s.log, src, first ? line_of(p.text.str(), first->start) : 1, "a page starts with its title: # Title");
  for (md::Walk walk{p.doc->root}; walk.next();) {
    const md::Node* h = walk.node;
    if (!walk.entering || h->kind != md::Kind::Heading) continue;
    String text;
    plain_text(h, text);
    String id;
    heading_slug(id, text.str());
    u32 line = line_of(p.text.str(), h->start);
    // "## ?" or "## `==`": the table of contents would link "#", and a second one "#-1".
    if (!id.len()) report(s.log, src, line, "this heading makes no id: add a word");
    // After unique_id: a second "## Search hit" gets "search-hit-1", a search result's id.
    unique_id(p.ids, id);
    if (is_frame_id(id.str()))
      report(s.log, src, line, "the heading id '%s' is taken by the page frame: reword the heading", id.c_str());
    if (h->level == 1) {
      if (h != first) report(s.log, src, line, "a page has one # heading, its title, at the top");
      else p.title = text.clone();
    }
    if (h->level == 2 && h->parent == p.doc->root) p.toc.push({id.clone(), move(text)});
    p.ids.push(move(id));
  }
  if (first && first->kind == md::Kind::Heading && first->next && first->next->kind == md::Kind::Paragraph)
    plain_text(first->next, p.lead);
  scan_fences(s, p);
}

// ---------------------------------------------------------------------------------------------
// Links

// Appends a repository path to a URL, escaping what a URL path cannot hold.
static void append_escaped(String& out, Str text, Str keep) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  for (char ch : text) {
    u8 b = (u8)ch;
    bool ok = (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || (b >= '0' && b <= '9') || find(keep, ch) >= 0;
    if (ok) {
      out.append(ch);
    } else {
      out.append('%');
      out.append(kHex[b >> 4]);
      out.append(kHex[b & 15]);
    }
  }
}

static void append_url_path(String& out, Str path) { append_escaped(out, path, "-._~/!$&'()*+,;=:@"); }

void append_fragment(String& out, Str id) {
  out.append('#');
  append_escaped(out, id, "-._~/?!$&'()*+,;=:@");
}

void repo_url(const Site& s, Str path, bool dir, String& out) {
  out.append(kRepoUrl);
  out.append(dir ? Str("/tree/") : Str("/blob/"));
  out.append(s.commit);
  if (path.len()) {
    out.append('/');
    append_url_path(out, path);
  }
}

// The last line a repository fragment names ("L12" or "L12-L40", as the repository's file view
// numbers lines); 0 when frag is not one.
static u32 line_fragment(Str frag) {
  usize i = 0;
  u32 last = 0;
  for (int part = 0; part < 2; part++) {
    if (i >= frag.len() || frag[i] != 'L') return 0;
    usize start = ++i;
    u32 n = 0;
    while (i < frag.len() && frag[i] >= '0' && frag[i] <= '9' && n < 100000000) n = n * 10 + (u32)(frag[i++] - '0');
    if (i == start || n == 0 || n < last) return 0;
    last = n;
    if (i == frag.len()) return last;
    if (part == 1 || frag[i] != '-') return 0;
    i++;
  }
  return 0;
}

// "top", which the HTML rules make the top of every page (kFrameIds): check accepts it too.
static bool is_top(Str fragment) { return fragment == "top"; }

bool map_link(Ctx& c, Str dest, u32 line, String& href) {
  Site& s = *c.site;
  Page& p = *c.page;
  Str src = p.src.str();
  href.clear();
  s.links++;
  // In any case, as check reads them: "HTTPS://example.com" is a web link.
  if (Str scheme = url_scheme(dest); scheme.len()) {
    bool web = (ascii_ieq(scheme, "http") || ascii_ieq(scheme, "https")) && starts_with(sub(dest, scheme.len()), "://");
    if (web || ascii_ieq(scheme, "mailto")) {
      href.append(dest);
      return true;
    }
    report(s.log, src, line, "%.*s: links use http, https, mailto or a repository path", (int)dest.len(), dest.ptr);
    return false;
  }
  Str path = dest, frag;
  isize hash = find(dest, '#');
  if (hash >= 0) {
    path = sub(dest, 0, (usize)hash);
    frag = sub(dest, (usize)hash + 1);
  }
  isize query = find(path, '?');
  if (query >= 0) path = sub(path, 0, (usize)query);
  String fragment;
  percent_decode(fragment, frag);
  if (!path.len()) {
    if (!fragment.len()) {
      report(s.log, src, line, "an empty link");
      return false;
    }
    if (!is_top(fragment.str()) && !has_id(p.ids, fragment.str())) {
      report(s.log, src, line, "#%s: no heading on this page has that id", fragment.c_str());
      return false;
    }
    append_fragment(href, fragment.str());
    return true;
  }
  String decoded, target;
  percent_decode(decoded, path);
  // A note's links are written for the markdown API page that holds it (Page::base).
  if (!resolve_path(dir_of(p.base.len() ? p.base.str() : src), decoded.str(), target)) {
    report(s.log, src, line, "%.*s leaves the repository", (int)dest.len(), dest.ptr);
    return false;
  }
  // Lines of a source file ("button.h#L19-L41"): only the repository's view shows them, at the
  // site's commit so the numbers still match.
  if (u32 last = line_fragment(fragment.str()); last && !ends_with(target.str(), ".md")) {
    String text;
    if (fs_kind(target.str()) != PathKind::File || !fs_read(target.str(), &text)) {
      report(s.log, src, line, "%.*s: no such file (%s)", (int)dest.len(), dest.ptr, target.c_str());
      return false;
    }
    u32 lines = line_of(text.str(), text.len());
    if (text.len() && text.str()[text.len() - 1] == '\n') lines--;
    if (last > lines) {
      report(s.log, src, line, "%.*s: %s has %u lines", (int)dest.len(), dest.ptr, target.c_str(), lines);
      return false;
    }
    repo_url(s, target.str(), false, href);
    append_fragment(href, fragment.str());
    return true;
  }
  u32 t = find_page_by_src(s, target.str());
  if (t == kNone && starts_with(target.str(), "docs/api/") && ends_with(target.str(), ".md")) {
    // The markdown API pages (docs/api/**/*.md) are not on the site: the API pages replace them.
    String header("src/");
    header.append(sub(target.str(), 9, target.len() - 9 - 3));
    header.append(".h");
    t = find_page_by_src(s, header.str());
    if (t == kNone) {
      report(s.log, src, line, "%s: no API page for %s", target.c_str(), header.c_str());
      return false;
    }
  }
  if (t != kNone) {
    const Page& tp = s.pages[t];
    if (fragment.len() && !is_top(fragment.str()) && !has_id(tp.ids, fragment.str())) {
      report(s.log, src, line, "%.*s: %s has no heading with that id", (int)dest.len(), dest.ptr, tp.src.c_str());
      return false;
    }
    // By URL: a note's page is its API page.
    if (tp.url.str() != p.url.str()) {
      href.append(c.root.str());
      href.append(tp.url.str());
    }
    if (fragment.len()) append_fragment(href, fragment.str());
    if (!href.len()) href.append("#top");
    return true;
  }
  for (const FileItem& f : s.files) {
    if (f.src.str() != target.str()) continue;
    href.append(c.root.str());
    href.append(f.path.str());
    return true;
  }
  PathKind kind = fs_kind(target.str());
  if (kind == PathKind::None) {
    report(s.log, src, line, "%.*s: no such file (%s)", (int)dest.len(), dest.ptr, target.c_str());
    return false;
  }
  // The repository's view of a source file has ids for its lines only (above); a markdown file's
  // view has its headings' ids, which this does not check.
  if (fragment.len() && kind == PathKind::File && !ends_with(target.str(), ".md")) {
    report(s.log, src, line, "%.*s: a fragment on a repository file names its lines: #L12 or #L12-L40", (int)dest.len(),
           dest.ptr);
    return false;
  }
  repo_url(s, target.str(), kind == PathKind::Dir, href);
  if (fragment.len()) append_fragment(href, fragment.str());
  return true;
}

// ---------------------------------------------------------------------------------------------
// Rendering

struct CalloutKind {
  Str marker, cls, title;
  Icon icon;
};
static constexpr CalloutKind kCallouts[] = {
  {"[!NOTE]", "callout note", "Note.", Icon::Info},
  {"[!TIP]", "callout tip", "Tip.", Icon::Lightbulb},
  {"[!IMPORTANT]", "callout important", "Important.", Icon::CircleExclamationPoint},
  {"[!WARNING]", "callout warning", "Warning.", Icon::TriangleExclamationPoint},
  {"[!CAUTION]", "callout caution", "Caution.", Icon::OctagonX},
};

// A block quote that starts with [!NOTE] (or another marker) on its own line. *rest: the inlines
// after the marker's line.
static const CalloutKind* callout_of(const md::Node* quote, const md::Node** rest) {
  const md::Node* para = quote->first_child;
  if (!para || para->kind != md::Kind::Paragraph) return nullptr;
  String marker;
  const md::Node* n = para->first_child;
  for (; n && n->kind == md::Kind::Text; n = n->next) marker.append(n->text);
  if (n && n->kind != md::Kind::SoftBreak && n->kind != md::Kind::HardBreak) return nullptr;
  Str m = trim(marker.str());
  for (const CalloutKind& k : kCallouts) {
    if (!ascii_ieq(m, k.marker)) continue;
    *rest = n ? n->next : nullptr;
    return &k;
  }
  return nullptr;
}

static void inlines(Ctx& c, DomWriter& w, const md::Node* first);
static void blocks(Ctx& c, DomWriter& w, const md::Node* first, bool tight);

static void tag(Ctx& c, DomWriter& w, Str name, const md::Node* n) {
  w.open(name);
  inlines(c, w, n->first_child);
  w.close();
}

static void link(Ctx& c, DomWriter& w, const md::Node* n) {
  String href;
  bool ok = map_link(c, n->text, node_line(c, n), href);
  if (c.flat) {
    inlines(c, w, n->first_child);
    return;
  }
  w.open("a");
  if (ok) w.attr("href", href.str());
  if (n->extra.len()) w.attr("title", n->extra);
  if (n->first_child) inlines(c, w, n->first_child);
  else w.text(n->text);
  w.close();
}

// site.css shows the code in a body cell as an inline block, and a line may break on either side of an inline block even
// next to punctuation: "(" could end one line and the code start the next. So the punctuation touching that code, "("
// before it and ")," after it, goes with it into a span that does not wrap.
static bool cell_code(const md::Node* n) {
  return n && n->kind == md::Kind::Code && n->parent && n->parent->kind == md::Kind::TableCell &&
         !n->parent->parent->has(md::kHeader);
}

// The text of node t that stays outside the spans: [*head, *tail), between the ")," that goes with the code before t
// and the "(" that goes with the code after it.
static void glue_bounds(const md::Node* t, usize* head, usize* tail) {
  Str s = t->text;
  usize a = 0, b = s.len();
  if (cell_code(t->prev))
    while (a < b && find(".,;:!?)]", s[a]) >= 0) a++;
  if (cell_code(t->next))
    while (b > a && find("([", s[b - 1]) >= 0) b--;
  *head = a;
  *tail = b;
}

static void inline_code(DomWriter& w, const md::Node* n) {
  Str before, after;
  usize head, tail;
  if (cell_code(n) && n->prev && n->prev->kind == md::Kind::Text) {
    glue_bounds(n->prev, &head, &tail);
    before = sub(n->prev->text, tail);
  }
  if (cell_code(n) && n->next && n->next->kind == md::Kind::Text) {
    glue_bounds(n->next, &head, &tail);
    after = sub(n->next->text, 0, head);
  }
  bool glue = before.len() || after.len();
  if (glue) {
    w.open("span");
    w.attr("class", "glue");
    w.text(before);
  }
  w.open("code");
  w.text(n->text);
  w.close();
  if (glue) {
    w.text(after);
    w.close();
  }
}

static void inline_node(Ctx& c, DomWriter& w, const md::Node* n) {
  Str name;
  usize head, tail;
  switch (n->kind) {
    case md::Kind::Text:
      glue_bounds(n, &head, &tail);
      w.text(sub(n->text, head, tail - head));
      break;
    case md::Kind::SoftBreak:
      w.text("\n");
      break;
    case md::Kind::HardBreak:
      w.open("br");
      w.close();
      break;
    case md::Kind::Code: inline_code(w, n); break;
    case md::Kind::Emph:
      tag(c, w, "em", n);
      break;
    case md::Kind::Strong:
      tag(c, w, "strong", n);
      break;
    case md::Kind::Strikethrough:
      tag(c, w, "del", n);
      break;
    case md::Kind::Link:
      link(c, w, n);
      break;
    case md::Kind::HtmlInline:
      if (!html_comment(n, &name))
        report(c.site->log, c.page->src.str(), node_line(c, n), "raw HTML (%.*s): write it in markdown", (int)n->text.len(),
               n->text.ptr);
      break;
    default:
      report(c.site->log, c.page->src.str(), node_line(c, n), "%s is not supported on the site yet", md::kind_name(n->kind));
  }
}

static void inlines(Ctx& c, DomWriter& w, const md::Node* first) {
  for (const md::Node* n = first; n; n = n->next) inline_node(c, w, n);
}

static void heading(Ctx& c, DomWriter& w, const md::Node* h) {
  Page& p = *c.page;
  Str id = c.heading < p.ids.len ? p.ids[c.heading].str() : Str();
  c.heading++;
  char name[3] = {'h', (char)('0' + h->level), 0};
  w.open(Str(name, 2));
  if (id.len()) w.attr("id", id);
  inlines(c, w, h->first_child);
  if (h->level > 1 && id.len()) {
    String href, label("Link to ");
    append_fragment(href, id);
    plain_text(h, label);
    w.open("a");
    w.attr("class", "anchor");
    w.attr("href", href.str());
    w.attr("aria-label", label.str());
    w.text("#");
    w.close();
  }
  w.close();
}

static void list(Ctx& c, DomWriter& w, const md::Node* l) {
  bool ordered = l->has(md::kOrdered);
  w.open(ordered ? Str("ol") : Str("ul"));
  if (ordered && l->number != 1) w.attr("start", (i32)l->number);
  bool tight = l->has(md::kTight);
  for (const md::Node* item = l->first_child; item; item = item->next) {
    w.open("li");
    if (item->has(md::kTask)) {
      w.attr("class", "task");
      w.open("input");
      w.attr("type", "checkbox");
      w.flag("disabled");
      if (item->has(md::kChecked)) w.flag("checked");
      w.close();
      w.text(" ");
    }
    blocks(c, w, item->first_child, tight);
    w.close();
  }
  w.close();
}

static void table(Ctx& c, DomWriter& w, const md::Node* t) {
  static constexpr Str kAlign[] = {"", "text-align: left", "text-align: center", "text-align: right"};
  w.open("div");
  w.attr("class", "table-wrap");
  w.open("table");
  bool body = false;
  for (const md::Node* row = t->first_child; row; row = row->next) {
    bool header = row->has(md::kHeader);
    if (header) {
      w.open("thead");
    } else if (!body) {
      w.open("tbody");
      body = true;
    }
    w.open("tr");
    u32 col = 0;
    for (const md::Node* cell = row->first_child; cell && col < t->number; cell = cell->next, col++) {
      w.open(header ? Str("th") : Str("td"));
      if (cell->level && cell->level < IW_COUNT(kAlign)) w.attr("style", kAlign[cell->level]);
      inlines(c, w, cell->first_child);
      w.close();
    }
    for (; col < t->number; col++) {
      w.open(header ? Str("th") : Str("td"));
      w.close();
    }
    w.close();
    if (header) w.close();
  }
  if (body) w.close();
  w.close();
  w.close();
}

static void callout(Ctx& c, DomWriter& w, const CalloutKind& k, const md::Node* quote, const md::Node* rest) {
  w.open("div");
  w.attr("class", k.cls);
  icon(c, w, k.icon);
  w.open("div");
  w.open("p");
  w.open("strong");
  w.text(k.title);
  w.close();
  if (rest) {
    w.text(" ");
    inlines(c, w, rest);
  }
  w.close();
  blocks(c, w, quote->first_child->next, false);
  w.close();
  w.close();
}

static void code_block(Ctx& c, DomWriter& w, const md::Node* b) {
  for (const Fence& f : c.page->fences) {
    if (f.node != b) continue;
    write_fence(c, w, f);
    return;
  }
  Str code = b->text;
  if (ends_with(code, "\n")) code = sub(code, 0, code.len() - 1);
  syntax::Lang lang = b->has(md::kFenced) ? fence_lang(md::code_language(b)) : syntax::Lang::Plain;
  write_code(c, w, code, lang, "code", fence_label(lang));
}

static void block(Ctx& c, DomWriter& w, const md::Node* b, bool tight) {
  Page& p = *c.page;
  Str name;
  switch (b->kind) {
    case md::Kind::Paragraph:
      if (tight) {
        inlines(c, w, b->first_child);
        break;
      }
      w.open("p");
      if (b->parent == p.doc->root && b->prev && b->prev->kind == md::Kind::Heading && b->prev->level == 1)
        w.attr("class", "lead");
      inlines(c, w, b->first_child);
      w.close();
      break;
    case md::Kind::Heading:
      heading(c, w, b);
      break;
    case md::Kind::ThematicBreak:
      w.open("hr");
      w.close();
      break;
    case md::Kind::CodeBlock:
      code_block(c, w, b);
      break;
    case md::Kind::HtmlBlock:
      if (!html_comment(b, &name))
        report(c.site->log, p.src.str(), node_line(c, b), "raw HTML: write it in markdown");
      else if (name.len())
        report(c.site->log, p.src.str(), node_line(c, b), "the docsite: %.*s directive goes at the top level of the page",
               (int)name.len(), name.ptr);
      break;
    case md::Kind::BlockQuote: {
      const md::Node* rest = nullptr;
      if (const CalloutKind* k = callout_of(b, &rest)) {
        callout(c, w, *k, b, rest);
        break;
      }
      w.open("blockquote");
      blocks(c, w, b->first_child, false);
      w.close();
      break;
    }
    case md::Kind::List:
      list(c, w, b);
      break;
    case md::Kind::Table:
      table(c, w, b);
      break;
    default:
      report(c.site->log, p.src.str(), node_line(c, b), "%s is not supported on the site yet", md::kind_name(b->kind));
  }
}

static void blocks(Ctx& c, DomWriter& w, const md::Node* first, bool tight) {
  for (const md::Node* b = first; b; b = b->next) block(c, w, b, tight);
}

// <!-- docsite: cards --> above a list of "[Title](page.md): what it covers" items.
static void cards(Ctx& c, DomWriter& w, const md::Node* l) {
  w.open("div");
  w.attr("class", "cards");
  for (const md::Node* item = l->first_child; item; item = item->next) {
    const md::Node* para = item->first_child;
    const md::Node* a = para && para->kind == md::Kind::Paragraph ? para->first_child : nullptr;
    if (!a || a->kind != md::Kind::Link || para->next) {
      report(c.site->log, c.page->src.str(), node_line(c, item),
             "a card is one line that starts with a link: - [Title](page.md): what it covers");
      continue;
    }
    String href;
    bool ok = map_link(c, a->text, node_line(c, a), href);
    c.flat = true;
    w.open("a");
    w.attr("class", "card");
    if (ok) w.attr("href", href.str());
    w.open("b");
    inlines(c, w, a->first_child);
    icon(c, w, Icon::ArrowRight);
    w.close();
    w.open("span");
    for (const md::Node* n = a->next; n; n = n->next) {
      if (n == a->next && n->kind == md::Kind::Text) {
        Str t = n->text;
        if (starts_with(t, ":")) t = sub(t, 1);
        while (t.len() && t[0] == ' ') t = sub(t, 1);
        w.text(t);
      } else {
        inline_node(c, w, n);
      }
    }
    w.close();
    w.close();
    c.flat = false;
  }
  w.close();
}

// <!-- docsite: sections -->: a card per section of the tree.
static void section_cards(Ctx& c, DomWriter& w) {
  Site& s = *c.site;
  w.open("div");
  w.attr("class", "cards sections");
  for (const Section& sec : s.sections) {
    if (!sec.count) continue;
    String href(c.root.str());
    href.append(s.pages[sec.first].url.str());
    w.open("a");
    w.attr("class", "card");
    w.attr("href", href.str());
    w.open("b");
    icon(c, w, sec.icon);
    w.text(sec.title.str());
    w.close();
    w.open("span");
    w.text(sec.desc.str());
    w.close();
    w.close();
  }
  w.close();
}

static void crumbs(Ctx& c, String& body) {
  const Site& s = *c.site;
  const Page& p = *c.page;
  if (p.section == kNone) return;
  const Section& sec = s.sections[p.section];
  DomWriter w;
  w.out = &body;
  String href(c.root.str());
  href.append(s.pages[sec.first].url.str());
  w.open("nav");
  w.attr("class", "crumbs");
  w.attr("aria-label", "Breadcrumb");
  w.open("a");
  w.attr("href", href.str());
  w.text(sec.title.str());
  w.close();
  icon(c, w, Icon::ChevronRight);
  w.open("span");
  w.attr("aria-current", "page");
  w.text(p.label.str());
  w.close();
  w.close();
  if (!w.finish()) report(c.site->log, p.src.str(), 0, "internal error: the breadcrumbs are not well-formed HTML");
  body.append('\n');
}

// Reports a block whose writer did not finish: one nested deeper than the writer's stack, or a bug.
static void finish_block(Ctx& c, DomWriter& w, const md::Node* b) {
  if (w.finish()) return;
  // A failed open stops the writer, so a block nested deeper than its stack leaves the stack full.
  if (w.depth == IW_COUNT(w.stack))
    report(c.site->log, c.page->src.str(), node_line(c, b), "nested too deep for the site: %u open elements at most",
           (u32)IW_COUNT(w.stack));
  else report(c.site->log, c.page->src.str(), node_line(c, b), "internal error: this block is not well-formed HTML");
}

void render_page(Ctx& c, String& body) {
  Page& p = *c.page;
  c.heading = 0;
  crumbs(c, body);
  for (const md::Node* b = p.doc->root->first_child; b; b = b->next) {
    DomWriter w;
    w.out = &body;
    Str name;
    if (b->kind == md::Kind::HtmlBlock && html_comment(b, &name)) {
      if (!name.len()) continue;
      if (name == "sections") {
        section_cards(c, w);
      } else if (name == "cards") {
        const md::Node* l = b->next;
        if (!l || l->kind != md::Kind::List) {
          report(c.site->log, p.src.str(), node_line(c, b), "docsite: cards goes right above a list of links");
          continue;
        }
        cards(c, w, l);
        b = l;
      } else {
        report(c.site->log, p.src.str(), node_line(c, b), "unknown directive docsite: %.*s", (int)name.len(), name.ptr);
        continue;
      }
    } else {
      block(c, w, b, false);
    }
    finish_block(c, w, b);
    body.append('\n');
  }
}

void render_note(Ctx& c, String& body, const Note& n) {
  for (const md::Node* b = n.first; b && b != n.end; b = b->next) {
    Str name;
    if (b->kind == md::Kind::HtmlBlock && html_comment(b, &name)) {
      if (name.len())
        report(c.site->log, c.page->src.str(), node_line(c, b), "the docsite: %.*s directive is for pages, not notes",
               (int)name.len(), name.ptr);
      continue;
    }
    DomWriter w;
    w.out = &body;
    block(c, w, b, false);
    finish_block(c, w, b);
    body.append('\n');
  }
}

}  // namespace iw::docsite
