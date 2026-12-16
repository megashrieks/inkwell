// The page tree: docs/nav.md, read into Site::pages, sections, files and the excluded paths.
#include "docsite.h"

#include "format/markdown_punct.h"

#include <stdarg.h>

namespace iw::docsite {

void report(Log& log, Str file, u32 line, const char* fmt, ...) {
  log.text.append(file);
  if (line) log.text.appendf("(%u)", line);
  log.text.append(": ");
  va_list args;
  va_start(args, fmt);
  log.text.vappendf(fmt, args);
  va_end(args);
  log.text.append('\n');
  log.errors++;
}

u32 line_of(Str text, usize offset) {
  u32 line = 1;
  for (usize i = 0; i < offset && i < text.len(); i++) line += text[i] == '\n';
  return line;
}

static bool ascii_alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
static char ascii_lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

bool ascii_ieq(Str a, Str b) {
  if (a.len() != b.len()) return false;
  for (usize i = 0; i < a.len(); i++)
    if (ascii_lower(a[i]) != ascii_lower(b[i])) return false;
  return true;
}

void url_slug(String& out, Str label) {
  bool dash = false;
  usize start = out.len();
  for (char c : label) {
    if (ascii_alnum(c) || (u8)c >= 0x80) {
      if (dash && out.len() > start) out.append('-');
      dash = false;
      out.append(ascii_lower(c));
    } else {
      dash = true;
    }
  }
}

// Unicode code points a GitHub heading id drops besides punctuation and symbols: spaces other than
// U+0020, controls and format characters.
static bool slug_drops(u32 cp) {
  if (cp < 0x80) return false;
  if (cp <= 0x9F || cp == 0xA0 || cp == 0xAD || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200F) ||
      (cp >= 0x2028 && cp <= 0x202F) || (cp >= 0x205F && cp <= 0x206F) || cp == 0x3000 || cp == 0xFEFF ||
      (cp >= 0x0600 && cp <= 0x0605) || cp == 0x061C || cp == 0x06DD || cp == 0x070F || cp == 0x180E ||
      (cp >= 0xFFF9 && cp <= 0xFFFB))
    return true;
  usize lo = 0, hi = IW_COUNT(md::kMarkdownPunct);
  while (lo < hi) {
    usize m = (lo + hi) / 2;
    if (md::kMarkdownPunct[m].last < cp) lo = m + 1;
    else hi = m;
  }
  return lo < IW_COUNT(md::kMarkdownPunct) && md::kMarkdownPunct[lo].first <= cp;
}

void heading_slug(String& out, Str text) {
  for (usize i = 0; i < text.len();) {
    char c = text[i];
    if ((u8)c < 0x80) {
      if (ascii_alnum(c) || c == '_' || c == '-') out.append(ascii_lower(c));
      else if (c == ' ') out.append('-');
      i++;
      continue;
    }
    u32 cp = 0;
    u32 n = utf8_decode(text.ptr + i, text.len() - i, &cp);
    if (!slug_drops(cp)) out.append(sub(text, i, n));
    i += n;
  }
}

bool has_id(const Array<String>& ids, Str id) {
  for (const String& s : ids)
    if (s.str() == id) return true;
  return false;
}

void unique_id(const Array<String>& used, String& id) {
  if (!has_id(used, id.str())) return;
  usize base = id.len();
  for (u32 n = 1;; n++) {
    truncate(id, base);
    id.appendf("-%u", n);
    if (!has_id(used, id.str())) return;
  }
}

static int hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

void percent_decode(String& out, Str in) {
  for (usize i = 0; i < in.len(); i++) {
    int hi = -1, lo = -1;
    if (in[i] == '%' && i + 2 < in.len() && (hi = hex_digit(in[i + 1])) >= 0 && (lo = hex_digit(in[i + 2])) >= 0) {
      out.append((char)(hi * 16 + lo));
      i += 2;
    } else {
      out.append(in[i]);
    }
  }
}

u32 find_page_by_src(const Site& s, Str src) {
  for (u32 i = 0; i < s.pages.len; i++)
    if (s.pages[i].src.str() == src) return i;
  return kNone;
}

u32 find_page_by_url(const Site& s, Str url) {
  for (u32 i = 0; i < s.pages.len; i++)
    if (s.pages[i].url.str() == url) return i;
  return kNone;
}

