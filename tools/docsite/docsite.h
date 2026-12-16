#pragma once
// The documentation site generator (#392). docs/nav.md lists the pages and their order; each
// markdown page it lists and each consumer header (consumer-api.json) becomes a static HTML page
// that works from disk (file://) as well as from a server.
//   docsite plan build/docs [--site build/site]
//                                             writes the C++ of the pages' code fences and their jobs;
//                                             with --site, the job that renders the fences' images into
//                                             build/site/img too
//   docsite pages build/site --commit <sha> [--errors build/docs/mistakes.txt]
//                                             writes the site and its search index, into a folder that
//                                             is the site's alone (folder.cpp)
//   docsite check build/site (--docs build/docs | --noimages)
//                                             reads it back and checks every link, anchor and search
//                                             entry; with --docs, also each image's key against the
//                                             files it renders from; with --noimages, not the images
//   docsite check build/site --inventory
//                                             prints what a reader meets on each page (#395): its code
//                                             blocks and the words after them, its images, and the names
//                                             its code uses that its prose leaves out
// The parts below are unity-built by docsite.cpp; they use only the library's headers, and Win32 where
// they read the disk themselves (image_key.h, folder.cpp's disk_list).
#include "base/base.h"
#include "format/dom.h"
#include "format/json.h"
#include "format/markdown.h"
#include "text/syntax.h"

