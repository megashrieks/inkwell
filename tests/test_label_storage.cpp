// Included after the layout implementation to exercise the Mac line-box rule on every host.
#include "test.h"
#include "test_text_data.h"
#include "ui/footprint.h"

namespace iw::test_label_storage {

static void check_uniform_scratch(bool interior_space) {
  ui::TextLayout t;
  t.params.direction = text::Direction::Auto;
  for (u32 i = 0; i < 65536; ++i) t.chars.push({0x5D0, i * 2, text::CharCluster});
  if (interior_space) t.chars[32768].cp = ' ';
  Arena& a = scratch();
  usize saved = a.peak, start = a.pos;
  a.peak = start;
  {
    ArenaScope scope(a);
    text::tlx::resolve_bidi(&t, true);
  }
  usize extra = a.peak - start;
  a.peak = max(saved, a.peak);
  EXPECT_EQ(extra, 0u);
  EXPECT_EQ(t.uniform_level, 1u);
  EXPECT(t.bidi == nullptr);
}

TEST(bidi_review_uniform_resolver_scratch) { check_uniform_scratch(false); }
TEST(bidi_r2_interior_space_scratch) { check_uniform_scratch(true); }

TEST(bidi_review_compact_uniform_label) {
  ui::TextLayout t;
  t.fonts = text::fonts_system();
  text::TextParams p;
  p.direction = text::Direction::Auto;
  text_layout_set(&t, "\xD7\x90\xD7\x91", p);
  text::text_max_content(&t);
  Rect ink{};
  EXPECT(text::label_internal::single_label_ink(&t, 200, &ink));
  text::TextLine line;
  auto painted = text::label_internal::paint_lines(&t, 200, &line);
  EXPECT_EQ(t.lines.cap, 0u);
  REQUIRE(painted.data == &line);
  EXPECT_NEAR(ink.x1, 200, 0.01);
  REQUIRE_EQ(line.run_end - line.run_start, 1u);
  auto r = text_visual_run(&t, line, line.run_start);
  EXPECT_EQ(r.level, 1);
  EXPECT_NEAR(r.x + r.width, 200, 0.01);
}

TEST(bidi_layout_label_remeasure) {
  using namespace ui;
  Runtime rt;
  Style style;
  style.text.direction = text::Direction::Auto;
  Element label;
  label.tag = Tag::Text;
  label.rect = {0, 0, 200, 32};
  label.style = &style;
  text::TextLine single;
  label.text = "abc";
  rt.measure_text(&label, kMaxContent);
  rt.text_ink(&label);
  TextLayout* t = label.text_layout;
  EXPECT(text::label_internal::paint_lines(t, 200, &single).data == &single);
  label.text = "\xD7\x90 abc";
  rt.measure_text(&label, kMaxContent);
  rt.text_ink(&label);
  auto lines = text::label_internal::paint_lines(t, 200, &single);
  REQUIRE_EQ(lines.len, 1u);
  EXPECT(lines.data != &single);
  const auto& line = lines[0];
  REQUIRE_EQ(line.run_end - line.run_start, 2u);
  EXPECT_EQ(text_visual_run(t, line, line.run_start).glyph_start, 2u);
  EXPECT_NEAR(line.x + line.width, 200, 0.01);
  text::text_layout_free(t);
}

TEST(label_storage_positioned_compact_resize_and_detach) {
  using namespace ui;
  Style style;
  style.text.align = TextAlign::Right;
  Element el;
  el.tag = Tag::Text;
  el.text = "Right aligned";
  el.style = &style;
  {
    Runtime owner;
    owner.measure_text(&el, kMaxContent);
    TextLayout* t = el.text_layout;
    text::TextDraw d;
    gpu::DrawList compact, full;
    const f32 widths[] = {200, 260};
    for (f32 width : widths) {
      el.rect = {0, 0, width, 32};
      owner.text_ink(&el);
      text::TextLine line;
      auto lines = text::label_internal::paint_lines(t, width, &line);
      REQUIRE(lines.data == &line);
      TextLayout ref;
      ref.fonts = t->fonts;
      text::text_layout_set(&ref, el.text, t->params);
      text::text_layout(&ref, width);
      full.reset();
      REQUIRE(text::text_draw(&ref, &full, &owner.atlas, 1, d));
      REQUIRE(full.quads.len > 0);
      for (u32 pass = 0; pass < 3; pass++) {
        text::atlas_begin_frame(&owner.atlas);
        compact.reset();
        u32 before = owner.atlas.lookups;
        REQUIRE(text::label_internal::draw_lines(t, lines, &compact, &owner.atlas, 1, d));
        REQUIRE_EQ(compact.quads.len, full.quads.len);
        EXPECT(!memcmp(compact.quads.data, full.quads.data, full.quads.len * sizeof(gpu::Quad)));
        if (pass == 2) EXPECT_EQ(owner.atlas.lookups, before);
      }
      EXPECT_EQ(t->lines.cap, 0u);
    }
  }
  // The pooled layout and its admitted run outlive the atlas and runtime.
  text::text_layout_free(el.text_layout);
}

TEST(label_storage_paint_line_matches_layout_after_remeasure) {
  using namespace ui;
  Runtime rt;
  Style style;
  style.text.white_space = WhiteSpace::PreWrap;
  style.text.align = TextAlign::Right;
  Element el;
  el.tag = Tag::Text;
  el.style = &style;
  el.rect = {0, 0, 220, 32};
  el.text = "First";
  rt.measure_text(&el, kMaxContent);
  rt.text_ink(&el);
  el.text = "Second label   ";
  rt.measure_text(&el, kMaxContent);
  rt.text_ink(&el);
  text::TextLine single;
  TextLayout* t = el.text_layout;
  auto painted = text::label_internal::paint_lines(t, el.rect.w(), &single);
  EXPECT(painted.data == &single);
  TextLayout reference;
  reference.fonts = t->fonts;
  text::text_layout_set(&reference, el.text, t->params);
  text::text_layout(&reference, el.rect.w());
  EXPECT_EQ(reference.lines.len, 1u);
  if (reference.lines.len == 1) {
    const auto& full = reference.lines[0];
    EXPECT_EQ(single.content_end, full.content_end);
    EXPECT_EQ(single.glyph_end, full.glyph_end);
    EXPECT_EQ(single.width, full.width);
    EXPECT_EQ(single.x, full.x);
    EXPECT_EQ(single.baseline, full.baseline);
  }
  el.text = "one\tcolumn";
  rt.measure_text(&el, kMaxContent);
  rt.text_ink(&el);
  painted = text::label_internal::paint_lines(t, el.rect.w(), &single);
  EXPECT_EQ(painted.len, 1u);
  EXPECT(painted.data == t->lines.data);
  text::text_layout_free(t);
}

TEST(label_storage_growing_same_labels_bounds_retained_bytes) {
  using namespace ui;
  constexpr u32 count = 1000;
  Runtime rt;
  Style style;
  Element labels[count];
  char name[64];
  memset(name, 'a', sizeof name);
  // Warm the same shaping path at the maximum length. Prime every label's owned text buffer
  // and layout without shaping it, so neither its string growth nor a cold font is charged.
  Element warm;
  warm.tag = Tag::Text;
  warm.style = &style;
  warm.text = Str(name, sizeof name);
  rt.measure_text(&warm, kMaxContent);
  text::text_layout_free(warm.text_layout);
  for (Element& e : labels) {
    e.tag = Tag::Text;
    e.style = &style;
    e.text = Str(name, sizeof name);
    runtime_detail::prepare_text(rt, &e);
  }
  auto heap0 = heap_use();
  u64 arena0 = arena_committed_bytes(), pool0 = rt.label_store->pool.reserved;
  u64 all_sizes = 0;
  for (u32 n = 32; n <= 64; ++n) {
    u64 payload = 0;
    for (Element& e : labels) {
      e.text = Str(name, n);
      rt.measure_text(&e, kMaxContent);
      auto* t = e.text_layout;
      payload += text::tlx::block_bytes(t->faces) + text::tlx::block_bytes(t->glyphs) +
                 text::tlx::block_bytes(t->chars) + text::tlx::block_bytes(t->segments);
    }
    all_sizes += payload;
    if (n != 32 && n != 64) continue;
    auto heap = heap_use();
    u64 arena = arena_committed_bytes(), pool = rt.label_store->pool.reserved - pool0;
    u64 retained = heap.live + arena - heap0.live - arena0;
    if (test::verbose())
      printf("  %u chars: heap_delta=%lld arena_delta=%lld retained=%llu exact=%d slab_delta=%llu "
             "packed_live=%llu sum_of_packed_sizes=%llu\n", n, (long long)(heap.live - heap0.live),
             (long long)(arena - arena0), (unsigned long long)retained, (int)heap.exact,
             (unsigned long long)pool, (unsigned long long)payload, (unsigned long long)all_sizes);
    // At most an initial cohort plus the current one and two slab tails, not 33 cohorts.
    u64 budget = 2 * payload + 128 * 1024;
    EXPECT(pool <= budget);
    if (heap.exact && heap0.exact) EXPECTF(retained <= budget, "%llu live bytes, budget %llu",
                                           (unsigned long long)retained, (unsigned long long)budget);
  }
  for (Element& e : labels) text::text_layout_free(e.text_layout);
}

TEST(label_storage_many_short_labels_limit_slab_slack) {
  using namespace ui;
  Runtime rt;
  Style style;
  Element el;
  el.tag = Tag::Text;
  el.style = &style;
  TextLayout* layouts[4096];
  u64 payload = 0;
  for (u32 i = 0; i < IW_COUNT(layouts); ++i) {
    char name[32];
    int n = snprintf(name, sizeof name, "Item %u active", i);
    el.text = Str(name, (usize)n);
    rt.measure_text(&el, kMaxContent);
    layouts[i] = el.text_layout;
    payload += sizeof(TextLayout) + el.text_layout->block_size;
    el.text_layout = nullptr;
  }
  // Allow two 64 KiB slabs for alignment and the unfinished tail, not slack per label.
  u64 reserved = rt.label_store->pool.reserved;
  EXPECTF(reserved <= payload + 128 * 1024, "%llu reserved for %llu payload",
          (unsigned long long)reserved, (unsigned long long)payload);
  for (TextLayout* t : layouts) text::text_layout_free(t);
}

TEST(label_storage_mac_metrics_do_not_decode_names_per_size) {
  u8 bytes[sizeof(test_text::kCffFont)];
  memcpy(bytes, test_text::kCffFont, sizeof bytes);
  text::Font f;
  REQUIRE(text::font_init(&f, bytes, sizeof bytes));
  u32 at = f.name;
  // A single ASCII family record in our private font.
  const u8 table[] = {0, 0, 0, 1, 0, 18, 0, 1, 0, 0, 0, 0, 0, 1, 0, 5, 0, 0, 'T', 'i', 'm', 'e', 's'};
  REQUIRE(f.name_len >= sizeof table);
  text::font_unload(&f);
  memcpy(bytes + at, table, sizeof table);
  for (int pass = 0; pass < 2; ++pass) {
    if (pass) memcpy(bytes + at + 18, "Other", 5);
    REQUIRE(text::font_init(&f, bytes, sizeof bytes));
    auto m = text::font_metrics(f, text::MetricsRule::Mac);
    u64 before = heap_alloc_count();
    for (u32 size = 14; size <= 30; ++size) {
      f32 a, d, g, k = (f32)size / f.upem;
      text::tlx::face_metrics<text::MetricsRule::Mac>(f, (f32)size, &a, &d, &g);
      f32 expected = roundf(m.ascent * k);
      if (!pass) expected += floorf((expected + roundf(m.descent * k)) * 0.15f + 0.5f);
      EXPECT_EQ(a, expected);
    }
    EXPECT_EQ(heap_alloc_count() - before, 0u);
    text::font_unload(&f);
  }
}

TEST(label_storage_multiline_ink_bounds_probe_work) {
  using namespace ui;
  Runtime rt;
  Style style;
  style.text.white_space = WhiteSpace::Pre;
  style.text.align = TextAlign::Right;
  String lines;
  lines.append("x");
  for (u32 i = 1; i < 1000; ++i) lines.append("\nxy");
  Element el;
  el.tag = Tag::Text;
  el.text = lines.str();
  el.style = &style;
  el.rect = {0, 0, 300, 10};
  rt.measure_text(&el, kMaxContent);
  u64 before = iw_test_line_segment_visits;
  Rect ink = rt.text_ink(&el);
  u64 visits = iw_test_line_segment_visits - before;
  EXPECT_EQ(el.text_layout->lines.len, 1000u);
  EXPECT(ink.y1 > 1000);
  EXPECT_EQ(ink, rt.text_ink(&el));  // the retained lines are the reference
  EXPECTF(visits <= el.text_layout->segments.len + 2, "%llu visits for %u segments",
          (unsigned long long)visits, el.text_layout->segments.len);
  text::text_layout_free(el.text_layout);
}

TEST(label_storage_footprint_of_surviving_labels) {
  using namespace ui;
  Style style;
  Element first, second;
  Element* labels[] = {&first, &second};
  for (Element* e : labels) {
    e->tag = Tag::Text;
    e->text = "Ready";
    e->style = &style;
  }
  auto report = [&](Runtime& rt, u64& one, u64& two) {
    rt.doc.root = &first;
    Footprint f;
    footprint(&rt, &f);
    one = f.text;
    append_child(&first, &second);
    footprint(&rt, &f);
    two = f.text;
    remove_child(&second);
    rt.doc.root = nullptr;
  };
  u64 one, two, surviving_one, surviving_two;
  {
    Runtime owner;
    owner.measure_text(&first, kMaxContent);
    owner.measure_text(&second, kMaxContent);
    second.text = "Ready for another assignment";
    owner.measure_text(&second, kMaxContent);
    report(owner, one, two);
    // Its layout object is pooled, but its replacement shaping is owned separately.
    EXPECT_EQ(two - one, text::text_layout_bytes(second.text_layout) - sizeof(TextLayout));
  }
  Runtime borrower;
  borrower.measure_text(&first, kMaxContent);
  borrower.measure_text(&second, kMaxContent);
  report(borrower, surviving_one, surviving_two);
  EXPECT_EQ(surviving_one, one);
  EXPECT_EQ(surviving_two, two);
  text::text_layout_free(first.text_layout);
  text::text_layout_free(second.text_layout);
}

TEST(text_copy_run_empty_block) {
  using namespace ui;
  // Direct copy_run on an empty layout (n == 0, block == nullptr) must not call memcpy with null.
  TextLayout empty_src, empty_dst;
  REQUIRE(empty_src.block == nullptr && empty_dst.block == nullptr);
  text::tlx::copy_run(&empty_dst, &empty_src);
  EXPECT(empty_dst.block == nullptr);
  EXPECT_EQ(empty_dst.faces.len, 0u);
  EXPECT_EQ(empty_dst.glyphs.len, 0u);
  EXPECT_EQ(empty_dst.chars.len, 0u);
  EXPECT_EQ(empty_dst.segments.len, 0u);

  // Copying an empty layout over a previously shaped layout keeps dst valid and leak-free.
  TextLayout populated;
  populated.fonts = text::fonts_system();
  text::text_layout_set(&populated, "non-empty", text::TextParams{});
  text::text_max_content(&populated);
  REQUIRE(populated.block != nullptr);
  text::tlx::copy_run(&populated, &empty_src);
  EXPECT_EQ(populated.faces.len, 0u);
  EXPECT_EQ(populated.glyphs.len, 0u);
  EXPECT_EQ(populated.chars.len, 0u);
  EXPECT_EQ(populated.segments.len, 0u);

  // End-to-end empty labels through Runtime run cache.
  Runtime rt;
  Style style;
  Element a, b;
  a.tag = b.tag = Tag::Text;
  a.text = b.text = "";
  a.style = b.style = &style;
  rt.measure_text(&a, kMaxContent);
  rt.measure_text(&b, kMaxContent);
  EXPECT_EQ(text::text_max_content(a.text_layout), 0.0f);
  EXPECT_EQ(text::text_max_content(b.text_layout), 0.0f);
  text::text_layout_free(a.text_layout);
  text::text_layout_free(b.text_layout);
}

}  // namespace iw::test_label_storage
