// The documentation site generator (#392), one unity build: the library parts it reads and writes
// with, then the site's parts (docsite.h).
//   docsite plan <dir> [--site <dir>]                      writes the C++ of the pages' fences and their jobs into dir;
//                                                          with --site, the job that renders the fences' images into
//                                                          that folder's img/ (claimed for the site first)
//   docsite pages <dir> --commit <sha> [--errors <file>]   writes the site and its search index into dir, a folder of
//                                                          its own (folder.cpp)
//   docsite check <dir> (--docs <dir> | --noimages)        reads the site in dir back and checks it; with --docs (the
//                                                          plan's dir), also its images' keys
//   docsite check <dir> --inventory                        prints what a reader meets on each page of the site in dir
//                                                          (#395): its code blocks, the words after them, its images
//                                                          and the names its code uses that its prose leaves out
#include "base/base.cpp"
#include "format/json.cpp"
#include "format/markdown.cpp"
#include "format/dom.cpp"
#include "text/syntax.cpp"

#include "nav.cpp"
#include "page.cpp"
#include "fence.cpp"
#include "api.cpp"
#include "frame.cpp"
#include "check.cpp"
#include "search.cpp"
#include "folder.cpp"

#include <stdio.h>
#include <stdlib.h>

#if !IW_OS_WINDOWS
#error "docsite reads and writes the disk through Win32 (build.bat docs)"
#endif

namespace iw::docsite {

// ---------------------------------------------------------------------------------------------
// The file system

bool fs_read(Str path, String* out) {
  Array<u8> data;
  if (!file_read(path, &data)) return false;
  out->clear();
  out->append(Str((const char*)data.data, data.len));
  return true;
}

bool fs_write(Str path, Str data) {
  Str dir = dir_of(path);
  if (dir.len() && !dir_create(dir)) return false;
  return file_write(path, data.ptr, data.len());
}

bool fs_make_dir(Str path) { return dir_create(path); }

PathKind fs_kind(Str path) {
  ArenaScope scope(scratch());
  DWORD attrs = GetFileAttributesW(utf8_to_wide(scratch(), path));
  if (attrs == INVALID_FILE_ATTRIBUTES) return PathKind::None;
  return attrs & FILE_ATTRIBUTE_DIRECTORY ? PathKind::Dir : PathKind::File;
}

// Removes the folders of rel below root, deepest first, while they are empty.
static void remove_empty_dirs(Str root, Str rel) {
  for (Str d = dir_of(rel); d.len(); d = dir_of(d)) {
    String path(root);
    path.append('/');
    path.append(d);
    ArenaScope scope(scratch());
    if (!RemoveDirectoryW(utf8_to_wide(scratch(), path.str()))) return;
  }
}

bool fs_remove(Str root, Str rel) {
  String path(root);
  path.append('/');
  path.append(rel);
  {
    ArenaScope scope(scratch());
    if (!DeleteFileW(utf8_to_wide(scratch(), path.str()))) return false;
  }
  remove_empty_dirs(root, rel);
  return true;
}

bool fs_list(Str dir, Array<String>* files, Array<String>* links) { return disk_list(dir, files, links); }

bool fs_is_link(Str path) { return disk_is_link(path); }

bool fs_rename_case(Str root, Str path) {
  String want(root), from;
  for (usize at = 0; at < path.len();) {
    isize slash = find(path, '/', at);
    usize end = slash < 0 ? path.len() : (usize)slash;
    Str part = sub(path, at, end - at);
    usize parent = want.len() + 1;
    want.append('/');
    want.append(part);
    at = end + 1;
    // FindFirstFileW finds the name in any case and gives the one the disk has.
    ArenaScope scope(scratch());
    WIN32_FIND_DATAW data;
    HANDLE h = FindFirstFileW(utf8_to_wide(scratch(), want.str()), &data);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    char name[4 * MAX_PATH];
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data.cFileName, -1, name, sizeof name, nullptr, nullptr);
    if (n <= 0) return false;
    if (Str(name, (usize)n - 1) == part) continue;
    from.clear();
    from.append(sub(want.str(), 0, parent));
    from.append(Str(name, (usize)n - 1));
    if (!MoveFileW(utf8_to_wide(scratch(), from.str()), utf8_to_wide(scratch(), want.str()))) return false;
  }
  return true;
}

