// text: TrueType and CFF parsing (including corrupt files), OpenType tables and the glyph atlas.
// Uses each platform's system fonts (the repo ships no fonts except the self-drawn CFF fixtures).
#include "test.h"
#include "test_text_data.h"
#include "text/glyph_atlas.h"
#include "text/linebreak.h"
#include "text/native_shape_internal.h"

namespace iw::test_text {

static thread_local u64 font_reads;
static thread_local u64 embolden_steps;

using text::Font;
using text::GlyphAtlas;
using text::GlyphBitmap;

// A system sans and monospace font on each platform (the repo ships no fonts). All three sans fonts
// have 2048 units per em, over 1000 glyphs, Cyrillic, the euro sign and composite accented capitals.
#if IW_OS_WINDOWS
constexpr Str kSans = "C:/Windows/Fonts/segoeui.ttf";
constexpr Str kMono = "C:/Windows/Fonts/consola.ttf";
#elif IW_OS_MACOS
constexpr Str kSans = "/System/Library/Fonts/Supplemental/Arial.ttf";
constexpr Str kMono = "/System/Library/Fonts/Supplemental/Courier New.ttf";
#else
constexpr Str kSans = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";  // fonts-dejavu-core
constexpr Str kMono = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf";
#endif

struct LoadedFont {
  Font f;
  bool ok = false;
  explicit LoadedFont(Str path) { ok = text::font_load(&f, path); }
  ~LoadedFont() { text::font_unload(&f); }
};

struct Atlas {
  GlyphAtlas a;
  explicit Atlas(i32 size, i32 max_size = 0) { text::atlas_init(&a, size, max_size); }  // no growth by default
  ~Atlas() { text::atlas_destroy(&a); }
};

u16 be16(const u8* p) { return (u16)(p[0] << 8 | p[1]); }
u32 be32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

// Byte range of a glyph in the font file (a valid font: no bounds checks).
void glyph_range(const Font& f, u16 g, u32* from, u32* to) {
  const u8* loca = f.data + f.loca;
  u32 a = f.long_loca ? be32(loca + 4 * g) : 2u * be16(loca + 2 * g);
  u32 b = f.long_loca ? be32(loca + 4 * g + 4) : 2u * be16(loca + 2 * g + 2);
  *from = f.glyf + a;
  *to = f.glyf + b;
}

// numberOfContours in the glyph header: negative for composite glyphs.
i32 glyf_contours(const Font& f, u16 g) {
  u32 from, to;
  glyph_range(f, g, &from, &to);
  return to > from ? (i16)be16(f.data + from) : 0;
}

u32 contours(const gfx::Path& p) {
  u32 n = 0;
  for (gfx::Verb v : p.verbs) n += v == gfx::Verb::Move;
  return n;
}

// Every contour is Move, lines and curves, Close; the point count matches the verbs.
bool well_formed(const gfx::Path& p) {
  u32 points = 0;
  bool open = false;
  for (gfx::Verb v : p.verbs) {
    switch (v) {
      case gfx::Verb::Move:
        if (open) return false;
        open = true;
        points += 1;
        break;
      case gfx::Verb::Line:
        if (!open) return false;
        points += 1;
        break;
      case gfx::Verb::Quad:
        if (!open) return false;
        points += 2;
        break;
      case gfx::Verb::Cubic:
        if (!open) return false;
        points += 3;
        break;
      case gfx::Verb::Close:
        if (!open) return false;
        open = false;
        break;
    }
  }
  return !open && points == p.points.len;
}

bool has_cubics(const gfx::Path& p) {
  for (gfx::Verb v : p.verbs)
    if (v == gfx::Verb::Cubic) return true;
  return false;
}

bool same(GlyphBitmap a, GlyphBitmap b) {
  return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h && a.ox == b.ox && a.oy == b.oy && a.dw == b.dw &&
         a.dh == b.dh;
}

// The glyph's texels plus its zero ring (the ring is clipped at the atlas top and left edges).
RectI with_ring(GlyphBitmap b) { return {max(b.x - 1, 0), max(b.y - 1, 0), b.x + b.w + 1, b.y + b.h + 1}; }

TEST(font_metrics_and_cmap) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  const Font& f = lf.f;
  EXPECT_EQ(f.upem, 2048);
  EXPECT(f.ascender > 0 && f.descender < 0);
  EXPECT(f.num_glyphs > 1000);
  u16 a = text::font_glyph(f, 'a');
  EXPECT(a != 0);
  EXPECT(text::font_glyph(f, 'A') != a);
  EXPECT(text::font_glyph(f, 0xE9) != 0);    // é
  EXPECT(text::font_glyph(f, 0x416) != 0);   // Ж
  EXPECT(text::font_glyph(f, 0x20AC) != 0);  // €
  EXPECT_EQ(text::font_glyph(f, 0x10FFFF), 0);  // unassigned: .notdef
  EXPECT_EQ(text::font_glyph(f, 0x110000), 0);  // not a code point
  EXPECT(text::font_advance(f, text::font_glyph(f, 'i')) < text::font_advance(f, text::font_glyph(f, 'W')));
  EXPECT_EQ(text::font_advance(f, f.num_glyphs), 0);  // out of range

  LoadedFont mono(kMono);
  REQUIRE(mono.ok);
  i32 em = text::font_advance(mono.f, text::font_glyph(mono.f, 'M'));
  u32 different = 0;
  for (u32 c = 32; c < 127; c++) different += text::font_advance(mono.f, text::font_glyph(mono.f, c)) != em;
  EXPECT(em > 0);
  EXPECT_EQ(different, 0);  // hmtx read per glyph: a monospace font has one advance
}

TEST(font_outline_contours) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  struct Row {
    u32 cp, contours;
  };
  const Row rows[] = {{'l', 1}, {'i', 2}, {'o', 2}, {'A', 2}, {'B', 3}, {'8', 3}, {' ', 0}};
  gfx::Path p;
  for (const Row& r : rows) {
    bool ok = text::font_outline(lf.f, text::font_glyph(lf.f, r.cp), &p);
    EXPECTF(ok && contours(p) == r.contours && well_formed(p) && !has_cubics(p),
            "'%c': ok %d, %u contours (expected %u), well formed %d", (char)r.cp, (int)ok, contours(p), r.contours,
            (int)well_formed(p));
  }
}

TEST(font_truetype_outline_lookup_status) {
  // Only a location view for one empty glyph. No font file or outline bytes.
  constexpr u8 locations[8] = {};
  Font f;
  f.data = locations;
  f.size = f.glyf = sizeof locations;
  f.num_glyphs = 1;
  gfx::Path path;
  const u32 widths[] = {2, 4};
  for (u32 width : widths) {
    f.long_loca = width == 4;
    f.loca_len = 2 * width;
    EXPECT(text::font_outline(f, 0, &path) && path.verbs.empty());
    f.loca_len = width;  // the provider has no end location for this lookup
    EXPECT(!text::font_outline(f, 0, &path));
  }
  EXPECT(!text::font_outline(f, f.num_glyphs, &path));
}

TEST(font_composite_glyph) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  const Font& f = lf.f;
  u16 a = text::font_glyph(f, 'A'), a_acute = text::font_glyph(f, 0xC1);  // Á
  REQUIRE(glyf_contours(f, a_acute) < 0);  // stored as A + acute
  gfx::Path p;
  REQUIRE(text::font_outline(f, a, &p));
  Rect base = gfx::bounds(p, {});
  REQUIRE(text::font_outline(f, a_acute, &p));
  EXPECT_EQ(contours(p), 3);
  EXPECT(well_formed(p));
  Rect r = gfx::bounds(p, {});
  EXPECT(r.y1 > base.y1 + 200);   // the accent sits above the A (font units, y up)
  EXPECT_NEAR(r.y0, base.y0, 1);  // on the same baseline
}

TEST(glyph_raster_keeps_counters_open) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  Atlas at(256);
  GlyphBitmap b;
  REQUIRE(text::atlas_glyph(&at.a, lf.f, text::font_glyph(lf.f, 'O'), 48, 0, &b));
  REQUIRE(b.w > 20 && b.h > 20);
  EXPECT(b.oy < 0);  // the bitmap starts above the baseline
  // The middle row crosses the left stroke, the hole, then the right stroke.
  const u8* row = at.a.pixels + (usize)(b.y + b.h / 2) * (usize)at.a.size + b.x;
  u32 edges = 0;
  bool ink = false;
  for (i32 x = 0; x < b.w; x++) {
    bool now = row[x] >= 128;
    edges += now != ink;
    ink = now;
  }
  edges += ink;
  EXPECT_EQ(edges, 4);
  EXPECT_EQ(row[b.w / 2], 0);
}

// Loads a font from data that may be corrupt and runs every query on it. Correctness is not
// checked here, only memory safety (ASan reports any read outside the buffer) and termination.
bool exercise(const u8* data, usize size, Slice<const u16> glyphs, GlyphAtlas* atlas) {
  Font f;
  if (!text::font_init(&f, data, size)) return false;
  for (u32 cp = 0; cp < 0x3000; cp += 7) text::font_glyph(f, cp);
  text::font_glyph(f, 0x1F600);
  String name;
  text::font_family_name(f, &name);
  text::font_metrics(f, text::MetricsRule::Windows);
  u16 lookups[16];
  u32 nkern = text::font_feature_lookups(f, true, text::ot_tag('l', 'a', 't', 'n'), text::ot_tag('k', 'e', 'r', 'n'),
                                         lookups, 8);
  u32 nliga = text::font_feature_lookups(f, false, text::ot_tag('l', 'a', 't', 'n'),
                                         text::ot_tag('l', 'i', 'g', 'a'), lookups + 8, 8);
  gfx::Path p;
  for (u32 i = 0; i < glyphs.len; i++) {
    u16 g = glyphs[i], next = glyphs[(i + 1) % glyphs.len];
    text::font_advance(f, g);
    text::font_kern_pair(f, g, next);
    text::PairAdjust adj;
    for (u32 k = 0; k < nkern; k++) text::font_pair_adjust(f, lookups[k], g, next, &adj);
    u16 seq[2] = {g, next}, sub;
    for (u32 k = 0; k < nliga; k++) text::font_substitute(f, lookups[8 + k], seq, 2, &sub);
    if (text::font_outline(f, g, &p)) EXPECT(well_formed(p));
    GlyphBitmap b;
    if (!text::atlas_glyph(atlas, f, g, 20, g % text::kSubpixel, &b)) {
      text::atlas_clear(atlas);
      EXPECT(text::atlas_glyph(atlas, f, g, 20, g % text::kSubpixel, &b));  // fits an empty atlas
    }
  }
  return true;
}

