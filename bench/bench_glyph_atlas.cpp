// bench_glyph_atlas: the glyph cache (text/glyph_atlas.h): emitting a laid out paragraph's glyph
// quads from the warm atlas (one hash lookup per glyph: what every text repaint costs), and
// rasterizing glyphs into an emptied atlas (what new text costs once).
#include "harness.h"
#include "text/fonts.h"
#include "text/text_layout.h"

using namespace iw;
using namespace iw::bench;
using iw::ui::TextLayout;

#if defined(_WIN32)
static void measure_glyph_cycles(Bench& b, const TextLayout* t, text::GlyphAtlas& atlas, gpu::DrawList& dl,
                                 const text::TextDraw& d);
#endif

static TextLayout* paragraph(text::FontCollection* fonts) {
  String para;
  static const char* const kWords[] = {"The", "quick", "brown", "fox", "jumps", "over", "the", "lazy", "dog", "while",
                                       "glyphs", "stay", "cached", "in", "plots", "of", "the", "atlas"};
  Rng rng;
  for (u32 w = 0; w < 200; w++) {
    if (w) para.append(' ');
    para.append(cstr(kWords[rng.below(IW_COUNT(kWords))]));
  }
  text::TextParams p;
  p.size = 15;
  p.line_height = 24;
  TextLayout* t = text::text_layout_new(fonts);
  text::text_layout_set(t, para.str(), p);
  text::text_layout(t, 640);
  return t;
}

BENCH(glyph_emit_paragraph) {
  text::FontCollection* fonts = text::fonts_system();
  TextLayout* t = paragraph(fonts);
  text::GlyphAtlas atlas;
  text::atlas_init(&atlas, 1024, 4096);
  gpu::DrawList dl;
  text::TextDraw d;
  d.color = rgb(0x18181B);
  dl.reset();
  text::text_draw(t, &dl, &atlas, 1, d);  // rasterizes once
  b.metric("glyphs", dl.quads.len);
  b.run([&] {
    dl.reset();
    text::atlas_begin_frame(&atlas);
    text::text_draw(t, &dl, &atlas, 1, d);
    b.count("quads", dl.quads.len);
  });
  b.metric("ns_per_glyph", b.stats.median / max(1u, dl.quads.len), "ns");
#if defined(_WIN32)
  if (!b.smoke) measure_glyph_cycles(b, t, atlas, dl, d);
#endif
  text::atlas_destroy(&atlas);
  text::text_layout_free(t);
}

BENCH(glyph_raster_paragraph) {
  text::FontCollection* fonts = text::fonts_system();
  TextLayout* t = paragraph(fonts);
  text::GlyphAtlas atlas;
  text::atlas_init(&atlas, 1024, 4096);
  gpu::DrawList dl;
  text::TextDraw d;
  d.color = rgb(0x18181B);
  u32 before = 0;
  b.run([&] {
    text::atlas_clear(&atlas);
    dl.reset();
    before = atlas.rasterized;
    text::text_draw(t, &dl, &atlas, 1, d);
    b.count("rasterized", atlas.rasterized - before);
  });
  b.metric("us_per_glyph", b.stats.median * 1e-3 / max(1u, atlas.rasterized - before), "us");
  text::atlas_destroy(&atlas);
  text::text_layout_free(t);
}

// Implementation files last (unity build).
#include "gfx/raster.cpp"
#include "text/font.cpp"
#include "text/fonts.cpp"
#include "codec/inflate.cpp"
#include "codec/png.cpp"
#include "codec/jpeg.cpp"
#include "codec/image.cpp"
#include "text/glyph_atlas.cpp"
#include "text/linebreak.cpp"
#include "text/bidi.cpp"
#include "text/shape.cpp"
#include "text/text_layout.cpp"
#include "gpu/gpu.cpp"
#include "unity_base.inc"

#if defined(_WIN32)
static void measure_glyph_cycles(Bench& b, const TextLayout* t, text::GlyphAtlas& atlas, gpu::DrawList& dl,
                                 const text::TextDraw& d) {
  // Separate from the wall timer: two kernel reads per batch, no reads inside the draw loop.
  constexpr u32 draws = 2048;
  HANDLE thread = GetCurrentThread();
  ULONG64 start, end;
  IW_CHECK(QueryThreadCycleTime(thread, &start));
  for (u32 i = 0; i < draws; i++) {
    dl.reset();
    text::atlas_begin_frame(&atlas);
    text::text_draw(t, &dl, &atlas, 1, d);
  }
  IW_CHECK(QueryThreadCycleTime(thread, &end));
  b.metric("cycles_per_glyph", (f64)(end - start) / (draws * dl.quads.len), "cycles");
}
#endif
#include "text/native_shape.cpp"
