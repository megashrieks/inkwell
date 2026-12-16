// Included after fonts.cpp to exercise discovery with only test-owned files.
#include <errno.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace iw::test_linux_font_discovery {

struct TestFace {
  int fd = memfd_create("inkwell-font", MFD_CLOEXEC);
  String path;
  explicit TestFace(u8 width, bool italic = false) {
    Array<u8> bytes;
    bytes.append(test_text::kCffFont, sizeof test_text::kCffFont);
    u32 os2 = test_text::table_offset(bytes, 0x4f532f32);
    if (!os2 || fd < 0) return;
    bytes[os2 + 7] = width;
    if (italic) bytes[os2 + 63] |= 1;  // fsSelection.ITALIC
    if (write(fd, bytes.data, bytes.len) == (ssize_t)bytes.len) path.appendf("/proc/self/fd/%d", fd);
  }
  ~TestFace() { if (fd >= 0) close(fd); }
};

struct Discovery {
  text::FontCollection* c = text::fonts_create_system();
  text::fontsx::Family& family = *c->fallbacks.last();
  Discovery() { c->scanned = true; }  // Never discover host files alongside these fixtures.
  ~Discovery() { text::fonts_destroy(c); }
  void add(TestFace& file, Str prefix) { text::fontsx::add_file(c, family, file.path.str(), prefix); }
  const text::Font* match() {
    auto* f = text::fontsx::match_family(c, family, {});
    return f ? &f->font : nullptr;
  }
};

// Two faces share the original outline fixture's metrics. Replace the outline with a color
// bitmap marker (not a decodable strike). Only index 1 is an eligible bitmap-only face.
struct BitmapCollection {
  enum Kind { Cbdt, Sbix };
  int fd = memfd_create("inkwell-emoji", MFD_CLOEXEC);
  String path;
  explicit BitmapCollection(Kind kind) {
    Array<u8> bytes;
    const u8* original = test_text::kCffFont;
    u32 count = test_text::be16(original + 4), dir_size = 12 + count * 16;
    u32 data = 20 + 2 * dir_size;
    bytes.resize(data);
    bytes.append(original, sizeof test_text::kCffFont);
    u32 cmap = bytes.len;
    const u8 mapping[] = {0, 0, 0, 1, 0, 3, 0, 10, 0, 0, 0, 12, 0, 12, 0, 0, 0, 0, 0, 28,
                          0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0xf4, 0x4d, 0, 1, 0xf4, 0x4d, 0, 0, 0, 1};
    bytes.append(mapping, sizeof mapping);
    auto word = [&](u32 at, u32 v) {
      for (u32 i = 0; i < 4; i++) bytes[at + i] = (u8)(v >> (24 - 8 * i));
    };
    word(0, text::ot_tag('t', 't', 'c', 'f'));
    word(4, 0x10000);
    word(8, 2);
    for (u32 face = 0; face < 2; face++) {
      u32 dir = 20 + face * dir_size;
      word(12 + face * 4, dir);
      memcpy(bytes.data + dir, original, dir_size);
      word(dir, 0x10000);
      for (u32 i = 0; i < count; i++) {
        u32 rec = dir + 12 + i * 16;
        u32 tag = test_text::be32(bytes.data + rec);
        word(rec + 8, data + test_text::be32(bytes.data + rec + 8));
        if (tag == text::ot_tag('C', 'F', 'F', ' ') && (kind == Cbdt || face))
          word(rec, kind == Cbdt ? text::ot_tag('C', 'B', 'D', 'T') : text::ot_tag('s', 'b', 'i', 'x'));
        if (tag == text::ot_tag('p', 'o', 's', 't')) {
          if (kind == Cbdt && face) word(rec, text::ot_tag('C', 'B', 'L', 'C'));
          if (kind == Sbix && !face) word(rec, text::ot_tag('s', 'b', 'i', 'x'));
        }
        if (tag == text::ot_tag('c', 'm', 'a', 'p')) {
          word(rec + 8, cmap);
          word(rec + 12, sizeof mapping);
        }
      }
    }
    if (fd >= 0 && write(fd, bytes.data, bytes.len) == (ssize_t)bytes.len)
      path.appendf("/proc/self/fd/%d", fd);
  }
  ~BitmapCollection() { if (fd >= 0) close(fd); }
};