TEST(font_corrupt_data_is_safe) {
  Array<u8> file;
  REQUIRE(file_read(kSans, &file));
  LoadedFont ref(kSans);
  REQUIRE(ref.ok);
  const Font& f = ref.f;

  u16 glyphs[96];
  u32 ng = 0;
  const u32 cps[] = {'A', 'a', 'B', 'g', 'O', 'Q', '@', '&', '%', '8', 0xC1, 0xC5, 0xE9, 0xF1, 0x151, 0x416, 0x20AC};
  for (u32 cp : cps) glyphs[ng++] = text::font_glyph(f, cp);
  Rng rng;
  rng.state = 11;
  while (ng < IW_COUNT(glyphs)) glyphs[ng++] = (u16)rng.below(f.num_glyphs);
  Slice<const u16> exercised(glyphs, ng);
  Atlas at(256);

  // Exact-size heap copies, so a read past the end is an ASan error rather than a silent read.
  auto run = [&](usize n, auto&& mutate) {
    u8* copy = (u8*)heap_alloc(n);
    memcpy(copy, file.data, n);
    mutate(copy);
    bool loaded = exercise(copy, n, exercised, &at.a);
    heap_free(copy);
    return loaded;
  };
  const usize sizes[] = {0, 11, 12, 64, 300, 4096, file.len / 4, file.len / 2, file.len - 4096, file.len - 1};
  for (usize n : sizes) run(n, [](u8*) {});

  // Mutations aimed at what the parser reads. Each picks a structure first, so the few bytes of
  // the table directory get as many hits as the many glyph outlines: the directory, table headers
  // (head, hhea, maxp, cmap...), the cmap subtable, then for the exercised glyphs their loca
  // entries, hmtx records and outlines, and anywhere in the layout tables (GSUB, GPOS, kern).
  struct Region {
    u32 from, to;
  };
  enum { kDirectory, kHeaders, kCmap, kLoca, kHmtx, kGlyf, kLayout, kTargets };
  Array<Region> targets[kTargets];
  u32 tables = be16(file.data + 4);
  targets[kDirectory].push({0, 12 + 16 * tables});
  for (u32 i = 0; i < tables; i++) {
    u32 off = be32(file.data + 12 + 16 * i + 8), len = be32(file.data + 12 + 16 * i + 12);
    if (len) targets[kHeaders].push({off, off + min<u32>(len, 64)});
  }
  targets[kCmap].push({f.cmap_sub, f.cmap_sub + min<u32>(f.cmap_sub_len, 8192)});
  if (f.gpos_len) targets[kLayout].push({f.gpos, f.gpos + f.gpos_len});
  if (f.gsub_len) targets[kLayout].push({f.gsub, f.gsub + f.gsub_len});
  if (f.kern_len) targets[kLayout].push({f.kern, f.kern + f.kern_len});
  if (targets[kLayout].empty()) targets[kLayout].push(targets[kDirectory][0]);
  u32 entry = f.long_loca ? 4 : 2;
  REQUIRE(f.num_hmetrics > 0);
  for (u16 g : glyphs) {
    targets[kLoca].push({f.loca + entry * g, f.loca + entry * (g + 2u)});  // start and end offsets
    u32 m = 4u * min<u32>(g, f.num_hmetrics - 1u);  // glyphs past num_hmetrics share the last advance
    targets[kHmtx].push({f.hmtx + m, f.hmtx + m + 4});
    Region r;
    glyph_range(f, g, &r.from, &r.to);
    if (r.to > r.from) targets[kGlyf].push(r);
  }
  u32 loaded = 0;
  for (u32 iter = 0; iter < 60; iter++) {
    loaded += run(file.len, [&](u8* data) {
      for (u32 k = 1 + rng.below(8); k > 0; k--) {
        const Array<Region>& t = targets[rng.below(kTargets)];
        Region r = t[rng.below(t.len)];
        u8& byte = data[r.from + rng.below(r.to - r.from)];
        switch (rng.below(3)) {
          case 0: byte = (u8)rng.next(); break;
          case 1: byte ^= (u8)(1u << rng.below(8)); break;
          default: byte = rng.below(2) ? 0xFF : 0x00; break;
        }
      }
    });
  }
  EXPECT(loaded >= 10);  // enough mutated fonts load for the queries to run
}

// Random mutations almost never make a composite glyph contain itself, so build one: patch the
// first component of Á (A + acute) to point back at Á.
TEST(font_composite_cycle_is_rejected) {
  Array<u8> file;
  REQUIRE(file_read(kSans, &file));
  u16 g;
  u32 from, to;
  {
    LoadedFont ref(kSans);
    REQUIRE(ref.ok);
    g = text::font_glyph(ref.f, 0xC1);
    REQUIRE(glyf_contours(ref.f, g) < 0);
    glyph_range(ref.f, g, &from, &to);
  }
  REQUIRE(to - from >= 14);
  file[from + 12] = (u8)(g >> 8);  // after the 10-byte header and the component flags
  file[from + 13] = (u8)g;
  Font f;
  REQUIRE(text::font_init(&f, file.data, file.len));
  gfx::Path p;
  EXPECT(!text::font_outline(f, g, &p));
  EXPECT(p.verbs.len == 0 && p.points.len == 0);
  EXPECT(text::font_outline(f, text::font_glyph(f, 'A'), &p));  // other glyphs are unaffected
  text::font_unload(&f);
}

// The self-drawn CFF fixtures against the outlines fontTools decodes from the same bytes.
TEST(font_cff_outlines) {
  const V2 a_pts[] = {{100, 0}, {600, 0}, {600, 500}, {100, 500}, {200, 100}, {200, 400}, {500, 400}, {500, 100}};
  const V2 o_pts[] = {{400, 0},   {566, 0},   {700, 134}, {700, 300}, {700, 466}, {566, 600}, {400, 600},
                      {234, 600}, {100, 466}, {100, 300}, {100, 134}, {234, 0},   {400, 0}};
  const V2 s_pts[] = {{50, 0},    {300, 0},   {300, 200}, {50, 200},  {350, 0},   {600, 0},   {600, 200}, {350, 200},
                      {50, 300},  {150, 300}, {200, 320}, {300, 320}, {400, 320}, {450, 300}, {550, 300}, {550, 400},
                      {450, 410}, {350, 420}, {250, 420}, {150, 410}, {50, 400},  {0, 400}};
  struct Expect {
    u32 cp, contours;
    Slice<const V2> pts;
  };
  const Expect glyphs[] = {{'A', 2, {a_pts, IW_COUNT(a_pts)}},
                           {'O', 1, {o_pts, IW_COUNT(o_pts)}},
                           {'S', 3, {s_pts, IW_COUNT(s_pts)}},
                           {' ', 0, {}}};
  const Slice<const u8> fonts[] = {{kCffFont, sizeof kCffFont}, {kCffCidFont, sizeof kCffCidFont}};
  gfx::Path p;
  Atlas at(128);
  for (u32 fi = 0; fi < 2; fi++) {
    Font f;
    String err;
    REQUIRE(text::font_init(&f, fonts[fi].data, fonts[fi].len, 0, &err));
    EXPECT(f.cff);
    EXPECT_EQ(f.cff_fdarray != 0, fi == 1);  // the second one is CID-keyed
    EXPECT(f.upem == 1000 && f.num_glyphs == 5);
    EXPECT_EQ(text::font_advance(f, text::font_glyph(f, 'O')), 800);
    for (const Expect& e : glyphs) {
      u16 g = text::font_glyph(f, e.cp);
      REQUIRE(g != 0);
      REQUIRE(text::font_outline(f, g, &p));
      EXPECTF(well_formed(p) && contours(p) == e.contours && p.points.len == e.pts.len,
              "font %u '%c': %u contours, %u points", fi, (char)e.cp, contours(p), p.points.len);
      u32 bad = 0;
      for (u32 i = 0; i < min<usize>(p.points.len, e.pts.len); i++) bad += !(p.points[i] == e.pts[i]);
      EXPECTF(bad == 0, "font %u '%c': %u points differ", fi, (char)e.cp, bad);
    }
    String name;
    EXPECT(text::font_family_name(f, &name) && name.str() == "Inkwell CFF Test");
    // The square with a hole: the middle of the hole is empty, the ring is ink.
    GlyphBitmap b;
    REQUIRE(text::atlas_glyph(&at.a, f, text::font_glyph(f, 'A'), 50, 0, &b));
    REQUIRE(b.w >= 24 && b.h >= 24);
    const u8* mid = at.a.pixels + (usize)(b.y + b.h / 2) * (usize)at.a.size + b.x;
    EXPECT(mid[b.w / 2] == 0 && mid[1] == 255 && mid[b.w - 2] == 255);
    text::font_unload(&f);
  }
}

TEST(font_cff_corrupt_data_is_safe) {
  const Slice<const u8> fonts[] = {{kCffFont, sizeof kCffFont}, {kCffCidFont, sizeof kCffCidFont}};
  const u16 glyphs[] = {0, 1, 2, 3, 4, 5, 300};
  Atlas at(128);
  Rng rng;
  rng.state = 3;
  u32 loaded = 0;
  for (const Slice<const u8>& font : fonts) {
    for (u32 iter = 0; iter < 300; iter++) {
      usize n = iter < 40 ? rng.below((u32)font.len) : font.len;  // truncations, then mutations
      u8* copy = (u8*)heap_alloc(max<usize>(n, 1));
      memcpy(copy, font.data, n);
      if (n == font.len)
        for (u32 k = 1 + rng.below(4); k > 0; k--) copy[rng.below((u32)n)] = (u8)rng.next();
      loaded += exercise(copy, n, {glyphs, IW_COUNT(glyphs)}, &at.a);
      heap_free(copy);
    }
  }
  EXPECT(loaded >= 100);
}

// Finds a table in an sfnt file (test helper for patching).
u32 table_offset(const Array<u8>& file, u32 tag) {
  u32 n = be16(file.data + 4);
  for (u32 i = 0; i < n; i++)
    if (be32(file.data + 12 + 16 * i) == tag) return be32(file.data + 12 + 16 * i + 8);
  return 0;
}

TEST(font_os2_post_and_names) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  const Font& f = lf.f;
  String name;
  EXPECT(text::font_family_name(f, &name));
  EXPECT(f.x_height > 0 && f.cap_height > f.x_height && f.cap_height < f.ascender);
  EXPECT(f.underline_position < 0 && f.underline_thickness > 0);
  EXPECT(f.subscript_size > 0 && f.subscript_offset > 0 && f.superscript_size > 0 && f.superscript_offset > 0);
  EXPECT_EQ(f.weight, 400);
  EXPECT(!f.italic);
#if IW_OS_WINDOWS
  EXPECT_EQ(name.str(), "Segoe UI");
  EXPECT(f.win_ascent == 2210 && f.win_descent == 514);
  EXPECT(f.typo_ascender == 1491 && f.typo_descender == -431 && f.typo_line_gap == 269);
  EXPECT(f.x_height == 1024 && f.cap_height == 1434);
  EXPECT(f.underline_position == -178 && f.underline_thickness == 119);
  EXPECT(f.strikeout_position == 530 && f.strikeout_size == 102);
  EXPECT(f.subscript_size == 1331 && f.subscript_offset == 283 && f.superscript_size == 1331 && f.superscript_offset == 977);
  LoadedFont semibold("C:/Windows/Fonts/seguisb.ttf"), italic("C:/Windows/Fonts/segoeuii.ttf");
  REQUIRE(semibold.ok && italic.ok);
  EXPECT(text::font_family_name(semibold.f, &name) && name.str() == "Segoe UI");  // typographic family
  EXPECT(text::font_name(semibold.f, 1, &name) && name.str() == "Segoe UI Semibold");
  EXPECT_EQ(semibold.f.weight, 600);
  EXPECT(italic.f.italic && italic.f.weight == 400);
  LoadedFont mono(kMono);
  REQUIRE(mono.ok);
  EXPECT(mono.f.fixed_pitch && !f.fixed_pitch);
#elif IW_OS_MACOS
  EXPECT_EQ(name.str(), "Arial");
#else
  EXPECT_EQ(name.str(), "DejaVu Sans");
  EXPECT(f.x_height > 1000 && f.x_height < 1200);  // OS/2 version 1: measured on the 'x' outline
#endif
}

TEST(font_metrics_rules) {
  LoadedFont lf(kMono);
  REQUIRE(lf.ok);
  const Font& f = lf.f;
  using text::MetricsRule;
  text::FontMetrics w = text::font_metrics(f, MetricsRule::Windows), m = text::font_metrics(f, MetricsRule::Mac),
                    l = text::font_metrics(f, MetricsRule::Linux);
  f32 hhea_spacing = (f32)(f.ascender - f.descender + f.line_gap);
  REQUIRE(!f.use_typo_metrics);
  EXPECT(m.ascent == f.ascender && m.descent == -f.descender && m.line_gap == f.line_gap);  // CoreText: hhea
  EXPECT(l.ascent == m.ascent && l.descent == m.descent && l.line_gap == m.line_gap);      // FreeType: hhea
  EXPECT(w.ascent == f.win_ascent && w.descent == f.win_descent);                          // DirectWrite: win
  EXPECT_NEAR(w.ascent + w.descent + w.line_gap, max(hhea_spacing, (f32)(f.win_ascent + f.win_descent)), 0);
#if IW_OS_WINDOWS
  // Consolas: hhea 1521 -527 350, win 1884 514. Same spacing, different baseline.
  EXPECT(w.ascent == 1884 && w.descent == 514 && w.line_gap == 0);
  EXPECT(m.ascent == 1521 && m.descent == 527 && m.line_gap == 350);
#endif

  // USE_TYPO_METRICS (fsSelection bit 7) switches Windows and Linux to the typo values.
  Array<u8> file;
  REQUIRE(file_read(kMono, &file));
  u32 os2 = table_offset(file, text::ot_tag('O', 'S', '/', '2'));
  REQUIRE(os2 && os2 + 78 <= file.len);
  file[os2 + 63] |= 0x80;
  Font t;
  REQUIRE(text::font_init(&t, file.data, file.len));
  EXPECT(t.use_typo_metrics);
  w = text::font_metrics(t, MetricsRule::Windows);
  l = text::font_metrics(t, MetricsRule::Linux);
  m = text::font_metrics(t, MetricsRule::Mac);
  EXPECT(w.ascent == t.typo_ascender && w.descent == -t.typo_descender && w.line_gap == t.typo_line_gap);
  EXPECT(l.ascent == w.ascent && l.descent == w.descent && l.line_gap == w.line_gap);
  EXPECT(m.ascent == t.ascender);
  text::font_unload(&t);
}