// ---------------------------------------------------------------------------------------------
// Reading docs/nav.md

static constexpr Str kNav = "docs/nav.md";

struct SectionIcon {
  Str folder;
  Icon icon;
};
static constexpr SectionIcon kSectionIcons[] = {
  {"start", Icon::Play}, {"tutorials", Icon::BookOpen}, {"concepts", Icon::Layers},
  {"api", Icon::Braces}, {"recipes", Icon::LifeBuoy}, {"contributing", Icon::GitBranch},
};

// Joins rel to dir ("docs/guide" + "../theme.md" = "docs/theme.md"); a rel starting with '/' starts at
// the repository root. False when it leaves the repository.
bool resolve_path(Str dir, Str rel, String& out) {
  out.clear();
  Array<Str> parts;
  auto add = [&](Str path) {
    usize i = 0;
    while (i <= path.len()) {
      isize slash = find(path, '/', i);
      usize end = slash < 0 ? path.len() : (usize)slash;
      Str part = sub(path, i, end - i);
      if (part == "..") {
        if (!parts.len) return false;
        parts.pop();
      } else if (part.len() && part != ".") {
        parts.push(part);
      }
      i = end + 1;
    }
    return true;
  };
  if (!(rel.len() && rel[0] == '/') && !add(dir)) return false;
  if (!add(rel)) return false;
  for (u32 i = 0; i < parts.len; i++) {
    if (i) out.append('/');
    out.append(parts[i]);
  }
  return true;
}

Str dir_of(Str path) {
  isize i = path.len() ? (isize)path.len() - 1 : -1;
  while (i >= 0 && path[(usize)i] != '/') i--;
  return i < 0 ? Str() : sub(path, 0, (usize)i);
}

Str trim(Str s) {
  while (s.len() && space_char(s[0])) s = sub(s, 1);
  while (s.len() && space_char(s[s.len() - 1])) s = sub(s, 0, s.len() - 1);
  return s;
}

md::Doc* parse_md(Site& s, Str text) {
  md::Options options;
  options.mentions = false;
  options.ticket_refs = false;
  return md::parse(text, s.arena, options);
}

// The source with line feeds only and no byte order mark. A lone CR becomes LF, as the markdown ends a line there too:
// "Intro.\r## Seed" is two lines.
void normalize_text(String& out, Str in) {
  if (starts_with(in, "\xEF\xBB\xBF")) in = sub(in, 3);
  for (usize i = 0; i < in.len(); i++) {
    if (in[i] != '\r') out.append(in[i]);
    else if (i + 1 == in.len() || in[i + 1] != '\n') out.append('\n');
  }
}

void plain_text(const md::Node* n, String& out) {
  for (const md::Node* c = n->first_child; c; c = c->next) {
    switch (c->kind) {
      case md::Kind::Text:
      case md::Kind::Code:
        out.append(c->text);
        break;
      case md::Kind::SoftBreak:
      case md::Kind::HardBreak:
        out.append(' ');
        break;
      case md::Kind::HtmlInline:
        break;
      default:
        plain_text(c, out);
    }
  }
}

// The list item's link: its text, destination and the text after it (": description").
struct NavItem {
  String label, dest, after;
  u32 line = 0;
};

static bool read_item(Site& s, Str text, const md::Node* item, NavItem& out) {
  out.line = line_of(text, item->start);
  const md::Node* para = item->first_child;
  const md::Node* link = para && para->kind == md::Kind::Paragraph ? para->first_child : nullptr;
  if (!link || link->kind != md::Kind::Link || para->next) {
    report(s.log, kNav, out.line, "a list item must be one paragraph that starts with a link");
    return false;
  }
  plain_text(link, out.label);
  out.dest.append(link->text);
  for (const md::Node* n = link->next; n; n = n->next) {
    if (n->kind == md::Kind::Text || n->kind == md::Kind::Code) out.after.append(n->text);
    else if (n->kind == md::Kind::SoftBreak) out.after.append(' ');
    else plain_text(n, out.after);
  }
  Str after = out.after.str();
  if (starts_with(after, ":")) after = sub(after, 1);
  while (after.len() && after[0] == ' ') after = sub(after, 1);
  String trimmed(after);
  out.after = move(trimmed);
  return true;
}

