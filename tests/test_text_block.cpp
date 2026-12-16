// text boundaries (grapheme clusters from either side, word groups) and text blocks (paragraphs laid
// out as one, re-shaped where an edit touches them).
#include "test.h"
#include "text/boundaries.h"
#include "text/text_block.h"

namespace iw::test_text_block {

using namespace text;

// Every cluster boundary of s, walked forward, as "0 1 3 ...".
String forward(Str s) {
  String o;
  o.appendf("0");
  for (u32 i = 0; i < s.len();) {
    i = cluster_next(s, i);
    o.appendf(" %u", i);
  }
  return o;
}

String backward(Str s) {
  String o;
  Array<u32> b;
  b.push((u32)s.len());
  for (u32 i = (u32)s.len(); i > 0;) {
    i = cluster_prev(s, i);
    b.push(i);
  }
  for (u32 k = b.len; k-- > 0;) o.appendf(k + 1 == b.len ? "%u" : " %u", b[k]);
  return o;
}

TEST(text_boundaries_clusters_both_ways) {
  struct Case {
    Str text;
    Str bounds;
  };
  const Case cases[] = {
      {"abc", "0 1 2 3"},
      {"a\r\nb", "0 1 3 4"},                                       // CR LF is one cluster
      {"e\xCC\x81x", "0 3 4"},                                     // e + combining acute
      {"\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7!", "0 18 19"},  // family (ZWJ)
      {"\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7\xF0\x9F\x87\xA9\xF0\x9F\x87\xAA", "0 8 16"},  // two flags
      {"\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD", "0 8"},                 // thumbs up + skin tone
      {"\xE1\x84\x80\xE1\x85\xA1\xE1\x86\xA8", "0 9"},             // Hangul L V T
      {"a\xFF" "b", "0 1 2 3"},                                    // an invalid byte is a cluster
      // Bytes that are not UTF-8 decode one at a time as U+FFFD (utf8_decode), so each is a caret
      // stop: a stray continuation byte, a truncated sequence, an encoded surrogate, an overlong one.
      {"a\x80" "b", "0 1 2 3"},
      {"\xE2\x82" "a", "0 1 2 3"},
      {"\xED\xA0\x80" "x", "0 1 2 3 4"},
      {"\xC0\x80" "z", "0 1 2 3"},
      {"\xE2\x82\xAC\x80" "c", "0 3 4 5"},                         // a valid euro sign, then a stray byte
      {"\xF0\x9F\x98" "!", "0 1 2 3 4"},
      {"", "0"},
  };
  for (const Case& c : cases) {
    String f = forward(c.text), b = backward(c.text);
    EXPECTF(f.str() == c.bounds, "forward \"%.*s\": %s, want %.*s", (int)c.text.len(), c.text.ptr, f.c_str(), (int)c.bounds.len(),
            c.bounds.ptr);
    EXPECTF(b.str() == c.bounds, "backward \"%.*s\": %s, want %.*s", (int)c.text.len(), c.text.ptr, b.c_str(),
            (int)c.bounds.len(), c.bounds.ptr);
    // From anywhere, a step either way lands on a boundary (a caret placed there stays there).
    for (u32 i = 0; i <= c.text.len(); i++)
      EXPECTF(cluster_boundary(c.text, cluster_next(c.text, i)) && cluster_boundary(c.text, cluster_prev(c.text, i)),
              "\"%.*s\" at %u", (int)c.text.len(), c.text.ptr, i);
  }
  // Inside a cluster: next goes to its end, prev to its start, snap either way.
  Str fam = "x\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9y";  // x, man ZWJ woman, y
  EXPECT_EQ(cluster_next(fam, 3), 12u);
  EXPECT_EQ(cluster_prev(fam, 6), 1u);
  EXPECT_EQ(cluster_snap(fam, 6, 1), 12u);
  EXPECT_EQ(cluster_snap(fam, 6, -1), 1u);
  EXPECT(!cluster_boundary(fam, 5) && cluster_boundary(fam, 12));
  EXPECT_EQ(cluster_count(fam), 3u);
  // Runs of combining marks are walked from a bounded neighborhood (no scan from the start of the
  // text); within kClusterLookBack bytes they are exact.
  String marks;
  marks.append("b a");
  for (u32 i = 0; i < 300; i++) marks.append("\xCC\x81");
  marks.append("b");
  EXPECT_EQ(cluster_next(marks.str(), 2), 603u);
  EXPECT_EQ(cluster_prev(marks.str(), 603), 2u);
  EXPECT_EQ(cluster_prev(marks.str(), 400), 2u);
}

TEST(text_boundaries_grapheme_cursor_clamps_past_end) {
  detail::GraphemeCursor cur;
  EXPECT_EQ(cur.snap("abc", 100, -1), 3u);
  EXPECT_EQ(cur.snap("abc", 100, 1), 3u);
  EXPECT_EQ(cur.snap("abc", 3, -1), 3u);
  EXPECT_EQ(cur.snap("abc", 1, -1), 1u);

  detail::GraphemeCursor empty;
  EXPECT_EQ(empty.snap("", 5, 1), 0u);
  EXPECT_EQ(empty.snap("", 5, -1), 0u);

  Str accent = "e\xCC\x81x";
  detail::GraphemeCursor multi;
  EXPECT_EQ(multi.snap(accent, 50, 1), 4u);
  EXPECT_EQ(multi.snap(accent, 2, -1), 0u);
  EXPECT_EQ(multi.snap(accent, 2, 1), 3u);
  EXPECT_EQ(multi.snap(accent, 99, -1), 4u);
}

// Backspace takes what the platforms take: a code point (an accent, the last part of an Indic or
// Hangul jamo cluster), but CR LF, emoji sequences, flags and keycaps whole.
TEST(text_boundaries_backspace) {
  struct Case {
    Str text;
    u32 back;  // where Backspace at the end deletes back to
  };
  const Case cases[] = {
      {"abc", 2},
      {"a\r\n", 1},                                                  // CR LF together
      {"e\xCC\x81", 1},                                              // the acute only
      {"\xE0\xA4\x95\xE0\xA5\x8D\xE0\xA4\xB7", 6},                   // Devanagari KSSA: SSA only
      {"\xE0\xA4\x95\xE0\xA5\x8D", 3},                               // KA VIRAMA: the virama only
      {"\xE1\x84\x80\xE1\x85\xA1\xE1\x86\xA8", 6},                   // Hangul L V T: T only
      {"x\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7", 1},  // a family
      {"x\xF0\x9F\x91\xA9\xF0\x9F\x8F\xBD\xE2\x80\x8D\xF0\x9F\x92\xBB", 1},  // woman, skin tone, ZWJ, laptop
      {"x\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD", 1},                      // thumbs up with a skin tone
      {"x\xE2\x9D\xA4\xEF\xB8\x8F", 1},                              // heart with VS16
      {"x1\xEF\xB8\x8F\xE2\x83\xA3", 1},                             // keycap 1
      {"x#\xE2\x83\xA3", 1},                                         // keycap # without a selector
      {"x\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7", 1},                      // a flag
      {"x\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7\xF0\x9F\x87\xA9", 9},      // a flag and a lone indicator
      {"x\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7\xF0\x9F\x87\xA9\xF0\x9F\x87\xAA", 9},  // two flags: the last
      {"a\xE2\x80\x8D\xF0\x9F\x91\x8D", 4},                          // a ZWJ after a letter joins nothing
      {"a\xEF\xB8\x8E", 0},                                          // a letter with a text selector
  };
  for (const Case& c : cases) {
    u32 b = backspace_prev(c.text, (u32)c.text.len());
    EXPECTF(b == c.back, "backspace in \"%.*s\": %u, want %u", (int)c.text.len(), c.text.ptr, b, c.back);
  }
  EXPECT_EQ(backspace_prev("abc", 0), 0u);
  EXPECT_EQ(cluster_next("e\xCC\x81", 0), 3u);  // Delete still takes the whole cluster
}

TEST(text_boundaries_words) {
  Str s = "Don't stop, 3.14 is pi";
  // Forward stops after a word (macOS, Linux) or before the next one (Windows).
  EXPECT_EQ(word_next(s, 0, WordStyle::End), 5u);    // "Don't"
  EXPECT_EQ(word_next(s, 0, WordStyle::Start), 6u);
  EXPECT_EQ(word_next(s, 5, WordStyle::End), 10u);   // " stop"
  EXPECT_EQ(word_next(s, 10, WordStyle::End), 11u);  // ","
  EXPECT_EQ(word_next(s, 11, WordStyle::End), 16u);  // " 3.14"
  EXPECT_EQ(word_prev(s, 16), 12u);
  EXPECT_EQ(word_prev(s, 12), 10u);  // the comma is a group of its own
  EXPECT_EQ(word_prev(s, 6), 0u);
  EXPECT_EQ(word_prev(s, 0), 0u);
  EXPECT_EQ(word_next(s, (u32)s.len()), (u32)s.len());
  // Double click groups: a word, a punctuation run, a space run.
  u32 a, b;
  word_range(s, 2, &a, &b);
  EXPECT(a == 0 && b == 5);
  word_range(s, 13, &a, &b);
  EXPECT(a == 12 && b == 16);
  word_range(s, 10, &a, &b);  // on the comma
  EXPECT(a == 10 && b == 11);
  Str spaced = "a   b";
  word_range(spaced, 2, &a, &b);
  EXPECT(a == 1 && b == 4);
  // Ideographs are words of their own.
  Str han = "\xE4\xB8\xAD\xE6\x96\x87";  // two ideographs
  EXPECT_EQ(word_next(han, 0, WordStyle::End), 3u);
}

// A block over the system fonts at a fixed width.
struct Block {
  TextBlock b;
  explicit Block(Str s, f32 width = 200) {
    text_block_init(&b);
    TextParams p;
    p.size = 16;
    p.line_height = 24;
    p.white_space = ui::WhiteSpace::PreWrap;
    text_block_set(&b, s, p);
    text_block_width(&b, width);
  }
  ~Block() { text_block_free(&b); }
  Block(const Block&) = delete;
};

struct Atlas {
  GlyphAtlas a;
  explicit Atlas(i32 size = 1024, i32 max_size = 4096) { atlas_init(&a, size, max_size); }
  ~Atlas() { atlas_destroy(&a); }
  Atlas(const Atlas&) = delete;
};

TEST(text_block_positioned_storage_plateaus) {
  String doc;
  for (u32 i = 0; i < 80; i++) {
    if (i) doc.append("\n");
    // Uppercase avoids standard f-ligatures (e.g. "ff") so every paragraph shapes to 80 glyphs.
    for (u32 g = 0; g < 80; g++) doc.append((char)('A' + i % 8));
  }
  Block block(doc.str(), -1);
  TextBlock& b = block.b;
  for (u32 i = 0; i < b.paras.len; i++) text_block_lines(&b, i);
  usize base = text_block_bytes(&b), window = 0, peak = 0;
  Atlas atlas_guard(512);
  GlyphAtlas& atlas = atlas_guard.a;
  gpu::DrawList dl;
  TextDraw d;
  ColorRun constant{0, b.size, d.color, {}};
  d.color_runs = {&constant, 1};
  d.clip.y0 = 0;
  d.clip.y1 = b.height;
  dl.reset();
  text_block_draw(&b, &dl, &atlas, 1, d);
  Array<gpu::Quad> expected;
  expected.append(dl.quads.data, dl.quads.len);
  d.color_runs = {};
  REQUIRE_EQ(expected.len, b.paras.len * 80);
  u64 warm = 0;
  // Oscillate at the first boundary, then scroll through every other paragraph.
  for (u32 step = 0; step <= b.paras.len; step++) {
    u32 i = step < 4 ? step % 2 : step - 4;
    atlas_begin_frame(&atlas);
    d.clip.y0 = b.paras[i].top;
    d.clip.y1 = d.clip.y0 + 4 * b.line_height;
    if (!step) {
      dl.reset();
      EXPECT(text_block_draw(&b, &dl, &atlas, 1, d));
      atlas_begin_frame(&atlas);
    }
    dl.reset();
    EXPECT(text_block_draw(&b, &dl, &atlas, 1, d));
    REQUIRE_EQ(dl.quads.len, 320u);
    EXPECT(!memcmp(expected.data + i * 80, dl.quads.data, 320 * sizeof(gpu::Quad)));
    usize bytes = text_block_bytes(&b) - base;
    if (!step) { window = bytes; warm = heap_alloc_count(); }
    peak = max(peak, bytes);
  }
  EXPECT_EQ(heap_alloc_count(), warm);
  EXPECT(window > 0);
  EXPECT_EQ(peak, window);
  if (test::verbose()) printf("  four-paragraph positioned bytes: first %zu, peak %zu\n", window, peak);
  u64 allocs = heap_alloc_count();
  u32 lookups = atlas.lookups;
  for (u32 frame = 0; frame < 3; frame++) {
    atlas_begin_frame(&atlas);
    d.clip.y1 = d.clip.y0 + b.line_height;
    dl.reset();
    text_block_draw(&b, &dl, &atlas, 1, d);
    EXPECT_EQ(dl.quads.len, 80u);
    dl.reset();
    text_block_draw(&b, &dl, &atlas, 1, d);  // a second pass in the same frame
    d.clip.y1 = b.height;
    dl.reset();
    text_block_draw(&b, &dl, &atlas, 1, d);
    EXPECT_EQ(dl.quads.len, 320u);
  }
  EXPECT_EQ(heap_alloc_count(), allocs);
  EXPECT_EQ(atlas.lookups, lookups);
  d.clip.y0 = b.height;
  d.clip.y1 = b.height + b.line_height;
  dl.reset();
  text_block_draw(&b, &dl, &atlas, 1, d);
  EXPECT_EQ(dl.quads.len, 0u);
  EXPECT_EQ(text_block_bytes(&b), base);
  // Shrink the paragraph array with its old painted range at the very end.
  d.clip.y0 = b.height - 4 * b.line_height;
  dl.reset();
  text_block_draw(&b, &dl, &atlas, 1, d);
  text_block_replace(&b, 0, b.size, "A\nB", 3);
  d.clip.y0 = 0;
  dl.reset();
  text_block_draw(&b, &dl, &atlas, 1, d);
  gpu::Quad edited[2];
  REQUIRE_EQ(dl.quads.len, 2u);
  memcpy(edited, dl.quads.data, sizeof(edited));
  d.color_runs = {&constant, 1};
  dl.reset();
  text_block_draw(&b, &dl, &atlas, 1, d);
  REQUIRE_EQ(dl.quads.len, 2u);
  EXPECT(!memcmp(edited, dl.quads.data, sizeof(edited)));
}

TEST(text_block_positioned_donor_growth) {
  String words;
  words.append("W\n");
  for (u32 i = 0; i < 128; i++) words.append('W');
  Block block(words.str(), -1);
  auto& b = block.b;
  Atlas atlas_guard(512);
  GlyphAtlas& atlas = atlas_guard.a;
  gpu::DrawList dl;
  TextDraw d;
  auto draw = [&](u32 row) {
    dl.reset();
    d.clip.y0 = b.paras[row].top;
    d.clip.y1 = d.clip.y0 + b.line_height;
    return text_block_draw(&b, &dl, &atlas, 1, d);
  };
  ColorRun constant{0, b.size, d.color, {}};
  d.color_runs = {&constant, 1};
  REQUIRE(draw(1));  // warm destination shaping, atlas and draw-list capacity
  REQUIRE_EQ(dl.quads.len, 128u);
  gpu::Quad expected[128];
  memcpy(expected, dl.quads.data, sizeof(expected));
  d.color_runs = {};
  REQUIRE(draw(0));
  atlas_begin_frame(&atlas);
  REQUIRE(draw(0));
  REQUIRE(ui::positioned_cache(b.paras[0].layout));
  atlas_begin_frame(&atlas);
  u64 allocs = heap_alloc_count();
  REQUIRE(draw(1));
  f32 right = d.clip.x1;
  d.clip.x1 = 0;
  REQUIRE(draw(1));  // this pass fits in the donor
  d.origin.x++;
  REQUIRE(draw(1));
  d.origin.x--;
  d.clip.x1 = right;
  REQUIRE(draw(1));  // a fitting pass must not unlock growth in the same frame
  EXPECT_EQ(heap_alloc_count(), allocs);
  REQUIRE_EQ(dl.quads.len, 128u);
  EXPECT(!memcmp(expected, dl.quads.data, sizeof(expected)));
  atlas_begin_frame(&atlas);
  REQUIRE(draw(1));
  u32 lookups = atlas.lookups;
  REQUIRE(draw(1));
  EXPECT_EQ(atlas.lookups, lookups);
}

TEST(text_block_positioned_unequal_row_reuse) {
  String doc;
  for (u32 row = 0; row < 5; row++) {
    if (row) doc.append("\n");
    for (u32 g = 0; g < (row == 0 ? 128u : 1u); g++) doc.append((char)('A' + row));
  }
  Block block(doc.str(), -1);
  TextBlock& b = block.b;
  Atlas atlas_guard(512);
  GlyphAtlas& atlas = atlas_guard.a;
  gpu::DrawList dl;
  TextDraw d;
  ColorRun constant{0, b.size, d.color, {}};
  d.color_runs = {&constant, 1};
  dl.reset();
  text_block_draw(&b, &dl, &atlas, 1, d);
  Array<gpu::Quad> expected;
  expected.append(dl.quads.data, dl.quads.len);
  REQUIRE_EQ(expected.len, 132u);
  d.color_runs = {};
  auto draw = [&](u32 row) {
    atlas_begin_frame(&atlas);
    dl.reset();
    d.clip.y0 = b.paras[row].top;
    d.clip.y1 = d.clip.y0 + 4 * b.line_height;
    EXPECT(text_block_draw(&b, &dl, &atlas, 1, d));
    REQUIRE_EQ(dl.quads.len, row ? 4u : 131u);
    EXPECT(!memcmp(dl.quads.data, expected.data + (row ? 128 : 0), dl.quads.len * sizeof(gpu::Quad)));
  };
  draw(0);
  draw(0);
  draw(1);
  u64 allocs = heap_alloc_count();
  for (u32 frame = 0; frame < 244; frame++) draw(frame % 2);
  EXPECT_EQ(heap_alloc_count(), allocs);
}

TEST(text_block_color_runs_cross_paragraphs) {
  Block b("A\nB");
  Atlas atlas_guard(1024);
  GlyphAtlas& atlas = atlas_guard.a;
  gpu::DrawList dl;
  dl.reset();
  ColorRun run{2,3,rgb(0x987612),{}};
  TextDraw d;
  d.color_runs={&run,1};
  text_block_draw(&b.b,&dl,&atlas,1,d);
  REQUIRE_EQ(dl.quads.len,2u);
  EXPECT(dl.quads[0].color==d.color && dl.quads[1].color==run.light);
}

TEST(bidi_r2_crlf_edit_offsets) {
  Block k("a\nb");
  TextBlock& b = k.b;
  text_block_replace(&b, 1, 1, "a\r\nb", 1);
  REQUIRE_EQ(b.paras.len, 2u);
  EXPECT_EQ(b.paras[0].len, 1u);
  EXPECT_EQ(b.paras[1].start, 3u);
  text_block_replace(&b, 0, 0, "xa\r\nb", 1);
  EXPECT_EQ(b.paras[0].layout->text.str(), "xa");
  EXPECT_EQ(b.paras[1].start, 4u);
  text_block_replace(&b, 2, 4, "xab", 0);
  REQUIRE_EQ(b.paras.len, 1u);
  EXPECT_EQ(b.paras[0].layout->text.str(), "xab");
}

TEST(text_block_paragraphs_and_edits) {
  Block k("first\nsecond\n\nfourth");
  TextBlock& b = k.b;
  REQUIRE_EQ(b.paras.len, 4u);
  EXPECT_EQ(b.paras[1].start, 6u);
  EXPECT_EQ(b.paras[2].len, 0u);
  EXPECT_EQ(b.height, 96);  // an empty paragraph keeps its line
  EXPECT_EQ(text_block_para(&b, 6), 1u);
  EXPECT_EQ(text_block_para(&b, 5), 0u);  // the end of the first paragraph
  EXPECT_EQ(text_block_para_at_y(&b, 50), 2u);
  // Typing in the second paragraph re-shapes it alone; the ones below move by the change.
  u32 shapes = b.shapes;
  String t;
  t.append("first\nsecXond\n\nfourth");
  BlockChange c = text_block_replace(&b, 9, 9, t.str(), 1);
  EXPECT_EQ(b.shapes, shapes);  // spliced: the word, not the paragraph
  EXPECT_EQ(b.splices, 1u);
  EXPECT(c.first == 1 && c.count == 1 && c.old_count == 1);
  EXPECT_EQ(b.paras[3].start, 15u);
  EXPECT_EQ(b.paras[1].layout->text.str(), "secXond");
  // A line feed splits a paragraph, deleting one joins them.
  String split;
  split.append("first\nsec\nXond\n\nfourth");
  c = text_block_replace(&b, 9, 9, split.str(), 1);
  EXPECT(c.first == 1 && c.count == 2 && c.old_count == 1);
  REQUIRE_EQ(b.paras.len, 5u);
  EXPECT_EQ(b.paras[2].layout->text.str(), "Xond");
  EXPECT_EQ(b.paras[2].top, 48);
  EXPECT(c.new_bottom - c.old_bottom == 24);
  String joined;
  joined.append("firstsec\nXond\n\nfourth");
  c = text_block_replace(&b, 5, 6, joined.str(), 0);
  REQUIRE_EQ(b.paras.len, 4u);
  EXPECT_EQ(b.paras[0].layout->text.str(), "firstsec");
  EXPECT_EQ(b.size, (u32)joined.len());
  // Wrapping: a long paragraph counts its lines at the block's width without building them.
  String words;
  words.append("one\n");
  for (u32 i = 0; i < 40; i++) words.append("word ");
  Block w(words.str(), 120);
  EXPECT(w.b.paras[1].height > 72);
  EXPECT_EQ(w.b.height, 24 + w.b.paras[1].height);
  EXPECT(w.b.paras[1].layout->lines.len == 0);  // counted, not built
  f32 h = w.b.height;
  text_block_width(&w.b, 400);
  EXPECT(w.b.height < h);
  EXPECT_NEAR(text_block_height_at(&w.b, 120), h, 0.01);
}

TEST(text_block_geometry) {
  Block k("ab\ncd ef\n", 400);
  TextBlock& b = k.b;
  REQUIRE_EQ(b.paras.len, 3u);  // a trailing line feed starts an empty paragraph
  // Carets: x along the line, the second paragraph one line down.
  Rect c0 = text_block_caret(&b, {0, false});
  Rect c4 = text_block_caret(&b, {4, false});
  Rect end = text_block_caret(&b, {9, false});
  EXPECT_EQ(c0.x0, 0);
  EXPECT(c4.y0 >= 24 && c4.y1 <= 48 && c4.x0 > 0);
  EXPECT(end.x0 == 0 && end.y0 >= 48);
  // Hits: the nearest caret stop, by paragraph then line.
  EXPECT_EQ(text_block_hit(&b, {c4.x0 + 0.4f, 30}).index, 4u);
  EXPECT_EQ(text_block_hit(&b, {1000, 30}).index, 8u);
  EXPECT_EQ(text_block_hit(&b, {5, 1000}).index, 9u);
  // Vertical moves keep the goal column; past the first line is the start, past the last the end.
  Caret down = text_block_vertical(&b, {1, false}, text_block_caret(&b, {1, false}).x0, 24);
  EXPECT_EQ(down.index, 4u);
  EXPECT_EQ(text_block_vertical(&b, {1, false}, 5, -24).index, 0u);
  EXPECT_EQ(text_block_vertical(&b, {9, false}, 5, 24).index, 9u);
  EXPECT_EQ(text_block_line_start(&b, {6, false}).index, 3u);
  EXPECT_EQ(text_block_line_end(&b, {4, false}).index, 8u);
  // A selection across paragraphs highlights each line and the line feed after it (a space wide).
  Array<Rect> rects;
  text_block_selection(&b, 1, 5, -1e30f, 1e30f, &rects);
  REQUIRE_EQ(rects.len, 2u);
  EXPECT(rects[0].y0 == 0 && rects[1].y0 == 24);
  EXPECT(rects[0].x1 > text_block_caret(&b, {2, false}).x0);  // includes the selected line feed
  // Only the lines inside the band: select all of a long block draws a screenful.
  rects.clear();
  String many;
  for (u32 i = 0; i < 1000; i++) many.append("line\n");
  Block m(many.str(), 400);
  text_block_selection(&m.b, 0, (u32)many.len(), 200, 300, &rects);
  EXPECT(rects.len >= 5 && rects.len <= 7);
}

TEST(text_block_selection_invalid_and_infinite_bands) {
  String text;
  for (u32 i = 0; i < 20; i++) text.append("word ");
  text.append("\nsecond line\nthird");
  Block k(text.str(), 120);
  TextBlock& b = k.b;

  const f32 nan = __builtin_nanf("");
  const f32 inf = __builtin_inff();
  struct Band {
    f32 y0, y1;
  };
  const Band empty[] = {
      {nan, nan}, {nan, 100.0f}, {0.0f, nan}, {24.0f, 24.0f}, {48.0f, 24.0f}, {inf, inf}, {-inf, -inf},
  };
  Array<Rect> rects;
  for (const Band& band : empty) {
    rects.clear();
    text_block_selection(&b, 0, b.size, band.y0, band.y1, &rects);
    EXPECT_EQ(rects.len, 0u);
  }

  Array<Rect> finite, unbounded;
  text_block_selection(&b, 0, b.size, -1e30f, 1e30f, &finite);
  text_block_selection(&b, 0, b.size, -inf, inf, &unbounded);
  REQUIRE(finite.len > 2u);
  REQUIRE_EQ(unbounded.len, finite.len);
  for (u32 i = 0; i < finite.len; i++) EXPECT(unbounded[i] == finite[i]);
}

TEST(text_block_selection_and_draw_nonfinite_clip) {
  Block blk("alpha beta gamma delta\nepsilon zeta eta theta\niota kappa lambda mu", 80);
  REQUIRE(blk.b.paras.len == 3u);
  REQUIRE(blk.b.height > blk.b.line_height * 3);

  const f32 nan = __builtin_nanf("");
  const f32 inf = __builtin_inff();
  Array<Rect> full;
  text_block_selection(&blk.b, 0, blk.b.size, 0, blk.b.height, &full);
  REQUIRE(full.len > 3u);

  struct Band {
    f32 y0, y1;
  };
  const Band bad_bands[] = {
      {nan, 100.0f}, {0.0f, nan}, {nan, nan}, {50.0f, 50.0f}, {80.0f, 20.0f}, {inf, inf}, {-inf, -inf},
  };
  Array<Rect> rects;
  for (const Band& band : bad_bands) {
    rects.clear();
    text_block_selection(&blk.b, 0, blk.b.size, band.y0, band.y1, &rects);
    EXPECT_EQ(rects.len, 0u);
  }
  rects.clear();
  text_block_selection(&blk.b, 0, blk.b.size, -inf, inf, &rects);
  EXPECT_EQ(rects.len, full.len);

  // Hit-testing with non-finite and extreme y.
  EXPECT_EQ(text_block_hit(&blk.b, {5.0f, nan}).index, text_block_hit(&blk.b, {5.0f, 0.0f}).index);
  EXPECT_EQ(text_block_hit(&blk.b, {5.0f, -inf}).index, text_block_hit(&blk.b, {5.0f, 0.0f}).index);
  EXPECT_EQ(text_block_hit(&blk.b, {5.0f, inf}).index, text_block_hit(&blk.b, {5.0f, blk.b.height + 100.0f}).index);
  EXPECT_EQ(text_block_hit(&blk.b, {5.0f, 1e20f}).index, text_block_hit(&blk.b, {5.0f, blk.b.height + 100.0f}).index);

  // Drawing with non-finite or empty clip emits zero quads.
  Atlas atlas_guard(256);
  GlyphAtlas& atlas = atlas_guard.a;
  gpu::DrawList dl;
  dl.reset();
  TextDraw base = {.origin = {4, 4}, .scale = 1, .color = rgba(0x202020ff)};
  REQUIRE(text_block_draw(&blk.b, &dl, &atlas, 1, base));
  u32 full_quads = dl.quads.len;
  REQUIRE(full_quads > 0u);

  const Rect bad_clips[] = {
      {0, nan, 200, 100}, {0, 0, 200, nan}, {nan, nan, nan, nan}, {0, 50, 200, 50},     {0, 80, 200, 20},
      {10, 0, 10, 100},   {80, 0, 20, 100}, {inf, 0, inf, 100},   {-inf, 0, -inf, 100},
  };
  for (const Rect& clip : bad_clips) {
    TextDraw d = base;
    d.clip = clip;
    dl.reset();
    EXPECT(text_block_draw(&blk.b, &dl, &atlas, 1, d));
    EXPECT_EQ(dl.quads.len, 0u);
  }
  {
    TextDraw d = base;
    d.clip = {-inf, -inf, inf, inf};
    dl.reset();
    EXPECT(text_block_draw(&blk.b, &dl, &atlas, 1, d));
    EXPECT_EQ(dl.quads.len, full_quads);
  }
}

TEST(text_boundaries_cluster_count) {
  EXPECT_EQ(cluster_count(""), 0u);
  EXPECT_EQ(cluster_count("abc"), 3u);
  EXPECT_EQ(cluster_count("e\xCC\x81\r\nx"), 3u);
  // Family ZWJ sequence is 1 cluster; invalid UTF-8 bytes are 1 cluster each.
  EXPECT_EQ(cluster_count("\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB!"), 2u);
  EXPECT_EQ(cluster_count("\xFF\xFE"), 2u);
}

// Random edits in a long paragraph: the spliced layout is the layout shaped from scratch (characters,
// flags, glyphs, intrinsic widths, lines), and most edits splice. In pre-wrap, break-spaces (a break
// opportunity after every space) and pre (no wrapping).
TEST(text_layout_splice_matches_a_full_shaping) {
  static const char* const kPieces[] = {"a", "word", " ", "  ", "the ", ", ", "e\xCC\x81", "\xF0\x9F\x91\x8D",
                                        "AV", "fi", "-", "\xE4\xB8\xAD", "x\ty", "(1)"};
  const ui::WhiteSpace kModes[] = {ui::WhiteSpace::PreWrap, ui::WhiteSpace::BreakSpaces, ui::WhiteSpace::Pre};
  for (ui::WhiteSpace mode : kModes) {
    String text;
    Rng rng;
    while (text.len() < 3000) text.append(cstr(kPieces[rng.below(IW_COUNT(kPieces))]));
    TextParams p;
    p.size = 16;
    p.line_height = 24;
    p.white_space = mode;
    p.overflow_wrap = ui::OverflowWrap::BreakWord;
    TextLayout* t = text_layout_new();
    text_layout_set(t, text.str(), p);
    text_max_content(t);
    u32 shapes = t->shapes;
    u32 failures = 0;
    for (u32 iter = 0; iter < 300 && failures < 3; iter++) {
      Str v = text.str();
      u32 from = cluster_snap(v, rng.below((u32)v.len() + 1), -1), to = from;
      if (rng.below(2)) to = cluster_snap(v, min((u32)v.len(), from + rng.below(12)), 1);
      String ins;
      if (rng.below(3)) ins.append(cstr(kPieces[rng.below(IW_COUNT(kPieces))]));
      String next;
      next.append(sub(v, 0, from));
      next.append(ins.str());
      next.append(sub(v, to));
      text_layout_splice(t, from, to, next.str(), p);
      text = move(next);
      TextLayout* r = text_layout_new();
      text_layout_set(r, text.str(), p);
      text_max_content(r);
      String why;
      if (t->chars.len != r->chars.len) why.appendf("chars %u vs %u; ", t->chars.len, r->chars.len);
      if (t->glyphs.len != r->glyphs.len) why.appendf("glyphs %u vs %u; ", t->glyphs.len, r->glyphs.len);
      for (u32 i = 0; i < min(t->chars.len, r->chars.len); i++) {
        const TextChar &a = t->chars[i], &b = r->chars[i];
        if (a.cp == b.cp && a.src == b.src && a.flags == b.flags) continue;
        why.appendf("char %u: cp %x/%x src %u/%u flags %x/%x; ", i, a.cp, b.cp, a.src, b.src, a.flags, b.flags);
        break;
      }
      for (u32 i = 0; i < min(t->glyphs.len, r->glyphs.len); i++) {
        const Glyph &a = t->glyphs[i], &b = r->glyphs[i];
        // Tab advances are the line layout's (written when lines are built).
        bool tab = a.flags & GlyphTab;
        if (a.id == b.id && a.flags == b.flags && a.ch == b.ch && (tab || a.advance == b.advance) && a.dx == b.dx &&
            a.dy == b.dy && t->faces[a.face].font == r->faces[b.face].font)
          continue;
        why.appendf("glyph %u: id %u/%u ch %u/%u adv %g/%g flags %x/%x; ", i, a.id, b.id, a.ch, b.ch, (f64)a.advance,
                    (f64)b.advance, a.flags, b.flags);
        break;
      }
      if (t->max_content != r->max_content || t->min_content != r->min_content)
        why.appendf("widths %g/%g %g/%g; ", (f64)t->max_content, (f64)r->max_content, (f64)t->min_content,
                    (f64)r->min_content);
      bool same = !why.len();
      if (same) {
        text_layout(t, 300);
        text_layout(r, 300);
        same = t->lines.len == r->lines.len;
        for (u32 i = 0; same && i < t->lines.len; i++)
          same = t->lines[i].char_start == r->lines[i].char_start && t->lines[i].width == r->lines[i].width;
        if (!same) why.append("lines differ");
      }
      EXPECTF(same, "white-space %d, edit %u: [%u, %u) <- \"%s\" differs from a full shaping: %s", (int)mode, iter,
              from, to, ins.c_str(), why.c_str());
      failures += !same;
      text_layout_free(r);
    }
    EXPECTF(t->splices > 200, "white-space %d: %u splices", (int)mode, t->splices);
    EXPECT(t->shapes - shapes < 100);
    text_layout_free(t);
  }
}

// A local layout frees what it holds, packed (one block the arrays view) or spliced (arrays of
// their own); a large paste's splice buffers do not stay with the thread.
TEST(text_layout_locals_and_large_splices_release_their_memory) {
  TextParams p;
  p.size = 16;
  p.line_height = 24;
  p.white_space = ui::WhiteSpace::PreWrap;
  {
    TextLayout local;
    local.fonts = fonts_system();
    text_layout_set(&local, "hello world", p);
    text_max_content(&local);
    EXPECT(local.block != nullptr);
  }
  {
    TextLayout local;
    local.fonts = fonts_system();
    text_layout_set(&local, "hello world", p);
    text_max_content(&local);
    EXPECT(text_layout_splice(&local, 5, 5, "hello, world", p) && local.splices == 1);
  }
  String big;
  big.append("a ");
  while (big.len() < 200002) big.append("x");
  big.append(" b");
  TextLayout* t = text_layout_new();
  text_layout_set(t, "a b", p);
  text_max_content(t);
  EXPECT(text_layout_splice(t, 2, 2, big.str(), p));
  EXPECT_EQ(t->splices, 1);
  EXPECT_EQ(t->glyphs.len, 200004);
  text_layout_free(t);
  EXPECTF(text_scratch_bytes() < (512u << 10), "%zu B of scratch kept", text_scratch_bytes());
}

// A field cleared to its placeholder shapes the placeholder whole, and its next character is shaped
// whole too. An edited layout keeps its buffers through those shapings: once warm, clearing and
// typing again allocates nothing. A long paste's capacity goes at the next full shaping of short text.
TEST(text_layout_edited_layout_keeps_its_buffers) {
  TextParams p;
  p.size = 16;
  p.line_height = 24;
  p.white_space = ui::WhiteSpace::Pre;
  TextLayout* t = text_layout_new();
  auto cycle = [&] {
    text_layout_set(t, "Search commands", p);
    text_max_content(t);
    text_layout_set(t, "d", p);
    text_max_content(t);
    text_layout_splice(t, 1, 1, "do", p);
    text_layout_splice(t, 2, 2, "dow", p);
    text_layout_splice(t, 2, 3, "do", p);
    text_layout_splice(t, 1, 2, "d", p);
  };
  cycle();
  cycle();
  u32 shapes = t->shapes, splices = t->splices;
  u64 allocs = heap_alloc_count();
  cycle();
  EXPECTF(heap_alloc_count() == allocs, "%llu allocations clearing and typing again",
          (unsigned long long)(heap_alloc_count() - allocs));
  EXPECT_EQ(t->shapes - shapes, 2u);
  EXPECT_EQ(t->splices - splices, 4u);
  text_layout_set(t, "Search commands", p);
  text_max_content(t);
  EXPECT(t->block == nullptr);
  String big;
  big.append("d");
  while (big.len() < 20001) big.append("x");
  splices = t->splices;
  text_layout_set(t, "d", p);
  text_max_content(t);
  text_layout_splice(t, 1, 1, big.str(), p);
  EXPECT_EQ(t->splices - splices, 1u);
  EXPECT(t->chars.cap > 4096 && t->glyphs.cap > 4096);
  text_layout_set(t, "Search commands", p);
  text_max_content(t);
  EXPECTF(t->chars.cap <= 4096 && t->glyphs.cap <= 4096, "kept %u characters and %u glyphs", t->chars.cap,
          t->glyphs.cap);
  text_layout_free(t);
}

// Typing in the middle of a 10k character paragraph: the splice, the line count, the lines.
TEST(text_layout_bench_splice_10k_paragraph) {
  static const char* const kWords[] = {"the", "quick", "brown", "fox", "jumps", "over", "lazy", "dog", "inkwell"};
  String text;
  Rng rng;
  while (text.len() < 10000) {
    if (text.len()) text.append(' ');
    text.append(cstr(kWords[rng.below(IW_COUNT(kWords))]));
  }
  TextParams p;
  p.size = 14;
  p.line_height = 20;
  p.white_space = ui::WhiteSpace::PreWrap;
  p.overflow_wrap = ui::OverflowWrap::BreakWord;
  TextLayout* t = text_layout_new();
  text_layout_set(t, text.str(), p);
  text_layout(t, 576);
  u32 at = 5000;
  while (text.str()[at] == ' ') at++;
  u32 reps = IW_DEBUG ? 50 : 2000;
  String next;
  f64 splice_us = 1e30, count_us = 1e30, lines_us = 1e30;
  for (u32 run = 0; run < (IW_DEBUG ? 1u : 5u); run++) {
    f64 s = 0, c = 0, l = 0;
    for (u32 i = 0; i < reps; i++) {
      bool insert = i % 2 == 0;
      next.clear();
      next.append(sub(text.str(), 0, at));
      if (insert) next.append("x");
      next.append(sub(text.str(), insert ? at : at + 1));
      u64 t0 = time_ns();
      text_layout_splice(t, at, insert ? at : at + 1, next.str(), p);
      u64 t1 = time_ns();
      text_height(t, 576);
      u64 t2 = time_ns();
      text_layout(t, 576);
      u64 t3 = time_ns();
      s += (f64)(t1 - t0);
      c += (f64)(t2 - t1);
      l += (f64)(t3 - t2);
      text = move(next);
      next = String();
    }
    splice_us = min(splice_us, s * 1e-3 / reps);
    count_us = min(count_us, c * 1e-3 / reps);
    lines_us = min(lines_us, l * 1e-3 / reps);
  }
  EXPECT_EQ(t->shapes, 1u);
  if (test::verbose())
    printf("  typing in a 10k paragraph: splice %.2f us, line count %.2f us, lines %.2f us (%u lines)\n", splice_us,
           count_us, lines_us, t->lines.len);
  text_layout_free(t);
}

}  // namespace iw::test_text_block