// Sum of the GPOS kern feature's pair adjustments (what the shaper applies), font units.
i32 gpos_kern(const Font& f, u32 a, u32 b) {
  u16 lookups[8];
  u32 n = text::font_feature_lookups(f, true, text::ot_tag('l', 'a', 't', 'n'), text::ot_tag('k', 'e', 'r', 'n'),
                                     lookups, 8);
  i32 sum = 0;
  for (u32 i = 0; i < n; i++) {
    text::PairAdjust adj;
    if (text::font_pair_adjust(f, lookups[i], text::font_glyph(f, a), text::font_glyph(f, b), &adj))
      sum += adj.x_advance1;
  }
  return sum;
}

// Known GPOS values (read with fontTools from the same font files).
TEST(font_gpos_kerning) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  const Font& f = lf.f;
  u16 lookups[8];
  u32 n = text::font_feature_lookups(f, true, text::ot_tag('l', 'a', 't', 'n'), text::ot_tag('k', 'e', 'r', 'n'),
                                     lookups, 8);
  EXPECT(n > 0);
  EXPECT(gpos_kern(f, 'A', 'V') < 0 && gpos_kern(f, 'T', 'o') < 0);
  u16 a = text::font_glyph(f, 'A'), v = text::font_glyph(f, 'V'), t = text::font_glyph(f, 'T');
  u16 o = text::font_glyph(f, 'o');
#if IW_OS_WINDOWS
  EXPECT(n == 1 && lookups[0] == 5);  // an extension lookup (type 9) of format 1 pair sets
  EXPECT_EQ(gpos_kern(f, 'A', 'V'), -140);
  EXPECT_EQ(gpos_kern(f, 'T', 'o'), -200);
  EXPECT_EQ(gpos_kern(f, 'A', 'v'), -40);
  EXPECT_EQ(text::font_kern_pair(f, a, v), -117);  // the legacy kern table has other values
  EXPECT_EQ(text::font_kern_pair(f, t, o), -211);
  LoadedFont arial("C:/Windows/Fonts/arial.ttf");  // format 2 class pairs
  REQUIRE(arial.ok);
  EXPECT_EQ(gpos_kern(arial.f, 'A', 'V'), -152);
  EXPECT_EQ(gpos_kern(arial.f, 'T', 'o'), -227);
  EXPECT_EQ(gpos_kern(arial.f, 'P', '.'), -264);
  EXPECT_EQ(gpos_kern(arial.f, 'f', 'i'), 0);  // covered first glyph, class pair 0
#elif IW_OS_LINUX
  EXPECT(n == 2 && lookups[0] == 14 && lookups[1] == 15);  // direct type 2 lookups
  EXPECT_EQ(gpos_kern(f, 'A', 'V'), -131);
  EXPECT_EQ(gpos_kern(f, 'T', 'o'), -348);
  EXPECT_EQ(gpos_kern(f, 'r', '.'), -188);
  EXPECT(text::font_kern_pair(f, a, v) < 0);
  (void)t;
  (void)o;
#else
  (void)a, (void)v, (void)t, (void)o;
#endif
}

TEST(font_gsub_substitution) {
#if IW_OS_WINDOWS
  LoadedFont arial("C:/Windows/Fonts/arial.ttf");
  REQUIRE(arial.ok);
  u16 lookups[8];
  u32 n = text::font_feature_lookups(arial.f, false, text::ot_tag('l', 'a', 't', 'n'), text::ot_tag('t', 'n', 'u', 'm'),
                                     lookups, 8);
  REQUIRE_EQ(n, 3);
  u16 one = text::font_glyph(arial.f, '1'), out = 0;
  u32 used = 0;
  for (u32 i = 0; i < n && !used; i++) used = text::font_substitute(arial.f, lookups[i], &one, 1, &out);
  EXPECT(used == 1 && out == 4548);  // single substitution, format 2
#elif IW_OS_LINUX
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  const Font& f = lf.f;
  u16 lookups[8];
  u32 n = text::font_feature_lookups(f, false, text::ot_tag('l', 'a', 't', 'n'), text::ot_tag('l', 'i', 'g', 'a'),
                                     lookups, 8);
  REQUIRE(n == 1 && lookups[0] == 18);
  auto liga = [&](const char* s, u16* out) {
    u16 g[4];
    u32 len = (u32)strlen(s);
    for (u32 i = 0; i < len; i++) g[i] = text::font_glyph(f, (u8)s[i]);
    return text::font_substitute(f, lookups[0], g, len, out);
  };
  u16 out = 0;
  EXPECT(liga("fi", &out) == 2 && out == 5042);
  EXPECT(liga("ffl", &out) == 3 && out == 5045);  // the longest ligature first
  EXPECT(liga("ffx", &out) == 2 && out == 5041);
  EXPECT_EQ(liga("fx", &out), 0);
  EXPECT_EQ(liga("f", &out), 0);
#endif
}

// A 256 x 256 atlas without growth: glyphs pack without overlap until the first eviction, which
// forgets them all (one plot) and flags the frame for a redraw.
TEST(atlas_packs_without_overlap_until_full) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  Atlas at(256);
  GlyphAtlas& a = at.a;
  struct Placed {
    GlyphBitmap b;
    u16 glyph;
    f32 px;
    u32 sub;
  };
  Array<Placed> placed;
  const f32 sizes[] = {13, 18, 24, 31, 40};
  Placed refused = {};
  for (u32 i = 0;; i++) {
    REQUIRE(i < IW_COUNT(sizes) * 94);  // a 256 x 256 atlas cannot hold ASCII at all these sizes
    Placed p = {{}, text::font_glyph(lf.f, 33 + i % 94), sizes[i / 94], i % text::kSubpixel};
    u32 epoch = a.epoch;
    REQUIRE(text::atlas_glyph(&a, lf.f, p.glyph, p.px, p.sub, &p.b));
    if (a.epoch != epoch) {
      refused = p;
      break;
    }
    if (p.b.w) placed.push(p);
  }
  REQUIRE(placed.len > 50);
  EXPECT(a.evictions == 1 && a.redraw);  // the only plot was in use by this frame

  u32 overlapping = 0, outside = 0, undirty = 0;
  for (u32 i = 0; i < placed.len; i++) {
    const GlyphBitmap& b = placed[i].b;
    EXPECT(b.dw == b.w && b.dh == b.h);
    RectI r = {b.x, b.y, b.x + b.w + 1, b.y + b.h + 1};  // glyph plus its right and bottom border
    outside += r.x1 > a.size || r.y1 > a.size;
    undirty += !(unite(a.dirty, with_ring(b)) == a.dirty);  // the renderer uploads only the dirty rect
    for (u32 j = i + 1; j < placed.len; j++) {
      const GlyphBitmap& c = placed[j].b;
      overlapping += overlaps(r, RectI{c.x, c.y, c.x + c.w + 1, c.y + c.h + 1});
    }
  }
  EXPECT_EQ(overlapping, 0);
  EXPECT_EQ(outside, 0);
  EXPECT_EQ(undirty, 0);
  EXPECT(refused.b.x == 0 && refused.b.y == 0 && refused.b.w > 0);  // placed in the emptied plot

  u32 rasterized = a.rasterized;
  GlyphBitmap again;
  REQUIRE(text::atlas_glyph(&a, lf.f, refused.glyph, refused.px, refused.sub, &again));
  EXPECT(same(again, refused.b));
  EXPECT_EQ(a.rasterized, rasterized);  // cache hit
  REQUIRE(text::atlas_glyph(&a, lf.f, placed[3].glyph, placed[3].px, placed[3].sub, &again));
  EXPECT_EQ(a.rasterized, rasterized + 1);  // evicted: rasterized again

  text::atlas_clear(&a);
  EXPECT_EQ(a.clears, 1);
  REQUIRE(text::atlas_glyph(&a, lf.f, refused.glyph, refused.px, refused.sub, &again));
  EXPECT(again.x == 0 && again.y == 0 && again.w > 0);
}

// Growth keeps every glyph where it was; at the size limit, the least recently used plot goes, and
// plots this frame used are kept while others exist.
TEST(atlas_grows_then_evicts_lru_plots) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  Atlas at(512, 1024);  // 512 px plots: one plot, then four
  GlyphAtlas& a = at.a;
  GlyphBitmap first;
  REQUIRE(text::atlas_glyph(&a, lf.f, text::font_glyph(lf.f, 'Q'), 40, 0, &first));
  Array<u8> before;
  before.resize((u32)first.w * first.h);
  for (u32 y = 0; y < first.h; y++)
    memcpy(&before[y * first.w], a.pixels + (usize)(first.y + y) * (usize)a.size + first.x, first.w);
  RectI big[3];
  for (RectI& r : big) REQUIRE(text::atlas_alloc(&a, 500, 500, &r));  // plots 1, 2, 3 (Q holds plot 0)
  EXPECT(a.size == 1024 && a.grows == 1 && a.evictions == 0 && a.redraw);  // growth: build the frame again
  GlyphBitmap again;
  u32 rasterized = a.rasterized;
  REQUIRE(text::atlas_glyph(&a, lf.f, text::font_glyph(lf.f, 'Q'), 40, 0, &again));
  EXPECT(same(again, first) && a.rasterized == rasterized);  // still cached, same place
  u32 moved = 0;
  for (u32 y = 0; y < first.h; y++)
    moved += memcmp(&before[y * first.w], a.pixels + (usize)(first.y + y) * (usize)a.size + first.x, first.w) != 0;
  EXPECT_EQ(moved, 0);  // the texels moved with the copy

  // A new frame uses plot 0 (Q) and plot 2 (big[1]): plots 1 and 3 go first, oldest index first.
  text::atlas_begin_frame(&a);
  EXPECT(!a.redraw);
  REQUIRE(text::atlas_glyph(&a, lf.f, text::font_glyph(lf.f, 'Q'), 40, 0, &again));
  text::atlas_touch(&a, big[1]);
  u32 epoch = a.epoch;
  RectI r;
  REQUIRE(text::atlas_alloc(&a, 500, 500, &r));
  EXPECT(a.evictions == 1 && a.epoch != epoch && !a.redraw && r == big[0]);
  REQUIRE(text::atlas_alloc(&a, 500, 500, &r));
  EXPECT(a.evictions == 2 && !a.redraw && r == big[2]);
  REQUIRE(text::atlas_glyph(&a, lf.f, text::font_glyph(lf.f, 'Q'), 40, 0, &again));
  EXPECT(a.rasterized == rasterized);  // plot 0 was kept
  REQUIRE(text::atlas_alloc(&a, 500, 500, &r));  // every plot is in use by this frame now
  EXPECT(a.evictions == 3 && a.redraw);
  EXPECT(!text::atlas_alloc(&a, 600, 10, &r));  // larger than a plot
}

// Glyphs larger than a plot come back rasterized smaller and drawn magnified.
TEST(atlas_oversized_glyphs_are_downscaled) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  Atlas at(64);
  GlyphBitmap b;
  REQUIRE(text::atlas_glyph(&at.a, lf.f, text::font_glyph(lf.f, 'W'), 200, 0, &b));
  EXPECT(b.w > 0 && b.w + 1 <= 64 && b.h + 1 <= 64);
  EXPECT(b.dw >= b.w * 2 && b.dh >= b.h * 2 && b.dw % b.w == 0);
  EXPECT(b.dw > 150 && b.dw < 260);  // about the size of a 200 px W
}