// ---------------------------------------------------------------------------------------------
// docsite pages

// The site's own files, copied with line feeds only so the site is the same from any checkout.
static constexpr Str kAssets[] = {"site.css", "site.js", "FONTS-LICENSE.txt"};
// Binary site assets copied byte-for-byte without line-ending normalization.
static constexpr Str kBinaryAssets[] = {
    "inter-latin-wght-normal.woff2",
    "jetbrains-mono-latin-wght-normal.woff2",
};

bool build_site(Site& s, Str dir, Str errors) {
  if (!load_site(s) || !load_assets(s)) return false;
  u32 mistakes = 0;
  for (Page& p : s.pages) {
    if (p.kind == PageKind::Api) scan_api_page(s, p);
    else scan_page(s, p);
    for (const Fence& f : p.fences) mistakes += f.info.mistake.len() ? 1 : 0;
  }
  if (s.log.errors) return false;
  // The mistake fences show the compiler's errors, which build.bat docs keeps from docsite plan's jobs.
  if (mistakes) {
    String output;
    if (!errors.len())
      report(s.log, "docsite", 0,
             "the pages have mistake= fences: pass --errors with the compiler's output for them (build.bat docs does)");
    else if (!fs_read(errors, &output)) report(s.log, errors, 0, "cannot read the file");
    else match_mistakes(s, errors, output.str());
    if (s.log.errors) return false;
  }
  // The folder must be the site's before a file is written there: the end removes the files the site
  // does not have.
  if (!claim_folder(s.log, dir)) return false;
  HashMap<Str, u32> written;
  Array<String> outputs;
  auto write = [&](Str rel, Str data) { write_output(s.log, dir, outputs, rel, data); };
  String body, html;
  u32 markdown = 0, symbols = 0;
  for (u32 i = 0; i < s.pages.len; i++) {
    Page& p = s.pages[i];
    Ctx c;
    c.site = &s;
    c.page = &p;
    c.index = i;
    for (char ch : p.url.str())
      if (ch == '/') c.root.append("../");
    body.clear();
    html.clear();
    if (p.kind == PageKind::Api) {
      render_api_page(c, body);
      symbols += s.api[p.header].symbols.len;
    } else {
      render_page(c, body);
      markdown++;
    }
    write_frame(c, body.str(), html);
    write(p.url.str(), html.str());
  }
  // The search index: what site.js searches, loaded on the first search.
  html.clear();
  u32 entries = write_search_index(s, html), index_kb = (u32)(html.len() + 1023) / 1024;
  write("search-index.js", html.str());
  for (Str asset : kAssets) {
    String src("tools/docsite/"), raw, text;
    src.append(asset);
    if (!fs_read(src.str(), &raw)) {
      report(s.log, src.str(), 0, "cannot read the file");
      continue;
    }
    // site.css starts with the colors of src/ui/theme.cpp.
    if (asset == "site.css") text.append(s.token_css.str());
    normalize_text(text, raw.str());
    write(asset, text.str());
  }
  for (Str asset : kBinaryAssets) {
    String src("tools/docsite/"), data;
    src.append(asset);
    if (!fs_read(src.str(), &data)) report(s.log, src.str(), 0, "cannot read the file");
    else write(asset, data.str());
  }
  for (const FileItem& f : s.files) {
    String data;
    if (!fs_read(f.src.str(), &data)) report(s.log, f.src.str(), 0, "cannot read the file");
    else write(f.path.str(), data.str());
  }
  // A page that was renamed or removed must not stay behind, nor an image no fence has now. docshot
  // keeps the images' keys in img/keys.txt.
  for (const String& o : outputs) written.set(o.str(), 1);
  Array<String> images;
  for (const Page& p : s.pages)
    for (const Fence& f : p.fences)
      for (const Shot& shot : f.shots)
        for (u32 mode = 0; mode < 2; mode++) shot_file(p, shot, mode == 1, images.push({}));
  for (const String& i : images) written.set(i.str(), 1);
  if (images.len) written.set("img/keys.txt", 1);
  u32 removed = clean_folder(s.log, dir, written);
  // A site with errors gets main's "docsite pages: 1 error" under them instead: these counts above the errors read as a
  // site that was made.
  if (!s.log.errors)
    printf("docsite pages: %u pages (%u markdown, %u API with %u symbols), %u links, %u search entries (%u KB), %u files "
           "removed\n",
           s.pages.len, markdown, s.pages.len - markdown, symbols, s.links, entries, index_kb, removed);
  return s.log.errors == 0;
}