static bool load_page_text(Site& s, Page& p) {
  String raw;
  if (!fs_read(p.src.str(), &raw)) {
    report(s.log, kNav, p.line, "cannot read %s", p.src.c_str());
    return false;
  }
  normalize_text(p.text, raw.str());
  return true;
}

static void add_page(Site& s, NavItem& item, String src, u32 section) {
  Page& p = s.pages.push({});
  p.src = move(src);
  p.label = move(item.label);
  p.line = item.line;
  p.section = section;
  if (section == kNone) {
    p.url.append("index.html");
  } else {
    p.url.append(s.sections[section].folder.str());
    p.url.append('/');
    url_slug(p.url, p.label.str());
    p.url.append(".html");
  }
}

// Every markdown file below docs/ is a page, a copied file or under "Not on the site", so a new page
// cannot drop out of the tree unnoticed.
static void check_tree(Site& s) {
  Array<String> files;
  if (!fs_list("docs", &files)) {
    report(s.log, "docs", 0, "cannot list the folder");
    return;
  }
  for (const String& f : files) {
    if (!ends_with(f.str(), ".md")) continue;
    String path("docs/");
    path.append(f.str());
    Str p = path.str();
    bool listed = find_page_by_src(s, p) != kNone;
    for (const FileItem& item : s.files) listed = listed || item.src.str() == p;
    for (const String& e : s.excluded) {
      Str x = e.str();
      listed = listed || p == x || (p.len() > x.len() && starts_with(p, x) && p[x.len()] == '/');
    }
    if (!listed) report(s.log, p, 0, "not in docs/nav.md: list it in a section, or under Not on the site");
  }
}

// A path docsite writes into the site's folder from docs/nav.md, a section folder or a Files label: parts of letters,
// digits, '-', '_' and '.' between single slashes, none of them '.' or '..' or ending in a dot. So it neither leaves
// the folder (../victim.txt) nor splits a job line (my probe), and Windows reads it as no other file of the site: it
// drops a last dot (site.js. is site.js) and may know search-index.js as SEARCH~1.JS. A part named after a device,
// alone or before a dot, is refused too: Windows writes nul and NUL.txt to the null device, so the site gets no file
// (#392 review 2, L1).
static constexpr char kPlainPath[] =
    "use letters, digits, '-', '_' and '.' between single slashes, with no part '.', '..' or ending in '.', and no "
    "part named con, prn, aux, nul, com0 to com9 or lpt0 to lpt9, alone or before a dot";

static bool device_name(Str part) {
  static constexpr Str kDevices[] = {"con", "prn", "aux", "nul"};
  isize dot = find(part, '.');
  Str name = sub(part, 0, dot < 0 ? part.len() : (usize)dot);
  for (Str d : kDevices)
    if (ascii_ieq(name, d)) return true;
  return name.len() == 4 && (ascii_ieq(sub(name, 0, 3), "com") || ascii_ieq(sub(name, 0, 3), "lpt")) && name[3] >= '0' &&
         name[3] <= '9';
}

static bool plain_path(Str path) {
  for (usize at = 0;;) {
    isize slash = find(path, '/', at);
    usize end = slash < 0 ? path.len() : (usize)slash;
    Str part = sub(path, at, end - at);
    if (!part.len() || part[part.len() - 1] == '.' || device_name(part)) return false;
    for (char c : part)
      if (!ascii_alnum(c) && c != '-' && c != '_' && c != '.') return false;
    if (slash < 0) return true;
    at = end + 1;
  }
}

// The files build_site writes besides the pages and the copied ones.
static constexpr Str kOwnFiles[] = {
    "site.css",
    "site.js",
    "FONTS-LICENSE.txt",
    "search-index.js",
    "inter-latin-wght-normal.woff2",
    "jetbrains-mono-latin-wght-normal.woff2",
    kStamp,
};