// atlas_clear keeps the old texels. Glyphs packed over them, and their zero rings, must match an
// atlas that never held anything else, or linear filtering would bleed stale ink into text.
TEST(atlas_clear_reuses_texels_cleanly) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  Atlas used(256), fresh(256);
  GlyphBitmap b;
  for (u32 c = 'A'; c <= 'Z'; c++) text::atlas_glyph(&used.a, lf.f, text::font_glyph(lf.f, c), 44, 0, &b);
  text::atlas_clear(&used.a);
  Array<GlyphBitmap> bitmaps;
  for (u32 c = 33; c < 127; c++) {
    u16 g = text::font_glyph(lf.f, c);
    GlyphBitmap bu, bf;
    REQUIRE(text::atlas_glyph(&used.a, lf.f, g, 15, c % text::kSubpixel, &bu));
    REQUIRE(text::atlas_glyph(&fresh.a, lf.f, g, 15, c % text::kSubpixel, &bf));
    REQUIRE(same(bu, bf));  // packing is deterministic
    bitmaps.push(bu);
  }
  usize n = (usize)used.a.size * (usize)used.a.size;
  REQUIRE(memcmp(used.a.pixels, fresh.a.pixels, n) != 0);  // stale ink is still around elsewhere
  u32 differ = 0, ring_ink = 0;
  for (const GlyphBitmap& g : bitmaps) {
    RectI r = with_ring(g);
    for (i32 y = r.y0; y < r.y1; y++) {
      for (i32 x = r.x0; x < r.x1; x++) {
        usize i = (usize)y * (usize)used.a.size + (usize)x;
        differ += used.a.pixels[i] != fresh.a.pixels[i];
        bool ring = x < g.x || y < g.y || x >= g.x + g.w || y >= g.y + g.h;
        ring_ink += ring && used.a.pixels[i] != 0;
      }
    }
  }
  EXPECT_EQ(differ, 0);
  EXPECT_EQ(ring_ink, 0);
}

TEST(atlas_empty_and_oversized_glyphs) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  Atlas at(16);
  GlyphBitmap b;
  EXPECT(text::atlas_glyph(&at.a, lf.f, text::font_glyph(lf.f, 'W'), 64, 0, &b));  // larger than the atlas
  EXPECT(b.w > 0 && b.w < 16 && b.dw > b.w);  // drawn magnified
  EXPECT(text::atlas_glyph(&at.a, lf.f, text::font_glyph(lf.f, ' '), 16, 0, &b));  // no ink
  EXPECT(b.w == 0 && b.h == 0);
  EXPECT(text::atlas_glyph(&at.a, lf.f, text::font_glyph(lf.f, '.'), 12, 0, &b));
  EXPECT(b.w > 0 && b.h > 0);
}

TEST(atlas_cache_key_quantization) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  Atlas at(256);
  u16 g = text::font_glyph(lf.f, 'a');
  GlyphBitmap b;
  struct Row {
    f32 px;
    u32 sub, rasterized;
  };
  const Row rows[] = {
      {15.0f, 0, 1},
      {15.1f, 0, 1},   // same 1/4 px size step: cache hit
      {15.25f, 0, 2},  // next step
      {15.0f, 1, 3},   // other pen phase
  };
  for (const Row& r : rows) {
    REQUIRE(text::atlas_glyph(&at.a, lf.f, g, r.px, r.sub, &b));
    EXPECTF(at.a.rasterized == r.rasterized, "%.2f px, phase %u: %u glyphs rasterized, expected %u", (f64)r.px, r.sub,
            at.a.rasterized, r.rasterized);
  }
}

// The luminance bucket (generated tables, tools/gen_lum_tables.py) against its definition, for every
// color: the bucket of the sRGB encoded luminance, round(srgb(l) * 255) >> 5, with the channels'
// linear values the nearest floats to the transfer function's (double precision), the luminance in
// floats. The reference finds the bucket edges by the inverse function (the generator bisects the
// forward one), so a stale or wrong table shows here.
TEST(atlas_luminance_bucket_matches_definition) {
  auto to_linear = [](f64 x) { return x <= 0.04045 ? x / 12.92 : pow((x + 0.055) / 1.055, 2.4); };
  f32 lin[256];
  for (u32 v = 0; v < 256; v++) lin[v] = (f32)to_linear(v / 255.0);
  f64 edge[8] = {};
  for (u32 k = 1; k < 8; k++) edge[k] = to_linear((32.0 * k - 0.5) / 255.0);  // srgb * 255 + 0.5 reaches 32 k
  u32 bad = 0;
  for (u32 r = 0; r < 256; r++)
    for (u32 g = 0; g < 256; g++)
      for (u32 b = 0; b < 256; b++) {
        Color c{(u8)r, (u8)g, (u8)b, 255};
        f32 l = 0.2126f * lin[r] + 0.7152f * lin[g] + 0.0722f * lin[b];
        u32 want = 0;
        for (u32 k = 1; k < 8; k++) want += (f64)l >= edge[k];
        u32 got = text::text_luminance_bucket(c);
        if (got != want && bad++ < 4) EXPECTF(false, "rgb %u %u %u: bucket %u, expected %u", r, g, b, got, want);
      }
  EXPECT(bad == 0);
}
// Client rects (icons) share the atlas with glyphs: no overlap, zeroed texels and border, dirty.
TEST(atlas_alloc_client_rects) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  Atlas at(128);
  GlyphAtlas& a = at.a;
  memset(a.pixels, 0xEE, (usize)a.size * (usize)a.size);  // stale texels everywhere
  GlyphBitmap g;
  REQUIRE(text::atlas_glyph(&a, lf.f, text::font_glyph(lf.f, 'W'), 30, 0, &g));
  RectI r;
  REQUIRE(text::atlas_alloc(&a, 20, 12, &r));
  EXPECT_EQ(r.w(), 20);
  EXPECT_EQ(r.h(), 12);
  EXPECT(!overlaps(RectI{r.x0, r.y0, r.x1 + 1, r.y1 + 1}, RectI{g.x, g.y, g.x + g.w + 1, g.y + g.h + 1}));
  RectI ring = {max(r.x0 - 1, 0), max(r.y0 - 1, 0), r.x1 + 1, r.y1 + 1};
  EXPECT(unite(a.dirty, ring) == a.dirty);
  u32 nonzero = 0;
  for (i32 y = ring.y0; y < ring.y1; y++)
    for (i32 x = ring.x0; x < ring.x1; x++) nonzero += a.pixels[(usize)y * (usize)a.size + (usize)x] != 0;
  EXPECT_EQ(nonzero, 0);

  RectI empty;
  EXPECT(text::atlas_alloc(&a, 0, 5, &empty) && empty.empty());
  EXPECT(!text::atlas_alloc(&a, 128, 4, &empty));  // no room for the border
  u32 n = 0, epoch = a.epoch;
  while (n < 64 && a.epoch == epoch) n += text::atlas_alloc(&a, 30, 30, &r);
  EXPECT(n >= 9 && n < 16);  // the atlas is full: the next rect evicts the plot (earlier rects are stale)
  EXPECT(a.evictions == 1 && r.x0 == 0 && r.y0 == 0);
  epoch = a.epoch;
  text::atlas_clear(&a);
  EXPECT(a.epoch != epoch);
  REQUIRE(text::atlas_alloc(&a, 30, 30, &r));
  EXPECT(r.x0 == 0 && r.y0 == 0);
}

// F12: atlas_touch must ignore rects with negative x0 or y0 without OOB plot indexing.
TEST(atlas_touch_negative_origin_ignored) {
  Atlas at(128);
  GlyphAtlas& a = at.a;
  a.frame = 7;
  text::atlas_touch(&a, {-64, 0, 10, 10});
  text::atlas_touch(&a, {0, -64, 10, 10});
  text::atlas_touch(&a, {-64, -64, 10, 10});
  text::atlas_touch(&a, {INT32_MIN, INT32_MIN, 1, 1});
  for (u32 i = 0; i < a.plots.len; i++) EXPECT_EQ(a.plots[i].used, 0);
}

// F13: atlas_alloc must reject dimensions whose +kPad overflows signed i32 without corrupting skyline or heap.
TEST(atlas_alloc_overflow_dimensions_rejected) {
  Atlas at(128);
  GlyphAtlas& a = at.a;
  RectI r = {1, 2, 3, 4};
  EXPECT(!text::atlas_alloc(&a, INT32_MAX, 10, &r) && r.empty());
  EXPECT(!text::atlas_alloc(&a, 10, INT32_MAX, &r) && r.empty());
  EXPECT(!text::atlas_alloc(&a, INT32_MAX, INT32_MAX, &r) && r.empty());
  EXPECT(!text::atlas_alloc(&a, a.plot, 10, &r) && r.empty());
  REQUIRE(text::atlas_alloc(&a, 16, 16, &r));
  EXPECT_EQ(r.w(), 16);
  EXPECT_EQ(r.h(), 16);
}

TEST(pen_snap_phases) {
  struct Row {
    f32 x;
    i32 ix;
    u32 sub;
  };
  const Row rows[] = {{10.0f, 10, 0},  {10.3f, 10, 1},   {10.5f, 10, 2},       {10.9f, 11, 0},
                      {-0.1f, 0, 0},   {-0.3f, -1, 3},   {-2.0f, -2, 0},       {-2.6f, -3, 2},
                      {-1e-8f, 0, 0},  {0.0f, 0, 0},     {33554432.0f, 33554432, 0}};
  for (const Row& r : rows) {
    u32 sub = 9;
    i32 ix = text::pen_snap(r.x, &sub);
    EXPECTF(ix == r.ix && sub == r.sub, "pen_snap(%g) = %d phase %u, expected %d phase %u", (f64)r.x, ix, sub, r.ix,
            r.sub);
  }
}

// ---------------------------------------------------------------------------------------------
// Synthetic font parser hardening tests

struct SynthTable {
  u32 tag = 0;
  Array<u8> bytes;
};

void push_be16(Array<u8>& a, u16 v) {
  a.push((u8)(v >> 8));
  a.push((u8)v);
}

void push_be32(Array<u8>& a, u32 v) {
  a.push((u8)(v >> 24));
  a.push((u8)(v >> 16));
  a.push((u8)(v >> 8));
  a.push((u8)v);
}

void put_be16(u8* p, u16 v) {
  p[0] = (u8)(v >> 8);
  p[1] = (u8)v;
}

void put_be32(u8* p, u32 v) {
  p[0] = (u8)(v >> 24);
  p[1] = (u8)(v >> 16);
  p[2] = (u8)(v >> 8);
  p[3] = (u8)v;
}

// Builds a minimal valid SFNT (CFF or TrueType) with 5 glyphs ('x' -> 1, 'H' -> 2) and no OS/2 table.
Array<u8> make_synth_font(bool cff, Slice<const SynthTable> extra, u16 num_glyphs = 5) {
  Array<SynthTable> tables;
  auto add = [&](u32 tag) -> Array<u8>& {
    SynthTable& t = tables.emplace();
    t.tag = tag;
    return t.bytes;
  };
  {
    Array<u8>& head = add(text::ot_tag('h', 'e', 'a', 'd'));
    head.resize(54);
    memset(head.data, 0, head.len);
    put_be32(head.data, 0x00010000);
    put_be16(head.data + 18, 1000);  // unitsPerEm
    put_be16(head.data + 50, 1);  // indexToLocFormat = long
  }
  {
    Array<u8>& hhea = add(text::ot_tag('h', 'h', 'e', 'a'));
    hhea.resize(36);
    memset(hhea.data, 0, hhea.len);
    put_be32(hhea.data, 0x00010000);
    put_be16(hhea.data + 4, 800);
    put_be16(hhea.data + 6, (u16)(i16)-200);
    put_be16(hhea.data + 34, 1);  // numberOfHMetrics
  }
  {
    Array<u8>& maxp = add(text::ot_tag('m', 'a', 'x', 'p'));
    push_be32(maxp, cff ? 0x00005000u : 0x00010000u);
    push_be16(maxp, num_glyphs);
  }
  {
    Array<u8>& hmtx = add(text::ot_tag('h', 'm', 't', 'x'));
    push_be16(hmtx, 500);
    push_be16(hmtx, 0);
  }
  {
    // Format 4 cmap: 'H' (0x48) -> glyph 2, 'x' (0x78) -> glyph 1.
    Array<u8>& cmap = add(text::ot_tag('c', 'm', 'a', 'p'));
    push_be16(cmap, 0);
    push_be16(cmap, 1);
    push_be16(cmap, 3);
    push_be16(cmap, 1);
    push_be32(cmap, 12);
    push_be16(cmap, 4);
    push_be16(cmap, 40);
    push_be16(cmap, 0);
    push_be16(cmap, 6);  // segCountX2 = 3 * 2
    push_be16(cmap, 4);
    push_be16(cmap, 1);
    push_be16(cmap, 2);
    push_be16(cmap, 0x48);
    push_be16(cmap, 0x78);
    push_be16(cmap, 0xFFFF);
    push_be16(cmap, 0);
    push_be16(cmap, 0x48);
    push_be16(cmap, 0x78);
    push_be16(cmap, 0xFFFF);
    push_be16(cmap, (u16)(2 - 0x48));
    push_be16(cmap, (u16)(1 - 0x78));
    push_be16(cmap, 1);
    push_be16(cmap, 0);
    push_be16(cmap, 0);
    push_be16(cmap, 0);
  }
  for (const SynthTable& e : extra) {
    Array<u8>& dst = add(e.tag);
    dst.append(e.bytes.data, e.bytes.len);
  }
  Array<u8> out;
  push_be32(out, cff ? text::ot_tag('O', 'T', 'T', 'O') : 0x00010000u);
  push_be16(out, (u16)tables.len);
  push_be16(out, 0);
  push_be16(out, 0);
  push_be16(out, 0);
  u32 off = 12 + 16 * tables.len;
  for (const SynthTable& t : tables) {
    push_be32(out, t.tag);
    push_be32(out, 0);
    push_be32(out, off);
    push_be32(out, t.bytes.len);
    off += (t.bytes.len + 3u) & ~3u;
  }
  for (const SynthTable& t : tables) {
    out.append(t.bytes.data, t.bytes.len);
    while (out.len & 3u) out.push(0);
  }
  return out;
}

