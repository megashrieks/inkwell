// bench_icons_raster: inkwell icons (ui/icons.h): rasterizing every icon at 16 px into an emptied
// atlas (decode, stroke, fill: what a new icon size costs once), and drawing them from the warm
// atlas (a cache lookup and a quad each: what every repaint costs).
#include "harness.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::bench;
using namespace iw::ui;

BENCH(icons_raster_all_16px) {
  text::GlyphAtlas atlas;
  text::atlas_init(&atlas, 2048, 4096);
  gpu::DrawList dl;
  b.metric("icons", kIconCount);
  b.run([&] {
    text::atlas_clear(&atlas);
    dl.reset();
    for (u32 id = 1; id <= kIconCount; id++) {
      f32 x = (f32)(id % 64) * 20, y = (f32)(id / 64) * 20;
      icon_draw(&dl, &atlas, 1, (IconId)id, {x, y, x + 16, y + 16}, rgb(0x18181B));
    }
    b.count("icons", kIconCount);
  });
  b.metric("us_per_icon", b.stats.median * 1e-3 / kIconCount, "us");
  text::atlas_destroy(&atlas);
}

BENCH(icons_draw_cached) {
  text::GlyphAtlas atlas;
  text::atlas_init(&atlas, 2048, 4096);
  gpu::DrawList dl;
  dl.reset();
  for (u32 id = 1; id <= kIconCount; id++) icon_draw(&dl, &atlas, 1, (IconId)id, {0, 0, 16, 16}, rgb(0x18181B));
  b.run([&] {
    dl.reset();
    text::atlas_begin_frame(&atlas);
    for (u32 id = 1; id <= kIconCount; id++) {
      f32 x = (f32)(id % 64) * 20, y = (f32)(id / 64) * 20;
      icon_draw(&dl, &atlas, 1, (IconId)id, {x, y, x + 16, y + 16}, rgb(0x18181B));
    }
    b.count("icons", kIconCount);
  });
  b.metric("ns_per_icon", b.stats.median / kIconCount, "ns");
  text::atlas_destroy(&atlas);
}

// Implementation files last (unity build).
#include "gfx/raster.cpp"
#include "gfx/stroke.cpp"
#include "gfx/svg.cpp"
#include "text/font.cpp"
#include "codec/inflate.cpp"
#include "codec/png.cpp"
#include "codec/jpeg.cpp"
#include "codec/image.cpp"
#include "text/glyph_atlas.cpp"
#include "ui/icons.cpp"
#include "gpu/gpu.cpp"
#include "unity_base.inc"