// Each Files label is a plain path that no other file of the site has, in any case: Windows takes Site.CSS for
// site.css. build_site's write_output is the backstop. The site's own files are at its top, so a label's first folder
// cannot have one's path either (Site.CSS/x.txt). Nor can a label and a page or an earlier label be a file and a
// folder of one name: the labels a and a/b.txt passed, and the run stopped at the write of a/b.txt with a message that
// named the site's folder and not docs/nav.md (#392 review 2). A label at a section folder or a folder above it has
// check_section_folders' report at the heading, so a page's folders count here below its section only: api/base for
// the API page api/base/a.html.
static void check_files(Site& s) {
  // Whether folder is a folder of path, in any case: a and a/b are folders of a/b/c.txt.
  auto in_folder = [](Str path, Str folder) {
    return path.len() > folder.len() && path[folder.len()] == '/' && ascii_ieq(sub(path, 0, folder.len()), folder);
  };
  for (u32 i = 0; i < s.files.len; i++) {
    const FileItem& f = s.files[i];
    Str path = f.path.str();
    if (!plain_path(path)) {
      report(s.log, kNav, f.line, "'%s' is not a plain path in the site: %s", f.path.c_str(), kPlainPath);
      continue;
    }
    isize slash = find(path, '/');
    Str top = sub(path, 0, slash < 0 ? path.len() : (usize)slash);
    Str own;
    for (Str o : kOwnFiles)
      if (ascii_ieq(top, o)) own = o;
    u32 page = kNone, file = kNone;
    for (u32 j = 0; j < s.pages.len && page == kNone; j++)
      if (ascii_ieq(path, s.pages[j].url.str())) page = j;
    for (u32 j = 0; j < i && file == kNone; j++)
      if (ascii_ieq(path, s.files[j].path.str())) file = j;
    // How the label and another path are a file and a folder of one name, or nullptr: the label a/b.txt with a, or a
    // with a/b.txt. A folder in the other path's first skip bytes does not count.
    auto nested = [&](Str other, usize skip) -> const char* {
      if (in_folder(path, other)) return "has the path of its folder";
      if (path.len() > skip && in_folder(other, path)) return "needs a folder with that path";
      return nullptr;
    };
    const char* page_nest = nullptr;
    const char* file_nest = nullptr;
    u32 page_at = kNone, file_at = kNone;
    for (u32 j = 0; j < s.pages.len && !page_nest; j++) {
      const Page& p = s.pages[j];
      page_nest = nested(p.url.str(), p.section == kNone ? 0 : s.sections[p.section].folder.len());
      page_at = j;
    }
    for (u32 j = 0; j < i && !file_nest; j++) {
      if (!plain_path(s.files[j].path.str())) continue;
      file_nest = nested(s.files[j].path.str(), 0);
      file_at = j;
    }
    if (own.len())
      report(s.log, kNav, f.line, "'%s': the site's own %.*s has %s", f.path.c_str(), (int)own.len(), own.ptr,
             slash < 0 ? "that path" : "the path of its folder");
    else if (ascii_ieq(top, "img")) report(s.log, kNav, f.line, "'%s': img/ is the folder of the pages' images", f.path.c_str());
    else if (page != kNone)
      report(s.log, kNav, f.line, "'%s': the page %s has that path", f.path.c_str(), s.pages[page].src.c_str());
    else if (file != kNone)
      report(s.log, kNav, f.line, "'%s': %s has that path already", f.path.c_str(), s.files[file].src.c_str());
    else if (page_nest)
      report(s.log, kNav, f.line, "'%s': the page %s %s", f.path.c_str(), s.pages[page_at].src.c_str(), page_nest);
    else if (file_nest)
      report(s.log, kNav, f.line, "'%s': the Files label '%s' %s", f.path.c_str(), s.files[file_at].path.c_str(), file_nest);
  }
}

// A section folder is a folder of the site, so neither it nor a folder above it can have the path of a file there, in
// any case: the section `site.css` put its pages where the site writes its own site.css, and the run stopped at the
// write, naming the site's folder and not docs/nav.md (#392 review 2, L2). A Files label inside it, guide/data.txt in
// guide, is fine. A second section with the folder is "used twice" at its heading, and one spelled in another case gets
// check_folder_case's report.
static void check_section_folders(Site& s) {
  for (const Section& sec : s.sections) {
    Str folder = sec.folder.str();
    if (!plain_path(folder)) continue;
    // Whether path is the folder or a folder above it.
    auto takes = [&](Str path) {
      return path.len() <= folder.len() && ascii_ieq(path, sub(folder, 0, path.len())) &&
             (path.len() == folder.len() || folder[path.len()] == '/');
    };
    Str own;
    for (Str o : kOwnFiles)
      if (takes(o)) own = o;
    u32 page = kNone, file = kNone;
    for (u32 j = 0; j < s.pages.len && page == kNone; j++)
      if (takes(s.pages[j].url.str())) page = j;
    for (u32 j = 0; j < s.files.len && file == kNone; j++)
      if (plain_path(s.files[j].path.str()) && takes(s.files[j].path.str())) file = j;
    auto has = [&](Str path) { return path.len() == folder.len() ? "that path" : "the path of its folder"; };
    if (own.len())
      report(s.log, kNav, sec.line, "section folder '%s': the site's own %.*s has %s", sec.folder.c_str(), (int)own.len(),
             own.ptr, has(own));
    else if (page != kNone)
      report(s.log, kNav, sec.line, "section folder '%s': the page %s has %s", sec.folder.c_str(), s.pages[page].src.c_str(),
             has(s.pages[page].url.str()));
    else if (file != kNone)
      report(s.log, kNav, sec.line, "section folder '%s': the Files label '%s' has %s", sec.folder.c_str(),
             s.files[file].path.c_str(), has(s.files[file].path.str()));
  }
}

