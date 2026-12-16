// The documentation site generator's parts (tools/docsite, #392) over a repository held in memory:
// heading ids, the page tree, link mapping, the code fences and their images, the build plan, the
// search index and the check of a written site. One translation unit of the tests executable
// (tests.cpp); the library parts docsite uses come from the other units.
#include "test.h"

// docsite builds and runs on Windows only (build.bat docs; image_key.h reads the fonts through Win32), so
// its tests do too.
#if IW_OS_WINDOWS
#include "../tools/docsite/nav.cpp"
#include "../tools/docsite/page.cpp"
#include "../tools/docsite/fence.cpp"
#include "../tools/docsite/api.cpp"
#include "../tools/docsite/frame.cpp"
#include "../tools/docsite/check.cpp"
#include "../tools/docsite/search.cpp"
#include "../tools/docsite/folder.cpp"
#include "../tools/docsite/image_key.h"
#include "platform/platform.h"
#include "text/fonts.h"

#include <winioctl.h>

namespace iw::docsite {

// docsite.cpp's disk functions, over the files of the running test's TestRepo.
struct TestFile {
  String path, data;
  bool link = false;  // a junction or a symbolic link: fs_list gives it in links, never what it points at
};
static Array<TestFile>* g_test_files;

static TestFile* test_file(Str path) {
  for (TestFile& f : *g_test_files)
    if (f.path.str() == path) return &f;
  return nullptr;
}

// "docs/guide/a.md" is below "docs"; "docs-old/a.md" is not.
static bool test_below(Str path, Str dir) {
  return path.len() > dir.len() + 1 && starts_with(path, dir) && path[dir.len()] == '/';
}

bool fs_read(Str path, String* out) {
  const TestFile* f = test_file(path);
  if (!f) return false;
  out->clear();
  out->append(f->data.str());
  return true;
}

bool fs_write(Str path, Str data) {
  TestFile* f = test_file(path);
  if (!f) {
    f = &g_test_files->push({});
    f->path.append(path);
  }
  f->data.clear();
  f->data.append(data);
  return true;
}

bool fs_make_dir(Str) { return true; }

PathKind fs_kind(Str path) {
  if (test_file(path)) return PathKind::File;
  for (const TestFile& f : *g_test_files)
    if (test_below(f.path.str(), path)) return PathKind::Dir;
  return PathKind::None;
}

bool fs_is_link(Str path) {
  const TestFile* f = test_file(path);
  return f && f->link;
}

bool fs_list(Str dir, Array<String>* files, Array<String>* links) {
  bool found = false;
  for (const TestFile& f : *g_test_files) {
    if (!test_below(f.path.str(), dir)) continue;
    found = true;
    if (!f.link) files->push(String(sub(f.path.str(), dir.len() + 1)));
    else if (links) links->push(String(sub(f.path.str(), dir.len() + 1)));
  }
  return found;
}

bool fs_remove(Str root, Str rel) {
  for (u32 i = 0; i < g_test_files->len; i++) {
    Str path = (*g_test_files)[i].path.str();
    if (test_below(path, root) && sub(path, root.len() + 1) == rel) {
      g_test_files->remove(i);
      return true;
    }
  }
  return false;
}

// The file below root whose path is path in any case takes path's case. The fake disk holds no folders, so each file
// of a folder renamed in case is renamed on its own.
bool fs_rename_case(Str root, Str path) {
  for (TestFile& f : *g_test_files) {
    if (!test_below(f.path.str(), root) || !ascii_ieq(sub(f.path.str(), root.len() + 1), path)) continue;
    f.path.clear();
    f.path.appendf("%.*s/%.*s", (int)root.len(), root.ptr, (int)path.len(), path.ptr);
    return true;
  }
  return false;
}

}  // namespace iw::docsite

