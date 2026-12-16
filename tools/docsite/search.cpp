// The search index, search-index.js. site.js loads it through a script element the first time the
// search dialog opens (fetch() cannot read files from disk). One page or entry per line, and after
// "self.IW_SEARCH = " the text is JSON, which docsite check reads back:
//   self.IW_SEARCH = {"v": 1, "pages": [
//   [url, title, section],
//   ...
//   ], "entries": [
//   [page, anchor, kind, title, text],
//   ...
//   ]};
// A page's section is its place in the tree ("API reference \u203a Values and storage"; "" for
// Home). An entry is a page (kind 0), a heading (1), an API symbol (2) or a mistake fence's compiler
// error (3); anchor is the id it links to on its page ("" for the top of the page) and text the
// start of what it says.
#include "docsite.h"

namespace iw::docsite {

// About 160 bytes of text, its spaces collapsed, cut at a word (never inside a UTF-8 sequence).
static void snippet(Str text, String& out) {
  constexpr usize kMax = 160;
  String t;
  bool space = false;
  for (char ch : text) {
    if (space_char(ch)) {
      space = t.len() > 0;
      continue;
    }
    if (space) t.append(' ');
    space = false;
    t.append(ch);
    if (t.len() > kMax) break;
  }
  Str s = t.str();
  if (s.len() > kMax) {
    usize cut = kMax;
    while (cut > 0 && s[cut] != ' ') cut--;
    if (!cut) {
      cut = kMax;
      while (cut > 0 && ((u8)s[cut] & 0xC0) == 0x80) cut--;
    }
    s = sub(s, 0, cut);
  }
  out.append(s);
}

namespace {
struct IndexEntries {
  String& out;
  u32 count = 0;
  void add(u32 page, Str anchor, u32 kind, Str title, Str text) {
    out.append(count++ ? Str(",\n[") : Str("["));
    out.appendf("%u, ", page);
    json::write_string(out, anchor, true);
    out.appendf(", %u, ", kind);
    json::write_string(out, title, true);
    out.append(", ");
    String s;
    snippet(text, s);
    json::write_string(out, s.str(), true);
    out.append(']');
  }
};
}  // namespace

// A markdown page's headings (but its title) and the errors of its mistake fences, each under the
// heading above it.
static void markdown_entries(const Page& p, u32 pi, IndexEntries& e) {
  u32 heading = 0;  // entered so far; scan_page gave them p.ids in the same order
  Str id;           // the heading above, empty under the title
  String title;
  for (md::Walk walk{p.doc->root}; walk.next();) {
    const md::Node* b = walk.node;
    if (!walk.entering) continue;
    if (b->kind == md::Kind::Heading) {
      Str hid = heading < p.ids.len ? p.ids[heading].str() : Str();
      heading++;
      id = Str();
      title.clear();
      if (b->level == 1) continue;
      id = hid;
      plain_text(b, title);
      // The heading's text is the first paragraph under it.
      String text;
      for (const md::Node* n = b->next; n && n->kind != md::Kind::Heading; n = n->next)
        if (n->kind == md::Kind::Paragraph) {
          plain_text(n, text);
          break;
        }
      e.add(pi, id, 1, title.str(), text.str());
    } else if (b->kind == md::Kind::CodeBlock) {
      for (const Fence& f : p.fences) {
        if (f.node != b) continue;
        for (const String& d : f.diags) {
          Diag diag;
          e.add(pi, id, 3, parse_diag(d.str(), diag) ? diag.message : d.str(), title.str());
        }
      }
    }
  }
}

u32 write_search_index(const Site& s, String& out) {
  out.append("self.IW_SEARCH = {\"v\": 1, \"pages\": [\n");
  for (u32 i = 0; i < s.pages.len; i++) {
    const Page& p = s.pages[i];
    String section;
    if (p.section != kNone) section.append(s.sections[p.section].title.str());
    if (p.group != kNone) {
      section.append(" \xE2\x80\xBA ");
      section.append(s.groups[p.group].title.str());
    }
    out.append('[');
    json::write_string(out, p.url.str(), true);
    out.append(", ");
    json::write_string(out, p.title.len() ? p.title.str() : p.label.str(), true);
    out.append(", ");
    json::write_string(out, section.str(), true);
    out.append(i + 1 < s.pages.len ? Str("],\n") : Str("]\n"));
  }
  out.append("], \"entries\": [\n");
  IndexEntries e{out};
  for (u32 i = 0; i < s.pages.len; i++) {
    const Page& p = s.pages[i];
    e.add(i, Str(), 0, p.title.len() ? p.title.str() : p.label.str(), p.lead.str());
    if (p.kind == PageKind::Markdown && p.doc) markdown_entries(p, i, e);
    if (p.kind == PageKind::Api)
      for (const ApiSymbol& sym : s.api[p.header].symbols) e.add(i, sym.id.str(), 2, sym.name.str(), sym.decl);
  }
  out.append(e.count ? Str("\n]};\n") : Str("]};\n"));
  return e.count;
}

}  // namespace iw::docsite