// ---------------------------------------------------------------------------------------------
// docsite plan

// build.bat docs sets the compiler and its flags before it runs the plan. site: the site's folder, whose
// img/ the docshot job renders the images into before docsite pages runs (so the plan claims the folder
// first), or empty for no images job.
static bool plan(Site& s, Str dir, Str site) {
  static const char* const kVars[] = {"CC", "FLAGS", "DOCS_RELEASE_FLAGS", "RTFLAGS", "LFLAGS", "GUI"};
  Str v[IW_COUNT(kVars)];
  for (u32 i = 0; i < IW_COUNT(kVars); i++) {
    v[i] = cstr(getenv(kVars[i]));
    if (!v[i].len()) report(s.log, "docsite", 0, "docsite plan runs from build.bat docs: %s is not set", kVars[i]);
  }
  if (s.log.errors || !load_site(s)) return false;
  for (Page& p : s.pages) {
    if (p.kind == PageKind::Api) scan_api_page(s, p);
    else scan_page(s, p);
  }
  if (s.log.errors) return false;
  String images;
  if (site.len()) {
    if (!claim_folder(s.log, site)) return false;
    images.appendf("%.*s/img", (int)site.len(), site.ptr);
  }
  String lflags(v[4]);
  lflags.append(' ');
  lflags.append(v[5]);
  BuildFlags flags;
  flags.cc = v[0];
  flags.debug = v[1];
  flags.release = v[2];
  flags.link = v[3];
  flags.lflags = lflags.str();
  PlanCounts n;
  bool ok = plan_site(s, dir, flags, images.str(), n);
  printf("docsite plan: %u page units, %u programs, %u mistake fences, %u images, %u jobs; %u files written\n", n.units,
         n.programs, n.mistakes, n.shots, n.jobs, n.written);
  return ok;
}

// ---------------------------------------------------------------------------------------------
// docsite check --docs

// The images' keys, from the pages and the deps files the jobs of docsite plan <docs> wrote. s is a Site of its own:
// load_site stops at any error in its log, check_site's too.
static bool check_keys(Site& s, Str dir, Str docs, CheckCounts& n) {
  if (!load_site(s)) return false;
  for (Page& p : s.pages) {
    if (p.kind == PageKind::Api) scan_api_page(s, p);
    else scan_page(s, p);
  }
  if (s.log.errors) return false;
  image_key::Stamps st;
  ImageStamps stamps;
  String library, own, unit, obj, deps;
  bool shots = false;
  for (const Page& p : s.pages) {
    u64 stamp = 0;
    bool has = false;
    for (const Fence& f : p.fences) has = has || f.shots.len;
    if (has) {
      unit_name(p, unit);
      obj.clear();
      obj.appendf("obj/debug/%s.obj", unit.c_str());
      deps_file(docs, obj.str(), deps);
      if (!image_key::deps_stamp(st, deps.str(), stamp))
        report(s.log, deps.str(), 0, "cannot read the file, which build.bat docs writes");
    }
    shots = shots || has;
    stamps.units.push(stamp);
  }
  deps_file(docs, "inkwell.obj", library);
  deps_file(docs, "obj/docshot.obj", own);
  if (shots && !image_key::env_stamp(st, library.str(), own.str(), stamps.env))
    report(s.log, docs, 0, "cannot read %s or %s, which build.bat docs writes", library.c_str(), own.c_str());
  if (s.log.errors) return false;
  return check_images(s, dir, stamps, n);
}

}  // namespace iw::docsite

