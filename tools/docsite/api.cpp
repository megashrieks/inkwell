// API pages: one per consumer header in consumer-api.json, grouped and ordered by the "##"
// sections of the catalog page (docs/guide/reference.md). Each symbol gets a heading named after
// its declaration, then the declaration and its compiled example (docs/examples/reference/).
#include "docsite.h"

namespace iw::docsite {

// ---------------------------------------------------------------------------------------------
// Symbol names, read from the declarations as consumer-api.json prints them

static bool has_word(Str s, Str w) {
  for (usize i = 0; i < s.len(); i++)
    if ((i == 0 || !word_char(s[i - 1])) && keyword(sub(s, i), w)) return true;
  return false;
}

// The identifier that ends s (with its '~' when tilde is set: a destructor).
static Str last_word(Str s, bool tilde) {
  usize end = s.len();
  while (end && space_char(s[end - 1])) end--;
  usize start = end;
  while (start && word_char(s[start - 1])) start--;
  if (tilde && start && start < end && s[start - 1] == '~') start--;
  return sub(s, start, end - start);
}

// The index after the bracket that closes the one at i.
static usize skip_balanced(Str s, usize i, char open, char close) {
  i32 depth = 0;
  for (; i < s.len(); i++) {
    if (s[i] == open) {
      depth++;
    } else if (s[i] == close && --depth == 0) {
      return i + 1;
    }
  }
  return s.len();
}

// Without the template header, requires clauses and attributes in front.
static Str strip_prefix(Str s) {
  for (;;) {
    s = skip_spaces(s);
    if (keyword(s, "template")) {
      isize lt = find(s, '<');
      if (lt < 0) return s;
      s = sub(s, skip_balanced(s, (usize)lt, '<', '>'));
    } else if (keyword(s, "requires")) {
      Str t = skip_spaces(sub(s, 8));
      if (starts_with(t, "(")) {
        t = sub(t, skip_balanced(t, 0, '(', ')'));
      } else {
        usize n = 0;
        while (n < t.len() && (word_char(t[n]) || t[n] == ':')) n++;
        t = sub(t, n);
        if (starts_with(t, "<")) t = sub(t, skip_balanced(t, 0, '<', '>'));
      }
      s = t;
    } else if (starts_with(s, "[[")) {
      isize end = find(s, "]]");
      if (end < 0) return s;
      s = sub(s, (usize)end + 2);
    } else {
      return s;
    }
  }
}

// "// Array member" (or "// Screen member (IW_DEBUG builds)"): the owner's name.
static Str owner_of(Str line) {
  if (!starts_with(line, "//")) return Str();
  Str t = skip_spaces(sub(line, 2));
  Str owner = word_at(t);
  Str rest = sub(t, owner.len());
  return owner.len() && keyword(rest, " member") ? owner : Str();
}

static void set_name(ApiSymbol& out, Str owner, Str name, SymbolKind kind) {
  out.kind = kind;
  if (!name.len()) return;
  if (owner.len()) {
    out.name.append(owner);
    out.name.append("::");
  }
  out.name.append(name);
}

void name_symbol(Str decl, ApiSymbol& out) {
  out.name.clear();
  Str s = trim(decl);
  isize nl = find(s, '\n');
  Str owner = owner_of(nl < 0 ? s : sub(s, 0, (usize)nl));
  out.member = owner.len() > 0;
  // The owner line and notes ("// IW_DEBUG builds") come before the declaration.
  while (starts_with(s, "//")) {
    nl = find(s, '\n');
    s = nl < 0 ? Str() : trim(sub(s, (usize)nl + 1));
  }
  if (starts_with(s, "#define")) {
    set_name(out, Str(), word_at(skip_spaces(sub(s, 7))), SymbolKind::Macro);
    return;
  }
  if (starts_with(s, "#include")) {
    nl = find(s, '\n');
    set_name(out, Str(), trim(nl < 0 ? s : sub(s, 0, (usize)nl)), SymbolKind::Include);
    return;
  }
  s = strip_prefix(s);

  Str t;
  bool type = true;
  if (keyword(s, "enum")) {
    t = skip_spaces(sub(s, 4));
    if (keyword(t, "class")) t = skip_spaces(sub(t, 5));
    else if (keyword(t, "struct")) t = skip_spaces(sub(t, 6));
  } else if (keyword(s, "struct") || keyword(s, "class") || keyword(s, "union")) {
    t = skip_spaces(sub(s, word_at(s).len()));
  } else {
    type = false;
  }
  if (type) {
    if (keyword(t, "alignas")) {
      isize open = find(t, '(');
      if (open >= 0) t = skip_spaces(sub(t, skip_balanced(t, (usize)open, '(', ')')));
    }
    if (starts_with(t, "[[")) {
      isize end = find(t, "]]");
      if (end >= 0) t = skip_spaces(sub(t, (usize)end + 2));
    }
    Str name = word_at(t);
    if (!name.len()) {
      // An unnamed enum ("enum : u16 { kTight = 1 << 0, ...") is named after its first constant.
      isize brace = find(t, '{');
      if (brace >= 0) name = word_at(skip_spaces(sub(t, (usize)brace + 1)));
    }
    set_name(out, owner, name, SymbolKind::Type);
    return;
  }
  if (keyword(s, "using")) {
    Str u = skip_spaces(sub(s, 5));
    Str name = word_at(u);
    if (name.len() && starts_with(skip_spaces(sub(u, name.len())), "=")) {
      set_name(out, owner, name, SymbolKind::Type);
      return;
    }
  }

  // The name before the first '(' (a function) or before the end of the declarator (a variable),
  // outside template arguments. An operator is named by its symbol: "operator==", "operator bool".
  i32 depth = 0;
  usize i = 0;
  for (; i < s.len(); i++) {
    if ((i == 0 || !word_char(s[i - 1])) && keyword(sub(s, i), "operator")) {
      usize j = i + 8;
      if (starts_with(sub(s, j), "()")) j += 2;
      else
        while (j < s.len() && s[j] != '(') j++;
      Str op = trim(sub(s, i + 8, j - i - 8));
      String name("operator");
      if (op.len() && word_char(op[0])) name.append(' ');
      bool gap = false;
      for (char ch : op) {
        if (space_char(ch)) {
          gap = true;
          continue;
        }
        if (gap) name.append(' ');
        gap = false;
        name.append(ch);
      }
      set_name(out, owner, name.str(), SymbolKind::Function);
      return;
    }
    char ch = s[i];
    if (ch == '<') {
      depth++;
    } else if (ch == '>' && depth > 0) {
      depth--;
    } else if (depth == 0 && ch == '(') {
      set_name(out, owner, last_word(sub(s, 0, i), true), SymbolKind::Function);
      return;
    } else if (depth == 0 && (ch == ';' || ch == '=' || ch == '{' || ch == '[' || ch == ',')) {
      // A comma ends the first name of a list ("None, Activity, AlarmClock, ...").
      break;
    }
  }
  Str head = sub(s, 0, i);
  if (i < s.len() && s[i] == '{' && (has_word(head, "struct") || has_word(head, "class"))) {
    // "inline constexpr struct CommandBuilder { ... } Command{};" declares Command.
    Str name = word_at(skip_spaces(sub(s, skip_balanced(s, i, '{', '}'))));
    if (name.len()) {
      set_name(out, owner, name, SymbolKind::Variable);
      return;
    }
  }
  set_name(out, owner, last_word(head, false), SymbolKind::Variable);
}

// ---------------------------------------------------------------------------------------------
// Loading

static Str strip_h(Str path) { return ends_with(path, ".h") ? sub(path, 0, path.len() - 2) : path; }

// The text between a catalog entry's link and its "[Header]" link: ": Borrowed slices." gives
// "Borrowed slices.".
static void entry_desc(const md::Node* link, String& out) {
  for (const md::Node* n = link->next; n && n->kind != md::Kind::Link; n = n->next) {
    if (n->kind == md::Kind::Text || n->kind == md::Kind::Code) out.append(n->text);
    else if (n->kind == md::Kind::SoftBreak) out.append(' ');
    else plain_text(n, out);
  }
  Str d = trim(out.str());
  if (starts_with(d, ":")) d = trim(sub(d, 1));
  String desc(d);
  out = move(desc);
}

// The part of a path after its last '/'.
static Str file_name(Str path) {
  usize i = path.len();
  while (i && path[i - 1] != '/') i--;
  return sub(path, i);
}

static void add_symbols(Site& s, ApiHeader& h, const json::Value& symbols) {
  for (const json::Value& v : symbols.array()) {
    ApiSymbol& sym = h.symbols.push({});
    sym.decl = trim(v.find("declaration").string());
    Str path = v.find("example").string();
    name_symbol(sym.decl, sym);
    if (!sym.name.len())
      report(s.log, kApiJson, 0, "%.*s: cannot name the symbol declared as: %.*s", (int)h.path.len(), h.path.ptr,
             (int)min<usize>(sym.decl.len(), 60), sym.decl.ptr);
    if (!path.len()) {
      report(s.log, kApiJson, 0, "%s: no example", sym.name.c_str());
      continue;
    }
    for (u32 i = 0; i < h.examples.len && sym.example == kNone; i++)
      if (h.examples[i].path == path) sym.example = i;
    if (sym.example != kNone) continue;
    // The markdown page names an example by its file name: two examples of a page cannot share one.
    for (const ApiExample& other : h.examples)
      if (other.name == file_name(path))
        report(s.log, kApiJson, 0, "%.*s: two examples are named %.*s: %.*s and %.*s", (int)h.path.len(), h.path.ptr,
               (int)other.name.len(), other.name.ptr, (int)other.path.len(), other.path.ptr, (int)path.len(), path.ptr);
    sym.example = h.examples.len;
    ApiExample& ex = h.examples.push({});
    ex.path = path;
    ex.name = file_name(path);
  }
  // An example follows the last symbol of the first run that shares it.
  for (u32 i = 0; i < h.symbols.len; i++) {
    u32 e = h.symbols[i].example;
    bool last = i + 1 == h.symbols.len || h.symbols[i + 1].example != e;
    if (e != kNone && last && h.examples[e].after == kNone) h.examples[e].after = i;
  }
}

bool load_api(Site& s, u32 section, u32 nav_line) {
  String raw;
  if (!fs_read(kApiJson, &raw)) {
    report(s.log, kApiJson, 0, "cannot read the file");
    return false;
  }
  normalize_text(s.api_json, raw.str());
  json::Value root;
  json::Error err;
  if (!json::parse(s.api_json.str(), s.arena, &root, &err)) {
    report(s.log, kApiJson, err.line, "%s", err.message);
    return false;
  }
  Slice<const json::Value> headers = root.find("headers").array();
  if (!headers.len) {
    report(s.log, kApiJson, 0, "no headers");
    return false;
  }
  Array<u8> listed;
  for (usize i = 0; i < headers.len; i++) listed.push(0);

  String cat_raw, cat;
  if (!fs_read(kCatalog, &cat_raw)) {
    report(s.log, kCatalog, 0, "cannot read the catalog the API pages are grouped by");
    return false;
  }
  normalize_text(cat, cat_raw.str());
  md::Doc* doc = parse_md(s, cat.str());
  String title;
  u32 group = kNone;
  for (const md::Node* b = doc->root->first_child; b; b = b->next) {
    if (b->kind == md::Kind::Heading && b->level == 2) {
      title.clear();
      plain_text(b, title);
      group = kNone;
      continue;
    }
    if (b->kind != md::Kind::List) continue;
    for (const md::Node* item = b->first_child; item; item = item->next) {
      // An entry: - [`base/array.h`](../api/base/array.md): Borrowed slices. [Header](../../src/base/array.h)
      const md::Node* para = item->first_child;
      const md::Node* link = para && para->kind == md::Kind::Paragraph ? para->first_child : nullptr;
      if (!link || link->kind != md::Kind::Link || !link->first_child || link->first_child->kind != md::Kind::Code) continue;
      u32 line = line_of(cat.str(), item->start);
      Str path = link->first_child->text;
      u32 h = kNone;
      for (u32 i = 0; i < headers.len; i++)
        if (headers[i].find("header").string() == path) h = i;
      if (h == kNone) {
        report(s.log, kCatalog, line, "%.*s is not in consumer-api.json", (int)path.len(), path.ptr);
        continue;
      }
      if (listed[h]) {
        report(s.log, kCatalog, line, "%.*s is listed twice", (int)path.len(), path.ptr);
        continue;
      }
      listed[h] = 1;
      if (group == kNone) {
        group = s.groups.len;
        Group& g = s.groups.push({});
        g.title = title.clone();
        heading_slug(g.id, title.str());
        g.first = s.pages.len;
      }
      s.groups[group].count++;

      ApiHeader& ah = s.api.push({});
      ah.path = headers[h].find("header").string();
      entry_desc(link, ah.desc);
      add_symbols(s, ah, headers[h].find("symbols"));

      Page& p = s.pages.push({});
      p.kind = PageKind::Api;
      p.src.append("src/");
      p.src.append(ah.path);
      p.url.append(s.sections[section].folder.str());
      p.url.append('/');
      p.url.append(strip_h(ah.path));
      p.url.append(".html");
      p.label.append(ah.path);
      p.title.append(ah.path);
      p.lead = ah.desc.clone();
      p.section = section;
      p.group = group;
      p.header = s.api.len - 1;
      p.line = nav_line;
      if (fs_kind(p.src.str()) != PathKind::File) report(s.log, kApiJson, 0, "%s: no such header", p.src.c_str());
    }
  }
  for (u32 i = 0; i < headers.len; i++) {
    if (listed[i]) continue;
    Str path = headers[i].find("header").string();
    report(s.log, kCatalog, 0, "%.*s (consumer-api.json) needs an entry here", (int)path.len(), path.ptr);
  }
  // The notes, by their paths as the disk spells them: docs/api-notes/UI/button.md is not ui/button.h's. Each file there
  // is a header's, as tools/gen_api_reference.py requires. A junction or a symbolic link there is refused, by both: the
  // generator would read the notes past it, and the site would miss them. So is docs/api-notes itself when it is one:
  // both entered it, and with a junction to D:\notes, D:\notes\g\h.md became docs/api/g/h.md and site/api/g/h.html.
  if (fs_is_link(kApiNotes)) {
    report_link(s.log, kApiNotes);
  } else if (fs_kind(kApiNotes) == PathKind::Dir) {
    Array<String> files, links;
    if (!fs_list(kApiNotes, &files, &links)) report(s.log, kApiNotes, 0, "cannot list the folder");
    report_links(s.log, kApiNotes, links);
    Array<u32> orphans;
    for (u32 f = 0; f < files.len; f++) {
      Str file = files[f].str();
      Str header;
      for (usize i = 0; i < headers.len && !header.len(); i++) {
        Str path = headers[i].find("header").string();
        if (ends_with(file, ".md") && sub(file, 0, file.len() - 3) == strip_h(path)) header = path;
      }
      if (!header.len()) {
        orphans.push(f);
        continue;
      }
      for (ApiHeader& ah : s.api) {
        if (ah.path != header) continue;
        ah.notes.append(kApiNotes);
        ah.notes.append('/');
        ah.notes.append(file);
      }
    }
    sort_indices(orphans, [&](u32 a, u32 b) { return str_less(files[a].str(), files[b].str()); });
    for (u32 f : orphans) {
      String path(kApiNotes);
      path.append('/');
      path.append(files[f].str());
      report(s.log, path.str(), 0,
             "no header of consumer-api.json has these notes: a header's notes are docs/api-notes/<header without .h>.md");
    }
  }
  return s.log.errors == 0;
}

// ---------------------------------------------------------------------------------------------
// Pages

// id, or id with -1, -2... after it, whichever the page has not used yet nor its frame.
static void page_id(Page& p, String& id) {
  String base = id.clone();
  for (u32 n = 1; has_id(p.ids, id.str()) || is_frame_id(id.str()); n++) {
    id = base.clone();
    id.appendf("-%u", n);
  }
}

// ---------------------------------------------------------------------------------------------
// Notes (kApiNotes), read line by line as tools/gen_api_reference.py reads them (read_notes), with its messages: a
// notes file it refuses fails here first with its first message. The site also reads the notes as markdown, and
// refuses what that shows apart from the lines: an underlined heading, and a heading or a code block inside a list or
// a quote ("- ## Button").

static bool tab_or_space(char c) { return c == ' ' || c == '\t'; }

static Str strip_end(Str s) {
  usize n = s.len();
  while (n && tab_or_space(s[n - 1])) n--;
  return sub(s, 0, n);
}

// The rest of a line after an indent of up to 3 spaces; false when it is indented more, as no heading or fence is.
static bool unindent(Str line, Str& rest) {
  usize n = 0;
  while (n < line.len() && line[n] == ' ') n++;
  rest = sub(line, n);
  return n <= 3;
}

// The #s of a heading line ("### Seed" gives 3), as the markdown reads them; 0 when rest is no heading.
static u32 heading_hashes(Str rest) {
  usize n = 0;
  while (n < rest.len() && rest[n] == '#') n++;
  return n >= 1 && n <= 6 && (n == rest.len() || tab_or_space(rest[n])) ? (u32)n : 0;
}

// The run of ` or ~ that opens a code block at the start of rest, as the markdown reads it, or 0: 3 or more, and no
// other ` after a run of `. So "``` `foo` ``` in prose." is a paragraph that starts with inline code, and "```cpp"
// or "~~~" opens a block.
static usize fence_run(Str rest) {
  if (!rest.len() || (rest[0] != '`' && rest[0] != '~')) return 0;
  usize n = 0;
  while (n < rest.len() && rest[n] == rest[0]) n++;
  return n >= 3 && (rest[0] == '~' || find(sub(rest, n), '`') < 0) ? n : 0;
}

// Whether rest closes the code block that the run open opened, as the markdown reads it: a run of its mark as long or
// longer, then only spaces and tabs. "````" closes "```cpp", and "``` cpp" or a "```" under "````" does not.
static bool closes_fence(Str rest, Str open) {
  usize n = 0;
  while (n < rest.len() && rest[n] == open[0]) n++;
  if (n < open.len()) return false;
  for (char ch : sub(rest, n))
    if (!tab_or_space(ch)) return false;
  return true;
}

// A "##" line's text without its closing #s: "Seed.inc ##" gives "Seed.inc", and "##" or "## ##" gives nothing.
static Str heading_text(Str text) {
  text = strip_end(text);
  bool hashes = true;
  for (char ch : text) hashes = hashes && ch == '#';
  if (hashes) return Str();
  usize n = text.len();
  while (n && text[n - 1] == '#') n--;
  return n < text.len() && tab_or_space(text[n - 1]) ? strip_end(sub(text, 0, n)) : text;
}

// The line of the first byte of text that starts no valid UTF-8 sequence, or 0 when text is UTF-8: utf8_decode reads
// such a byte as U+FFFD in a step of 1 byte, while a real U+FFFD takes 3. "Intro \xFF." gives 1.
static u32 non_utf8_line(Str text) {
  u32 line = 1;
  for (usize i = 0; i < text.len();) {
    u32 cp = 0, step = utf8_decode(text.ptr + i, text.len() - i, &cp);
    if (cp == 0xFFFD && step == 1) return line;
    line += text[i] == '\n';
    i += step;
  }
  return 0;
}

// Whether the site shows something of block b: a paragraph, a heading, a thematic break, a table, a code block or HTML
// that is no comment, at any depth. A quote or a list shows nothing by itself: > <!-- todo --> and - <!-- todo --> are
// an empty <blockquote> and an empty <li>, as a bare > or - is. A docsite: directive counts, so that render_note names
// it: a lone <!-- docsite: cards --> under ## Seed is a directive for pages, not a ## Seed with no note.
static bool shows_text(const md::Node* b) {
  for (md::Walk w{b}; w.next();) {
    if (!w.entering) continue;
    const md::Node* n = w.node;
    Str name;
    switch (n->kind) {
      case md::Kind::Paragraph:
      case md::Kind::Heading:
      case md::Kind::ThematicBreak:
      case md::Kind::Table:
      case md::Kind::CodeBlock:
        return true;
      case md::Kind::HtmlBlock:
        if (!html_comment(n, &name) || name.len()) return true;
        break;
      default:
        break;
    }
  }
  return false;
}

// A "##" line of the notes that names a symbol or an example.
struct NoteSplit {
  u32 line = 0;
  Str name;
  Note* note = nullptr;
  const md::Node* node = nullptr;  // its heading in the markdown
  bool text = false;               // a line under it holds more than spaces and tabs
};

static void scan_notes(Site& s, Page& p, ApiHeader& h) {
  Str path = h.notes.str();
  Page& n = h.note;
  String raw;
  if (!fs_read(path, &raw)) {
    report(s.log, path, 0, "cannot read the file");
    return;
  }
  normalize_text(n.text, raw.str());
  // As the generator, which stops there: the notes are UTF-8.
  if (u32 bad = non_utf8_line(n.text.str())) {
    report(s.log, path, bad, "this line is not valid UTF-8: save the notes as UTF-8");
    return;
  }
  n.src = h.notes.clone();
  n.url = p.url.clone();
  n.base.append("docs/api/");
  n.base.append(strip_h(h.path));
  n.base.append(".md");
  for (const String& id : p.ids) n.ids.push(id.clone());
  n.doc = parse_md(s, n.text.str());
  u32 errors = s.log.errors;
  for (const ApiExample& ex : h.examples) {
    for (const ApiSymbol& sym : h.symbols)
      if (sym.id.str() == ex.name)
        report(s.log, path, 0, "the example %.*s has the id of a symbol of %.*s: rename the example file", (int)ex.name.len(),
               ex.name.ptr, (int)h.path.len(), h.path.ptr);
    // page_id gives an example named top the id top-1, as #top is the top of every page.
    if (is_frame_id(ex.name))
      report(s.log, path, 0,
             "the example %.*s has an id of the page frame, so a link to #%.*s would not reach it: rename the example file",
             (int)ex.name.len(), ex.name.ptr, (int)ex.name.len(), ex.name.ptr);
  }
  if (s.log.errors != errors) return;

  Str text = n.text.str();
  Array<NoteSplit> splits;  // the intro, then each "##" line
  splits.push({});
  splits[0].line = h.intro.line = 1;
  splits[0].note = &h.intro;
  Array<u8> handled;  // by line: a heading or a code block's line, so the markdown's own check below passes it by
  handled.push(0);
  u32 number = 0;
  Str fence;  // the run of ` or ~ that opened the code block the lines are in, or nothing outside one
  for (usize at = 0;;) {
    isize nl = find(text, '\n', at);
    Str line = nl < 0 ? sub(text, at) : sub(text, at, (usize)nl - at);
    number++;
    handled.push(0);
    Str rest;
    bool flush = unindent(line, rest);
    u32 hashes = flush ? heading_hashes(rest) : 0;
    usize run = flush ? fence_run(rest) : 0;
    if (fence.len()) {
      // The code block has its message at its first line. Its lines up to the one that closes it are code: a
      // "## NotReal" in it names nothing, and its closing ``` opens no second block.
      handled[number] = 1;
      if (flush && closes_fence(rest, fence)) fence = Str();
    } else if (run) {
      handled[number] = 1;
      fence = sub(rest, 0, run);
      report(s.log, path, number, "notes hold no code blocks: put the code in an example file");
    } else if (hashes == 2) {
      handled[number] = 1;
      Str content = sub(rest, 2);
      while (content.len() && tab_or_space(content[0])) content = sub(content, 1);
      content = heading_text(content);
      usize cut = 0;
      while (cut < content.len() && !tab_or_space(content[cut])) cut++;
      Str name = sub(content, 0, cut);
      ApiSymbol* sym = nullptr;
      ApiExample* ex = nullptr;
      for (ApiSymbol& y : h.symbols)
        if (!sym && y.id.str() == name) sym = &y;
      for (ApiExample& e : h.examples)
        if (!ex && e.name == name) ex = &e;
      u32 first = 0;
      for (u32 k = 1; k < splits.len && !first; k++)
        if (splits[k].name == name) first = splits[k].line;
      if (!name.len()) {
        report(s.log, path, number, "## names nothing: give it a symbol's id or an example's file name");
      } else if (!sym && !ex) {
        report(s.log, path, number, "## %.*s names no symbol or example of %.*s", (int)name.len(), name.ptr, (int)h.path.len(),
               h.path.ptr);
      } else if (sym && content != name) {
        report(s.log, path, number, "## %.*s names a symbol: its heading has no other words", (int)name.len(), name.ptr);
      } else if (first) {
        report(s.log, path, number, "## %.*s is on line %u already", (int)name.len(), name.ptr, first);
      } else {
        NoteSplit& split = splits.push({});
        split.line = number;
        split.name = name;
        split.note = sym ? &sym->note : &ex->note;
        split.note->line = number;
        if (ex) ex->words = trim(sub(content, cut));
      }
    } else if (hashes) {
      handled[number] = 1;
      report(s.log, path, number, "a %.*s heading: the notes have only ## headings, each naming a symbol or an example",
             (int)hashes, rest.ptr);
    } else {
      for (char ch : line) splits.last().text = splits.last().text || !tab_or_space(ch);
    }
    if (nl < 0) break;
    at = (usize)nl + 1;
  }
  // As the generator, which stops at its first message: the empty notes once the lines are right, then the missing
  // ones once the notes are.
  auto empty = [&](u32 k) {
    if (!k) report(s.log, path, 1, "the notes start with an intro, a paragraph or more before the first ##");
    else report(s.log, path, splits[k].line, "## %.*s has no note under it", (int)splits[k].name.len(), splits[k].name.ptr);
  };
  if (s.log.errors == errors) {
    for (u32 k = 0; k < splits.len; k++)
      if (!splits[k].text) empty(k);
  }
  if (s.log.errors == errors) {
    for (u32 i = 0; i < h.symbols.len; i++) {
      const ApiSymbol& sym = h.symbols[i];
      if (!sym.note.line)
        report(s.log, path, 0, "## %s is missing: once a header has notes, each symbol and example has one", sym.id.c_str());
      const ApiExample* ex = sym.example == kNone ? nullptr : &h.examples[sym.example];
      if (ex && ex->after == i && !ex->note.line)
        report(s.log, path, 0, "## %.*s is missing: once a header has notes, each symbol and example has one",
               (int)ex->name.len(), ex->name.ptr);
    }
  }
  // The markdown: each "##" line above is a heading of the page's top level, and no other heading or code block is
  // there to be shown inside a note.
  const md::Node* root = n.doc->root;
  for (md::Walk w{root}; w.next();) {
    const md::Node* b = w.node;
    bool code = b->kind == md::Kind::CodeBlock;
    if (!w.entering || (!code && b->kind != md::Kind::Heading)) continue;
    u32 line = line_of(text, b->start);
    NoteSplit* split = nullptr;
    for (u32 k = 1; k < splits.len && !split; k++)
      if (splits[k].line == line) split = &splits[k];
    if (split && !code && b->level == 2 && b->parent == root && !b->has(md::kSetext)) {
      split->node = b;
      continue;
    }
    if (line < handled.len && handled[line]) continue;
    if (code) report(s.log, path, line, "notes hold no code blocks: put the code in an example file");
    else if (b->has(md::kSetext))
      report(s.log, path, line, "an underlined heading: the notes have only ## headings, each naming a symbol or an example");
    else
      report(s.log, path, line,
             "a %.*s heading inside a list or a quote: the notes have only ## headings, each naming a symbol or an example",
             (int)b->level, "######");
  }
  for (u32 k = 1; k < splits.len; k++)
    if (!splits[k].node)
      report(s.log, path, splits[k].line, "## %.*s is not a top-level heading: put it outside lists and HTML blocks",
             (int)splits[k].name.len(), splits[k].name.ptr);
  // Each note: the blocks from its heading to the next. The splits with a node are in the blocks' order, as both
  // follow the lines, so one cursor walks them along the blocks.
  Note* cur = &h.intro;
  cur->first = root->first_child;
  u32 next = 1;  // the next split with a node
  for (const md::Node* b = root->first_child; b; b = b->next) {
    while (next < splits.len && !splits[next].node) next++;
    if (next == splits.len || splits[next].node != b) continue;
    cur->end = b;
    cur = splits[next++].note;
    cur->first = b->next;
  }
  cur->end = nullptr;
  // A note that the site shows as nothing is empty too, though its lines hold text (shows_text): it shows no HTML
  // comment and no link reference definition, so neither an intro of <!-- todo --> nor a ## Seed over
  // [ref]: https://example.com, and no quote or list of nothing more, such as > <!-- todo -->. The generator takes them
  // all, and GitHub shows no words for any of them.
  for (u32 k = 0; k < splits.len; k++) {
    if (!splits[k].text || (k && !splits[k].node)) continue;
    bool shows = false;
    for (const md::Node* b = splits[k].note->first; b && b != splits[k].note->end && !shows; b = b->next)
      shows = shows_text(b);
    if (!shows) empty(k);
  }
}

// An example with a picture, which docshot renders as it renders a fence's preview= (#395): its example() returns
// Node* or const Node*, so a node; or it returns auto or decltype(auto), draws UI (div(...), Badge(...)) and returns a
// value. A lowercase function draws nothing for this rule, as href(r) gives a Str, so an example built with one names
// its node's type: Node* example() { return img("gap-2", "Notes"); }. Both are read in example's own block, past its
// comments and literals, and a return counts only outside the braces nested in it: neither a helper function's div, nor
// "Press return now", nor the return of [] { return 1; } does. The rule reads text, which
// auto example() { txt("", "x"); return 3; } passes, so plan_site's unit asserts the type each picture's function
// returns.
static bool pictured(Str code) {
  String ret, bare;
  Str body;
  if (!example_fn(code, ret, body)) return false;
  if (ret.str() == "Node*" || ret.str() == "const Node*") return true;
  if (ret.str() != "auto" && ret.str() != "decltype(auto)") return false;
  bare_code(body, bare);
  Str t = bare.str();
  if (!draws_ui(t)) return false;
  u32 depth = 0;  // 1 in the block's own braces
  for (usize i = 0; i < t.len(); i++) {
    if (t[i] == '{') depth++;
    else if (t[i] == '}' && depth) depth--;
    if (depth != 1 || (i > 0 && word_char(t[i - 1])) || !keyword(sub(t, i), "return")) continue;
    Str value = skip_spaces(sub(t, i + 6));
    if (value.len() && value[0] != ';') return true;
  }
  return false;
}

// The example's picture, a fence of the page that previews example(): its words come from its note's heading. Only a
// header with notes has pictures, so that whoever writes a note checks its picture and describes it with alt=: many
// examples show little at rest, and Progress(ProgressProps{.value = 65}) fits its box, 0 px wide.
static void picture(Site& s, Page& p, ApiHeader& h, ApiExample& ex) {
  Str notes = h.notes.str();
  if (!pictured(ex.text.str())) {
    if (ex.words.len())
      report(s.log, notes, ex.note.line,
             "## %.*s has no picture, so it takes no words after its name: an example has one when its example()"
             " returns Node* or const Node*, or returns auto or decltype(auto), draws UI (Badge(...), div(...))"
             " and returns a value. To picture what a lowercase function draws, return its node:"
             " Node* example() { return img(\"gap-2\", \"Notes\"); }",
             (int)ex.name.len(), ex.name.ptr);
    return;
  }
  // An example with no heading already has its error: it has no note.
  if (!ex.note.line) return;
  Fence f;
  if (!parse_picture_words(s.log, notes, ex.note.line, ex.words, f.info, ex.state)) return;
  if (!f.info.alt.len()) {
    report(s.log, notes, ex.note.line,
           "## %.*s needs alt=, the text that describes its picture, after its name: ## Button.inc alt=\"An outline button"
           " labeled Notes\"",
           (int)ex.name.len(), ex.name.ptr);
    return;
  }
  ex.alt.append(f.info.alt);
  f.info.lang = syntax::Lang::Cpp;
  f.info.preview = "example";
  f.info.alt = ex.alt.str();
  f.src = ex.path;
  f.code = ex.text.str();
  f.lines = 1;
  for (char ch : f.code) f.lines += ch == '\n';
  f.chain = p.fences.len + 1;
  Shot& shot = f.shots.push({});
  shot.fn = f.info.preview;
  shot.state = ex.state.str();
  kebab(shot.name, ends_with(ex.name, ".inc") ? sub(ex.name, 0, ex.name.len() - 4) : ex.name);
  // A name is a file: "type_Seed.inc" and "type-seed.inc" would draw into one.
  for (const Fence& g : p.fences) {
    if (g.shots[0].name.str() != shot.name.str()) continue;
    String file;
    shot_file(p, shot, false, file);
    report(s.log, ex.path, 0, "%.*s and this example draw into one image, %s: rename one of them", (int)g.src.len(), g.src.ptr,
           file.c_str());
  }
  ex.fence = p.fences.len;
  p.fences.push(move(f));
}

void scan_api_page(Site& s, Page& p) {
  ApiHeader& h = s.api[p.header];
  for (ApiSymbol& sym : h.symbols) {
    String id;
    if (sym.kind == SymbolKind::Include) {
      id.append("include");
    } else {
      for (char ch : sym.name.str()) id.append(ch == ' ' ? '-' : ch);
    }
    page_id(p, id);
    sym.id = id.clone();
    if (!sym.member) p.toc.push({id.clone(), sym.name.clone()});
    p.ids.push(move(id));
  }
  for (ApiExample& ex : h.examples) {
    String raw;
    if (!fs_read(ex.path, &raw))
      report(s.log, kApiJson, 0, "%s: cannot read the example %.*s", p.title.c_str(), (int)ex.path.len(), ex.path.ptr);
    normalize_text(ex.text, raw.str());
    while (ex.text.len() && ex.text.str()[ex.text.len() - 1] == '\n') truncate(ex.text, ex.text.len() - 1);
    String id(ex.name);
    page_id(p, id);
    ex.id = id.clone();
    p.ids.push(move(id));
  }
  if (!h.notes.len()) return;
  scan_notes(s, p, h);
  for (ApiExample& ex : h.examples) picture(s, p, h, ex);
}

static void api_crumbs(Ctx& c, DomWriter& w) {
  const Site& s = *c.site;
  const Page& p = *c.page;
  const Section& sec = s.sections[p.section];
  const Group& g = s.groups[p.group];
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
  u32 cat = find_page_by_src(s, kCatalog);
  if (cat != kNone) {
    href.clear();
    href.append(c.root.str());
    href.append(s.pages[cat].url.str());
    append_fragment(href, g.id.str());
    w.open("a");
    w.attr("href", href.str());
  } else {
    w.open("span");
  }
  w.text(g.title.str());
  w.close();
  icon(c, w, Icon::ChevronRight);
  w.open("span");
  w.attr("aria-current", "page");
  w.text(p.label.str());
  w.close();
  w.close();
}

static void symbol_heading(DomWriter& w, const ApiSymbol& sym) {
  w.open(sym.member ? Str("h3") : Str("h2"));
  w.attr("id", sym.id.str());
  w.open("code");
  w.text(sym.name.str());
  w.close();
  String href, label("Link to ");
  append_fragment(href, sym.id.str());
  label.append(sym.name.str());
  w.open("a");
  w.attr("class", "anchor");
  w.attr("href", href.str());
  w.attr("aria-label", label.str());
  w.text("#");
  w.close();
  w.close();
}

void render_api_page(Ctx& c, String& body) {
  Site& s = *c.site;
  Page& p = *c.page;
  ApiHeader& h = s.api[p.header];
  auto part = [&](auto&& write) {
    DomWriter w;
    w.out = &body;
    write(w);
    if (!w.finish()) report(s.log, p.src.str(), 0, "internal error: the page is not well-formed HTML");
    body.append('\n');
  };
  // A note's blocks, its links read from the notes file (h.note).
  auto note = [&](const Note& n) {
    if (!n.line) return;
    c.page = &h.note;
    c.heading = h.note.ids.len;
    render_note(c, body, n);
    c.page = &p;
  };
  part([&](DomWriter& w) { api_crumbs(c, w); });
  part([&](DomWriter& w) {
    w.open("h1");
    w.text(p.title.str());
    w.close();
  });
  if (p.lead.len()) {
    part([&](DomWriter& w) {
      w.open("p");
      w.attr("class", "lead");
      w.text(p.lead.str());
      w.close();
    });
  }
  part([&](DomWriter& w) {
    String include("#include \""), href;
    include.append(h.path);
    include.append('"');
    repo_url(s, p.src.str(), false, href);
    w.open("div");
    w.attr("class", "meta");
    w.open("span");
    w.attr("class", "chip");
    icon(c, w, Icon::FileCode);
    w.open("code");
    w.text(include.str());
    w.close();
    w.close();
    w.open("a");
    w.attr("class", "chip");
    w.attr("href", href.str());
    icon(c, w, Icon::ExternalLink);
    w.text("Header source");
    w.close();
    w.close();
  });
  note(h.intro);
  part([&](DomWriter& w) {
    w.open("ul");
    w.attr("class", "symbols");
    w.attr("aria-label", "Symbols");
    for (const ApiSymbol& sym : h.symbols) {
      if (sym.member) continue;
      String href;
      append_fragment(href, sym.id.str());
      w.open("li");
      w.open("a");
      w.attr("href", href.str());
      w.open("code");
      w.text(sym.name.str());
      w.close();
      w.close();
      w.close();
    }
    w.close();
  });
  for (u32 i = 0; i < h.symbols.len; i++) {
    const ApiSymbol& sym = h.symbols[i];
    part([&](DomWriter& w) { symbol_heading(w, sym); });
    part([&](DomWriter& w) { write_code(c, w, sym.decl, syntax::Lang::Cpp, "code decl", Str()); });
    note(sym.note);
    // A run of symbols that share an example shows it after the last of them; a later run links back to it.
    if (sym.example == kNone || (i + 1 < h.symbols.len && h.symbols[i + 1].example == sym.example)) continue;
    const ApiExample& ex = h.examples[sym.example];
    if (ex.after == i) {
      part([&](DomWriter& w) {
        if (ex.fence != kNone) write_fence(c, w, p.fences[ex.fence], ex.name, ex.id.str());
        else write_code(c, w, ex.text.str(), syntax::Lang::Cpp, "code", "Example", ex.name, ex.id.str());
      });
      note(ex.note);
      continue;
    }
    part([&](DomWriter& w) {
      String href;
      append_fragment(href, ex.id.str());
      w.open("p");
      w.text("Example: ");
      w.open("a");
      w.attr("href", href.str());
      w.open("code");
      w.text(ex.name);
      w.close();
      w.close();
      w.text(", above.");
      w.close();
    });
  }
}

}  // namespace iw::docsite
