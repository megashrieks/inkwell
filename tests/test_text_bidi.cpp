// Bidirectional text: the Unicode conformance tests of UAX #9 (BidiTest.txt and BidiCharacterTest.txt
// of UCD 16.0.0, every case, in the compact form of tools/gen_bidi_tests.py: tests/data/*.zlib), and
// bidi text layout (levels, visual order, mirroring, carets, selections, hit testing).
#include "test.h"
#include "codec/inflate.h"
#include "text/bidi.h"
#include "text/native_shape_internal.h"
#include "text/text_layout.h"

#include <stdlib.h>

#include <stdio.h>

namespace iw::test_text_bidi {

using namespace text;

// The text of a zlib file written by tools/gen_bidi_tests.py.
bool read_zlib(const char* path, Array<u8>* out) {
  Array<u8> file;
  if (!file_read(cstr(path), &file)) return false;
  return codec::zlib_inflate(Slice<const u8>(file.data, file.len), out, 64u << 20) == codec::InflateError::None;
}

struct Lines {
  Str s;
  usize at = 0;
  bool next(Str* out) {
    if (at >= s.len()) return false;
    usize end = at;
    while (end < s.len() && s[end] != '\n') end++;
    *out = sub(s, at, end - at);
    at = end + 1;
    return true;
  }
};

// A cursor over one line of the compact files.
struct Cursor {
  Str s;
  usize at = 0;
  bool done() const { return at >= s.len(); }
  char peek() const { return at < s.len() ? s[at] : 0; }
  bool eat(char c) {
    if (peek() != c) return false;
    at++;
    return true;
  }
  u32 number(u32 base = 10) {
    u32 v = 0;
    for (; at < s.len(); at++) {
      char c = s[at];
      u32 d = c >= '0' && c <= '9' ? (u32)(c - '0') : c >= 'A' && c <= 'F' ? (u32)(c - 'A' + 10) : 99;
      if (d >= base) break;
      v = v * base + d;
    }
    return v;
  }
};

constexpr u32 kMaxCase = 256;

// Expected levels (kBidiRemoved for "x") and visual order of a case.
struct Expected {
  u8 levels[kMaxCase];
  u32 nlevels = 0;
  u32 order[kMaxCase];
  u32 norder = 0;
};

// "@Levels:" and "@Reorder:" values of BidiTest: numbers or x, separated by spaces or tabs.
void parse_list(Str s, u8* levels, u32* order, u32* n) {
  *n = 0;
  Cursor c = {s};
  while (!c.done() && *n < kMaxCase) {
    char ch = c.peek();
    if (ch == ' ' || ch == '\t') {
      c.at++;
    } else if (ch == 'x' && levels) {
      c.at++;
      levels[(*n)++] = kBidiRemoved;
    } else {
      u32 v = c.number();
      if (levels) levels[*n] = (u8)v;
      else order[*n] = v;
      (*n)++;
    }
  }
}

const char* class_name(BidiClass c) {
  static const char* const kNames[] = {"L",  "R",  "AL", "EN",  "ES",  "ET",  "AN",  "CS",  "NSM", "BN",  "B",  "S",
                                       "WS", "ON", "LRE", "LRO", "RLE", "RLO", "PDF", "LRI", "RLI", "FSI", "PDI"};
  return kNames[(u8)c];
}

// Runs one case: levels after L1 for the whole text as one line, and the visual order.
bool check_case(const BidiClass* cls, const BidiBracket* brackets, u32 n, u8 para, const Expected& e,
                u8* para_out = nullptr) {
  u8 levels[kMaxCase];
  u32 order[kMaxCase];
  u8 p = bidi_resolve(cls, brackets, n, para, levels);
  if (para_out) *para_out = p;
  bidi_line_levels(cls, 0, n, p, levels);
  if (e.nlevels != n) return false;
  for (u32 i = 0; i < n; i++)
    if (levels[i] != e.levels[i]) return false;
  u32 shown = bidi_reorder(levels, n, order);
  if (shown != e.norder) return false;
  for (u32 i = 0; i < shown; i++)
    if (order[i] != e.order[i]) return false;
  return true;
}

TEST(bidi_conformance_BidiTest) {
  Array<u8> text;
  REQUIRE(read_zlib("tests/data/bidi_test.zlib", &text));
  Lines lines = {Str((const char*)text.data, text.len)};
  Expected e;
  BidiClass cls[kMaxCase];
  u32 n = 0, rows = 0, cases = 0, failed = 0;
  Str line;
  while (lines.next(&line)) {
    if (!line.len() || line[0] == '#') continue;
    if (starts_with(line, "@Levels:")) {
      parse_list(sub(line, 8), e.levels, nullptr, &e.nlevels);
      continue;
    }
    if (starts_with(line, "@Reorder:")) {
      parse_list(sub(line, 9), nullptr, e.order, &e.norder);
      continue;
    }
    // "<p> <classes> <bits>": the first p classes of the previous case, then one letter per class.
    Cursor c = {line};
    u32 keep = c.number();
    REQUIRE(keep <= n && c.eat(' '));
    n = keep;
    for (; c.peek() >= 'a' && c.peek() < 'a' + 23; c.at++) {
      REQUIRE(n < kMaxCase);
      cls[n++] = (BidiClass)(c.peek() - 'a');
    }
    REQUIRE(c.eat(' '));
    u32 bits = c.number();
    REQUIRE(c.done() && bits && bits < 8);
    rows++;
    const u8 paras[3] = {kBidiAuto, 0, 1};
    for (u32 b = 0; b < 3; b++) {
      if (!(bits & (1u << b))) continue;
      cases++;
      if (check_case(cls, nullptr, n, paras[b], e)) continue;
      if (++failed > 10) continue;
      String s;
      for (u32 i = 0; i < n; i++) s.appendf("%s%s", i ? " " : "", class_name(cls[i]));
      test::fail(__FILE__, __LINE__, "BidiTest: %s, paragraph %s", s.c_str(), b == 0 ? "auto" : b == 1 ? "LTR" : "RTL");
    }
  }
  EXPECT_EQ(failed, 0u);
  EXPECT_EQ(rows, 490846u);
  EXPECT(cases > 700000);
  if (test::verbose())
    printf("  BidiTest: %u lines, %u cases, %u failed\n", rows, cases, failed);
}

TEST(bidi_conformance_BidiCharacterTest) {
  Array<u8> text;
  REQUIRE(read_zlib("tests/data/bidi_character_test.zlib", &text));
  Lines lines = {Str((const char*)text.data, text.len)};
  u32 cps[kMaxCase];
  u32 n = 0, cases = 0, failed = 0;
  Str line;
  while (lines.next(&line)) {
    if (!line.len() || line[0] == '#') continue;
    // "<p> <code points>;<dir><level>;<levels>;<order>"
    Cursor c = {line};
    u32 keep = c.number();
    REQUIRE(keep <= n && c.eat(' '));
    n = keep;
    while (!c.eat(';')) {
      REQUIRE(!c.done() && n < kMaxCase);
      if (c.eat(' ')) continue;
      cps[n++] = c.number(16);
    }
    u32 dir = c.number(), resolved = 0;
    REQUIRE(dir <= 22);
    resolved = dir % 10;
    dir /= 10;
    REQUIRE(c.eat(';'));
    Expected e;
    e.nlevels = n;
    for (u32 i = 0; i < n; i++, c.at++) {
      char ch = c.peek();
      REQUIRE(ch == 'x' || (ch >= '0' && ch <= '9'));
      e.levels[i] = ch == 'x' ? kBidiRemoved : (u8)(ch - '0');
    }
    REQUIRE(c.eat(';'));
    while (!c.done()) {
      u32 a = c.number(), b = c.eat('-') ? c.number() : a;
      for (u32 v = a;; v = a < b ? v + 1 : v - 1) {
        REQUIRE(e.norder < kMaxCase);
        e.order[e.norder++] = v;
        if (v == b) break;
      }
      c.eat(' ');
    }
    BidiClass cls[kMaxCase];
    BidiBracket br[kMaxCase];
    for (u32 i = 0; i < n; i++) {
      cls[i] = char_bidi_class(cps[i]);
      br[i] = char_bracket(cps[i]);
    }
    u8 para = dir == 2 ? kBidiAuto : (u8)dir, got = 0;
    cases++;
    if (check_case(cls, br, n, para, e, &got) && got == resolved) continue;
    if (++failed > 10) continue;
    String s;
    for (u32 i = 0; i < n; i++) s.appendf("%s%04X", i ? " " : "", cps[i]);
    test::fail(__FILE__, __LINE__, "BidiCharacterTest: %s, paragraph %u", s.c_str(), dir);
  }
  EXPECT_EQ(failed, 0u);
  EXPECT_EQ(cases, 91707u);
  if (test::verbose()) printf("  BidiCharacterTest: %u cases, %u failed\n", cases, failed);
}

TEST(bidi_properties) {
  EXPECT(char_bidi_class('a') == BidiClass::L);
  EXPECT(char_bidi_class(0x05D0) == BidiClass::R);   // Hebrew alef
  EXPECT(char_bidi_class(0x0627) == BidiClass::AL);  // Arabic alef
  EXPECT(char_bidi_class(0x0661) == BidiClass::AN);  // Arabic-Indic one
  EXPECT(char_bidi_class('1') == BidiClass::EN);
  EXPECT(char_bidi_class(0x2067) == BidiClass::RLI);
  EXPECT(char_bidi_class(0x0590) == BidiClass::R);   // unassigned in the Hebrew block: R by default
  EXPECT(char_bidi_class(0x1F600) == BidiClass::ON);
  EXPECT_EQ(char_mirror('('), (u32)')');
  EXPECT_EQ(char_mirror(0x226E), 0x226Fu);  // not less-than
  EXPECT_EQ(char_mirror('a'), 0u);
  BidiBracket open = char_bracket('['), close = char_bracket(']');
  EXPECT(open.type == 1 && close.type == 2 && open.key == close.key);
  EXPECT_EQ(char_bracket(0x2329).key, char_bracket(0x3009).key);  // canonical equivalents pair up
}

// ---------------------------------------------------------------------------------------------
// Bidi text layout. Hebrew letters are two bytes each: "\xD7\x90" alef, "\xD7\x91" bet, "\xD7\x92"
// gimel.

using test_text_layout::Layout;

TextParams dir_params(Direction d, ui::TextAlign align = ui::TextAlign::Start) {
  TextParams p;
  p.direction = d;
  p.align = align;
  return p;
}

f32 caret_x(TextLayout* t, u32 index, bool upstream = false) { return text_caret_rect(t, {index, upstream}).x0; }

// "abc " 0-3, alef 4, bet 6, gimel 8, " def" 10-13.
constexpr Str kMixed = "abc \xD7\x90\xD7\x91\xD7\x92 def";

TEST(bidi_layout_runs) {
  Layout l(kMixed);
  text_layout(l.t, -1);
  TextLayout* t = l.t;
  REQUIRE_EQ(t->lines.len, 1u);
  EXPECT_EQ(t->para_level, 0);
  REQUIRE(t->bidi != nullptr);
  EXPECT_EQ(text_level(t, 0), 0);
  EXPECT_EQ(text_level(t, 4), 1);  // alef
  const TextLine& line = t->lines[0];
  REQUIRE_EQ(line.run_end - line.run_start, 3u);
  const TextRun& hebrew = text_visual_run(t, line, line.run_start + 1);
  EXPECT_EQ(hebrew.level, 1);
  EXPECT_EQ(hebrew.glyph_end - hebrew.glyph_start, 3u);
  EXPECT(text_visual_run(t, line, line.run_start).x < hebrew.x && hebrew.x < text_visual_run(t, line, line.run_start + 2).x);
  // The Hebrew run reads right to left: alef's leading edge is its right edge, gimel's trailing
  // edge its left edge, and the sides of the run carry two offsets each (affinity picks one).
  f32 run_left = hebrew.x, run_right = hebrew.x + hebrew.width;
  EXPECT_NEAR(caret_x(t, 4), run_right, 0.01);       // before alef
  EXPECT_NEAR(caret_x(t, 4, true), run_left, 0.01);  // after the space
  EXPECT_NEAR(caret_x(t, 10, true), run_left, 0.01); // after gimel
  EXPECT_NEAR(caret_x(t, 10), run_right, 0.01);      // before " def"
  EXPECT(caret_x(t, 6) < caret_x(t, 4) && caret_x(t, 8) < caret_x(t, 6));
  // Left to right text keeps the fast path: no levels, no runs.
  Layout plain("abc def");
  text_layout(plain.t, -1);
  EXPECT(plain.t->bidi == nullptr);
}

// Left to right paragraphs (Latin, Greek, Cyrillic, Devanagari, CJK: nothing right to left) never run
// the bidi algorithm or allocate its levels and runs: not when laid out, wrapped, hit tested, nor
// spliced. One right to left letter switches it on; removing it switches it off again.
TEST(bidi_layout_left_to_right_fast_path) {
  constexpr Str kLtr = "Hello \xCE\xB1\xCE\xB2\xCE\xB3 \xD0\xB4\xD0\xB0 \xE0\xA4\x95\xE0\xA4\xBF \xE4\xB8\xAD\xE6\x96\x87 (1, 2) [x] 3.5%";
  u64 before = text_work().bidi;
  Layout l(kLtr);
  TextLayout* t = l.t;
  text_layout(t, -1);
  text_layout(t, 60);
  text_hit(t, {30, 5});
  text_caret_rect(t, {3, false});
  TextParams p;
  EXPECT(text_layout_splice(t, 5, 5, "Hello, \xCE\xB1\xCE\xB2\xCE\xB3 \xD0\xB4\xD0\xB0 \xE0\xA4\x95\xE0\xA4\xBF \xE4\xB8\xAD\xE6\x96\x87 (1, 2) [x] 3.5%", p));
  text_layout(t, 80);
  EXPECT(t->bidi == nullptr);
  EXPECT_EQ(t->para_level, 0);
  EXPECT_EQ(text_work().bidi, before);
  // One Hebrew letter: the text is bidirectional.
  constexpr Str kWithAlef = "Hello, \xD7\x90\xCE\xB1\xCE\xB2\xCE\xB3 \xD0\xB4\xD0\xB0 \xE0\xA4\x95\xE0\xA4\xBF \xE4\xB8\xAD\xE6\x96\x87 (1, 2) [x] 3.5%";
  text_layout_splice(t, 7, 7, kWithAlef, p);
  text_layout(t, 80);
  EXPECT(t->bidi != nullptr);
  EXPECT_EQ(text_work().bidi, before + 1);
  text_layout_splice(t, 7, 9, "Hello, \xCE\xB1\xCE\xB2\xCE\xB3 \xD0\xB4\xD0\xB0 \xE0\xA4\x95\xE0\xA4\xBF \xE4\xB8\xAD\xE6\x96\x87 (1, 2) [x] 3.5%", p);
  text_layout(t, 80);
  EXPECT(t->bidi == nullptr);
  EXPECT_EQ(text_work().bidi, before + 1);
}

// Right to left scripts go to the platform's shaper (DirectWrite, HarfBuzz, Core Text) on the face
// that has them, found by font fallback from a face without them: Arabic letters join (contextual
// forms), glyphs stay in logical order, carets and hits run right to left.
TEST(bidi_native_arabic_joining_and_fallback) {
  FontCollection* fonts = fonts_create();
#if IW_OS_WINDOWS
  const char* latin = "C:/Windows/Fonts/consola.ttf";  // no Arabic or Hebrew
  const char* arabic = "C:/Windows/Fonts/segoeui.ttf";
#else
  const char* latin = getenv("IW_TEST_LATIN_ONLY_FONT");
  const char* arabic = getenv("IW_TEST_ARABIC_FONT");
#endif
  if (!latin || !arabic || !fonts_add(fonts, Generic::Sans, false, cstr(latin)) ||
      !fonts_add(fonts, Generic::Sans, true, cstr(arabic))) {
    fonts_destroy(fonts);
    return test::skip("set IW_TEST_LATIN_ONLY_FONT and IW_TEST_ARABIC_FONT (a face with Arabic and Hebrew)");
  }
  TextLayout* t = text_layout_new(fonts);
  // "abc " 0-3, beh 4, yeh 6, teh 8 (a joined word), " " 10, lam 11, alef 13 (joined or one ligature).
  constexpr Str kText = "abc \xD8\xA8\xD9\x8A\xD8\xAA \xD9\x84\xD8\xA7";
  TextParams p;
  p.size = 32;
  text_layout_set(t, kText, p);
  text_layout(t, -1);
  REQUIRE_EQ(t->lines.len, 1u);
  REQUIRE(t->bidi != nullptr);
  u32 arabic_glyphs = 0, contextual = 0;
  for (u32 j = 0; j < t->glyphs.len; j++) {
    const Glyph& g = t->glyphs[j];
    const TextChar& c = t->chars[g.ch];
    if (j) EXPECT(g.ch >= t->glyphs[j - 1].ch);  // logical order
    if (c.cp < 0x600) {
      EXPECT_EQ(g.face, 0);  // Latin and spaces in the primary face
      continue;
    }
    arabic_glyphs++;
    EXPECT(g.face != 0);  // the fallback face
    EXPECT(g.flags & native_shape::kNative);
    EXPECT(g.id != 0);
    contextual += g.id != font_glyph(*t->faces[g.face].font, c.cp);
  }
  EXPECT(arabic_glyphs == 4 || arabic_glyphs == 5);  // beh, yeh, teh, then lam-alef: a ligature or a joined pair
  EXPECT(contextual >= 4);  // initial, medial and final forms are not the nominal (isolated) glyphs
  // The Arabic run reads right to left: beh's caret on its right, teh's end on its left.
  f32 x4 = caret_x(t, 4), x6 = caret_x(t, 6), x8 = caret_x(t, 8), x10 = caret_x(t, 10, true);
  EXPECT(x4 > x6 && x6 > x8 && x8 > x10);
  EXPECT(caret_x(t, 3) < x10 + 0.01f);  // "abc" on the left
  EXPECT_EQ(text_hit(t, {(x4 + x6) / 2 + 0.5f, 8}).index, 4u);
  EXPECT_EQ(text_hit(t, {(x6 + x8) / 2 + 0.5f, 8}).index, 6u);
  // Hebrew in a right to left paragraph: native, on the right.
  constexpr Str kHebrew = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D abc";
  TextParams rtl = p;
  rtl.direction = Direction::Rtl;
  text_layout_set(t, kHebrew, rtl);
  text_layout(t, 400);
  REQUIRE(t->glyphs.len > 0);
  EXPECT(t->glyphs[0].flags & native_shape::kNative);
  EXPECT(t->glyphs[0].face != 0);
  EXPECT_NEAR(caret_x(t, 0), 400, 0.01);
  EXPECT(caret_x(t, 2) < caret_x(t, 0));
  if (test::verbose()) {
    printf("  Arabic glyphs:");
    text_layout_set(t, kText, p);
    text_layout(t, -1);
    for (const Glyph& g : t->glyphs) printf(" %u:%u:%.2f", g.id, g.ch, g.advance);
    printf("\n");
  }
  text_layout_free(t);
  fonts_destroy(fonts);
}

TEST(bidi_layout_paragraph_direction) {
  // rtl: start alignment is the right edge, Latin inside is a left to right run.
  Layout r("abc", dir_params(Direction::Rtl));
  text_layout(r.t, 200);
  EXPECT_EQ(r.t->para_level, 1);
  const TextLine& line = r.t->lines[0];
  EXPECT_NEAR(line.x + line.width, 200, 0.01);
  EXPECT(caret_x(r.t, 0) < caret_x(r.t, 3));  // a then c, left to right
  EXPECT_NEAR(caret_x(r.t, 3), 200, 0.01);
  // end and left alignment, and the empty caret at the start side.
  Layout e("abc", dir_params(Direction::Rtl, ui::TextAlign::End));
  text_layout(e.t, 200);
  EXPECT_NEAR(e.t->lines[0].x, 0, 0.01);
  Layout empty("", dir_params(Direction::Rtl));
  text_layout(empty.t, 200);
  EXPECT_NEAR(caret_x(empty.t, 0), 200, 0.01);
  // auto: the first strong character decides.
  Layout a1("\xD7\x90\xD7\x91 abc", dir_params(Direction::Auto));
  text_layout(a1.t, 200);
  EXPECT_EQ(a1.t->para_level, 1);
  Layout a2("123 abc \xD7\x90", dir_params(Direction::Auto));
  text_layout(a2.t, 200);
  EXPECT_EQ(a2.t->para_level, 0);
  // Hebrew then Latin in an rtl paragraph: alef on the right, abc on the left.
  Layout m("\xD7\x90\xD7\x91 abc", dir_params(Direction::Rtl));
  text_layout(m.t, 200);
  EXPECT(caret_x(m.t, 0) > caret_x(m.t, 5));
  EXPECT_NEAR(caret_x(m.t, 0), 200, 0.01);
}

TEST(bidi_layout_sidecar_lifetime) {
  TextParams p = dir_params(Direction::Auto);
  p.white_space = ui::WhiteSpace::PreWrap;
  Layout l("abc def", p);
  text_layout(l.t, 200);
  REQUIRE(l.t->bidi == nullptr);
  REQUIRE(text_layout_splice(l.t, 4, 7, kMixed, p));
  text_layout(l.t, 200);
  REQUIRE(l.t->bidi != nullptr);
  EXPECT_EQ(text_level(l.t, 4), 1);
  REQUIRE(text_layout_set(l.t, "\xD7\x90\xD7\x91", p));
  text_layout(l.t, 200);
  REQUIRE(l.t->bidi == nullptr);
  EXPECT(text_rtl(l.t));
  EXPECT_EQ(text_level(l.t, 1), 1);
  const TextLine& line = l.t->lines[0];
  REQUIRE_EQ(line.run_end - line.run_start, 1u);
  TextRun run = text_visual_run(l.t, line, line.run_start);
  EXPECT_NEAR(run.x + run.width, 200, 0.01);
  EXPECT_EQ(run.level, 1);
  REQUIRE(text_layout_set(l.t, "abc def", p));
  text_layout(l.t, 200);
  EXPECT(l.t->bidi == nullptr);
  EXPECT(!text_rtl(l.t));
  EXPECT_EQ(l.t->lines[0].run_end, l.t->lines[0].run_start);
}

TEST(bidi_layout_line_reset_sidecar) {
  // Latin in an RTL paragraph is uniformly level two until line rule L1 resets a
  // hanging space at a wrap. Widening the line again discards the run-only sidecar.
  Layout l("abc def", dir_params(Direction::Rtl));
  text_layout(l.t, 200);
  REQUIRE(l.t->bidi == nullptr);
  text_layout(l.t, text_min_content(l.t) + 1);
  REQUIRE_EQ(l.t->lines.len, 2u);
  REQUIRE(l.t->bidi != nullptr);
  const TextLine& line = l.t->lines[0];
  REQUIRE_EQ(line.run_end - line.run_start, 2u);
  EXPECT_EQ(text_visual_run(l.t, line, line.run_start).level, 1);
  EXPECT_EQ(text_level(l.t, 3), 2);
  text_layout(l.t, 200);
  EXPECT(l.t->bidi == nullptr);
}

TEST(bidi_layout_mirroring) {
  // In a right to left run '(' draws the glyph of ')'.
  Layout r("(\xD7\x90)", dir_params(Direction::Rtl));
  text_layout(r.t, -1);
  const Font& f = *r.t->faces[r.t->glyphs[0].face].font;
  EXPECT_EQ(r.t->glyphs[0].id, font_glyph(f, ')'));
  EXPECT_EQ(r.t->glyphs[2].id, font_glyph(f, '('));
  Layout l("(abc)");
  text_layout(l.t, -1);
  EXPECT_EQ(l.t->glyphs[0].id, font_glyph(*l.t->faces[0].font, '('));
}

static thread_local bool observe_shape = false;
static thread_local u64 face_direction_checks = 0;
static thread_local int observed_levels[3];
static void record_levels(const ShapeParams& p, usize n) {
  if (observe_shape && n == 3)
    for (u32 i = 0; i < 3; ++i) observed_levels[i] = p.levels ? -1 : p.level_at(i);
}

TEST(bidi_review_uniform_shaping) {
  Layout r("abc", dir_params(Direction::Rtl));
  for (int& v : observed_levels) v = -2;
  observe_shape = true;
  text_layout(r.t, 200);
  observe_shape = false;
  for (int v : observed_levels) EXPECT_EQ(v, 2);
  EXPECT(r.t->bidi == nullptr);
}

TEST(bidi_latin_span_work) {
  const Str inputs[] = {"Compare the café totals for page 1 and save.", "Compare the café totals for page 2 and save."};
  TextParams p;
  Layout l(inputs[0], p);
  auto wrap = [&](u32 i) { text_layout_set(l.t, inputs[i], p); text_layout(l.t, 144); };
  wrap(0);
  wrap(1);
  u32 shapes = l.t->shapes, layouts = l.t->layouts;
  u64 checks = face_direction_checks, allocs = heap_alloc_count();
  for (u32 i = 0; i < 4; ++i) wrap(i & 1);
  checks = face_direction_checks - checks;
  EXPECT_EQ(heap_alloc_count() - allocs, 0u);
  EXPECT_EQ(l.t->shapes - shapes, 4u);
  EXPECT_EQ(l.t->layouts - layouts, 4u);
  EXPECT(l.t->lines.len > 1 && l.t->bidi == nullptr);
  // The accent interrupts the ordinary glyph span once. Do not redispatch on every ASCII scalar.
  EXPECT(checks > 0 && checks <= 8);
  if (test::verbose()) printf("  four changed Latin paragraphs: %llu face direction checks\n", (unsigned long long)checks);
}

TEST(bidi_review_preserved_paragraphs) {
  TextParams p = dir_params(Direction::Auto);
  p.white_space = ui::WhiteSpace::PreWrap;
  Layout l("\xD7\x90\xD7\x91\nabc\n\xD7\x92\n", p);
  text_layout(l.t, 200);
  REQUIRE_EQ(l.t->lines.len, 4u);
  EXPECT_EQ(text_level(l.t, 3), 0);
  EXPECT_EQ(text_level(l.t, 7), 1);
  EXPECT_NEAR(l.t->lines[0].x + l.t->lines[0].width, 200, 0.01);
  EXPECT_NEAR(l.t->lines[1].x, 0, 0.01);
  EXPECT_NEAR(l.t->lines[2].x + l.t->lines[2].width, 200, 0.01);
  EXPECT_NEAR(l.t->lines[3].x, 0, 0.01);
  Layout line_separator("\xD7\x90\xE2\x80\xA8", p);
  text_layout(line_separator.t, 200);
  REQUIRE_EQ(line_separator.t->lines.len, 2u);
  EXPECT_NEAR(line_separator.t->lines[1].x, 200, 0.01);
  p.direction = Direction::Ltr;
  Layout number("\xD7\x90\n1", p);
  text_layout(number.t, 200);
  EXPECT_EQ(text_level(number.t, 2), 0);
}

TEST(bidi_review_source_graphemes) {
  for (u32 expansion = 0; expansion < 2; ++expansion) {
    TextParams p = dir_params(expansion ? Direction::Rtl : Direction::Ltr);
    if (expansion) p.transform = ui::TextTransform::Uppercase;
    Str source = expansion ? Str("\xC3\x9F") : Str("\xD8\x80" "A");
    Layout l(source, p);
    text_layout(l.t, 200);
    u32 end = (u32)source.len();
    EXPECT_EQ(text_next_caret(l.t, 0), end);
    const auto& line = l.t->lines[0];
    for (u32 i = 0; i <= 4; ++i) {
      Caret h = text_hit(l.t, {line.x + line.width * (f32)i / 4, line.top + 1});
      EXPECT(h.index == 0 || h.index == end);
    }

    Caret c{};
    REQUIRE(text_move_visual(l.t, c, 1, &c));
    EXPECT_EQ(c.index, end);
    EXPECT(!text_move_visual(l.t, c, 1, &c));
    REQUIRE(text_move_visual(l.t, {end, false}, -1, &c));
    EXPECT_EQ(c.index, 0u);
  }
}

TEST(bidi_r2_disjoint_grapheme) {
  Layout l("\xD7\x90\xD8\x80" "A");
  text_layout(l.t, 200);
  const auto& line = l.t->lines[0];
  Array<Rect> alef, split;
  text_selection_rects(l.t, 0, 2, &alef);
  text_selection_rects(l.t, 2, 5, &split);
  REQUIRE_EQ(alef.len, 1u);
  auto a = alef[0];
  EXPECT_EQ(text_hit(l.t, {a.x1 - a.w() / 4, line.top + 1}).index, 0u);
  REQUIRE_EQ(split.len, 2u);
  EXPECT_NEAR(split[0].x1, a.x0, 0.01);
  EXPECT_NEAR(split[1].x0, a.x1, 0.01);
}

TEST(bidi_r2_nel_paragraph) {
  TextParams p = dir_params(Direction::Auto);
  p.white_space = ui::WhiteSpace::PreWrap;
  Layout l("\xD7\x90\xC2\x85" "abc", p);
  text_layout(l.t, 200);
  EXPECT_EQ(text_level(l.t, 2), 0);
  REQUIRE_EQ(l.t->lines.len, 2u);
  EXPECT_NEAR(l.t->lines[1].x, 0, 0.01);
  EXPECT_EQ(text_line_start(l.t, 1).index, 4u);
}

TEST(bidi_r2_edge_and_interior_spaces) {
  TextParams p = dir_params(Direction::Ltr);
  p.white_space = ui::WhiteSpace::PreWrap;
  Layout l(" \xD7\x90 \xD7\x91 ", p);
  text_layout(l.t, 200);
  const u8 expected[] = {0, 1, 1, 1, 0};
  for (u32 i = 0; i < IW_COUNT(expected); ++i) EXPECT_EQ(text_level(l.t, i), expected[i]);
}

TEST(bidi_r2_break_spaces_splice) {
  TextParams p;
  p.white_space = ui::WhiteSpace::BreakSpaces;
  Layout edit("a b c", p);
  Str after = "a \xCC\x81" "b c";
  Layout fresh(after, p);
  text_layout(edit.t, -1);
  f32 width = edit.t->glyphs[0].advance + edit.t->glyphs[1].advance + 1;
  REQUIRE(text_layout_splice(edit.t, 2, 2, after, p));
  text_layout(edit.t, width);
  text_layout(fresh.t, width);
  EXPECT_EQ(edit.t->splices, 1u);
  EXPECT_EQ(edit.t->chars[2].flags, fresh.t->chars[2].flags);
  EXPECT_EQ(edit.t->lines.len, fresh.t->lines.len);
  for (const auto& line : edit.t->lines) EXPECT(line.char_start != 2u);
}

TEST(bidi_layout_hit_and_selection) {
  Layout l(kMixed);
  text_layout(l.t, -1);
  TextLayout* t = l.t;
  const TextRun& hebrew = text_visual_run(t, t->lines[0], t->lines[0].run_start + 1);
  f32 y = t->line_height * 0.5f;
  // The right part of alef (the run's right end) is before alef; the left part of gimel is after it.
  Caret c = text_hit(t, {hebrew.x + hebrew.width - 1, y});
  EXPECT(c.index == 4 && !c.upstream);
  c = text_hit(t, {hebrew.x + 1, y});
  EXPECT(c.index == 10 && c.upstream);
  // Inside a run the affinity stays downstream.
  c = text_hit(t, {1, y});
  EXPECT(c.index == 0 && !c.upstream);
  // "c " and alef bet: two rects, split by gimel.
  Array<Rect> rects;
  text_selection_rects(t, 2, 8, &rects);
  REQUIRE_EQ(rects.len, 2u);
  EXPECT_NEAR(rects[0].x1, hebrew.x, 0.01);
  EXPECT_NEAR(rects[1].x1, hebrew.x + hebrew.width, 0.01);
  EXPECT(rects[1].x0 > hebrew.x + 1);
  rects.clear();
  text_selection_rects(t, 0, (u32)kMixed.len(), &rects);
  EXPECT_EQ(rects.len, 1u);
}

TEST(bidi_layout_visual_movement) {
  Layout l(kMixed);
  text_layout(l.t, -1);
  TextLayout* t = l.t;
  // Right from the start crosses every cluster once, left to right on screen.
  Caret c = {0, false};
  f32 x = caret_x(t, 0);
  u32 steps = 0;
  bool seen[15] = {};
  for (Caret next; text_move_visual(t, c, 1, &next); c = next) {
    f32 nx = caret_x(t, next.index, next.upstream);
    EXPECT(nx > x);
    x = nx;
    seen[next.index] = true;
    REQUIRE(++steps < 20);
  }
  EXPECT_EQ(steps, 11u);
  EXPECT_EQ(c.index, (u32)kMixed.len());
  // Each gap between clusters on screen is one stop: offset 10 (after gimel, before the space) is
  // where offset 4 is on either side of the run.
  static const u32 kStops[] = {1, 2, 3, 4, 6, 8, 11, 12, 13, 14};
  for (u32 i : kStops) EXPECTF(seen[i], "offset %u never reached", i);
  // And back.
  for (Caret next; text_move_visual(t, c, -1, &next); c = next) {
    f32 nx = caret_x(t, next.index, next.upstream);
    EXPECT(nx < x);
    x = nx;
    REQUIRE(++steps < 40);
  }
  EXPECT_EQ(c.index, 0u);
  // An rtl paragraph: left moves forward through Hebrew.
  Layout r("\xD7\x90\xD7\x91\xD7\x92", dir_params(Direction::Rtl));
  text_layout(r.t, -1);
  Caret n;
  REQUIRE(text_move_visual(r.t, {0, false}, -1, &n));
  EXPECT_EQ(n.index, 2u);
  REQUIRE(text_move_visual(r.t, {2, false}, 1, &n));
  EXPECT_EQ(n.index, 0u);
  EXPECT(!text_move_visual(r.t, {0, false}, 1, &n));
  EXPECT(!text_move_visual(r.t, {6, false}, -1, &n));
}

TEST(bidi_layout_wrapping_and_ellipsis) {
  // An rtl paragraph wraps after the space: the space hangs on the left, the caret after it (at
  // the soft wrap, upstream) is left of the line's content.
  Str two = "\xD7\x90\xD7\x91\xD7\x92 \xD7\x93\xD7\x94\xD7\x95";
  Layout w(two, dir_params(Direction::Rtl));
  f32 word = text_min_content(w.t);
  text_layout(w.t, word + 2);
  REQUIRE_EQ(w.t->lines.len, 2u);
  const TextLine& first = w.t->lines[0];
  EXPECT_NEAR(first.x + first.width, word + 2, 0.01);
  EXPECT(caret_x(w.t, 7, true) < first.x - 1);
  EXPECT_NEAR(caret_x(w.t, 7), word + 2, 0.01);  // the next line's start, on the right
  EXPECT_EQ(text_line_at(w.t, {7, true}), 0u);
  Caret end = text_line_edge(w.t, 0, false);  // the left edge: after the hanging space
  EXPECT(end.index == 7 && end.upstream);
  // Ellipsis at the end side, the left, of a truncated rtl line.
  TextParams p = dir_params(Direction::Rtl);
  p.white_space = ui::WhiteSpace::NoWrap;
  p.overflow = ui::TextOverflow::Ellipsis;
  Layout e(two, p);
  f32 full = text_max_content(e.t);
  // Width too narrow for the first cluster plus the ellipsis: only the ellipsis survives, right
  // aligned at the rtl start edge with no content runs.
  text_layout(e.t, 1);
  REQUIRE(e.t->glyphs.len > 0 && e.t->ellipsis_width > 0);
  EXPECT_NEAR(caret_x(e.t, 0), 1, 0.01);  // rtl start caret stays at the right edge even when l.x < 0
  f32 tight = e.t->ellipsis_width + e.t->glyphs[0].advance * 0.5f;
  REQUIRE(tight < full);
  text_layout(e.t, tight);
  {
    const TextLine& line = e.t->lines[0];
    REQUIRE_EQ(line.ellipsis_at, line.glyph_start);
    EXPECT_EQ(line.run_end, line.run_start);
    EXPECT_NEAR(line.width, e.t->ellipsis_width, 0.01);
    EXPECT_NEAR(line.x + line.width, tight, 0.01);
    EXPECT_NEAR(caret_x(e.t, 0), tight, 0.01);
    EXPECT_NEAR(caret_x(e.t, 0, true), line.x + e.t->ellipsis_width, 0.01);
    EXPECT_NEAR(text_caret_rect(e.t, text_line_edge(e.t, 0, true)).x0, tight, 0.01);
    EXPECT_NEAR(text_caret_rect(e.t, text_line_edge(e.t, 0, false)).x0, line.x, 0.01);
    Array<Rect> rects;
    text_selection_rects(e.t, 0, (u32)two.len(), &rects);
    EXPECT_EQ(rects.len, 0u);
    test_text_layout::DrawFixture f;
    EXPECT(text_draw(e.t, &f.dl, &f.atlas, 7, {.origin = {0, 0}, .scale = 1}));
    REQUIRE_EQ(f.dl.quads.len, (u32)e.t->ellipsis_count);
    EXPECT(f.dl.quads[0].x0 >= line.x - 1 && f.dl.quads.last().x1 <= tight + 1);
  }
  // A hard-broken preformatted line truncated to ellipsis only emits no selection rect for its
  // elided break, and an ltr preformatted line with kept content does not extend over the ellipsis.
  {
    TextParams pre_p = p;
    pre_p.white_space = ui::WhiteSpace::Pre;
    Str pre_rtl = "\xD7\x90\xD7\x91\xD7\x92 \xD7\x93\xD7\x94\xD7\x95\n\xD7\x90\xD7\x91\xD7\x92";
    Layout pre(pre_rtl, pre_p);
    text_layout(pre.t, tight);
    REQUIRE_EQ(pre.t->lines.len, 2u);
    REQUIRE_EQ(pre.t->lines[0].ellipsis_at, pre.t->lines[0].glyph_start);
    REQUIRE(pre.t->lines[0].hard_break);
    Array<Rect> rects;
    text_selection_rects(pre.t, 0, (u32)two.len() + 1, &rects);  // line 0 including its truncated '\n'
    EXPECT_EQ(rects.len, 0u);
    rects.clear();
    text_selection_rects(pre.t, (u32)two.len(), (u32)two.len() + 1, &rects);  // truncated '\n' only
    EXPECT_EQ(rects.len, 0u);

    TextParams pre_ltr_p = dir_params(Direction::Ltr);
    pre_ltr_p.white_space = ui::WhiteSpace::Pre;
    pre_ltr_p.overflow = ui::TextOverflow::Ellipsis;
    Str pre_ltr = "abcdefghij\nklm";
    Layout ltr(pre_ltr, pre_ltr_p);
    text_layout(ltr.t, 1);
    REQUIRE(ltr.t->glyphs.len > 3 && ltr.t->ellipsis_width > 0);
    f32 ltr_w = ltr.t->glyphs[0].advance + ltr.t->glyphs[1].advance + ltr.t->ellipsis_width + 1;
    REQUIRE(ltr_w < text_max_content(ltr.t));
    text_layout(ltr.t, ltr_w);
    const TextLine& l0 = ltr.t->lines[0];
    REQUIRE(l0.hard_break && l0.ellipsis_at > l0.glyph_start && l0.ellipsis_at < l0.content_end);
    rects.clear();
    text_selection_rects(ltr.t, 0, 11, &rects);  // "abcdefghij\n"
    REQUIRE_EQ(rects.len, 1u);
    EXPECT_NEAR(rects[0].x1, l0.x + l0.width - ltr.t->ellipsis_width, 0.01);
    rects.clear();
    text_selection_rects(ltr.t, 10, 11, &rects);  // truncated '\n' only
    EXPECT_EQ(rects.len, 0u);
    rects.clear();
    u32 ltr_cut = ltr.t->chars[ltr.t->glyphs[l0.ellipsis_at].ch].src;
    text_selection_rects(ltr.t, ltr_cut, 14, &rects);  // from ellipsis cut across to line 1
    REQUIRE_EQ(rects.len, 1u);
    EXPECT_NEAR(rects[0].y0, ltr.t->lines[1].top, 0.01);
  }
  // Width leaving room for the first word beside the ellipsis while still truncating the second
  // word, regardless of the ellipsis glyph's width.
  f32 trunc = min(word + e.t->ellipsis_width + 1, full - 1);
  REQUIRE(trunc > e.t->glyphs[0].advance + e.t->ellipsis_width);
  text_layout(e.t, trunc);
  const TextLine& line = e.t->lines[0];
  REQUIRE(line.ellipsis_at != 0xFFFFFFFF);
  REQUIRE(line.ellipsis_at > line.glyph_start && line.ellipsis_at < line.content_end);
  REQUIRE(line.run_end > line.run_start);
  const TextRun run = text_visual_run(e.t, line, line.run_start);
  EXPECT_EQ(run.level, 1);
  EXPECT_EQ(run.glyph_start, line.glyph_start);
  EXPECT_EQ(run.glyph_end, line.ellipsis_at);
  EXPECT_NEAR(run.x, line.x + e.t->ellipsis_width, 0.01);
  EXPECT_NEAR(run.x + run.width, line.x + line.width, 0.01);
  EXPECT(line.width <= trunc + 0.01f);
  EXPECT_NEAR(line.x + line.width, trunc, 0.01);
  u32 cut = e.t->chars[e.t->glyphs[line.ellipsis_at].ch].src;
  EXPECT_NEAR(caret_x(e.t, 0), trunc, 0.01);  // logical start stays on the right
  EXPECT(caret_x(e.t, 2) < caret_x(e.t, 0));
  EXPECT_NEAR(caret_x(e.t, cut, true), line.x + e.t->ellipsis_width, 0.01);  // cut meets the ellipsis
  test_text_layout::DrawFixture f;
  EXPECT(text_draw(e.t, &f.dl, &f.atlas, 7, {.origin = {0, 0}, .scale = 1}));
  REQUIRE(f.dl.quads.len >= (u32)e.t->ellipsis_count + 1);
  for (u32 i = 1; i < f.dl.quads.len; i++) EXPECT(f.dl.quads[i].x0 > f.dl.quads[i - 1].x0);
}

TEST(bidi_layout_draw) {
  test_text_layout::DrawFixture f;
  Layout l(kMixed);
  text_layout(l.t, -1);
  TextDraw d = {.origin = {0, 0}, .scale = 1};
  EXPECT(text_draw(l.t, &f.dl, &f.atlas, 7, d));
  // Glyph quads left to right on screen: a b c, then gimel bet alef, then d e f.
  REQUIRE_EQ(f.dl.quads.len, 9u);
  for (u32 i = 1; i < f.dl.quads.len; i++) EXPECT(f.dl.quads[i].x0 > f.dl.quads[i - 1].x0);
}

}  // namespace iw::test_text_bidi