namespace iw::docsite {

using format::DomWriter;

inline constexpr u32 kNone = ~0u;
inline constexpr Str kRepoUrl = "https://github.com/megashrieks/inkwell";

// ---------------------------------------------------------------------------------------------
// The file system. Paths are relative to the repository root, with '/' separators. docsite.cpp
// implements these over the disk.

enum class PathKind : u8 { None, File, Dir };
bool fs_read(Str path, String* out);
bool fs_write(Str path, Str data);  // creates the missing folders above path
bool fs_make_dir(Str path);         // and the missing folders above it
PathKind fs_kind(Str path);
// True when path itself is a junction or a symbolic link, which fs_kind gives as the folder or file it
// points at: docs/api-notes as a junction to D:\notes is a Dir.
bool fs_is_link(Str path);
// Appends the files below dir, at any depth, as paths relative to dir ("api/base-array.html"). A
// junction or a symbolic link below dir is neither entered nor listed: it goes to links, if given.
bool fs_list(Str dir, Array<String>* files, Array<String>* links = nullptr);
// Removes the file root/rel, then the folders of rel that leaves empty, deepest first.
bool fs_remove(Str root, Str rel);
// Gives the file root/path, and each folder of path, the case path has. The disk finds a name in any
// case and keeps the case it has, so a write to LLMS.txt rewrites llms.txt and keeps that name.
bool fs_rename_case(Str root, Str path);

// ---------------------------------------------------------------------------------------------
// Errors, as "file(line): message" (line 0 leaves the line out).

struct Log {
  String text;
  u32 errors = 0;
};
void report(Log& log, Str file, u32 line, const char* fmt, ...) IW_PRINTF(4, 5);
// The 1-based line of a byte offset.
u32 line_of(Str text, usize offset);

// ---------------------------------------------------------------------------------------------
// Icons: symbols of one SVG sprite per page, drawn from src/ui/icons_data.inc.

enum class Icon : u8 {
  ArrowDown, ArrowRight, ArrowUp, BookOpen, Braces, Check, ChevronLeft, ChevronRight,
  CircleExclamationPoint, Code, Copy, CornerDownLeft, ExternalLink, FileCode, FileText, GitBranch,
  Hash, House, Image, Info, Layers, LifeBuoy, Lightbulb, Menu, Monitor, Moon, NotebookPen, OctagonX, Palette, Pencil,
  Play, Search, Sun, TextAlignStart, TriangleExclamationPoint,
  Count,
};
inline constexpr Str kIconNames[] = {
  "arrow-down", "arrow-right", "arrow-up", "book-open", "braces", "check", "chevron-left", "chevron-right",
  "circle-exclamation-point", "code", "copy", "corner-down-left", "external-link", "file-code", "file-text", "git-branch",
  "hash", "house", "image", "info", "layers", "life-buoy", "lightbulb", "menu", "monitor", "moon", "notebook-pen",
  "octagon-x", "palette", "pencil", "play", "search", "sun", "text-align-start", "triangle-exclamation-point",
};
static_assert(IW_COUNT(kIconNames) == (u32)Icon::Count);

// The class of each syntax::Tok in highlighted code (Text has none); site.css colors them.
inline constexpr Str kTokClass[] = {
  "", "c", "k", "s", "n", "e", "v", "t", "r", "re", "x", "dl", "h", "b", "it", "st", "l", "u", "rg", "ty", "p", "pu", "a",
};
static_assert(IW_COUNT(kTokClass) == (u32)syntax::Tok::Count);

// ---------------------------------------------------------------------------------------------
// Code fences (fence.cpp). The words after a C++ fence's language tell the build what to do:
//   cpp                  compiled in the page's unit, in debug and release (/W4 /WX)
//   cpp body             statements, compiled inside Node* Example() { ... }
//   cpp continues        joins the code of the C++ fence above it
//   cpp file=main.cpp    a whole program: also compiled and linked alone
//   cpp mark=1,3-5       marks those lines of the fence on the page
//   cpp mistake="text"   must fail with an error containing text; the page shows the error
// and the images docshot renders above the code, each in light and dark (alt= is required with them):
//   cpp preview=Fn alt="text"
//                        Node* Fn(), a function of the fence's namespace
//   cpp shots="Rest=Fn, Keyboard focus=Fn focus=#id" alt="text"
//                        side by side, each under its label, in a screenshot state when one follows
//                        the function: hover=, focus=, open=, right-click=, select= or drag= and a
//                        selector (apps/screenshot.h)
//   cpp size=1200x800    the screen the images render on; 960x320 when not given
//   cpp width=480        a box that wide for the function, which fills it, as a bar of w-[60%] does; the
//                        box fits the function when not given
//   cpp screen           the images are the whole screen, not the function's frame: a dialog that opens
//                        over the page (shots="Open=Delete open=role=button:Delete") shows in them
// Other fences are highlighted only and take no words after the language.

struct FenceInfo {
  syntax::Lang lang = syntax::Lang::Plain;
  bool body = false, continues = false;
  Str file, mark, mistake;             // empty when not given
  Str preview, shots, alt, size, box;  // the same; box is the text of width=
  u32 width = 960, height = 320;       // size=
  u32 box_width = 0;                   // width=; 0 when not given
  bool screen = false;
};

// An image of a fence: docshot mounts Fn and saves the PNGs, img/<page>/<name>-light.png and
// -dark.png (shot_file).
struct Shot {
  Str label;    // shots=: its caption; a preview has none
  Str fn;       // the function: Node* fn()
  Str state;    // a screenshot state ("focus=#freq-week"); empty at rest
  String name;  // a preview's function ("save-draft"; Example, a body fence's, after its heading: "layout-example");
                // a shot's heading and label ("events-and-focus-rest")
};

// A C++ fence of a markdown page, or the example of an API page that has a picture (node null, line 0).
struct Fence {
  const md::Node* node = nullptr;
  FenceInfo info;
  Str src;              // the file of the code: the page's, or the example's ("docs/examples/reference/.../Button.inc")
  Str code;             // without its last line feed
  u32 line = 0;         // of the opening fence
  u32 lines = 0;        // of code
  u32 chain = 0;        // the 1-based number of the fence its namespace is named after
  Array<String> diags;  // mistake fences: the compiler's errors in the fence, as printed
  Array<Shot> shots;    // preview= (one) or shots=
};

// ---------------------------------------------------------------------------------------------
// The site

enum class PageKind : u8 { Markdown, Api };

struct TocEntry {
  String id, text;
};

struct Page {
  PageKind kind = PageKind::Markdown;
  String src;    // the repository file: "docs/guide/keyed-list.md"; API pages: "src/base/array.h"
  String url;    // the site file: "tutorials/your-first-app-a-keyed-list.html"
  String label;  // in the page tree
  String title;  // the h1
  String lead;   // the first paragraph as plain text (the meta description)
  u32 section = kNone;  // kNone: Home
  u32 group = kNone;    // API pages: the catalog group
  u32 header = kNone;   // API pages: index into Site::api
  u32 line = 0;         // the item's line in docs/nav.md
  Array<String> ids;    // the ids links can target
  Array<TocEntry> toc;  // "On this page": the h2s
  String text;          // markdown pages: the source, line feeds only
  md::Doc* doc = nullptr;
  Array<Fence> fences;  // its C++ fences, in order
  String base;          // an API page's notes: the file their links resolve from, "docs/api/ui/components/button.md"
};

struct Section {
  String title, folder, desc;
  Icon icon = Icon::FileText;
  u32 first = 0, count = 0;  // Site::pages[first, first + count)
  u32 line = 0;              // the heading's line in docs/nav.md
};

// An API catalog group: a "##" section of the catalog page (docs/guide/reference.md).
struct Group {
  String title, id;
  u32 first = 0, count = 0;
};

struct FileItem {
  String src, path;  // a repository file, copied unchanged to path in the site
  u32 line = 0;      // the item's line in docs/nav.md
};

enum class SymbolKind : u8 { Type, Function, Variable, Macro, Include };

// The prose an API page shows from its header's notes (kApiNotes): the top-level blocks [first, end) of the notes file,
// under one "##" heading, or above the first for the intro.
struct Note {
  const md::Node* first = nullptr;
  const md::Node* end = nullptr;
  u32 line = 0;  // of its heading in the notes file, 1 for the intro; 0: no note
};

struct ApiSymbol {
  Str decl;
  String name;  // the heading: "Str", "Array::push", "operator==", "#include \"ui/components/components.h\""
  String id;
  SymbolKind kind = SymbolKind::Type;
  bool member = false;  // under its owner's heading ("// Array member")
  u32 example = kNone;  // into ApiHeader::examples
  Note note;
};

// An example file of an API page, which one symbol or several share. The page shows it once, after the last symbol of
// the first run of neighbors that share it; a later symbol that shares it links back to it. An example that draws UI
// in a function example() shows its picture too, which its note's heading describes:
// ## Button.inc alt="An outline button labeled Notes".
struct ApiExample {
  Str path;     // as consumer-api.json gives it: "docs/examples/reference/ui/components/button/Button.inc"
  Str name;     // its file name, which the markdown page names it by: "Button.inc"
  String text;  // without its last line feeds
  String id;    // of its block: the name, unless a symbol has that id
  u32 after = kNone;  // the symbol it follows
  Note note;
  Str words;          // after the name in its note's heading: alt="An outline button labeled Notes"
  String alt, state;  // its picture's alt= and screenshot state ("hover=save"), from the words
  u32 fence = kNone;  // its picture's fence, in the page's fences
};

struct ApiHeader {
  Str path;  // "base/array.h"
  String desc;
  Array<ApiSymbol> symbols;
  Array<ApiExample> examples;  // in the order the page shows them
  String notes;  // its notes file, "docs/api-notes/ui/components/button.md"; empty when it has none
  Page note;     // the notes file, read and parsed; the page's url and ids, so links in a note resolve as the page's
  Note intro;
};

struct Site {
  Str commit;  // links to repository files name it
  Str dir;     // docsite pages: the site's folder, where the fences' images are (img/)
  Log log;
  Arena arena;  // parsed markdown and JSON
  Array<Page> pages;  // in tree order; pages[0] is Home
  Array<Section> sections;
  Array<Group> groups;
  Array<FileItem> files;
  Array<String> excluded;  // "Not on the site"
  Array<ApiHeader> api;
  String api_json;
  Str icon_data[(u32)Icon::Count];  // the compact path data of each icon
  String token_css;                 // the generated custom property blocks
  u32 api_section = kNone;
  u32 links = 0;  // links mapped while rendering
};

// One page being written.
struct Ctx {
  Site* site = nullptr;
  Page* page = nullptr;
  u32 index = 0;   // of page in Site::pages
  String root;     // "../" for each folder above the page
  u64 icons = 0;   // the sprite symbols used
  u32 heading = 0;  // the next of Page::ids to give a heading
  bool flat = false;  // links write their text only (inside a card, itself a link)
};

inline void truncate(String& s, usize n) {
  if (n >= s.len()) return;
  s.buf.len = (u32)n + 1;
  s.buf.data[n] = 0;
}

// Byte order: "docs/api-notes/UI.md" before "docs/api-notes/a.md".
inline bool str_less(Str a, Str b) {
  usize n = min(a.len(), b.len());
  int c = n ? memcmp(a.ptr, b.ptr, n) : 0;
  return c ? c < 0 : a.len() < b.len();
}

// Sorts the indices in a by less (few: a page's names, the site's pages).
template<typename L> void sort_indices(Array<u32>& a, L&& less) {
  for (u32 i = 1; i < a.len; i++)
    for (u32 j = i; j > 0 && less(a[j], a[j - 1]); j--) {
      u32 t = a[j];
      a[j] = a[j - 1];
      a[j - 1] = t;
    }
}

inline bool space_char(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
inline bool word_char(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
inline Str skip_spaces(Str s) {
  usize i = 0;
  while (i < s.len() && space_char(s[i])) i++;
  return sub(s, i);
}
// s starts with the word kw (not a longer word).
inline bool keyword(Str s, Str kw) { return starts_with(s, kw) && (s.len() == kw.len() || !word_char(s[kw.len()])); }
inline Str word_at(Str s) {
  usize n = 0;
  while (n < s.len() && word_char(s[n])) n++;
  return sub(s, 0, n);
}
// The scheme a URL starts with ("https" of "https://example.com"); empty for a relative URL.
inline Str url_scheme(Str url) {
  usize i = 0;
  for (; i < url.len(); i++) {
    char c = url[i];
    bool alpha = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    if (!alpha && !(i > 0 && ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.'))) break;
  }
  return i > 0 && i < url.len() && url[i] == ':' ? sub(url, 0, i) : Str();
}

// Ids the page frame uses on every page. No element has the id "top": the HTML rules make "#top"
// the top of the page, which the "Back to top" link relies on. site.js gives the search results
// "search-hit-0", "search-hit-1"..., and the icon sprite's symbols are "i-" and an icon's name
// ("i-search").
inline constexpr Str kFrameIds[] = {"top", "content", "side", "palette-menu", "search-hits"};
inline bool is_frame_id(Str id) {
  for (Str f : kFrameIds)
    if (f == id) return true;
  if (starts_with(id, "i-"))
    for (Str icon : kIconNames)
      if (sub(id, 2) == icon) return true;
  constexpr Str kHit = "search-hit-";
  if (!starts_with(id, kHit) || id.len() == kHit.len()) return false;
  for (char ch : sub(id, kHit.len()))
    if (ch < '0' || ch > '9') return false;
  return true;
}

// The catalog page: its "##" sections group the API pages.
inline constexpr Str kCatalog = "docs/guide/reference.md";
inline constexpr Str kApiJson = "consumer-api.json";
// A header's notes, the prose of its API page: docs/api-notes/<header without .h>.md, as tools/gen_api_reference.py
// reads them for the markdown page. An intro, then a "##" heading for each symbol (its id) and example (its file
// name), each with its note under it.
inline constexpr Str kApiNotes = "docs/api-notes";

// nav.cpp
bool load_site(Site& s);
void url_slug(String& out, Str label);   // "Your first app: a keyed list" -> "your-first-app-a-keyed-list"
void heading_slug(String& out, Str text);  // a heading's id as GitHub makes it, before deduplication
void unique_id(const Array<String>& used, String& id);  // appends -1, -2... while id is taken
bool has_id(const Array<String>& ids, Str id);
u32 find_page_by_src(const Site& s, Str src);
u32 find_page_by_url(const Site& s, Str url);
bool resolve_path(Str dir, Str rel, String& out);  // false when rel leaves the repository
Str dir_of(Str path);
Str trim(Str s);  // without the spaces, tabs and line feeds around it
bool ascii_ieq(Str a, Str b);
void normalize_text(String& out, Str in);
void percent_decode(String& out, Str in);
md::Doc* parse_md(Site& s, Str text);  // GitHub's dialect without @mentions and ticket references

// page.cpp
// The comment of an HTML block: "<!-- docsite: cards -->" gives *name "cards". False for other HTML, and for a block
// with more after its first "-->", whose text the repository's view shows.
bool html_comment(const md::Node* n, Str* name);
void scan_page(Site& s, Page& p);  // pass 1: title, lead and ids
void render_page(Ctx& c, String& body);
// The blocks of a note, from c.page, the notes file.
void render_note(Ctx& c, String& body, const Note& n);
void plain_text(const md::Node* n, String& out);
// A markdown link destination on page p as an href (false and an error when it cannot resolve).
bool map_link(Ctx& c, Str dest, u32 line, String& href);
// The repository's page for a file or folder at the site's commit.
void repo_url(const Site& s, Str path, bool dir, String& out);
// Appends "#id", escaping what a URL fragment cannot hold ("#operator%5B%5D").
void append_fragment(String& out, Str id);

// fence.cpp
syntax::Lang fence_lang(Str name);
Str fence_label(syntax::Lang lang);
// Reads the info string of a fenced code block (opening fence at src(line)) into out: false, with
// the errors reported, when its words are wrong.
bool parse_fence_info(Log& log, Str src, u32 line, Str info, FenceInfo& out);
// Reads the words of an API example's picture, after its name in the heading of its note (at src(line)):
// alt="An outline button labeled Notes", size=, width= and screen as a fence takes them, and one screenshot state
// (hover=save), which goes into state as "hover=save". False, with the errors reported, when a word is wrong.
bool parse_picture_words(Log& log, Str src, u32 line, Str words, FenceInfo& out, String& state);
// Whether mark ("1,3-5", already checked) holds a 1-based line of the fence.
bool mark_has(Str mark, u32 line);
// Pass 1: the page's C++ fences into Page::fences, their words and chains checked.
void scan_fences(Site& s, Page& p);
// pre > code with the highlighter's token classes; the lines in mark ("1,3-5") are in span.mark.
void write_code_text(DomWriter& w, Str code, syntax::Lang lang, Str mark = Str());
// A code block: div.<cls> (with the id when given) holding a bar (the label, the file name, a copy button; none when
// both are empty) and write_code_text.
void write_code(Ctx& c, DomWriter& w, Str code, syntax::Lang lang, Str cls, Str label, Str file = Str(), Str id = Str());
// A page's C++ fence, with its bar, marks and, for a mistake, the compiler's errors. A fence with
// images is a div.example: the images above the code. An API example gives its file name, which its bar shows after
// "Example", and its id.
void write_fence(Ctx& c, DomWriter& w, const Fence& f, Str file = Str(), Str id = Str());
// A name of lowercase letters, digits and single dashes: "SaveDraft" -> "save-draft", "Keyboard
// focus" -> "keyboard-focus"; "image" when nothing is left.
void kebab(String& out, Str s);
// The file of an image in the site: "img/recipes/recipes/address-light.png".
void shot_file(const Page& p, const Shot& shot, bool dark, String& out);
// docsite's part of an image's key: the code of the fence's chain, the page's #include, #define and
// other preprocessor lines, the function, the state and the size, but not the line numbers, so an
// image outlives a paragraph added above its fence. docshot adds the files it renders with
// (image_key.h). page_key is page_code_key(p), the part of the page's preprocessor lines: every image
// of the page has the same, so a page's fences are scanned once and not once per image.
u64 page_code_key(const Page& p);
u64 shot_code_key(u64 page_key, const Page& p, const Fence& f, const Shot& shot);

// The compiler and its flags, from build.bat's environment.
struct BuildFlags {
  Str cc;       // clang-cl's path
  Str debug;    // compile flags: build.bat debug's
  Str release;  // build.bat release's
  Str link;     // the link's runtime flags (RTFLAGS)
  Str lflags;   // the linker's (LFLAGS and GUI)
};
struct PlanCounts {
  u32 units = 0, programs = 0, mistakes = 0, shots = 0, jobs = 0;
  u32 written = 0;  // files whose text changed
};
// docsite plan: the C++ of the pages' fences under out (gen/pages/<unit>.cpp, one per page with C++
// fences; gen/programs/<unit>.<n>.cpp for each file= fence; gen/mistakes.cpp; gen/shots.inc, the
// images' table) and out/jobs.txt, the jobs of tools/build_jobs.ps1 that compile and link them,
// docshot.exe among them. images: the folder docshot renders the images into (a last job), or
// empty for no images job. A file is written only when its text changes, so the runner skips what
// is up to date.
bool plan_site(Site& s, Str out, const BuildFlags& flags, Str images, PlanCounts& counts);
// The unit of a page: its URL without .html, '/' made '.' ("concepts.gallery").
void unit_name(const Page& p, String& out);
// The file in which tools/build_jobs.ps1 lists the sources an object under out compiled from:
// "obj/debug/concepts.gallery.obj" -> "<out>/jobs/obj_debug_concepts.gallery.obj.deps".
void deps_file(Str out, Str obj, String& path);
// Attributes the compiler's output for gen/mistakes.cpp (read from path) to the mistake fences:
// each needs an error containing its text, and every error must fall in one (its line or a note's).
bool match_mistakes(Site& s, Str path, Str output);

// api.cpp
bool load_api(Site& s, u32 section, u32 nav_line);
void name_symbol(Str decl, ApiSymbol& out);
void scan_api_page(Site& s, Page& p);
void render_api_page(Ctx& c, String& body);

// frame.cpp
bool load_assets(Site& s);
void icon(Ctx& c, DomWriter& w, Icon i, Str cls = "i");
void write_frame(Ctx& c, Str body, String& out);
void write_sprite(Ctx& c, String& out);

// search.cpp
// search-index.js, which site.js loads on the first search: the pages (scanned, the mistake
// fences' errors matched) and their entries. Returns the number of entries.
u32 write_search_index(const Site& s, String& out);

// check.cpp
struct CheckCounts {
  u32 pages = 0, files = 0, links = 0, anchors = 0, external = 0;
  u32 entries = 0;  // of the search index
  u32 images = 0;   // whose keys were checked
};
// images false: the pages' images (src="...img/...") are not checked, nor are the PNGs no page
// shows; build.bat docs noimages does not render them.
bool check_site(Site& s, Str dir, bool images, CheckCounts& counts);
// What an image's key mixes with its code part (image_key.h): env, and the deps stamp of each
// page's unit, by page (0 for a page without images).
struct ImageStamps {
  u64 env = 0;
  Array<u64> units;
};
// The images of the pages (loaded and scanned) against img/keys.txt in dir: each must have the key
// its code and stamps give, or docshot did not render it from these sources.
bool check_images(Site& s, Str dir, const ImageStamps& stamps, CheckCounts& counts);
// Whether code draws UI: it calls one of iw::ui's free building functions (div, txt, ...) or a component, a capitalized
// function call (Button(...)) other than a non-UI value type constructor (String(...), Date(...), ...). A hook
// (use_state(0)) and any other lowercase function draw nothing here: href(r) gives a Str.
bool draws_ui(Str code);
// C++ code with each byte of its comments and of its string and char literals made a space, so each other byte keeps its
// offset: "f(\"}\"); // }" reads "f(   );     ".
void bare_code(Str code, String& out);
// The function example of an API example's code (#395), when it takes no parameters ("example()" or "example(void)"):
// ret its return type with single spaces and none next to * & ( ), "const Node*" or "decltype(auto)"; and body its
// block, from the { after its parameters to the } that closes it. False for any other code, as for
// "auto example(Router* r)" and "void example(Ui& ui)", and the search skips comments and literals: neither
// "// Node* example()" nor an example between /* and */ is one.
bool example_fn(Str code, String& ret, Str& body);
// docsite check --inventory (#395): what a reader meets on each page of the site in dir, in its main.doc but for the
// pager and the page foot. A line per page, in path order and tab-separated, is appended to out:
//   concepts/x.html  blocks=6  thin=2  ui=4  ui_no_image=3  images=2  words=900  unexplained=Switch div  late=use_state
// Its code blocks (each pre); those followed by fewer than kExplained words of prose before the next block or heading;
// those that draw UI (they call div or another free building function, or a component: Button(...)),
// and of them those with no image (in no div.example); its images; the words of its prose; and the names its code uses
// (div, txt, a capitalized function called, a props type, a use_ hook, or ui.<member>) that its prose never has, or has
// only after the block that first uses them. A block's bar, the images above it with their captions, its compiler errors
// and a heading's link sign are not prose. counts adds up the pages; false when the site cannot be read.
inline constexpr u32 kExplained = 25;
struct InventoryCounts {
  u32 pages = 0, code_pages = 0, code_pages_no_image = 0;
  u32 blocks = 0, thin = 0, ui = 0, ui_no_image = 0, words = 0;
  u32 unexplained_pages = 0, unexplained = 0;  // pages with names their prose never has, and the names
  u32 late_pages = 0, late = 0;                // with names their prose has only after their first block
};
bool inventory_site(Site& s, Str dir, String& out, InventoryCounts& counts);

// folder.cpp
// The folder arguments of docsite's command line: <dir> (argv[2]) and the value after --site, --docs or
// --errors. An empty one names the root of the current drive, not the current folder, so main refuses it
// before any other step.
bool folder_args_ok(Log& log, int argc, const char* const* argv);
// The stamp that makes a folder the site's: docsite writes the site, and removes files, only there.
inline constexpr Str kStamp = ".docsite";
// Takes dir for the site: a missing or empty folder gets the stamp, and a stamped one is the site's
// already. A folder with other files or links and no stamp fails, and nothing is written into it. So
// do a stamped folder that holds a junction or a symbolic link, which would take the writes, and an
// empty dir, the root of the current drive.
bool claim_folder(Log& log, Str dir);
// Writes data to dir/rel and adds rel to outputs, the site's files so far. When outputs has rel already, in
// any case (Windows takes Site.CSS for site.css), it reports the second file and keeps the first.
void write_output(Log& log, Str dir, Array<String>& outputs, Str rel, Str data);
// Removes each file below dir but the stamp and keep's (paths relative to dir), and the folders that
// leaves empty; it reports each junction or symbolic link there and removes nothing through one. In a
// folder without the stamp, or an empty dir, it removes nothing and fails. Returns the files removed.
// keep's paths match in any case, as the disk's names do: a file keep has in another case (llms.txt for
// LLMS.txt) is kept and given keep's case, its folders too.
u32 clean_folder(Log& log, Str dir, const HashMap<Str, u32>& keep);
// fs_list and fs_is_link over the disk, through Win32 (docsite.cpp's fs_list and fs_is_link).
bool disk_list(Str dir, Array<String>* files, Array<String>* links);
bool disk_is_link(Str path);
// Reports path, a junction or a symbolic link, which docsite neither enters nor removes.
void report_link(Log& log, Str path);
// Reports each of links, fs_list's junctions and symbolic links below dir: the site's folder and docs/api-notes hold
// none, since docsite neither enters nor removes them.
void report_links(Log& log, Str dir, const Array<String>& links);

// docsite.cpp
// errors: the compiler's output for the mistake fences (docsite plan's gen/mistakes.cpp), or empty.
bool build_site(Site& s, Str dir, Str errors);

}  // namespace iw::docsite
