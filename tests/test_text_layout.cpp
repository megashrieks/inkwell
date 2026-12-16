// text layout: system font discovery and fallback, shaping, line breaking and filling, measurement,
// truncation, alignment, hit testing, carets, selections, drawing, browser comparisons (Edge
// measurements committed as data) and benchmarks (their numbers print with -v).
#include "test.h"
#include "test_text_layout_data.h"
#include "text/text_layout.h"
#include "text/boundaries.h"
#include "text/native_shape_internal.h"
#include "text/positioned_glyph_cache.h"

#include <stdio.h>
#include <stdlib.h>
#if IW_OS_MACOS
#include <crt_externs.h>
#endif

#if IW_OS_WINDOWS
extern "C" __declspec(dllimport) char* __stdcall GetCommandLineA();
#endif

namespace iw::test_text_layout {

using namespace text;

// The test runner keeps -v to itself: look at the command line (benchmark numbers print with -v).
bool verbose() {
  static i32 v = -1;
  if (v >= 0) return v;
  v = 0;
#if IW_OS_WINDOWS
  Str cmd = cstr(GetCommandLineA());
  for (isize at = find(cmd, Str(" -v")); at >= 0; at = find(cmd, Str(" -v"), (usize)at + 1))
    if ((usize)at + 3 == cmd.len() || cmd[(usize)at + 3] == ' ') v = 1;
#elif IW_OS_MACOS
  char** argv = *_NSGetArgv();
  for (i32 i = 1; i < *_NSGetArgc(); i++) v |= strcmp(argv[i], "-v") == 0;
#else
  // /proc files have no size: read until the end.
  if (FILE* f = fopen("/proc/self/cmdline", "rb")) {
    char cmd[4096];
    usize n = fread(cmd, 1, sizeof cmd, f);
    fclose(f);
    for (usize i = 0; i + 2 < n; i++)
      v |= cmd[i] == 0 && cmd[i + 1] == '-' && cmd[i + 2] == 'v' && (i + 3 == n || cmd[i + 3] == 0);
  }
#endif
  return v;
}

// A layout over the system fonts.
struct Layout {
  TextLayout* t;
  explicit Layout(Str s, TextParams p = {}) {
    t = text_layout_new();
    text_layout_set(t, s, p);
  }
  ~Layout() { text_layout_free(t); }
  Layout(const Layout&) = delete;
};

TextParams params(f32 size = 16, f32 line_height = 0) {
  TextParams p;
  p.size = size;
  p.line_height = line_height;
  return p;
}

// Advance width of a string as the shaper sees it (one line, no wrapping).
f32 width_of(Str s, TextParams p = {}) {
  Layout l(s, p);
  return text_max_content(l.t);
}

// The content of each line (trailing hanging spaces excluded), joined with '|'.
String line_texts(TextLayout* t) {
  String out;
  auto src_end = [&](u32 g) {  // source offset after the content up to glyph g
    if (g < t->glyphs.len) return t->chars[t->glyphs[g].ch].src;
    if (!t->chars.len) return 0u;
    u32 at = t->chars.last().src, cp;
    return at + utf8_decode(t->text.str().ptr + at, t->text.len() - at, &cp);
  };
  for (u32 i = 0; i < t->lines.len; i++) {
    const TextLine& l = t->lines[i];
    if (i) out.append('|');
    u32 a = l.char_start < t->chars.len ? t->chars[l.char_start].src : (u32)t->text.len();
    u32 b = l.content_end > l.glyph_start ? src_end(min(l.content_end, l.ellipsis_at)) : a;
    out.append(sub(t->text.str(), a, b > a ? b - a : 0));
    if (l.ellipsis_at != 0xFFFFFFFF) out.append("\xE2\x80\xA6");
  }
  return out;
}

TEST(text_native_ltr_clusters) {
  FontCollection* fonts = fonts_create();
#if IW_OS_WINDOWS
  REQUIRE(fonts_add(fonts, Generic::Sans, false, "C:/Windows/Fonts/Nirmala.ttc"));
  REQUIRE(fonts_add(fonts, Generic::Sans, true, "C:/Windows/Fonts/LeelawUI.ttf"));
#else
  const char* deva = getenv("IW_TEST_DEVANAGARI_FONT");
  const char* thai = getenv("IW_TEST_THAI_FONT");
#if IW_OS_MACOS
  if (!deva) deva = "/System/Library/Fonts/Supplemental/Devanagari Sangam MN.ttc";
  if (!thai) thai = "/System/Library/Fonts/Supplemental/Thonburi.ttc";
#else
  if (!deva) deva = "/usr/share/fonts/truetype/noto/NotoSansDevanagari-Regular.ttf";
  if (!thai) thai = "/usr/share/fonts/truetype/noto/NotoSansThai-Regular.ttf";
#endif
  if (!fonts_add(fonts, Generic::Sans, false, cstr(deva)) || !fonts_add(fonts, Generic::Sans, true, cstr(thai))) {
    fonts_destroy(fonts);
    return test::skip("set IW_TEST_DEVANAGARI_FONT and IW_TEST_THAI_FONT to script-capable fonts");
  }
#endif
  TextLayout* t = text_layout_new(fonts);
  const Str samples[] = {"क्षिक्षि", "กิ่กิ่"};
  for (Str s : samples) {
    text_layout_set(t, s, params(32));
    text_layout(t, 200);
    REQUIRE(t->glyphs.len > 0);
    EXPECT_EQ(t->glyphs[0].ch, 0u);
    bool positioned = false, substituted = false;
    if (verbose()) printf("  U+%04X glyphs (id:cluster:advance:dx:dy):", t->chars[0].cp);
    for (u32 j = 0; j < t->glyphs.len; j++) {
      const Glyph& g = t->glyphs[j];
      if (verbose()) printf(" %u:%u:%.2f:%.2f:%.2f", g.id, g.ch, g.advance, g.offset_x(), g.offset_y());
      EXPECT(g.id != 0);
      EXPECT(!j || g.ch >= t->glyphs[j - 1].ch);
      positioned |= g.dx != 0 || g.dy != 0;
      substituted |= g.id != font_glyph(*t->faces[g.face].font, t->chars[min(j, t->chars.len - 1)].cp);
    }
    if (verbose()) printf("\n");
    if (t->chars[0].cp == 0x915) EXPECT(substituted && t->glyphs.len < t->chars.len);
    else EXPECT(positioned || substituted);
    EXPECT_NEAR(text_caret_rect(t, {0}).x0, 0, 0.001);
    u32 syllable = (u32)s.len() / 2;
    for (u32 i = 0; i <= s.len(); i += syllable) {
      EXPECT_EQ(text_next_caret(t, i), min(i + syllable, (u32)s.len()));
      EXPECT_EQ(text_prev_caret(t, i), i ? i - syllable : 0u);
      EXPECT_EQ(cluster_next(s, i), min(i + syllable, (u32)s.len()));
      EXPECT_EQ(cluster_prev(s, i), i ? i - syllable : 0u);
      Rect caret = text_caret_rect(t, {i});
      EXPECT_EQ(text_hit(t, {caret.x0, 8}).index, i);
    }
    for (u32 x = 0; x <= 100; x++) EXPECT_EQ(text_hit(t, {(f32)x, 8}).index % syllable, 0u);
    TextParams narrow = params(32);
    narrow.overflow_wrap = ui::OverflowWrap::Anywhere;
    text_layout_set(t, s, narrow);
    text_layout(t, 1);
    REQUIRE_EQ(t->lines.len, 2u);
    EXPECT_EQ(t->lines[1].char_start, t->chars.len / 2);
  }
  // The old 8192-scalar cut landed immediately after the virama of this conjunct.
  Array<ShapeChar> long_run;
  for (u32 j = 0; j < 8190; j++) long_run.push({0x915, j * 3});
  const ShapeChar conjunct[] = {{0x915,0}, {0x94d,3}, {0x937,6}, {0x93f,9}};
  for (const auto& c : conjunct) long_run.push({c.cp, 8190 * 3 + c.src});
  Array<FaceRef> faces;
  ShapeParams sp{.fonts = fonts, .size = 32};
  Array<Glyph> short_glyphs, long_glyphs;
  shape(sp, {conjunct, IW_COUNT(conjunct)}, 0, &faces, &short_glyphs);
  shape(sp, long_run.slice(), 0, &faces, &long_glyphs);
  u32 tail = 0;
  while (tail < long_glyphs.len && long_glyphs[tail].ch < 8190) tail++;
  REQUIRE_EQ(long_glyphs.len - tail, short_glyphs.len);
  for (u32 j = 0; j < short_glyphs.len; j++) {
    EXPECT_EQ(long_glyphs[tail+j].ch, 8190u);
    EXPECT_EQ(long_glyphs[tail+j].id, short_glyphs[j].id);
    EXPECT_EQ(long_glyphs[tail+j].advance, short_glyphs[j].advance);
  }
  const Str zero_samples[] = {"File", samples[0]};
  for (Str s : zero_samples) {
    text_layout_set(t, s, params(0));
    text_layout(t, 200);
    EXPECT_EQ(text_max_content(t), 0.f);
    EXPECT_EQ(text_caret_rect(t, {(u32)s.len()}).x0, 0.f);
    for (const auto& g : t->glyphs) {
      EXPECT_EQ(g.advance, 0.f);
      EXPECT_EQ(g.dx, 0);
      EXPECT_EQ(g.dy, 0);
    }
    if (s == samples[0]) {
      EXPECT_EQ(text_next_caret(t, 0), 12u);
      EXPECT(t->glyphs.len < t->chars.len);
    }
  }
  text_layout_free(t);
  fonts_destroy(fonts);
}

TEST(text_native_indic_boundaries) {
  // GB9c permits InCB Extend on either side of the linker. ZWNJ, despite being
  // Grapheme_Cluster_Break=Extend, is not InCB Extend and must end the chain.
  const Str one = "क़्‍त";
  EXPECT_EQ(cluster_next(one, 0), (u32)one.len());
  EXPECT_EQ(cluster_prev(one, (u32)one.len()), 0u);
  const Str split = "क्‌त";
  EXPECT_EQ(cluster_next(split, 0), 9u);
  EXPECT_EQ(cluster_prev(split, (u32)split.len()), 9u);
}

const char* multiscript_ttc_path() {
  const char* path = getenv("IW_TEST_MULTISCRIPT_TTC");
#if IW_OS_WINDOWS
  if (!path) path = "C:/Windows/Fonts/Nirmala.ttc";
#endif
  return path;
}

TEST(text_native_multiscript_ttc) {
  const char* path = multiscript_ttc_path();
  if (!path) return test::skip("set IW_TEST_MULTISCRIPT_TTC to the Nirmala TTC fixture");
  const ShapeChar sample[] = {{0x915,0}, {0xa8e0,3}, {0x995,6}, {0x9cd,9}, {0x9b7,12}};
  f32 widths[2]{};
#if IW_OS_WINDOWS
  u32 files = iw_test_native_files_released, refs = iw_test_native_loader_refs;
#endif
  for (u32 cycle = 0; cycle < 4; cycle++) {
    u32 index = cycle % 2;
    Font direct;
    REQUIRE(font_load(&direct, cstr(path), index));
    FontCollection* fonts = fonts_create();
    REQUIRE(fonts_add(fonts, Generic::Sans, false, cstr(path), nullptr, 0, index));
    Array<Glyph> backed, external;
    ShapeParams p{.fonts = fonts, .size = 32};
    Array<FaceRef> faces;
    shape(p, {sample, IW_COUNT(sample)}, 0, &faces, &backed);
    // Independent of the itemizer: tell the OS exactly which two script runs to shape.
    Array<Glyph> reference;
    {
      ArenaScope scope(scratch());
      native_shape::FaceHandle temporary;
      auto* h = native_shape::lookup(fonts, *faces[0].font, &temporary);
      REQUIRE(h && !temporary.font);
      REQUIRE(native_shape::run(*h, sample, 2, ot_tag('d','e','v','a'), false, p, scratch(), &reference));
      REQUIRE(native_shape::run(*h, sample+2, 3, ot_tag('b','e','n','g'), false, p, scratch(), &reference));
      if (cycle == 0) {
        // U+A8F1 has primary script Devanagari, but its Script_Extensions also includes Bengali.
        const ShapeChar marked[] = {{0x995,0}, {0xa8f1,3}};
        Array<Glyph> itemized, bengali;
        REQUIRE(native_shape::run(*h, marked, 2, ot_tag('b','e','n','g'), false, p, scratch(), &bengali));
        shape(p, {marked, 2}, 0, &faces, &itemized);
        REQUIRE_EQ(bengali.len, 2u);
        EXPECT_EQ(itemized.len, bengali.len);
        for (u32 j = 0; j < min(itemized.len, bengali.len); j++) {
          EXPECT_EQ(itemized[j].face, 0u);
          EXPECT_EQ(itemized[j].id, bengali[j].id);
          EXPECT_EQ(itemized[j].offset_x(), bengali[j].offset_x());
          EXPECT_EQ(itemized[j].offset_y(), bengali[j].offset_y());
          EXPECT_EQ(itemized[j].advance, bengali[j].advance);
          // A backend may report the mark's scalar. Compare logical grapheme starts, not
          // raw scalar indices: both input scalars belong to the Bengali base's cluster.
          REQUIRE(bengali[j].ch < IW_COUNT(marked));
          EXPECT_EQ(cluster_snap("ক꣱", marked[bengali[j].ch].src, -1), 0u);
          EXPECT_EQ(itemized[j].ch, 0u);
          if (verbose()) printf("  Bengali KA + A8F1: %u:%u advance %.4f offset %.4f,%.4f (native scalar %u)\n",
                                itemized[j].id, itemized[j].ch, bengali[j].advance, bengali[j].offset_x(),
                                bengali[j].offset_y(), bengali[j].ch);
        }
      }
    }
    faces.clear();
    faces.push({&direct});
    shape(p, {sample, IW_COUNT(sample)}, 0, &faces, &external);
    REQUIRE_EQ(backed.len, 3u);
    REQUIRE_EQ(reference.len, backed.len);
    REQUIRE_EQ(external.len, backed.len);
    EXPECT_EQ(backed[0].ch, 0u);
    EXPECT_EQ(backed[1].ch, 0u);
    EXPECT(backed[1].offset_x() < -1.f);
    EXPECT_EQ(backed[1].advance, 0.f);
    EXPECT_EQ(backed[2].ch, 2u);
    EXPECT(backed[2].id && backed[2].id != font_glyph(direct, 0x995));
    for (u32 j = 0; j < backed.len; j++) {
      EXPECT_EQ(backed[j].id, reference[j].id);
      EXPECT_EQ(backed[j].dx, reference[j].dx);
      EXPECT_EQ(backed[j].dy, reference[j].dy);
      EXPECT_EQ(backed[j].advance, reference[j].advance);
      EXPECT_EQ(external[j].id, backed[j].id);
      EXPECT_EQ(external[j].ch, backed[j].ch);
      EXPECT_EQ(external[j].dx, backed[j].dx);
      EXPECT_EQ(external[j].dy, backed[j].dy);
      EXPECT_EQ(external[j].advance, backed[j].advance);
    }
    widths[index] = backed[2].advance;
    if (verbose() && cycle < 2)
      printf("  TTC face %u: mark dx %.4f, Bengali conjunct %u advance %.4f\n",
             index, backed[1].offset_x(), backed[2].id, backed[2].advance);
    fonts_destroy(fonts);
    font_unload(&direct);
  }
  EXPECT(widths[0] != widths[1]);  // the two comparisons must exercise different native faces
#if IW_OS_WINDOWS
  // Each cycle caches one collection face and uses one temporary face across both script runs.
  EXPECT_EQ(iw_test_native_files_released - files, 8u);
  EXPECT_EQ(iw_test_native_loader_refs - refs, 0u);
  if (verbose()) printf("  4 close cycles: %u file-backed loaders released, %u residual COM refs\n",
                        iw_test_native_files_released - files, iw_test_native_loader_refs - refs);
#endif
}

TEST(text_native_ttc_batch) {
  const char* path = multiscript_ttc_path();
  if (!path) return test::skip("set IW_TEST_MULTISCRIPT_TTC to the Nirmala TTC fixture");
  struct Direct { Font font; ~Direct() { font_unload(&font); } } direct;
  REQUIRE(font_load(&direct.font, cstr(path), 0));
  Array<FaceRef> faces;
  faces.push({&direct.font});
  Array<ShapeChar> chars;
  Array<Glyph> glyphs;
  ShapeParams p{.size = 32};
  for (u32 j = 0; j < 1000; j++) {
    chars.push({0x995, j * 4});
    chars.push({' ', j * 4 + 3});
  }
  u32 lookups = iw_test_native_face_lookups;
#if IW_OS_WINDOWS
  u32 files = iw_test_native_files_released, refs = iw_test_native_loader_refs;
#endif
  shape(p, chars.slice(), 0, &faces, &glyphs);
  EXPECT_EQ(iw_test_native_face_lookups - lookups, 1u);
#if IW_OS_WINDOWS
  EXPECT_EQ(iw_test_native_files_released - files, 1u);
  EXPECT_EQ(iw_test_native_loader_refs - refs, 0u);
#endif
  REQUIRE_EQ(glyphs.len, 2000u);
  EXPECT_EQ(glyphs[1998].id, font_glyph(direct.font, 0x995));
  EXPECT_EQ(glyphs[1998].ch, 1998u);

  chars.clear();
  for (u32 j = 0; j < 8190; j++) chars.push({0xb95, j * 3});
  const ShapeChar tamil[] = {{0xb95,0}, {0xbcd,3}, {0xbb7,6}};
  for (auto c : tamil) chars.push({c.cp, 8190 * 3 + c.src});
  glyphs.clear();
  shape(p, chars.slice(), 0, &faces, &glyphs);
  Array<Glyph> oracle;
  native_shape::FaceHandle h(&direct.font);
  {
    ArenaScope scope(scratch());
    bool ok = native_shape::run(h, tamil, 3, ot_tag('t','a','m','l'), false, p, scratch(), &oracle);
    if (h.release) h.release(h.object);
    REQUIRE(ok);
  }
  REQUIRE_EQ(oracle.len, 1u);
  REQUIRE_EQ(glyphs.len, 8190u + oracle.len);
  EXPECT_EQ(glyphs.last().id, oracle[0].id);
  EXPECT_EQ(glyphs.last().ch, 8190u + oracle[0].ch);
  EXPECT_EQ(glyphs.last().advance, oracle[0].advance);
  EXPECT_EQ(glyphs.last().dx, oracle[0].dx);
  EXPECT_EQ(glyphs.last().dy, oracle[0].dy);
  EXPECT_EQ(cluster_next("க்ஷ", 0), 6u);  // a legal caret, not a shaping-safe cut
  EXPECT_EQ(cluster_prev("க்ஷ", 9), 6u);
  if (verbose()) printf("  1000 external TTC runs: 1 lookup; Tamil tail glyph %u at %u, advance %.4f\n",
                        glyphs.last().id, glyphs.last().ch, glyphs.last().advance);
}

TEST(text_native_tamil_join_controls) {
  const char* path = multiscript_ttc_path();
  if (!path) return test::skip("set IW_TEST_MULTISCRIPT_TTC to the Nirmala TTC fixture");
  struct Direct { Font font; ~Direct() { font_unload(&font); } } direct;
  REQUIRE(font_load(&direct.font, cstr(path), 0));
  Array<FaceRef> faces;
  faces.push({&direct.font});
  ShapeParams p{.size = 32};
  const u32 controls[] = {0x200c, 0x200d};
  for (u32 control : controls) {
    Array<ShapeChar> chars;
    auto add = [&](u32 cp) { chars.push({cp, chars.len * 3}); };
    if (control == 0x200c) {
      for (u32 j = 0; j < 2730; j++) { add(0xb95); add(0xbcd); add(control); }
      add(0xb95); add(0xbcd); add(0xbb7);
    } else {
      for (u32 j = 0; j < 8189; j++) add(0xb95);
      add(0xb95); add(0xbcd); add(control); add(0xbb7);
    }
    Array<Glyph> chunked, whole;
    shape(p, chars.slice(), 0, &faces, &chunked);
    {
      ArenaScope scope(scratch());
      native_shape::FaceHandle h(&direct.font);
      bool ok = native_shape::run(h, chars.data, chars.len, ot_tag('t','a','m','l'), false, p, scratch(), &whole);
      if (h.release) h.release(h.object);
      REQUIRE(ok);
    }
    REQUIRE_EQ(chunked.len, whole.len);
    for (u32 i = 0; i < whole.len; i++) {
      REQUIRE_EQ(chunked[i].id, whole[i].id);
      REQUIRE_EQ(chunked[i].advance, whole[i].advance);
      REQUIRE_EQ(chunked[i].dx, whole[i].dx);
      REQUIRE_EQ(chunked[i].dy, whole[i].dy);
    }
    if (control == 0x200c) {
      EXPECT_EQ(chunked.last().ch, 8190u);
      EXPECT_EQ(chunked.last().ch, whole.last().ch);
    }
    if (verbose()) printf("  Tamil U+%04X: %u glyphs match unchunked run; tail %u at %u\n",
                          control, whole.len, chunked.last().id, chunked.last().ch);
  }
  const Str samples[] = {"க்\u200cஷ", "க்\u200dஷ"};
  for (Str text : samples) {
    EXPECT_EQ(cluster_next(text, 0), 9u);
    EXPECT_EQ(cluster_prev(text, (u32)text.len()), 9u);
  }
}

TEST(text_native_utf16_scratch) {
  Array<ShapeChar> chars;
  for (u32 j = 0; j < 8192; j++) chars.push({0x995, j*3});
  Arena a{};
  native_shape::Utf16Run<u16> bmp(a, chars.data, chars.len);
  EXPECT_EQ(a.pos, 16384u);
  EXPECT_EQ(bmp.len, 8192u);
  EXPECT_EQ(bmp.scalar_index(8191), 8191u);
  arena_reset(a);
  const ShapeChar mixed[] = {{0x995,0}, {0x11b00,3}, {0x9be,7}};
  native_shape::Utf16Run<u16> pair(a, mixed, 3);
  EXPECT_EQ(pair.len, 4u);
  const u16 encoded[] = {0x995, 0xd806, 0xdf00, 0x9be};
  const u32 indices[] = {0, 1, 1, 2};
  for (u32 j = 0; j < 4; j++) {
    EXPECT_EQ(pair.units[j], encoded[j]);
    EXPECT_EQ(pair.scalar_index(j), indices[j]);
  }
  arena_destroy(a);
}

TEST(text_native_ascii_bypass) {
  const ShapeChar label[] = {{'F', 0}, {'i', 1}, {'l', 2}, {'e', 3}};
  Array<FaceRef> faces;
  Array<Glyph> glyphs;
  ShapeParams p{.fonts = fonts_system()};
  u32 lookups = iw_test_native_face_lookups;
  shape(p, {label, 4}, 0, &faces, &glyphs);
  glyphs.clear();
  u64 allocs = heap_alloc_count();
  shape(p, {label, 4}, 0, &faces, &glyphs);
  EXPECT_EQ(iw_test_native_face_lookups - lookups, 0u);
  u64 added = heap_alloc_count() - allocs;
  EXPECT_EQ(added, 0u);
  if (verbose()) printf("  ASCII: %u native lookups (cold + warm), %llu warm heap calls\n",
                        iw_test_native_face_lookups - lookups, (unsigned long long)added);
  EXPECT_EQ(glyphs.len, 4u);
}

TEST(fonts_system_discovery) {
  FontCollection* c = fonts_system();
  u64 t0 = time_ns();
  FaceRef sans = fonts_match(c, {Generic::Sans, 400, false});
  f64 first_ms = ms_since(t0);
  REQUIRE(sans.font != nullptr);
  EXPECT_EQ(sans.synth, SynthNone);
  FaceRef serif = fonts_match(c, {Generic::Serif, 400, false});
  FaceRef mono = fonts_match(c, {Generic::Mono, 400, false});
  REQUIRE(serif.font && mono.font);
  const Font& m = *mono.font;
  EXPECT_EQ(font_advance(m, font_glyph(m, 'i')), font_advance(m, font_glyph(m, 'W')));
  Str names[3] = {fonts_family_name(c, Generic::Sans), fonts_family_name(c, Generic::Serif),
                  fonts_family_name(c, Generic::Mono)};
#if IW_OS_WINDOWS
  EXPECT_EQ(names[0], "Segoe UI");
  EXPECT_EQ(names[1], "Georgia");
  EXPECT_EQ(names[2], "Consolas");
  // Every Segoe UI weight resolves to its own file; 500 falls back to 400 (CSS matching).
  struct Row {
    u16 weight;
    bool italic;
    u16 face_weight;
    bool face_italic;
  };
  const Row rows[] = {{300, false, 300, false}, {400, false, 400, false}, {500, false, 400, false},
                      {600, false, 600, false}, {700, false, 700, false}, {800, false, 900, false},
                      {900, true, 900, true},   {400, true, 400, true},   {100, false, 300, false}};
  for (const Row& r : rows) {
    FaceRef f = fonts_match(c, {Generic::Sans, r.weight, r.italic});
    EXPECTF(f.font && f.font->weight == r.face_weight && f.font->italic == r.face_italic && f.synth == SynthNone,
            "Segoe UI %u%s: face %u%s synth %u", r.weight, r.italic ? " italic" : "", f.font ? f.font->weight : 0,
            f.font && f.font->italic ? " italic" : "", f.font ? f.synth : 0);
  }
  // Georgia has no 600: 700. Consolas has no 900: 700 without synthesis (900 is not above 700 + 200).
  EXPECT_EQ(fonts_match(c, {Generic::Serif, 600, false}).font->weight, 700);
  FaceRef heavy = fonts_match(c, {Generic::Mono, 900, false});
  EXPECT(heavy.font->weight == 700 && heavy.synth == SynthNone);
#elif IW_OS_MACOS
  EXPECT(names[0].len() > 0);
  EXPECT(names[2].len() > 0);
  // CI shows what the macOS runner resolved (no local macOS to check against).
  log_info("  macOS fonts: sans '%.*s' (weight %u, %s), serif '%.*s', mono '%.*s'", (int)names[0].len(), names[0].ptr,
           sans.font->weight, sans.font->cff ? "CFF" : "TrueType", (int)names[1].len(), names[1].ptr, (int)names[2].len(),
           names[2].ptr);
#else
  EXPECT_EQ(names[0], "DejaVu Sans");
  EXPECT_EQ(names[1], "DejaVu Serif");
  EXPECT_EQ(names[2], "DejaVu Sans Mono");
  FaceRef bold = fonts_match(c, {Generic::Sans, 700, false});
  EXPECT(bold.font->weight == 700 && bold.synth == SynthNone);
#endif
  FontStats st = fonts_stats(c);
  if (verbose())
    printf("  fonts: sans '%.*s', serif '%.*s', mono '%.*s'; first match %.3f ms; %u faces known, %u loaded in "
           "%.3f ms, discovery %.3f ms\n",
           (int)names[0].len(), names[0].ptr, (int)names[1].len(), names[1].ptr, (int)names[2].len(), names[2].ptr, first_ms,
           st.faces_known, st.faces_loaded, st.load_ms, st.discover_ms);
}

TEST(fonts_synthesis_rules) {
  // A collection with only a regular face: bold is synthesized above 600, italic as oblique.
  FontCollection* c = fonts_create();
  FaceRef sys = fonts_match(fonts_system(), {Generic::Sans, 400, false});
  REQUIRE(sys.font);
  REQUIRE(fonts_add(c, Generic::Sans, false, {}, sys.font->data, sys.font->size));
  EXPECT_EQ(fonts_match(c, {Generic::Sans, 600, false}).synth, SynthNone);  // 600 is not above 400 + 200
  EXPECT_EQ(fonts_match(c, {Generic::Sans, 700, false}).synth, SynthBold);
  EXPECT_EQ(fonts_match(c, {Generic::Sans, 400, true}).synth, SynthOblique);
  EXPECT_EQ(fonts_match(c, {Generic::Sans, 900, true}).synth, SynthBold | SynthOblique);
  // A face added later takes part in matching (earlier matches are not kept).
  FaceRef sys_bold = fonts_match(fonts_system(), {Generic::Sans, 700, false});
  if (sys_bold.font && sys_bold.font->weight >= 700) {
    REQUIRE(fonts_add(c, Generic::Sans, false, {}, sys_bold.font->data, sys_bold.font->size));
    FaceRef bold = fonts_match(c, {Generic::Sans, 700, false});
    EXPECT(bold.synth == SynthNone && bold.font->weight == sys_bold.font->weight);
  }
  EXPECT(fonts_match(c, {Generic::Mono, 400, false}).font != nullptr);  // no mono family: any font
  fonts_destroy(c);
}

TEST(shape_missing_face_appends_invisible_glyphs) {
  Array<FaceRef> faces;
  faces.push({});  // The collection has no usable face.
  Array<Glyph> glyphs;
  glyphs.reserve(1);
  glyphs.push({.id = 42});
  ShapeChar chars[] = {{'a', 0}, {'b', 1}};
  shape({}, {}, 17, &faces, &glyphs);
  REQUIRE_EQ(glyphs.len, 1u);
  shape({}, {chars, 2}, 17, &faces, &glyphs);
  REQUIRE_EQ(glyphs.len, 3u);
  EXPECT_EQ(glyphs[0].id, 42);
  for (u32 i = 1; i <= 2; i++) {
    EXPECT_EQ(glyphs[i].ch, 16u + i);
    EXPECT_EQ(glyphs[i].flags, GlyphInvisible);
    EXPECT_EQ(glyphs[i].advance, 0);
  }
}

TEST(shape_repeated_batches_grow_geometrically) {
  ShapeChar chars[8];
  for (u32 i = 0; i < 8; i++) chars[i] = {'x', i};
  FaceRef primary = fonts_match(fonts_system(), {});
  REQUIRE(primary.font);
  for (u32 face = 0; face < 2; face++) {
    Array<FaceRef> faces;
    faces.push(face ? primary : FaceRef{});
    Array<Glyph> glyphs;
    shape({.features = 0}, {chars, 8}, 0, &faces, &glyphs);
    glyphs.release();  // warm the shaper, but start the output at zero capacity
    u64 before = heap_alloc_count();
    u32 count = 0;
    for (u32 batch = 0; batch < 1024; batch++) {
      u32 n = 7 + (batch & 1);
      shape({.features = 0}, {chars, n}, count, &faces, &glyphs);
      count += n;
    }
    u64 allocs = heap_alloc_count() - before;  // only the glyph buffer calls heap_realloc in these warmed runs
    REQUIRE_EQ(glyphs.len, count);
    EXPECT_EQ(glyphs.last().ch, count - 1);
    EXPECT(allocs < 32);  // not one reallocation per batch
    if (verbose()) printf("  shape (%s face): %llu heap calls for 1024 batches\n", face ? "present" : "missing",
                          (unsigned long long)allocs);
  }
}

TEST(fonts_fallback_chain) {
  FontCollection* c = fonts_system();
  FontStyle style = {Generic::Sans, 400, false};
  FaceRef primary = fonts_match(c, style);
  REQUIRE(primary.font);
  // Code points the UI font lacks come from the fallback chain (families are platform specific).
  const u32 probe[] = {0x2603 /* snowman */, 0x4E2D /* CJK */, 0x1F600 /* emoji */};
  u32 found = 0;
  for (u32 cp : probe) {
    if (font_glyph(*primary.font, cp)) continue;
    FaceRef f = fonts_fallback(c, style, primary, cp);
    if (f.font != primary.font && font_glyph(*f.font, cp)) found++;
  }
#if IW_OS_WINDOWS
  EXPECT_EQ(found, 3);  // Segoe UI Symbol, Microsoft YaHei, Segoe UI Emoji
#else
  (void)found;
#endif
  // Shaping picks the faces per character.
  Layout l("a\xE4\xB8\xAD" "b");  // a, U+4E2D, b
  text_layout(l.t, -1);
  REQUIRE(l.t->glyphs.len == 3);
  EXPECT(l.t->glyphs[0].face == 0 && l.t->glyphs[2].face == 0);
#if IW_OS_WINDOWS
  EXPECT(l.t->glyphs[1].face != 0 && l.t->glyphs[1].id != 0);
#endif
}

// ---------------------------------------------------------------------------------------------
// Shaping

// Glyph offsets keep 1/64 px up to +-512 px; a larger GPOS placement (750 units at 800 px with
// 1000 units per em) switches the glyph to 1/4 px instead of saturating.
TEST(shape_glyph_offsets_beyond_512_px) {
  Glyph g;
  glyph_offset_add(g, 3.5f, -2.25f);
  EXPECT(!(g.flags & GlyphWideOffset) && g.offset_x() == 3.5f && g.offset_y() == -2.25f);
  glyph_offset_add(g, 596.5f, -697.75f);
  EXPECT(g.flags & GlyphWideOffset);
  EXPECTF(fabsf(g.offset_x() - 600) <= 0.25f && fabsf(g.offset_y() + 700) <= 0.25f, "%g, %g", (f64)g.offset_x(),
          (f64)g.offset_y());
  glyph_offset_add(g, -600, 700);
  EXPECTF(fabsf(g.offset_x()) <= 0.25f && fabsf(g.offset_y()) <= 0.25f, "%g, %g", (f64)g.offset_x(), (f64)g.offset_y());
}

TEST(shape_kerning_letter_spacing_transform) {
  f32 a = width_of("A"), v = width_of("V"), av = width_of("AV");
  EXPECT(av < a + v - 0.5f);  // kerned
#if IW_OS_WINDOWS
  EXPECT_NEAR(av, (1321 + 1272 - 140) / 2048.0 * 16, 1e-3);  // Segoe UI advances and GPOS kern
#endif
  TextParams spaced = params();
  spaced.letter_spacing = 2;
  EXPECT_NEAR(width_of("abc", spaced), width_of("abc") + 6, 1e-3);  // after every cluster, the last too
  EXPECT_NEAR(width_of("e\xCC\x81", spaced), width_of("e\xCC\x81") + 2, 1e-3);  // one cluster

  TextParams upper = params();
  upper.transform = ui::TextTransform::Uppercase;
  EXPECT_NEAR(width_of("stra\xC3\x9F" "e", upper), width_of("STRASSE"), 1e-3);  // sharp s: two letters
  TextParams cap = params();
  cap.transform = ui::TextTransform::Capitalize;
  EXPECT_NEAR(width_of("don't stop-me now", cap), width_of("Don't Stop-Me Now"), 1e-3);
  TextParams lower = params();
  lower.transform = ui::TextTransform::Lowercase;
  EXPECT_NEAR(width_of("ABC", lower), width_of("abc"), 1e-3);

  // Carets stay in source offsets: "ß" is one caret stop although it shapes as "SS".
  Layout l("a\xC3\x9F" "b", upper);
  text_layout(l.t, -1);
  EXPECT_EQ(text_next_caret(l.t, 0), 1);
  EXPECT_EQ(text_next_caret(l.t, 1), 3);
  EXPECT_EQ(text_next_caret(l.t, 3), 4);
  EXPECT_EQ(text_prev_caret(l.t, 3), 1);
}

TEST(shape_ligatures_and_tabular_digits) {
  FaceRef f = fonts_match(fonts_system(), {Generic::Sans, 400, false});
  REQUIRE(f.font);
  u16 lookups[8];
  u32 liga = font_feature_lookups(*f.font, false, ot_tag('l', 'a', 't', 'n'), ot_tag('l', 'i', 'g', 'a'), lookups, 8);
  Layout l("office");
  text_layout(l.t, -1);
  TextParams spaced = params();
  spaced.letter_spacing = 0.001f;
  Layout s("office", spaced);  // letter spacing turns ligatures off
  text_layout(s.t, -1);
  EXPECT_EQ(s.t->glyphs.len, 6);
  EXPECT(l.t->glyphs.len <= 6);
  if (!liga) EXPECT_EQ(l.t->glyphs.len, 6);
#if IW_OS_LINUX
  EXPECT_EQ(l.t->glyphs.len, 4);  // DejaVu Sans: "ffi" is one glyph covering three characters
#endif
  // Every character is a caret stop, inside ligatures too.
  for (u32 i = 0; i < 6; i++) EXPECT(text_caret_rect(l.t, {i + 1}).x0 > text_caret_rect(l.t, {i}).x0);
  TextParams tnum = params();
  tnum.tabular_nums = true;
  EXPECT_NEAR(width_of("1111", tnum), width_of("0000", tnum), 1e-3);
}

// ---------------------------------------------------------------------------------------------
// Lines

TEST(layout_alternating_segment_counts_reuse_scratch) {
  constexpr u32 n = 3001;
  char input[4097];
  FontCollection* fonts = fonts_create();  // keep platform font work out of the allocation count
  TextLayout* t = text_layout_new(fonts);
  TextParams p;
  p.white_space = ui::WhiteSpace::Pre;
  auto shape_input = [&](u32 len) {
    text_layout_set(t, {input, len}, p);
    text_max_content(t);
  };
  memset(input, '\n', sizeof input);
  shape_input(sizeof input);  // warm the packed block and flush any retained segment scratch
  memset(input, 'x', n);
  shape_input(n);  // same glyph and character counts as below, but only one segment
  memset(input, '\n', n);
  u64 before = heap_alloc_count(), warm = before;
  for (u32 i = 0; i < 8; i++) {
    input[n - 2] = (i & 1) ? '\n' : 'x';
    shape_input(n);
    EXPECT_EQ(t->segments.len, n - 1 + (i & 1));
    if (i == 1) warm = heap_alloc_count();
  }
  u64 steady = heap_alloc_count() - warm;
  EXPECT_EQ(warm - before, 2u);
  EXPECT_EQ(steady, 0u);
  if (verbose()) printf("  segment reallocations: %llu in first two layouts, %llu in next six\n",
                        (unsigned long long)(warm - before), (unsigned long long)steady);
  text_layout_free(t);
  fonts_destroy(fonts);
}

TEST(layout_wrapping_and_measurement) {
  // Compile-fail check: give TextSegment a user-defined copy assignment. build_segments must
  // diagnose "nontrivial TextSegment: construct each push_uninit slot with IW_NEW".
  Str s = "alpha beta gamma delta";
  Layout l(s, params(16, 24));
  EXPECT_NEAR(text_height(l.t, -1), 24, 1e-3);  // unwrapped, before any count is cached
  f32 ab = width_of("alpha beta"), gd = width_of("gamma delta"), all = width_of(s);
  EXPECT_NEAR(text_max_content(l.t), all, 1e-3);
  f32 widest = max(max(width_of("alpha"), width_of("beta")), max(width_of("gamma"), width_of("delta")));
  EXPECT_NEAR(text_min_content(l.t), widest, 1e-3);
  f32 w = max(ab, gd) + 1;
  EXPECT_NEAR(text_height(l.t, w), 48, 1e-3);
  EXPECT_NEAR(text_height(l.t, all), 24, 1e-3);  // max-content fits on one line
  EXPECT_NEAR(text_height(l.t, text_min_content(l.t)), 96, 1e-3);
  text_layout(l.t, w);
  EXPECT_EQ(line_texts(l.t).str(), "alpha beta|gamma delta");
  EXPECT_NEAR(l.t->lines[0].width, ab, 1e-3);  // the space at the wrap hangs
  V2 size = text_size(l.t);
  EXPECT_NEAR(size.y, 48, 1e-3);
  EXPECT_NEAR(size.x, max(ab, gd), 1e-3);
  EXPECT_NEAR(text_last_baseline(l.t) - text_first_baseline(l.t), 24, 1e-3);
  // Line box: the half-leading floored above the content area (Chromium).
  EXPECT_NEAR(text_first_baseline(l.t), floorf((24 - (l.t->ascent + l.t->descent)) / 2) + l.t->ascent, 1e-3);
  EXPECT_EQ(l.t->ascent, roundf(l.t->ascent));
  // A width of 0 puts every word on its own line; a negative width does not wrap.
  text_layout(l.t, 0);
  EXPECT_EQ(line_texts(l.t).str(), "alpha|beta|gamma|delta");
  text_layout(l.t, -1);
  EXPECT_EQ(l.t->lines.len, 1);
}

TEST(layout_white_space_modes) {
  using ui::WhiteSpace;
  auto lines = [](Str s, WhiteSpace ws, f32 width) {
    TextParams p = params();
    p.white_space = ws;
    Layout l(s, p);
    text_layout(l.t, width);
    return line_texts(l.t);
  };
  EXPECT_EQ(lines("  a   b  ", WhiteSpace::Normal, -1).str(), "a   b");  // one space shaped, source kept
  EXPECT_NEAR(width_of("  a \t\n b  "), width_of("a b"), 1e-3);
  EXPECT_EQ(lines("a\nb", WhiteSpace::Normal, -1).str(), "a\nb");  // newline is a space
  EXPECT_EQ(lines("a b c", WhiteSpace::NoWrap, 0).str(), "a b c");
  EXPECT_EQ(lines("a  b\nc", WhiteSpace::Pre, 0).str(), "a  b|c");
  EXPECT_EQ(lines("a   b\n  c d", WhiteSpace::PreLine, -1).str(), "a   b|c d");
  EXPECT_EQ(lines("a b", WhiteSpace::PreLine, 0).str(), "a|b");
  EXPECT_EQ(lines("ab\n", WhiteSpace::Pre, -1).str(), "ab|");  // the empty last line (text areas)
  EXPECT_EQ(lines("a\r\nb", WhiteSpace::PreWrap, -1).str(), "a|b");

  // pre-wrap: preserved spaces hang at the wrap (not counted, not wrapped themselves).
  TextParams p = params();
  p.white_space = WhiteSpace::PreWrap;
  f32 a = width_of("aaa");
  Layout pw("aaa     bbb", p);
  text_layout(pw.t, a + 1);
  EXPECT_EQ(line_texts(pw.t).str(), "aaa|bbb");
  EXPECT_NEAR(pw.t->lines[0].width, a, 1e-3);
  EXPECT_NEAR(text_min_content(pw.t), max(a, width_of("bbb")), 1e-3);  // the spaces hang
  // break-spaces: spaces take room and can wrap between themselves.
  p.white_space = WhiteSpace::BreakSpaces;
  Layout bs("aaa     bbb", p);
  text_layout(bs.t, a + 1);
  EXPECT(bs.t->lines.len >= 3);
  // Tabs advance to the next multiple of 8 spaces.
  p.white_space = WhiteSpace::Pre;
  Layout tab("a\tb", p);
  text_layout(tab.t, -1);
  EXPECT_NEAR(text_caret_rect(tab.t, {2}).x0, 8 * tab.t->space_advance, 1e-3);
}

TEST(layout_overflow_wrap_and_word_break) {
  TextParams p = params();
  Str word = "abcdefghijklmnop";
  f32 four = width_of("abcd");
  Layout normal(word, p);
  text_layout(normal.t, four);
  EXPECT_EQ(normal.t->lines.len, 1);  // an unbreakable word overflows
  p.overflow_wrap = ui::OverflowWrap::BreakWord;
  Layout bw(word, p);
  text_layout(bw.t, four);
  EXPECT(bw.t->lines.len >= 4);
  for (const TextLine& l : bw.t->lines) EXPECT(l.width <= four + 0.01f);
  EXPECT_NEAR(text_min_content(bw.t), width_of(word), 1e-3);  // break-word does not change min-content
  p.overflow_wrap = ui::OverflowWrap::Anywhere;
  Layout any(word, p);
  EXPECT(text_min_content(any.t) <= width_of("m") + 1e-3);  // the widest cluster
  text_layout(any.t, four);
  EXPECT_EQ(line_texts(any.t).str(), line_texts(bw.t).str());
  // A word that fits on its own line moves there before breaking.
  Layout two("ab abcdefghijklmnop", p);
  text_layout(two.t, width_of("abcdefg"));
  EXPECT(starts_with(line_texts(two.t).str(), "ab|abcdefg"));

  TextParams ba = params();
  ba.word_break = ui::WordBreak::BreakAll;
  Layout all("abcdef", ba);
  text_layout(all.t, width_of("abc") + 0.1f);
  EXPECT_EQ(line_texts(all.t).str(), "abc|def");
  EXPECT(text_min_content(all.t) <= width_of("m") + 1e-3);
  // CJK breaks between ideographs; keep-all keeps them together.
  Str cjk = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE6\x97\xA5\xE6\x9C\xAC";
  Layout jp(cjk);
  text_layout(jp.t, width_of("\xE6\x97\xA5\xE6\x9C\xAC") + 0.1f);
  EXPECT_EQ(jp.t->lines.len, 3);
  TextParams ka = params();
  ka.word_break = ui::WordBreak::KeepAll;
  Layout keep(cjk, ka);
  text_layout(keep.t, width_of("\xE6\x97\xA5\xE6\x9C\xAC") + 0.1f);
  EXPECT_EQ(keep.t->lines.len, 1);
}

TEST(layout_ellipsis_and_line_clamp) {
  TextParams p = params(16, 20);
  p.white_space = ui::WhiteSpace::NoWrap;
  p.overflow = ui::TextOverflow::Ellipsis;
  Str s = "The quick brown fox jumps";
  f32 w = width_of("The quick bro");
  Layout one(s, p);
  text_layout(one.t, w);
  REQUIRE(one.t->lines.len == 1);
  const TextLine& l = one.t->lines[0];
  EXPECT(l.ellipsis_at != 0xFFFFFFFF && l.width <= w + 0.01f);
  EXPECT(starts_with(line_texts(one.t).str(), "The quick b"));
  EXPECT(ends_with(line_texts(one.t).str(), "\xE2\x80\xA6"));
  text_layout(one.t, width_of(s) + 1);  // fits: no ellipsis
  EXPECT(one.t->lines[0].ellipsis_at == 0xFFFFFFFF);
  // Hit testing on the ellipsis lands at the cut.
  text_layout(one.t, w);
  Caret c = text_hit(one.t, {w - 1, 10});
  EXPECT(c.index > 0 && c.index < 15);

  TextParams q = params(16, 20);
  q.line_clamp = 2;
  Layout clamp("one two three four five six seven eight nine ten", q);
  f32 cw = width_of("one two three") + 1;
  EXPECT_NEAR(text_height(clamp.t, cw), 40, 1e-3);
  text_layout(clamp.t, cw);
  EXPECT_EQ(clamp.t->lines.len, 2);
  EXPECT(clamp.t->total_lines > 2);
  EXPECT(clamp.t->lines[1].ellipsis_at != 0xFFFFFFFF && clamp.t->lines[1].width <= cw + 0.01f);
  EXPECT(clamp.t->lines[0].ellipsis_at == 0xFFFFFFFF);
  Layout short_text("one two", q);  // fewer lines than the clamp: untouched
  text_layout(short_text.t, cw);
  EXPECT(short_text.t->lines.len == 1 && short_text.t->lines[0].ellipsis_at == 0xFFFFFFFF);
}

TEST(layout_alignment_and_justify) {
  Str s = "aa bb cc dd ee ff gg";
  f32 w = width_of("aa bb cc dd") + 2;
  TextParams p = params();
  struct Row {
    ui::TextAlign align;
    f32 factor;  // of the free space before each line
  };
  const Row rows[] = {{ui::TextAlign::Start, 0}, {ui::TextAlign::Left, 0}, {ui::TextAlign::Center, 0.5f},
                      {ui::TextAlign::Right, 1}, {ui::TextAlign::End, 1}};
  for (const Row& r : rows) {
    p.align = r.align;
    Layout l(s, p);
    text_layout(l.t, w);
    for (const TextLine& line : l.t->lines) EXPECT_NEAR(line.x, (w - line.width) * r.factor, 1e-3);
  }
  p.align = ui::TextAlign::Justify;
  Layout j(s, p);
  text_layout(j.t, w);
  REQUIRE(j.t->lines.len == 2);
  EXPECT(j.t->lines[0].justify > 0 && j.t->lines[1].justify == 0);  // not the last line
  // The justified line reaches the right edge: its end caret is at the box width.
  const TextLine& first = j.t->lines[0];
  EXPECT_NEAR(text_caret_rect(j.t, {first.char_end > 0 ? j.t->chars[first.content_end].src : 0, true}).x0, w, 0.01);
  // Overflowing lines start at the left whatever the alignment.
  p.align = ui::TextAlign::Center;
  Layout wide("unbreakable", p);
  text_layout(wide.t, 10);
  EXPECT_EQ(wide.t->lines[0].x, 0);
}

TEST(layout_hit_testing_round_trips) {
  Str s = "Hello wide world, e\xCC\x81 \xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD caf\xC3\xA9 and more text to wrap";
  Layout l(s, params(16, 22));
  f32 w = width_of("Hello wide world,") + 4;
  text_layout(l.t, w);
  REQUIRE(l.t->lines.len >= 3);
  u32 checked = 0, bad = 0;
  for (u32 i = 0; i <= s.len(); i = text_next_caret(l.t, i)) {
    for (u32 k = 0; k < 2; k++) {
      bool up = k == 1;
      Rect r = text_caret_rect(l.t, {i, up});
      Caret c = text_hit(l.t, {r.x0, (r.y0 + r.y1) * 0.5f});
      // The point maps back to the same offset (and line) unless two stops share the x.
      Rect back = text_caret_rect(l.t, c);
      bool ok = back.x0 == r.x0 && back.y0 == r.y0;
      bad += !ok;
      checked++;
    }
    if (i == s.len()) break;
  }
  EXPECT(checked > 40);
  EXPECT_EQ(bad, 0);
  // Inside a grapheme cluster (combining mark, skin tone modifier) carets snap to its start.
  isize e = find(s, Str("e\xCC\x81"));
  REQUIRE(e > 0);
  EXPECT_EQ(text_next_caret(l.t, (u32)e), (u32)e + 3);
  EXPECT_EQ(text_caret_rect(l.t, {(u32)e + 1}).x0, text_caret_rect(l.t, {(u32)e}).x0);
  isize thumb = find(s, Str("\xF0\x9F\x91\x8D"));
  EXPECT_EQ(text_next_caret(l.t, (u32)thumb), (u32)thumb + 8);
  // Points left of, above, right of and below the text clamp to the nearest caret.
  EXPECT_EQ(text_hit(l.t, {-50, -50}).index, 0);
  Caret end = text_hit(l.t, {1e4f, 1e4f});
  EXPECT_EQ(end.index, (u32)s.len());
  // At a soft wrap the same offset is the end of one line (upstream) and the start of the next.
  const TextLine& l0 = l.t->lines[0];
  u32 wrap = l.t->chars[l0.char_end].src;
  Rect up = text_caret_rect(l.t, {wrap, true}), down = text_caret_rect(l.t, {wrap, false});
  EXPECT(up.y0 < down.y0 && up.x0 > down.x0);
  Caret past = text_hit(l.t, {w + 50, 5});
  EXPECT(past.index == wrap && past.upstream);
}

TEST(layout_selection_rects) {
  Str s = "first line\nsecond line";
  TextParams p = params(16, 20);
  p.white_space = ui::WhiteSpace::PreWrap;
  Layout l(s, p);
  text_layout(l.t, -1);
  Array<Rect> rects;
  text_selection_rects(l.t, 6, 17, &rects);  // "line\nsecond"
  REQUIRE_EQ(rects.len, 2);
  EXPECT_NEAR(rects[0].x0, width_of("first") + l.t->space_advance, 1e-3);  // preserved space
  EXPECT_NEAR(rects[0].x1, width_of("first line") + l.t->space_advance, 1e-3);  // the selected break shows
  EXPECT(rects[0].y0 == 0 && rects[0].y1 == 20 && rects[1].y0 == 20);
  EXPECT_NEAR(rects[1].x0, 0, 1e-3);
  EXPECT_NEAR(rects[1].x1, width_of("second"), 1e-3);
  rects.clear();
  text_selection_rects(l.t, 3, 3, &rects);
  EXPECT_EQ(rects.len, 0);
  // Empty text still has a caret: an empty line at the alignment position.
  Layout empty("", p);
  text_layout(empty.t, 100);
  Rect c = text_caret_rect(empty.t, {});
  EXPECT(c.x0 == 0 && c.y1 > c.y0);
  EXPECT_EQ(text_size(empty.t).y, 0);
}

// The last full line of a text that ends with a newline ends with a forced break, as a middle line
// does: line 0 of "a\n" ends before the newline (text_line_end 1, not 2 upstream), the selected
// newline shows a space wide, and the caret after it is on the empty last line whatever its
// affinity. A justified "a b\n" stops stretching its first line, like "a b\nc".
TEST(layout_trailing_newline_ends_a_line_with_a_hard_break) {
  TextParams p = params(16, 20);
  p.white_space = ui::WhiteSpace::PreWrap;
  Layout a("a\n", p);
  text_layout(a.t, -1);
  REQUIRE_EQ(a.t->lines.len, 2);
  EXPECT(a.t->lines[0].hard_break);
  EXPECT(!a.t->lines[1].hard_break);
  Caret end = text_line_end(a.t, 0);
  EXPECTF(end.index == 1 && !end.upstream, "end of line 0: %u%s", end.index, end.upstream ? " upstream" : "");
  end = text_line_end(a.t, 1);
  EXPECT(end.index == 2 && !end.upstream);
  Array<Rect> rects;
  text_selection_rects(a.t, 1, 2, &rects);  // the newline alone
  REQUIRE_EQ(rects.len, 1);
  EXPECT_NEAR(rects[0].x1 - rects[0].x0, a.t->space_advance, 1e-3);
  EXPECT_EQ(text_caret_rect(a.t, {2, true}).y0, text_caret_rect(a.t, {2, false}).y0);
  EXPECT(text_caret_rect(a.t, {2, true}).y0 > text_caret_rect(a.t, {1, false}).y0);

  Layout nl("\n", p);
  text_layout(nl.t, -1);
  REQUIRE_EQ(nl.t->lines.len, 2);
  EXPECT(nl.t->lines[0].hard_break);
  end = text_line_end(nl.t, 0);
  EXPECTF(end.index == 0 && !end.upstream, "end of line 0: %u%s", end.index, end.upstream ? " upstream" : "");

  Layout two("a\n\n", p);
  text_layout(two.t, -1);
  REQUIRE_EQ(two.t->lines.len, 3);
  EXPECT(two.t->lines[0].hard_break && two.t->lines[1].hard_break && !two.t->lines[2].hard_break);
  end = text_line_end(two.t, 0);
  EXPECT(end.index == 1 && !end.upstream);
  end = text_line_end(two.t, 1);
  EXPECTF(end.index == 2 && !end.upstream, "end of line 1: %u%s", end.index, end.upstream ? " upstream" : "");
  end = text_line_end(two.t, 2);
  EXPECT(end.index == 3 && !end.upstream);

  p.align = ui::TextAlign::Justify;
  Layout trailing("a b\n", p), middle("a b\nc", p);
  text_layout(trailing.t, 200);
  text_layout(middle.t, 200);
  EXPECT_EQ(middle.t->lines[0].justify, 0);
  EXPECT_EQ(trailing.t->lines[0].justify, 0);
}

TEST(layout_cache_invalidation) {
  TextParams p = params(14, 20);
  Layout l("Cache me if you can, cache me twice", p);
  f32 w = text_max_content(l.t) / 2;
  EXPECT_EQ(l.t->shapes, 1);
  text_layout(l.t, w);
  text_layout(l.t, w);
  EXPECT_EQ(l.t->layouts, 1);  // same width: nothing to do
  f32 h = text_height(l.t, w);
  EXPECT(h >= 40);
  text_height(l.t, w * 0.5f);
  text_height(l.t, w * 0.5f);
  EXPECT_EQ(l.t->layouts, 1);  // heights do not rebuild lines
  EXPECT(!text_layout_set(l.t, "Cache me if you can, cache me twice", p));  // unchanged
  p.align = ui::TextAlign::Center;
  EXPECT(text_layout_set(l.t, "Cache me if you can, cache me twice", p));
  text_layout(l.t, w);
  EXPECT(l.t->shapes == 1 && l.t->layouts == 2);  // alignment: lines only
  p.line_height = 30;
  text_layout_set(l.t, "Cache me if you can, cache me twice", p);
  EXPECT_NEAR(text_height(l.t, w), h * 1.5f, 1e-3);
  EXPECT_EQ(l.t->shapes, 1);
  p.size = 15;
  text_layout_set(l.t, "Cache me if you can, cache me twice", p);
  text_layout(l.t, w);
  EXPECT_EQ(l.t->shapes, 2);  // font size: shaped again
  text_layout_set(l.t, "Cache me", p);
  text_layout(l.t, w);
  EXPECT_EQ(l.t->shapes, 3);
  EXPECT_EQ(l.t->lines.len, 1);
}

// ---------------------------------------------------------------------------------------------
// Drawing

struct DrawFixture {
  GlyphAtlas atlas;
  gpu::DrawList dl;
  DrawFixture() {
    atlas_init(&atlas, 512, 1024);
    dl.reset();
  }
  ~DrawFixture() { atlas_destroy(&atlas); }
};

TEST(draw_glyph_quads) {
  DrawFixture f;
  Layout l("Hi there,\nworld", [] {
    TextParams p = params(16, 24);
    p.white_space = ui::WhiteSpace::PreWrap;
    return p;
  }());
  text_layout(l.t, -1);
  TextDraw d = {.origin = {10.25f, 5.5f}, .scale = 1.5f, .color = rgba(0x11223380)};
  EXPECT(text_draw(l.t, &f.dl, &f.atlas, 7, d));
  u32 visible = 0;
  u16 space = font_glyph(*l.t->faces[0].font, ' ');
  for (const Glyph& g : l.t->glyphs) visible += !(g.flags & GlyphInvisible) && g.id != space;
  REQUIRE_EQ(f.dl.quads.len, visible);
  // Each quad sits on a whole device pixel baseline: its top is the snapped baseline plus the
  // bitmap offset, so the bottom edge of 'H' (no descender) is on the baseline.
  const gpu::Quad& h = f.dl.quads[0];
  f32 baseline = roundf((5.5f + text_first_baseline(l.t)) * 1.5f);
  EXPECT_EQ(h.y0, floorf(h.y0));
  EXPECT_NEAR(h.y1, baseline, 1.0);
  EXPECT(h.x0 >= 10.25f * 1.5f - 2 && h.x0 <= 10.25f * 1.5f + 3);
  EXPECT(h.color == rgba(0x11223380) && h.kind == gpu::QuadGlyph);
  EXPECT_EQ(f.dl.batches.last().gray, 7);
  // Second line one line height below.
  const gpu::Quad& w = f.dl.quads[f.dl.quads.len - 5];
  EXPECT_NEAR(w.y1 - h.y1, 24 * 1.5f, 2.0);
  // Clipped out lines emit nothing; decorations add one rect per line and kind.
  f.dl.reset();
  d.clip = {0, 100, 1000, 200};
  text_draw(l.t, &f.dl, &f.atlas, 7, d);
  EXPECT_EQ(f.dl.quads.len, 0);
  f.dl.reset();
  d.clip = {-1e9f, 5.5f + 30, 1e9f, 1e9f};  // the second line only
  text_draw(l.t, &f.dl, &f.atlas, 7, d);
  EXPECT_EQ(f.dl.quads.len, 5);
  f.dl.reset();
  d.clip = {-1e9f, -1e9f, 1e9f, 1e9f};
  d.decorations = ui::DecorationUnderline | ui::DecorationLineThrough;
  text_draw(l.t, &f.dl, &f.atlas, 7, d);
  u32 rects = 0;
  for (const gpu::Quad& q : f.dl.quads) {
    if (q.kind != gpu::QuadRect) continue;
    rects++;
    EXPECT(q.y1 - q.y0 >= 1 && q.y0 == floorf(q.y0));  // whole device pixels
  }
  EXPECT_EQ(rects, 4);
  // Glyphs come from the atlas: drawing again rasterizes nothing.
  u32 rasterized = f.atlas.rasterized;
  f.dl.reset();
  text_draw(l.t, &f.dl, &f.atlas, 7, d);
  EXPECT_EQ(f.atlas.rasterized, rasterized);
}

TEST(draw_positioned_distinct_frame) {
  DrawFixture f;
  Layout l("Moving foreground");
  text_layout(l.t, -1);
  TextDraw d;
  auto draw = [&](u32 tint) {
    d.color = rgb(tint);
    f.dl.reset();
    return text_draw(l.t, &f.dl, &f.atlas, 1, d);
  };
  TextSpan unmatched = {100, 101, {}};
  d.spans = {&unmatched, 1};
  REQUIRE(draw(0));
  REQUIRE(draw(0xffffff));
  d.spans = {};
  u64 allocs = heap_alloc_count();
  for (int i = 0; i < 4; i++) {
    atlas_begin_frame(&f.atlas);
    d.origin.x = (f32)i;
    REQUIRE(draw(0));
    REQUIRE(draw(0xffffff));
    ui::restart_atlas_pass(f.atlas);
    REQUIRE(draw(0));
  }
  EXPECT_EQ(heap_alloc_count(), allocs);
  EXPECT(!ui::positioned_cache(l.t));
  atlas_begin_frame(&f.atlas);
  REQUIRE(draw(0));
  REQUIRE(ui::positioned_cache(l.t));
  u32 lookups = f.atlas.lookups;
  REQUIRE(draw(0));
  EXPECT_EQ(f.atlas.lookups, lookups);
}

TEST(draw_positioned_unreplayed_reclaim) {
  for (int trim = 0; trim <= 1; trim++) {
    String words;
    for (u32 g = 0; g < 10000; g++) words.append('W');
    DrawFixture f;
    Layout l(words.str());
    text_layout(l.t, -1);
    TextDraw d;
    auto draw = [&] {
      f.dl.reset();
      return text_draw(l.t, &f.dl, &f.atlas, 1, d);
    };
    REQUIRE(draw());
    atlas_begin_frame(&f.atlas);
    REQUIRE(draw());
    auto* c = ui::positioned_cache(l.t);
    REQUIRE(c && c->entries.len == 10000);
    u32 large = c->entries.cap;
    d.clip.x1 = 2;
    for (u32 i = 0; i < (trim ? 1u : 120u); i++) {
      atlas_begin_frame(&f.atlas);
      d.origin.x = (f32)(1 + (i & 1));
      REQUIRE(draw());
      REQUIRE_EQ(f.dl.quads.len, 1u);
      ui::finish_positioned_frame(f.atlas);
      if (i == 118) EXPECT_EQ(c->entries.cap, large);
    }
    if (trim) ui::trim_positioned_glyphs(f.atlas);
    EXPECT(c->entries.cap <= 2);
    auto expected = f.dl.quads[0];
    REQUIRE(draw());
    REQUIRE_EQ(f.dl.quads.len, 1u);
    EXPECT(!memcmp(&expected, f.dl.quads.data, sizeof(expected)));
  }
}

TEST(draw_positioned_bypassed_reclaim) {
  String words;
  for (u32 g = 0; g < 10000; g++) words.append('W');
  for (int span = 0; span < 2; span++) for (int trim = 0; trim < 2; trim++) for (int hidden = 0; hidden < 2; hidden++) {
    DrawFixture f;
    Layout l(words.str());
    text_layout(l.t, -1);
    TextDraw plain, colored;
    colored.clip.x1 = 1;
    if (hidden) colored.clip.y1 = -1;
    const Color ink = rgb(0x4477bb);
    TextSpan selection{0, 10000, ink};
    ColorRun run{0, 10000, ink, {}};
    if (span) colored.spans = {&selection, 1};
    else colored.color_runs = {&run, 1};
    auto draw = [&](const TextDraw& d) {
      f.dl.reset();
      return text_draw(l.t, &f.dl, &f.atlas, 1, d);
    };
    REQUIRE(draw(colored));
    atlas_begin_frame(&f.atlas);
    REQUIRE(draw(colored));
    REQUIRE(!ui::positioned_cache(l.t));
    REQUIRE_EQ(f.dl.quads.len, hidden ? 0u : 1u);
    gpu::Quad expected{};
    if (!hidden) {
      expected = f.dl.quads[0];
      REQUIRE(expected.color == ink);
    }
    REQUIRE(draw(plain));
    REQUIRE(!ui::positioned_cache(l.t));  // the colored frames did not seed plain admission
    atlas_begin_frame(&f.atlas);
    REQUIRE(draw(plain));
    auto* c = ui::positioned_cache(l.t);
    REQUIRE(c && c->entries.len == 10000);
    atlas_begin_frame(&f.atlas);
    REQUIRE(draw(plain));
    REQUIRE(draw(colored));  // same-frame overlay: the plain pass still uses the full run
    ui::trim_positioned_glyphs(f.atlas);
    u32 lookups = f.atlas.lookups;
    REQUIRE(draw(plain));
    REQUIRE_EQ(f.atlas.lookups, lookups);
    u32 large = c->entries.cap;
    for (int i = 1; i <= (trim ? 1 : 120); i++) {
      atlas_begin_frame(&f.atlas);
      REQUIRE(draw(colored));
      ui::finish_positioned_frame(f.atlas);
      if (i == 119) EXPECT_EQ(c->entries.cap, large);
    }
    if (trim) ui::trim_positioned_glyphs(f.atlas);
    EXPECTF(c->entries.cap == 0, "span=%d trim=%d hidden=%d retained=%u", span, trim, hidden, c->entries.cap);
    REQUIRE(draw(colored));
    REQUIRE_EQ(f.dl.quads.len, hidden ? 0u : 1u);
    if (!hidden) EXPECT(!memcmp(&expected, f.dl.quads.data, sizeof(expected)));
  }
}

TEST(draw_positioned_admission) {
  DrawFixture f;
  Layout l("Action 2");
  text_layout(l.t, -1);
  TextDraw d;
  auto draw = [&] {
    f.dl.reset();
    return text_draw(l.t, &f.dl, &f.atlas, 1, d);
  };
  TextSpan unmatched = {20, 21, {}};
  d.spans = {&unmatched, 1};
  REQUIRE(draw());  // warm glyph bitmaps and draw-list capacity, but not the layout cache
  d.spans = {};
  d.clip.x1 = 9;
  u64 allocs = heap_alloc_count();
  for (int i = 0; i < 10; i++) {
    atlas_begin_frame(&f.atlas);
    d.origin.x = (f32)i;
    REQUIRE(draw());
  }
  EXPECT_EQ(heap_alloc_count(), allocs);  // first paint and continuous horizontal motion
  atlas_begin_frame(&f.atlas);
  REQUIRE(draw());  // stationary now
  u32 lookups = f.atlas.lookups;
  allocs = heap_alloc_count();
  d.origin.y++;
  REQUIRE(draw());
  EXPECT_EQ(f.atlas.lookups, lookups);
  EXPECT_EQ(heap_alloc_count(), allocs);
  for (int i = 8; i >= -64; i--) {
    atlas_begin_frame(&f.atlas);
    d.origin.x = (f32)i;  // more glyphs enter the clip while a one-glyph cache already exists
    REQUIRE(draw());
  }
  EXPECT_EQ(heap_alloc_count(), allocs);
}

// Admission sizes the entries from the lines' glyphs: the cache and its entries, nothing more.
TEST(draw_positioned_admission_allocates_once) {
  DrawFixture f;
  Layout l("Action 2");
  text_layout(l.t, -1);
  TextDraw d;
  auto draw = [&] {
    f.dl.reset();
    return text_draw(l.t, &f.dl, &f.atlas, 1, d);
  };
  TextSpan unmatched = {20, 21, {}};
  d.spans = {&unmatched, 1};
  REQUIRE(draw());  // warm glyph bitmaps and draw-list capacity
  d.spans = {};
  u64 allocs = heap_alloc_count();
  atlas_begin_frame(&f.atlas);
  REQUIRE(draw());
  EXPECT_EQ(heap_alloc_count(), allocs);
  atlas_begin_frame(&f.atlas);
  REQUIRE(draw());
  EXPECT_EQ(heap_alloc_count() - allocs, 2u);
  const auto* c = ui::positioned_cache(l.t);
  REQUIRE(c);
  EXPECT_EQ(c->entries.len, 7u);  // the space has no bitmap
  EXPECT(c->entries.cap <= 2 * c->entries.len);
  allocs = heap_alloc_count();
  atlas_begin_frame(&f.atlas);
  REQUIRE(draw());
  EXPECT_EQ(heap_alloc_count(), allocs);
}

TEST(draw_positioned_cache) {
  DrawFixture f;
  Layout l("Hello world");
  text_layout(l.t, -1);
  TextDraw d = {.origin = {4.25f, 3}, .scale = 1.5f};
  auto draw = [&](bool clipped = false) {
    f.dl.reset();
    if (clipped) f.dl.clip = f.dl.add_clip({0, 0, 100, 100});
    return text_draw(l.t, &f.dl, &f.atlas, clipped ? 8 : 7, d);
  };
  REQUIRE(draw());
  atlas_begin_frame(&f.atlas);
  REQUIRE(draw());  // admit on the repeated horizontal origin
  Array<gpu::Quad> expected;
  expected.append(f.dl.quads.data, f.dl.quads.len);
  REQUIRE(expected.len > 1);
  u32 lookups = f.atlas.lookups;
  atlas_begin_frame(&f.atlas);
  d.origin.y += 2;
  REQUIRE(draw(true));
  EXPECT_EQ(f.atlas.lookups, lookups);
  EXPECT_EQ(f.dl.batches.last().gray, 8);
  REQUIRE_EQ(f.dl.quads.len, expected.len);
  for (u32 i = 0; i < expected.len; i++) {
    expected[i].y0 += 3;
    expected[i].y1 += 3;
    expected[i].clip = f.dl.clip;
    EXPECT(!memcmp(&expected[i], &f.dl.quads[i], sizeof(gpu::Quad)));
    u32 plot = (expected[i].v0 >> f.atlas.plot_shift) * f.atlas.grid + (expected[i].u0 >> f.atlas.plot_shift);
    EXPECT_EQ(f.atlas.plots[plot].used, f.atlas.frame);
  }
  auto miss = [&] {
    u32 before = f.atlas.lookups;
    EXPECT(draw());
    EXPECT(f.atlas.lookups > before);
  };
  atlas_destroy(&f.atlas);
  atlas_init(&f.atlas, 128, 128);  // same address and epoch as the cached atlas
  miss();
  RectI occupied;
  REQUIRE(atlas_alloc(&f.atlas, 127, 127, &occupied));
  REQUIRE(f.atlas.redraw && f.atlas.evictions == 1);
  atlas_begin_frame(&f.atlas);
  miss();
  atlas_clear(&f.atlas);
  miss();
  d.origin.x += 0.25f;
  miss();
  d.scale = 1;
  miss();
  d.color = rgb(0xffffff);
  miss();
  d.clip.x1 = 14;
  miss();
  EXPECT(f.dl.quads.len < expected.len);
  text_layout_set(l.t, "X", params());
  text_layout(l.t, -1);
  miss();
  EXPECT_EQ(f.dl.quads.len, 1);
}

TEST(draw_positioned_visible_lines) {
  DrawFixture f;
  TextParams p = params(15, 21);
  p.white_space = ui::WhiteSpace::PreWrap;
  Layout l("top\n\nmiddle\nbottom", p);
  text_layout(l.t, -1);
  TextDraw d = {.origin = {0, 0}, .scale = 1.25f, .clip = {-100, 25, 100, 82},
                .decorations = ui::DecorationUnderline};
  auto draw = [&] {
    f.dl.reset();
    return text_draw(l.t, &f.dl, &f.atlas, 1, d);
  };
  REQUIRE(draw());
  atlas_begin_frame(&f.atlas);
  REQUIRE(draw());
  u32 lookups = f.atlas.lookups;
  d.origin.y -= 0.5f;
  REQUIRE(draw());
  EXPECT_EQ(f.atlas.lookups, lookups);
  Array<gpu::Quad> warm;
  warm.append(f.dl.quads.data, f.dl.quads.len);
  REQUIRE(warm.len > 2);
  // An unmatched selection takes the uncached path without changing any colors.
  TextSpan span = {100, 101, rgb(0xff0000)};
  d.spans = {&span, 1};
  REQUIRE(draw());
  REQUIRE_EQ(f.dl.quads.len, warm.len);
  EXPECT(!memcmp(warm.data, f.dl.quads.data, warm.len * sizeof(gpu::Quad)));
  span.from = 0;
  REQUIRE(draw());
  EXPECT(f.dl.quads[0].color == span.color);
  d.spans = {};
  d.clip.y0 = 65;
  REQUIRE(draw());
  EXPECT(f.dl.quads.len < warm.len);
}

TEST(draw_positioned_damage_and_two_tints) {
  String label;
  for (u32 i = 0; i < 128; i++) label.append("W");
  Layout l(label.str());
  text_layout(l.t, -1);
  DrawFixture f;
  TextDraw d;
  TextSpan unmatched = {200, 201, {}};
  Array<gpu::Quad> expected[5];
  auto draw = [&](u32 which, bool uncached) {
    d.clip.x1 = which == 2 || which == 3 ? 0 : 4096;
    d.color = which == 4 ? rgb(0x808080) : which & 1 ? rgb(0xffffff) : rgb(0x000000);
    d.spans = uncached ? Slice<const TextSpan>{&unmatched, 1} : Slice<const TextSpan>{};
    f.dl.reset();
    return text_draw(l.t, &f.dl, &f.atlas, 1, d);
  };
  for (u32 i = 0; i < 5; i++) {
    REQUIRE(draw(i, true));
    expected[i].append(f.dl.quads.data, f.dl.quads.len);
  }
  REQUIRE_EQ(expected[0].len, 128u);
  REQUIRE_EQ(expected[2].len, 1u);
  auto check = [&](u32 i) {
    EXPECT(draw(i, false));
    REQUIRE_EQ(f.dl.quads.len, expected[i].len);
    EXPECT(!memcmp(f.dl.quads.data, expected[i].data, expected[i].len * sizeof(gpu::Quad)));
    for (const auto& q : f.dl.quads) {
      u32 plot = (q.v0 >> f.atlas.plot_shift) * f.atlas.grid + (q.u0 >> f.atlas.plot_shift);
      EXPECT_EQ(f.atlas.plots[plot].used, f.atlas.frame);
    }
  };
  check(4);
  atlas_begin_frame(&f.atlas);
  check(4);  // obsolete primary before the steady pair
  check(0);
  check(1);
  u32 lookups = f.atlas.lookups;
  u64 allocs = heap_alloc_count();
  for (u32 frame = 0; frame < 3; frame++) {
    atlas_begin_frame(&f.atlas);
    check(0);  // background-clip:text under opaque foreground
    check(1);
  }
  EXPECT_EQ(heap_alloc_count(), allocs);  // measure before any lookup-failure diagnostics can allocate
  EXPECT_EQ(f.atlas.lookups, lookups);
  check(2);
  check(0);
  allocs = heap_alloc_count();
  lookups = f.atlas.lookups;
  for (u32 frame = 0; frame < 3; frame++) {
    atlas_begin_frame(&f.atlas);
    check(2);  // partial damage must not displace the full line
    check(3);  // the foreground is the same repaint, not a second smaller viewport
    atlas_begin_frame(&f.atlas);
    check(0);
    check(1);
  }
  EXPECT_EQ(heap_alloc_count(), allocs);
  EXPECT(f.atlas.lookups - lookups <= 6);
  usize full_bytes = text_layout_bytes(l.t);
  check(2);
  check(3);
  EXPECT_EQ(text_layout_bytes(l.t), full_bytes);
  atlas_begin_frame(&f.atlas);
  check(2);  // narrower contents do not immediately release the warmed buffers
  EXPECT_EQ(text_layout_bytes(l.t), full_bytes);
  atlas_clear(&f.atlas);
  u32 before = f.atlas.lookups;
  EXPECT(draw(1, false));
  EXPECT(f.atlas.lookups > before);
  atlas_destroy(&f.atlas);
  atlas_init(&f.atlas, 512, 1024);
  for (u32 pass = 0; pass < 2; pass++) {
    u32 i = 1 - pass;
    REQUIRE(draw(i, true));  // new atlas, different placement order
    expected[i].clear();
    expected[i].append(f.dl.quads.data, f.dl.quads.len);
  }
  check(0);
  check(1);
  before = f.atlas.lookups;
  check(0);
  check(1);
  EXPECT_EQ(f.atlas.lookups, before);
}

TEST(draw_positioned_capacity_age) {
  String label;
  for (u32 i = 0; i < 10000; i++) label.append('W');
  Layout l(label.str());
  text_layout(l.t, -1);
  DrawFixture f;
  TextDraw d;
  auto draw = [&] {
    f.dl.reset();
    return text_draw(l.t, &f.dl, &f.atlas, 1, d);
  };
  REQUIRE(draw());
  REQUIRE_EQ(f.dl.quads.len, 10000u);
  atlas_begin_frame(&f.atlas);
  REQUIRE(draw());
  atlas_begin_frame(&f.atlas);
  text_layout_set(l.t, sub(label.str(), 0, 100), l.t->params);
  text_layout(l.t, -1);
  TextSpan unmatched = {200, 201, {}};
  d.spans = {&unmatched, 1};
  REQUIRE(draw());
  REQUIRE_EQ(f.dl.quads.len, 100u);
  gpu::Quad expected[100];
  memcpy(expected, f.dl.quads.data, sizeof(expected));
  d.spans = {};
  // Measure only positioned storage, not retained layout, shaping or draw-list capacity.
  auto positioned_bytes = [&] { return ui::positioned_cache(l.t)->bytes(); };
  usize large = positioned_bytes();
  for (u32 i = 0; i < 120; i++) {
    if (i) atlas_begin_frame(&f.atlas);
    if (i >= 100 && i < 118) continue;  // unrelated frames age the retained capacity without drawing this layout
    for (u32 pass = 0; pass < 2; pass++) {
      if (pass) ui::restart_atlas_pass(f.atlas);  // an atlas retry is still the same logical frame
      REQUIRE(draw());
      REQUIRE_EQ(f.dl.quads.len, 100u);
      EXPECT(!memcmp(expected, f.dl.quads.data, sizeof(expected)));
    }
    if (i == 118) EXPECT_EQ(positioned_bytes(), large);  // still retained through the 119th frame
  }
  atlas_begin_frame(&f.atlas);  // completes the 120th small frame
  usize small = positioned_bytes();
  EXPECT_EQ(ui::positioned_cache(l.t)->entries.cap, 125u);
  EXPECT(small < 2 * 100 * sizeof(ui::PositionedGlyphCache::Entry));
  REQUIRE(draw());
  EXPECT(!memcmp(expected, f.dl.quads.data, sizeof(expected)));
  if (test::verbose()) printf("  10k -> 100 positioned bytes: %zu -> %zu\n", large, small);
}

// Recycled list rows: a long name, then short labels that change every 10 frames for longer than
// the retention interval, then the long name again. Re-recorded storage is in use, not slack.
TEST(draw_positioned_recycled_rows_keep_capacity) {
  constexpr u32 kRows = 3, kHold = 10, kShort = 16, kCycle = (kShort + 1) * kHold;
  constexpr Str kLong = "Quarterly_financial_projections_final_v2.xlsx";
  DrawFixture f;
  Layout a(kLong), b(kLong), c(kLong);
  TextLayout* rows[kRows] = {a.t, b.t, c.t};
  auto frame = [&](u32 n) {
    atlas_begin_frame(&f.atlas);
    f.dl.reset();
    u32 phase = n % kCycle;
    for (u32 r = 0; r < kRows; r++) {
      if (phase % kHold == 0) {
        char buf[16];
        u32 len = phase ? (u32)snprintf(buf, sizeof buf, "Row %03u", r * kShort + phase / kHold - 1) : 0;
        text_layout_set(rows[r], phase ? Str(buf, len) : kLong, rows[r]->params);
      }
      text_layout(rows[r], -1);
      REQUIRE(text_draw(rows[r], &f.dl, &f.atlas, 1, {.origin = {4, 20.0f * r}, .scale = 1}));
    }
  };
  u64 allocs[3];
  u32 n = 0;
  for (u64& cycle : allocs) {
    u64 before = heap_alloc_count();
    for (u32 i = 0; i < kCycle; i++) frame(n++);
    cycle = heap_alloc_count() - before;
  }
  EXPECTF(allocs[1] == 0 && allocs[2] == 0, "allocations per cycle: %llu, %llu, %llu", (unsigned long long)allocs[0],
          (unsigned long long)allocs[1], (unsigned long long)allocs[2]);
  for (TextLayout* t : rows) {
    auto* cache = ui::positioned_cache(t);
    REQUIRE(cache);
    EXPECT(cache->entries.cap >= 40);
  }
  // A label that stops changing still gives its slack back after the interval.
  for (u32 i = 0; i <= 120; i++) {
    atlas_begin_frame(&f.atlas);
    f.dl.reset();
    for (u32 r = 0; r < kRows; r++) REQUIRE(text_draw(rows[r], &f.dl, &f.atlas, 1, {.origin = {4, 20.0f * r}, .scale = 1}));
  }
  for (TextLayout* t : rows) {
    auto* cache = ui::positioned_cache(t);
    EXPECT(cache->entries.len && cache->entries.cap < 2 * cache->entries.len);
  }
}

// Positioned draws replay the uncached quads byte for byte. An unmatched selection span is the
// uncached reference: it takes the per-glyph path without changing any color.
struct PositionedCheck {
  DrawFixture f;
  TextSpan unmatched = {1u << 30, (1u << 30) + 1, {}};
  Array<gpu::Quad> reference;
  void draw(const TextLayout* t, TextDraw d, bool uncached) {
    if (uncached) d.spans = {&unmatched, 1};
    f.dl.reset();
    REQUIRE(text_draw(t, &f.dl, &f.atlas, 1, d));
  }
  // Draws d with and without the cache; true when the cached draw rasterized and looked up nothing.
  bool same(const TextLayout* t, const TextDraw& d) {
    draw(t, d, true);
    reference.clear();
    reference.append(f.dl.quads.data, f.dl.quads.len);
    u32 lookups = f.atlas.lookups;
    draw(t, d, false);
    bool replayed = f.atlas.lookups == lookups;
    EXPECTF(f.dl.quads.len == reference.len, "cached %u quads, uncached %u", f.dl.quads.len, reference.len);
    if (f.dl.quads.len == reference.len)
      EXPECT(!memcmp(f.dl.quads.data, reference.data, reference.len * sizeof(gpu::Quad)));
    return replayed;
  }
  // Two consecutive frames at one x admit the cache; the third frame replays it.
  void warm(const TextLayout* t, const TextDraw& d) {
    draw(t, d, false);
    atlas_begin_frame(&f.atlas);
    draw(t, d, false);
    REQUIRE(ui::positioned_cache(t));
    atlas_begin_frame(&f.atlas);
  }
};

TEST(draw_positioned_matches_uncached) {
  constexpr Str kMixed = "abc \xD7\x90\xD7\x91\xD7\x92 def 12 \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D xyz, then more words to wrap";
  struct Case {
    const char* name;
    Str text;
    TextParams p;
    f32 width;
    TextDraw d;
  };
  TextParams pre = params(15, 21), rtl = params(16, 22), ellipsis = params(16, 22), rtl_ellipsis = params(16, 22);
  pre.white_space = ui::WhiteSpace::PreWrap;
  rtl.direction = Direction::Rtl;
  ellipsis.white_space = rtl_ellipsis.white_space = ui::WhiteSpace::NoWrap;
  ellipsis.overflow = rtl_ellipsis.overflow = ui::TextOverflow::Ellipsis;
  rtl_ellipsis.direction = Direction::Rtl;
  Case cases[] = {
      {"lines", "first line\n\nthird line of text\nlast", pre, -1,
       {.origin = {10.37f, 5.5f}, .scale = 1.5f, .decorations = ui::DecorationUnderline}},
      {"subpixel", "Subpixel pen phase", params(), -1, {.origin = {0.3f, 0.6f}, .scale = 1}},
      {"bidi", kMixed, rtl, 120, {.origin = {3.6f, 2}, .scale = 1.25f}},
      {"ellipsis", "An overflowing label that ends in an ellipsis", ellipsis, 90, {.origin = {1.2f, 0}, .scale = 1}},
      {"rtl ellipsis", kMixed, rtl_ellipsis, 90, {.origin = {1.2f, 0}, .scale = 1.5f}},
      {"clipped", "one\ntwo two\nthree three three\nfour", pre, -1,
       {.origin = {0.75f, -4}, .scale = 1.25f, .clip = {14, 20, 70, 70}}},
  };
  for (Case& c : cases) {
    if (test::verbose()) printf("  %s\n", c.name);
    PositionedCheck k;
    Layout l(c.text, c.p);
    text_layout(l.t, c.width);
    if (c.p.overflow == ui::TextOverflow::Ellipsis) {
      bool truncated = false;
      for (const TextLine& line : l.t->lines) truncated |= line.ellipsis_at != 0xFFFFFFFF;
      REQUIRE(truncated);
    }
    if (c.p.direction == Direction::Rtl) REQUIRE(l.t->bidi || l.t->para_level);
    k.warm(l.t, c.d);
    REQUIRE(k.reference.len || k.f.dl.quads.len);
    EXPECT(k.same(l.t, c.d));
    // The second luminance bucket replays its own texels.
    TextDraw light = c.d;
    light.color = rgb(0xffffff);
    k.same(l.t, light);
    atlas_begin_frame(&k.f.atlas);
    EXPECT(k.same(l.t, c.d));
    EXPECT(k.same(l.t, light));
    // Vertical motion only re-snaps baselines.
    if (c.d.clip.y1 > 1e8f) {
      TextDraw moved = c.d;
      moved.origin.y += 7.3f;
      EXPECT(k.same(l.t, moved));
    }
  }
}

// Each change that makes cached geometry stale must miss and draw the new uncached quads.
TEST(draw_positioned_invalidation_paths) {
  enum : u32 { Replays = 1, SmallAtlas = 2, AlignRight = 4, PreWrap = 8 };
  auto run = [](const char* what, auto change, u32 flags = 0) {
    if (test::verbose()) printf("  %s\n", what);
    PositionedCheck k;
    if (flags & SmallAtlas) {
      atlas_destroy(&k.f.atlas);
      atlas_init(&k.f.atlas, 128, 128);
    }
    TextParams p = params(16, 22);
    if (flags & AlignRight) p.align = ui::TextAlign::Right;
    if (flags & PreWrap) p.white_space = ui::WhiteSpace::PreWrap;  // edits splice only without collapsing
    Layout l("Hello wide world", p);
    text_layout(l.t, flags & AlignRight ? 300 : -1);
    TextDraw d = {.origin = {2.25f, 1}, .scale = 1.25f};
    k.warm(l.t, d);
    REQUIRE(k.same(l.t, d));
    Array<gpu::Quad> before;
    before.append(k.reference.data, k.reference.len);
    change(k, l.t, d);
    bool replayed = k.same(l.t, d);
    if (flags & Replays) EXPECTF(replayed, "%s: the cache should still apply", what);
    else EXPECTF(!replayed, "%s replayed stale positioned glyphs", what);
    EXPECTF(k.reference.len != before.len || memcmp(k.reference.data, before.data, before.len * sizeof(gpu::Quad)),
            "%s: the case must change the quads", what);
    // The new contents are cached in turn.
    k.warm(l.t, d);
    EXPECT(k.same(l.t, d));
  };
  run("splice", [](PositionedCheck&, TextLayout* t, TextDraw&) {
    REQUIRE(text_layout_splice(t, 7, 7, "Hello wWide world", t->params));
    REQUIRE_EQ(t->splices, 1u);
    text_layout(t, -1);
  }, PreWrap);
  run("set text", [](PositionedCheck&, TextLayout* t, TextDraw&) {
    text_layout_set(t, "Goodbye world", t->params);
    text_layout(t, -1);
  });
  run("alignment", [](PositionedCheck&, TextLayout* t, TextDraw&) {
    TextParams q = t->params;
    q.align = ui::TextAlign::Center;
    text_layout_set(t, t->text.str(), q);
    text_layout(t, 300);
  }, AlignRight);
  run("relayout width", [](PositionedCheck&, TextLayout* t, TextDraw&) { text_layout(t, 320); }, AlignRight);
  run("wrap width", [](PositionedCheck&, TextLayout* t, TextDraw&) { text_layout(t, 60); });
  run("font size", [](PositionedCheck&, TextLayout* t, TextDraw&) {
    TextParams q = t->params;
    q.size = 20;
    text_layout_set(t, t->text.str(), q);
    text_layout(t, -1);
  });
  run("dpi scale", [](PositionedCheck&, TextLayout*, TextDraw& d) { d.scale = 2; });
  run("subpixel origin", [](PositionedCheck&, TextLayout*, TextDraw& d) { d.origin.x += 0.33f; });
  run("horizontal clip", [](PositionedCheck&, TextLayout*, TextDraw& d) { d.clip.x1 = 40; });
  run("luminance bucket", [](PositionedCheck&, TextLayout*, TextDraw& d) { d.color = rgb(0xffffff); });
  // The color itself is not baked: the same bucket replays with the new color.
  run("theme color", [](PositionedCheck&, TextLayout*, TextDraw& d) { d.color = rgba(0x010101ff); }, Replays);
  run("atlas clear", [](PositionedCheck& k, TextLayout*, TextDraw&) {
    atlas_clear(&k.f.atlas);
    // The same glyphs come back at other places.
    FaceRef face = fonts_match(fonts_system(), {Generic::Sans, 400, false});
    REQUIRE(face.font);
    GlyphBitmap b;
    atlas_glyph(&k.f.atlas, *face.font, font_glyph(*face.font, 'M'), 60, 0, &b);
  });
  run("atlas eviction", [](PositionedCheck& k, TextLayout*, TextDraw&) {
    atlas_begin_frame(&k.f.atlas);
    RectI occupied;
    REQUIRE(atlas_alloc(&k.f.atlas, 127, 127, &occupied));
    REQUIRE(k.f.atlas.evictions >= 1);
    atlas_begin_frame(&k.f.atlas);
    FaceRef face = fonts_match(fonts_system(), {Generic::Sans, 400, false});
    REQUIRE(face.font);
    GlyphBitmap b;
    atlas_glyph(&k.f.atlas, *face.font, font_glyph(*face.font, 'M'), 60, 0, &b);
  }, SmallAtlas);
}

// Caret and selection overlays read caller data each draw and leave the plain run cached.
TEST(draw_positioned_selection_overlay) {
  PositionedCheck k;
  Layout l("Select part of this text", params(16, 22));
  text_layout(l.t, -1);
  TextDraw d = {.origin = {4.5f, 2}, .scale = 1.5f};
  k.warm(l.t, d);
  REQUIRE(k.same(l.t, d));
  Array<gpu::Quad> plain;
  plain.append(k.reference.data, k.reference.len);
  u64 allocs = 0;
  for (u32 frame = 0; frame < 6; frame++) {
    if (frame == 3) allocs = heap_alloc_count();  // after the selection colors are rasterized
    atlas_begin_frame(&k.f.atlas);
    const u32 from[] = {7, 15, 20};  // "part", "this", "text"
    TextSpan selection = {from[frame % 3], from[frame % 3] + 4, rgb(0xffffff)};
    TextDraw selected = d;
    selected.spans = {&selection, 1};
    k.f.dl.reset();
    REQUIRE(text_draw(l.t, &k.f.dl, &k.f.atlas, 1, selected));
    u32 white = 0;
    for (const gpu::Quad& q : k.f.dl.quads) white += q.color == selection.color;
    EXPECT_EQ(white, 4u);
    u32 lookups = k.f.atlas.lookups;
    k.draw(l.t, d, false);
    EXPECT_EQ(k.f.atlas.lookups, lookups);
    REQUIRE_EQ(k.f.dl.quads.len, plain.len);
    EXPECT(!memcmp(k.f.dl.quads.data, plain.data, plain.len * sizeof(gpu::Quad)));
  }
  EXPECT_EQ(heap_alloc_count(), allocs);
}

// Repeated uncached draws on the same paint frame (such as scroll repaints without atlas_begin_frame)
// keep TextLayout::positioned read-only once probed, clear the probe on a zero-quad draw, and still
// admit and replay on the next consecutive frame.
TEST(draw_positioned_same_frame_probe_avoids_redundant_writes) {
  PositionedCheck k;
  Layout l("v1.0.0-beta.4", params(14, 20));
  text_layout(l.t, -1);
  TextDraw d = {.origin = {12.0f, 8.0f}, .scale = 1.0f, .color = rgb(0x202020)};

  atlas_begin_frame(&k.f.atlas);
  u64 writes0 = iw_test_positioned_probe_writes;
  k.f.dl.reset();
  REQUIRE(text_draw(l.t, &k.f.dl, &k.f.atlas, 1, d));
  EXPECT(!ui::positioned_cache(l.t));
  EXPECT_EQ(iw_test_positioned_probe_writes - writes0, 1ull);
  u32 first_quads = k.f.dl.quads.len;
  REQUIRE(first_quads > 0);

  // Same paint frame, same x, shifted y: must not dirty t->positioned again.
  writes0 = iw_test_positioned_probe_writes;
  for (u32 i = 0; i < 5; i++) {
    TextDraw shifted = d;
    shifted.origin.y += (f32)(i + 1) * 32.0f;
    k.f.dl.reset();
    REQUIRE(text_draw(l.t, &k.f.dl, &k.f.atlas, 1, shifted));
    EXPECT_EQ(k.f.dl.quads.len, first_quads);
  }
  EXPECT(!ui::positioned_cache(l.t));
  EXPECT_EQ(iw_test_positioned_probe_writes - writes0, 0ull);

  // A horizontally clipped zero-quad draw on the same frame clears the probe so next frame will not admit.
  TextDraw clipped = d;
  clipped.clip = {500, 0, 600, 100};
  k.f.dl.reset();
  REQUIRE(text_draw(l.t, &k.f.dl, &k.f.atlas, 1, clipped));
  EXPECT_EQ(k.f.dl.quads.len, 0u);
  EXPECT_EQ(l.t->positioned, 0ull);

  // Two consecutive frames with quads admit the cache, and a third replays with zero lookups/allocs.
  atlas_begin_frame(&k.f.atlas);
  k.f.dl.reset();
  REQUIRE(text_draw(l.t, &k.f.dl, &k.f.atlas, 1, d));
  EXPECT(!ui::positioned_cache(l.t));

  u64 admissions0 = iw_test_positioned_admissions;
  atlas_begin_frame(&k.f.atlas);
  k.f.dl.reset();
  REQUIRE(text_draw(l.t, &k.f.dl, &k.f.atlas, 1, d));
  EXPECT_EQ(iw_test_positioned_admissions - admissions0, 1ull);
  REQUIRE(ui::positioned_cache(l.t));

  u32 lookups = k.f.atlas.lookups;
  u64 allocs = heap_alloc_count();
  atlas_begin_frame(&k.f.atlas);
  TextDraw shifted = d;
  shifted.origin.y += 64.0f;
  k.f.dl.reset();
  REQUIRE(text_draw(l.t, &k.f.dl, &k.f.atlas, 1, shifted));
  EXPECT_EQ(k.f.atlas.lookups, lookups);
  EXPECT_EQ(heap_alloc_count(), allocs);
  EXPECT_EQ(k.f.dl.quads.len, first_quads);
  EXPECT(k.same(l.t, shifted));

  // Atlas eviction invalidates the entry; two consecutive draws re-admit cleanly.
  atlas_clear(&k.f.atlas);
  k.f.atlas.redraw = false;
  atlas_begin_frame(&k.f.atlas);
  k.f.dl.reset();
  REQUIRE(text_draw(l.t, &k.f.dl, &k.f.atlas, 1, d));
  atlas_begin_frame(&k.f.atlas);
  k.f.dl.reset();
  REQUIRE(text_draw(l.t, &k.f.dl, &k.f.atlas, 1, d));
  EXPECT(k.same(l.t, d));
}

TEST(draw_synthetic_styles) {
  // Bold and oblique synthesis on a font with one face: more ink, slanted ink.
  FaceRef f = fonts_match(fonts_system(), {Generic::Sans, 400, false});
  REQUIRE(f.font);
  GlyphAtlas a;
  atlas_init(&a, 256);
  u16 l = font_glyph(*f.font, 'l');
  GlyphBitmap regular, bold, oblique;
  atlas_glyph(&a, *f.font, l, 40, 0, &regular);
  atlas_glyph(&a, *f.font, l, 40, 0, &bold, GlyphBold);
  atlas_glyph(&a, *f.font, l, 40, 0, &oblique, GlyphOblique);
  auto ink = [&](const GlyphBitmap& b) {
    f64 sum = 0;
    for (u32 y = 0; y < b.h; y++)
      for (u32 x = 0; x < b.w; x++) sum += a.pixels[(usize)(b.y + y) * (usize)a.size + b.x + x] / 255.0;
    return sum;
  };
  auto column = [&](const GlyphBitmap& b, u32 y) {  // ink centroid of a row
    f64 sum = 0, wsum = 0;
    for (u32 x = 0; x < b.w; x++) {
      f64 v = a.pixels[(usize)(b.y + y) * (usize)a.size + b.x + x];
      sum += v * x;
      wsum += v;
    }
    return wsum > 0 ? sum / wsum + b.ox : 0;
  };
  // The 'l' stem is about 40 * 0.1 px wide and 30 px tall: emboldening adds 40/27-ish px of width.
  EXPECT(ink(bold) > ink(regular) * 1.2);
  EXPECT(bold.w >= regular.w);
  EXPECT_NEAR(ink(oblique), ink(regular), ink(regular) * 0.05);  // a shear keeps the area
  EXPECT(column(oblique, 2) > column(oblique, oblique.h - 3) + 5);  // the top leans right
  atlas_destroy(&a);
}

TEST(text_hit_nonfinite_and_extreme_y) {
  TextParams p = params(16, 20);
  p.white_space = ui::WhiteSpace::Pre;
  Layout l("alpha\nbeta\ngamma", p);
  text_layout(l.t, -1);
  REQUIRE_EQ(l.t->lines.len, 3u);
  const f32 nan = __builtin_nanf("");
  const f32 inf = __builtin_inff();
  // Normal line boundaries.
  EXPECT_EQ(text_line_at(l.t, text_hit(l.t, {5.0f, -10.0f})), 0u);
  EXPECT_EQ(text_line_at(l.t, text_hit(l.t, {5.0f, 0.0f})), 0u);
  EXPECT_EQ(text_line_at(l.t, text_hit(l.t, {5.0f, 19.5f})), 0u);
  EXPECT_EQ(text_line_at(l.t, text_hit(l.t, {5.0f, 20.0f})), 1u);
  EXPECT_EQ(text_line_at(l.t, text_hit(l.t, {5.0f, 40.0f})), 2u);
  // Non-finite and out-of-range y must not trigger float-cast-overflow or wrap to line 0.
  EXPECT_EQ(text_line_at(l.t, text_hit(l.t, {5.0f, nan})), 0u);
  EXPECT_EQ(text_line_at(l.t, text_hit(l.t, {5.0f, -inf})), 0u);
  EXPECT_EQ(text_line_at(l.t, text_hit(l.t, {5.0f, -1e20f})), 0u);
  EXPECT_EQ(text_line_at(l.t, text_hit(l.t, {5.0f, inf})), 2u);
  EXPECT_EQ(text_line_at(l.t, text_hit(l.t, {5.0f, 1e20f})), 2u);
  EXPECT_EQ(text_line_at(l.t, text_hit(l.t, {nan, 25.0f})), 1u);
}

TEST(text_draw_nonfinite_clip) {
  TextParams p = params(16, 20);
  p.white_space = ui::WhiteSpace::Pre;
  Layout l("alpha\nbeta\ngamma", p);
  text_layout(l.t, -1);
  REQUIRE_EQ(l.t->lines.len, 3u);
  GlyphAtlas atlas;
  atlas_init(&atlas, 256);
  gpu::DrawList dl;
  dl.reset();
  TextDraw base = {.origin = {4, 4}, .scale = 1, .color = rgba(0x202020ff)};
  REQUIRE(text_draw(l.t, &dl, &atlas, 1, base));
  u32 full_quads = dl.quads.len;
  REQUIRE(full_quads > 0u);

  const f32 nan = __builtin_nanf("");
  const f32 inf = __builtin_inff();
  const Rect empty_clips[] = {
      {0, nan, 200, 100}, {0, 0, 200, nan},   {nan, 0, 200, 100},     {0, 0, nan, 100},         {nan, nan, nan, nan},
      {0, 50, 200, 50},   {0, 60, 200, 20},   {0, 1e30f, 200, 2e30f}, {0, -2e30f, 200, -1e30f}, {10, 0, 10, 100},
      {80, 0, 20, 100},   {inf, 0, inf, 100}, {-inf, 0, -inf, 100},
  };
  for (const Rect& clip : empty_clips) {
    TextDraw d = base;
    d.clip = clip;
    dl.reset();
    EXPECT(text_draw(l.t, &dl, &atlas, 1, d));
    EXPECT_EQ(dl.quads.len, 0u);
  }
  const V2 bad_origins[] = {{0, nan}, {nan, 0}, {0, inf}, {0, -inf}};
  for (V2 org : bad_origins) {
    TextDraw d = base;
    d.origin = org;
    dl.reset();
    EXPECT(text_draw(l.t, &dl, &atlas, 1, d));
    EXPECT_EQ(dl.quads.len, 0u);
  }
  {
    TextDraw d = base;
    d.clip = {-inf, -inf, inf, inf};
    dl.reset();
    EXPECT(text_draw(l.t, &dl, &atlas, 1, d));
    EXPECT_EQ(dl.quads.len, full_quads);
  }
  atlas_destroy(&atlas);
}

TEST(text_place_tabs_negative_letter_spacing) {
  TextParams ref = params(16, 20);
  ref.white_space = ui::WhiteSpace::Pre;
  Layout sp(" ", ref);
  text_max_content(sp.t);
  REQUIRE(sp.t->space_advance > 0);
  f32 base_space = sp.t->space_advance;

  // Negative letter_spacing pushing space_advance <= 0 must not move pen x backwards.
  const f32 negative_spacings[] = {-(base_space + 1.0f), -base_space, -(base_space + 10.0f)};
  for (f32 ls : negative_spacings) {
    TextParams p = ref;
    p.letter_spacing = ls;
    Layout tab("a\tb", p);
    Layout ab("ab", p);
    text_layout(tab.t, -1);
    text_layout(ab.t, -1);
    EXPECT(tab.t->space_advance <= 0);
    REQUIRE_EQ(tab.t->glyphs.len, 3u);
    REQUIRE_EQ(tab.t->lines.len, 1u);
    REQUIRE_EQ(ab.t->lines.len, 1u);
    EXPECT(tab.t->glyphs[1].flags & GlyphTab);
    EXPECT(tab.t->glyphs[1].advance >= 0);
    EXPECT(text_caret_rect(tab.t, {2}).x0 >= text_caret_rect(tab.t, {1}).x0);
    EXPECT_NEAR(text_max_content(tab.t), text_max_content(ab.t), 1e-3);
    EXPECT_NEAR(tab.t->lines[0].width, ab.t->lines[0].width, 1e-3);
  }

  // Barely positive stop with negative letter_spacing must keep tab advance positive and consistent.
  {
    TextParams p = ref;
    p.letter_spacing = -(base_space - 0.05f);
    Layout tab("a\tb", p);
    text_layout(tab.t, -1);
    EXPECT(tab.t->space_advance > 0);
    REQUIRE_EQ(tab.t->glyphs.len, 3u);
    REQUIRE_EQ(tab.t->lines.len, 1u);
    EXPECT(tab.t->glyphs[1].advance > 0);
    EXPECT(text_caret_rect(tab.t, {2}).x0 > text_caret_rect(tab.t, {1}).x0);
    EXPECT_NEAR(text_caret_rect(tab.t, {3}).x0, tab.t->lines[0].width, 1e-3);
  }
}

// ---------------------------------------------------------------------------------------------
// Against Chromium (Edge on Windows, tools/edge_text_measure.py): advances, intrinsic widths, line
// boxes and line breaks of the same strings, fonts and sizes.

#if IW_OS_WINDOWS
TextParams edge_params(u8 family, u16 weight, bool italic, f32 size) {
  TextParams p = params(size);
  p.family = (ui::FontFamily)family;
  p.weight = weight;
  p.italic = italic;
  return p;
}

TEST(browser_advance_widths) {
  u32 n = 0, bad = 0;
  f64 worst = 0;
  for (const EdgeWidth& e : kEdgeWidths) {
    TextParams p = edge_params(e.family, e.weight, e.italic, e.size);
    p.letter_spacing = e.letter_spacing;
    p.transform = (ui::TextTransform)e.transform;
    p.white_space = ui::WhiteSpace::Pre;
    f64 w = width_of(e.text, p);
    // Canvas widths are unrounded; span widths (transforms) are snapped up to 1/64 px.
    f64 err = e.transform ? fabs(ceil(w * 64 - 1e-3) / 64 - e.width) : fabs(w - e.width);
    f64 tolerance = e.transform ? 1.0 / 64 : 0.01;
    worst = max(worst, err);
    n++;
    if (err > tolerance) {
      bad++;
      if (bad <= 10)
        test::fail(__FILE__, __LINE__, "%s %u%s %g px ls %g tr %u \"%.*s\": %.4f, Edge %.4f",
                   e.family == 0 ? "sans" : e.family == 1 ? "serif" : "mono", e.weight, e.italic ? " italic" : "",
                   (f64)e.size, (f64)e.letter_spacing, e.transform, (int)e.text.len(), e.text.ptr, w, e.width);
    }
  }
  if (verbose()) printf("  %u widths against Edge: %u off, worst error %.4f px\n", n, bad, worst);
}

TEST(browser_intrinsic_widths) {
  u32 bad = 0;
  for (const EdgeIntrinsic& e : kEdgeIntrinsic) {
    Layout l(e.text, edge_params(e.family, 400, false, e.size));
    f64 mn = ceil(text_min_content(l.t) * 64 - 1e-3) / 64, mx = ceil(text_max_content(l.t) * 64 - 1e-3) / 64;
    if (fabs(mn - e.min_content) > 1.0 / 64 || fabs(mx - e.max_content) > 1.0 / 64) {
      bad++;
      test::fail(__FILE__, __LINE__, "family %u %g px \"%.20s...\": min %.4f max %.4f, Edge %.4f %.4f", e.family,
                 (f64)e.size, e.text.ptr, mn, mx, e.min_content, e.max_content);
    }
  }
  (void)bad;
}

TEST(browser_line_boxes) {
  // At device scale factors 1, 1.25, 1.5 and 2: Chromium rounds the font metrics in device px.
  u32 bad = 0;
  for (const EdgeBox& e : kEdgeBoxes) {
    f32 lh = e.line_height == 0 ? 0 : e.line_height < 5 ? e.line_height * e.size : e.line_height;
    TextParams p = edge_params(e.family, 400, false, e.size);
    p.line_height = lh;
    p.scale = e.dsf;
    Layout l("Hxg", p);
    text_layout(l.t, -1);
    f64 h = text_size(l.t).y, b = text_first_baseline(l.t), tolerance = 1.0 / 64 / e.dsf + 1e-4;
    if (fabs(h - e.height) > tolerance || fabs(b - e.baseline) > tolerance) {
      bad++;
      if (bad <= 10)
        test::fail(__FILE__, __LINE__, "dsf %g family %u %g px line-height %g: height %.4f baseline %.4f, Edge %.4f %.4f",
                   (f64)e.dsf, e.family, (f64)e.size, (f64)e.line_height, h, b, e.height, e.baseline);
    }
  }
  if (verbose()) printf("  %u line boxes against Edge: %u off\n", (u32)IW_COUNT(kEdgeBoxes), bad);
}

// Decorations against Edge's screenshots: the rows of underlines, overlines and line-throughs
// relative to the baseline at device scale factors 1 and 2, with auto, explicit and from-font
// thickness and underline offsets.
TEST(browser_decorations) {
  GlyphAtlas atlas;
  atlas_init(&atlas, 256);
  gpu::DrawList dl;
  u32 bad = 0;
  for (const EdgeDecoration& e : kEdgeDecorations) {
    TextParams p = edge_params(e.family, 400, false, e.size);
    p.scale = e.dsf;
    Layout l("\xC2\xA0\xC2\xA0\xC2\xA0\xC2\xA0\xC2\xA0", p);  // no-break spaces: no ink
    text_layout(l.t, -1);
    TextDraw d = {.scale = (f32)e.dsf, .decorations = e.line};
    d.decoration_thickness = e.thickness < 0 ? kFromFont : e.thickness;
    d.underline_offset = e.offset < 0 ? kFromFont : e.offset;
    dl.reset();
    text_draw(l.t, &dl, &atlas, 1, d);
    f32 baseline = roundf(text_first_baseline(l.t) * e.dsf);
    i32 top = 0;
    u32 rows = 0, rects = 0;
    for (const gpu::Quad& q : dl.quads) {
      if (q.kind != gpu::QuadRect) continue;
      top = (i32)(q.y0 - baseline);
      rows = (u32)(q.y1 - q.y0);
      rects++;
    }
    if (rects != 1 || top != e.top || rows != e.rows) {
      bad++;
      if (bad <= 10)
        test::fail(__FILE__, __LINE__, "dsf %u family %u %g px line %u thickness %g offset %g: rows %d+%u, Edge %d+%u",
                   e.dsf, e.family, (f64)e.size, e.line, (f64)e.thickness, (f64)e.offset, top, rows, e.top, e.rows);
    }
  }
  if (verbose()) printf("  %u decorations against Edge: %u off\n", (u32)IW_COUNT(kEdgeDecorations), bad);
  atlas_destroy(&atlas);
}

TEST(browser_line_breaks) {
  for (const EdgeWrap& e : kEdgeWraps) {
    TextParams p = edge_params(e.family, 400, false, e.size);
    p.line_height = 1.5f * e.size;
    Layout l(e.text, p);
    text_layout(l.t, e.width);
    String got = line_texts(l.t);
    EXPECTF(got.str() == e.lines, "family %u %g px at %g px:\n    got:  %s\n    edge: %.*s", e.family, (f64)e.size,
            (f64)e.width, got.c_str(), (int)e.lines.len(), e.lines.ptr);
    EXPECT_NEAR(text_size(l.t).y, e.height, 1.0 / 64);
  }
}

// Grayscale antialiasing: the coverage of the same text drawn in black, gray and white, against
// Chromium's (which corrects coverage per text luminance). Hinting makes DirectWrite's small sizes
// differ, so they get more room.
TEST(browser_grayscale_ink) {
  GlyphAtlas atlas;
  atlas_init(&atlas, 1024);
  gpu::DrawList dl;
  static u8 canvas[900 * 80];
  f64 worst = 0;
  for (const EdgeInk& e : kEdgeInk) {
    TextParams p = params(e.size);
    p.white_space = ui::WhiteSpace::Pre;
    Layout l(kEdgeInkText, p);
    text_layout(l.t, -1);
    dl.reset();
    Color color = rgb(e.color);
    text_draw(l.t, &dl, &atlas, 1, {.origin = {10, 50 - text_first_baseline(l.t)}, .color = color});
    memset(canvas, 0, sizeof canvas);
    for (const gpu::Quad& q : dl.quads) {
      for (i32 y = 0; y < q.v1 - q.v0; y++) {
        for (i32 x = 0; x < q.u1 - q.u0; x++) {
          i32 cx = (i32)q.x0 + x, cy = (i32)q.y0 + y;
          if (cx < 0 || cy < 0 || cx >= 900 || cy >= 80) continue;
          u32 v = canvas[cy * 900 + cx] + atlas.pixels[(usize)(q.v0 + y) * (usize)atlas.size + q.u0 + x];
          canvas[cy * 900 + cx] = (u8)min(v, 255u);
        }
      }
    }
    f64 ink = 0;
    for (u8 v : canvas) ink += v / 255.0;
    f64 ratio = ink / e.ink, tolerance = e.size >= 14 ? 0.04 : 0.12;
    worst = max(worst, fabs(ratio - 1));
    EXPECTF(fabs(ratio - 1) <= tolerance, "#%06x %g px: ink %.1f, Edge %.1f (%.3f)", e.color, (f64)e.size, ink, e.ink,
            ratio);
  }
  if (verbose()) printf("  grayscale ink against Edge: worst %.1f%% off\n", worst * 100);
  atlas_destroy(&atlas);
}
#endif

// ---------------------------------------------------------------------------------------------
// Benchmarks: numbers print with -v (release builds give the meaningful ones). They also check that
// the steady state keeps its buffers (no heap traffic per frame).

constexpr u32 kBenchReps = IW_DEBUG ? 1 : 20;
constexpr u32 kBenchRuns = IW_DEBUG ? 1 : 9;
volatile f64 bench_sink;  // results land here so that the timed calls are not optimized out

// Best over the runs of the time of one call of f (each run averages reps calls), microseconds. The
// minimum filters out other processes competing for the machine.
template <typename F>
f64 bench_us(u32 reps, F&& f) {
  f64 best = 1e300;
  for (u32 r = 0; r < kBenchRuns; r++) {
    u64 t0 = time_ns();
    for (u32 i = 0; i < reps; i++) f();
    best = min(best, (f64)(time_ns() - t0) * 1e-3 / reps);
  }
  return best;
}

// Deterministic English-like text: words of 1 to 10 letters, some commas, about 6 bytes per word.
String bench_words(u32 words) {
  static const char* const kWords[] = {
      "the",   "quick", "brown",  "fox",      "jumps", "over",    "lazy",   "dog",   "inkwell",    "renders",
      "every", "glyph", "with",   "care",     "while", "layout",  "wraps",  "lines", "at",         "word",
      "and",   "keeps", "carets", "stable",   "edits", "of",      "rich",   "text",  "documents",  "in",
      "real",  "time",  "a",      "paragraph", "fits", "between", "margins", "on",   "screen",     "Kerning"};
  String s;
  u32 seed = 12345;
  for (u32 i = 0; i < words; i++) {
    seed = seed * 1664525u + 1013904223u;
    if (i) s.append(' ');
    s.append(cstr(kWords[(seed >> 16) % IW_COUNT(kWords)]));
    if ((seed >> 8) % 13 == 0) s.append(',');
  }
  s.append('.');
  return s;
}

TEST(bench_label_layout) {
  Str label = "Preferences: editor font, line spacing, spell checking, autosave and keyboard shortcuts (all synced)";
  REQUIRE_EQ(label.len(), 100);
  TextParams p = params(14, 20);
  {
    Layout warm(label, p);  // font caches warm, as after the first frame
    text_layout(warm.t, 320);
  }
  f64 cold = bench_us(kBenchReps * 10, [&] {
    TextLayout* t = text_layout_new();
    text_layout_set(t, label, p);
    text_layout(t, 320);
    text_layout_free(t);
  });
  Layout l(label, p);
  text_layout(l.t, 320);
  const TextLine* lines = l.t->lines.data;
  f64 cached = bench_us(kBenchReps * 500, [&] {
    bench_sink = text_layout_set(l.t, label, p);
    text_layout(l.t, 320);
    bench_sink = text_size(l.t).y;
  });
  f32 w = 300;
  f64 rewrap = bench_us(kBenchReps * 100, [&] {
    w = w == 300 ? 200 : 300;
    text_layout(l.t, w);
    bench_sink = text_size(l.t).y;
  });
  f64 measure = bench_us(kBenchReps * 500, [&] {
    bench_sink = text_min_content(l.t) + text_max_content(l.t) + text_height(l.t, 200);
  });
  EXPECT_EQ(l.t->shapes, 1);
  EXPECT(l.t->lines.data == lines);  // relayout reuses the line buffer
  if (verbose())
    printf("  100-char label: cold %.2f us (new, shape, wrap, free), cached %.3f us, rewrap %.2f us, measure cached "
           "%.3f us; %zu bytes\n",
           cold, cached, rewrap, measure, text_layout_bytes(l.t));
}

TEST(bench_paragraph_wrap) {
  String text = bench_words(10000);
  TextParams p = params(16, 24);
  Layout l(text.str(), p);
  u32 reps = IW_DEBUG ? 1 : 3;
  f64 shape = bench_us(reps, [&] {
    text_layout_set(l.t, "", p);
    text_layout_set(l.t, text.str(), p);
    bench_sink = text_max_content(l.t);  // shaping, segments, intrinsic widths
  });
  f32 w = 600;
  f64 wrap = bench_us(reps * 4, [&] {
    w = w == 600 ? 601 : 600;
    text_layout(l.t, w);
    bench_sink = text_size(l.t).y;
  });
  const TextLine* lines = l.t->lines.data;
  f32 widths[3] = {500, 510, 520};
  u32 wi = 0;
  f64 height = bench_us(reps * 4, [&] { bench_sink = text_height(l.t, widths[wi++ % 3]); });  // no cache hits
  u32 n = l.t->lines.len;
  f32 y = 0;
  f64 hit = bench_us(kBenchReps * 50, [&] {
    y = y > (f32)n * 24 ? 0 : y + 397;
    Caret c = text_hit(l.t, {300, y});
    bench_sink = text_caret_rect(l.t, c).y0 + c.index;
  });
  EXPECT(l.t->lines.data == lines);
  EXPECT(n > 500);
  if (verbose())
    printf("  10k-word paragraph (%zu bytes, %u lines at 600 px): shape %.2f ms (%.0f ns/word), wrap %.3f ms, height "
           "for a new width %.3f ms, hit test + caret %.3f us; %zu bytes\n",
           text.len(), n, shape * 1e-3, shape * 1e3 / 10000, wrap * 1e-3, height * 1e-3, hit, text_layout_bytes(l.t));
}

TEST(bench_glyph_emission) {
  String text = bench_words(205);
  Layout l(text.str(), params(14, 20));
  text_layout(l.t, 760);
  GlyphAtlas atlas;
  atlas_init(&atlas, 1024);
  gpu::DrawList dl;
  TextDraw d = {.origin = {8, 8}, .scale = 1.5f, .color = rgba(0x202020ff)};
  u64 t0 = time_ns();
  dl.reset();
  text_draw(l.t, &dl, &atlas, 1, d);
  f64 first = ms_since(t0);
  u32 quads = dl.quads.len, rasterized = atlas.rasterized;
  const gpu::Quad* buf = dl.quads.data;
  f64 us = bench_us(kBenchReps * 10, [&] {
    dl.reset();
    text_draw(l.t, &dl, &atlas, 1, d);
  });
  EXPECT(quads >= 1000 && quads < 1100);
  EXPECT(dl.quads.data == buf && dl.quads.len == quads);
  EXPECT_EQ(atlas.rasterized, rasterized);
  if (verbose())
    printf("  %u glyph quads: %.2f us (%.1f ns/glyph); first draw %.2f ms rasterizing %u glyphs; atlas %u px, %zu "
           "bytes\n",
           quads, us, us * 1e3 / quads, first, rasterized, atlas.size, (usize)atlas.size * (usize)atlas.size);
  atlas_destroy(&atlas);
}

TEST(bench_font_load) {
  u64 t0 = time_ns();
  FontCollection* c = fonts_create_system();
  f64 create = ms_since(t0);
  // The first label of a fresh collection: discovery, loading the face, cold shaping caches.
  t0 = time_ns();
  TextLayout* label = text_layout_new(c);
  text_layout_set(label, "Open recent", params(14));
  text_layout(label, -1);
  f64 first_label = ms_since(t0);
  EXPECT(text_max_content(label) > 0);
  text_layout_free(label);
  struct Row {
    const char* name;
    FontStyle style;
  };
  const Row rows[] = {{"sans bold", {Generic::Sans, 700, false}},
                      {"sans italic", {Generic::Sans, 400, true}},
                      {"serif", {Generic::Serif, 400, false}},
                      {"mono", {Generic::Mono, 400, false}}};
  String report;
  for (const Row& r : rows) {
    t0 = time_ns();
    FaceRef f = fonts_match(c, r.style);
    f64 ms = ms_since(t0);
    EXPECT(f.font != nullptr);
    report.appendf(" %s %.2f,", r.name, ms);
  }
  FontStyle regular = {Generic::Sans, 400, false};
  FaceRef sans = fonts_match(c, regular);
  const u32 fallbacks[] = {0x4E2D, 0x2713, 0x1F600};  // CJK, check mark, emoji
  for (u32 cp : fallbacks) {
    t0 = time_ns();
    fonts_fallback(c, regular, sans, cp);
    report.appendf(" U+%04X %.2f,", cp, ms_since(t0));
  }
  f64 hit = bench_us(kBenchReps * 100, [&] { EXPECT(fonts_match(c, regular) == sans); });
  FontStats st = fonts_stats(c);
  if (verbose())
    printf("  fonts: create %.3f ms; first label %.2f ms; first match ms:%s cached match %.1f ns; %u faces loaded "
           "(%.2f ms parsing, %.2f ms discovery), %.1f MB mapped\n",
           create, first_label, report.c_str(), hit * 1e3, st.faces_loaded, st.load_ms, st.discover_ms,
           (f64)st.mapped_bytes / (1 << 20));
  fonts_destroy(c);
}

}  // namespace iw::test_text_layout
