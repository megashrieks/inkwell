// libFuzzer target: font files are untrusted input. Exercises the table directory (single fonts
// and collections), cmap lookups, advances, glyph outlines (simple and composite) and the path
// filler on whatever outlines come out.
//   build.bat fuzz / ./build.sh fuzz      build every fuzz/*_fuzz.cpp
//   tools\fuzz.ps1 -Target font            run it (seeds the corpus with system fonts)
#include "base/base.h"
#include "gfx/path.h"
#include "text/font.h"

using namespace iw;

namespace {

void exercise(const text::Font& f) {
  static const u32 kCodepoints[] = {0x00, 0x20, 0x41, 0x67, 0x7F, 0xE9, 0x3A9, 0x5D0, 0x4E2D, 0xF020, 0xFFFD, 0xFFFF,
                                    0x1F600, 0x10FFFF, 0x110000};
  for (u32 cp : kCodepoints) (void)text::font_glyph(f, cp);

  static u8 mask[64 * 64];
  gfx::Path path;
  f32 s = text::font_scale(f, 48);
  gfx::Xform m = {.a = s, .d = -s, .e = 8, .f = 52};
  u32 n = min<u32>(f.num_glyphs, 256);
  for (u32 g = 0; g < n; g++) {
    (void)text::font_advance(f, (u16)g);
    if (text::font_outline(f, (u16)g, &path)) gfx::fill_path(path, m, mask, 64, 64, 64);
  }
  (void)text::font_advance(f, 0xFFFF);
  (void)text::font_outline(f, 0xFFFF, &path);
}

// Metrics, names and the OpenType layout tables (GSUB single and ligature substitutions with their
// coverage, GPOS pair adjustments, the legacy kern table) over a short Latin run.
void exercise_layout(const text::Font& f) {
  (void)text::font_metrics(f);
  String name;
  static const u16 kNames[] = {1, 2, 4, 16, 17, 0xFFFF};
  for (u16 id : kNames) (void)text::font_name(f, id, &name);
  (void)text::font_family_name(f, &name);

  static const u32 kText[] = {'o', 'f', 'f', 'i', 'c', 'e', ' ', 'f', 'i', ' ', 'A', 'V', 'T', 'o', '1', '2'};
  constexpr u32 n = IW_COUNT(kText);
  u16 glyphs[n];
  for (u32 i = 0; i < n; i++) glyphs[i] = text::font_glyph(f, kText[i]);
  static const u32 kFeatures[] = {text::ot_tag('l', 'i', 'g', 'a'), text::ot_tag('t', 'n', 'u', 'm'),
                                  text::ot_tag('k', 'e', 'r', 'n'), text::ot_tag('c', 'a', 'l', 't')};
  Array<u64> cover;
  cover.resize((u32)f.num_glyphs / 64 + 1);
  u16 lookups[16];
  for (u32 gpos = 0; gpos < 2; gpos++) {
    for (u32 feature : kFeatures) {
      u32 count = text::font_feature_lookups(f, gpos != 0, text::ot_tag('l', 'a', 't', 'n'), feature, lookups, 16);
      for (u32 k = 0; k < count; k++) {
        if (!gpos) {
          memset(cover.data, 0, cover.len * sizeof(u64));
          text::font_lookup_coverage(f, lookups[k], cover.data);
          for (u32 i = 0; i < n; i++) {
            u16 out = 0;
            (void)text::font_substitute(f, lookups[k], glyphs + i, n - i, &out);
          }
        } else {
          for (u32 i = 0; i + 1 < n; i++) {
            text::PairAdjust pa;
            (void)text::font_pair_adjust(f, lookups[k], glyphs[i], glyphs[i + 1], &pa);
          }
        }
      }
    }
  }
  for (u32 i = 0; i + 1 < n; i++) (void)text::font_kern_pair(f, glyphs[i], glyphs[i + 1]);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  u32 fonts = text::font_count(data, size);
  // Collections hold several fonts: try the first two.
  for (u32 index = 0; index < 2 && index < max(fonts, 1u); index++) {
    text::Font f;
    if (!text::font_init(&f, data, size, index)) break;
    exercise(f);
    exercise_layout(f);
    text::font_unload(&f);
  }
  return 0;
}

#include "gfx/raster.cpp"
#include "text/font.cpp"
#include "base/base.cpp"
