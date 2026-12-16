#include "test.h"
#include "test_text_data.h"
#include "text/colr_cpu_private.h"
#include "text/internal/colr_rgba_page.h"

// Defined in test_text.cpp (the tests_text unit).
namespace iw::test_text { u32 table_offset(const Array<u8>& file, u32 tag); }

namespace iw::text::detail {
struct ColrPageBakerTestAccess {
  static u32 entries(const ColrPageBaker& b) { return b.masks_.glyphs.len; }
  static u32 capacity(const ColrPageBaker& b) { return b.masks_.glyphs.cap; }
};
}  // namespace iw::text::detail

namespace iw::test_colr_rgba_page {

// Glyph 3 paints a palette-colored ring and then a foreground disc.
constexpr u8 layers[] = {0,0, 0,1, 0,0,0,14, 0,0,0,20, 0,2,
                         0,3, 0,0, 0,2, 0,1, 0,0, 0,2, 255,255};
constexpr u8 colors[] = {0,0, 0,1, 0,2, 0,2, 0,0,0,16, 0,0, 0,1,
                         0,0,255,255, 0,255,0,255};
constexpr Slice<const u8> colr{layers, sizeof layers}, cpal{colors, sizeof colors};
constexpr text::detail::ColrPageRequest ring{41, {0, -64, 80, 8}, 3, 0, rgba(0x0000ff80), 100};

struct Face {
  text::Font font;
  explicit Face(Slice<const u8> data = {test_text::kCffFont, sizeof test_text::kCffFont}) {
    IW_CHECK(text::font_init(&font, data.data, data.len));
  }
  ~Face() { text::font_unload(&font); }
};

TEST(colr_rgba_page_matches_ordered_layers_at_natural_size) {
  Face f;
  test_gpu::Canvas c{gpu::create_cpu_backend(nullptr, {.threads = 1}), 80, 72};
  text::ColorGlyphPage page(*c.backend);
  text::GlyphAtlas masks;
  text::atlas_init(&masks, 256, 256);
  text::atlas_upload(&masks, c.backend);
  gpu::DrawList dl;
  dl.reset();
  dl.clear = {};
  REQUIRE(text::detail::emit_colr_cpu(&dl, &masks, f.font, colr, cpal, 3, 0,
                                      rgba(0x0000ff80), 100, 0, 0, {0, 64}));
  text::atlas_upload(&masks, c.backend);
  c.render(dl);
  Array<u8> expected;
  expected.append(c.px.data, c.px.len);
  text::atlas_destroy(&masks);

  text::detail::ColrPageBaker baker;
  RectI uv;
  REQUIRE(baker.bake(page, f.font, colr, cpal, ring, &uv));
  REQUIRE_EQ(uv, page.find(ring.key));
  REQUIRE(uv.w() == 80 && uv.h() == 72);
  const auto tex = page.upload();
  REQUIRE(tex);
  dl.reset();
  dl.clear = {};
  dl.image({0, 0, 80, 72}, uv, tex);
  c.render(dl);
  EXPECT(!memcmp(expected.data, c.px.data, expected.len));
  EXPECT_EQ(c.at(11, 62), rgb(0xff0000));
  EXPECT_EQ(c.at(40, 60), rgb(0x7f0080));
  EXPECT_EQ(c.at(40, 34), rgba(0x00008080));
  EXPECT_EQ(dl.quads.len, 1u);
  text::detail::ColrPageBaker cold_scratch;
  const u64 before = heap_alloc_count();
  const u64 bytes_before = iw_test_colr_readback_bytes;
  RectI hit;
  REQUIRE(cold_scratch.bake(page, f.font, colr, cpal, ring, &hit));
  EXPECT_EQ(heap_alloc_count(), before);
  EXPECT_EQ(iw_test_colr_readback_bytes, bytes_before);
  EXPECT_EQ(hit, uv);

  auto green = ring;
  green.key++;
  green.palette = 1;
  green.foreground = rgba(0xff000080);
  REQUIRE(baker.bake(page, f.font, colr, cpal, green, &hit));
  REQUIRE(!overlaps(uv, hit));
  REQUIRE_EQ(page.upload(), tex);
  dl.reset();
  dl.clear = {};
  dl.image({0, 0, 80, 72}, hit, tex);
  c.render(dl);
  EXPECT_EQ(c.at(11, 62), rgb(0x00ff00));
  EXPECT_EQ(c.at(40, 60), rgb(0x807f00));
  EXPECT_EQ(c.at(40, 34), rgba(0x80000080));
}

TEST(colr_rgba_page_rejects_without_publishing_a_prefix) {
  Face f;
  ui::test_images_ui::ImageTestBackend backend;
  text::ColorGlyphPage page(backend);
  text::detail::ColrPageBaker baker;
  RectI out;
  u8 broken[sizeof layers];
  memcpy(broken, layers, sizeof layers);
  broken[25] = 255;  // invalid final glyph
  u8 many[20 + 4 * 33] = {};
  memcpy(many, layers, 20);
  many[13] = many[19] = 33;
  const Slice<const u8> rejected[] = {{}, {broken, sizeof broken}, {many, sizeof many}};
  for (auto bytes : rejected) {
    EXPECT(!baker.bake(page, f.font, bytes, cpal, ring, &out));
    EXPECT(out.empty() && page.find(ring.key).empty());
  }
  auto no_ink = ring;
  no_ink.foreground.a = 0;
  u8 transparent[sizeof colors];
  memcpy(transparent, colors, sizeof colors);
  transparent[19] = 0;
  REQUIRE(baker.bake(page, f.font, colr, {transparent, sizeof transparent}, no_ink, &out));
  EXPECT(out.empty() && page.find(ring.key).empty());
  auto crop = ring;
  crop.cell = {0, -64, 12, 8};
  EXPECT(!baker.bake(page, f.font, colr, cpal, crop, &out));
  EXPECT(out.empty() && page.find(ring.key).empty());
  EXPECT_EQ(page.upload(), 0u);
  EXPECT_EQ(backend.uploads, 0u);
  REQUIRE(baker.bake(page, f.font, colr, cpal, ring, &out));
  REQUIRE(!out.empty());
  REQUIRE(page.upload());
  EXPECT_EQ(backend.uploads, 1u);
}

TEST(colr_rgba_page_does_not_publish_evicted_layer_masks) {
  Face f;
  ui::test_images_ui::ImageTestBackend backend;
  text::ColorGlyphPage page(backend);
  text::detail::ColrPageBaker baker;
  // Eight large, overlapping rings share geometry but not luminance buckets.
  // Their output fits the cell; their distinct masks cannot coexist in one plot.
  u8 rings[20 + 4 * 8] = {};
  memcpy(rings, layers, 20);
  rings[13] = rings[19] = 8;
  u8 palette[14 + 4 * 8] = {0,0, 0,8, 0,1, 0,8, 0,0,0,14, 0,0};
  for (u8 i = 0; i < 8; ++i) {
    rings[21 + 4*i] = 1;
    rings[23 + 4*i] = i;
    u8* ink = palette + 14 + 4*i;
    ink[0] = ink[1] = ink[2] = (u8)(i * 36);
    ink[3] = 255;
  }
  auto large = ring;
  large.px = 254;
  large.cell = {0, -160, 180, 0};
  RectI uv;
  EXPECT(!baker.bake(page, f.font, {rings, sizeof rings}, {palette, sizeof palette}, large, &uv));
  EXPECT(uv.empty() && page.find(large.key).empty());
  EXPECT_EQ(page.upload(), 0u);
  REQUIRE(baker.bake(page, f.font, colr, cpal, ring, &uv));
  REQUIRE(!uv.empty());
}

TEST(colr_rgba_page_rejects_failed_mask_after_real_ink) {
  Face f;
  ui::test_images_ui::ImageTestBackend backend;
  text::ColorGlyphPage page(backend);
  text::detail::ColrPageBaker baker;
  RectI uv;
  u8 ring_and_space[sizeof layers];
  memcpy(ring_and_space, layers, sizeof layers);
  ring_and_space[25] = 4;  // a valid empty outline, not transparent paint
  Slice<const u8> stack{ring_and_space, sizeof ring_and_space};
  iw_test_refuse_mask = 4;
  bool handled = baker.bake(page, f.font, stack, cpal, ring, &uv);
  iw_test_refuse_mask = -1;
  EXPECT(!handled && uv.empty());
  EXPECT(page.find(ring.key).empty());
  EXPECT_EQ(page.upload(), 0u);
  EXPECT_EQ(backend.uploads, 0u);
  REQUIRE(baker.bake(page, f.font, stack, cpal, ring, &uv));
  REQUIRE(!uv.empty() && page.find(ring.key) == uv);
  REQUIRE(page.upload());
  EXPECT_EQ(backend.uploads, 1u);
}

TEST(colr_rgba_page_unplaceable_cell_skips_bakes_but_handles_empty) {
  Face f;
  ui::test_images_ui::ImageTestBackend backend;
  text::ColorGlyphPage page(backend);
  text::detail::ColrPageBaker baker;
  u8 stripe[254 * 4] = {};
  REQUIRE(!page.insert(99, {1, 254}, {stripe, sizeof stripe}).empty());
  const bool fits_edge = page.can_fit({252, 1});
  EXPECT_EQ(!page.insert(98, {252, 1}, {stripe, 252 * 4}).empty(), fits_edge);
  auto large = ring;
  large.cell = {0, -100, 254, 154};
  RectI uv;
  auto start = iw_test_colr_readback_bytes;
  for (int i = 0; i < 2; ++i) {
    EXPECT(!baker.bake(page, f.font, colr, cpal, large, &uv));
    EXPECT(uv.empty() && page.find(large.key).empty());
  }
  EXPECT_EQ(iw_test_colr_readback_bytes - start, 0u);
  EXPECT_EQ(text::detail::ColrPageBakerTestAccess::capacity(baker), 0u);
  u8 spaces[sizeof layers];
  memcpy(spaces, layers, sizeof layers);
  spaces[21] = spaces[25] = 4;
  EXPECT(baker.bake(page, f.font, {spaces, sizeof spaces}, cpal, large, &uv) && uv.empty());
  EXPECT(page.find(large.key).empty());
  // The rejection is about this cell, not permanent exhaustion of the page.
  REQUIRE(baker.bake(page, f.font, colr, cpal, ring, &uv));
  REQUIRE(!uv.empty());
}

TEST(colr_rgba_page_reused_face_id_does_not_reuse_old_masks) {
  test_gpu::Canvas c{gpu::create_cpu_backend(nullptr, {.threads = 1}), 80, 72};
  text::ColorGlyphPage page(*c.backend);
  text::detail::ColrPageBaker baker;
  RectI first, second;
  u16 reused;
  {
    Face f;
    reused = f.font.id;
    REQUIRE(baker.bake(page, f.font, colr, cpal, ring, &first));
  }
  {
    Array<u8> file;
    file.append(test_text::kCffFont, sizeof test_text::kCffFont);
    u32 head = test_text::table_offset(file, text::ot_tag('h', 'e', 'a', 'd'));
    REQUIRE(head && head + 20 <= file.len);
    file[head + 18] = 0x07;
    file[head + 19] = 0xd0;  // 2000 units per em, same glyph numbers, half-size outlines
    Face f(file.slice());
    f.font.id = reused;  // model wrap without initializing thousands of fonts
    auto req = ring;
    ++req.key;
    REQUIRE(baker.bake(page, f.font, colr, cpal, req, &second));
  }
  const auto tex = page.upload();
  REQUIRE(tex && !overlaps(first, second));
  gpu::DrawList dl;
  dl.reset();
  dl.clear = {};
  dl.image({0, 0, 80, 72}, first, tex);
  c.render(dl);
  EXPECT_EQ(c.at(50, 62), rgb(0xf60009));
  dl.reset();
  dl.image({0, 0, 80, 72}, second, tex);
  c.render(dl);
  EXPECT_EQ(c.at(50, 62), rgba(0));
  EXPECT_EQ(c.at(6, 62), rgb(0xff0000));
}

TEST(colr_rgba_page_empty_outlines_do_not_accumulate_scratch_entries) {
  Face f;
  ui::test_images_ui::ImageTestBackend backend;
  text::detail::ColrPageBaker baker;
  using Inspect = text::detail::ColrPageBakerTestAccess;
  u8 spaces[sizeof layers];
  memcpy(spaces, layers, sizeof layers);
  spaces[21] = spaces[25] = 4;
  for (int primed = 0; primed < 2; ++primed) {
    if (primed) {
      text::ColorGlyphPage prior(backend);
      RectI uv;
      REQUIRE(baker.bake(prior, f.font, colr, cpal, ring, &uv) && !uv.empty());
    }
    text::ColorGlyphPage page(backend);
    const u32 entries = Inspect::entries(baker), capacity = Inspect::capacity(baker);
    for (u32 i = 0; i < 32; ++i) {
      auto req = ring;
      req.key += i;
      req.sub = i % 4;
      req.px += (f32)(i / 4);
      RectI uv;
      REQUIRE(baker.bake(page, f.font, {spaces, sizeof spaces}, cpal, req, &uv));
      REQUIRE(uv.empty());
      if (i == 15 || i == 31) {
        EXPECT(Inspect::entries(baker) <= entries);
        EXPECT_EQ(Inspect::capacity(baker), capacity);
        if (test::verbose()) printf("  empty requests %u, %s workspace: %u entries / %u slots\n",
                                    i + 1, primed ? "primed" : "fresh", Inspect::entries(baker), Inspect::capacity(baker));
      }
    }
    EXPECT_EQ(page.upload(), 0u);
    EXPECT_EQ(backend.uploads, 0u);
  }
}

}  // namespace iw::test_colr_rgba_page
