#include "test.h"
#include "gpu_canvas.h"
#include "text/internal/color_glyph_page.h"

namespace iw::test_color_glyph_page {

TEST(color_glyph_page_magnification_matches_standalone_after_translation) {
  test_gpu::Canvas c{gpu::create_cpu_backend(nullptr, {.threads = 1}), 6, 2};
  text::ColorGlyphPage page(*c.backend);
  const u8 white[] = {255, 255, 255, 255};
  const RectI glyph = page.insert(1, {1, 1}, {white, sizeof white});
  const auto packed = page.upload();
  REQUIRE(packed && !glyph.empty());
  const auto standalone = c.backend->texture_create(1, 1, gpu::TexFormat::RGBA8);
  REQUIRE(standalone);
  c.backend->texture_update(standalone, {0, 0, 1, 1}, white, 1);
  gpu::DrawList dl;
  for (i32 h = 1; h <= 2; ++h) {
    dl.reset();
    dl.image({0, 0, 2, (f32)h}, {0, 0, 1, 1}, standalone);
    dl.image({2, 0, 4, (f32)h}, glyph, packed);
    dl.clip = dl.add_transform({1, 0, 0, 1, 2, 0});
    dl.image({2, 0, 4, (f32)h}, glyph, packed);
    c.render(dl);
    for (i32 y = 0; y < h; ++y) for (i32 x = 0; x < 2; ++x) {
      EXPECT_EQ(c.at(x, y), rgb(0xffffff));
      EXPECT_EQ(c.at(x + 2, y), c.at(x, y));
      EXPECT_EQ(c.at(x + 4, y), c.at(x, y));
    }
  }
  c.backend->texture_destroy(standalone);
}

TEST(color_glyph_page_shares_texture_and_preserves_rgba) {
  test_gpu::Canvas c{gpu::create_cpu_backend(nullptr, {.threads = 1}), 4, 2};
  text::ColorGlyphPage page(*c.backend);
  {
    const u8 a[] = {192, 31, 12, 255, 0, 100, 25, 128, 0, 0, 0, 0, 24, 48, 96, 255};
    REQUIRE(!page.insert(11, {2, 2}, {a, sizeof a}).empty());
  }
  const auto tex = page.upload();
  REQUIRE(tex);
  {
    const u8 b[] = {91, 23, 45, 255, 87, 67, 43, 255};
    REQUIRE(!page.insert(12, {1, 2}, {b, sizeof b}).empty());
  }
  REQUIRE_EQ(page.upload(), tex);
  const RectI first = page.find(11), second = page.find(12);
  REQUIRE(!first.empty() && !second.empty() && !overlaps(first, second));
  gpu::DrawList dl;
  dl.reset();
  dl.clear = rgb(0x204060);
  dl.image({0, 0, 2, 2}, first, tex);
  dl.image({3, 0, 4, 2}, second, tex);
  dl.image({2, 0, 3, 2}, {first.x1, first.y0, first.x1 + 1, first.y1}, tex);
  EXPECT_EQ(dl.batches.len, 1u);
  c.render(dl);
  const u32 expected[] = {0xc01f0c, 0x108449, 0x108449, 0x5b172d, 0x204060, 0x183060, 0x183060, 0x57432b};
  for (int i = 0; i < 8; ++i) EXPECT_EQ(c.at(i % 4, i / 4), rgb(expected[i]));
}

TEST(color_glyph_page_retries_without_eviction_or_warm_upload) {
  ui::test_images_ui::ImageTestBackend backend;
  {
    text::ColorGlyphPage page(backend);
    const u8 pixel[] = {7, 7, 7, 255};
    EXPECT(page.insert(1, {1, 1}, {pixel, 3}).empty());
    EXPECT(page.insert(1, {1, 1}, {nullptr, 4}).empty());
    EXPECT(page.insert(1, {0x7fffffff, 2}, {pixel, 4}).empty());
    EXPECT(page.find(1).empty());
    EXPECT_EQ(page.upload(), 0u);
    EXPECT_EQ(backend.live, 0u);

    constexpr i32 n = text::ColorGlyphPage::side - 2;
    Array<u8> bytes;
    bytes.resize(n * n * 4);
    const RectI full = page.insert(1, {n, n}, bytes.slice());
    REQUIRE_EQ(full, (RectI{1, 1, 1 + n, 1 + n}));
    backend.refuse = true;
    EXPECT_EQ(page.upload(), 0u);
    EXPECT_EQ(backend.uploads, 0u);
    backend.refuse = false;
    const auto tex = page.upload();
    REQUIRE(tex);
    EXPECT_EQ(backend.live, 1u);
    EXPECT_EQ(backend.uploads, 1u);

    EXPECT(page.insert(2, {1, 1}, {pixel, 4}).empty());
    EXPECT(page.find(2).empty());
    EXPECT_EQ(page.find(1), full);
    EXPECT_EQ(page.insert(1, {}, {}), full);
    EXPECT_EQ(page.upload(), tex);
    EXPECT_EQ(backend.uploads, 1u);
  }
  EXPECT_EQ(backend.live, 0u);
}

}  // namespace iw::test_color_glyph_page
