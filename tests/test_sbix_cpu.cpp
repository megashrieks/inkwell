#include "test.h"
#include "text/internal/sbix_cpu.h"
#include "text/internal/sbix_png.h"

namespace iw::test_sbix_cpu {

// Original 2x2 strike: green and half-alpha orange above transparent and slate.
constexpr u8 table[] = {
    0,1, 0,1, 0,0,0,1, 0,0,0,12, 0,16, 0,72, 0,0,0,12, 0,0,0,103,
    255,254, 0,1, 'p','n','g',' ',
    137,80,78,71,13,10,26,10, 0,0,0,13,'I','H','D','R',0,0,0,2,0,0,0,2,8,6,0,0,0,114,182,13,36,
    0,0,0,26,'I','D','A','T',120,156,99,96,253,206,253,255,100,170,102,3,195,127,70,115,6,113,85,235,
    255,0,63,171,6,139,196,96,138,12, 0,0,0,0,'I','E','N','D',174,66,96,130
};

TEST(sbix_cpu_draw_places_and_clips_premultiplied_texels) {
  test_gpu::Canvas c{gpu::create_cpu_backend(nullptr, {.threads = 1}), 6, 6};
  auto view = text::sbix::lookup(table, sizeof(table), 1, 0, 16);
  const auto pixels = decode_png(view);
  const Color bg = rgb(0x204060);
  for (int clipped = 0; clipped <= 1; ++clipped) {
    gpu::DrawList dl;
    dl.reset();
    dl.rect({0, 0, 6, 6}, bg);
    if (clipped) dl.clip = dl.add_clip({3, 0, 6, 3});
    auto tex = text::sbix::draw_cpu(*c.backend, dl, pixels, view.x, view.y, {4, 5});
    REQUIRE(tex);
    c.render(dl);
    c.backend->texture_destroy(tex);
    for (i32 y = 0; y < 6; ++y) for (i32 x = 0; x < 6; ++x) {
      Color expected = bg;
      if (!clipped && x == 2 && y == 2) expected = rgb(0x05f70b);
      if (x == 3 && y == 2) expected = rgb(0x755345); // (101,51,21) + background * 127/255
      if (!clipped && x == 3 && y == 3) expected = rgb(0x17253b);
      EXPECT_EQ(c.at(x, y), expected);
    }
  }
}

TEST(sbix_cpu_empty_leaves_ordinary_glyph_fallback) {
  test_gpu::Canvas c{gpu::create_cpu_backend(nullptr, {.threads = 1}), 3, 3};
  gpu::DrawList dl;
  dl.reset();
  u8 ink = 255;
  auto mask = c.backend->texture_create(1, 1, gpu::TexFormat::R8);
  c.backend->texture_update(mask, {0, 0, 1, 1}, &ink, 1);
  auto tex = text::sbix::draw_cpu(*c.backend, dl, {}, -2, 1, {1, 1});
  EXPECT(!tex);
  EXPECT_EQ(dl.quads.len, 0u);
  if (!tex) dl.glyph({1, 1, 2, 2}, {0, 0, 1, 1}, rgb(0xe1b223), mask);
  c.render(dl);
  c.backend->texture_destroy(mask);
  for (i32 y = 0; y < 3; ++y) for (i32 x = 0; x < 3; ++x)
    EXPECT_EQ(c.at(x, y), x == 1 && y == 1 ? rgb(0xe1b223) : rgb(0));
}

}  // namespace iw::test_sbix_cpu