Array<u8> make_cff_table(Slice<const u8> cs1, Slice<const u8> cs2) {
  Array<u8> cff;
  const u8 hdr[] = {
      1,    0, 4, 1,  // header
      0,    1, 1, 1, 2,  'A',  // Name INDEX (ends at 10)
      0,    1, 1, 1, 7,  // Top DICT INDEX header
      0x1D, 0, 0, 0, 25, 17,  // CharStrings offset = 25, op 17 (ends at 21)
      0,    0,  // String INDEX (ends at 23)
      0,    0,  // Global Subr INDEX (ends at 25)
  };
  cff.append(hdr, sizeof hdr);
  // CharStrings INDEX for 5 glyphs.
  push_be16(cff, 5);
  cff.push(2);  // offSize = 2
  u16 o0 = 1;
  u16 o1 = (u16)(o0 + 1);
  u16 o2 = (u16)(o1 + cs1.len);
  u16 o3 = (u16)(o2 + cs2.len);
  u16 o4 = (u16)(o3 + 1);
  u16 o5 = (u16)(o4 + 1);
  push_be16(cff, o0);
  push_be16(cff, o1);
  push_be16(cff, o2);
  push_be16(cff, o3);
  push_be16(cff, o4);
  push_be16(cff, o5);
  cff.push(0x0E);
  cff.append(cs1.data, cs1.len);
  cff.append(cs2.data, cs2.len);
  cff.push(0x0E);
  cff.push(0x0E);
  return cff;
}

// Builds a minimal TrueType font with empty outlines plus an optional extra table (e.g. GSUB).
Array<u8> make_empty_ttf_with(u32 tag, const Array<u8>& table_bytes, u16 num_glyphs = 5) {
  Array<SynthTable> extra;
  {
    SynthTable& loca = extra.emplace();
    loca.tag = text::ot_tag('l', 'o', 'c', 'a');
    loca.bytes.resize(((u32)num_glyphs + 1) * 4);
    memset(loca.bytes.data, 0, loca.bytes.len);
  }
  {
    SynthTable& glyf = extra.emplace();
    glyf.tag = text::ot_tag('g', 'l', 'y', 'f');
    glyf.bytes.resize(4);
    memset(glyf.bytes.data, 0, glyf.bytes.len);
  }
  {
    SynthTable& t = extra.emplace();
    t.tag = tag;
    t.bytes.append(table_bytes.data, table_bytes.len);
  }
  return make_synth_font(false, extra.slice(), num_glyphs);
}

// CFF outlines without OS/2 call glyph_top on 'x' and 'H'; out-of-range, Inf, and NaN coordinates
// must return 0 instead of triggering undefined float-to-i16 conversion.
TEST(font_cff_glyph_top_out_of_range_and_nan) {
  // 65534 (> 32767) and -65536 (< -32768).
  const u8 cs_over[] = {0x1C, 0x7F, 0xFF, 0x04, 0x1C, 0x7F, 0xFF, 0x07, 0x1C, 0x00, 0x64, 0x06, 0x0E};
  const u8 cs_under[] = {0x1C, 0x80, 0x00, 0x1C, 0x80, 0x00, 0x0C, 0x0A, 0x04, 0x1C, 0x00, 0x64, 0x06, 0x0E};
  // NaN (Inf - Inf) and +Inf (32767^16 in f32).
  const u8 cs_nan[] = {0x1C, 0x7F, 0xFF, 0x0C, 0x1B, 0x0C, 0x18, 0x0C, 0x1B, 0x0C, 0x18, 0x0C, 0x1B, 0x0C, 0x18,
                       0x0C, 0x1B, 0x0C, 0x18, 0x0C, 0x1B, 0x0C, 0x0B, 0x04, 0x1C, 0x00, 0x64, 0x06, 0x0E};
  const u8 cs_inf[] = {0x1C, 0x7F, 0xFF, 0x0C, 0x1B, 0x0C, 0x18, 0x0C, 0x1B, 0x0C, 0x18, 0x0C, 0x1B,
                       0x0C, 0x18, 0x0C, 0x1B, 0x0C, 0x18, 0x04, 0x1C, 0x00, 0x64, 0x06, 0x0E};
  // Valid heights: x_height = 500, cap_height = 700.
  const u8 cs_x[] = {0x1C, 0x01, 0xF4, 0x04, 0x1C, 0x00, 0x64, 0x06, 0x0E};
  const u8 cs_h[] = {0x1C, 0x02, 0xBC, 0x04, 0x1C, 0x00, 0x64, 0x06, 0x0E};

  auto init_pair = [](Slice<const u8> a, Slice<const u8> b, i32* xh, i32* ch) {
    Array<SynthTable> extra;
    SynthTable& c = extra.emplace();
    c.tag = text::ot_tag('C', 'F', 'F', ' ');
    c.bytes = make_cff_table(a, b);
    Array<u8> bytes = make_synth_font(true, extra.slice());
    Font f;
    REQUIRE(text::font_init(&f, bytes.data, bytes.len));
    *xh = f.x_height;
    *ch = f.cap_height;
    text::font_unload(&f);
  };

  i32 xh = -1, ch = -1;
  init_pair({cs_over, sizeof cs_over}, {cs_under, sizeof cs_under}, &xh, &ch);
  EXPECT_EQ(xh, 0);
  EXPECT_EQ(ch, 0);
  init_pair({cs_nan, sizeof cs_nan}, {cs_inf, sizeof cs_inf}, &xh, &ch);
  EXPECT_EQ(xh, 0);
  EXPECT_EQ(ch, 0);
  init_pair({cs_x, sizeof cs_x}, {cs_h, sizeof cs_h}, &xh, &ch);
  EXPECT_EQ(xh, 500);
  EXPECT_EQ(ch, 700);
}

// Synthetic bolding must run in O(N) on contours with long runs of coincident vertices and produce
// the same bold bitmap as the deduplicated contour.
// Note: embolden output is identical between the O(N) and old O(N^2) scans, so embolden_steps is a
// work-bound guard via IW_TEST_EMBOLDEN_STEP (fails when the O(N) fix is reverted with the hook
// kept, while output equivalence passes on base).
TEST(font_embolden_coincident_contour_is_linear) {
  auto append_glyph_hdr = [](Array<u8>& g, u16 end_pt, i16 x1, i16 y1) {
    push_be16(g, 1);  // 1 contour
    push_be16(g, 0);
    push_be16(g, 0);
    push_be16(g, (u16)x1);
    push_be16(g, (u16)y1);
    push_be16(g, end_pt);
    push_be16(g, 0);  // instructionLength = 0
  };
  Array<SynthTable> extra;
  Array<u8>& loca = extra.emplace().bytes;
  extra.last().tag = text::ot_tag('l', 'o', 'c', 'a');
  Array<u8>& glyf = extra.emplace().bytes;
  extra.last().tag = text::ot_tag('g', 'l', 'y', 'f');

  u32 offs[6] = {};
  offs[0] = 0;
  offs[1] = 0;  // glyph 0 empty

  // Glyph 1: 1024 coincident on-curve points at (0, 0).
  append_glyph_hdr(glyf, 1023, 0, 0);
  const u8 flags1[] = {0x39, 255, 0x39, 255, 0x39, 255, 0x39, 255};
  glyf.append(flags1, sizeof flags1);
  while (glyf.len & 3u) glyf.push(0);
  offs[2] = glyf.len;

  // Glyph 2: triangle {(0, 0), (500, 0), (250, 500)} with (0, 0) repeated 1023 times (1025 points).
  append_glyph_hdr(glyf, 1024, 500, 500);
  const u8 flags2[] = {0x39, 255, 0x39, 255, 0x39, 255, 0x39, 254, 0x21, 0x01};
  glyf.append(flags2, sizeof flags2);
  push_be16(glyf, 500);
  push_be16(glyf, (u16)(i16)-250);
  push_be16(glyf, 500);
  while (glyf.len & 3u) glyf.push(0);
  offs[3] = glyf.len;

  // Glyph 3: exact same triangle with 3 distinct points.
  append_glyph_hdr(glyf, 2, 500, 500);
  const u8 flags3[] = {0x31, 0x21, 0x01};
  glyf.append(flags3, sizeof flags3);
  push_be16(glyf, 500);
  push_be16(glyf, (u16)(i16)-250);
  push_be16(glyf, 500);
  while (glyf.len & 3u) glyf.push(0);
  offs[4] = glyf.len;
  offs[5] = glyf.len;  // glyph 4 empty
  for (u32 o : offs) push_be32(loca, o);

  Array<u8> bytes = make_synth_font(false, extra.slice());
  Font f;
  REQUIRE(text::font_init(&f, bytes.data, bytes.len));
  Atlas at(256);
  GlyphBitmap b1, b2, b3;

  embolden_steps = 0;
  REQUIRE(text::atlas_glyph(&at.a, f, 1, 32, 0, &b1, text::GlyphBold));
  u64 steps_all = embolden_steps;
  if (test::verbose()) log_info("embolden all-coincident (1024 pts): %llu steps", (unsigned long long)steps_all);
  EXPECT(steps_all <= 4096);

  embolden_steps = 0;
  REQUIRE(text::atlas_glyph(&at.a, f, 2, 32, 0, &b2, text::GlyphBold));
  u64 steps_partial = embolden_steps;
  if (test::verbose()) log_info("embolden partial-coincident (1025 pts): %llu steps", (unsigned long long)steps_partial);
  EXPECT(steps_partial <= 4096);

  REQUIRE(text::atlas_glyph(&at.a, f, 3, 32, 0, &b3, text::GlyphBold));
  REQUIRE(b2.w > 0 && b2.h > 0 && b2.w == b3.w && b2.h == b3.h && b2.ox == b3.ox && b2.oy == b3.oy);
  u32 diff = 0;
  for (i32 y = 0; y < b2.h; y++)
    for (i32 x = 0; x < b2.w; x++)
      diff += at.a.pixels[(usize)(b2.y + y) * (usize)at.a.size + (usize)(b2.x + x)] !=
              at.a.pixels[(usize)(b3.y + y) * (usize)at.a.size + (usize)(b3.x + x)];
  EXPECT_EQ(diff, 0);
  text::font_unload(&f);
}