TEST(fonts_linux_bitmap_discovery) {
  BitmapCollection bitmap(BitmapCollection::Cbdt), sbix(BitmapCollection::Sbix);
  TestFace outline(5);
  REQUIRE(bitmap.path.len() && sbix.path.len() && outline.path.len());
  Discovery d;
  const String* files[] = {&bitmap.path, &outline.path, &sbix.path};
  for (auto* path : files) d.c->files.emplace().append(path->str());
  d.add(outline, "Inkwell CFF Test");
  auto ordinary = text::fonts_fallback(d.c, {}, {}, 'A');
  REQUIRE(ordinary.font);
  EXPECT(!text::fonts_fallback(d.c, {}, {}, 0x1f44d).font);

  struct Hits {
    Str cbdt, sbix;
    u32 count = 0, mask = 0;
  } hits{bitmap.path.str(), sbix.path.str()};
  auto visit = [](void* ctx, Str path, u32 index) {
    auto& h = *static_cast<Hits*>(ctx);
    h.count++;
    if (index == 1) h.mask |= path == h.cbdt ? 1u : path == h.sbix ? 2u : 0u;
  };
  text::bitmap_discovery::enumerate(d.c, 0x1f525, visit, &hits);
  EXPECT_EQ(hits.count, 0u);
  text::bitmap_discovery::enumerate(d.c, 0x1f44d, visit, &hits);
  EXPECT_EQ(hits.count, 2u);
  EXPECT_EQ(hits.mask, 3u);
  EXPECT(text::fonts_fallback(d.c, {}, {}, 'A') == ordinary);
  EXPECT(!text::fonts_fallback(d.c, {}, {}, 0x1f44d).font);
  EXPECT_EQ(text::fonts_stats(d.c).faces_loaded, 1u);
}

TEST(fonts_linux_fallback_width) {
  TestFace narrow(4), normal(5);
  REQUIRE(narrow.path.len() && normal.path.len());
  Discovery only;
  only.add(narrow, "Inkwell CFF Test");
  REQUIRE(only.match());
  EXPECT_EQ(only.match()->width, 4);
  const bool orders[] = {false, true};
  for (bool normal_first : orders) {
    Discovery both;
    both.add(normal_first ? normal : narrow, "Inkwell CFF Test");
    both.add(normal_first ? narrow : normal, "Inkwell CFF Test");
    REQUIRE(both.match());
    EXPECT_EQ(both.match()->width, 5);
  }
}

TEST(fonts_linux_fallback_family_name) {
  TestFace file(5);
  REQUIRE(file.path.len());
  Discovery d;
  d.add(file, "Inkwell CFF Other");
  EXPECT(!d.match());
  d.add(file, "inkWELL-CffTest");
  REQUIRE(d.match());
  EXPECT(text::font_glyph(*d.match(), 'A') != 0);
}

TEST(fonts_linux_fallback_covering_width) {
  TestFace normal(5), narrow(4), slanted(7, true);
  Discovery d;
  TestFace* files[] = {&normal, &narrow, &slanted};
  for (auto* file : files) d.add(*file, "Inkwell CFF Test");
  REQUIRE_EQ(d.family.faces.len, 3u);
  d.family.faces[0]->font.ascii['A'] = 0;  // Normal face lacks A; both alternate widths cover it.
  for (int repeat = 0; repeat < 2; repeat++) {
    for (int italic = 0; italic <= 1; italic++) {
      auto f = text::fonts_fallback(d.c, {.italic = italic != 0}, {}, 'A');
      REQUIRE(f.font);
      EXPECT_EQ(f.font->width, italic ? 7 : 4);
      EXPECT(text::font_glyph(*f.font, 'A') != 0);
    }
  }
}