namespace iw::test_docsite {
using namespace docsite;

static constexpr Str kCommit = "0123456789abcdef0123456789abcdef01234567";

// The repository of one test: the docsite parts read and write its files instead of the disk.
struct TestRepo {
  Array<TestFile> files;
  TestRepo() { g_test_files = &files; }
  ~TestRepo() { g_test_files = nullptr; }
  void add(Str path, Str data) { fs_write(path, data); }
  // A junction or a symbolic link at path.
  void link(Str path) {
    fs_write(path, "");
    test_file(path)->link = true;
  }
};

TEST(docsite_heading_ids_match_the_repository_view_and_number_repeats) {
  TestRepo r;
  r.add("docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md", "# Home\n\nThe lead.\n\n## Usage\n\n## Usage\n\n## C++ & you\n\n### Step 1: build\n");
  Site s;
  REQUIRE(load_site(s));
  Page& p = s.pages[0];
  scan_page(s, p);
  EXPECT_EQ(s.log.text.str(), "");
  static constexpr Str kIds[] = {"home", "usage", "usage-1", "c--you", "step-1-build"};
  REQUIRE_EQ(p.ids.len, IW_COUNT(kIds));
  for (u32 i = 0; i < p.ids.len; i++) EXPECT_EQ(p.ids[i].str(), kIds[i]);
  EXPECT_EQ(p.title.str(), "Home");
  EXPECT_EQ(p.lead.str(), "The lead.");
  REQUIRE_EQ(p.toc.len, 3);
  EXPECT_EQ(p.toc[1].id.str(), "usage-1");
}

// A link to a heading with the id of a frame element ("content", "side", a search result's
// "search-hit-3", the search icon's "i-search") would land on the frame. The check comes after the
// ids are made unique: a second "## Search hit" gets "search-hit-1" (#392 review 1, findings 2 and 6).
TEST(docsite_heading_ids_cannot_take_the_frame_ids) {
  TestRepo r;
  r.add("docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md",
        "# Home\n\n## Content\n\n## Search hit 3\n\n## Search hit\n\n## Search hit x\n\n## Search hit\n\n## I search\n\n"
        "## I searched\n");
  Site s;
  REQUIRE(load_site(s));
  scan_page(s, s.pages[0]);
  EXPECT_EQ(s.log.text.str(), "docs/README.md(3): the heading id 'content' is taken by the page frame: reword the heading\n"
                              "docs/README.md(5): the heading id 'search-hit-3' is taken by the page frame: reword the heading\n"
                              "docs/README.md(11): the heading id 'search-hit-1' is taken by the page frame: reword the heading\n"
                              "docs/README.md(13): the heading id 'i-search' is taken by the page frame: reword the heading\n");
}

// A heading of punctuation or code alone ("## ?", "## `==`") makes no id, and a second one gets
// "-1": the table of contents would link "#" and "#-1" (#392 review 1, finding 6).
TEST(docsite_headings_without_a_word_fail_with_their_line) {
  TestRepo r;
  r.add("docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md", "# Home\n\n## ?\n\n## !\n\n## `==`\n\n## C++\n");
  Site s;
  REQUIRE(load_site(s));
  scan_page(s, s.pages[0]);
  EXPECT_EQ(s.log.text.str(), "docs/README.md(3): this heading makes no id: add a word\n"
                              "docs/README.md(5): this heading makes no id: add a word\n"
                              "docs/README.md(7): this heading makes no id: add a word\n");
}

TEST(docsite_tree_fails_on_markdown_missing_from_the_nav) {
  TestRepo r;
  r.add("docs/nav.md",
        "# Site map\n\n- [Home](README.md)\n\n## Tutorials `tutorials`\n\nStep by step.\n\n"
        "- [Your first app: a keyed list](guide/keyed-list.md)\n\n"
        "## Not on the site\n\n- [api/](api/): made from the headers.\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md", "# Home\n");
  r.add("docs/guide/keyed-list.md", "# Your first app\n");
  r.add("docs/api/base/array.md", "# Array\n");
  r.add("docs/api.md", "# Beside the api folder, not in it\n");
  r.add("docs/guide/forms.md", "# Forms\n");
  r.add("docs/img/notes.txt", "not markdown\n");
  Site s;
  EXPECT(!load_site(s));
  EXPECT_EQ(s.log.text.str(),
            "docs/api.md: not in docs/nav.md: list it in a section, or under Not on the site\n"
            "docs/guide/forms.md: not in docs/nav.md: list it in a section, or under Not on the site\n");
  REQUIRE_EQ(s.pages.len, 2);
  EXPECT_EQ(s.pages[0].url.str(), "index.html");
  EXPECT_EQ(s.pages[1].url.str(), "tutorials/your-first-app-a-keyed-list.html");
}

// A Files label and a section folder are paths in the site's folder (#392 review 1, finding 1). One that is not plain
// could leave the folder (../victim.txt) or name another file there: Windows drops a last dot (site.js. is site.js),
// ignores case and may know search-index.js as SEARCH~1.JS. A space in a section folder splits the plan's job lines.
// A part named after a device writes to the device (#392 review 2, L1). load_site refuses each at its line, so nothing
// is written.
TEST(docsite_files_labels_and_section_folders_are_plain_paths_of_their_own) {
  static constexpr Str kPlain =
      "use letters, digits, '-', '_' and '.' between single slashes, with no part '.', '..' or ending in '.', and no "
      "part named con, prn, aux, nul, com0 to com9 or lpt0 to lpt9, alone or before a dot";
  static constexpr Str kNotPlain[] = {"",          "../victim.txt", "/abs.txt", "a/",         "a//b.txt",
                                      "./a.txt",   "a\\b.txt",      "c:a.txt",  "a#b.txt",    "a?b.txt",
                                      "a%20b.txt", "a b.txt",       "a\tb.txt", "site.js.",   "SEARCH~1.JS",
                                      "nul",       "x/nul",         "NUL.txt",  "Con.tar.gz", "lpt9"};
  struct Taken {
    Str label, error;  // error: "" for a label the site takes
  };
  static constexpr Taken kTaken[] = {
    {"Site.CSS", "the site's own site.css has that path"},
    {"Site.CSS/x.txt", "the site's own site.css has the path of its folder"},
    {"site.js", "the site's own site.js has that path"},
    {"search-index.js", "the site's own search-index.js has that path"},
    {".docsite", "the site's own .docsite has that path"},
    {"img/index/a-light.png", "img/ is the folder of the pages' images"},
    {"IMG", "img/ is the folder of the pages' images"},
    {"guide/gallery.html", "the page docs/guide/gallery.md has that path"},
    {"Index.html", "the page docs/README.md has that path"},
    {"llms.txt", ""},
    {"files/llms.txt", ""},
    {"LLMS.txt", "docs/data.txt has that path already"},
    {"null.txt", ""},
    {"com10.txt", ""},
    {"console/lpt.txt", ""},
  };
  String nav("# Site map\n\n- [Home](README.md)\n\n## Guide `guide`\n\n- [Gallery](guide/gallery.md)\n\n"
             "## Probe `my probe`\n\n## Up `../up`\n\n## Port `COM1`\n\n## Files\n\n");
  String want;
  want.appendf("docs/nav.md(9): section folder 'my probe' is not a plain path: %.*s\n"
               "docs/nav.md(11): section folder '../up' is not a plain path: %.*s\n"
               "docs/nav.md(13): section folder 'COM1' is not a plain path: %.*s\n",
               (int)kPlain.len(), kPlain.ptr, (int)kPlain.len(), kPlain.ptr, (int)kPlain.len(), kPlain.ptr);
  for (Str label : kNotPlain) {
    nav.appendf("- [%.*s](data.txt)\n", (int)label.len(), label.ptr);
    want.appendf("docs/nav.md(%u): '%.*s' is not a plain path in the site: %.*s\n", line_of(nav.str(), nav.len()) - 1,
                 (int)label.len(), label.ptr, (int)kPlain.len(), kPlain.ptr);
  }
  for (const Taken& t : kTaken) {
    nav.appendf("- [%.*s](data.txt)\n", (int)t.label.len(), t.label.ptr);
    if (t.error.len())
      want.appendf("docs/nav.md(%u): '%.*s': %.*s\n", line_of(nav.str(), nav.len()) - 1, (int)t.label.len(), t.label.ptr,
                   (int)t.error.len(), t.error.ptr);
  }
  nav.append("\n## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  TestRepo r;
  r.add("docs/nav.md", nav.str());
  r.add("docs/README.md", "# Home\n");
  r.add("docs/guide/gallery.md", "# Gallery\n");
  r.add("docs/data.txt", "data\n");
  Site s;
  EXPECT(!load_site(s));
  EXPECT_EQ(s.log.text.str(), want.str());
}

// The disk keeps one spelling of a folder (#392 review 2, HIGH-2): with the Files labels Notes/a.txt and notes/b.txt,
// b.txt went into Notes, and the cleanup removed it as a file the site no longer had. load_site reports a second
// spelling at its line, in the section folders and the Files labels alike.
TEST(docsite_a_folder_has_one_spelling_in_the_site_map) {
  TestRepo r;
  r.add("docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n"
                       "## Guide `guide`\n\n- [Page A](guide/a.md)\n\n"
                       "## More `Guide`\n\n- [Page B](guide/b.md)\n\n"
                       "## Files\n\n"
                       "- [Notes/a.txt](data.txt)\n"
                       "- [notes/b.txt](data.txt)\n"
                       "- [Guide/x.txt](data.txt)\n"
                       "- [Notes/Sub/d.txt](data.txt)\n"
                       "- [Notes/sub/e.txt](data.txt)\n"
                       "- [Notes/c.txt](data.txt)\n\n"
                       "## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md", "# Home\n");
  r.add("docs/guide/a.md", "# Page A\n");
  r.add("docs/guide/b.md", "# Page B\n");
  r.add("docs/data.txt", "data\n");
  Site s;
  EXPECT(!load_site(s));
  EXPECT_EQ(s.log.text.str(),
            "docs/nav.md(9): the folder 'Guide' is spelled 'guide' on line 5, and the disk keeps one spelling of a folder: "
            "spell it the same\n"
            "docs/nav.md(16): the folder 'notes' is spelled 'Notes' on line 15, and the disk keeps one spelling of a "
            "folder: spell it the same\n"
            "docs/nav.md(17): the folder 'Guide' is spelled 'guide' on line 5, and the disk keeps one spelling of a folder: "
            "spell it the same\n"
            "docs/nav.md(19): the folder 'Notes/sub' is spelled 'Notes/Sub' on line 18, and the disk keeps one spelling of "
            "a folder: spell it the same\n");
}

// A section folder is a folder in the site's folder, so no file there can have its path or the path of a folder above
// it, in any case (#392 review 2, L2): the section `site.css` stopped the run at the write of its pages, with a message
// that named the site and not docs/nav.md. load_site reports each at the heading's line. A Files label inside the
// folder, data/x.txt in data, is fine.
TEST(docsite_a_section_folder_is_not_the_path_of_a_file) {
  TestRepo r;
  r.add("docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n"
                       "## Style `site.css`\n\n"
                       "## Stamp `.docsite`\n\n"
                       "## Guide `guide`\n\n"
                       "## Scripts `Site.JS/more`\n\n"
                       "## Home again `index.html`\n\n"
                       "## Deeper `notes/sub`\n\n"
                       "## Data `data`\n\n"
                       "## Files\n\n"
                       "- [guide](data.txt)\n"
                       "- [Notes](data.txt)\n"
                       "- [data/x.txt](data.txt)\n\n"
                       "## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md", "# Home\n");
  r.add("docs/data.txt", "data\n");
  Site s;
  EXPECT(!load_site(s));
  EXPECT_EQ(s.log.text.str(), "docs/nav.md(5): section folder 'site.css': the site's own site.css has that path\n"
                              "docs/nav.md(7): section folder '.docsite': the site's own .docsite has that path\n"
                              "docs/nav.md(9): section folder 'guide': the Files label 'guide' has that path\n"
                              "docs/nav.md(11): section folder 'Site.JS/more': the site's own site.js has the path of its "
                              "folder\n"
                              "docs/nav.md(13): section folder 'index.html': the page docs/README.md has that path\n"
                              "docs/nav.md(15): section folder 'notes/sub': the Files label 'Notes' has the path of its "
                              "folder\n");
}

// A Files label and a page or an earlier label cannot be a file and a folder of one name, in any case (#392 review 2):
// the labels a and a/b.txt passed load_site, and the run stopped at the write of a/b.txt with a message that named the
// site's folder and not docs/nav.md. load_site reports the later label's line and names the other path. The API page
// api/base/a.html needs the folder api/base. A label at a section folder keeps its one report at the heading.
TEST(docsite_a_files_label_and_another_path_are_not_a_file_and_a_folder) {
  struct Pair {
    Str first, second;  // the two labels, in nav.md order
    Str log;
  };
  static constexpr Pair kPairs[] = {
    {"a", "a/b.txt", "docs/nav.md(16): 'a/b.txt': the Files label 'a' has the path of its folder\n"},
    {"a/b.txt", "a", "docs/nav.md(16): 'a': the Files label 'a/b.txt' needs a folder with that path\n"},
    {"x.txt", "index.html/x.txt", "docs/nav.md(16): 'index.html/x.txt': the page docs/README.md has the path of its folder\n"},
    {"A", "a/b.txt", "docs/nav.md(16): 'a/b.txt': the Files label 'A' has the path of its folder\n"},
    {"x.txt", "api/base", "docs/nav.md(16): 'api/base': the page src/base/a.h needs a folder with that path\n"},
    {"x.txt", "guide", "docs/nav.md(5): section folder 'guide': the Files label 'guide' has that path\n"},
  };
  for (const Pair& p : kPairs) {
    String nav("# Site map\n\n- [Home](README.md)\n\n## Guide `guide`\n\n- [Gallery](guide/gallery.md)\n\n"
               "## API reference `api`\n\n- [API](../consumer-api.json)\n\n## Files\n\n");
    nav.appendf("- [%.*s](data.txt)\n- [%.*s](data.txt)\n", (int)p.first.len(), p.first.ptr, (int)p.second.len(), p.second.ptr);
    nav.append("\n## Not on the site\n\n- [nav.md](nav.md): this file.\n- [reference.md](guide/reference.md): the catalog.\n");
    TestRepo r;
    r.add("docs/nav.md", nav.str());
    r.add("docs/README.md", "# Home\n");
    r.add("docs/guide/gallery.md", "# Gallery\n");
    r.add("docs/guide/reference.md", "# Reference\n\n## Values\n\n- [`base/a.h`](../api/base/a.md): A header.\n");
    r.add("docs/data.txt", "data\n");
    r.add("consumer-api.json", "{\"headers\": [{\"header\": \"base/a.h\", \"symbols\": []}]}\n");
    r.add("src/base/a.h", "// A header.\n");
    Site s;
    EXPECT(!load_site(s));
    EXPECT_EQ(s.log.text.str(), p.log);
  }
}

TEST(docsite_links_map_to_site_addresses_or_fail_with_their_line) {
  TestRepo r;
  r.add("docs/nav.md",
        "# Site map\n\n- [Home](README.md)\n\n## Concepts `concepts`\n\nHow it works.\n\n"
        "- [Gallery](guide/gallery.md)\n- [Recipes](guide/recipes.md)\n\n## Files\n\n- [llms.txt](../llms.txt)\n\n"
        "## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md", "# Home\n");
  r.add("docs/guide/gallery.md", "# Gallery\n\n## Styling\n");
  r.add("docs/guide/recipes.md", "# Recipes\n\n## Usage\n");
  r.add("llms.txt", "one\n");
  r.add("CONTRIBUTING.md", "# Contributing\n");
  r.add("src/ui/theme.h", "a\nb\nc\n");
  Site s;
  s.commit = kCommit;
  REQUIRE(load_site(s));
  for (Page& p : s.pages) scan_page(s, p);
  REQUIRE_EQ(s.log.text.str(), "");
  Ctx c;
  c.site = &s;
  c.page = &s.pages[2];
  REQUIRE_EQ(c.page->url.str(), "concepts/recipes.html");
  c.root.append("../");

  struct Mapped {
    Str dest, href;
  };
  static constexpr Mapped kMapped[] = {
    {"gallery.md#styling", "../concepts/gallery.html#styling"},
    {"#usage", "#usage"},
    {"../README.md", "../index.html"},
    {"recipes.md", "#top"},
    {"#top", "#top"},
    {"gallery.md#top", "../concepts/gallery.html#top"},
    {"../../llms.txt", "../llms.txt"},
    {"https://example.com/a?b#c", "https://example.com/a?b#c"},
    {"HTTP://host.invalid/", "HTTP://host.invalid/"},
    {"MailTo:someone@host.invalid", "MailTo:someone@host.invalid"},
    {"../../CONTRIBUTING.md#setup",
     "https://github.com/megashrieks/inkwell/blob/0123456789abcdef0123456789abcdef01234567/CONTRIBUTING.md#setup"},
    {"../../src/ui/theme.h#L2-L3",
     "https://github.com/megashrieks/inkwell/blob/0123456789abcdef0123456789abcdef01234567/src/ui/theme.h#L2-L3"},
    {"../../src/ui", "https://github.com/megashrieks/inkwell/tree/0123456789abcdef0123456789abcdef01234567/src/ui"},
  };
  String href;
  for (const Mapped& m : kMapped) {
    bool ok = map_link(c, m.dest, 7, href);
    EXPECTF(ok && href.str() == m.href, "%.*s gave %s", (int)m.dest.len(), m.dest.ptr, href.c_str());
  }
  EXPECT_EQ(s.log.text.str(), "");

  struct Failed {
    Str dest, error;
  };
  static constexpr Failed kFailed[] = {
    {"gallery.md#styling-with-utility-class",
     "docs/guide/recipes.md(11): gallery.md#styling-with-utility-class: docs/guide/gallery.md has no heading with that id\n"},
    {"#nope", "docs/guide/recipes.md(11): #nope: no heading on this page has that id\n"},
    {"missing.md", "docs/guide/recipes.md(11): missing.md: no such file (docs/guide/missing.md)\n"},
    {"../../src/ui/theme.h#L4", "docs/guide/recipes.md(11): ../../src/ui/theme.h#L4: src/ui/theme.h has 3 lines\n"},
    {"../../src/ui/theme.h#L3-L2",
     "docs/guide/recipes.md(11): ../../src/ui/theme.h#L3-L2: a fragment on a repository file names its lines:"
     " #L12 or #L12-L40\n"},
    {"../../../outside.md", "docs/guide/recipes.md(11): ../../../outside.md leaves the repository\n"},
    {"ftp://example.com", "docs/guide/recipes.md(11): ftp://example.com: links use http, https, mailto or a repository path\n"},
    {"HTTPS:host.invalid", "docs/guide/recipes.md(11): HTTPS:host.invalid: links use http, https, mailto or a repository path\n"},
    {"", "docs/guide/recipes.md(11): an empty link\n"},
  };
  for (const Failed& f : kFailed) {
    s.log = {};
    EXPECTF(!map_link(c, f.dest, 11, href), "%.*s gave %s", (int)f.dest.len(), f.dest.ptr, href.c_str());
    EXPECT_EQ(s.log.text.str(), f.error);
  }
}

// A site of one page, Home: docs/README.md.
static constexpr Str kHomeNav = "# Site map\n\n- [Home](README.md)\n\n## Not on the site\n\n- [nav.md](nav.md): this file.\n";

TEST(docsite_fence_words_read_or_fail_with_the_fence_line) {
  struct Read {
    Str info;
    bool body, continues;
    Str file, mark, mistake;
  };
  static constexpr Read kRead[] = {
    {"cpp", false, false, "", "", ""},
    {"c++ body mark=2", true, false, "", "2", ""},
    {"cpp continues mark=1,3-5", false, true, "", "1,3-5", ""},
    {"cpp file=main.cpp mark=10-12", false, false, "main.cpp", "10-12", ""},
    {"cpp  mistake=\"no member named 'Primary'\"  body ", true, false, "", "", "no member named 'Primary'"},
  };
  for (const Read& r : kRead) {
    Log log;
    FenceInfo f;
    bool ok = parse_fence_info(log, "docs/a.md", 4, r.info, f);
    EXPECTF(ok && !log.text.len(), "%.*s: %s", (int)r.info.len(), r.info.ptr, log.text.c_str());
    EXPECT(f.lang == syntax::Lang::Cpp && f.body == r.body && f.continues == r.continues);
    EXPECT_EQ(f.file, r.file);
    EXPECT_EQ(f.mark, r.mark);
    EXPECT_EQ(f.mistake, r.mistake);
  }

  struct Failed {
    Str info, errors;
  };
  static constexpr Failed kFailed[] = {
    {"sh body", "docs/a.md(4): only C++ fences take words after the language: body\n"},
    {"cpp boyd mark=1",
     "docs/a.md(4): 'boyd' is not a fence word: the words are body, continues, file=, mark=, mistake=, preview=, shots=, alt="
     ", size=, width= and screen\n"},
    {"cpp body body", "docs/a.md(4): body is given twice\n"},
    {"cpp body=yes", "docs/a.md(4): body takes no value\n"},
    {"cpp mark", "docs/a.md(4): mark= takes a value: mark=1,3-5\n"},
    {"cpp mistake=\"\"", "docs/a.md(4): mistake= takes a value: mistake=\"no member named\"\n"},
    {"cpp mistake=\"no member", "docs/a.md(4): mistake=\"no member: the quote is not closed\n"},
    {"cpp mistake=\"no\"member", "docs/a.md(4): mistake=\"no\"member: a space follows the closing quote\n"},
    {"cpp mistake=\"  \"", "docs/a.md(4): mistake= takes a value: mistake=\"no member named\"\n"},
    {"cpp mistake=no\"member",
     "docs/a.md(4): mistake=no\"member: a quote goes around a whole value, never inside one: alt=\"A badge labeled New\"\n"},
    {"cpp mark=3-1", "docs/a.md(4): mark=3-1: a mark lists lines and ranges of lines: mark=1,3-5\n"},
    {"cpp mark=1,,2", "docs/a.md(4): mark=1,,2: a mark lists lines and ranges of lines: mark=1,3-5\n"},
    {"cpp file=main.c", "docs/a.md(4): file=main.c: a program's file is a name that ends in .cpp: file=main.cpp\n"},
    {"cpp file=../main.cpp", "docs/a.md(4): file=../main.cpp: a program's file is a name that ends in .cpp: file=main.cpp\n"},
    {"cpp mistake=x continues", "docs/a.md(4): a mistake= fence stands alone: it does not continue another fence\n"},
    {"cpp file=main.cpp body continues mistake=x",
     "docs/a.md(4): a file= fence is a whole program: it does not continue another fence\n"
     "docs/a.md(4): a file= fence is a whole program, not the statements of a function: drop body\n"
     "docs/a.md(4): a file= fence is a program that compiles: it is not a mistake= fence\n"
     "docs/a.md(4): a mistake= fence stands alone: it does not continue another fence\n"},
  };
  for (const Failed& f : kFailed) {
    Log log;
    FenceInfo info;
    EXPECTF(!parse_fence_info(log, "docs/a.md", 4, f.info, info), "%.*s passed", (int)f.info.len(), f.info.ptr);
    EXPECT_EQ(log.text.str(), f.errors);
  }
}

TEST(docsite_fence_image_words_read_or_fail_with_the_fence_line) {
  struct Read {
    Str info, preview, shots, alt;
    u32 width, height, box;
    bool screen;
  };
  static constexpr Read kRead[] = {
    {"cpp preview=Variants alt=\"The six variants\"", "Variants", "", "The six variants", 960, 320, 0, false},
    {"cpp shots=\"Rest=Freq, Keyboard focus=Freq focus=#freq-week\" alt=\"A radio group\" size=1200x800", "",
     "Rest=Freq, Keyboard focus=Freq focus=#freq-week", "A radio group", 1200, 800, 0, false},
    {"cpp body preview=Example alt=x size=2048x2048", "Example", "", "x", 2048, 2048, 0, false},
    // A box for a function that sizes itself in percent; with its margin it fits the screen.
    {"cpp preview=Bar alt=x width=480", "Bar", "", "x", 960, 320, 480, false},
    {"cpp preview=Bar alt=x width=376 size=400x200", "Bar", "", "x", 400, 200, 376, false},
    // A dialog opens over the page, outside the function's frame: the images are the whole screen.
    {"cpp shots=\"Open=Delete open=role=button:Delete\" alt=x screen size=640x360", "", "Open=Delete open=role=button:Delete",
     "x", 640, 360, 0, true},
  };
  for (const Read& r : kRead) {
    Log log;
    FenceInfo f;
    bool ok = parse_fence_info(log, "docs/a.md", 4, r.info, f);
    EXPECTF(ok && !log.text.len(), "%.*s: %s", (int)r.info.len(), r.info.ptr, log.text.c_str());
    EXPECT_EQ(f.preview, r.preview);
    EXPECT_EQ(f.shots, r.shots);
    EXPECT_EQ(f.alt, r.alt);
    EXPECT(f.width == r.width && f.height == r.height);
    EXPECT_EQ(f.box_width, r.box);
    EXPECT(f.screen == r.screen);
  }

  struct Failed {
    Str info, errors;
  };
  static constexpr Failed kFailed[] = {
    {"cpp preview=A shots=\"Rest=A\" alt=x",
     "docs/a.md(4): a fence has preview= or shots=, not both: a preview is one image, shots are several\n"},
    {"cpp mistake=x preview=A alt=x", "docs/a.md(4): a mistake= fence does not compile, so nothing renders it: drop preview=\n"},
    {"cpp shots=\"Rest=A\"",
     "docs/a.md(4): shots= needs alt=, the text that describes its images: alt=\"The six button variants in a row\"\n"},
    {"cpp alt=x size=10x10",
     "docs/a.md(4): alt= describes the images of preview= or shots=, and the fence has neither\n"
     "docs/a.md(4): size= is the screen of the images of preview= or shots=, and the fence has neither\n"},
    {"cpp preview=\"A hover=b\" alt=x",
     "docs/a.md(4): preview=A hover=b: a preview names a function, Node* Fn(), without a state: preview=Variants\n"},
    {"cpp shots=\"Rest=A, e, =A, Two=2A, Dash=A-b, Tap=A tap=b, Hover=A hover=\" alt=x",
     "docs/a.md(4): shots=: 'e' is not a shot: a shot is a label, '=' and a function, Node* Fn(), then a state if any:"
     " Hover=SaveDraft hover=save\n"
     "docs/a.md(4): shots=: '=A' is not a shot: a shot is a label, '=' and a function, Node* Fn(), then a state if any:"
     " Hover=SaveDraft hover=save\n"
     "docs/a.md(4): shots=: 'Two=2A' is not a shot: a shot is a label, '=' and a function, Node* Fn(), then a state if"
     " any: Hover=SaveDraft hover=save\n"
     "docs/a.md(4): shots=: 'Dash=A-b' is not a shot: a shot is a label, '=' and a function, Node* Fn(), then a state"
     " if any: Hover=SaveDraft hover=save\n"
     "docs/a.md(4): shots=: 'Tap=A tap=b': the state is hover=, focus=, open=, right-click=, select= or drag=, and a"
     " selector\n"
     "docs/a.md(4): shots=: 'Hover=A hover=': the state is hover=, focus=, open=, right-click=, select= or drag=, and a"
     " selector\n"},
    {"cpp preview=A alt=x size=1200",
     "docs/a.md(4): size=1200: a size is the width x the height, at most 8192 each and 4194304 pixels in all: size=1200x800\n"},
    {"cpp preview=A alt=x size=0x10",
     "docs/a.md(4): size=0x10: a size is the width x the height, at most 8192 each and 4194304 pixels in all: size=1200x800\n"},
    {"cpp preview=A alt=x size=8193x10",
     "docs/a.md(4): size=8193x10: a size is the width x the height, at most 8192 each and 4194304 pixels in all:"
     " size=1200x800\n"},
    {"cpp preview=A alt=x size=2049x2048",
     "docs/a.md(4): size=2049x2048: a size is the width x the height, at most 8192 each and 4194304 pixels in all:"
     " size=1200x800\n"},
    {"cpp alt=x width=480",
     "docs/a.md(4): alt= describes the images of preview= or shots=, and the fence has neither\n"
     "docs/a.md(4): width= is the box the function of preview= or shots= renders in, and the fence has neither\n"},
    {"cpp preview=A alt=x width=0",
     "docs/a.md(4): width=0: the box is a number of pixels that fits the screen with a margin of 12 on each side, at most"
     " 936 here: width=480\n"},
    {"cpp preview=A alt=x size=400x200 width=377",
     "docs/a.md(4): width=377: the box is a number of pixels that fits the screen with a margin of 12 on each side, at most"
     " 376 here: width=480\n"},
    {"cpp screen", "docs/a.md(4): screen shows the images of preview= or shots= whole, and the fence has neither\n"},
    {"cpp preview=A alt=x screen=yes", "docs/a.md(4): screen takes no value\n"},
  };
  for (const Failed& f : kFailed) {
    Log log;
    FenceInfo info;
    EXPECTF(!parse_fence_info(log, "docs/a.md", 4, f.info, info), "%.*s passed", (int)f.info.len(), f.info.ptr);
    EXPECT_EQ(log.text.str(), f.errors);
  }
}

TEST(docsite_fences_join_their_chains_and_fit_their_marks) {
  TestRepo r;
  r.add("docs/nav.md", kHomeNav);
  r.add("docs/README.md",
        "# Home\n\n"
        "```cpp continues\nint a;\n```\n"                    // line 3
        "```cpp\nint b;\n```\n"                              // 6
        "```cpp continues mark=2\nint c;\nint d;\n```\n"     // 9
        "```cpp mistake=x\nint e;\n```\n"                    // 13
        "```cpp continues\nint f;\n```\n"                    // 16
        "```cpp file=main.cpp\nint main() {}\n```\n"         // 19
        "```cpp continues mark=1-2\nint g;\n```\n"           // 22
        "```sh\nls\n```\n");
  Site s;
  REQUIRE(load_site(s));
  Page& p = s.pages[0];
  scan_page(s, p);
  EXPECT_EQ(s.log.text.str(),
            "docs/README.md(3): continues joins the C++ fence above it, and there is none\n"
            "docs/README.md(16): continues joins the C++ fence above it, and that one stands alone: it has mistake=\n"
            "docs/README.md(22): continues joins the C++ fence above it, and that one stands alone: it has file=\n"
            "docs/README.md(22): mark=1-2: the fence has 1 line\n");
  static constexpr u32 kChains[] = {1, 2, 2, 4, 5, 6, 7};
  REQUIRE_EQ(p.fences.len, IW_COUNT(kChains));
  for (u32 i = 0; i < p.fences.len; i++) EXPECT_EQ(p.fences[i].chain, kChains[i]);
  EXPECT_EQ(p.fences[2].line, 9);
  EXPECT_EQ(p.fences[2].lines, 2);
  EXPECT_EQ(p.fences[2].code, "int c;\nint d;");
}

// An image is a file named after its function (preview=) or its heading and label (shots=), so a
// name is used once on a page.
TEST(docsite_images_take_their_names_once_on_a_page) {
  struct Kebab {
    Str in, out;
  };
  static constexpr Kebab kKebab[] = {
    {"SaveDraft", "save-draft"},   {"HTMLParser", "html-parser"}, {"Keyboard focus", "keyboard-focus"},
    {"focus2Ring", "focus2-ring"}, {" --A__b ", "a-b"},           {"", "image"},
  };
  String name;
  for (const Kebab& k : kKebab) {
    kebab(name, k.in);
    EXPECTF(name.str() == k.out, "%.*s gave %s", (int)k.in.len(), k.in.ptr, name.c_str());
  }

  TestRepo r;
  r.add("docs/nav.md", kHomeNav);
  r.add("docs/README.md",
        "# Home\n\n## Address\n\n"
        "```cpp preview=Address alt=a\nNode* Address();\n```\n\n"                              // line 5
        "```cpp body preview=Example alt=b\nreturn div(\"\");\n```\n\n"                        // 9
        "## Events and focus\n\n"                                                              // 13
        "```cpp shots=\"Rest=Freq, Keyboard focus=Freq focus=#week\" alt=c\nint a;\n```\n\n"  // 15
        "```cpp shots=\"Rest=Freq, Two=Freq, two=Freq\" alt=d\nint b;\n```\n");               // 19
  Site s;
  REQUIRE(load_site(s));
  Page& p = s.pages[0];
  scan_page(s, p);
  EXPECT_EQ(s.log.text.str(),
            "docs/README.md(19): two images are named events-and-focus-rest, this fence's and the one at line 15:"
            " rename a function or a label\n"
            "docs/README.md(19): two images are named events-and-focus-two, this fence's and the one at line 19:"
            " rename a function or a label\n");
  REQUIRE_EQ(p.fences.len, 4);
  REQUIRE_EQ(p.fences[0].shots.len, 1);
  EXPECT_EQ(p.fences[0].shots[0].name.str(), "address");
  REQUIRE_EQ(p.fences[1].shots.len, 1);
  EXPECT_EQ(p.fences[1].shots[0].name.str(), "address-example");
  REQUIRE_EQ(p.fences[2].shots.len, 2);
  const Shot& focus = p.fences[2].shots[1];
  EXPECT_EQ(p.fences[2].shots[0].name.str(), "events-and-focus-rest");
  EXPECT_EQ(p.fences[2].shots[0].state, "");
  EXPECT_EQ(focus.label, "Keyboard focus");
  EXPECT_EQ(focus.fn, "Freq");
  EXPECT_EQ(focus.state, "focus=#week");
  String file;
  shot_file(p, focus, true, file);
  EXPECT_EQ(file.str(), "img/index/events-and-focus-keyboard-focus-dark.png");
}

// The key of the README's first image, docsite's part.
static u64 first_image_key(Str readme) {
  TestRepo r;
  r.add("docs/nav.md", kHomeNav);
  r.add("docs/README.md", readme);
  Site s;
  if (!load_site(s)) return 0;
  Page& p = s.pages[0];
  scan_page(s, p);
  for (const Fence& f : p.fences)
    if (f.shots.len) return shot_code_key(page_code_key(p), p, f, f.shots[0]);
  return 0;
}

// An image renders again when its code changes, not when its fence moves down the page.
TEST(docsite_image_keys_follow_the_code_not_its_lines) {
  const u64 base = first_image_key("# Home\n\n```cpp preview=V alt=x\nNode* V();\n```\n\n```cpp\nint other = 1;\n```\n");
  EXPECT(base != 0);
  // A paragraph above the fence, or another chain's code.
  static constexpr Str kSame[] = {
    "# Home\n\nA paragraph.\n\n```cpp preview=V alt=x\nNode* V();\n```\n\n```cpp\nint other = 1;\n```\n",
    "# Home\n\n```cpp preview=V alt=x\nNode* V();\n```\n\n```cpp\nint other = 2;\n```\n",
  };
  for (Str readme : kSame) EXPECTF(first_image_key(readme) == base, "%.*s", (int)readme.len(), readme.ptr);
  // The fence's code, a fence that continues it, the page's #include lines, the state, the size, the
  // function's box and the whole screen.
  static constexpr Str kChanged[] = {
    "# Home\n\n```cpp preview=V alt=x\nNode* V(void);\n```\n\n```cpp\nint other = 1;\n```\n",
    "# Home\n\n```cpp preview=V alt=x\nNode* V();\n```\n\n```cpp continues\nint other = 1;\n```\n",
    "# Home\n\n```cpp preview=V alt=x\nNode* V();\n```\n\n```cpp\n#include <stdio.h>\nint other = 1;\n```\n",
    "# Home\n\n```cpp shots=\"A=V hover=#a\" alt=x\nNode* V();\n```\n\n```cpp\nint other = 1;\n```\n",
    "# Home\n\n```cpp preview=V alt=x size=400x200\nNode* V();\n```\n\n```cpp\nint other = 1;\n```\n",
    "# Home\n\n```cpp preview=V alt=x width=400\nNode* V();\n```\n\n```cpp\nint other = 1;\n```\n",
    "# Home\n\n```cpp preview=V alt=x screen\nNode* V();\n```\n\n```cpp\nint other = 1;\n```\n",
  };
  for (Str readme : kChanged) {
    u64 k = first_image_key(readme);
    EXPECTF(k && k != base, "%.*s", (int)readme.len(), readme.ptr);
  }
  // A #define in another chain, and a line a '\' joins to it: the unit holds every chain, and a macro
  // ignores namespaces.
  static constexpr Str kDefines[][2] = {
      {"# Home\n\n```cpp\n#define PAD 8\n```\n\n```cpp preview=V alt=x\nNode* V();\n```\n",
       "# Home\n\n```cpp\n#define PAD 16\n```\n\n```cpp preview=V alt=x\nNode* V();\n```\n"},
      {"# Home\n\n```cpp\n#define PAD \\\n  8\n```\n\n```cpp preview=V alt=x\nNode* V();\n```\n",
       "# Home\n\n```cpp\n#define PAD \\\n  16\n```\n\n```cpp preview=V alt=x\nNode* V();\n```\n"},
  };
  for (const auto& pair : kDefines) {
    u64 a = first_image_key(pair[0]), b = first_image_key(pair[1]);
    EXPECTF(a && b && a != b, "%.*s", (int)pair[1].len(), pair[1].ptr);
  }
}

TEST(docsite_plan_writes_units_programs_mistakes_and_jobs_when_they_change) {
  TestRepo r;
  r.add("docs/nav.md",
        "# Site map\n\n- [Home](README.md)\n\n## Concepts `concepts`\n\nHow it works.\n\n- [Gallery](guide/gallery.md)\n\n"
        "## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md", "# Home\n\n```sh\nls\n```\n");
  r.add("docs/guide/gallery.md",
        "# Gallery\n\n"
        "```cpp body\nreturn div(\"p-4\");\n```\n\n"                                     // line 3
        "```cpp continues\n#include <stdio.h>\nint x = 1;\n```\n\n"                      // 7
        "```cpp file=main.cpp\nint main() { return 0; }\n```\n\n"                        // 12
        "```cpp mistake=\"no member\"\n#include <string.h>\nint y = Nope::z;\n```\n");  // 16
  Site s;
  REQUIRE(load_site(s));
  for (Page& p : s.pages) scan_page(s, p);
  REQUIRE_EQ(s.log.text.str(), "");
  s.api.push({}).path = "ui/ui.h";
  const BuildFlags flags = {"cc.exe", "D", "R", "L", "LF"};
  PlanCounts n;
  EXPECT(plan_site(s, "build/docs", flags, Str(), n));
  EXPECT_EQ(s.log.text.str(), "");
  EXPECT_EQ(n.units, 1);
  EXPECT_EQ(n.programs, 1);
  EXPECT_EQ(n.mistakes, 1);
  EXPECT_EQ(n.shots, 0);
  EXPECT_EQ(n.jobs, 6);
  EXPECT_EQ(n.written, 4);

  String text;
  REQUIRE(fs_read("build/docs/gen/pages/concepts.gallery.cpp", &text));
  EXPECT_EQ(text.str(), "// Generated by tools/docsite (docsite plan): the C++ fences of docs/guide/gallery.md. Do not edit.\n"
                        "#include \"ui/ui.h\"\n"
                        "#line 8 \"docs/guide/gallery.md\"\n"
                        "#include <stdio.h>\n"
                        "#line 6 \"build\\\\docs\\\\gen\\\\pages\\\\concepts.gallery.cpp\"\n"
                        "namespace f_concepts_gallery_1 {\n"
                        "using namespace iw;\nusing namespace iw::ui;\nusing namespace iw::ui::components;\n"
                        "#line 3 \"docs/guide/gallery.md\"\n"
                        "Node* Example() {\n"
                        "return div(\"p-4\");\n"
                        "}\n"
                        "#line 8 \"docs/guide/gallery.md\"\n"
                        "\n"
                        "int x = 1;\n"
                        "}\n"
                        "namespace f_concepts_gallery_3 {\n"
                        "using namespace iw;\nusing namespace iw::ui;\nusing namespace iw::ui::components;\n"
                        "#line 13 \"docs/guide/gallery.md\"\n"
                        "int main() { return 0; }\n"
                        "}\n");
  REQUIRE(fs_read("build/docs/gen/programs/concepts.gallery.3.cpp", &text));
  EXPECT_EQ(text.str(),
            "// Generated by tools/docsite (docsite plan): the program main.cpp of docs/guide/gallery.md. Do not edit.\n"
            "#line 13 \"docs/guide/gallery.md\"\n"
            "int main() { return 0; }\n");
  REQUIRE(fs_read("build/docs/gen/mistakes.cpp", &text));
  EXPECT_EQ(text.str(), "// Generated by tools/docsite (docsite plan): the mistake= fences of the pages, which must not compile."
                        " Do not edit.\n"
                        "#include \"ui/ui.h\"\n"
                        "#line 17 \"docs/guide/gallery.md\"\n"
                        "#include <string.h>\n"
                        "#line 6 \"build\\\\docs\\\\gen\\\\mistakes.cpp\"\n"
                        "namespace m_concepts_gallery_4 {\n"
                        "using namespace iw;\nusing namespace iw::ui;\nusing namespace iw::ui::components;\n"
                        "#line 17 \"docs/guide/gallery.md\"\n"
                        "\n"
                        "int y = Nope::z;\n"
                        "}\n");
  REQUIRE(fs_read("build/docs/jobs.txt", &text));
  EXPECT_EQ(text.str(),
            "debug.concepts.gallery||\"cc.exe\" D /c build\\docs\\gen\\pages\\concepts.gallery.cpp"
            " /Fobuild\\docs\\obj\\debug\\concepts.gallery.obj\n"
            "release.concepts.gallery||\"cc.exe\" R /c build\\docs\\gen\\pages\\concepts.gallery.cpp"
            " /Fobuild\\docs\\obj\\release\\concepts.gallery.obj\n"
            "inkwell||\"cc.exe\" D /c src\\inkwell.cpp /Fobuild\\docs\\inkwell.obj\n"
            "program.concepts.gallery.3||\"cc.exe\" D /c build\\docs\\gen\\programs\\concepts.gallery.3.cpp"
            " /Fobuild\\docs\\obj\\programs\\concepts.gallery.3.obj\n"
            "link.concepts.gallery.3||\"cc.exe\" L build\\docs\\obj\\programs\\concepts.gallery.3.obj build\\docs\\inkwell.obj"
            " /Febuild\\docs\\programs\\concepts.gallery.3.exe LF\n"
            "mistakes||cmd /c \"\"cc.exe\" D /Zs /clang:-ferror-limit=0 /clang:-fno-caret-diagnostics"
            " build\\docs\\gen\\mistakes.cpp > build\\docs\\mistakes.txt 2>&1 & exit /b 0\"\n");

  // Nothing changed: the runner finds every output up to date.
  EXPECT(plan_site(s, "build/docs", flags, Str(), n));
  EXPECT_EQ(n.jobs, 6);
  EXPECT_EQ(n.written, 0);
}

// A unit hoists the #include lines the page shows as code, each under the #line of its page line,
// and leaves their lines empty: one after spaces or after a "/*" in a string or a // comment, not
// one in a /* comment */ (#392 review 1, finding 4).
TEST(docsite_plan_hoists_the_include_lines_the_page_shows_as_code) {
  TestRepo r;
  r.add("docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md",
        "# Home\n\n"
        "```cpp\n"  // line 3
        "/*\n"  // 4
        "#include \"not_yet.h\"\n"  // 5
        "*/\n"  // 6
        "#  include <stdio.h>\n"  // 7
        "const char* kOpen = \"/*\";\n"  // 8
        "#include <string.h>  // strlen\n"  // 9
        "// a /* in a comment\n"  // 10
        "#include <wchar.h>\n"  // 11
        "```\n");
  Site s;
  REQUIRE(load_site(s));
  for (Page& p : s.pages) scan_page(s, p);
  REQUIRE_EQ(s.log.text.str(), "");
  PlanCounts n;
  EXPECT(plan_site(s, "build/docs", BuildFlags{"cc.exe", "D", "R", "L", "LF"}, Str(), n));
  String text;
  REQUIRE(fs_read("build/docs/gen/pages/index.cpp", &text));
  EXPECT_EQ(text.str(), "// Generated by tools/docsite (docsite plan): the C++ fences of docs/README.md. Do not edit.\n"
                        "#line 7 \"docs/README.md\"\n"
                        "#  include <stdio.h>\n"
                        "#line 9 \"docs/README.md\"\n"
                        "#include <string.h>  // strlen\n"
                        "#line 11 \"docs/README.md\"\n"
                        "#include <wchar.h>\n"
                        "#line 9 \"build\\\\docs\\\\gen\\\\pages\\\\index.cpp\"\n"
                        "namespace f_index_1 {\n"
                        "using namespace iw;\nusing namespace iw::ui;\nusing namespace iw::ui::components;\n"
                        "#line 4 \"docs/README.md\"\n"
                        "/*\n"
                        "#include \"not_yet.h\"\n"
                        "*/\n"
                        "\n"
                        "const char* kOpen = \"/*\";\n"
                        "\n"
                        "// a /* in a comment\n"
                        "\n"
                        "}\n");
}

// An #include inside an #if, #ifdef or #ifndef of the fence stays where the page has it: hoisted, the
// unit compiled "not_yet.h" though the page shows it under #if 0 (#392 review 2, L4). One after the
// #endif goes up again.
TEST(docsite_plan_leaves_an_include_inside_a_conditional_in_place) {
  TestRepo r;
  r.add("docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md",
        "# Home\n\n"
        "```cpp\n"  // line 3
        "#if 0\n"  // 4
        "#include \"not_yet.h\"\n"  // 5
        "#else\n"  // 6
        "#include <string.h>\n"  // 7
        "#endif\n"  // 8
        "#ifdef _WIN32\n"  // 9
        "#  ifndef NOMINMAX\n"  // 10
        "#  endif\n"  // 11
        "#include <wchar.h>\n"  // 12
        "#endif\n"  // 13
        "#include <stdio.h>\n"  // 14
        "```\n");
  Site s;
  REQUIRE(load_site(s));
  for (Page& p : s.pages) scan_page(s, p);
  REQUIRE_EQ(s.log.text.str(), "");
  PlanCounts n;
  EXPECT(plan_site(s, "build/docs", BuildFlags{"cc.exe", "D", "R", "L", "LF"}, Str(), n));
  String text;
  REQUIRE(fs_read("build/docs/gen/pages/index.cpp", &text));
  EXPECT_EQ(text.str(), "// Generated by tools/docsite (docsite plan): the C++ fences of docs/README.md. Do not edit.\n"
                        "#line 14 \"docs/README.md\"\n"
                        "#include <stdio.h>\n"
                        "#line 5 \"build\\\\docs\\\\gen\\\\pages\\\\index.cpp\"\n"
                        "namespace f_index_1 {\n"
                        "using namespace iw;\nusing namespace iw::ui;\nusing namespace iw::ui::components;\n"
                        "#line 4 \"docs/README.md\"\n"
                        "#if 0\n"
                        "#include \"not_yet.h\"\n"
                        "#else\n"
                        "#include <string.h>\n"
                        "#endif\n"
                        "#ifdef _WIN32\n"
                        "#  ifndef NOMINMAX\n"
                        "#  endif\n"
                        "#include <wchar.h>\n"
                        "#endif\n"
                        "\n"
                        "}\n");
}

TEST(docsite_plan_fails_on_two_pages_with_one_cpp_name) {
  TestRepo r;
  r.add("docs/nav.md",
        "# Site map\n\n- [Home](README.md)\n\n## Concepts `concepts`\n\nHow.\n\n- [A b](a.md)\n\n"
        "## More `concepts-a`\n\nMore.\n\n- [B](b.md)\n\n## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md", "# Home\n");
  r.add("docs/a.md", "# A b\n\n```cpp\nint a;\n```\n");
  r.add("docs/b.md", "# B\n\n```cpp\nint b;\n```\n");
  Site s;
  REQUIRE(load_site(s));
  for (Page& p : s.pages) scan_page(s, p);
  REQUIRE_EQ(s.log.text.str(), "");
  PlanCounts n;
  EXPECT(!plan_site(s, "build/docs", BuildFlags{"cc.exe", "D", "R", "L", "LF"}, Str(), n));
  EXPECT_EQ(s.log.text.str(), "docs/nav.md(15): docs/a.md and docs/b.md make one C++ name, concepts_a_b: rename a page\n");
}

// The images: the page's unit lists their functions, gen/shots.inc a row each, and docshot links
// with the units and renders them when the plan has a folder for them.
TEST(docsite_plan_writes_the_images_table_and_the_docshot_jobs) {
  TestRepo r;
  r.add("docs/nav.md",
        "# Site map\n\n- [Home](README.md)\n\n## Concepts `concepts`\n\nHow it works.\n\n- [Gallery](guide/gallery.md)\n\n"
        "## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md", "# Home\n");
  r.add("docs/guide/gallery.md",
        "# Gallery\n\n"
        "```cpp preview=Variants alt=\"Two buttons\" width=300\nNode* Variants() { return div(\"p-4\"); }\n```\n\n"  // 3
        "## Focus\n\n"
        "```cpp continues shots=\"Rest=Variants, Ring=Variants focus=#ok\" alt=\"A button\" size=400x200 screen\n"  // 9
        "int y = 2;\n```\n");
  Site s;
  REQUIRE(load_site(s));
  for (Page& p : s.pages) scan_page(s, p);
  REQUIRE_EQ(s.log.text.str(), "");
  const BuildFlags flags = {"cc.exe", "D", "R", "L", "LF"};
  PlanCounts n;
  EXPECT(plan_site(s, "build/docs", flags, "build/site/img", n));
  EXPECT_EQ(s.log.text.str(), "");
  EXPECT_EQ(n.units, 1);
  EXPECT_EQ(n.shots, 3);
  EXPECT_EQ(n.jobs, 6);
  EXPECT_EQ(n.written, 3);

  String text;
  REQUIRE(fs_read("build/docs/gen/pages/concepts.gallery.cpp", &text));
  EXPECT_EQ(text.str(),
            "// Generated by tools/docsite (docsite plan): the C++ fences of docs/guide/gallery.md. Do not edit.\n"
            "namespace f_concepts_gallery_1 {\n"
            "using namespace iw;\nusing namespace iw::ui;\nusing namespace iw::ui::components;\n"
            "#line 4 \"docs/guide/gallery.md\"\n"
            "Node* Variants() { return div(\"p-4\"); }\n"
            "#line 10 \"docs/guide/gallery.md\"\n"
            "int y = 2;\n"
            "}\n"
            "#line 3 \"docs/guide/gallery.md\"\n"
            "static_assert(__is_convertible(decltype(f_concepts_gallery_1::Variants()),"
            " const iw::ui::Node*), \"docs/guide/gallery.md: Variants() is pictured, so it must return Node* or const"
            " Node*\");\n"
            "#line 9 \"docs/guide/gallery.md\"\n"
            "static_assert(__is_convertible(decltype(f_concepts_gallery_1::Variants()),"
            " const iw::ui::Node*), \"docs/guide/gallery.md: Variants() is pictured, so it must return Node* or const"
            " Node*\");\n"
            "#line 9 \"docs/guide/gallery.md\"\n"
            "static_assert(__is_convertible(decltype(f_concepts_gallery_1::Variants()),"
            " const iw::ui::Node*), \"docs/guide/gallery.md: Variants() is pictured, so it must return Node* or const"
            " Node*\");\n"
            "extern const iw::ui::Node* (*const docshot_concepts_gallery[])();\n"
            "const iw::ui::Node* (*const docshot_concepts_gallery[])() = {\n"
            "#line 3 \"docs/guide/gallery.md\"\n"
            "  []() -> const iw::ui::Node* { return f_concepts_gallery_1::Variants(); },\n"
            "#line 9 \"docs/guide/gallery.md\"\n"
            "  []() -> const iw::ui::Node* { return f_concepts_gallery_1::Variants(); },\n"
            "#line 9 \"docs/guide/gallery.md\"\n"
            "  []() -> const iw::ui::Node* { return f_concepts_gallery_1::Variants(); },\n"
            "};\n");
  const Page& p = s.pages[1];
  String want(Str("// Generated by tools/docsite (docsite plan): the images of the pages' fences, which\n"
                  "// tools/docsite/docshot.cpp renders. Do not edit.\n"
                  "extern const iw::ui::Node* (*const docshot_concepts_gallery[])();\n"
                  "static constexpr const char* kLibraryDeps = \"build/docs/jobs/inkwell.obj.deps\";\n"
                  "static constexpr const char* kDocshotDeps = \"build/docs/jobs/obj_docshot.obj.deps\";\n"
                  "static const ShotRow kRows[] = {\n"));
  struct Row {
    Str file, state;
    u32 fence, shot, size, box;
    bool screen;
  };
  static constexpr Row kRows[] = {
    {"concepts/gallery/variants", "", 0, 0, 0, 300, false},
    {"concepts/gallery/focus-rest", "", 1, 0, 1, 0, true},
    {"concepts/gallery/focus-ring", "focus=#ok", 1, 1, 1, 0, true},
  };
  for (u32 i = 0; i < IW_COUNT(kRows); i++) {
    const Row& w = kRows[i];
    const Fence& f = p.fences[w.fence];
    want.appendf("  {\"%.*s\", docshot_concepts_gallery, %u, \"%.*s\", %s, %u, %s, 0x%016llxull,"
                 " \"build/docs/jobs/obj_debug_concepts.gallery.obj.deps\", \"docs/guide/gallery.md\", %u},\n",
                 (int)w.file.len(), w.file.ptr, i, (int)w.state.len(), w.state.ptr, w.size ? "400, 200" : "960, 320", w.box,
                 w.screen ? "true" : "false", (unsigned long long)shot_code_key(page_code_key(p), p, f, f.shots[w.shot]), f.line);
  }
  want.append("};\n");
  REQUIRE(fs_read("build/docs/gen/shots.inc", &text));
  EXPECT_EQ(text.str(), want.str());
  REQUIRE(fs_read("build/docs/jobs.txt", &text));
  EXPECT_EQ(text.str(),
            "debug.concepts.gallery||\"cc.exe\" D /c build\\docs\\gen\\pages\\concepts.gallery.cpp"
            " /Fobuild\\docs\\obj\\debug\\concepts.gallery.obj\n"
            "release.concepts.gallery||\"cc.exe\" R /c build\\docs\\gen\\pages\\concepts.gallery.cpp"
            " /Fobuild\\docs\\obj\\release\\concepts.gallery.obj\n"
            "inkwell||\"cc.exe\" D /c src\\inkwell.cpp /Fobuild\\docs\\inkwell.obj\n"
            "docshot||\"cc.exe\" D /c tools\\docsite\\docshot.cpp /Fobuild\\docs\\obj\\docshot.obj\n"
            "link.docshot||\"cc.exe\" L build\\docs\\obj\\docshot.obj build\\docs\\obj\\debug\\concepts.gallery.obj"
            " build\\docs\\inkwell.obj /Febuild\\docs\\docshot.exe LF\n"
            "images|link.docshot|build\\docs\\docshot.exe build\\site\\img\n");

  // No folder for the images (build.bat docs noimages): docshot is built, not run.
  EXPECT(plan_site(s, "build/docs", flags, Str(), n));
  EXPECT_EQ(n.jobs, 5);
  EXPECT_EQ(n.written, 1);
  REQUIRE(fs_read("build/docs/jobs.txt", &text));
  EXPECT(find(text.str(), "images|") < 0);
}

// The compiler's output for gen/mistakes.cpp: an error belongs to the mistake fence holding its line
// or the line of one of its notes; any other error fails, as does a fence without its error.
TEST(docsite_mistakes_take_the_errors_in_their_lines_or_fail) {
  TestRepo r;
  r.add("docs/nav.md", kHomeNav);
  r.add("docs/README.md",
        "# Home\n\n"
        "```cpp mistake=\"no member named\"\nint a = Nope::x;\n```\n\n"  // line 3
        "```cpp mistake=\"cannot convert\"\nStr s = f(5);\n```\n\n"     // 7
        "```cpp mistake=\"expected\"\nint b = 1;\n```\n");              // 11
  Site s;
  REQUIRE(load_site(s));
  Page& p = s.pages[0];
  scan_page(s, p);
  REQUIRE_EQ(s.log.text.str(), "");
  EXPECT(!match_mistakes(s, "build/docs/mistakes.txt",
                         "clang-cl: error: no such file or directory: 'x.cpp'\r\n"
                         "In file included from build\\docs\\gen\\mistakes.cpp:2:\r\n"
                         "docs\\README.md(4,9): error: no member named 'x' in namespace 'Nope'\r\n"
                         "docs/README.md(4,1): note: expanded from here\r\n"
                         "src\\ui\\ui.h(10,3): error: no viable conversion from 'int' to 'Str'\r\n"
                         "docs/README.md(8,9): note: in instantiation of 'f' requested here\r\n"
                         "docs/README.md(20,1): error: unknown type name 'Foo'\r\n"
                         "the compiler's own words\r\n"
                         "3 errors generated.\r\n"));
  EXPECT_EQ(s.log.text.str(),
            "build/docs/mistakes.txt(1): clang-cl: error: no such file or directory: 'x.cpp'\n"
            "build/docs/mistakes.txt(8): the compiler wrote what docsite does not read: the compiler's own words\n"
            "docs/README.md(20): an error outside the mistake fences: unknown type name 'Foo'\n"
            "docs/README.md(7): mistake=\"cannot convert\": no error contains the text; the compiler says: "
            "no viable conversion from 'int' to 'Str'\n"
            "docs/README.md(11): mistake=\"expected\": the fence compiles without errors\n");
  REQUIRE_EQ(p.fences.len, 3);
  REQUIRE_EQ(p.fences[0].diags.len, 1);
  EXPECT_EQ(p.fences[0].diags[0].str(), "docs/README.md(4,9): error: no member named 'x' in namespace 'Nope'");
  REQUIRE_EQ(p.fences[1].diags.len, 1);
  EXPECT_EQ(p.fences[1].diags[0].str(), "src/ui/ui.h(10,3): error: no viable conversion from 'int' to 'Str'");
  EXPECT_EQ(p.fences[2].diags.len, 0);
}

TEST(docsite_fences_show_their_marked_lines_file_and_errors) {
  String code;
  DomWriter cw{&code};
  // The comment's span crosses a line feed: only its first line is marked.
  write_code_text(cw, "/* one\ntwo */\nthree\nfour", syntax::Lang::Cpp, "1,3-4");
  EXPECT_EQ(code.str(),
            "<div class=\"code-body\"><div class=\"code-gutter\" aria-hidden=\"true\">1\n2\n3\n4</div>"
            "<pre><code><span class=\"mark\"><span class=\"c\">/* one</span></span>\n<span class=\"c\">two */</span>\n"
            "<span class=\"mark\">three</span>\n<span class=\"mark\">four</span></code></pre></div>");

  // A single fence-closing line feed does not add a phantom line number, while an intentional
  // trailing blank line keeps its gutter entry.
  String trailing;
  DomWriter trailing_w{&trailing};
  write_code_text(trailing_w, "one\ntwo\n", syntax::Lang::Plain);
  EXPECT_EQ(trailing.str(),
            "<div class=\"code-body\"><div class=\"code-gutter\" aria-hidden=\"true\">1\n2</div>"
            "<pre><code>one\ntwo\n</code></pre></div>");
  String blank_tail;
  DomWriter blank_tail_w{&blank_tail};
  write_code_text(blank_tail_w, "one\n\n", syntax::Lang::Plain);
  EXPECT_EQ(blank_tail.str(),
            "<div class=\"code-body\"><div class=\"code-gutter\" aria-hidden=\"true\">1\n2</div>"
            "<pre><code>one\n\n</code></pre></div>");

  // Non-C++ fences map through syntax::lang_from_name and emit highlighted spans.
  EXPECT_EQ(fence_lang("powershell"), syntax::Lang::Shell);
  EXPECT_EQ(fence_lang("sh"), syntax::Lang::Shell);
  EXPECT_EQ(fence_lang("json"), syntax::Lang::Json);
  EXPECT_EQ(fence_lang("python"), syntax::Lang::Python);
  String ps;
  DomWriter pw{&ps};
  write_code_text(pw, ".\\build.bat --fast $env:CI", fence_lang("powershell"), "");
  EXPECTF(find(ps.str(), "<span class=\"e\">.\\build.bat</span>") >= 0 &&
            find(ps.str(), "<span class=\"a\">--fast</span>") >= 0 &&
            find(ps.str(), "<span class=\"v\">$env:CI</span>") >= 0,
          "%s", ps.c_str());

  TestRepo r;
  r.add("docs/nav.md", kHomeNav);
  r.add("docs/README.md", "# Home\n\n```cpp mistake=\"no member\"\nN::x;\n```\n\n```cpp file=main.cpp\nint main() {}\n```\n");
  Site s;
  REQUIRE(load_site(s));
  Page& p = s.pages[0];
  scan_page(s, p);
  REQUIRE_EQ(p.fences.len, 2);
  p.fences[0].diags.push(String("docs/README.md(4,4): error: no member named 'x' in namespace 'N'"));
  Ctx c;
  c.site = &s;
  c.page = &p;
  String bad, file;
  DomWriter bw{&bad}, fw{&file};
  write_fence(c, bw, p.fences[0]);
  write_fence(c, fw, p.fences[1]);
  EXPECTF(starts_with(bad.str(), "<div class=\"code bad\"><div class=\"code-bar\"><svg class=\"i\" aria-hidden=\"true\">"
                                 "<use href=\"#i-octagon-x\"></use></svg>Does not compile<button") &&
            ends_with(bad.str(), "</code></pre></div><p class=\"diag\">docs/README.md(4,4): <b>error:</b> "
                                 "no member named 'x' in namespace 'N'</p></div>"),
          "%s", bad.c_str());
  EXPECTF(find(file.str(), "<use href=\"#i-file-code\"></use></svg><span class=\"file\">main.cpp</span><button") >= 0, "%s",
          file.c_str());
}

// A fence with images shows them above its code: each in light and dark, the page showing the one of
// its mode, at half their pixels once docshot has rendered them.
TEST(docsite_fences_show_their_images_above_the_code) {
  TestRepo r;
  r.add("docs/nav.md", kHomeNav);
  r.add("docs/README.md",
        "# Home\n\n"
        "```cpp preview=Variants alt=\"Two buttons\"\nNode* Variants();\n```\n\n"  // line 3
        "```cpp continues shots=\"Rest=Variants, Focus=Variants focus=#ok\" alt=\"A button\"\nint y;\n```\n");
  // The signature and IHDR of an 800 x 400 PNG, and a file that is not a PNG.
  static constexpr char kPng[] = "\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR\0\0\x03\x20\0\0\x01\x90";
  r.add("site/img/index/variants-light.png", Str(kPng, sizeof kPng - 1));
  r.add("site/img/index/variants-dark.png", "not a PNG");
  Site s;
  REQUIRE(load_site(s));
  Page& p = s.pages[0];
  scan_page(s, p);
  REQUIRE_EQ(s.log.text.str(), "");
  REQUIRE_EQ(p.fences.len, 2);
  s.dir = "site";
  Ctx c;
  c.site = &s;
  c.page = &p;
  String preview, shots;
  DomWriter pw{&preview}, sw{&shots};
  write_fence(c, pw, p.fences[0]);
  write_fence(c, sw, p.fences[1]);
  EXPECTF(starts_with(preview.str(), "<div class=\"example\"><div class=\"stage\"><span class=\"stage-tag\"><svg class=\"i\""
                                     " aria-hidden=\"true\"><use href=\"#i-image\"></use></svg>Rendered by inkwell</span>"
                                     "<img class=\"shot-light\" src=\"img/index/variants-light.png\" width=\"400\""
                                     " height=\"200\" alt=\"Two buttons\"><img class=\"shot-dark\""
                                     " src=\"img/index/variants-dark.png\" alt=\"Two buttons\"></div><div class=\"code\">") &&
              ends_with(preview.str(), "</code></pre></div></div></div>"),
          "%s", preview.c_str());
  EXPECTF(starts_with(shots.str(), "<div class=\"example\"><div class=\"shots\"><figure><img class=\"shot-light\""
                                   " src=\"img/index/home-rest-light.png\" alt=\"A button\"><img class=\"shot-dark\""
                                   " src=\"img/index/home-rest-dark.png\" alt=\"A button\"><figcaption>Rest</figcaption>"
                                   "</figure><figure><img class=\"shot-light\" src=\"img/index/home-focus-light.png\""
                                   " alt=\"A button\"><img class=\"shot-dark\" src=\"img/index/home-focus-dark.png\""
                                   " alt=\"A button\"><figcaption>Focus</figcaption></figure></div><div class=\"code\">"),
          "%s", shots.c_str());
  EXPECT_EQ(s.log.text.str(),
            "site/img/index/variants-dark.png: the image of docs/README.md(3) is not a PNG: build.bat docs renders it again\n");
}

// The notes of ui/badge.h (badge_repo), a line each.
static constexpr Str kBadgeNotes[] = {
  "A badge is a small label next to another element. [Find](../../guide/reference.md) lists the other headers, and"
  " [a chip](chip.md) is a label that a reader removes.",
  "",
  "## BadgeProps",
  "",
  "`BadgeProps` holds the options of a [badge](#Badge), as [its example](badge.md#Badge.inc) shows.",
  "",
  "## Badge",
  "",
  "`Badge` draws its label in a pill.",
  "",
  "## Badge.inc alt=\"A badge labeled New\"",
  "",
  "The example draws a badge labeled New.",
  "",
  "## badge_count",
  "",
  "`badge_count` gives the number of characters in a label.",
  "",
  "## count.cpp",
  "",
  "The example counts the characters of New.",
};

// The notes of ui/badge.h with their line at (from 1) made text, which may hold more lines; when at is 0, as they are.
static void badge_notes(String& out, u32 at = 0, Str text = Str()) {
  out.clear();
  for (u32 i = 0; i < IW_COUNT(kBadgeNotes); i++) {
    out.append(i + 1 == at ? text : kBadgeNotes[i]);
    out.append('\n');
  }
}

// An API reference of two headers. ui/badge.h has the notes: BadgeProps and Badge share Badge.inc, whose
// example() draws a badge, and badge_count's count.cpp draws nothing. more: symbols of ui/badge.h after those,
// as consumer-api.json lists them. ui/chip.h has no notes, so Chip.inc has no picture, though it draws a chip.
static void badge_repo(TestRepo& r, Str notes, Str more = Str()) {
  r.add("docs/nav.md",
        "# Site map\n\n- [Home](README.md)\n\n## API reference `api`\n\n- [Find](guide/reference.md)\n"
        "- [API](../consumer-api.json)\n\n## Not on the site\n\n- [nav.md](nav.md): this file.\n"
        "- [api-notes/](api-notes/): the notes of the API pages.\n");
  r.add("docs/README.md", "# Home\n");
  r.add("docs/guide/reference.md", "# Find\n\n## Labels\n\n- [`ui/badge.h`](../api/ui/badge.md): Small labels.\n"
                                   "- [`ui/chip.h`](../api/ui/chip.md): Labels that a reader removes.\n");
  String json("{\"headers\": [{\"header\": \"ui/badge.h\", \"symbols\": [\n"
              "{\"declaration\": \"struct BadgeProps\", \"example\": \"ex/Badge.inc\"},\n"
              "{\"declaration\": \"Node* Badge(const BadgeProps& props, Str label)\", \"example\": \"ex/Badge.inc\"},\n"
              "{\"declaration\": \"int badge_count(Str label)\", \"example\": \"ex/count.cpp\"}");
  json.append(more);
  json.append("]},\n{\"header\": \"ui/chip.h\", \"symbols\": [\n"
              "{\"declaration\": \"Node* Chip(Str label)\", \"example\": \"ex/Chip.inc\"}]}]}\n");
  r.add("consumer-api.json", json.str());
  r.add("src/ui/badge.h", "// Small labels.\n");
  r.add("src/ui/chip.h", "// Labels that a reader removes.\n");
  r.add("ex/Badge.inc", "auto example() { return Badge({}, \"New\"); }\n");
  r.add("ex/count.cpp", "int n = badge_count(\"New\");\n");
  r.add("ex/Chip.inc", "auto example() { return Chip(\"Draft\"); }\n");
  r.add("docs/api-notes/ui/badge.md", notes);
}

// load_site and the scan of each page, as docsite pages runs them: false at an error.
static bool scan_pages(Site& s) {
  if (!load_site(s)) return false;
  for (Page& p : s.pages) {
    if (p.kind == PageKind::Api) scan_api_page(s, p);
    else scan_page(s, p);
  }
  return !s.log.errors;
}

// The body of page i, which docsite pages puts in the page's frame.
static void render_body(Site& s, u32 i, String& body) {
  Ctx c;
  c.site = &s;
  c.page = &s.pages[i];
  c.index = i;
  for (char ch : s.pages[i].url.str())
    if (ch == '/') c.root.append("../");
  body.clear();
  if (s.pages[i].kind == PageKind::Api) render_api_page(c, body);
  else render_page(c, body);
}

// A header's notes (#395) on its API page: the intro above the list of symbols, and each note under the declaration or
// the example its ## names. A note's links read as on the markdown page that holds it, docs/api/ui/badge.md: chip.md
// is the API page of ui/chip.h, and badge.md#Badge.inc is this page's example. An example whose example() draws
// UI shows its picture above its code, with the alt= of its heading, but only in a header with notes: Chip.inc draws a
// chip and shows its code alone.
TEST(docsite_api_notes_go_under_their_symbols_and_pictures_above_their_examples) {
  TestRepo r;
  String notes, body;
  badge_notes(notes);
  badge_repo(r, notes.str());
  Site s;
  s.commit = kCommit;
  REQUIRE(scan_pages(s));
  REQUIRE_EQ(s.pages.len, 4);
  const Page& p = s.pages[2];
  REQUIRE_EQ(p.url.str(), "api/ui/badge.html");
  REQUIRE_EQ(p.fences.len, 1);
  const Fence& f = p.fences[0];
  EXPECT_EQ(f.src, "ex/Badge.inc");
  EXPECT_EQ(f.info.preview, "example");
  REQUIRE_EQ(f.shots.len, 1);
  EXPECT_EQ(f.shots[0].name.str(), "badge");
  EXPECT_EQ(s.pages[3].fences.len, 0);
  render_body(s, 2, body);
  EXPECT_EQ(s.log.text.str(), "");
  static constexpr Str kInOrder[] = {
    "<p class=\"lead\">Small labels.</p>",
    "<div class=\"meta\">",
    "<p>A badge is a small label next to another element. <a href=\"../../api/find.html\">Find</a> lists the other"
    " headers, and <a href=\"../../api/ui/chip.html\">a chip</a> is a label that a reader removes.</p>",
    "<ul class=\"symbols\"",
    "<h2 id=\"BadgeProps\">",
    "<div class=\"code decl\">",
    "<p><code>BadgeProps</code> holds the options of a <a href=\"#Badge\">badge</a>, as <a href=\"#Badge.inc\">its"
    " example</a> shows.</p>",
    "<h2 id=\"Badge\">",
    "<div class=\"code decl\">",
    "<p><code>Badge</code> draws its label in a pill.</p>",
    "<div class=\"example\" id=\"Badge.inc\"><div class=\"stage\">",
    "<img class=\"shot-light\" src=\"../../img/api/ui/badge/badge-light.png\" alt=\"A badge labeled New\">"
    "<img class=\"shot-dark\" src=\"../../img/api/ui/badge/badge-dark.png\" alt=\"A badge labeled New\">",
    "<div class=\"code\"><div class=\"code-bar\">",
    "Example <span class=\"file\">Badge.inc</span>",
    "<p>The example draws a badge labeled New.</p>",
    "<h2 id=\"badge_count\">",
    "<div class=\"code decl\">",
    "<p><code>badge_count</code> gives the number of characters in a label.</p>",
    "<div class=\"code\" id=\"count.cpp\">",
    "Example <span class=\"file\">count.cpp</span>",
    "<p>The example counts the characters of New.</p>",
  };
  usize at = 0;
  for (Str part : kInOrder) {
    isize i = find(body.str(), part, at);
    EXPECTF(i >= 0, "not after byte %u: %.*s\n%s", (u32)at, (int)part.len(), part.ptr, body.c_str());
    if (i >= 0) at = (usize)i + part.len();
  }
  render_body(s, 3, body);
  EXPECTF(find(body.str(), "<div class=\"example\"") < 0 && find(body.str(), "<div class=\"code\" id=\"Chip.inc\">") >= 0,
          "%s", body.c_str());
  EXPECT_EQ(s.log.text.str(), "");
}

// What the site refuses in notes beyond the lines that tools/gen_api_reference.py reads, which accepts each of these
// (tests/test_api_reference.ps1 has the notes both refuse). The markdown: an underlined heading, a heading inside a
// list or a quote, a code block that is only indented, and a ## line inside an HTML block, which the markdown shows as
// HTML and not as a heading. A note that shows nothing, as it holds only an HTML comment, a link reference definition,
// or a quote or a list of nothing more: > <!-- todo -->, a bare -. A docsite: directive, for pages, even alone under
// its ##. And the pictures: the heading of an example that draws UI describes its picture with alt= and may set its
// screenshot's words, each value more than spaces and with no quote inside it, the heading of one that draws nothing
// has no words, and no two pictures of a page are one file.
TEST(docsite_api_notes_fail_on_what_their_markdown_and_pictures_show) {
  struct Bad {
    u32 at;  // the line of the notes that text replaces
    Str text, error;
  };
  static constexpr Bad kBad[] = {
    {9, "`Badge` draws its label in a pill.\n---",
     "docs/api-notes/ui/badge.md(9): an underlined heading: the notes have only ## headings, each naming a symbol or an"
     " example\n"},
    {9, "- ## The label",
     "docs/api-notes/ui/badge.md(9): a ## heading inside a list or a quote: the notes have only ## headings, each naming a"
     " symbol or an example\n"},
    {9, "> ### The label",
     "docs/api-notes/ui/badge.md(9): a ### heading inside a list or a quote: the notes have only ## headings, each naming"
     " a symbol or an example\n"},
    {9, "    Badge({}, \"New\");",
     "docs/api-notes/ui/badge.md(9): notes hold no code blocks: put the code in an example file\n"},
    {7, "<div>\n## Badge\n</div>",
     "docs/api-notes/ui/badge.md(8): ## Badge is not a top-level heading: put it outside lists and HTML blocks\n"},
    {1, "<!-- todo -->",
     "docs/api-notes/ui/badge.md(1): the notes start with an intro, a paragraph or more before the first ##\n"},
    {9, "[ref]: https://example.com", "docs/api-notes/ui/badge.md(7): ## Badge has no note under it\n"},
    // The site showed these as an empty <blockquote> or <li> (#395 tool review 2, LOW 3), and the lone directive as a
    // note that is missing.
    {9, "> <!-- todo -->", "docs/api-notes/ui/badge.md(7): ## Badge has no note under it\n"},
    {9, "- <!-- todo -->", "docs/api-notes/ui/badge.md(7): ## Badge has no note under it\n"},
    {9, ">", "docs/api-notes/ui/badge.md(7): ## Badge has no note under it\n"},
    {9, "-", "docs/api-notes/ui/badge.md(7): ## Badge has no note under it\n"},
    {9, "<!-- docsite: cards -->", "docs/api-notes/ui/badge.md(9): the docsite: cards directive is for pages, not notes\n"},
    {13, "<!-- docsite: cards -->\n\nThe example draws a badge labeled New.",
     "docs/api-notes/ui/badge.md(13): the docsite: cards directive is for pages, not notes\n"},
    {11, "## Badge.inc",
     "docs/api-notes/ui/badge.md(11): ## Badge.inc needs alt=, the text that describes its picture, after its name:"
     " ## Button.inc alt=\"An outline button labeled Notes\"\n"},
    {11, "## Badge.inc alt=\"A badge\" color=red",
     "docs/api-notes/ui/badge.md(11): 'color=red' is not a word of a picture: the words are alt=, size=, width=, screen"
     " and a state, hover=, focus=, open=, right-click=, select= or drag=\n"},
    {11, "## Badge.inc alt=\"A badge\" hover=badge focus=badge",
     "docs/api-notes/ui/badge.md(11): focus=badge: a picture has one state, and it has hover=badge\n"},
    // A screen reader reads nothing for alt="   ", and alt=A"B would show as alt="A&quot;B".
    {11, "## Badge.inc alt=\"   \"",
     "docs/api-notes/ui/badge.md(11): alt= takes a value: alt=\"An outline button labeled Notes\"\n"},
    {11, "## Badge.inc alt=\"A\" hover=\"   \"", "docs/api-notes/ui/badge.md(11): hover= takes a selector: hover=save\n"},
    {11, "## Badge.inc alt=A\"B",
     "docs/api-notes/ui/badge.md(11): alt=A\"B: a quote goes around a whole value, never inside one: alt=\"A badge labeled"
     " New\"\n"},
    {19, "## count.cpp alt=\"A count\"",
     "docs/api-notes/ui/badge.md(19): ## count.cpp has no picture, so it takes no words after its name: an example has"
     " one when its example() returns Node* or const Node*, or returns auto or decltype(auto), draws UI"
     " (Badge(...), div(...)) and returns a value. To picture what a lowercase function draws, return its node:"
     " Node* example() { return img(\"gap-2\", \"Notes\"); }\n"},
  };
  for (const Bad& b : kBad) {
    TestRepo r;
    String notes, body;
    badge_notes(notes, b.at, b.text);
    badge_repo(r, notes.str());
    Site s;
    s.commit = kCommit;
    if (scan_pages(s))
      for (u32 i = 0; i < s.pages.len; i++) render_body(s, i, body);
    EXPECT_EQ(s.log.text.str(), b.error);
  }
  // Badge.inc and dot/badge.inc both draw into badge-light.png and badge-dark.png.
  TestRepo r;
  String notes;
  badge_notes(notes, 21,
              "The example counts the characters of New.\n\n## BadgeDot\n\nA dot.\n\n## badge.inc alt=\"A dot\"\n\n"
              "The example draws a dot.");
  badge_repo(r, notes.str(), ",\n{\"declaration\": \"Node* BadgeDot()\", \"example\": \"ex/dot/badge.inc\"}");
  r.add("ex/dot/badge.inc", "auto example() { return BadgeDot(); }\n");
  Site s;
  EXPECT(!scan_pages(s));
  EXPECT_EQ(s.log.text.str(), "ex/dot/badge.inc: ex/Badge.inc and this example draw into one image,"
                              " img/api/ui/badge/badge-light.png: rename one of them\n");
}

// A code block in notes has one message, at its first line (#395 tool review 1, L1): its lines up to the one that
// closes it are code, so a "## NotReal" in it names no symbol and its closing ``` opens no second block. A run of
// fewer marks closes nothing, so that block runs to the end of the notes, and after a closing line the notes are read
// again: "### Deep" is a heading.
TEST(docsite_api_notes_report_a_code_block_once) {
  struct Case {
    Str text, error;
  };
  static constexpr Case kCases[] = {
    {"```\n## NotReal\n```", "docs/api-notes/ui/badge.md(9): notes hold no code blocks: put the code in an example file\n"},
    {"~~~~\n~~~\n## NotReal", "docs/api-notes/ui/badge.md(9): notes hold no code blocks: put the code in an example file\n"},
    {"```cpp\n```\n### Deep",
     "docs/api-notes/ui/badge.md(9): notes hold no code blocks: put the code in an example file\n"
     "docs/api-notes/ui/badge.md(11): a ### heading: the notes have only ## headings, each naming a symbol or an example\n"},
  };
  for (const Case& c : kCases) {
    TestRepo r;
    String notes;
    badge_notes(notes, 9, c.text);
    badge_repo(r, notes.str());
    Site s;
    EXPECT(!scan_pages(s));
    EXPECT_EQ(s.log.text.str(), c.error);
  }
}

// An example of a header with notes is not named as an id of the page frame (#395 tool review 1, M2): one named top
// would get the id top-1, so the note's link [its example](#top) would go to the top of the page.
TEST(docsite_api_examples_are_not_named_as_ids_of_the_page_frame) {
  TestRepo r;
  String notes;
  badge_notes(notes, 21,
              "The example counts the characters of New.\n\n## badge_top\n\n`badge_top` gives the height of a badge, as"
              " [its example](#top) shows.\n\n## top\n\nThe example reads the height of a badge.");
  badge_repo(r, notes.str(), ",\n{\"declaration\": \"int badge_top()\", \"example\": \"ex/top\"}");
  r.add("ex/top", "int height = badge_top();\n");
  Site s;
  EXPECT(!scan_pages(s));
  EXPECT_EQ(s.log.text.str(), "docs/api-notes/ui/badge.md: the example top has an id of the page frame, so a link to #top"
                              " would not reach it: rename the example file\n");
}

// Which examples have a picture (#395): those whose example() returns Node* or const Node*, and those
// that return auto or decltype(auto), draw UI and return a value. An example built with a lowercase function,
// img(...), names its node's type to have one, and an example that returns nothing has none, nor one that returns
// the Str of href(...) or constructs a non-UI value type like String(...). Only example's own block counts, past its
// comments and literals, and a return in braces nested in it does not (#395 tool review 2, LOW 1).
TEST(docsite_api_pictures_are_the_examples_that_return_a_node) {
  struct Case {
    Str code, heading;
    u32 shots;
  };
  static constexpr Case kCases[] = {
    {"const Node* example() { return Badge({}, \"New\"); }\n", "## Badge.inc alt=\"A badge\"", 1},
    {"decltype(auto) example() { return txt(\"gap-2\", \"Notes\"); }\n", "## Badge.inc alt=\"Notes\"", 1},
    {"Node* example() { return img(\"gap-2\", \"Notes\"); }\n", "## Badge.inc alt=\"An image\"", 1},
    {"Node* example(void) { return div(\"\"); }\n", "## Badge.inc alt=\"A div\"", 1},
    {"auto example() { (void)div(\"\"); }\n", "## Badge.inc", 0},
    {"Str example() { return href(\"/notes\"); }\n", "## Badge.inc", 0},
    {"auto example() { return href(\"/notes\"); }\n", "## Badge.inc", 0},
    {"auto example() { return use_state_with([] { return String(\"Draft\"); }); }\n", "## Badge.inc", 0},
    {"auto example(Router* r) { return Badge({}, \"New\"); }\n", "## Badge.inc", 0},
    {"auto example() { Foo x; return x.div(\"\"); }\n", "## Badge.inc", 0},
    {"auto example() { return txt(\"\", \"x\"); }\n", "## Badge.inc alt=\"x\"", 1},
    {"auto example() { (void)txt(\"\", \"Press return now\"); }\n", "## Badge.inc", 0},
    {"auto example() {\n  (void)div(\"\");\n  // return x\n}\n", "## Badge.inc", 0},
    {"auto example() {\n  auto fn = [] { return 1; };\n  (void)fn();\n  (void)div(\"\");\n}\n", "## Badge.inc", 0},
    {"/* Node* example() { return Badge({}, \"New\"); } */\n", "## Badge.inc", 0},
    {"/*\nNode* example() { return Badge({}, \"New\"); }\n*/\nvoid example() { (void)Badge({}, \"New\"); }\n",
     "## Badge.inc", 0},
    {"Node* helper() { return div(\"\"); }\nauto example() { return 3; }\n", "## Badge.inc", 0},
    {"auto example() { (void)div(\"\"); }\nNode* helper() { return div(\"\"); }\n", "## Badge.inc", 0},
    {"auto example() { (void)txt(\"\", R\"(return x)\"); }\n", "## Badge.inc", 0},
    {"auto example() {\n  char open = '{';\n  (void)txt(\"\", \"}\");\n  return div(\"\");\n}\n",
     "## Badge.inc alt=\"A div\"", 1},
  };
  for (const Case& c : kCases) {
    TestRepo r;
    String notes;
    badge_notes(notes, 11, c.heading);
    badge_repo(r, notes.str());
    r.add("ex/Badge.inc", c.code);
    Site s;
    PlanCounts n;
    EXPECT(scan_pages(s) && plan_site(s, "build/docs", BuildFlags{"cc.exe", "D", "R", "L", "LF"}, "build/site/img", n));
    EXPECTF(n.shots == c.shots && !s.log.errors, "%u shots, %s for %.*s", n.shots, s.log.text.c_str(), (int)c.code.len(),
            c.code.ptr);
  }
}

// An API page's pictures compile in a unit of the page, as a page's fences do: each example under a #line of its own
// file, which also names its picture's row, with the words of its note's heading. The unit compiles in debug only, for
// docshot: tests/test_consumer_reference.py compiles the examples with /O2 already.
TEST(docsite_plan_compiles_the_api_pictures_for_docshot_only) {
  TestRepo r;
  String notes, text;
  badge_notes(notes, 11, "## Badge.inc alt=\"A badge labeled New\" width=120 hover=badge");
  badge_repo(r, notes.str());
  Site s;
  REQUIRE(scan_pages(s));
  const BuildFlags flags = {"cc.exe", "D", "R", "L", "LF"};
  PlanCounts n;
  EXPECT(plan_site(s, "build/docs", flags, "build/site/img", n));
  EXPECT_EQ(s.log.text.str(), "");
  EXPECT_EQ(n.units, 1);
  EXPECT_EQ(n.shots, 1);
  REQUIRE(fs_read("build/docs/gen/pages/api.ui.badge.cpp", &text));
  EXPECT_EQ(text.str(),
            "// Generated by tools/docsite (docsite plan): the C++ fences of src/ui/badge.h. Do not edit.\n"
            "#include \"ui/badge.h\"\n#include \"ui/chip.h\"\n"
            "namespace f_api_ui_badge_1 {\n"
            "using namespace iw;\nusing namespace iw::ui;\nusing namespace iw::ui::components;\n"
            "#line 1 \"ex/Badge.inc\"\n"
            "auto example() { return Badge({}, \"New\"); }\n"
            "}\n"
            "#line 1 \"ex/Badge.inc\"\n"
            "static_assert(__is_convertible(decltype(f_api_ui_badge_1::example()), const iw::ui::Node*),"
            " \"ex/Badge.inc: example() is pictured, so it must return Node* or const Node*\");\n"
            "extern const iw::ui::Node* (*const docshot_api_ui_badge[])();\n"
            "const iw::ui::Node* (*const docshot_api_ui_badge[])() = {\n"
            "#line 1 \"ex/Badge.inc\"\n"
            "  []() -> const iw::ui::Node* { return f_api_ui_badge_1::example(); },\n"
            "};\n");
  const Page& p = s.pages[2];
  const Fence& f = p.fences[0];
  String want;
  want.appendf("// Generated by tools/docsite (docsite plan): the images of the pages' fences, which\n"
               "// tools/docsite/docshot.cpp renders. Do not edit.\n"
               "extern const iw::ui::Node* (*const docshot_api_ui_badge[])();\n"
               "static constexpr const char* kLibraryDeps = \"build/docs/jobs/inkwell.obj.deps\";\n"
               "static constexpr const char* kDocshotDeps = \"build/docs/jobs/obj_docshot.obj.deps\";\n"
               "static const ShotRow kRows[] = {\n"
               "  {\"api/ui/badge/badge\", docshot_api_ui_badge, 0, \"hover=badge\", 960, 320, 120, false, 0x%016llxull,"
               " \"build/docs/jobs/obj_debug_api.ui.badge.obj.deps\", \"ex/Badge.inc\", 1},\n"
               "};\n",
               (unsigned long long)shot_code_key(page_code_key(p), p, f, f.shots[0]));
  REQUIRE(fs_read("build/docs/gen/shots.inc", &text));
  EXPECT_EQ(text.str(), want.str());
  REQUIRE(fs_read("build/docs/jobs.txt", &text));
  EXPECT_EQ(text.str(),
            "debug.api.ui.badge||\"cc.exe\" D /c build\\docs\\gen\\pages\\api.ui.badge.cpp"
            " /Fobuild\\docs\\obj\\debug\\api.ui.badge.obj\n"
            "inkwell||\"cc.exe\" D /c src\\inkwell.cpp /Fobuild\\docs\\inkwell.obj\n"
            "docshot||\"cc.exe\" D /c tools\\docsite\\docshot.cpp /Fobuild\\docs\\obj\\docshot.obj\n"
            "link.docshot||\"cc.exe\" L build\\docs\\obj\\docshot.obj build\\docs\\obj\\debug\\api.ui.badge.obj"
            " build\\docs\\inkwell.obj /Febuild\\docs\\docshot.exe LF\n"
            "images|link.docshot|build\\docs\\docshot.exe build\\site\\img\n");
}

// site.css shows the code in a body cell as an inline block, and a line may break on either side of one even next to
// punctuation. So the punctuation touching that code goes with it into a span that does not wrap. A header cell and a
// paragraph keep plain code.
TEST(docsite_body_cells_keep_the_punctuation_touching_their_code_on_its_line) {
  TestRepo r;
  r.add("docs/nav.md", kHomeNav);
  r.add("docs/README.md", "# Home\n\n"
                          "| `Name` (`x`) | Two |\n"
                          "| --- | --- |\n"
                          "| receives (`f`), then `g`. | `h` and `i` |\n\n"
                          "Call (`f`).\n");
  Site s;
  REQUIRE(load_site(s));
  Page& p = s.pages[0];
  scan_page(s, p);
  Ctx c;
  c.site = &s;
  c.page = &p;
  String body;
  render_page(c, body);
  REQUIRE_EQ(s.log.text.str(), "");
  EXPECTF(find(body.str(), "<td>receives <span class=\"glue\">(<code>f</code>),</span> then <span class=\"glue\">"
                           "<code>g</code>.</span></td><td><code>h</code> and <code>i</code></td>") >= 0,
          "%s", body.c_str());
  EXPECTF(find(body.str(), "<th><code>Name</code> (<code>x</code>)</th>") >= 0, "%s", body.c_str());
  EXPECTF(find(body.str(), "<p>Call (<code>f</code>).</p>") >= 0, "%s", body.c_str());
}

// An HTML block is a comment only when its first "-->" ends it: the repository's view shows the text
// between two comments, so the site must not hide it (#392 review 1, finding 7). HTML reads "<!-->" and
// "<!--->" as whole comments, so the view shows the text after them too (#392 review 2, L3).
TEST(docsite_html_comments_hide_no_text_the_repository_view_shows) {
  TestRepo r;
  r.add("docs/nav.md", kHomeNav);
  r.add("docs/README.md", "# Home\n\n"
                          "<!-- a note for the editors -->\n\n"
                          "<!-- a --> This sentence shows in the repository view. <!-- b -->\n\n"  // line 5
                          "<!--> Shown in the repository view, one. -->\n\n"
                          "<!---> Shown in the repository view, two. -->\n\n"
                          "<!---->\n\n"
                          "<!-- -->\n\n"
                          "<!-- docsite: cards -->\n\n"
                          "- [Home](README.md): the start.\n\n"
                          "A paragraph <!-- with a comment --> in it.\n");
  Site s;
  REQUIRE(load_site(s));
  Page& p = s.pages[0];
  scan_page(s, p);
  Ctx c;
  c.site = &s;
  c.page = &p;
  String body;
  render_page(c, body);
  EXPECT_EQ(s.log.text.str(), "docs/README.md(5): raw HTML: write it in markdown\n"
                              "docs/README.md(7): raw HTML: write it in markdown\n"
                              "docs/README.md(9): raw HTML: write it in markdown\n");
  EXPECTF(find(body.str(), "<div class=\"cards\">") >= 0, "%s", body.c_str());
}

// The site writes a top-level block with at most 16 elements open: 5 list levels (a ul and an li
// each) around a code block (5 deep, with its copy button's icon) fit, 6 do not. The error names the
// list's line, not an internal error (#392 review 1, finding 8).
TEST(docsite_blocks_nested_too_deep_fail_with_their_line) {
  struct Nested {
    Str readme, error;
  };
  static constexpr Nested kNested[] = {
    {"# Home\n\n- 1\n  - 2\n    - 3\n      - 4\n        - 5\n          ```sh\n          ls\n          ```\n", ""},
    {"# Home\n\n- 1\n  - 2\n    - 3\n      - 4\n        - 5\n          - 6\n            ```sh\n            ls\n            ```\n",
     "docs/README.md(3): nested too deep for the site: 16 open elements at most\n"},
  };
  for (const Nested& n : kNested) {
    TestRepo r;
    r.add("docs/nav.md", kHomeNav);
    r.add("docs/README.md", n.readme);
    Site s;
    REQUIRE(load_site(s));
    Page& p = s.pages[0];
    scan_page(s, p);
    Ctx c;
    c.site = &s;
    c.page = &p;
    String body;
    render_page(c, body);
    EXPECT_EQ(s.log.text.str(), n.error);
  }
}

// A site's search index without entries: docsite check reads one in every site.
static constexpr Str kNoSearch = "self.IW_SEARCH = {\"v\": 1, \"pages\": [], \"entries\": []};\n";

TEST(docsite_check_reports_missing_files_anchors_and_repeated_ids) {
  TestRepo r;
  r.add("site/index.html",
        "<!doctype html><html><head><link rel=\"stylesheet\" href=\"site.css\"></head><body>"
        "<a href=\"#top\">Top</a><a href=\"a/b.html#x\">B</a><a href=\"a/b.html#nope\">B</a>"
        "<a href=\"gone.html\">Gone</a><a href=\"https://example.com\">Out</a></body></html>");
  r.add("site/a/b.html",
        "<!doctype html><html><body><h2 id=\"x\">X</h2><p id=\"x\">Again</p><a href=\"../index.html\">Home</a></body></html>");
  r.add("site/site.css", "body {}");
  r.add("site/search-index.js", kNoSearch);
  Site s;
  CheckCounts n;
  EXPECT(!check_site(s, "site", true, n));
  EXPECT_EQ(s.log.text.str(),
            "site/a/b.html: the id x is on more than one element\n"
            "site/index.html: a/b.html#nope: no element has that id\n"
            "site/index.html: gone.html: no such file\n");
  EXPECT_EQ(n.pages, 2);
  EXPECT_EQ(n.files, 4);
  EXPECT_EQ(n.links, 6);
  EXPECT_EQ(n.anchors, 3);
  EXPECT_EQ(n.external, 1);
}

// build.bat docs noimages renders no images, so the check leaves the links into img/ then, and only
// then. With images, each PNG there must be one a page shows.
TEST(docsite_check_follows_the_image_links_unless_there_are_no_images) {
  TestRepo r;
  r.add("site/index.html",
        "<!doctype html><html><body><img src=\"img/index/a-light.png\" alt=\"A\">"
        "<img src=\"img/index/c-light.png\" alt=\"C\"><a href=\"gone.html\">Gone</a></body></html>");
  r.add("site/search-index.js", kNoSearch);
  r.add("site/img/index/b-light.png", "PNG");
  r.add("site/img/index/c-light.png", "PNG");
  r.add("site/img/keys.txt", "index/b-light.png 0000000000000001\n");
  Site without;
  CheckCounts n;
  EXPECT(!check_site(without, "site", false, n));
  EXPECT_EQ(without.log.text.str(), "site/index.html: gone.html: no such file\n");
  Site with;
  EXPECT(!check_site(with, "site", true, n));
  EXPECT_EQ(with.log.text.str(),
            "site/index.html: img/index/a-light.png: no such file\n"
            "site/index.html: gone.html: no such file\n"
            "site/img/index/b-light.png: no page shows this image\n");
}

// The search index must be the JSON site.js reads: its pages pages of the site, and each entry a page
// of the index and an id on that page.
TEST(docsite_check_reads_the_search_index_back) {
  TestRepo r;
  r.add("site/index.html", "<!doctype html><html><body><h2 id=\"usage\">Usage</h2></body></html>");
  r.add("site/site.css", "body {}");
  CheckCounts n;
  Site missing;
  EXPECT(!check_site(missing, "site", true, n));
  EXPECT_EQ(missing.log.text.str(), "site/search-index.js: cannot read the search index\n");

  static constexpr Str kNotIndexes[][2] = {
      {"var IW_SEARCH = {\"v\": 1, \"pages\": [], \"entries\": []};\n",
       "site/search-index.js: the search index is not self.IW_SEARCH = {...};\n"},
      {"self.IW_SEARCH = {\"v\": 1, \"pages\": [], \"entries\": []}\n",
       "site/search-index.js: the search index is not self.IW_SEARCH = {...};\n"},
      {"self.IW_SEARCH = {\"v\": 2, \"pages\": [], \"entries\": []};\n",
       "site/search-index.js: the search index is not {\"v\": 1, \"pages\": [...], \"entries\": [...]}\n"},
      {"self.IW_SEARCH = {\"v\": 1, \"pages\": {}, \"entries\": []};\n",
       "site/search-index.js: the search index is not {\"v\": 1, \"pages\": [...], \"entries\": [...]}\n"},
  };
  for (const auto& w : kNotIndexes) {
    r.add("site/search-index.js", w[0]);
    Site s;
    EXPECT(!check_site(s, "site", true, n));
    EXPECTF(s.log.text.str() == w[1], "%.*s: %s", (int)w[0].len(), w[0].ptr, s.log.text.c_str());
  }
  // The JSON's errors, at their line.
  r.add("site/search-index.js", "self.IW_SEARCH = {\"v\": 1, \"pages\": [],\n\"entries\": [}];\n");
  Site broken;
  EXPECT(!check_site(broken, "site", true, n));
  EXPECTF(starts_with(broken.log.text.str(), "site/search-index.js(2): "), "%s", broken.log.text.c_str());

  r.add("site/search-index.js",
        "self.IW_SEARCH = {\"v\": 1, \"pages\": [\n"
        "[\"index.html\", \"Home\", \"\"],\n"
        "[\"site.css\", \"Styles\", \"\"],\n"
        "[\"index.html\", \"Home\"]\n"
        "], \"entries\": [\n"
        "[0, \"\", 0, \"Home\", \"\"],\n"
        "[0, \"usage\", 1, \"Usage\", \"How.\"],\n"
        "[0, \"nope\", 1, \"Nope\", \"\"],\n"
        "[1, \"nope\", 1, \"Styles\", \"\"],\n"  // on a page reported above
        "[3, \"\", 0, \"Home\", \"\"],\n"
        "[0.5, \"\", 0, \"Home\", \"\"],\n"
        "[0, \"\", 4, \"Home\", \"\"],\n"
        "[0, \"\", 0, \"\", \"\"],\n"
        "[0, \"\", 0, \"Home\"]\n"
        "]};\n");
  Site s;
  n = CheckCounts();
  EXPECT(!check_site(s, "site", true, n));
  EXPECT_EQ(s.log.text.str(),
            "site/search-index.js: page 1 is site.css, not a page of the site\n"
            "site/search-index.js: page 2 is not [url, title, section]\n"
            "site/search-index.js: entry 2 points at index.html#nope, no such anchor\n"
            "site/search-index.js: entry 4 is not [page, anchor, kind, title, text]\n"
            "site/search-index.js: entry 5 is not [page, anchor, kind, title, text]\n"
            "site/search-index.js: entry 6 is not [page, anchor, kind, title, text]\n"
            "site/search-index.js: entry 7 is not [page, anchor, kind, title, text]\n"
            "site/search-index.js: entry 8 is not [page, anchor, kind, title, text]\n");
  EXPECT_EQ(n.entries, 3);
}

// docsite check --docs: img/keys.txt must hold each image's key, from its code and the files it
// renders from (the stamps), or docshot did not render it from these sources.
TEST(docsite_check_finds_the_images_rendered_from_other_files) {
  TestRepo r;
  r.add("docs/nav.md", kHomeNav);
  r.add("docs/README.md", "# Home\n\n```cpp shots=\"A=V, B=V hover=#b\" alt=x\nNode* V();\n```\n");
  Site s;
  REQUIRE(load_site(s));
  scan_page(s, s.pages[0]);
  REQUIRE_EQ(s.log.text.str(), "");
  const Page& p = s.pages[0];
  REQUIRE_EQ(p.fences.len, 1);
  const Fence& f = p.fences[0];
  REQUIRE_EQ(f.shots.len, 2);
  ImageStamps stamps;
  stamps.env = 7;
  stamps.units.push(9);
  CheckCounts n;
  EXPECT(!check_images(s, "site", stamps, n));
  EXPECT_EQ(s.log.text.str(), "site/img/keys.txt: cannot read the images' keys, which docshot writes (build.bat docs)\n");

  // docshot's keys.txt: each image's path in img/ and the key it rendered with, here from page
  // stamp 9 but for B's light image, rendered from other files (8); B's dark one is not there.
  static constexpr Str kFiles[] = {"index/home-a-light.png", "index/home-a-dark.png", "index/home-b-light.png",
                                   "index/home-b-dark.png"};
  for (u32 shown = 4; shown >= 3; shown--) {
    String keys;
    for (u32 i = 0; i < shown; i++) {
      u64 page = shown == 3 && i == 2 ? 8 : 9;
      u64 code = shot_code_key(page_code_key(p), p, f, f.shots[i / 2]);
      image_key::write_key(keys, kFiles[i], image_key::key(code, 7, page, i % 2 == 1));
    }
    r.add("site/img/keys.txt", keys.str());
    s.log = Log();
    n = CheckCounts();
    EXPECT_EQ(check_images(s, "site", stamps, n), shown == 4);
    EXPECT_EQ(n.images, shown == 4 ? 4 : 2);
  }
  EXPECT_EQ(s.log.text.str(),
            "site/img/index/home-b-light.png: img/keys.txt has another key for this image: docshot rendered it from"
            " other files\n"
            "site/img/index/home-b-dark.png: img/keys.txt has no key for this image: docshot did not render it\n");
}

// One bad input per message that #392 review 1 found without a test (finding 9) or that still had none, and one per
// case of its findings 1, 2, 6 and 7, each with the file and line its error names. Each row writes one file into a
// repository that holds Home and its written site: docs/nav.md, which the test ends with a Not on the site section;
// docs/README.md, which load_site, scan_page and render_page read as `docsite pages` does; or site/index.html, which
// check_site reads.
TEST(docsite_each_check_names_the_file_and_line_of_its_bad_input) {
  struct Bad {
    Str file, text, error;
  };
  static constexpr Bad kBad[] = {
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n- Not a link\n",
     "docs/nav.md(4): a list item must be one paragraph that starts with a link\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Files\n\n- [../victim.txt](data.txt)\n",  // finding 1
     "docs/nav.md(7): '../victim.txt' is not a plain path in the site: use letters, digits, '-', '_' and '.' between single"
     " slashes, with no part '.', '..' or ending in '.', and no part named con, prn, aux, nul, com0 to com9 or lpt0 to"
     " lpt9, alone or before a dot\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Files\n\n- [site.js](data.txt)\n",  // finding 1
     "docs/nav.md(7): 'site.js': the site's own site.js has that path\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Probe `my probe`\n",  // finding 1
     "docs/nav.md(5): section folder 'my probe' is not a plain path: use letters, digits, '-', '_' and '.' between single"
     " slashes, with no part '.', '..' or ending in '.', and no part named con, prn, aux, nul, com0 to com9 or lpt0 to"
     " lpt9, alone or before a dot\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Guide `guide`\n\n## More `guide`\n",
     "docs/nav.md(7): section folder 'guide' is used twice\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Guide\n",
     "docs/nav.md(5): a section heading needs its folder in backticks: ## Title `folder`\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n> A quote.\n",
     "docs/nav.md(5): unexpected block_quote: the site map holds headings, paragraphs and link lists\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Guide `guide`\n\n- [Out](../../out.md)\n",
     "docs/nav.md(7): ../../out.md leaves the repository\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Not on the site\n\n- [gone.md](gone.md): gone.\n",
     "docs/nav.md(7): no such file or folder: docs/gone.md\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Guide `guide`\n\n- [Gone](gone.md)\n",
     "docs/nav.md(7): no such file: docs/gone.md\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n- [A](guide/a.md)\n",
     "docs/nav.md(4): only Home comes before the first section\n"
     "docs/nav.md(4): index.html: the same address as docs/README.md\n"},
    {"docs/nav.md",
     "# Site map\n\n- [Home](README.md)\n\n## API reference `api`\n\n- [API](../consumer-api.json)\n\n## More `more`\n\n"
     "- [API](../consumer-api.json)\n",
     "docs/nav.md(11): the API pages are listed twice\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Guide `guide`\n\n- [Data](data.txt)\n",
     "docs/nav.md(7): a page must be a markdown file: docs/data.txt\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Guide `guide`\n\n- [A](guide/a.md)\n- [Again](guide/a.md)\n",
     "docs/nav.md(8): docs/guide/a.md is listed twice\n"},
    {"docs/nav.md", "# Site map\n\n## Guide `guide`\n\n- [A](guide/a.md)\n",
     "docs/nav.md: the first item must be Home: - [Home](README.md)\n"},
    {"docs/nav.md", "# Site map\n\n- [Home](README.md)\n\n## Guide `guide`\n\n- [A](guide/a.md)\n- [A!](guide/b.md)\n",
     "docs/nav.md(8): guide/a.html: the same address as docs/guide/a.md\n"},
    {"docs/README.md", "Home, with no title.\n", "docs/README.md(1): a page starts with its title: # Title\n"},
    {"docs/README.md", "# Home\n\n## ?\n", "docs/README.md(3): this heading makes no id: add a word\n"},  // finding 6
    {"docs/README.md", "# Home\n\n## Search hit\n\n## Search hit\n",  // finding 2
     "docs/README.md(5): the heading id 'search-hit-1' is taken by the page frame: reword the heading\n"},
    {"docs/README.md", "# Home\n\n## I search\n",  // finding 6
     "docs/README.md(3): the heading id 'i-search' is taken by the page frame: reword the heading\n"},
    {"docs/README.md", "# Home\n\n# Again\n", "docs/README.md(3): a page has one # heading, its title, at the top\n"},
    {"docs/README.md", "# Home\n\nA line<br>break.\n", "docs/README.md(3): raw HTML (<br>): write it in markdown\n"},
    {"docs/README.md", "# Home\n\n![A picture](a.png)\n", "docs/README.md(3): image is not supported on the site yet\n"},
    {"docs/README.md", "# Home\n\n<div>A box.</div>\n", "docs/README.md(3): raw HTML: write it in markdown\n"},
    {"docs/README.md", "# Home\n\n<!-- a --> This sentence shows in the repository view. <!-- b -->\n",  // finding 7
     "docs/README.md(3): raw HTML: write it in markdown\n"},
    {"docs/README.md", "# Home\n\n> <!-- docsite: cards -->\n",
     "docs/README.md(3): the docsite: cards directive goes at the top level of the page\n"},
    {"docs/README.md", "# Home\n\n<!-- docsite: cards -->\n\n- Not a link\n",
     "docs/README.md(5): a card is one line that starts with a link: - [Title](page.md): what it covers\n"},
    {"docs/README.md", "# Home\n\n<!-- docsite: cards -->\n\nA paragraph.\n",
     "docs/README.md(3): docsite: cards goes right above a list of links\n"},
    {"docs/README.md", "# Home\n\n<!-- docsite: card -->\n", "docs/README.md(3): unknown directive docsite: card\n"},
    {"docs/README.md",
     "# Home\n\n- 1\n  - 2\n    - 3\n      - 4\n        - 5\n          - 6\n            ```sh\n            ls\n            ```\n",
     "docs/README.md(3): nested too deep for the site: 16 open elements at most\n"},
    {"site/index.html", "<a href=\"ftp://host.invalid/\">A</a>",
     "site/index.html: ftp://host.invalid/: links use http, https, mailto or a path in the site\n"},
    {"site/index.html", "<a href=\"\">A</a>", "site/index.html: : an empty link\n"},
    {"site/index.html", "<a href=\"/index.html\">A</a>",
     "site/index.html: /index.html: a path from the root does not work from disk\n"},
    {"site/index.html", "<a href=\"index.html?q=1\">A</a>",
     "site/index.html: index.html?q=1: a query does not work from disk\n"},
    {"site/index.html", "<a href=\"../out.html\">A</a>", "site/index.html: ../out.html: leaves the site\n"},
    {"site/index.html", "<a href=\"#\">A</a>", "site/index.html: #: an empty fragment\n"},
    {"site/index.html", "<a href=\"site.css#top\">A</a>",
     "site/index.html: site.css#top: a fragment on a file that is not a page\n"},
    {"site/index.html", "<p id=\"a b\">A</p>", "site/index.html: <p id=\"a b\">: an id needs a character and no spaces\n"},
  };
  for (const Bad& b : kBad) {
    TestRepo r;
    r.add("docs/nav.md", "# Site map\n\n- [Home](README.md)\n");
    r.add("docs/README.md", "# Home\n");
    r.add("docs/guide/a.md", "# A\n");
    r.add("docs/guide/b.md", "# B\n");
    r.add("docs/guide/reference.md", "# Reference\n\n## Values\n\n- [`base/a.h`](../api/base/a.md): A header.\n");
    r.add("docs/data.txt", "data\n");
    r.add("consumer-api.json", "{\"headers\": [{\"header\": \"base/a.h\", \"symbols\": []}]}\n");
    r.add("src/base/a.h", "// A header.\n");
    r.add("site/site.css", "body {}");
    r.add("site/search-index.js", kNoSearch);
    r.add(b.file, b.text);
    test_file("docs/nav.md")->data.append("\n## Not on the site\n\n- [nav.md](nav.md): this file.\n- [guide/](guide/): pages.\n");
    Site s;
    if (starts_with(b.file, "site/")) {
      CheckCounts n;
      check_site(s, "site", true, n);
    } else if (load_site(s)) {
      for (Page& p : s.pages) scan_page(s, p);
      if (!s.log.errors) {
        for (u32 i = 0; i < s.pages.len; i++) {
          Ctx c;
          c.site = &s;
          c.page = &s.pages[i];
          c.index = i;
          for (char ch : s.pages[i].url.str())
            if (ch == '/') c.root.append("../");
          String body;
          render_page(c, body);
        }
      }
    }
    EXPECT_EQ(s.log.text.str(), b.error);
  }
}

// docsite check --inventory (#395), a line per page: its code blocks, those followed by fewer than 25 words before the
// next block or heading, the blocks that draw UI and those of them with no image, its images and words, and the names
// its code uses that its prose never has, or has only after the block that first uses them. Only the page's own prose
// counts: not the tree, the pager or the page foot, nor a block's bar, images or compiler errors (with the errors' 25
// words, Items' block would not be thin). The code is read whole, though the highlighter splits div in two. A word
// is one as a reader sees it: the period after build/site is not one, so the block of a.html has 24 words after it.
TEST(docsite_inventory_counts_the_blocks_their_words_images_and_names) {
  TestRepo r;
  r.add("site/index.html",
        "<!doctype html><html><body><nav class=\"tree\"><a href=\"items.html\">Items</a></nav>"
        "<main class=\"doc\" id=\"content\"><h1 id=\"lists\">Lists<a class=\"anchor\" href=\"#lists\">#</a></h1>"
        "<p>Each <code>ItemProps</code> holds one item.</p>"
        "<div class=\"code\"><div class=\"code-bar\"><span>C++</span><button><span>Copy</span></button></div>"
        "<div class=\"code-body\"><div class=\"code-gutter\" aria-hidden=\"true\">1</div>"
        "<pre><code><span class=\"k\">struct</span> ItemProps { u32 id; };</code></pre></div></div>"
        "<p>Three words here.</p><h2 id=\"draw\">Draw</h2><p>Item draws a row.</p>"
        "<div class=\"example\"><div class=\"shots\"><figure><img src=\"img/a.png\" alt=\"A row\">"
        "<figcaption>Rest</figcaption></figure></div>"
        "<div class=\"code\"><pre><code>Node* Item(const ItemProps&amp; p) {\n"
        "  return d<span class=\"e\">iv</span>(\"row\", Switch({}));\n}</code></pre></div></div>"
        "<p>Item draws a switch in a row, and the row takes the width of the list, so every item lines up under the item"
        " above.</p>"
        "<div class=\"code\"><div class=\"code-bar\"><span>C++</span><button><span>Copy</span></button></div>"
        "<pre><code>Node* Items() {\n  auto&amp; n = use_state(0);\n  return Item({});\n}</code></pre>"
        "<p class=\"diag\">docs/lists.md(30,3): error: no matching function for call to Items, which takes no arguments and"
        " nothing else, so the call with two arguments does not compile</p></div>"
        "<p><code>use_state</code> keeps a number.</p>"
        "<nav class=\"pager\"><a href=\"a.html\"><small>Next</small><b>About</b></a></nav>"
        "<footer class=\"page-foot\"><a href=\"https://example.com\">Source: docs/lists.md</a></footer>"
        "</main></body></html>");
  r.add("site/a.html",
        "<!doctype html><html><body><main class=\"doc\" id=\"content\"><h1 id=\"about\">About</h1>"
        "<div class=\"code\"><pre><code>build.bat docs</code></pre></div><p>Run it from the root of the repository, and it"
        " builds every page of the site into one folder that you open in <code>build/site</code>.</p></main></body></html>");
  r.add("site/site.css", "body {}");
  Site s;
  String out;
  InventoryCounts n;
  EXPECT(inventory_site(s, "site", out, n));
  EXPECT_EQ(s.log.text.str(), "");
  EXPECT_EQ(out.str(), "a.html\tblocks=1\tthin=1\tui=0\tui_no_image=0\timages=0\twords=25\tunexplained=\tlate=\n"
                       "index.html\tblocks=3\tthin=2\tui=2\tui_no_image=1\timages=1\twords=43\tunexplained=Items Switch div"
                       "\tlate=use_state\n");
  EXPECT_EQ(n.pages, 2);
  EXPECT_EQ(n.code_pages, 2);
  EXPECT_EQ(n.code_pages_no_image, 1);
  EXPECT_EQ(n.blocks, 4);
  EXPECT_EQ(n.thin, 3);
  EXPECT_EQ(n.ui, 2);
  EXPECT_EQ(n.ui_no_image, 1);
  EXPECT_EQ(n.words, 68);
  EXPECT_EQ(n.unexplained_pages, 1);
  EXPECT_EQ(n.unexplained, 3);
  EXPECT_EQ(n.late_pages, 1);
  EXPECT_EQ(n.late, 1);
}

// The inventory counts free UI builder calls (txt) as drawing UI and ignores value constructors (String) and comments.
TEST(docsite_inventory_counts_free_builders_and_ignores_value_types) {
  TestRepo r;
  r.add("site/index.html",
        "<!doctype html><html><body><main class=\"doc\" id=\"content\"><h1 id=\"text\">Text</h1>"
        "<div class=\"code\"><pre><code>decltype(auto) example() { return txt(\"gap-2\", \"Notes\"); }</code></pre></div>"
        "<div class=\"code\"><pre><code>auto example() { return use_state_with([] { return String(\"Draft\"); }); }</code></pre></div>"
        "<div class=\"code\"><pre><code>// div(\"comment\") does not draw UI\nint n = 1;</code></pre></div>"
        "</main></body></html>");
  r.add("site/site.css", "body {}");
  Site s;
  String out;
  InventoryCounts n;
  EXPECT(inventory_site(s, "site", out, n));
  EXPECT_EQ(s.log.text.str(), "");
  EXPECT_EQ(n.ui, 1);
  EXPECT_EQ(n.ui_no_image, 1);
}

// The search index: a line per page, then a line per entry (a page, a heading, an API symbol or a
// mistake fence's error), each pointing at its page and the id of the heading it is under.
TEST(docsite_search_index_lists_the_pages_headings_symbols_and_errors) {
  TestRepo r;
  r.add("docs/nav.md",
        "# Site map\n\n- [Home](README.md)\n\n## Concepts `concepts`\n\nHow it works.\n\n- [Gallery](guide/gallery.md)\n\n"
        "## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md", "# Home\n\nSay \"hi\", caf\xC3\xA9.\n");
  r.add("docs/guide/gallery.md",
        "# Gallery\n\nWhat it shows.\n\n"
        "```cpp mistake=\"no member\"\nN::x;\n```\n\n"  // line 5
        "## Focus rings\n\nThe ring   shows\nthe focus.\n\nNot this one.\n\n"
        "### Ring colors\n\n"
        "```cpp mistake=\"no member\"\nN::y;\n```\n\n"  // 18
        "## Next\n\nLast.\n");
  Site s;
  REQUIRE(load_site(s));
  for (Page& p : s.pages) scan_page(s, p);
  REQUIRE_EQ(s.log.text.str(), "");
  REQUIRE_EQ(s.pages[1].fences.len, 2);
  s.pages[1].fences[0].diags.push(String("docs/guide/gallery.md(6,4): error: no member named 'x' in namespace 'N'"));
  s.pages[1].fences[1].diags.push(String("docs/guide/gallery.md(19,4): error: no member named 'y' in namespace 'N'"));
  // An API page, as load_api makes one from consumer-api.json.
  s.sections.push({}).title.append("API reference");
  s.groups.push({}).title.append("Values and storage");
  ApiHeader& h = s.api.push({});
  h.path = "base/array.h";
  static constexpr Str kSymbols[][2] = {{"Array", "template<typename T> struct Array"}, {"Array::push", "T& push(T v)"}};
  for (const auto& w : kSymbols) {
    ApiSymbol& sym = h.symbols.push({});
    sym.name.append(w[0]);
    sym.id.append(w[0]);
    sym.decl = w[1];
  }
  Page& api = s.pages.push({});
  api.kind = PageKind::Api;
  api.url.append("api/base/array.html");
  api.title.append("base/array.h");
  api.lead.append("A growable array.");
  api.section = 1;
  api.group = 0;
  api.header = 0;
  String text;
  EXPECT_EQ(write_search_index(s, text), 10);
  EXPECT_EQ(text.str(),
            "self.IW_SEARCH = {\"v\": 1, \"pages\": [\n"
            "[\"index.html\", \"Home\", \"\"],\n"
            "[\"concepts/gallery.html\", \"Gallery\", \"Concepts\"],\n"
            "[\"api/base/array.html\", \"base/array.h\", \"API reference \\u203a Values and storage\"]\n"
            "], \"entries\": [\n"
            "[0, \"\", 0, \"Home\", \"Say \\\"hi\\\", caf\\u00e9.\"],\n"
            "[1, \"\", 0, \"Gallery\", \"What it shows.\"],\n"
            "[1, \"\", 3, \"no member named 'x' in namespace 'N'\", \"\"],\n"
            "[1, \"focus-rings\", 1, \"Focus rings\", \"The ring shows the focus.\"],\n"
            "[1, \"ring-colors\", 1, \"Ring colors\", \"\"],\n"
            "[1, \"ring-colors\", 3, \"no member named 'y' in namespace 'N'\", \"Ring colors\"],\n"
            "[1, \"next\", 1, \"Next\", \"Last.\"],\n"
            "[2, \"\", 0, \"base/array.h\", \"A growable array.\"],\n"
            "[2, \"Array\", 2, \"Array\", \"template<typename T> struct Array\"],\n"
            "[2, \"Array::push\", 2, \"Array::push\", \"T& push(T v)\"]\n"
            "]};\n");
}

// A result shows about 160 bytes of what its entry says, its spaces collapsed: cut at a word, or in
// a longer word at a character.
TEST(docsite_search_snippets_cut_at_a_word_or_a_character) {
  String got;
  snippet("  one \n\t two  ", got);
  EXPECT_EQ(got.str(), "one two");
  String words, want;
  for (u32 i = 0; i < 40; i++) words.append("word ");
  for (u32 i = 0; i < 32; i++) want.append(i ? Str(" word") : Str("word"));
  got.clear();
  snippet(words.str(), got);
  EXPECT_EQ(got.str(), want.str());
  // "x" and 100 two-byte characters: byte 160 is inside the 80th, so 79 are left.
  String word("x");
  want = String("x");
  for (u32 i = 0; i < 100; i++) word.append("\xC3\xA9");
  for (u32 i = 0; i < 79; i++) want.append("\xC3\xA9");
  got.clear();
  snippet(word.str(), got);
  EXPECT_EQ(got.str(), want.str());
}

// keys.txt, docshot's record of the keys it rendered with: the lines it can read back, and the
// sources an image's key leaves out because docsite plan writes them with the fences' lines.
TEST(docsite_image_keys_read_back_and_leave_out_the_generated_units) {
  String text;
  image_key::write_key(text, "recipes/recipes/address-light.png", 0x0123456789abcdefull);
  image_key::write_key(text, "a b/c-dark.png", 42);
  EXPECT_EQ(text.str(), "recipes/recipes/address-light.png 0123456789abcdef\na b/c-dark.png 000000000000002a\n");
  text.append("upper-light.png 0123456789ABCDEF\r\nshort 1234\n\ncrlf-light.png 00000000000000ff\r\n");
  HashMap<u64, u64> keys;
  image_key::read_keys(text.str(), keys);
  EXPECT_EQ(keys.len, 3);
  const u64* k = keys.find(hash_of(Str("recipes/recipes/address-light.png")));
  EXPECT(k && *k == 0x0123456789abcdefull);
  k = keys.find(hash_of(Str("a b/c-dark.png")));
  EXPECT(k && *k == 42);
  k = keys.find(hash_of(Str("crlf-light.png")));
  EXPECT(k && *k == 0xff);

  EXPECT(image_key::generated("build\\docs\\gen\\pages\\recipes.recipes.cpp"));
  EXPECT(image_key::generated("build\\docs\\gen\\shots.inc"));
  EXPECT(!image_key::generated("build\\docs\\gen\\quad_ps.h"));
  EXPECT(!image_key::generated("src\\ui\\ui.h"));
}

// An empty folder argument names the root of the current drive, not the current folder: docsite pages "" stamped the
// drive's root and removed its files (#392 review 2, HIGH-1). main refuses one before any other step, for <dir> of
// each command and for the value of --errors, --site and --docs.
TEST(docsite_refuses_an_empty_folder_argument_before_any_step) {
  struct Args {
    int argc;
    const char* argv[7];
  };
  static constexpr Args kEmpty[] = {
      {5, {"docsite", "pages", "", "--commit", "0123456789abcdef0123456789abcdef01234567"}},
      {3, {"docsite", "plan", ""}},
      {4, {"docsite", "check", "", "--noimages"}},
      {4, {"docsite", "check", "", "--inventory"}},
      {7, {"docsite", "pages", "build/site", "--commit", "0123456789abcdef0123456789abcdef01234567", "--errors", ""}},
      {5, {"docsite", "plan", "build/docs", "--site", ""}},
      {5, {"docsite", "check", "build/site", "--docs", ""}},
  };
  for (const Args& a : kEmpty) {
    Log log;
    EXPECT(!folder_args_ok(log, a.argc, a.argv));
    EXPECT_EQ(log.text.str(), "docsite: the folder argument is empty: name the site's folder\n");
  }
  static constexpr Args kNamed[] = {
      {7, {"docsite", "pages", "build/site", "--commit", "0123456789abcdef0123456789abcdef01234567", "--errors", "m.txt"}},
      {5, {"docsite", "plan", "build/docs", "--site", "build/site"}},
      {5, {"docsite", "check", "build/site", "--docs", "build/docs"}},
      {2, {"docsite", "plan"}},
  };
  for (const Args& a : kNamed) {
    Log log;
    EXPECT(folder_args_ok(log, a.argc, a.argv));
    EXPECT_EQ(log.text.str(), "");
  }
  // The backstop: claim_folder and clean_folder refuse "" whoever calls them, and write nothing.
  TestRepo r;
  HashMap<Str, u32> keep;
  Log log;
  EXPECT(!claim_folder(log, ""));
  EXPECT_EQ(clean_folder(log, "", keep), 0);
  EXPECT_EQ(r.files.len, 0);
  EXPECT_EQ(log.text.str(), "docsite: the folder argument is empty: name the site's folder\n"
                            "docsite: the folder argument is empty: name the site's folder\n");
}

// docsite pages <dir> removes each file below dir that the site does not have, so dir must be the
// site's: docsite pages C:\Users\me\Documents --commit <sha> removed every file there but the site's.
TEST(docsite_writes_and_removes_files_only_in_a_folder_it_stamped) {
  TestRepo r;
  r.add("mine/keep.txt", "my notes");
  HashMap<Str, u32> keep;
  keep.set("index.html", 1);
  Log mine;
  EXPECT(!claim_folder(mine, "mine"));
  EXPECT(!claim_folder(mine, "mine/keep.txt"));
  EXPECT_EQ(clean_folder(mine, "mine", keep), 0);
  EXPECT(fs_kind("mine/keep.txt") == PathKind::File);
  EXPECT(fs_kind("mine/.docsite") == PathKind::None);
  EXPECT_EQ(mine.text.str(),
            "mine: the folder has files and no .docsite stamp, so docsite does not write the site there (it removes "
            "the files the site does not have): name a missing or empty folder, or delete this one\n"
            "mine/keep.txt: a file, not a folder\n"
            "mine: the folder has no .docsite stamp, so docsite removes no file there\n");
  // A missing (or empty) folder gets the stamp. From then on it is the site's: each file the site no
  // longer has goes, the stamp stays.
  Log site;
  EXPECT(claim_folder(site, "site"));
  EXPECT(fs_kind("site/.docsite") == PathKind::File);
  r.add("site/index.html", "<p>Home</p>");
  r.add("site/guide/old.html", "<p>A page since renamed</p>");
  EXPECT(claim_folder(site, "site"));
  EXPECT_EQ(clean_folder(site, "site", keep), 1);
  EXPECT(fs_kind("site/guide/old.html") == PathKind::None);
  EXPECT(fs_kind("site/index.html") == PathKind::File);
  EXPECT(fs_kind("site/.docsite") == PathKind::File);
  EXPECT_EQ(site.text.str(), "");
}

// The disk finds a name in any case and keeps the case it has: a write to LLMS.txt rewrote llms.txt, and the pages of a
// section folder renamed to Guide went into guide. The cleanup took both for files the site no longer has (#392 review
// 2, HIGH-2); it keeps them now, in the site's case.
TEST(docsite_cleanup_gives_the_site_case_to_a_file_it_has_in_another_case) {
  TestRepo r;
  r.add("site/.docsite", "stamp");
  r.add("site/llms.txt", "data");
  r.add("site/guide/page-a.html", "<p>Page A</p>");
  r.add("site/guide/old.html", "<p>A page since renamed</p>");
  HashMap<Str, u32> keep;
  keep.set("LLMS.txt", 1);
  keep.set("Guide/page-a.html", 1);
  Log log;
  EXPECT_EQ(clean_folder(log, "site", keep), 1);
  EXPECT(fs_kind("site/LLMS.txt") == PathKind::File);
  EXPECT(fs_kind("site/llms.txt") == PathKind::None);
  EXPECT(fs_kind("site/Guide/page-a.html") == PathKind::File);
  EXPECT(fs_kind("site/guide/old.html") == PathKind::None);
  EXPECT(fs_kind("site/.docsite") == PathKind::File);
  EXPECT_EQ(log.text.str(), "");
}

// build_site writes each file of the site through write_output, which keeps the first of two files with one path, in
// any case: a Files label that load_site let through could not replace a page (#392 review 1, finding 1).
TEST(docsite_writes_each_path_of_the_site_once) {
  TestRepo r;
  Log log;
  Array<String> outputs;
  write_output(log, "site", outputs, "index.html", "<p>Home</p>");
  write_output(log, "site", outputs, "index.html", "data");
  write_output(log, "site", outputs, "Index.HTML", "data");
  write_output(log, "site", outputs, "llms.txt", "data");
  EXPECT_EQ(log.text.str(), "site/index.html: another of the site's files has this path: this one is not written\n"
                            "site/Index.HTML: another of the site's files has this path: this one is not written\n");
  String home;
  REQUIRE(fs_read("site/index.html", &home));
  EXPECT_EQ(home.str(), "<p>Home</p>");
  EXPECT(fs_kind("site/Index.HTML") == PathKind::None);
  REQUIRE_EQ(outputs.len, 2);
  EXPECT_EQ(outputs[1].str(), "llms.txt");
}

// A junction or a symbolic link in the site's folder (#395, F2), such as site/img -> D:\shots, is
// neither entered nor removed: the cleanup would remove the PNGs in D:\shots that no page shows. The
// cleanup and the check report it. A folder holding one is not empty for the stamp, and a stamped one
// is not the site's to write: the pages, and docshot's images, would go through the link (#392 review
// 2, HIGH-3).
TEST(docsite_reports_the_links_in_the_site_and_neither_enters_nor_removes_them) {
  TestRepo r;
  r.add("site/.docsite", "stamp");
  r.add("site/index.html", "<!doctype html><html><body><p>Home</p></body></html>");
  r.add("site/old.html", "<p>A page since renamed</p>");
  r.add("site/search-index.js", kNoSearch);
  r.link("site/img");
  r.link("linked/shots");
  HashMap<Str, u32> keep;
  keep.set("index.html", 1);
  keep.set("search-index.js", 1);
  Log log;
  EXPECT(!claim_folder(log, "site"));
  EXPECT_EQ(clean_folder(log, "site", keep), 1);
  EXPECT(fs_kind("site/old.html") == PathKind::None);
  EXPECT(fs_kind("site/img") == PathKind::File);
  EXPECT(!claim_folder(log, "linked"));
  EXPECT(fs_kind("linked/.docsite") == PathKind::None);
  EXPECT_EQ(log.text.str(),
            "site/img: a junction or a symbolic link, which docsite neither enters nor removes: remove it\n"
            "site/img: a junction or a symbolic link, which docsite neither enters nor removes: remove it\n"
            "linked: the folder has files and no .docsite stamp, so docsite does not write the site there (it removes "
            "the files the site does not have): name a missing or empty folder, or delete this one\n");
  Site s;
  CheckCounts n;
  EXPECT(!check_site(s, "site", false, n));
  EXPECT_EQ(s.log.text.str(), "site/img: a junction or a symbolic link, which docsite neither enters nor removes: remove it\n");
}

static String below(Str root, Str rel) {
  String path(root);
  if (rel.len()) {
    path.append('/');
    path.append(rel);
  }
  return path;
}

// A junction at link to the folder target, made as tests/test_fs.cpp makes one (no privileges needed).
static bool make_junction(Str link, Str target) {
  if (!dir_create(link)) return false;
  ArenaScope scope(scratch());
  wchar_t* t = utf8_to_wide(scratch(), target);
  usize n = wcslen(t);
  for (usize i = 0; i < n; i++)
    if (t[i] == L'/') t[i] = L'\\';
  // Mount point reparse data: tag, data length, reserved, substitute name offset and length, print
  // name offset and length, then "\??\C:\target" and "C:\target", each null-terminated.
  usize sub_bytes = (n + 4) * 2, print_bytes = n * 2;
  usize data_len = 8 + sub_bytes + 2 + print_bytes + 2;
  u8* buf = (u8*)arena_alloc_zero(scratch(), 8 + data_len, 8);
  u32 tag = IO_REPARSE_TAG_MOUNT_POINT;
  u16 dl = (u16)data_len, so = 0, sl = (u16)sub_bytes, po = (u16)(sub_bytes + 2), pl = (u16)print_bytes;
  memcpy(buf, &tag, 4);
  memcpy(buf + 4, &dl, 2);
  memcpy(buf + 8, &so, 2);
  memcpy(buf + 10, &sl, 2);
  memcpy(buf + 12, &po, 2);
  memcpy(buf + 14, &pl, 2);
  wchar_t* names = (wchar_t*)(buf + 16);
  memcpy(names, L"\\??\\", 8);
  memcpy(names + 4, t, n * 2);
  memcpy(names + n + 5, t, n * 2);
  HANDLE h = CreateFileW(utf8_to_wide(scratch(), link), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD put = 0;
  bool ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, buf, (DWORD)(8 + data_len), nullptr, 0, &put, nullptr) != 0;
  CloseHandle(h);
  return ok;
}

// What the junction test makes below its temporary folder, in order. They are removed last first,
// whatever the test reaches: RemoveDirectoryW removes the junction itself, never what it points at.
static constexpr Str kJunctionMade[] = {"", "shots", "shots/a-light.png", "site", "site/.docsite", "site/index.html", "site/img"};

// The disk's listing neither enters nor lists a junction (#395, F2): with site/img a junction to shots,
// the PNG in shots is none of the site's files, so the cleanup cannot remove it through the link.
TEST(docsite_disk_list_neither_enters_nor_lists_a_junction) {
  String root;
  {
    ArenaScope scope(scratch());
    Str temp = platform::known_folder(scratch(), platform::Folder::Temp);
    REQUIRE(temp.len());
    root.append(temp);
    root.appendf("/iw-docsite-%lu-%llu", GetCurrentProcessId(), (unsigned long long)time_ns());
  }
  struct Cleanup {
    Str root;
    ~Cleanup() {
      for (u32 i = IW_COUNT(kJunctionMade); i-- > 0;) {
        String path = below(root, kJunctionMade[i]);
        ArenaScope scope(scratch());
        const wchar_t* w = utf8_to_wide(scratch(), path.str());
        if (!DeleteFileW(w)) RemoveDirectoryW(w);
      }
    }
  } cleanup{root.str()};
  String site = below(root.str(), "site"), shots = below(root.str(), "shots"), png = below(root.str(), "shots/a-light.png");
  REQUIRE(dir_create(site.str()) && dir_create(shots.str()));
  REQUIRE(file_write(below(root.str(), "site/.docsite").str(), "stamp", 5));
  REQUIRE(file_write(below(root.str(), "site/index.html").str(), "<p>Home</p>", 11));
  REQUIRE(file_write(png.str(), "PNG", 3));
  if (!make_junction(below(root.str(), "site/img").str(), shots.str())) return test::skip("no junctions here");
  auto has = [](const Array<String>& list, Str name) {
    for (const String& s : list)
      if (s.str() == name) return true;
    return false;
  };
  Array<String> files, links;
  EXPECT(disk_list(site.str(), &files, &links));
  EXPECT(!has(files, "img/a-light.png"));
  EXPECT(has(files, ".docsite") && has(files, "index.html"));
  EXPECT_EQ(files.len, 2);
  EXPECT(has(links, "img"));
  EXPECT_EQ(links.len, 1);
  ArenaScope scope(scratch());
  EXPECT(GetFileAttributesW(utf8_to_wide(scratch(), png.str())) != INVALID_FILE_ATTRIBUTES);
}

TEST(docsite_code_blocks_callouts_and_token_css) {
  TestRepo r;
  r.add("docs/nav.md", "# Site\n\n- [Home](README.md)\n\n## Not on the site\n\n- [nav.md](nav.md): this file.\n");
  r.add("docs/README.md",
        "# Home\n\n"
        "```cpp\nint x = 1;\n```\n\n"
        "```json\n{\"a\": 1}\n```\n\n"
        "```sh\necho hi\n```\n\n"
        "```\nplain\n```\n\n"
        "> [!TIP]\n> Try this.\n");
  Array<u8> theme_bytes, css_bytes;
  REQUIRE(file_read("src/ui/theme.cpp", &theme_bytes));
  REQUIRE(file_read("tools/docsite/site.css", &css_bytes));
  Str theme_src((const char*)theme_bytes.data, theme_bytes.len);
  Str css((const char*)css_bytes.data, css_bytes.len);
  r.add("src/ui/theme.cpp", theme_src);

  Site s;
  REQUIRE(load_assets(s));
  REQUIRE(load_site(s));
  scan_page(s, s.pages[0]);
  String body;
  render_body(s, 0, body);
  EXPECT_EQ(s.log.text.str(), "");
  EXPECT(find(body.str(), "<div class=\"code-bar\"><svg class=\"i\" aria-hidden=\"true\"><use href=\"#i-code\"></use></svg>cpp") >= 0);
  EXPECT(find(body.str(), "<use href=\"#i-code\"></use></svg>json<button") >= 0);
  EXPECT(find(body.str(), "<use href=\"#i-code\"></use></svg>bash<button") >= 0);
  EXPECT(find(body.str(), "<use href=\"#i-code\"></use></svg>plaintext<button") >= 0);
  EXPECT(find(body.str(), "<button class=\"copy\" type=\"button\" aria-label=\"Copy code\">") >= 0);
  EXPECT(find(body.str(), "<span>Copy</span>") < 0);
  EXPECT(find(body.str(), "<div class=\"callout tip\"><svg class=\"i\" aria-hidden=\"true\"><use href=\"#i-lightbulb\"></use></svg>") >= 0);

  Ctx c;
  c.site = &s;
  c.icons = (1ull << (u32)Icon::Info) | (1ull << (u32)Icon::Lightbulb);
  String sprite;
  write_sprite(c, sprite);
  EXPECT(find(sprite.str(), "id=\"i-lightbulb\"") >= 0);
  EXPECT(find(sprite.str(), "fill=\"var(--icon-fill, currentColor)\"") >= 0);
  EXPECT(find(sprite.str(), "fill-opacity=\"var(--icon-fill-opacity, .18)\"") >= 0);
  EXPECT(find(sprite.str(), "stroke=\"var(--icon-stroke, currentColor)\"") >= 0);
  EXPECT(find(s.token_css.str(), "--input: #E4E4E7;") >= 0);
  EXPECT(find(s.token_css.str(), "--radius: 0.625rem;") >= 0);
  EXPECT(find(s.token_css.str(), "--primary: #3B82F6;") >= 0);
  EXPECT(find(s.token_css.str(), "--tok-c: #6a737d;") >= 0);
  EXPECT(find(s.token_css.str(), "--tok-k: #d73a49;") >= 0);
  EXPECT(find(s.token_css.str(), "--tok-k: #f97583;") >= 0);
  EXPECT(find(s.token_css.str(), "pre .c { color: var(--tok-c); }\n") >= 0);
  EXPECT(find(s.token_css.str(), "pre .r { color: var(--tok-r); }\n") >= 0);
  EXPECT(find(css, "color-mix(in oklab, var(--muted-foreground) 85%, transparent)") >= 0);
  EXPECT(find(css, "color-mix(in oklab, var(--muted-foreground) 70%, transparent)") >= 0);
  EXPECT(find(css, "border-left: 2px dashed var(--tone);") >= 0);
  EXPECT(find(css, "--tone: #3b82f6;") >= 0);
  EXPECT(find(css, "--tone: #10b981;") >= 0);
  EXPECT(find(css, "--tone: #f59e0b;") >= 0);
  EXPECT(find(css, "--tone: #ef4444;") >= 0);
}

TEST(docsite_bundled_fonts_match_inter_and_jetbrains_mono_weights_and_lightbox) {
  text::FontCollection* fc = text::fonts_create_system();
  REQUIRE(fc != nullptr);
  for (Str path : image_key::kDocshotFonts) {
    text::Generic fam = starts_with(path, "tools/docsite/assets/fonts/JetBrainsMono")
                            ? text::Generic::Mono
                            : text::Generic::Sans;
    EXPECT(text::fonts_add(fc, fam, false, path));
  }
  EXPECT_EQ(text::fonts_family_name(fc, text::Generic::Sans), "Inter");
  EXPECT_EQ(text::fonts_family_name(fc, text::Generic::Mono), "JetBrains Mono");

  static constexpr text::Generic kFamilies[] = {text::Generic::Sans, text::Generic::Mono};
  static constexpr u16 kWeights[] = {400, 500, 600, 700};
  for (text::Generic fam : kFamilies) {
    const text::Font* prev = nullptr;
    for (u16 w : kWeights) {
      text::FaceRef r = text::fonts_match(fc, {.family = fam, .weight = w, .italic = false});
      REQUIRE(r.font != nullptr);
      EXPECT_EQ(r.font->weight, w);
      EXPECT_EQ(r.synth, text::SynthNone);
      EXPECT(r.font != prev);
      prev = r.font;
    }
  }
  // System fallback stays intact for non-latin symbols (U+2192 RIGHTWARDS ARROW).
  text::FaceRef primary = text::fonts_match(fc, {.family = text::Generic::Sans, .weight = 400, .italic = false});
  text::FaceRef arrow = text::fonts_fallback(fc, {.family = text::Generic::Sans, .weight = 400, .italic = false}, primary, 0x2192);
  REQUIRE(arrow.font != nullptr);
  EXPECT(arrow.font != primary.font);
  EXPECT(text::font_glyph(*arrow.font, 0x2192) != 0);
  text::fonts_destroy(fc);

  // Each static TTF must expose a distinct OpenType PostScript name (name[6]) and unique ID
  // (name[3]) so CoreText on macOS does not collide weight instances of the same family.
  auto read_be16 = [](const u8* p) -> u32 { return ((u32)p[0] << 8) | (u32)p[1]; };
  auto read_be32 = [](const u8* p) -> u32 {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
  };
  auto sfnt_name = [&](Str path, u32 target_id) -> String {
    Array<u8> raw;
    if (!file_read(path, &raw) || raw.len < 12) return {};
    u32 ntabs = read_be16(raw.data + 4);
    if (raw.len < 12 + (usize)ntabs * 16) return {};
    u32 name_off = 0, name_len = 0;
    for (u32 i = 0; i < ntabs; ++i) {
      const u8* r = raw.data + 12 + (usize)i * 16;
      if (r[0] == 'n' && r[1] == 'a' && r[2] == 'm' && r[3] == 'e') {
        name_off = read_be32(r + 8);
        name_len = read_be32(r + 12);
        break;
      }
    }
    if (!name_off || name_len < 6 || (usize)name_off + name_len > raw.len) return {};
    const u8* tbl = raw.data + name_off;
    u32 count = read_be16(tbl + 2);
    u32 str_off = read_be16(tbl + 4);
    if (6 + (usize)count * 12 > name_len || str_off > name_len) return {};
    for (u32 i = 0; i < count; ++i) {
      const u8* rec = tbl + 6 + (usize)i * 12;
      u32 plat = read_be16(rec);
      u32 nid = read_be16(rec + 6);
      u32 len = read_be16(rec + 8);
      u32 off = read_be16(rec + 10);
      if (nid != target_id || (usize)str_off + off + len > name_len) continue;
      const u8* s = tbl + str_off + off;
      String out;
      if (plat == 3 && len % 2 == 0) {
        for (u32 j = 0; j < len; j += 2) {
          char c = (char)s[j + 1];
          out.append(Str(&c, 1));
        }
      } else {
        out.append(Str((const char*)s, len));
      }
      return out;
    }
    return {};
  };
  static constexpr Str kExpectedPsNames[IW_COUNT(image_key::kDocshotFonts)] = {
      "Inter-Regular",        "Inter-Medium",        "Inter-SemiBold",        "Inter-Bold",
      "JetBrainsMono-Regular", "JetBrainsMono-Medium", "JetBrainsMono-SemiBold", "JetBrainsMono-Bold",
  };
  for (usize i = 0; i < IW_COUNT(image_key::kDocshotFonts); ++i) {
    String ps = sfnt_name(image_key::kDocshotFonts[i], 6);
    String uid = sfnt_name(image_key::kDocshotFonts[i], 3);
    EXPECT_EQ(ps.str(), kExpectedPsNames[i]);
    EXPECT(find(uid.str(), kExpectedPsNames[i]) >= 0);
  }

  Array<u8> css_bytes, js_bytes;
  REQUIRE(file_read("tools/docsite/site.css", &css_bytes));
  REQUIRE(file_read("tools/docsite/site.js", &js_bytes));
  Str css((const char*)css_bytes.data, css_bytes.len);
  Str js((const char*)js_bytes.data, js_bytes.len);
  EXPECT(find(css, ".lightbox::backdrop") >= 0);
  EXPECT(find(css, "padding: 44px 20px 20px;") >= 0);
  EXPECT(find(css, "max-width: min(calc(100vw - 74px), 1280px);") >= 0);
  EXPECT(find(css, "cursor: zoom-in;") >= 0);
  EXPECT(find(js, "openLightbox") >= 0);
  EXPECT(find(js, "closeLightbox(false)") >= 0);
  EXPECT(find(js, "!(lb && lb.open)") >= 0);
  EXPECT(find(js, ".stage img, .shots img") >= 0);
}

}  // namespace iw::test_docsite
#endif