// GSUB font_substitute must reject truncated/self-aliasing subtables and bound work on aliased
// LigatureSubst subtables while still applying valid ligatures.
TEST(font_gsub_substitute_bounds_work_and_oob) {
  auto make_gsub = [](const Array<u8>& lookup_bytes) {
    Array<u8> gsub;
    push_be32(gsub, 0x00010000);
    push_be16(gsub, 10);  // scriptList (empty)
    push_be16(gsub, 12);  // featureList (empty)
    push_be16(gsub, 14);  // lookupList
    push_be16(gsub, 0);  // 0 scripts
    push_be16(gsub, 0);  // 0 features
    push_be16(gsub, 1);  // 1 lookup
    push_be16(gsub, 4);  // lookup 0 at lookupList + 4 = 18
    gsub.append(lookup_bytes.data, lookup_bytes.len);
    return make_empty_ttf_with(text::ot_tag('G', 'S', 'U', 'B'), gsub);
  };

  // Case 1a: Truncated Lookup subtableOffsets[] (count=4, only 3 offsets present, j=3 is OOB).
  // Without ot_lookup clamping count, j=3 reads OOB 0 and self-aliases the Lookup header as
  // SingleSubst Format 1 with Coverage Format 1 at +6 (the 3 offset words {1, 1, 2}), fabricating
  // glyph 2 -> 6.
  {
    Array<u8> lk;
    push_be16(lk, 1);  // LookupType=1 (SingleSubst), aliased as SingleSubst Format 1
    push_be16(lk, 6);  // LookupFlag=6, aliased as coverageOffset=6 (points to off+6)
    push_be16(lk, 4);  // subTableCount=4 (truncated: only 3 offset words follow), aliased as delta=4
    push_be16(lk, 1);  // subtableOffsets[0]=1 (invalid), also Coverage Format 1: format=1
    push_be16(lk, 1);  // subtableOffsets[1]=1 (invalid), also Coverage Format 1: glyphCount=1
    push_be16(lk, 2);  // subtableOffsets[2]=2 (fmt=6, ignored), also Coverage Format 1: glyph=2
    Array<u8> bytes = make_gsub(lk);
    Font f;
    REQUIRE(text::font_init(&f, bytes.data, bytes.len));
    u16 gs[] = {2}, out = 0;
    EXPECT_EQ(text::font_substitute(f, 0, gs, 1, &out), 0);
    text::font_unload(&f);
  }

  // Case 1b: In-bounds self-aliasing subtableOffsets[0] = 0. Without ot_subtable rejecting rel=0,
  // st aliases the Lookup header as SingleSubst Format 1 with Coverage Format 1 at +8, fabricating
  // glyph 2 -> 3.
  {
    Array<u8> lk;
    push_be16(lk, 1);  // LookupType=1, aliased as SingleSubst Format 1
    push_be16(lk, 8);  // LookupFlag=8, aliased as coverageOffset=8 (points to off+8)
    push_be16(lk, 1);  // subTableCount=1, aliased as delta=1
    push_be16(lk, 0);  // subtableOffsets[0]=0 (self-alias!)
    push_be16(lk, 1);  // Coverage Format 1 at off+8: format=1
    push_be16(lk, 1);  // glyphCount=1
    push_be16(lk, 2);  // glyph=2
    Array<u8> bytes = make_gsub(lk);
    Font f;
    REQUIRE(text::font_init(&f, bytes.data, bytes.len));
    u16 gs[] = {2}, out = 0;
    EXPECT_EQ(text::font_substitute(f, 0, gs, 1, &out), 0);
    text::font_unload(&f);
  }

  // Case 1c: Truncated SingleSubst Format 2 missing substituteGlyphIDs[cov]. Without the bounds
  // check on st + 6 + 2 * cov, it fabricates glyph 2 -> 0 from an OOB read.
  {
    Array<u8> lk;
    push_be16(lk, 1);  // LookupType=1 (SingleSubst)
    push_be16(lk, 0);  // flag
    push_be16(lk, 1);  // subTableCount=1
    push_be16(lk, 8);  // subtableOffsets[0]=8
    // SingleSubst Format 2 at st = off+8: claims 10 substitutes, ends right after Coverage (st+16).
    push_be16(lk, 2);  // format=2
    push_be16(lk, 6);  // coverageOffset=6 (at st+6)
    push_be16(lk, 10);  // glyphCount=10 (substituteGlyphIDs[6] at st+18 is past EOF!)
    // Coverage Format 2 at st+6 (10 bytes): glyphs 1..3 start at coverage index 5 -> glyph 2 = 6.
    push_be16(lk, 2);
    push_be16(lk, 1);
    push_be16(lk, 1);
    push_be16(lk, 3);
    push_be16(lk, 5);
    Array<u8> bytes = make_gsub(lk);
    Font f;
    REQUIRE(text::font_init(&f, bytes.data, bytes.len));
    u16 gs[] = {2}, out = 99;
    EXPECT_EQ(text::font_substitute(f, 0, gs, 1, &out), 0);
    text::font_unload(&f);
  }

  // Case 2: Aliased subtables pointing to a LigatureSubst whose LigatureSet claims 512 ligatures
  // but is truncated to 2 bytes at EOF, followed by a valid tail subtable matching {1, 2} -> 3.
  // Within budget (512 truncated subtables), nligs clamping keeps work bounded so the tail still
  // matches; past the 4096 budget (4096 truncated subtables), only the budget prevents matching
  // the tail subtable (the old unbounded code scans past 4096 and returns 2).
  {
    auto make_trunc = [&](u16 n_trunc) {
      Array<u8> lk;
      push_be16(lk, 4);  // LigatureSubst
      push_be16(lk, 0);
      push_be16(lk, (u16)(n_trunc + 1));
      u16 st_valid = (u16)(6 + 2 * (n_trunc + 1));
      u16 st_trunc = (u16)(st_valid + 24);
      for (u16 i = 0; i < n_trunc; i++) push_be16(lk, st_trunc);
      push_be16(lk, st_valid);
      // Valid LigatureSubst Format 1 at st_valid (24 bytes): {1, 2} -> 3.
      push_be16(lk, 1);
      push_be16(lk, 8);  // coverage at st + 8
      push_be16(lk, 1);
      push_be16(lk, 14);  // LigatureSet at st + 14
      push_be16(lk, 1);
      push_be16(lk, 1);
      push_be16(lk, 1);  // Coverage Format 1: glyph 1
      push_be16(lk, 1);
      push_be16(lk, 4);  // LigatureSet: 1 ligature at set + 4
      push_be16(lk, 3);  // ligGlyph = 3
      push_be16(lk, 2);  // compCount = 2
      push_be16(lk, 2);  // component[1] = 2
      // Truncated LigatureSubst Format 1 at st_trunc (16 bytes, ends right at EOF):
      // LigatureSet claims 512 ligatures with 0 offset bytes following.
      push_be16(lk, 1);
      push_be16(lk, 8);
      push_be16(lk, 1);
      push_be16(lk, 14);
      push_be16(lk, 1);
      push_be16(lk, 1);
      push_be16(lk, 1);
      push_be16(lk, 512);
      return make_gsub(lk);
    };

    // 512 truncated subtables: non-matching input stays bounded and valid tail still applies.
    {
      Array<u8> bytes = make_trunc(512);
      Font f;
      REQUIRE(text::font_init(&f, bytes.data, bytes.len));
      u16 miss[] = {1, 5}, gs[] = {1, 2}, out = 0;
      font_reads = 0;
      EXPECT_EQ(text::font_substitute(f, 0, miss, 2, &out), 0);
      if (test::verbose()) log_info("GSUB truncated LigatureSet (512): %llu reads", (unsigned long long)font_reads);
      EXPECT(font_reads <= 20000);
      EXPECT_EQ(text::font_substitute(f, 0, gs, 2, &out), 2);
      EXPECT_EQ(out, 3);
      text::font_unload(&f);
    }

    // 4096 truncated subtables: budget (4096) exhausts before subtable 4096, so {1, 2} -> 3 is
    // not applied.
    {
      Array<u8> bytes = make_trunc(4096);
      Font f;
      REQUIRE(text::font_init(&f, bytes.data, bytes.len));
      u16 gs[] = {1, 2}, out = 0;
      font_reads = 0;
      EXPECT_EQ(text::font_substitute(f, 0, gs, 2, &out), 0);
      if (test::verbose()) log_info("GSUB truncated LigatureSet (4096): %llu reads", (unsigned long long)font_reads);
      EXPECT(font_reads <= 50000);
      text::font_unload(&f);
    }
  }

  // Case 3: In-bounds aliased subtables x 512 aliased non-matching ligatures ({1, 4} -> 3),
  // followed by a valid tail subtable matching {1, 2} -> 5. With 1 aliased subtable (513 work <
  // 4096), the tail matches; with 512 aliased subtables, the 4096 budget stops during subtable 7
  // before the tail, so {1, 2} -> 5 is not applied (the old unbounded code scans all 512 x 512
  // ligatures and returns 2).
  {
    constexpr u16 n = 512;
    auto make_aliased = [&](u16 n_sub) {
      Array<u8> lk;
      push_be16(lk, 4);
      push_be16(lk, 0);
      push_be16(lk, (u16)(n_sub + 1));
      u16 st_off = (u16)(6 + 2 * (n_sub + 1));
      u16 st_tail = (u16)(st_off + 14 + 2 + 2 * n + 6);
      for (u16 i = 0; i < n_sub; i++) push_be16(lk, st_off);
      push_be16(lk, st_tail);
      // Aliased subtable at st_off: 512 offsets all pointing to {1, 4} -> 3.
      push_be16(lk, 1);
      push_be16(lk, 8);  // coverage at st + 8
      push_be16(lk, 1);
      push_be16(lk, 14);  // LigatureSet at st + 14
      push_be16(lk, 1);
      push_be16(lk, 1);
      push_be16(lk, 1);
      push_be16(lk, n);
      u16 lig_off = (u16)(2 + 2 * n);
      for (u16 i = 0; i < n; i++) push_be16(lk, lig_off);
      push_be16(lk, 3);  // ligGlyph
      push_be16(lk, 2);  // compCount = 2
      push_be16(lk, 4);  // component[1] = 4 (does not match input glyph 2)
      // Tail subtable at st_tail (24 bytes): matches {1, 2} -> 5.
      push_be16(lk, 1);
      push_be16(lk, 8);
      push_be16(lk, 1);
      push_be16(lk, 14);
      push_be16(lk, 1);
      push_be16(lk, 1);
      push_be16(lk, 1);
      push_be16(lk, 1);
      push_be16(lk, 4);
      push_be16(lk, 5);  // ligGlyph = 5
      push_be16(lk, 2);  // compCount = 2
      push_be16(lk, 2);  // component[1] = 2
      return make_gsub(lk);
    };

    // Sanity check: with 1 aliased subtable (within budget), the tail ligature {1, 2} -> 5 applies.
    {
      Array<u8> bytes = make_aliased(1);
      Font f;
      REQUIRE(text::font_init(&f, bytes.data, bytes.len));
      u16 gs[] = {1, 2}, out = 0;
      EXPECT_EQ(text::font_substitute(f, 0, gs, 2, &out), 2);
      EXPECT_EQ(out, 5);
      text::font_unload(&f);
    }

    // 512 aliased subtables: budget (4096) stops before the tail subtable so {1, 2} -> 5 is not
    // applied, while {1, 4} -> 3 in subtable 0 still matches.
    {
      Array<u8> bytes = make_aliased(n);
      Font f;
      REQUIRE(text::font_init(&f, bytes.data, bytes.len));
      u16 gs[] = {1, 2}, out = 0;
      font_reads = 0;
      EXPECT_EQ(text::font_substitute(f, 0, gs, 2, &out), 0);
      if (test::verbose()) log_info("GSUB aliased LigatureSubst: %llu reads", (unsigned long long)font_reads);
      EXPECT(font_reads <= 40000);
      u16 match[] = {1, 4};
      EXPECT_EQ(text::font_substitute(f, 0, match, 2, &out), 2);
      EXPECT_EQ(out, 3);
      text::font_unload(&f);
    }
  }
}