TEST(fonts_linux_fallback_requested_generic_width) {
  TestFace normal(5), narrow(4);
  const text::Generic families[] = {text::Generic::Serif, text::Generic::Mono};
  for (auto generic : families) {
    Discovery d;
    auto& family = d.c->generic[(u32)generic];
    text::fontsx::add_file(d.c, family, normal.path.str(), "Inkwell CFF Test");
    text::fontsx::add_file(d.c, family, narrow.path.str(), "Inkwell CFF Test");
    REQUIRE_EQ(family.faces.len, 2u);
    family.faces[0]->font.ascii['A'] = 0;
    // Serif has no other fallback. Mono also has a covering face later in the chain.
    if (generic == text::Generic::Mono) d.add(normal, "Inkwell CFF Test");
    text::FontStyle style{.family = generic};
    auto primary = text::fonts_match(d.c, style);
    REQUIRE(primary.font == &family.faces[0]->font && !text::font_glyph(*primary.font, 'A'));
    for (int repeat = 0; repeat < 2; repeat++) {
      auto resolved = text::fonts_fallback(d.c, style, primary, 'A');
      EXPECT(resolved.font == &family.faces[1]->font);
      EXPECT(resolved.font && text::font_glyph(*resolved.font, 'A') != 0);
      EXPECT_EQ(text::fonts_stats(d.c).fallback_chars, 1u);
    }
  }
}

TEST(fonts_linux_fallback_tied_widths) {
  TestFace narrow(4), wide(7);
  for (int i = 0; i < 2; i++) {
    Discovery d;
    d.add(i ? narrow : wide, "Inkwell CFF Test");
    d.add(i ? wide : narrow, "Inkwell CFF Test");
    REQUIRE(d.match());
    EXPECT_EQ(d.match()->width, 4);
  }
}

TEST(fonts_linux_fallback_explicit_style) {
  TestFace normal(5), italic(4, true);
  Discovery d;
  REQUIRE(text::fonts_add(d.c, text::Generic::Sans, false, normal.path.str()));
  REQUIRE(text::fonts_add(d.c, text::Generic::Sans, false, italic.path.str()));
  auto selected = text::fonts_match(d.c, {.italic = true});
  REQUIRE(selected.font);
  EXPECT(selected.font->italic && selected.font->width == 4 && selected.synth == text::SynthNone);
}

