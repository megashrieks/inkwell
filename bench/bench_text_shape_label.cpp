// bench_text_shape_label: shaping short UI labels (text_layout_set with a new text: white-space
// processing, font matching, shaping, break opportunities, intrinsic widths), what a changed
// button or row label costs. 256 distinct labels cycle, so every iteration shapes.
#include "harness.h"
#include "text/fonts.h"
#include "text/text_layout.h"

using namespace iw;
using namespace iw::bench;
using iw::ui::TextLayout;

BENCH(text_shape_label) {
  text::FontCollection* fonts = text::fonts_system();
  static char labels[256][48];
  u32 chars = 0;
  for (u32 i = 0; i < 256; i++) {
    static const char* const kWords[] = {"Save", "Open", "Settings", "Delete", "Release", "Account", "Profile", "Billing"};
    snprintf(labels[i], sizeof labels[i], "%s %s v1.%u", kWords[i % 8], kWords[(i / 8) % 8], i);
    chars += (u32)strlen(labels[i]);
  }
  text::TextParams p;
  p.size = 14;
  p.line_height = 20;
  TextLayout* t = text::text_layout_new(fonts);
  u32 k = 0;
  b.metric("avg_chars", (f64)chars / 256);
  b.run([&] {
    Str s = cstr(labels[k++ & 255]);
    text::text_layout_set(t, s, p);
    keep((u64)text::text_max_content(t));
    b.count("chars", (f64)s.len());
  });
  b.metric("ns_per_char", b.stats.median / ((f64)chars / 256), "ns");
  text::text_layout_free(t);
}

// An empty font collection still emits one invisible glyph per character for caret mapping.
BENCH(text_shape_no_font) {
  constexpr u32 n = 4096;
  Array<text::ShapeChar> chars;
  chars.resize(n);
  for (u32 i = 0; i < n; i++) chars[i] = {'a', i};
  text::ShapeParams params = {.fonts = text::fonts_create()};
  Array<text::FaceRef> faces;
  Array<text::Glyph> glyphs;
  b.run([&] {
    glyphs.clear();
    text::shape(params, chars.slice(), 0, &faces, opaque(&glyphs));
  });
  IW_CHECK(glyphs.len == n && glyphs.last().ch == n - 1 && glyphs.last().flags == text::GlyphInvisible);
  text::fonts_destroy(params.fonts);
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

// Isolate segment generation from shaping and line layout. Each four-glyph word starts a segment.
BENCH(text_build_segments) {
  constexpr u32 n = 4096;
  TextLayout t;
  t.chars.resize(n);
  t.glyphs.resize(n);
  for (u32 i = 0; i < n; i++) {
    t.chars[i] = {'a', i, (u8)(i % 4 ? 0 : text::CharBreak)};
    t.glyphs[i] = {.advance = 7, .ch = i};
  }
  b.run([&] { text::tlx::build_segments(opaque(&t)); });
  IW_CHECK(t.segments.len == n / 4 && t.segments.last().glyph_end == n && t.segments.last().width == 28);
}
#include "text/native_shape.cpp"