// A folder has one spelling on the disk: a write to notes/b.txt goes into an existing Notes, and the cleanup gives a
// file the site's case. So with the Files labels Notes/a.txt and notes/b.txt, one of the two would always be in the
// other case (#392 review 2, HIGH-2). Each folder of the section folders, the Files labels and the API pages' addresses
// is spelled as where docs/nav.md has it first.
static void check_folder_case(Site& s) {
  struct Folder {
    Str path;
    u32 line;
  };
  Array<Folder> folders;
  // The folders of path deeper than its first skip bytes: the whole path when whole, else those above its last part. A
  // path that is not plain has its report already.
  auto add = [&](Str path, usize skip, u32 line, bool whole) {
    if (!plain_path(path)) return;
    for (usize i = skip + 1; i <= path.len(); i++)
      if (i == path.len() ? whole : path[i] == '/') folders.push({sub(path, 0, i), line});
  };
  for (const Section& sec : s.sections) add(sec.folder.str(), 0, sec.line, true);
  for (const FileItem& f : s.files) add(f.path.str(), 0, f.line, false);
  for (const Page& p : s.pages)
    if (p.kind == PageKind::Api) add(p.url.str(), s.sections[p.section].folder.len(), p.line, false);
  for (u32 i = 1; i < folders.len; i++)
    for (u32 j = i; j > 0 && folders[j - 1].line > folders[j].line; j--) swap(folders[j - 1], folders[j]);
  u32 reported = 0;
  for (u32 i = 0; i < folders.len; i++) {
    const Folder& f = folders[i];
    for (u32 j = 0; j < i; j++) {
      const Folder& first = folders[j];
      if (!ascii_ieq(f.path, first.path)) continue;
      if (f.path != first.path && f.line != reported) {
        report(s.log, kNav, f.line,
               "the folder '%.*s' is spelled '%.*s' on line %u, and the disk keeps one spelling of a folder: spell it the "
               "same",
               (int)f.path.len(), f.path.ptr, (int)first.path.len(), first.path.ptr, first.line);
        reported = f.line;
      }
      break;
    }
  }
}