TEST(fonts_linux_conf_dirs_and_color_emoji_fallback) {
  // Create a test-owned directory under TMPDIR (or cwd) without touching /tmp.
  String root;
  const char* tmp = getenv("TMPDIR");
  if (tmp && *tmp) {
    root.append(cstr(tmp));
  } else {
    char cwd[1024];
    REQUIRE(getcwd(cwd, sizeof cwd));
    root.append(cstr(cwd));
  }
  root.appendf("/iw-test-emoji-%d", (int)getpid());
  REQUIRE(mkdir(root.c_str(), 0700) == 0 || errno == EEXIST);
  struct Cleanup {
    String dir;
    Array<String> files;
    String old_fc;
    bool had_fc = false;
    ~Cleanup() {
      if (had_fc) setenv("FONTCONFIG_FILE", old_fc.c_str(), 1);
      else unsetenv("FONTCONFIG_FILE");
      for (const String& f : files) unlink(f.c_str());
      rmdir(dir.c_str());
    }
  } cleanup;
  cleanup.dir.append(root.str());
  if (const char* fc = getenv("FONTCONFIG_FILE")) {
    cleanup.had_fc = true;
    cleanup.old_fc.append(cstr(fc));
  }

  // FONTCONFIG_FILE <dir> elements are parsed while XML comments are ignored.
  String conf_path;
  conf_path.append(root.str());
  conf_path.append("/fonts.conf");
  String conf_xml;
  conf_xml.append("<!-- <dir>/nonexistent/commented</dir> -->\n<fontconfig><dir>");
  conf_xml.append(root.str());
  conf_xml.append("</dir></fontconfig>\n");
  REQUIRE(file_write(conf_path.str(), conf_xml.c_str(), conf_xml.len()));
  cleanup.files.push(move(conf_path));
  REQUIRE_EQ(setenv("FONTCONFIG_FILE", cleanup.files.last().c_str(), 1), 0);
  Array<String> dirs;
  text::fontsx::font_dirs(&dirs);
  bool saw_root = false, saw_commented = false;
  for (const String& d : dirs) {
    if (d.str() == root.str()) saw_root = true;
    if (d.str() == "/nonexistent/commented") saw_commented = true;
  }
  EXPECT(saw_root);
  EXPECT(!saw_commented);

  // Lazy discovery finds non-Noto color fonts of every supported table format only on emoji miss.
  const test_color_emoji::Kind kinds[] = {test_color_emoji::Colr, test_color_emoji::Cbdt, test_color_emoji::Sbix};
  const char* names[] = {"custom_colr.ttf", "custom_cbdt.ttf", "custom_sbix.ttf"};
  TestFace outline(5);
  REQUIRE(outline.path.len());
  for (u32 i = 0; i < IW_COUNT(kinds); i++) {
    test_color_emoji::ColorFont cf(kinds[i]);
    String font_path;
    font_path.append(root.str());
    font_path.append('/');
    font_path.append(cstr(names[i]));
    REQUIRE(file_write(font_path.str(), cf.bytes.data, cf.bytes.len));
    cleanup.files.push(move(font_path));

    Discovery d;
    d.c->files.emplace().append(cleanup.files.last().str());
    d.add(outline, "Inkwell CFF Test");
    auto ordinary = text::fonts_fallback(d.c, {}, {}, 'A');
    REQUIRE(ordinary.font);
    EXPECT(!d.c->color_fallback_scanned);
    EXPECT_EQ(text::fonts_stats(d.c).faces_loaded, 1u);

    auto emoji = text::fonts_fallback(d.c, {}, {}, test_color_emoji::kThumbsUp);
    REQUIRE(emoji.font);
    EXPECT(d.c->color_fallback_scanned);
    EXPECT(emoji.font->color != 0);
    EXPECT(text::font_glyph(*emoji.font, test_color_emoji::kThumbsUp) != 0);
    EXPECT_EQ(text::fonts_stats(d.c).faces_loaded, 2u);
  }
}