// font_lookup_coverage must charge its work budget for out-of-range Format 1 entries and inverted
// Format 2 ranges instead of spinning past the budget with zero bits marked.
TEST(font_gsub_coverage_budget_counts_skipped_entries) {
  auto make_cov_gsub = [](u16 nsub, const Array<u8>& cov_bytes) {
    Array<u8> gsub;
    push_be32(gsub, 0x00010000);
    push_be16(gsub, 10);
    push_be16(gsub, 12);
    push_be16(gsub, 14);
    push_be16(gsub, 0);
    push_be16(gsub, 0);
    push_be16(gsub, 1);
    push_be16(gsub, 4);  // lookup 0 at 18
    push_be16(gsub, 1);  // SingleSubst
    push_be16(gsub, 0);
    push_be16(gsub, nsub);
    u16 st_off = (u16)(6 + 2 * nsub);
    for (u16 i = 0; i < nsub; i++) push_be16(gsub, st_off);
    push_be16(gsub, 1);  // SingleSubst Format 1
    push_be16(gsub, 6);  // coverageOffset = 6
    push_be16(gsub, 0);  // deltaGlyphID = 0
    gsub.append(cov_bytes.data, cov_bytes.len);
    return make_empty_ttf_with(text::ot_tag('G', 'S', 'U', 'B'), gsub);
  };

  // Case 1: 64 aliased subtables x 64 out-of-range Format 1 glyph IDs (4096 > budget 1044).
  {
    Array<u8> cov;
    push_be16(cov, 1);
    push_be16(cov, 64);
    for (u32 i = 0; i < 64; i++) push_be16(cov, 0xFFFF);
    Array<u8> bytes = make_cov_gsub(64, cov);
    Font f;
    REQUIRE(text::font_init(&f, bytes.data, bytes.len));
    u64 bits[1] = {};
    font_reads = 0;
    text::font_lookup_coverage(f, 0, bits);
    if (test::verbose()) log_info("GSUB Format 1 skipped coverage: %llu reads", (unsigned long long)font_reads);
    EXPECT_EQ(bits[0], ~0ull);
    EXPECT(font_reads <= 5000);
    text::font_unload(&f);
  }

  // Case 2: 64 aliased subtables x 64 inverted Format 2 ranges (first=4 > last=1).
  {
    Array<u8> cov;
    push_be16(cov, 2);
    push_be16(cov, 64);
    for (u32 i = 0; i < 64; i++) {
      push_be16(cov, 4);
      push_be16(cov, 1);
      push_be16(cov, 0);
    }
    Array<u8> bytes = make_cov_gsub(64, cov);
    Font f;
    REQUIRE(text::font_init(&f, bytes.data, bytes.len));
    u64 bits[1] = {};
    font_reads = 0;
    text::font_lookup_coverage(f, 0, bits);
    if (test::verbose()) log_info("GSUB Format 2 inverted coverage: %llu reads", (unsigned long long)font_reads);
    EXPECT_EQ(bits[0], ~0ull);
    EXPECT(font_reads <= 5000);
    text::font_unload(&f);
  }

  // Case 3: Normal valid Format 2 range marks only covered glyphs.
  {
    Array<u8> cov;
    push_be16(cov, 2);
    push_be16(cov, 1);
    push_be16(cov, 1);
    push_be16(cov, 3);
    push_be16(cov, 0);
    Array<u8> bytes = make_cov_gsub(1, cov);
    Font f;
    REQUIRE(text::font_init(&f, bytes.data, bytes.len));
    u64 bits[1] = {};
    text::font_lookup_coverage(f, 0, bits);
    EXPECT_EQ(bits[0], 0x0Eull);  // glyphs 1, 2, 3
    text::font_unload(&f);
  }
}

// font_lookup_coverage must return early on 0-glyph fonts or null output buffers so budget
// exhaustion never calls memset(nullptr, 0xFF, 0) (UB under C/C++ and UBSan).
TEST(font_gsub_coverage_zero_glyphs_and_null_bits) {
  Array<u8> gsub;
  push_be32(gsub, 0x00010000);
  push_be16(gsub, 10);
  push_be16(gsub, 12);
  push_be16(gsub, 14);
  push_be16(gsub, 0);
  push_be16(gsub, 0);
  push_be16(gsub, 1);
  push_be16(gsub, 4);  // lookup 0 at 18
  push_be16(gsub, 1);  // SingleSubst
  push_be16(gsub, 0);
  constexpr u16 nsub = 64;
  push_be16(gsub, nsub);
  u16 st_off = (u16)(6 + 2 * nsub);
  for (u16 i = 0; i < nsub; i++) push_be16(gsub, st_off);
  push_be16(gsub, 1);  // SingleSubst Format 1
  push_be16(gsub, 6);  // coverageOffset = 6
  push_be16(gsub, 0);
  push_be16(gsub, 1);  // Coverage Format 1 with 64 entries (64 * 64 = 4096 > budget 1024)
  push_be16(gsub, 64);
  for (u32 i = 0; i < 64; i++) push_be16(gsub, 0);

  // 0-glyph font (maxp.numGlyphs == 0): shape.cpp passes Array::data == nullptr.
  {
    Array<u8> bytes = make_empty_ttf_with(text::ot_tag('G', 'S', 'U', 'B'), gsub, 0);
    Font f;
    REQUIRE(text::font_init(&f, bytes.data, bytes.len));
    REQUIRE_EQ(f.num_glyphs, 0);
    font_reads = 0;
    text::font_lookup_coverage(f, 0, nullptr);
    EXPECT_EQ(font_reads, 0);
    u64 sentinel = 0x123456789ABCDEF0ull;
    text::font_lookup_coverage(f, 0, &sentinel);
    EXPECT_EQ(sentinel, 0x123456789ABCDEF0ull);
    EXPECT_EQ(font_reads, 0);
    text::font_unload(&f);
  }

  // Non-empty font with null bits must also return cleanly without dereferencing nullptr.
  {
    Array<u8> bytes = make_empty_ttf_with(text::ot_tag('G', 'S', 'U', 'B'), gsub, 5);
    Font f;
    REQUIRE(text::font_init(&f, bytes.data, bytes.len));
    font_reads = 0;
    text::font_lookup_coverage(f, 0, nullptr);
    EXPECT_EQ(font_reads, 0);
    text::font_unload(&f);
  }
}