bool load_site(Site& s) {
  String raw;
  if (!fs_read(kNav, &raw)) {
    report(s.log, kNav, 0, "cannot read the file");
    return false;
  }
  String nav;
  normalize_text(nav, raw.str());
  // The nav text outlives the parse: the tree points into it.
  Str text;
  {
    char* copy = arena_array<char>(s.arena, nav.len() + 1);
    memcpy(copy, nav.c_str(), nav.len() + 1);
    text = Str(copy, nav.len());
  }
  md::Doc* doc = parse_md(s, text);

  enum class Mode : u8 { Start, Section, Files, Excluded };
  Mode mode = Mode::Start;
  u32 section = kNone;
  u32 api_line = 0;
  bool desc = false;
  for (const md::Node* b = doc->root->first_child; b; b = b->next) {
    u32 line = line_of(text, b->start);
    if (b->kind == md::Kind::Heading && b->level == 1) continue;
    if (b->kind == md::Kind::Heading && b->level == 2) {
      String title;
      Str folder;
      for (const md::Node* n = b->first_child; n; n = n->next) {
        if (n->kind == md::Kind::Code) folder = n->text;
        else if (n->kind == md::Kind::Text) title.append(n->text);
      }
      Str t = title.str();
      while (t.len() && t[t.len() - 1] == ' ') t = sub(t, 0, t.len() - 1);
      desc = false;
      if (folder.len()) {
        if (!plain_path(folder))
          report(s.log, kNav, line, "section folder '%.*s' is not a plain path: %s", (int)folder.len(), folder.ptr, kPlainPath);
        mode = Mode::Section;
        section = s.sections.len;
        Section& sec = s.sections.push({});
        sec.title.append(t);
        sec.folder.append(folder);
        sec.first = s.pages.len;
        sec.line = line;
        for (const SectionIcon& si : kSectionIcons)
          if (si.folder == folder) sec.icon = si.icon;
        for (u32 i = 0; i + 1 < s.sections.len; i++)
          if (s.sections[i].folder.str() == folder)
            report(s.log, kNav, line, "section folder '%.*s' is used twice", (int)folder.len(), folder.ptr);
      } else if (t == "Files") {
        mode = Mode::Files;
      } else if (t == "Not on the site") {
        mode = Mode::Excluded;
      } else {
        report(s.log, kNav, line, "a section heading needs its folder in backticks: ## Title `folder`");
        mode = Mode::Excluded;
      }
      continue;
    }
    if (b->kind == md::Kind::Paragraph) {
      if (mode == Mode::Section && !desc) {
        plain_text(b, s.sections[section].desc);
        desc = true;
      }
      continue;
    }
    if (b->kind == md::Kind::HtmlBlock) continue;
    if (b->kind != md::Kind::List) {
      report(s.log, kNav, line, "unexpected %s: the site map holds headings, paragraphs and link lists", md::kind_name(b->kind));
      continue;
    }
    for (const md::Node* item = b->first_child; item; item = item->next) {
      NavItem it;
      if (!read_item(s, text, item, it)) continue;
      String src;
      if (!resolve_path("docs", it.dest.str(), src)) {
        report(s.log, kNav, it.line, "%s leaves the repository", it.dest.c_str());
        continue;
      }
      PathKind kind = fs_kind(src.str());
      if (mode == Mode::Excluded) {
        if (kind == PathKind::None) report(s.log, kNav, it.line, "no such file or folder: %s", src.c_str());
        s.excluded.push(move(src));
        continue;
      }
      if (kind != PathKind::File) {
        report(s.log, kNav, it.line, "no such file: %s", src.c_str());
        continue;
      }
      if (mode == Mode::Files) {
        FileItem& f = s.files.push({});
        f.src = move(src);
        f.path = move(it.label);
        f.line = it.line;
        continue;
      }
      if (mode == Mode::Start) {
        if (s.pages.len) report(s.log, kNav, it.line, "only Home comes before the first section");
        add_page(s, it, move(src), kNone);
        continue;
      }
      if (src.str() == "consumer-api.json") {
        if (s.api_section != kNone) {
          report(s.log, kNav, it.line, "the API pages are listed twice");
          continue;
        }
        s.api_section = section;
        api_line = it.line;
        if (!load_api(s, section, api_line)) return false;
        continue;
      }
      if (!ends_with(src.str(), ".md")) {
        report(s.log, kNav, it.line, "a page must be a markdown file: %s", src.c_str());
        continue;
      }
      if (find_page_by_src(s, src.str()) != kNone) {
        report(s.log, kNav, it.line, "%s is listed twice", src.c_str());
        continue;
      }
      add_page(s, it, move(src), section);
      if (!load_page_text(s, s.pages.last())) s.pages.pop();
    }
    if (mode == Mode::Section) s.sections[section].count = s.pages.len - s.sections[section].first;
  }
  if (!s.pages.len || s.pages[0].section != kNone) {
    report(s.log, kNav, 0, "the first item must be Home: - [Home](README.md)");
    return false;
  }
  if (!load_page_text(s, s.pages[0])) return false;
  for (u32 i = 0; i < s.pages.len; i++)
    for (u32 j = 0; j < i; j++)
      if (s.pages[i].url.str() == s.pages[j].url.str())
        report(s.log, kNav, s.pages[i].line, "%s: the same address as %s", s.pages[i].url.c_str(), s.pages[j].src.c_str());
  check_files(s);
  check_section_folders(s);
  check_folder_case(s);
  check_tree(s);
  return s.log.errors == 0;
}

}  // namespace iw::docsite