// MEDIUM #1: has_color_table clamps table lengths past EOF like find_table, requires v3 on both
// CBLC and CBDT, and matches ColrLayers::find on COLR/CPAL header validation.
TEST(fonts_linux_has_color_table_validation_and_clamping) {
  auto move_table_to_eof_with_overlen = [](Array<u8>& bytes, u32 tag, u32 extra_len) {
    u32 count = test_text::be16(bytes.data + 4);
    for (u32 i = 0; i < count; i++) {
      u32 rec = 12 + 16 * i;
      if (test_color_emoji::get32(bytes.data + rec) != tag) continue;
      u32 off = test_color_emoji::get32(bytes.data + rec + 8);
      u32 len = test_color_emoji::get32(bytes.data + rec + 12);
      u32 new_off = bytes.len;
      Array<u8> copy;
      copy.append(bytes.data + off, len);
      bytes.append(copy.data, copy.len);
      test_color_emoji::set32(bytes.data + rec + 8, new_off);
      test_color_emoji::set32(bytes.data + rec + 12, len + extra_len);
      return;
    }
    REQUIRE(false);
  };

  // Clamping: table at EOF declaring padded length (+2 past EOF) still loads and is discovered.
  {
    const test_color_emoji::Kind kinds[] = {test_color_emoji::Colr, test_color_emoji::Cbdt, test_color_emoji::Sbix};
    const u32 tags[] = {text::ot_tag('C', 'O', 'L', 'R'), text::ot_tag('C', 'B', 'L', 'C'), text::ot_tag('s', 'b', 'i', 'x')};
    for (u32 i = 0; i < IW_COUNT(kinds); i++) {
      test_color_emoji::ColorFont cf(kinds[i]);
      move_table_to_eof_with_overlen(cf.bytes, tags[i], 2);
      text::Font f;
      REQUIRE(text::font_init(&f, cf.bytes.data, cf.bytes.len, 0));
      EXPECT(f.color != 0);
      text::font_unload(&f);
      EXPECT(text::fontsx::has_color_table(cf.bytes.data, cf.bytes.len, 0));
    }
  }

  // EBLC v2 and mismatched CBDT v2 must be rejected.
  {
    Array<test_color_emoji::Table> extra;
    test_color_emoji::cbdt_tables(extra);
    test_color_emoji::set32(extra[0].bytes.data, 0x00020000u);
    test_color_emoji::set32(extra[1].bytes.data, 0x00020000u);
    Array<u8> bytes = test_color_emoji::build_font(true, extra);
    EXPECT(!text::fontsx::has_color_table(bytes.data, bytes.len, 0));
  }
  {
    Array<test_color_emoji::Table> extra;
    test_color_emoji::cbdt_tables(extra);
    test_color_emoji::set32(extra[1].bytes.data, 0x00020000u);
    Array<u8> bytes = test_color_emoji::build_font(true, extra);
    EXPECT(!text::fontsx::has_color_table(bytes.data, bytes.len, 0));
  }

  // COLR/CPAL checks align with ColrLayers::find: CPAL version <= 1, COLR layer_count > 0,
  // CPAL entries > 0 and colors > 0.
  {
    Array<test_color_emoji::Table> extra;
    test_color_emoji::colr_tables(extra, false);
    test_color_emoji::set16(extra[1].bytes.data + 0, 2);  // CPAL v2
    Array<u8> bytes = test_color_emoji::build_font(true, extra);
    EXPECT(!text::fontsx::has_color_table(bytes.data, bytes.len, 0));
  }
  {
    Array<test_color_emoji::Table> extra;
    test_color_emoji::colr_tables(extra, false);
    test_color_emoji::set16(extra[0].bytes.data + 12, 0);  // COLR layer_count = 0
    Array<u8> bytes = test_color_emoji::build_font(true, extra);
    EXPECT(!text::fontsx::has_color_table(bytes.data, bytes.len, 0));
  }
  {
    Array<test_color_emoji::Table> extra;
    test_color_emoji::colr_tables(extra, false);
    test_color_emoji::set16(extra[1].bytes.data + 2, 0);  // CPAL entries = 0
    Array<u8> bytes = test_color_emoji::build_font(true, extra);
    EXPECT(!text::fontsx::has_color_table(bytes.data, bytes.len, 0));
  }
  {
    Array<test_color_emoji::Table> extra;
    test_color_emoji::colr_tables(extra, false);
    test_color_emoji::set16(extra[1].bytes.data + 6, 0);  // CPAL colors = 0
    Array<u8> bytes = test_color_emoji::build_font(true, extra);
    EXPECT(!text::fontsx::has_color_table(bytes.data, bytes.len, 0));
  }
}