// font_feature_lookups must clamp truncated LangSys tables (without fabricating feature 0) and
// bound work on aliased feature/lookup lists while preserving valid required features.
TEST(font_gsub_feature_lookups_bounds_work_and_truncated_langsys) {
  // Builds a GSUB table with:
  //   feature 0 ('liga'): nlookups duplicate copies of alias_lk
  //   feature 1 ('liga'): 1 lookup = tail_lk (placed at the end of featureIndices[])
  //   feature 2 ('liga', when has_req): 1 lookup = req_lk (referenced by reqFeatureIndex)
  auto make_feat_gsub = [](bool has_req, u16 n_alias, u16 nlookups, u16 alias_lk, u16 tail_lk, u16 req_lk) {
    Array<u8> gsub;
    push_be32(gsub, 0x00010000);
    push_be16(gsub, 10);  // scriptList at 10
    u16 nfeat = (u16)(n_alias + 1);
    u16 flist_off = (u16)(10 + 18 + 2 * nfeat);
    u16 nfeatures = has_req ? 3 : 2;
    u16 f0_off = (u16)(2 + 6 * nfeatures);
    u16 f1_off = (u16)(f0_off + 4 + 2 * nlookups);
    u16 f2_off = (u16)(f1_off + 6);
    u16 end_off = has_req ? (u16)(f2_off + 6) : f2_off;
    push_be16(gsub, flist_off);
    push_be16(gsub, (u16)(flist_off + end_off));  // lookupList (empty)
    // ScriptList at 10: 1 script 'DFLT' at +8 (=18).
    push_be16(gsub, 1);
    push_be32(gsub, text::ot_tag('D', 'F', 'L', 'T'));
    push_be16(gsub, 8);
    // Script at 18: defaultLangSys at +4 (=22), langSysCount=0.
    push_be16(gsub, 4);
    push_be16(gsub, 0);
    // LangSys at 22: lookupOrder=0, reqFeatureIndex, featureIndexCount, featureIndices[].
    push_be16(gsub, 0);
    push_be16(gsub, has_req ? (u16)2 : (u16)0xFFFF);
    push_be16(gsub, nfeat);
    for (u16 i = 0; i < n_alias; i++) push_be16(gsub, 0);
    push_be16(gsub, 1);
    // FeatureList at flist_off.
    push_be16(gsub, nfeatures);
    push_be32(gsub, text::ot_tag('l', 'i', 'g', 'a'));
    push_be16(gsub, f0_off);
    push_be32(gsub, text::ot_tag('l', 'i', 'g', 'a'));
    push_be16(gsub, f1_off);
    if (has_req) {
      push_be32(gsub, text::ot_tag('l', 'i', 'g', 'a'));
      push_be16(gsub, f2_off);
    }
    // Feature 0: nlookups duplicates of alias_lk.
    push_be16(gsub, 0);
    push_be16(gsub, nlookups);
    for (u16 i = 0; i < nlookups; i++) push_be16(gsub, alias_lk);
    // Feature 1 (tail): 1 lookup = tail_lk.
    push_be16(gsub, 0);
    push_be16(gsub, 1);
    push_be16(gsub, tail_lk);
    // Feature 2 (required): 1 lookup = req_lk.
    if (has_req) {
      push_be16(gsub, 0);
      push_be16(gsub, 1);
      push_be16(gsub, req_lk);
    }
    push_be16(gsub, 0);  // LookupList: 0 lookups
    return make_empty_ttf_with(text::ot_tag('G', 'S', 'U', 'B'), gsub);
  };

  // Case 1: Truncated 6-byte LangSys at EOF (featureIndexCount=512, 0 bytes present).
  // Put FeatureList BEFORE ScriptList so LangSys is genuinely truncated at EOF!
  {
    Array<u8> gsub;
    push_be32(gsub, 0x00010000);
    constexpr u16 nlookups = 512;
    u16 flist_off = 10;
    u16 slist_off = (u16)(flist_off + 12 + 2 * nlookups);
    push_be16(gsub, slist_off);
    push_be16(gsub, flist_off);
    push_be16(gsub, 0);
    // FeatureList at 10: 1 'liga' feature with 512 lookups = 7.
    push_be16(gsub, 1);
    push_be32(gsub, text::ot_tag('l', 'i', 'g', 'a'));
    push_be16(gsub, 8);
    push_be16(gsub, 0);
    push_be16(gsub, nlookups);
    for (u16 i = 0; i < nlookups; i++) push_be16(gsub, 7);
    // ScriptList at slist_off with truncated 6-byte LangSys right at EOF.
    push_be16(gsub, 1);
    push_be32(gsub, text::ot_tag('D', 'F', 'L', 'T'));
    push_be16(gsub, 8);
    push_be16(gsub, 4);
    push_be16(gsub, 0);
    push_be16(gsub, 0);
    push_be16(gsub, 0xFFFF);  // no required feature
    push_be16(gsub, 512);  // truncated!

    Array<u8> bytes = make_empty_ttf_with(text::ot_tag('G', 'S', 'U', 'B'), gsub);
    Font f;
    REQUIRE(text::font_init(&f, bytes.data, bytes.len));
    u16 out[16] = {};
    font_reads = 0;
    u32 n = text::font_feature_lookups(f, false, text::ot_tag('l', 'a', 't', 'n'), text::ot_tag('l', 'i', 'g', 'a'), out, 16);
    if (test::verbose()) log_info("GSUB truncated LangSys: n=%u, %llu reads", n, (unsigned long long)font_reads);
    EXPECT_EQ(n, 0);
    EXPECT(font_reads <= 500);
    text::font_unload(&f);
  }

  // Case 2: In-bounds 512 aliased feature indices x 512 duplicate lookup 7s, followed by a
  // distinct tail feature (lookup 11) past the 4,352 budget. Within budget (1 alias), lookup 11
  // is returned; with 512 aliases, only the budget excludes lookup 11 (the old unbounded code
  // scans all 512 x 512 entries and returns {7, 11}).
  {
    {
      Array<u8> bytes = make_feat_gsub(false, 1, 512, 7, 11, 0);
      Font f;
      REQUIRE(text::font_init(&f, bytes.data, bytes.len));
      u16 out[16] = {};
      u32 n = text::font_feature_lookups(f, false, text::ot_tag('l', 'a', 't', 'n'), text::ot_tag('l', 'i', 'g', 'a'), out, 16);
      EXPECT_EQ(n, 2);
      EXPECT_EQ(out[0], 7);
      EXPECT_EQ(out[1], 11);
      text::font_unload(&f);
    }
    {
      Array<u8> bytes = make_feat_gsub(false, 512, 512, 7, 11, 0);
      Font f;
      REQUIRE(text::font_init(&f, bytes.data, bytes.len));
      u16 out[16] = {};
      font_reads = 0;
      u32 n = text::font_feature_lookups(f, false, text::ot_tag('l', 'a', 't', 'n'), text::ot_tag('l', 'i', 'g', 'a'), out, 16);
      if (test::verbose()) log_info("GSUB aliased LangSys: n=%u, %llu reads", n, (unsigned long long)font_reads);
      EXPECT_EQ(n, 1);
      EXPECT_EQ(out[0], 7);
      EXPECT(font_reads <= 20000);
      text::font_unload(&f);
    }
  }

  // Case 3: Required feature (lookup 7) is checked before a budget-exhausting featureIndices[]
  // list (128 aliases to feature 0 with 512 duplicate lookup 9s = 65,664 > budget 4,352), followed
  // by a distinct tail feature (lookup 11) past the budget. Required lookup 7 is preserved while
  // tail lookup 11 is cut off by the budget (the old unbounded code returns {7, 9, 11}).
  {
    {
      Array<u8> bytes = make_feat_gsub(true, 1, 512, 9, 11, 7);
      Font f;
      REQUIRE(text::font_init(&f, bytes.data, bytes.len));
      u16 out[16] = {};
      u32 n = text::font_feature_lookups(f, false, text::ot_tag('l', 'a', 't', 'n'), text::ot_tag('l', 'i', 'g', 'a'), out, 16);
      EXPECT_EQ(n, 3);
      EXPECT_EQ(out[0], 7);
      EXPECT_EQ(out[1], 9);
      EXPECT_EQ(out[2], 11);
      text::font_unload(&f);
    }
    {
      Array<u8> bytes = make_feat_gsub(true, 128, 512, 9, 11, 7);
      Font f;
      REQUIRE(text::font_init(&f, bytes.data, bytes.len));
      u16 out[16] = {};
      font_reads = 0;
      u32 n = text::font_feature_lookups(f, false, text::ot_tag('l', 'a', 't', 'n'), text::ot_tag('l', 'i', 'g', 'a'), out, 16);
      if (test::verbose()) log_info("GSUB required feature priority: n=%u, %llu reads", n, (unsigned long long)font_reads);
      EXPECT_EQ(n, 2);
      EXPECT_EQ(out[0], 7);
      EXPECT_EQ(out[1], 9);
      EXPECT(font_reads <= 20000);
      text::font_unload(&f);
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Unicode segmentation

// The text with '|' before every allowed break and '!' before every mandatory one.
String break_marks(Str s, text::WordBreakMode mode = text::WordBreakMode::Normal, bool chromium = true) {
  String out;
  text::LineBreaker lb;
  text::linebreak_init(&lb, mode, chromium);
  for (usize i = 0; i < s.len();) {
    u32 cp;
    u32 n = utf8_decode(s.ptr + i, s.len() - i, &cp);
    text::BreakKind k = text::linebreak_step(&lb, cp);
    if (k == text::BreakKind::Allowed) out.append('|');
    if (k == text::BreakKind::Mandatory) out.append('!');
    out.append(Str(s.ptr + i, n));
    i += n;
  }
  return out;
}

TEST(linebreak_opportunities) {
  struct Row {
    Str in, out;
  };
  const Row rows[] = {
      {"Hello world", "Hello |world"},
      {"two  spaces", "two  |spaces"},
      {"well-known", "well-|known"},       // after hyphens
      {"and/or", "and/or"},                // Chromium: never after a slash between ASCII characters
      {"a\xC2\xA0" "b", "a\xC2\xA0" "b"},  // no-break space
      {"end. Next", "end. |Next"},         // never before closing punctuation
      {"(hello) x", "(hello) |x"},
      {"\"quoted\" x", "\"quoted\" |x"},
      {"$100 50% -5 1,000.5", "$100 |50% |-5 |1,000.5"},
      {"a\nb\r\nc", "a\n!b\r\n!c"},        // hard breaks, CR LF together
      {"ab\xE2\x80\x8B" "cd", "ab\xE2\x80\x8B|cd"},  // zero width space
      {"a\tb", "a\t|b"},
      {"e\xCC\x81x y", "e\xCC\x81x |y"},   // combining acute stays with its base
      // CJK: between ideographs, not before closing punctuation, small kana may start lines.
      {"\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E", "\xE6\x97\xA5|\xE6\x9C\xAC|\xE8\xAA\x9E"},
      {"\xE6\x97\xA5\xE3\x80\x82\xE8\xAA\x9E", "\xE6\x97\xA5\xE3\x80\x82|\xE8\xAA\x9E"},
      {"\xE3\x82\xA2\xE3\x83\x83\xE3\x83\x97", "\xE3\x82\xA2|\xE3\x83\x83|\xE3\x83\x97"},
      {"\xED\x95\x9C\xEA\xB8\x80 \xEB\x8B\xA8", "\xED\x95\x9C|\xEA\xB8\x80 |\xEB\x8B\xA8"},  // Hangul syllables
      // Emoji: ZWJ sequences and flags stay whole, flags pair up.
      {"\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB\xF0\x9F\x91\x8D",
       "\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB|\xF0\x9F\x91\x8D"},
      {"\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7\xF0\x9F\x87\xA9\xF0\x9F\x87\xAA",
       "\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7|\xF0\x9F\x87\xA9\xF0\x9F\x87\xAA"},
  };
  for (const Row& r : rows) {
    String got = break_marks(r.in);
    EXPECTF(got.str() == r.out, "breaks of \"%.*s\": got \"%s\", expected \"%.*s\"", (int)r.in.len(), r.in.ptr,
            got.c_str(), (int)r.out.len(), r.out.ptr);
  }
  using text::WordBreakMode;
  EXPECT_EQ(break_marks("abc de", WordBreakMode::BreakAll).str(), "a|b|c |d|e");
  EXPECT_EQ(break_marks("ab.", WordBreakMode::BreakAll).str(), "a|b.");  // punctuation rules still hold
  EXPECT_EQ(break_marks("\xE6\x97\xA5\xE6\x9C\xAC \xE8\xAA\x9E", WordBreakMode::KeepAll).str(),
            "\xE6\x97\xA5\xE6\x9C\xAC |\xE8\xAA\x9E");
  // Chromium's ASCII table and space rule against plain UAX #14.
  struct Pair {
    Str in, chromium, uax;
  };
  const Pair pairs[] = {
      {"and/or", "and/or", "and/|or"},
      {"foo )", "foo |)", "foo )"},           // Blink breaks after every space run
      {"ABCD-1234 x -5", "ABCD-|1234 |x |-5", "ABCD-1234 |x |-5"},
      {"a?b a,(b", "a?|b |a,|(b", "a?|b |a,|(b"},  // both agree here
      {"x?) a-)", "x?) |a-)", "x?) |a-)"},
  };
  for (const Pair& p : pairs) {
    String c = break_marks(p.in), u = break_marks(p.in, WordBreakMode::Normal, false);
    EXPECTF(c.str() == p.chromium && u.str() == p.uax,
            "\"%.*s\": chromium \"%s\" (want \"%.*s\"), uax \"%s\" (want \"%.*s\")", (int)p.in.len(), p.in.ptr,
            c.c_str(), (int)p.chromium.len(), p.chromium.ptr, u.c_str(), (int)p.uax.len(), p.uax.ptr);
  }
}

TEST(grapheme_clusters) {
  // Boundaries as byte offsets, walked with grapheme_next and back with grapheme_prev.
  struct Row {
    Str s;
    u32 n;
    u32 bounds[8];
  };
  const Row rows[] = {
      {"abc", 3, {1, 2, 3}},
      {"e\xCC\x81" "a", 2, {3, 4}},                // combining mark
      {"\r\nx", 2, {2, 3}},                        // CR LF is one cluster
      {"\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB!", 2, {11, 12}},           // ZWJ sequence
      {"\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD", 1, {8}},                             // skin tone modifier
      {"\xE2\x9D\xA4\xEF\xB8\x8F" "a", 2, {6, 7}},                              // variation selector
      {"\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7\xF0\x9F\x87\xA9", 2, {8, 12}},         // flags pair up
      {"\xE1\x84\x92\xE1\x85\xA1\xE1\x86\xAB" "a", 2, {9, 10}},                 // Hangul jamo L V T
  };
  for (const Row& r : rows) {
    usize at = 0;
    u32 i = 0;
    bool ok = true;
    while (at < r.s.len() && i < 8) {
      at = text::grapheme_next(r.s, at);
      ok = ok && i < r.n && at == r.bounds[i];
      i++;
    }
    ok = ok && i == r.n;
    for (u32 k = r.n; k-- > 0;) ok = ok && text::grapheme_prev(r.s, r.bounds[k]) == (k ? r.bounds[k - 1] : 0);
    EXPECTF(ok, "grapheme boundaries of \"%.*s\"", (int)r.s.len(), r.s.ptr);
  }
}

TEST(case_mapping) {
  u32 out[3];
  auto one = [&](u32 (*f)(u32, u32*), u32 cp) { return f(cp, out) == 1 ? out[0] : 0xFFFFFFFF; };
  EXPECT_EQ(one(text::char_to_upper, 'a'), 'A');
  EXPECT_EQ(one(text::char_to_upper, 0xE9), 0xC9);     // e acute
  EXPECT_EQ(one(text::char_to_upper, 0x101), 0x100);   // Latin Extended-A alternates
  EXPECT_EQ(one(text::char_to_upper, 0x3C9), 0x3A9);   // omega
  EXPECT_EQ(one(text::char_to_upper, 0x436), 0x416);   // zhe
  EXPECT_EQ(one(text::char_to_upper, 0xFF41), 0xFF21); // fullwidth a
  EXPECT_EQ(one(text::char_to_upper, '1'), '1');
  EXPECT_EQ(one(text::char_to_lower, 0x416), 0x436);
  EXPECT_EQ(one(text::char_to_lower, 'Q'), 'q');
  EXPECT(text::char_to_upper(0xDF, out) == 2 && out[0] == 'S' && out[1] == 'S');  // sharp s
  EXPECT(text::char_to_title(0xDF, out) == 2 && out[0] == 'S' && out[1] == 's');
  EXPECT_EQ(one(text::char_to_title, 0x1C6), 0x1C5);  // dz caron digraph: titlecase differs
  EXPECT_EQ(one(text::char_to_upper, 0x1C6), 0x1C4);
  EXPECT(text::char_to_lower(0x130, out) == 2 && out[0] == 'i' && out[1] == 0x307);
}

TEST(native_shape_rejects_out_of_range_glyph_id) {
  LoadedFont lf(kSans);
  REQUIRE(lf.ok);
  u32 script = text::native_shape::item_script('A', text::native_shape::kUnknownScript);
  const text::ShapeChar chars[2] = {{'A', 0}, {'Z', 1}};
  text::ShapeParams p;
  p.size = 16;
  Arena a{};
  text::native_shape::FaceHandle h(&lf.f);
  struct Guard {
    text::native_shape::FaceHandle* h;
    Arena* a;
    ~Guard() {
      if (h->release) h->release(h->object);
      arena_destroy(*a);
    }
  } guard{&h, &a};
  Array<text::Glyph> out;
  bool ok = text::native_shape::run(h, chars, 2, script, false, p, a, &out);
#if IW_OS_LINUX
  if (!ok) return test::skip("libharfbuzz.so.0 unavailable");
#else
  REQUIRE(ok);
#endif
  REQUIRE_EQ(out.len, 2u);
  u16 lo = min(out[0].id, out[1].id), hi = max(out[0].id, out[1].id);
  REQUIRE(hi > lo && hi < lf.f.num_glyphs);

  // Shrink num_glyphs so one glyph is in range and the larger ID equals num_glyphs:
  // native_shape::run must fail and roll back any partially pushed glyphs.
  u16 saved = lf.f.num_glyphs;
  text::Glyph sentinel{.id = 7, .advance = 1.0f, .ch = 0};
  out.clear();
  out.push(sentinel);
  lf.f.num_glyphs = hi;
  EXPECT(!text::native_shape::run(h, chars, 2, script, false, p, a, &out));
  EXPECT_EQ(out.len, 1u);
  EXPECT_EQ(out[0].id, sentinel.id);

  // num_glyphs == 0 rejects every glyph ID.
  lf.f.num_glyphs = 0;
  EXPECT(!text::native_shape::run(h, chars, 2, script, false, p, a, &out));
  EXPECT_EQ(out.len, 1u);
  EXPECT_EQ(out[0].id, sentinel.id);
  lf.f.num_glyphs = saved;

  // An empty run fails cleanly with a fresh zero-initialized arena and does not modify out.
  Arena fresh{};
  EXPECT(!text::native_shape::run(h, chars, 0, script, false, p, fresh, &out));
  EXPECT_EQ(out.len, 1u);
  EXPECT_EQ(out[0].id, sentinel.id);
  EXPECT(fresh.base == nullptr);
  arena_destroy(fresh);
}

}  // namespace iw::test_text