int main(int argc, char** argv) {
  using namespace iw;
  using namespace iw::docsite;
  Site s;
  if (!folder_args_ok(s.log, argc, argv)) {
    fputs(s.log.text.c_str(), stdout);
    return 1;
  }
  Str cmd = argc > 1 ? cstr(argv[1]) : Str();
  String dir(argc > 2 ? cstr(argv[2]) : Str());
  for (u32 i = 0; i < dir.len(); i++)
    if (dir.buf.data[i] == '\\') dir.buf.data[i] = '/';
  bool ok = false;
  bool errors = argc == 7 && cstr(argv[5]) == "--errors";
  if ((argc == 5 || errors) && cmd == "pages" && cstr(argv[3]) == "--commit") {
    s.commit = cstr(argv[4]);
    bool hex = s.commit.len() == 40;
    for (char ch : s.commit) hex = hex && ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'));
    String path(errors ? cstr(argv[6]) : Str());
    for (u32 i = 0; i < path.len(); i++)
      if (path.buf.data[i] == '\\') path.buf.data[i] = '/';
    if (!hex) report(s.log, "docsite", 0, "--commit takes a full commit id (git rev-parse HEAD)");
    else {
      s.dir = dir.str();
      ok = build_site(s, dir.str(), path.str());
    }
  } else if ((argc == 3 || (argc == 5 && cstr(argv[3]) == "--site")) && cmd == "plan") {
    String site(argc == 5 ? cstr(argv[4]) : Str());
    for (u32 i = 0; i < site.len(); i++)
      if (site.buf.data[i] == '\\') site.buf.data[i] = '/';
    ok = plan(s, dir.str(), site.str());
  } else if (cmd == "check" && ((argc == 4 && cstr(argv[3]) == "--noimages") || (argc == 5 && cstr(argv[3]) == "--docs"))) {
    CheckCounts n;
    bool images = argc == 5;
    ok = check_site(s, dir.str(), images, n);
    if (images) {
      String docs(cstr(argv[4]));
      for (u32 i = 0; i < docs.len(); i++)
        if (docs.buf.data[i] == '\\') docs.buf.data[i] = '/';
      Site src;
      ok = check_keys(src, dir.str(), docs.str(), n) && ok;
      s.log.text.append(src.log.text.str());
      s.log.errors += src.log.errors;
    }
    printf("docsite check: %u pages, %u files, %u links, %u anchors, %u external links, %u search entries", n.pages, n.files,
           n.links, n.anchors, n.external, n.entries);
    if (images) printf(", %u image keys", n.images);
    printf("\n");
  } else if (argc == 4 && cmd == "check" && cstr(argv[3]) == "--inventory") {
    String out;
    InventoryCounts n;
    ok = inventory_site(s, dir.str(), out, n);
    fputs(out.c_str(), stdout);
    printf("docsite check --inventory: %u pages, %u with code blocks, %u of those with no image\n"
           "  code blocks: %u, %u followed by fewer than %u words before the next block or heading\n"
           "  blocks that draw UI: %u, %u with no image\n"
           "  words: %u\n"
           "  names the code uses that the prose never has: %u on %u pages\n"
           "  names the prose has only after the first block using them: %u on %u pages\n",
           n.pages, n.code_pages, n.code_pages_no_image, n.blocks, n.thin, kExplained, n.ui, n.ui_no_image, n.words,
           n.unexplained, n.unexplained_pages, n.late, n.late_pages);
  } else {
    fprintf(stderr, "usage: docsite plan <dir> [--site <dir>]\n"
                    "       docsite pages <dir> --commit <sha> [--errors <file>]\n"
                    "       docsite check <dir> (--docs <dir> | --noimages | --inventory)\n");
    return 2;
  }
  fputs(s.log.text.c_str(), stdout);
  if (s.log.errors) printf("docsite %.*s: %u error%s\n", (int)cmd.len(), cmd.ptr, s.log.errors, s.log.errors == 1 ? "" : "s");
  return ok ? 0 : 1;
}