// MEDIUM #2: appending a discovered color fallback clears cached fallback misses and bumps revision.
TEST(fonts_linux_discover_color_fallback_invalidates_cache_and_revision) {
  char cwd[1024];
  REQUIRE(getcwd(cwd, sizeof cwd));
  String root;
  root.append(cstr(cwd));
  root.appendf("/iw-test-emoji-cache-%d", (int)getpid());
  REQUIRE(mkdir(root.c_str(), 0700) == 0 || errno == EEXIST);
  struct Cleanup {
    String dir;
    Array<String> files;
    ~Cleanup() {
      for (const String& f : files) unlink(f.c_str());
      rmdir(dir.c_str());
    }
  } cleanup;
  cleanup.dir.append(root.str());

  // Color font covering both non-Emoji_Presentation U+2605 and Emoji_Presentation U+1F44D.
  const u32 cps[] = {0x2605, test_color_emoji::kThumbsUp};
  Array<u8> cmap = test_color_emoji::make_cmap({cps, IW_COUNT(cps)});
  Array<test_color_emoji::Table> colr;
  test_color_emoji::colr_tables(colr, false);
  Array<u8> bytes = test_color_emoji::build_font(true, colr, cmap.slice());
  String font_path;
  font_path.append(root.str());
  font_path.append("/custom_color_star.ttf");
  REQUIRE(file_write(font_path.str(), bytes.data, bytes.len));
  cleanup.files.push(move(font_path));

  TestFace outline(5);
  REQUIRE(outline.path.len());
  Discovery d;
  d.c->files.emplace().append(cleanup.files.last().str());
  d.add(outline, "Inkwell CFF Test");

  // First miss on non-Emoji_Presentation U+2605 caches nullptr without scanning for color fonts.
  auto miss = text::fonts_fallback(d.c, {}, {}, 0x2605);
  EXPECT(!miss.font);
  EXPECT(!d.c->color_fallback_scanned);
  u32 rev_before = d.c->revision;

  // Emoji_Presentation miss discovers the color font, clearing cached misses and bumping revision.
  auto emoji = text::fonts_fallback(d.c, {}, {}, test_color_emoji::kThumbsUp);
  REQUIRE(emoji.font);
  EXPECT(d.c->color_fallback_scanned);
  EXPECT(d.c->revision > rev_before);

  // Re-querying U+2605 must now resolve to the newly discovered face, not the stale nullptr.
  auto hit = text::fonts_fallback(d.c, {}, {}, 0x2605);
  REQUIRE(hit.font);
  EXPECT(hit.font == emoji.font);

  // When discovery adds no families, revision stays unchanged.
  Discovery empty;
  empty.add(outline, "Inkwell CFF Test");
  u32 empty_rev = empty.c->revision;
  EXPECT(!text::fonts_fallback(empty.c, {}, {}, test_color_emoji::kThumbsUp).font);
  EXPECT(empty.c->color_fallback_scanned);
  EXPECT_EQ(empty.c->revision, empty_rev);
}

