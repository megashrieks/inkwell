// text runs with font fields: bold, italic, kRunBolder, family roles, subscript and superscript
// shaped per span inside one layout. Advances, line breaks, carets, hit testing, selection, bidi,
// ellipsis and fallback follow the run faces; colors and lines never reshape. Checks are relations
// between layouts (and the faces fonts_match picks), so they hold with every platform's fonts.
#include "test.h"
#include "text/positioned_glyph_cache.h"
#include "text/text_block.h"
#include "text/text_layout.h"

#include <stdio.h>

namespace iw::test_text_runs {

using namespace text;

// A layout over the system fonts with runs, laid out unwrapped.
struct RunLayout {
  TextLayout* t;
  explicit RunLayout(Str s, Slice<const ColorRun> runs = {}, TextParams p = {}, u32 run_base = 0) {
    t = text_layout_new();
    text_layout_set(t, s, p, runs, run_base);
    text_layout(t, -1);
  }
  ~RunLayout() { text_layout_free(t); }
  RunLayout(const RunLayout&) = delete;
};

FaceRef face(Generic family, u16 weight = 400, bool italic = false) {
  return fonts_match(fonts_system(), {family, weight, italic});
}
FaceRef glyph_face(const TextLayout* t, u32 g) { return t->faces[t->glyphs[g].face]; }
u32 glyph_src(const TextLayout* t, u32 g) { return t->chars[t->glyphs[g].ch].src; }
f32 caret_x(const TextLayout* t, u32 i, bool upstream = false) { return text_caret_rect(t, {i, upstream}).x0; }
// A bold face: a heavier file, or synthetic emboldening of a lighter one.
bool is_bold(FaceRef f) { return f.font && (f.font->weight >= 600 || (f.synth & SynthBold)); }
// Synthetic bold keeps advances: widths only change with a real bold face.
bool real_bold() {
  FaceRef b = face(Generic::Sans, 700);
  return b.font && !(b.synth & SynthBold);
}

TEST(text_runs_bold_widens_advance) {
  const ColorRun runs[] = {{.from = 1, .to = 4, .weight = 700}};
  RunLayout plain("Hello"), bold("Hello", {runs, 1});
  FaceRef regular = face(Generic::Sans), heavy = face(Generic::Sans, 700);
  REQUIRE_EQ(bold.t->glyphs.len, 5u);
  for (u32 g = 0; g < bold.t->glyphs.len; g++) {
    u32 src = glyph_src(bold.t, g);
    EXPECTF(glyph_face(bold.t, g) == (src >= 1 && src < 4 ? heavy : regular), "glyph %u", g);
  }
  EXPECT_NEAR(caret_x(bold.t, 1), caret_x(plain.t, 1), 0.25f);  // "H" stays regular
  if (real_bold()) {
    EXPECT(text_max_content(bold.t) > text_max_content(plain.t) + 0.5f);
    EXPECT(caret_x(bold.t, 3) > caret_x(plain.t, 3) + 0.25f);  // after the first "l"
  }
  if (test::verbose())
    printf("  Hello: %.2f px plain, %.2f px with bold ell; caret at 3: %.2f, %.2f px\n", text_max_content(plain.t),
           text_max_content(bold.t), caret_x(plain.t, 3), caret_x(bold.t, 3));
}

// Break opportunities come from the characters: bold moves where a line fills up, never where it may
// break.
TEST(text_runs_bold_wraps_at_same_opportunity) {
  Str s = "Old deadline";
  const ColorRun all[] = {{.from = 0, .to = 12, .weight = 700}};
  RunLayout plain(s), bold(s, {all, 1});
  EXPECT(glyph_face(bold.t, 0) == face(Generic::Sans, 700));
  auto second_line = [](const TextLayout* t) { return t->lines.len > 1 ? t->chars[t->lines[1].char_start].src : 0u; };
  if (real_bold()) {
    f32 a = text_max_content(plain.t), b = text_max_content(bold.t);
    REQUIRE(b > a + 1);
    f32 w = (a + b) / 2;
    text_layout(plain.t, w);
    text_layout(bold.t, w);
    EXPECT_EQ(plain.t->lines.len, 1u);
    EXPECT_EQ(bold.t->lines.len, 2u);
    EXPECT_EQ(second_line(bold.t), 4u);
    EXPECT_NEAR(text_height(bold.t, w), 2 * bold.t->line_height, 1e-3);
  }
  f32 narrow = text_min_content(bold.t) + 1;
  text_layout(plain.t, narrow);
  text_layout(bold.t, narrow);
  EXPECT_EQ(plain.t->lines.len, 2u);
  EXPECT_EQ(bold.t->lines.len, 2u);
  EXPECT_EQ(second_line(plain.t), 4u);
  EXPECT_EQ(second_line(bold.t), 4u);
}

// A word half regular, half bold stays one unbreakable piece.
TEST(text_runs_half_bold_word_is_one_segment) {
  const ColorRun runs[] = {{.from = 4, .to = 8, .weight = 700}};
  RunLayout plain("deadline"), half("deadline", {runs, 1});
  FaceRef regular = face(Generic::Sans), heavy = face(Generic::Sans, 700);
  for (u32 g = 0; g < half.t->glyphs.len; g++)
    EXPECTF(glyph_face(half.t, g) == (glyph_src(half.t, g) >= 4 ? heavy : regular), "glyph %u", g);
  EXPECT_EQ(half.t->segments.len, 1u);
  EXPECT_NEAR(text_min_content(half.t), text_max_content(half.t), 1e-3);
  if (real_bold()) EXPECT(text_min_content(half.t) > text_min_content(plain.t) + 0.25f);
}

// "a**b**c": the caret between a and b stays, the one after b moves; hits and the selection follow
// the bold b.
TEST(text_runs_caret_hit_selection_across_edge) {
  const ColorRun runs[] = {{.from = 1, .to = 2, .weight = 700}};
  RunLayout plain("abc"), l("abc", {runs, 1});
  REQUIRE_EQ(l.t->glyphs.len, 3u);
  EXPECT(glyph_face(l.t, 1) == face(Generic::Sans, 700));
  EXPECT(glyph_face(l.t, 0) == face(Generic::Sans) && glyph_face(l.t, 2) == face(Generic::Sans));
  f32 x1 = caret_x(l.t, 1), x2 = caret_x(l.t, 2);
  EXPECT_NEAR(x1, caret_x(plain.t, 1), 0.25f);
  if (real_bold()) EXPECT(x2 > caret_x(plain.t, 2) + 0.1f);
  f32 mid = (x1 + x2) / 2, y = l.t->lines[0].baseline - 2;
  EXPECT_EQ(text_hit(l.t, {mid - 0.3f, y}).index, 1u);
  EXPECT_EQ(text_hit(l.t, {mid + 0.3f, y}).index, 2u);
  Array<Rect> rects;
  text_selection_rects(l.t, 1, 2, &rects);
  REQUIRE_EQ(rects.len, 1u);
  EXPECT_NEAR(rects[0].x0, x1, 0.01f);
  EXPECT_NEAR(rects[0].x1, x2, 0.01f);
  if (test::verbose()) printf("  abc with bold b: caret 1 at %.2f px, caret 2 at %.2f px (plain %.2f)\n", x1, x2, caret_x(plain.t, 2));
}

// Ligatures and kerning stay inside one font: a font change separates them, a color change does not.
TEST(text_runs_no_ligature_across_font_change) {
  const ColorRun bold[] = {{.from = 2, .to = 6, .weight = 700}};
  const ColorRun red[] = {{.from = 2, .to = 6, .light = rgb(0xFF0000)}};
  RunLayout plain("office"), split("office", {bold, 1}), colored("office", {red, 1});
  const TextLayout* t = split.t;
  for (u32 g = 0; g < t->glyphs.len; g++) {
    u32 first = t->glyphs[g].ch, end = g + 1 < t->glyphs.len ? t->glyphs[g + 1].ch : t->chars.len;
    EXPECTF(!(first < 2 && end > 2), "glyph %u covers characters %u..%u", g, first, end);
  }
  EXPECT(glyph_face(t, t->glyphs.len - 1) == face(Generic::Sans, 700));
  REQUIRE_EQ(colored.t->glyphs.len, plain.t->glyphs.len);
  for (u32 g = 0; g < plain.t->glyphs.len; g++) EXPECT_EQ(colored.t->glyphs[g].id, plain.t->glyphs[g].id);
  // A keeps its own advance before a bold V (no kerning pair across the change).
  const ColorRun v[] = {{.from = 1, .to = 2, .weight = 700}};
  RunLayout a("A"), av("AV"), av_bold("AV", {v, 1});
  f32 own = a.t->glyphs[0].advance;
  EXPECT_NEAR(av_bold.t->glyphs[0].advance, own, 0.01f);
  if (test::verbose())
    printf("  office: %u glyphs plain, %u with bold fice; A advance %.2f alone, %.2f before V, %.2f before bold V\n",
           plain.t->glyphs.len, t->glyphs.len, own, av.t->glyphs[0].advance, av_bold.t->glyphs[0].advance);
}

// A right to left word inside (and partly inside) a bold run keeps its levels and visual order.
TEST(text_runs_rtl_word_in_bold_run) {
  Str s = "say \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D now";  // the Hebrew word is bytes [4, 12)
  const ColorRun word[] = {{.from = 4, .to = 12, .weight = 700}};
  RunLayout l(s, {word, 1});
  u32 hebrew = 0;
  f32 width = 0;
  for (u32 g = 0; g < l.t->glyphs.len; g++) {
    u32 src = glyph_src(l.t, g);
    bool in = src >= 4 && src < 12;
    EXPECTF(is_bold(glyph_face(l.t, g)) == in, "glyph %u at byte %u", g, src);
    if (!in) continue;
    hebrew++;
    width += l.t->glyphs[g].advance;
    EXPECTF(text_level(l.t, l.t->glyphs[g].ch) & 1, "glyph %u at byte %u", g, src);
  }
  EXPECT(hebrew >= 4);
  Array<Rect> rects;
  text_selection_rects(l.t, 4, 12, &rects);
  REQUIRE_EQ(rects.len, 1u);
  EXPECT_NEAR(rects[0].w(), width, 0.01f);
  // Bold on the two middle letters: three spans in one right to left run, still drawn right to left.
  const ColorRun middle[] = {{.from = 6, .to = 10, .weight = 700}};
  RunLayout m(s, {middle, 1});
  for (u32 g = 0; g < m.t->glyphs.len; g++) {
    u32 src = glyph_src(m.t, g);
    EXPECTF(is_bold(glyph_face(m.t, g)) == (src >= 6 && src < 10), "glyph %u at byte %u", g, src);
  }
  f32 x[5] = {caret_x(m.t, 4), caret_x(m.t, 6), caret_x(m.t, 8), caret_x(m.t, 10), caret_x(m.t, 12, true)};
  for (u32 i = 0; i + 1 < 5; i++) EXPECTF(x[i + 1] < x[i], "caret %u at %.2f px, caret %u at %.2f px", 4 + 2 * i, x[i], 6 + 2 * i, x[i + 1]);
  rects.clear();
  text_selection_rects(m.t, 4, 12, &rects);
  EXPECT_EQ(rects.len, 1u);
}

// An ellipsis cuts into a bold run: the visible glyphs keep the run face, the ellipsis keeps the
// element's.
TEST(text_runs_ellipsis_cuts_bold_run) {
  const ColorRun runs[] = {{.from = 4, .to = 12, .weight = 700}};
  TextParams p;
  p.white_space = ui::WhiteSpace::NoWrap;
  p.overflow = ui::TextOverflow::Ellipsis;
  RunLayout l("Old deadline moved", {runs, 1}, p), dots("\xE2\x80\xA6");
  f32 w = caret_x(l.t, 8) + text_max_content(dots.t) + 0.5f;
  text_layout(l.t, w);
  REQUIRE_EQ(l.t->lines.len, 1u);
  const TextLine& line = l.t->lines[0];
  REQUIRE(line.ellipsis_at != 0xFFFFFFFF);
  EXPECT(line.width <= w + 0.01f);
  REQUIRE(line.ellipsis_at < l.t->glyphs.len);
  EXPECT_EQ(glyph_src(l.t, line.ellipsis_at), 8u);  // "Old dead" stays
  for (u32 g = 0; g < line.ellipsis_at; g++)
    EXPECTF(is_bold(glyph_face(l.t, g)) == (glyph_src(l.t, g) >= 4), "glyph %u", g);
  REQUIRE(l.t->ellipsis_count > 0);
  EXPECT_EQ(l.t->ellipsis[0].face, 0);
  EXPECT(l.t->faces[0] == face(Generic::Sans));
}

// Characters a mono face lacks, in the order tried: CJK first, then scripts that a host without a
// CJK font may still have outside its mono face.
struct CodeProbe {
  u32 cp[2];
  const char* script;
};
constexpr CodeProbe kCodeProbes[] = {
    {{0x65E5, 0x672C}, "CJK"}, {{0x05E9, 0x05DC}, "Hebrew"}, {{0x0E01, 0x0E02}, "Thai"}, {{0x0915, 0x0916}, "Devanagari"}};

// "printf " and the first probe pair that the mono face of c lacks and the mono style's fallback has,
// all in a code run: the Latin keeps the mono face and its one advance, each probe character takes
// the mono style's fallback face. Returns the probe used, or -1 with each pair's state in why.
i32 check_code_run_fallback(FontCollection* c, String* why) {
  const FontStyle code = {Generic::Mono, 400, false};
  FaceRef mono = fonts_match(c, code);
  if (!mono.font) {
    why->append("no mono face");
    return -1;
  }
  String mono_name;
  font_family_name(*mono.font, &mono_name);
  why->appendf("mono face %s", mono_name.c_str());
  i32 used = -1;
  for (u32 i = 0; i < IW_COUNT(kCodeProbes) && used < 0; i++) {
    used = (i32)i;
    for (u32 cp : kCodeProbes[i].cp) {
      bool in_mono = font_glyph(*mono.font, cp) != 0;
      FaceRef fb = in_mono ? mono : fonts_fallback(c, code, mono, cp);
      if (!in_mono && fb.font && fb.font != mono.font && font_glyph(*fb.font, cp)) continue;
      why->appendf(", %s U+%04X %s", kCodeProbes[i].script, cp, in_mono ? "is in the mono face" : "has no fallback face");
      used = -1;
      break;
    }
  }
  if (used < 0) return -1;
  const CodeProbe& probe = kCodeProbes[used];
  char s[16] = "printf ";
  u32 n = 7;
  for (u32 cp : probe.cp) n += utf8_encode(cp, s + n);
  const ColorRun run[] = {{.from = 0, .to = n, .family = RunFamily::Mono}};
  TextLayout* t = text_layout_new(c);
  text_layout_set(t, Str(s, n), TextParams{}, {run, 1});
  text_layout(t, -1);
  u32 probes = 0;
  for (u32 g = 0; g < t->glyphs.len; g++) {
    const Glyph& gl = t->glyphs[g];
    u32 cp = t->chars[gl.ch].cp;
    if (glyph_src(t, g) < 7) {
      EXPECTF(glyph_face(t, g) == mono, "%s glyph %u", probe.script, g);
      EXPECT_NEAR(gl.advance, t->glyphs[0].advance, 0.01f);
      continue;
    }
    probes++;
    EXPECTF(gl.id != 0, "%s glyph %u, U+%04X", probe.script, g, cp);
    EXPECTF(glyph_face(t, g).font != mono.font, "%s glyph %u, U+%04X", probe.script, g, cp);
    EXPECTF(glyph_face(t, g) == fonts_fallback(c, code, mono, cp), "%s glyph %u, U+%04X", probe.script, g, cp);
    if (test::verbose()) {
      String name;
      font_family_name(*glyph_face(t, g).font, &name);
      printf("  %s U+%04X: glyph %u, advance %.2f px, from %s\n", probe.script, cp, gl.id, gl.advance, name.c_str());
    }
  }
  EXPECT_EQ(probes, 2u);
  if (test::verbose())
    printf("  printf in %s: advance %.2f px each, %u bytes, %u glyphs\n", mono_name.c_str(), t->glyphs[0].advance, n,
           t->glyphs.len);
  text_layout_free(t);
  return used;
}

// A code run falls back like code text does: the characters its mono face lacks come from the mono
// style's fallback, glyph by glyph, and the Latin keeps the mono face with one advance.
TEST(text_runs_fallback_inside_code_run) {
  String why;
  i32 used = check_code_run_fallback(fonts_system(), &why);
#if IW_OS_WINDOWS
  // Windows has CJK fallback families (Microsoft YaHei first): the CJK pair runs.
  EXPECTF(used == 0, "probe %d, %s", used, why.c_str());
  // A host without a CJK font, from this host's mono and sans faces alone: Hebrew from the sans face.
  FaceRef mono = face(Generic::Mono), sans = face(Generic::Sans);
  REQUIRE(mono.font && sans.font);
  FontCollection* c = fonts_create();
  bool added = fonts_add(c, Generic::Mono, false, {}, mono.font->data, mono.font->size) &&
               fonts_add(c, Generic::Sans, false, {}, sans.font->data, sans.font->size);
  EXPECT(added);
  why.clear();
  if (added) EXPECTF(check_code_run_fallback(c, &why) == 1, "%s", why.c_str());
  fonts_destroy(c);
#else
  // A host without a font for any probe outside its mono face has nothing to fall back to.
  if (used < 0) {
    String msg;
    msg.appendf("no probe character falls back from this host's mono face: %s", why.c_str());
    return test::skip(msg.c_str());
  }
#endif
}

// Text that starts with code keeps the element's face first: line metrics, the space advance and
// the ellipsis read it.
TEST(text_runs_face0_stays_element_face) {
  const ColorRun code[] = {{.from = 0, .to = 6, .family = RunFamily::Mono}};
  RunLayout plain("printf is"), l("printf is", {code, 1});
  FaceRef sans = face(Generic::Sans), mono = face(Generic::Mono);
  REQUIRE(l.t->faces.len > 0);
  EXPECT(l.t->faces[0] == sans);
  for (u32 g = 0; g < l.t->glyphs.len; g++)
    EXPECTF(glyph_face(l.t, g) == (glyph_src(l.t, g) < 6 ? mono : sans), "glyph %u", g);
  EXPECT_EQ(l.t->ascent, plain.t->ascent);
  EXPECT_EQ(l.t->descent, plain.t->descent);
  EXPECT_EQ(l.t->line_height, plain.t->line_height);
  EXPECT_EQ(l.t->space_advance, plain.t->space_advance);
  EXPECT_EQ(text_size(l.t).y, text_size(plain.t).y);
}

// kRunBolder is CSS bolder of the element's weight.
TEST(text_runs_bolder_steps_from_element_weight) {
  const ColorRun runs[] = {{.from = 0, .to = 4, .weight = kRunBolder}};
  struct Case {
    u16 element, bolder;
  };
  const Case cases[] = {{300, 400}, {400, 700}, {600, 900}, {700, 900}, {900, 900}};
  for (const Case& c : cases) {
    TextParams p;
    p.weight = c.element;
    RunLayout l("Bold text", {runs, 1}, p);
    EXPECTF(glyph_face(l.t, 0) == face(Generic::Sans, c.bolder), "element weight %u", c.element);
    EXPECTF(glyph_face(l.t, l.t->glyphs.len - 1) == face(Generic::Sans, c.element), "element weight %u", c.element);
    EXPECTF(l.t->faces[0] == face(Generic::Sans, c.element), "element weight %u", c.element);
  }
}

// Italic and family roles resolve like the element's style does: the run's fields over the
// element's.
TEST(text_runs_italic_and_family_faces) {
  Str s = "serif italic sans mono";
  const ColorRun runs[] = {
      {.from = 6, .to = 12, .italic = 1},
      {.from = 13, .to = 17, .family = RunFamily::Sans},
      {.from = 18, .to = 22, .family = RunFamily::Mono, .weight = 700},
  };
  TextParams p;
  p.family = ui::FontFamily::Serif;
  RunLayout l(s, {runs, 3}, p);
  for (u32 g = 0; g < l.t->glyphs.len; g++) {
    u32 src = glyph_src(l.t, g);
    FaceRef want = src >= 6 && src < 12    ? face(Generic::Serif, 400, true)
                   : src >= 13 && src < 17 ? face(Generic::Sans)
                   : src >= 18             ? face(Generic::Mono, 700)
                                           : face(Generic::Serif);
    EXPECTF(glyph_face(l.t, g) == want, "glyph %u at byte %u", g, src);
  }
}

// The layout keeps only the font fields of its runs: colors and lines never reshape it.
TEST(text_runs_set_compares_font_fields) {
  TextParams p;
  TextLayout* t = text_layout_new();
  ColorRun runs[2] = {{.from = 0, .to = 4, .light = rgb(0xFF0000), .weight = 700}};
  EXPECT(text_layout_set(t, "Save", p, {runs, 1}));
  text_max_content(t);
  EXPECT_EQ(t->shapes, 1u);
  runs[0].light = rgb(0x0000FF);
  runs[0].underline = 1;
  EXPECT(!text_layout_set(t, "Save", p, {runs, 1}));
  runs[0] = {.from = 0, .to = 2, .light = rgb(0x00FF00), .weight = 700};  // split by color: same font
  runs[1] = {.from = 2, .to = 4, .weight = 700};
  EXPECT(!text_layout_set(t, "Save", p, {runs, 2}));
  text_max_content(t);
  EXPECT_EQ(t->shapes, 1u);
  runs[1].weight = 400;
  EXPECT(text_layout_set(t, "Save", p, {runs, 2}));
  text_max_content(t);
  EXPECT_EQ(t->shapes, 2u);
  EXPECT(text_layout_set(t, "Save", p));  // no runs: shaped again in the element's font
  text_max_content(t);
  EXPECT_EQ(t->shapes, 3u);
  EXPECT(glyph_face(t, 0) == face(Generic::Sans));
  text_layout_free(t);
}

// Run offsets are relative to run_base (a paragraph inside a larger text); runs outside the text
// are clipped.
TEST(text_runs_relative_to_run_base) {
  const ColorRun runs[] = {
      {.from = 2, .to = 8, .weight = 700},     // ends before the text
      {.from = 11, .to = 12, .weight = 700},   // "b"
      {.from = 12, .to = 40, .italic = 1},     // "c" and past the end
  };
  RunLayout l("abc", {runs, 3}, {}, 10);
  REQUIRE_EQ(l.t->glyphs.len, 3u);
  EXPECT(glyph_face(l.t, 0) == face(Generic::Sans));
  EXPECT(glyph_face(l.t, 1) == face(Generic::Sans, 700));
  EXPECT(glyph_face(l.t, 2) == face(Generic::Sans, 400, true));
}

// Color-only runs shape like no runs: no span in a run style, the same glyphs, no extra bytes.
TEST(text_runs_color_only_costs_nothing) {
  const ColorRun color[] = {{.from = 0, .to = 5, .light = rgb(0xFF0000), .oblique = 1, .underline = 1, .strike = 1}};
  const ColorRun bold[] = {{.from = 1, .to = 4, .weight = 700}};
  u64 spans = text_work().font_spans;
  RunLayout plain("Hello"), colored("Hello", {color, 1});
  EXPECT_EQ(text_work().font_spans, spans);
  REQUIRE_EQ(colored.t->glyphs.len, plain.t->glyphs.len);
  for (u32 g = 0; g < plain.t->glyphs.len; g++) {
    EXPECT_EQ(colored.t->glyphs[g].id, plain.t->glyphs[g].id);
    EXPECT_EQ(colored.t->glyphs[g].advance, plain.t->glyphs[g].advance);
  }
  EXPECT_EQ(text_layout_bytes(colored.t), text_layout_bytes(plain.t));
  RunLayout b("Hello", {bold, 1});
  EXPECT_EQ(text_work().font_spans, spans + 1);  // "ell"; "H" and "o" shape in the element's font
  EXPECT(text_layout_bytes(b.t) > text_layout_bytes(plain.t));
}

// The quads a layout draws (at the origin and scale 1 unless d says otherwise): the first ones, and
// the rects (underlines, strikes and decorations) in draw order. Copies: the next draw reuses the list.
struct DrawFixture {
  GlyphAtlas atlas;
  gpu::DrawList dl;
  gpu::Quad quads[4];
  Array<gpu::Quad> rects;
  DrawFixture() { atlas_init(&atlas, 512, 1024); }
  ~DrawFixture() { atlas_destroy(&atlas); }
  u32 draw(const TextLayout* t, const TextDraw& d = {}) {
    dl.reset();
    EXPECT(text_draw(t, &dl, &atlas, 7, d));
    u32 n = min(dl.quads.len, (u32)IW_COUNT(quads));
    for (u32 i = 0; i < n; i++) quads[i] = dl.quads[i];
    rects.clear();
    for (const gpu::Quad& q : dl.quads)
      if (q.kind == gpu::QuadRect) rects.push(q);
    return dl.quads.len;
  }
};

// The 2 in H2O: shaped smaller and drawn lower, inside the element's line box. Size and shift come
// from the element face (its subscript fields when plausible), so the caret after the 2 moves left.
TEST(text_runs_subscript_shrinks_and_lowers) {
  const ColorRun runs[] = {{.from = 1, .to = 2, .position = RunPosition::Sub}};
  RunLayout plain("H2O"), sub("H2O", {runs, 1});
  REQUIRE_EQ(sub.t->glyphs.len, 3u);
  FaceRef element = face(Generic::Sans), two = glyph_face(sub.t, 1);
  EXPECT(two.font == element.font && two.synth == element.synth && two.position == (u8)RunPosition::Sub);
  EXPECT(glyph_face(sub.t, 0) == element && glyph_face(sub.t, 2) == element);
  const Font& f = *element.font;
  const Glyph &p2 = plain.t->glyphs[1], &s2 = sub.t->glyphs[1];
  EXPECT_EQ(s2.id, p2.id);
  f32 ratio = s2.advance / ((f32)font_advance(f, s2.id) * 16 / f.upem), down = s2.offset_y() - p2.offset_y();
  EXPECT(ratio >= 0.45f && ratio <= 0.95f);
  EXPECT(down >= 0.05f * 16 && down <= 0.6f * 16);
  if (f.subscript_size >= f.upem / 2 && f.subscript_size <= f.upem * 9 / 10 && f.subscript_offset > 0 &&
      f.subscript_offset <= f.upem * 6 / 10) {
    EXPECT_NEAR(ratio, (f32)f.subscript_size / f.upem, 0.01f);
    EXPECT_NEAR(down, 16.0f * f.subscript_offset / f.upem, 0.05f);
  }
  EXPECT(sub.t->line_height == plain.t->line_height && sub.t->ascent == plain.t->ascent &&
         sub.t->descent == plain.t->descent);
  EXPECT_NEAR(caret_x(sub.t, 1), caret_x(plain.t, 1), 1e-3);
  EXPECT(caret_x(sub.t, 2) < caret_x(plain.t, 2) - 1);
  DrawFixture fx;
  REQUIRE_EQ(fx.draw(plain.t), 3u);
  gpu::Quad h = fx.quads[0], q2 = fx.quads[1];
  REQUIRE_EQ(fx.draw(sub.t), 3u);
  gpu::Quad s = fx.quads[1];
  EXPECT(s.y1 - s.y0 < q2.y1 - q2.y0 - 1);  // smaller
  EXPECT(s.y1 >= q2.y1 + 1);                // lower
  EXPECT(fx.quads[0].y0 == h.y0 && fx.quads[0].y1 == h.y1);
  // Painted on consecutive frames, the positioned cache records the 2 at its size and replays it
  // without an atlas lookup.
  for (int i = 0; i < 2; i++) {
    atlas_begin_frame(&fx.atlas);
    fx.draw(sub.t);
  }
  REQUIRE(ui::positioned_cache(sub.t));
  u32 lookups = fx.atlas.lookups;
  atlas_begin_frame(&fx.atlas);
  REQUIRE_EQ(fx.draw(sub.t), 3u);
  EXPECT_EQ(fx.atlas.lookups, lookups);
  EXPECT(fx.quads[1].x0 == s.x0 && fx.quads[1].y0 == s.y0 && fx.quads[1].x1 == s.x1 && fx.quads[1].y1 == s.y1);
  if (test::verbose())
    printf("  H2O: the 2 advances %.2f px (plain %.2f), %.2f px down; caret 2 at %.2f px (plain %.2f)\n", s2.advance,
           p2.advance, down, caret_x(sub.t, 2), caret_x(plain.t, 2));
}

// x squared at line height 24: the 2 draws higher, still inside the line box, which the selection
// covers; the caret keeps the line's metrics.
TEST(text_runs_superscript_stays_in_line) {
  const ColorRun runs[] = {{.from = 1, .to = 2, .position = RunPosition::Super}};
  TextParams p;
  p.line_height = 24;
  RunLayout plain("x2", {}, p), sup("x2", {runs, 1}, p);
  REQUIRE_EQ(sup.t->glyphs.len, 2u);
  EXPECT_EQ((u32)glyph_face(sup.t, 1).position, (u32)RunPosition::Super);
  f32 up = sup.t->glyphs[1].offset_y() - plain.t->glyphs[1].offset_y();
  EXPECT(up <= -0.05f * 16 && up >= -0.6f * 16);
  EXPECT(sup.t->line_height == 24 && sup.t->lines[0].top == plain.t->lines[0].top &&
         sup.t->lines[0].baseline == plain.t->lines[0].baseline);
  DrawFixture fx;
  REQUIRE_EQ(fx.draw(plain.t), 2u);
  gpu::Quad q2 = fx.quads[1];
  REQUIRE_EQ(fx.draw(sup.t), 2u);
  gpu::Quad s = fx.quads[1];
  EXPECT(s.y1 <= q2.y1 - 1 && s.y1 - s.y0 < q2.y1 - q2.y0 - 1);
  EXPECT(s.y0 >= sup.t->lines[0].top && s.y1 <= sup.t->lines[0].top + 24);
  Array<Rect> rects;
  text_selection_rects(sup.t, 1, 2, &rects);
  REQUIRE_EQ(rects.len, 1u);
  EXPECT(rects[0].y0 <= s.y0 && rects[0].y1 >= s.y1);
  EXPECT_NEAR(rects[0].x1 - rects[0].x0, sup.t->glyphs[1].advance, 0.01f);
  Rect c = text_caret_rect(sup.t, {2, true}), plain_c = text_caret_rect(plain.t, {2, true});
  EXPECT(c.y0 == plain_c.y0 && c.y1 == plain_c.y1);
  if (test::verbose())
    printf("  x2: the 2 advances %.2f px (plain %.2f), %.2f px up; quad rows %.0f..%.0f (plain %.0f..%.0f)\n",
           sup.t->glyphs[1].advance, plain.t->glyphs[1].advance, -up, s.y0, s.y1, q2.y0, q2.y1);
}

// The device px edge of a line drawn from logical x at scale 1.
f32 line_edge(f32 x) { return floorf(x + 0.5f); }

// A run's underline and strike cover the rows and columns of the element's underline and
// line-through on the same face and size: auto and from-font thickness and offset, scales 1 and 2.
TEST(text_runs_lines_match_element_decorations) {
  const ColorRun under[] = {{.from = 0, .to = 11, .underline = 1}};
  const ColorRun strike[] = {{.from = 0, .to = 11, .strike = 1}};
  struct Case {
    const ColorRun* run;
    u8 element;
    const char* name;
  } cases[] = {{under, (u8)ui::DecorationUnderline, "underline"}, {strike, (u8)ui::DecorationLineThrough, "strike"}};
  DrawFixture fx;
  for (u32 scale = 1; scale <= 2; scale++)
    for (u32 from_font = 0; from_font < 2; from_font++) {
      TextParams p;
      p.scale = (f32)scale;
      RunLayout l("Hello world", {}, p);
      TextDraw d = {.scale = (f32)scale};
      if (from_font) d.decoration_thickness = d.underline_offset = kFromFont;
      for (const Case& c : cases) {
        TextDraw element = d, run = d;
        element.decorations = c.element;
        run.color_runs = {c.run, 1};
        fx.draw(l.t, element);
        REQUIRE_EQ(fx.rects.len, 1u);
        gpu::Quad want = fx.rects[0];
        fx.draw(l.t, run);
        REQUIRE_EQ(fx.rects.len, 1u);
        gpu::Quad got = fx.rects[0];
        EXPECTF(got.y0 == want.y0 && got.y1 == want.y1 && got.x0 == want.x0 && got.x1 == want.x1,
                "%s at scale %u%s: run %.0f,%.0f..%.0f,%.0f, element %.0f,%.0f..%.0f,%.0f", c.name, scale,
                from_font ? " from font" : "", got.x0, got.y0, got.x1, got.y1, want.x0, want.y0, want.x1, want.y1);
        if (test::verbose())
          printf("  %s at scale %u%s: rows %.0f..%.0f, columns %.0f..%.0f (the element's: rows %.0f..%.0f)\n", c.name,
                 scale, from_font ? " from font" : "", got.y0, got.y1, got.x0, got.x1, want.y0, want.y1);
      }
    }
}

// A link underline running into a code span stays one straight line at the element face's
// position, though the mono face has an underline position of its own.
TEST(text_runs_underline_continuous_into_code) {
  const ColorRun runs[] = {{.from = 0, .to = 4, .underline = 1},
                           {.from = 4, .to = 10, .underline = 1, .family = RunFamily::Mono},
                           {.from = 10, .to = 14, .underline = 1}};
  RunLayout l("see printf now", {runs, 3});
  FaceRef mono = face(Generic::Mono);
  REQUIRE(mono.font);
  REQUIRE_EQ(l.t->glyphs.len, 14u);
  EXPECT(glyph_face(l.t, 4) == mono && glyph_face(l.t, 0) == face(Generic::Sans));
  DrawFixture fx;
  fx.draw(l.t, {.decorations = (u8)ui::DecorationUnderline});
  REQUIRE_EQ(fx.rects.len, 1u);
  gpu::Quad element = fx.rects[0];
  fx.draw(l.t, {.color_runs = {runs, 3}});
  REQUIRE_EQ(fx.rects.len, 1u);
  gpu::Quad u = fx.rects[0];
  EXPECT(u.y0 == element.y0 && u.y1 == element.y1);
  EXPECT_EQ(u.x0, line_edge(caret_x(l.t, 0)));
  EXPECT_EQ(u.x1, line_edge(caret_x(l.t, 14)));
  if (test::verbose())
    printf("  see printf now: one underline, rows %.0f..%.0f, columns %.0f..%.0f; the mono face's own underline "
           "top would be %.2f px below the baseline\n",
           u.y0, u.y1, u.x0, u.x1, -(f32)mono.font->underline_position * 16 / mono.font->upem);
}

// A line takes its run's color (dark in dark mode, faded by the run opacity); a run without one
// takes the element's decoration color, else its text color. Selection recolors glyphs, not lines.
// Touching runs of two colors draw two lines that meet.
TEST(text_runs_line_color_follows_run) {
  const Color gray = rgb(0x808080), red = rgb(0xFF0000), green = rgb(0x00FF00), blue = rgb(0x0000FF);
  const ColorRun runs[] = {{.from = 0, .to = 5, .light = red, .dark = green, .underline = 1},
                           {.from = 6, .to = 11, .strike = 1}};
  RunLayout l("Hello world");
  DrawFixture fx;
  auto check = [&](TextDraw d, Color first, Color second, const char* name) {
    d.color = gray;
    d.color_runs = {runs, 2};
    fx.draw(l.t, d);
    REQUIRE_EQ(fx.rects.len, 2u);
    EXPECTF(fx.rects[0].color == first && fx.rects[1].color == second, "%s: %02x%02x%02x%02x and %02x%02x%02x%02x",
            name, fx.rects[0].color.r, fx.rects[0].color.g, fx.rects[0].color.b, fx.rects[0].color.a,
            fx.rects[1].color.r, fx.rects[1].color.g, fx.rects[1].color.b, fx.rects[1].color.a);
  };
  check({}, red, gray, "light");
  check({.decoration_color = blue}, red, blue, "decoration color");
  check({.dark_runs = true}, green, gray, "dark");
  Color faded = red;
  faded.a = 128;
  check({.run_opacity = 0.5f}, faded, gray, "half opacity");
  const TextSpan selected = {0, 11, rgb(0xFFFFFF)};
  check({.spans = {&selected, 1}}, red, gray, "selected");
  for (const gpu::Quad& q : fx.dl.quads)
    if (q.kind == gpu::QuadGlyph) EXPECT(q.color == rgb(0xFFFFFF));
  const ColorRun touching[] = {{.from = 0, .to = 5, .light = red, .underline = 1},
                               {.from = 5, .to = 11, .light = blue, .underline = 1}};
  fx.draw(l.t, {.color_runs = {touching, 2}});
  REQUIRE_EQ(fx.rects.len, 2u);
  EXPECT(fx.rects[0].color == red && fx.rects[1].color == blue);
  EXPECT_EQ(fx.rects[0].x1, fx.rects[1].x0);
  EXPECT_EQ(fx.rects[0].x1, line_edge(caret_x(l.t, 5)));
}

// An underlined right to left word draws one line under the whole word, and an underline over
// left to right and right to left text one line under all of it.
TEST(text_runs_underline_rtl_word_is_one_rect) {
  Str s = "say \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D now";  // the Hebrew word is bytes [4, 12)
  const ColorRun word[] = {{.from = 4, .to = 12, .underline = 1}};
  const ColorRun all[] = {{.from = 0, .to = 16, .underline = 1}};
  RunLayout l(s);
  Array<Rect> sel;
  text_selection_rects(l.t, 4, 12, &sel);
  REQUIRE_EQ(sel.len, 1u);
  DrawFixture fx;
  fx.draw(l.t, {.color_runs = {word, 1}});
  REQUIRE_EQ(fx.rects.len, 1u);
  EXPECT_EQ(fx.rects[0].x0, line_edge(sel[0].x0));
  EXPECT_EQ(fx.rects[0].x1, line_edge(sel[0].x1));
  fx.draw(l.t, {.decorations = (u8)ui::DecorationUnderline});
  REQUIRE_EQ(fx.rects.len, 1u);
  gpu::Quad element = fx.rects[0];
  fx.draw(l.t, {.color_runs = {all, 1}});
  REQUIRE_EQ(fx.rects.len, 1u);
  EXPECT(fx.rects[0].x0 == element.x0 && fx.rects[0].x1 == element.x1 && fx.rects[0].y0 == element.y0);
}

// Lines end where the ellipsis starts: it belongs to no run.
TEST(text_runs_lines_stop_at_ellipsis) {
  const ColorRun runs[] = {{.from = 0, .to = 18, .underline = 1}};
  TextParams p;
  p.white_space = ui::WhiteSpace::NoWrap;
  p.overflow = ui::TextOverflow::Ellipsis;
  RunLayout l("Old deadline moved", {}, p), dots("\xE2\x80\xA6");
  f32 cut = caret_x(l.t, 8);
  text_layout(l.t, cut + text_max_content(dots.t) + 0.5f);
  REQUIRE_EQ(l.t->lines.len, 1u);
  REQUIRE(l.t->lines[0].ellipsis_at < l.t->glyphs.len);
  REQUIRE_EQ(glyph_src(l.t, l.t->lines[0].ellipsis_at), 8u);  // "Old dead" stays
  DrawFixture fx;
  fx.draw(l.t, {.color_runs = {runs, 1}});
  REQUIRE_EQ(fx.rects.len, 1u);
  EXPECT_EQ(fx.rects[0].x0, line_edge(l.t->lines[0].x));
  EXPECT_EQ(fx.rects[0].x1, line_edge(cut));
}

// Lines skip the hanging space at a wrap on lines with right to left text too. At its max content
// width - 1 a text wraps before its last word: line 0 of "shalom olam" (the Hebrew words, a right to
// left paragraph) ends in the space after shalom, hanging left of it, and line 0 of "say shalom now"
// (a left to right paragraph) in the space after shalom, hanging right of it. A run underline over
// every byte draws the element underline's rects, and a run over the wrap space alone draws none.
TEST(text_runs_lines_skip_hanging_spaces_bidi) {
  struct Case {
    const char* name;
    Str text;
    u32 space;  // the wrap space's byte
    Direction direction;
  } cases[] = {
      {"shalom olam, rtl", "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D", 8, Direction::Rtl},
      {"say shalom now, ltr", "say \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D now", 12, Direction::Ltr},
  };
  DrawFixture fx;
  for (const Case& c : cases) {
    TextParams p;
    p.direction = c.direction;
    RunLayout l(c.text, {}, p);
    text_layout(l.t, text_max_content(l.t) - 1);
    REQUIRE_EQ(l.t->lines.len, 2u);
    const TextLine& line = l.t->lines[0];
    REQUIRE(line.run_end > line.run_start);  // drawn by its visual runs
    REQUIRE(line.glyph_end == line.content_end + 1 && glyph_src(l.t, line.content_end) == c.space);
    const ColorRun all[] = {{.from = 0, .to = (u32)c.text.len(), .underline = 1}};
    const ColorRun space[] = {{.from = c.space, .to = c.space + 1, .underline = 1}};
    fx.draw(l.t, {.decorations = (u8)ui::DecorationUnderline});
    REQUIRE_EQ(fx.rects.len, 2u);  // a line each
    const gpu::Quad element[2] = {fx.rects[0], fx.rects[1]};
    fx.draw(l.t, {.color_runs = {all, 1}});
    REQUIRE_EQ(fx.rects.len, 2u);
    for (u32 i = 0; i < 2; i++) {
      const gpu::Quad &got = fx.rects[i], &want = element[i];
      EXPECTF(got.x0 == want.x0 && got.x1 == want.x1 && got.y0 == want.y0 && got.y1 == want.y1,
              "%s, line %u: the run underline %.0f..%.0f, the element's %.0f..%.0f", c.name, i, got.x0, got.x1, want.x0, want.x1);
    }
    fx.draw(l.t, {.color_runs = {space, 1}});
    EXPECTF(fx.rects.len == 0, "%s: the wrap space alone draws %u rect(s), the first %.0f..%.0f", c.name, fx.rects.len,
            fx.rects.len ? fx.rects[0].x0 : 0.0f, fx.rects.len ? fx.rects[0].x1 : 0.0f);
    if (test::verbose())
      printf("  %s: line 0 underlined over %.0f..%.0f, line 1 over %.0f..%.0f\n", c.name, element[0].x0, element[0].x1,
             element[1].x0, element[1].x1);
  }
}

// A text block gives each paragraph the runs over it, offsets from the paragraph's start. An edit
// above a bold paragraph moves its runs but shapes only the paragraph it touches.
TEST(text_block_font_runs_per_paragraph) {
  Str text = "first\nsecond\nbold third", typed = "fXirst\nsecond\nbold third";
  TextParams p;
  p.white_space = ui::WhiteSpace::PreWrap;
  TextBlock b;
  text_block_init(&b);
  // Code from "st" over the line feed to "sec"; "bold" bold.
  ColorRun runs[] = {{.from = 3, .to = 9, .family = RunFamily::Mono}, {.from = 13, .to = 17, .weight = 700}};
  text_block_set(&b, text, p, {runs, 2});
  REQUIRE_EQ(b.paras.len, 3u);
  FaceRef sans = face(Generic::Sans), mono = face(Generic::Mono), heavy = face(Generic::Sans, 700);
  // Paragraph i: bytes [from, to) in face in, the rest in the element's.
  auto check = [&](u32 i, u32 from, u32 to, FaceRef in) {
    const TextLayout* t = b.paras[i].layout;
    for (u32 g = 0; g < t->glyphs.len; g++) {
      u32 src = glyph_src(t, g);
      EXPECTF(glyph_face(t, g) == (src >= from && src < to ? in : sans), "paragraph %u glyph %u at byte %u", i, g, src);
    }
  };
  check(0, 3, 5, mono);
  check(1, 0, 3, mono);
  check(2, 0, 4, heavy);
  u32 shapes[3];
  for (u32 i = 0; i < 3; i++) shapes[i] = b.paras[i].layout->shapes;
  EXPECT(!text_block_set(&b, text, p, {runs, 2}));
  // "X" typed after "f" moves every run by a byte; the paragraphs below keep their shaping.
  for (ColorRun& r : runs) r.from++, r.to++;
  text_block_replace(&b, 1, 1, typed, 1, {runs, 2});
  check(0, 4, 6, mono);
  check(1, 0, 3, mono);
  check(2, 0, 4, heavy);
  EXPECT_EQ(b.paras[0].layout->shapes, shapes[0] + 1);
  EXPECT_EQ(b.paras[1].layout->shapes, shapes[1]);
  EXPECT_EQ(b.paras[2].layout->shapes, shapes[2]);
  // Bold over the whole third paragraph shapes it alone.
  runs[1].to = 24;
  EXPECT(text_block_set(&b, typed, p, {runs, 2}));
  check(2, 0, 10, heavy);
  EXPECT_EQ(b.paras[0].layout->shapes, shapes[0] + 1);
  EXPECT_EQ(b.paras[1].layout->shapes, shapes[1]);
  EXPECT_EQ(b.paras[2].layout->shapes, shapes[2] + 1);
  // Typing in a paragraph without font runs still splices.
  ColorRun bold_only[] = {{.from = 14, .to = 24, .weight = 700}};
  text_block_set(&b, typed, p, {bold_only, 1});
  u32 splices = b.splices, second = b.paras[1].layout->shapes;
  bold_only[0].from++, bold_only[0].to++;
  text_block_replace(&b, 10, 10, "fXirst\nsecYond\nbold third", 1, {bold_only, 1});
  EXPECT_EQ(b.splices, splices + 1);
  EXPECT_EQ(b.paras[1].layout->shapes, second);
  check(2, 0, 10, heavy);
  // Without runs, every paragraph shapes in the element's font.
  text_block_set(&b, "fXirst\nsecYond\nbold third", p);
  for (u32 i = 0; i < 3; i++) check(i, 0, 0, sans);
  text_block_free(&b);
}

}  // namespace iw::test_text_runs