// MEDIUM #3 and #4: self-closing <dir ... />, single-quoted prefix='xdg', trailing slash stripping
// (preserving "/"), and deduplication without double-scanning.
TEST(fonts_linux_conf_self_closing_single_quote_and_trailing_slash_dedup) {
  char cwd[1024];
  REQUIRE(getcwd(cwd, sizeof cwd));
  String root;
  root.append(cstr(cwd));
  root.appendf("/iw-test-emoji-dirs-%d", (int)getpid());
  REQUIRE(mkdir(root.c_str(), 0700) == 0 || errno == EEXIST);
  String sub_dir;
  sub_dir.append(root.str());
  sub_dir.append("/sub");
  REQUIRE(mkdir(sub_dir.c_str(), 0700) == 0 || errno == EEXIST);

  struct EnvGuard {
    const char* name;
    String saved;
    bool had = false;
    explicit EnvGuard(const char* n) : name(n) {
      if (const char* v = getenv(n)) {
        had = true;
        saved.append(cstr(v));
      }
    }
    ~EnvGuard() {
      if (had) setenv(name, saved.c_str(), 1);
      else unsetenv(name);
    }
  };
  struct Cleanup {
    String root_dir, sub_dir;
    Array<String> files;
    ~Cleanup() {
      for (const String& f : files) unlink(f.c_str());
      rmdir(sub_dir.c_str());
      rmdir(root_dir.c_str());
    }
  } cleanup;
  cleanup.root_dir.append(root.str());
  cleanup.sub_dir.append(sub_dir.str());

  EnvGuard g_fc("FONTCONFIG_FILE"), g_home("HOME"), g_xdg("XDG_DATA_HOME");
  String home_val, xdg_val;
  home_val.append(root.str());
  home_val.append("/home/");
  xdg_val.append(root.str());
  xdg_val.append("/xdg//");
  REQUIRE_EQ(setenv("HOME", home_val.c_str(), 1), 0);
  REQUIRE_EQ(setenv("XDG_DATA_HOME", xdg_val.c_str(), 1), 0);

  // Place one color font inside sub/ to verify no double-scan when sub/ and sub both appear.
  test_color_emoji::ColorFont cf(test_color_emoji::Colr);
  String sub_font;
  sub_font.append(sub_dir.str());
  sub_font.append("/one.ttf");
  REQUIRE(file_write(sub_font.str(), cf.bytes.data, cf.bytes.len));
  cleanup.files.push(move(sub_font));

  String conf_path;
  conf_path.append(root.str());
  conf_path.append("/fonts.conf");
  String xml;
  xml.append("<fontconfig>\n");
  xml.append("  <dir/>\n");
  xml.append("  <dir />\n");
  xml.append("  <dir prefix=\"xdg\"/>\n");
  xml.append("  <dir>/iw-after-self-closing</dir>\n");
  xml.append("  <dir prefix='xdg'>single-xdg/</dir>\n");
  xml.append("  <dir prefix=\"xdg\">fonts/</dir>\n");
  xml.append("  <dir>/usr/share/fonts/</dir>\n");
  xml.append("  <dir>/usr/share/fonts///</dir>\n");
  xml.append("  <dir>/</dir>\n");
  xml.append("  <dir>///</dir>\n");
  xml.append("  <dir>~/.fonts/</dir>\n");
  xml.append("  <dir>~/</dir>\n");
  xml.append("  <dir>");
  xml.append(sub_dir.str());
  xml.append("/</dir>\n  <dir>");
  xml.append(sub_dir.str());
  xml.append("</dir>\n</fontconfig>\n");
  REQUIRE(file_write(conf_path.str(), xml.c_str(), xml.len()));
  cleanup.files.push(move(conf_path));
  REQUIRE_EQ(setenv("FONTCONFIG_FILE", cleanup.files.last().c_str(), 1), 0);

  Array<String> dirs;
  text::fontsx::font_dirs(&dirs);
  auto count_dir = [&](Str target) {
    u32 n = 0;
    for (const String& d : dirs)
      if (d.str() == target) n++;
    return n;
  };
  String want_single_xdg, want_xdg_fonts, want_home_fonts, want_home;
  want_single_xdg.append(root.str());
  want_single_xdg.append("/xdg/single-xdg");
  want_xdg_fonts.append(root.str());
  want_xdg_fonts.append("/xdg/fonts");
  want_home_fonts.append(root.str());
  want_home_fonts.append("/home/.fonts");
  want_home.append(root.str());
  want_home.append("/home");

  EXPECT_EQ(count_dir("/iw-after-self-closing"), 1u);
  EXPECT_EQ(count_dir(want_single_xdg.str()), 1u);
  EXPECT_EQ(count_dir("single-xdg"), 0u);
  EXPECT_EQ(count_dir("single-xdg/"), 0u);
  EXPECT_EQ(count_dir(want_xdg_fonts.str()), 1u);
  EXPECT_EQ(count_dir("/usr/share/fonts"), 1u);
  EXPECT_EQ(count_dir("/usr/share/fonts/"), 0u);
  EXPECT_EQ(count_dir("/"), 1u);
  EXPECT_EQ(count_dir("///"), 0u);
  EXPECT_EQ(count_dir(want_home_fonts.str()), 1u);
  EXPECT_EQ(count_dir(want_home.str()), 1u);
  EXPECT_EQ(count_dir(sub_dir.str()), 1u);

  // Scanning only the deduplicated sub_dir entries finds one.ttf once.
  Array<String> scanned;
  for (const String& d : dirs)
    if (d.str() == sub_dir.str() || starts_with(d.str(), sub_dir.str())) text::fontsx::scan_dir(&scanned, d.c_str(), 0);
  EXPECT_EQ(scanned.len, 1u);
}

}  // namespace iw::test_linux_font_discovery
