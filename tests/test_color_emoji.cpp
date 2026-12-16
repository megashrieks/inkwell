// Color emoji (#275): COLR/CPAL layers, CBDT/CBLC and sbix strikes drawn from an RGBA atlas, and the
// color emoji fallback. Fonts are hand built from the self-drawn CFF fixture plus small color tables.
#include "test.h"
#include "test_text_data.h"
#include "gpu_canvas.h"
#include "codec/deflate.h"
#include "codec/png.h"
#include "text/colr_v0_private.h"
#include "text/glyph_atlas.h"
#include "text/label_store.h"
#include "text/positioned_glyph_cache.h"
#include "text/text_layout.h"

namespace iw::test_color_emoji {

using text::ot_tag;

void put16(Array<u8>& a, u32 v) {
  a.push((u8)(v >> 8));
  a.push((u8)v);
}
void put32(Array<u8>& a, u32 v) {
  put16(a, v >> 16);
  put16(a, v & 0xFFFF);
}
void set16(u8* p, u32 v) {
  p[0] = (u8)(v >> 8);
  p[1] = (u8)v;
}
void set32(u8* p, u32 v) {
  p[0] = (u8)(v >> 24);
  p[1] = (u8)(v >> 16);
  p[2] = (u8)(v >> 8);
  p[3] = (u8)v;
}
u32 get32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

// 3 x 1 RGBA PNG (filter 0): (5,247,11,255), (201,101,41,128), (255,1,55,0).
constexpr u8 kPng[] = {
    0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a, 0,0,0,13,'I','H','D','R',
    0,0,0,3, 0,0,0,1, 8,6,0,0,0, 0x1b,0xe0,0x14,0xb4,
    0,0,0,21,'I','D','A','T', 0x78,0x9c,0x63,0x60,0xfd,0xce,0xfd,0xff,0x64,0xaa,0x66,
    0xc3,0x7f,0x46,0x73,0x06,0x00,0x25,0x39,0x05,0x15, 0x4a,0x43,0x0b,0xa5,
    0,0,0,0,'I','E','N','D',0xae,0x42,0x60,0x82};

u32 adler32(Slice<const u8> s) {
  u32 a = 1, b = 0;
  for (u8 c : s) {
    a = (a + c) % 65521;
    b = (b + a) % 65521;
  }
  return b << 16 | a;
}
void png_chunk(Array<u8>& png, const char* type, const Array<u8>& body) {
  put32(png, body.len);
  u32 at = png.len;
  png.append((const u8*)type, 4);
  png.append(body.data, body.len);
  put32(png, codec::crc32(0, png.data + at, 4 + (usize)body.len));
}
// An opaque green w x h RGBA PNG.
Array<u8> make_png(u32 w, u32 h) {
  Array<u8> raw;
  for (u32 y = 0; y < h; y++) {
    raw.push(0);
    for (u32 x = 0; x < w; x++) {
      const u8 texel[] = {5, 247, 11, 255};
      raw.append(texel, 4);
    }
  }
  Array<u8> packed;
  codec::deflate(raw.slice(), &packed, 1);
  Array<u8> z;
  z.push(0x78);
  z.push(0x01);
  z.append(packed.data, packed.len);
  put32(z, adler32(raw.slice()));
  Array<u8> ihdr;
  put32(ihdr, w);
  put32(ihdr, h);
  const u8 format[] = {8, 6, 0, 0, 0};
  ihdr.append(format, sizeof format);
  Array<u8> png;
  png.append(kPng, 8);
  png_chunk(png, "IHDR", ihdr);
  png_chunk(png, "IDAT", z);
  png_chunk(png, "IEND", Array<u8>());
  return png;
}
// U+1F44D maps to glyph 1 (cmap format 12, Windows UCS-4).
constexpr u8 kCmap[] = {0, 0, 0, 1, 0, 3, 0, 10, 0, 0, 0, 12, 0, 12, 0, 0, 0, 0, 0, 28,
                        0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0xf4, 0x4d, 0, 1, 0xf4, 0x4d, 0, 0, 0, 1};
constexpr u32 kThumbsUp = 0x1F44D;
constexpr u16 kGlyphs = 5;  // the fixture's maxp

struct Table {
  u32 tag;
  Array<u8> bytes;
};

// Build a format-12 Windows UCS-4 cmap mapping each sorted code point to glyph 1.
Array<u8> make_cmap(Slice<const u32> cps) {
  Array<u8> c;
  put16(c, 0);
  put16(c, 1);  // 1 encoding record
  put16(c, 3);  // Windows
  put16(c, 10);  // UCS-4
  put32(c, 12);
  put16(c, 12);  // format 12
  put16(c, 0);
  put32(c, 16 + 12 * (u32)cps.len);
  put32(c, 0);
  put32(c, (u32)cps.len);
  for (u32 cp : cps) {
    put32(c, cp);
    put32(c, cp);
    put32(c, 1);
  }
  return c;
}

// Build a format-12 Windows UCS-4 cmap mapping cps[i] to glyph i + 1 (sorted code points).
Array<u8> make_cmap_distinct(Slice<const u32> cps) {
  Array<u8> c;
  put16(c, 0);
  put16(c, 1);
  put16(c, 3);
  put16(c, 10);
  put32(c, 12);
  put16(c, 12);
  put16(c, 0);
  put32(c, 16 + 12 * (u32)cps.len);
  put32(c, 0);
  put32(c, (u32)cps.len);
  for (u32 i = 0; i < (u32)cps.len; i++) {
    put32(c, cps[i]);
    put32(c, cps[i]);
    put32(c, i + 1);
  }
  return c;
}

// The fixture's tables (CFF outlines kept only when outlines is set), the given cmap and extra.
Array<u8> build_font(bool outlines, const Array<Table>& extra, Slice<const u8> cmap_bytes = {kCmap, sizeof kCmap}) {
  const u8* src = test_text::kCffFont;
  u32 count = (u32)src[4] << 8 | src[5];
  Array<Table> tables;
  for (u32 i = 0; i < count; i++) {
    const u8* rec = src + 12 + 16 * i;
    u32 tag = get32(rec);
    if (tag == ot_tag('c', 'm', 'a', 'p') || (tag == ot_tag('C', 'F', 'F', ' ') && !outlines)) continue;
    Table& t = tables.emplace();
    t.tag = tag;
    t.bytes.append(src + get32(rec + 8), get32(rec + 12));
  }
  Table& cmap = tables.emplace();
  cmap.tag = ot_tag('c', 'm', 'a', 'p');
  cmap.bytes.append(cmap_bytes.data, (u32)cmap_bytes.len);
  for (const Table& t : extra) {
    Table& n = tables.emplace();
    n.tag = t.tag;
    n.bytes.append(t.bytes.data, t.bytes.len);
  }
  for (u32 i = 1; i < tables.len; i++)  // tags ascending, as the OpenType directory requires
    for (u32 j = i; j > 0 && tables[j - 1].tag > tables[j].tag; j--) {
      Table tmp = static_cast<Table&&>(tables[j]);
      tables[j] = static_cast<Table&&>(tables[j - 1]);
      tables[j - 1] = static_cast<Table&&>(tmp);
    }
  Array<u8> f;
  put32(f, outlines ? ot_tag('O', 'T', 'T', 'O') : 0x00010000);
  put16(f, tables.len);
  put16(f, 0);
  put16(f, 0);
  put16(f, 0);
  u32 at = 12 + 16 * tables.len;
  for (Table& t : tables) {
    put32(f, t.tag);
    put32(f, 0);
    put32(f, at);
    put32(f, t.bytes.len);
    at += (t.bytes.len + 3) & ~3u;
  }
  for (Table& t : tables) {
    f.append(t.bytes.data, t.bytes.len);
    while (f.len & 3) f.push(0);
  }
  return f;
}

// One strike (16 ppem by default) holding the PNG for glyph 1: bearing (bearing_x, bearing_y), advance 4.
void cbdt_tables(Array<Table>& out, u8 ppem = 16, i8 bearing_x = 1, Slice<const u8> png = {kPng, sizeof kPng},
                 u8 bearing_y = 10) {
  Array<u8>& loc = out.emplace().bytes;
  out.last().tag = ot_tag('C', 'B', 'L', 'C');
  put32(loc, 0x30000);
  put32(loc, 1);
  put32(loc, 56);  // BitmapSize: indexSubTableArrayOffset, indexTablesSize, count, colorRef
  put32(loc, 24);
  put32(loc, 1);
  put32(loc, 0);
  for (u32 i = 0; i < 24; i++) loc.push(0);  // line metrics
  put16(loc, 1);  // startGlyph, endGlyph
  put16(loc, 1);
  loc.push(ppem);  // ppemX, ppemY, bitDepth, flags (horizontal)
  loc.push(ppem);
  loc.push(32);
  loc.push(1);
  put16(loc, 1);  // IndexSubTableArray: glyphs 1..1 at +8
  put16(loc, 1);
  put32(loc, 8);
  put16(loc, 1);  // index format 1, image format 17, image data at CBDT + 4
  put16(loc, 17);
  put32(loc, 4);
  put32(loc, 0);
  put32(loc, 9 + (u32)png.len);
  Array<u8>& data = out.emplace().bytes;
  out.last().tag = ot_tag('C', 'B', 'D', 'T');
  put32(data, 0x30000);
  const u8 metrics[] = {1, 3, (u8)bearing_x, bearing_y, 4};  // height, width, bearingX, bearingY, advance
  data.append(metrics, sizeof metrics);
  put32(data, (u32)png.len);
  data.append(png.data, (u32)png.len);
}

// One strike (16 ppem by default) holding the PNG for glyph 1, its bottom-left at (x, -2) strike px.
void sbix_tables(Array<Table>& out, u16 ppem = 16, i16 x = 1, Slice<const u8> png = {kPng, sizeof kPng}) {
  Array<u8>& s = out.emplace().bytes;
  out.last().tag = ot_tag('s', 'b', 'i', 'x');
  put16(s, 1);
  put16(s, 1);
  put32(s, 1);
  put32(s, 12);
  put16(s, ppem);
  put16(s, 72);
  u32 first = 4 + 4 * (kGlyphs + 1), end = first + 8 + (u32)png.len;
  for (u32 g = 0; g <= kGlyphs; g++) put32(s, g <= 1 ? first : end);
  put16(s, (u16)x);
  put16(s, (u16)-2);
  put32(s, ot_tag('p', 'n', 'g', ' '));
  s.append(png.data, (u32)png.len);
}

// COLR (version 1 header, v0 records only, as Segoe UI Emoji ships) and CPAL: glyph 1 paints the
// fixture's "O" (glyph 2) in palette red, then its "A" (glyph 1) in foreground (0xFFFF) or blue.
void colr_tables(Array<Table>& out, bool foreground) {
  Array<u8>& c = out.emplace().bytes;
  out.last().tag = ot_tag('C', 'O', 'L', 'R');
  put16(c, 1);   // version
  put16(c, 1);   // base glyph records
  put32(c, 34);  // at
  put32(c, 40);  // layer records at
  put16(c, 2);
  for (u32 i = 0; i < 5; i++) put32(c, 0);  // v1 offsets: no BaseGlyphList, LayerList, ClipList, ...
  put16(c, 1);  // glyph 1: layers 0..1
  put16(c, 0);
  put16(c, 2);
  put16(c, 2);  // "O", palette 0
  put16(c, 0);
  put16(c, 1);  // "A", foreground or palette 1
  put16(c, foreground ? 0xFFFF : 1);
  Array<u8>& p = out.emplace().bytes;
  out.last().tag = ot_tag('C', 'P', 'A', 'L');
  put16(p, 0);   // version
  put16(p, 2);   // entries per palette
  put16(p, 1);   // palettes
  put16(p, 2);   // color records
  put32(p, 14);  // records at
  put16(p, 0);   // palette 0 starts at record 0
  const u8 bgra[] = {0, 0, 255, 255, 255, 0, 0, 255};  // red, blue
  p.append(bgra, sizeof bgra);
}

enum Kind { Cbdt, Sbix, Colr, ColrForeground };

struct ColorFont {
  Array<u8> bytes;
  explicit ColorFont(Kind k) {
    Array<Table> extra;
    if (k == Cbdt) cbdt_tables(extra);
    else if (k == Sbix) sbix_tables(extra);
    else colr_tables(extra, k == ColrForeground);
    bytes = build_font(k == Colr || k == ColrForeground, extra);
  }
};

// Draws text with a font collection (null: the system fonts) on a white canvas (CPU by default).
// A draw that rasterized into a new or grown texture asks for the frame again (GlyphAtlas::redraw).
struct Scene {
  text::FontCollection* fonts = nullptr;
  text::TextLayout* t = nullptr;
  text::GlyphAtlas atlas;
  gpu::DrawList dl;
  test_gpu::Canvas c;
  Scene(text::FontCollection* f, Str s, f32 size, i32 w = 64, i32 h = 48, gpu::Backend* backend = nullptr)
      : fonts(f), c(backend ? backend : gpu::create_cpu_backend(nullptr, {.threads = 1}), w, h) {
    text::atlas_init(&atlas, 256, 1024);
    t = text::text_layout_new(f);
    text::TextParams p;
    p.size = size;
    text::text_layout_set(t, s, p);
    text::text_layout(t, -1);
  }
  ~Scene() {
    text::text_layout_free(t);
    text::atlas_destroy(&atlas);
    if (fonts) text::fonts_destroy(fonts);
  }
  bool draw(Color color, V2 origin = {2, 2}) {
    text::TextDraw d;
    d.origin = origin;
    d.color = color;
    for (u32 tries = 0; tries < 3; tries++) {
      text::atlas_begin_frame(&atlas);
      text::atlas_upload(&atlas, c.backend);
      dl.reset();
      dl.clear = rgb(0xFFFFFF);
      bool ok = text::text_draw(t, &dl, &atlas, atlas.texture, d);
      text::atlas_upload(&atlas, c.backend);
      if (ok) {
        c.render(dl);
        return true;
      }
    }
    return false;
  }
  u32 count(bool (*pick)(Color)) const {
    u32 n = 0;
    for (i32 y = 0; y < c.h; y++)
      for (i32 x = 0; x < c.w; x++) n += pick(c.at(x, y));
    return n;
  }
};

text::FontCollection* collection(const ColorFont& f) {
  text::FontCollection* c = text::fonts_create();
  if (!text::fonts_add(c, text::Generic::Sans, false, "color-test", f.bytes.data, f.bytes.len)) {
    text::fonts_destroy(c);
    return nullptr;
  }
  return c;
}

bool reddish(Color c) { return c.r > 200 && c.g < 60 && c.b < 60; }
bool blackish(Color c) { return c.r < 60 && c.g < 60 && c.b < 60; }
bool blueish(Color c) { return c.b > 200 && c.r < 60 && c.g < 60; }
bool greenish(Color c) { return c.r < 30 && c.g > 230 && c.b < 30; }
bool chromatic(Color c) { return max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b)) > 60; }

TEST(color_emoji_colr_v1_header_reads_v0_layers) {
  Array<Table> t;
  colr_tables(t, true);
  auto layers = text::detail::ColrLayers::find(t[0].bytes.slice(), t[1].bytes.slice(), kGlyphs, 1, 0);
  text::detail::ColrLayer l;
  REQUIRE(layers.next(rgb(0x123456), &l));
  EXPECT_EQ(l.glyph, 2);
  EXPECT(l.ink == rgb(0xFF0000));
  REQUIRE(layers.next(rgb(0x123456), &l));
  EXPECT_EQ(l.glyph, 1);
  EXPECT(l.ink == rgb(0x123456));
  EXPECT(!layers.next(rgb(0x123456), &l));
}

TEST(color_emoji_colr_draws_layers_in_their_colors) {
  ColorFont f(ColrForeground);
  text::FontCollection* c = collection(f);
  REQUIRE(c);
  Scene s(c, "\xF0\x9F\x91\x8D", 40);
  REQUIRE(s.draw(rgb(0x000000)));
  EXPECT(s.count(reddish) > 20);   // the palette layer
  EXPECT(s.count(blackish) > 20);  // the foreground layer takes the text color
  REQUIRE(s.draw(rgb(0x0000FF)));
  EXPECT(s.count(reddish) > 20);
  EXPECT(s.count(blueish) > 20);
  EXPECT_EQ(s.count(blackish), 0u);
}

TEST(color_emoji_bitmap_only_fonts_draw_their_strike) {
  const Kind kinds[] = {Cbdt, Sbix};
  for (Kind k : kinds) {
    ColorFont f(k);
    text::Font font;
    String err;
    REQUIRE(text::font_init(&font, f.bytes.data, f.bytes.len, 0, &err));
    EXPECT_EQ(text::font_glyph(font, kThumbsUp), 1);
    text::font_unload(&font);
    text::FontCollection* c = collection(f);
    REQUIRE(c);
    Scene s(c, "\xF0\x9F\x91\x8D", 16);
    REQUIRE(s.draw(rgb(0x000000)));
    // The strike at its own size: the opaque texel exactly, the translucent one over white, and
    // nothing in the text color.
    EXPECT_EQ(s.count(greenish), 1u);
    EXPECT_EQ(s.count([](Color c) { return c == rgb(0xE4B294); }), 1u);
    EXPECT_EQ(s.count(blackish), 0u);
  }
}

// Strike metrics scaled beyond what a quad holds (a 1 ppem strike drawn at 300 px, or a huge size)
// reject the glyph instead of casting out of range, and a quad size never equals kNoColor.
TEST(color_emoji_bitmap_metrics_out_of_range_are_rejected) {
  Array<u8> big = make_png(300, 300);
  struct Case {
    Kind kind;
    u16 ppem;
    i16 x;
    bool big;
    f32 px;
    bool ok;
    i16 ox, oy;
    u16 dw, dh;
  };
  const Case cases[] = {
      {Sbix, 16, 1, false, 300, true, 19, 19, 56, 19},  // magnified 18.75 times: fine
      {Cbdt, 16, 1, false, 300, true, 19, -188, 56, 19},
      {Sbix, 1, 1000, false, 300, false},  // origin at 300000 px
      {Sbix, 1, 0, true, 300, false},      // 90000 px wide
      {Cbdt, 1, 127, false, 300, false},   // bearing 38100 px
      {Sbix, 1, 0, false, 21845, false},   // 65535 px wide, which reads as kNoColor
  };
  for (const Case& k : cases) {
    Array<Table> extra;
    Slice<const u8> png = k.big ? Slice<const u8>(big.data, big.len) : Slice<const u8>(kPng, sizeof kPng);
    if (k.kind == Sbix) sbix_tables(extra, k.ppem, k.x, png);
    else cbdt_tables(extra, (u8)k.ppem, (i8)k.x, png);
    Array<u8> bytes = build_font(false, extra);
    text::Font f;
    REQUIRE(text::font_init(&f, bytes.data, bytes.len, 0));
    text::GlyphAtlas atlas;
    text::atlas_init(&atlas, 256, 1024);
    text::GlyphBitmap b, again;
    bool ok = text::atlas_color_glyph(&atlas, f, 1, k.px, 0, 0, rgb(0x000000), &b);
    EXPECT_EQ(ok, k.ok);
    if (ok && k.ok) {
      EXPECT_EQ(b.ox, k.ox);
      EXPECT_EQ(b.oy, k.oy);
      EXPECT_EQ(b.dw, k.dw);
      EXPECT_EQ(b.dh, k.dh);
    }
    EXPECT_EQ(text::atlas_color_glyph(&atlas, f, 1, k.px, 0, 0, rgb(0x000000), &again), ok);  // cached alike
    text::atlas_destroy(&atlas);
    text::font_unload(&f);
  }
}

#if IW_OS_WINDOWS
TEST(color_emoji_windows_fallback_is_segoe_ui_emoji) {
  text::FontCollection* c = text::fonts_system();
  text::FaceRef primary = text::fonts_match(c, {});
  const u32 emoji[] = {0x1F44D, 0x1F525, 0x1F440};
  for (u32 cp : emoji) {
    text::FaceRef f = text::fonts_fallback(c, {}, primary, cp);
    REQUIRE(f.font);
    String family;
    REQUIRE(text::font_family_name(*f.font, &family));
    EXPECT(family.str() == "Segoe UI Emoji");
  }
  // Text-default symbols keep the ordinary chain (Segoe UI Symbol's outline).
  text::FaceRef star = text::fonts_fallback(c, {}, primary, 0x2605);
  String family;
  REQUIRE(star.font && text::font_family_name(*star.font, &family));
  EXPECT(family.str() == "Segoe UI Symbol");
}

TEST(color_emoji_windows_thumbs_up_draws_in_color) {
  Scene s(nullptr, "\xF0\x9F\x91\x8D\xF0\x9F\x94\xA5", 32, 96, 56);
  REQUIRE(s.draw(rgb(0x000000)));
  EXPECT(s.count(chromatic) > 100);
}
#endif

TEST(color_emoji_plain_text_has_no_color_atlas) {
  Scene s(nullptr, "Hello, world", 16, 128, 32);
  REQUIRE(s.draw(rgb(0x000000)));
  REQUIRE(s.draw(rgb(0x000000)));
  EXPECT(!s.atlas.color);
}

// A monochrome primary font that covers an Emoji_Presentation code point must not shadow a color
// fallback face, while still serving non-emoji symbols and serving emoji when no color face exists.
TEST(color_emoji_primary_outline_does_not_shadow_emoji_presentation) {
  const u32 primary_cps[] = {'A', 0x2605, kThumbsUp};
  const u32 emoji_cps[] = {0x2605, kThumbsUp};
  const u32 mono_cps[] = {'A'};
  Array<u8> primary_cmap = make_cmap({primary_cps, IW_COUNT(primary_cps)});
  Array<u8> emoji_cmap = make_cmap({emoji_cps, IW_COUNT(emoji_cps)});
  Array<u8> mono_cmap = make_cmap({mono_cps, IW_COUNT(mono_cps)});
  Array<Table> none, colr;
  colr_tables(colr, false);
  Array<u8> primary_bytes = build_font(true, none, primary_cmap.slice());
  Array<u8> emoji_bytes = build_font(true, colr, emoji_cmap.slice());
  Array<u8> mono_bytes = build_font(true, none, mono_cmap.slice());

  // Without any color fallback, primary keeps its own outline glyph and Mono still falls back to
  // Sans even after Sans was shaped first for the same Emoji_Presentation code point.
  {
    text::FontCollection* c = text::fonts_create();
    REQUIRE(text::fonts_add(c, text::Generic::Sans, false, "primary", primary_bytes.data, primary_bytes.len));
    REQUIRE(text::fonts_add(c, text::Generic::Mono, false, "mono", mono_bytes.data, mono_bytes.len));
    text::TextLayout* sans = text::text_layout_new(c);
    text::text_layout_set(sans, "A\xF0\x9F\x91\x8D", text::TextParams{.size = 24});
    text::text_layout(sans, -1);
    REQUIRE_EQ(sans->glyphs.len, 2u);
    EXPECT_EQ(sans->glyphs[0].face, 0u);
    EXPECT_EQ(sans->glyphs[1].face, 0u);
    EXPECT(sans->glyphs[1].id != 0);

    text::TextLayout* mono = text::text_layout_new(c);
    text::text_layout_set(mono, "\xF0\x9F\x91\x8D", text::TextParams{.family = ui::FontFamily::Mono, .size = 24});
    text::text_layout(mono, -1);
    REQUIRE_EQ(mono->glyphs.len, 1u);
    EXPECT(mono->glyphs[0].id != 0);
    EXPECT(mono->faces[mono->glyphs[0].face].font == sans->faces[0].font);
    text::text_layout_free(mono);
    text::text_layout_free(sans);
    text::fonts_destroy(c);
  }

  // With a color fallback, U+1F44D takes the color face while 'A' and U+2605 stay on primary.
  {
    text::FontCollection* c = text::fonts_create();
    REQUIRE(text::fonts_add(c, text::Generic::Sans, false, "primary", primary_bytes.data, primary_bytes.len));
    REQUIRE(text::fonts_add(c, text::Generic::Sans, true, "emoji", emoji_bytes.data, emoji_bytes.len));
    Scene s(c, "A\xF0\x9F\x91\x8D\xE2\x98\x85", 32, 128, 48);
    REQUIRE_EQ(s.t->glyphs.len, 3u);
    EXPECT_EQ(s.t->glyphs[0].face, 0u);
    EXPECT(s.t->glyphs[1].face != 0u);
    EXPECT(s.t->faces[s.t->glyphs[1].face].font->color != 0);
    EXPECT_EQ(s.t->glyphs[2].face, 0u);
    REQUIRE(s.draw(rgb(0x000000)));
    EXPECT(s.count(reddish) > 20);
    EXPECT(s.count(blueish) > 20);
  }
}

void check_magnified_bitmap_edges(gpu::Backend* backend, u32 tolerance) {
  Array<u8> solid = make_png(8, 8);
  Array<Table> extra;
  cbdt_tables(extra, 8, 0, solid.slice(), 8);
  Array<u8> bytes = build_font(false, extra);
  text::FontCollection* c = text::fonts_create();
  REQUIRE(text::fonts_add(c, text::Generic::Sans, false, "cbdt-8x8", bytes.data, bytes.len));
  Scene s(c, "\xF0\x9F\x91\x8D", 32, 64, 64, backend);
  REQUIRE(s.draw(rgb(0x000000), {8, 16}));
  REQUIRE_EQ(s.dl.quads.len, 1u);
  const gpu::Quad& q = s.dl.quads[0];
  EXPECT_EQ(q.kind, (u8)gpu::QuadImage);
  i32 x0 = (i32)q.x0, y0 = (i32)q.y0, x1 = (i32)q.x1, y1 = (i32)q.y1;
  REQUIRE(x0 >= 0 && y0 >= 0 && x1 <= s.c.w && y1 <= s.c.h);
  REQUIRE_EQ(x1 - x0, 32);
  REQUIRE_EQ(y1 - y0, 32);
  u32 bleached = 0;
  for (i32 y = y0; y < y1; y++)
    for (i32 x = x0; x < x1; x++) {
      Color p = s.c.at(x, y);
      if (abs((i32)p.r - 5) > (i32)tolerance || abs((i32)p.g - 247) > (i32)tolerance || abs((i32)p.b - 11) > (i32)tolerance)
        bleached++;
    }
  EXPECT_EQ(bleached, 0u);
}

// Magnified bitmap strikes in ColorAtlas replicate edge texels instead of sampling a transparent ring.
TEST(color_emoji_magnified_bitmap_has_clean_edges) { check_magnified_bitmap_edges(nullptr, 0); }

#if !IW_OS_MACOS
TEST(color_emoji_magnified_bitmap_has_clean_edges_gl) {
  String err;
  gpu::Backend* b = gpu::create_gl_backend(nullptr, {}, &err);
  if (!b) {
    test::skip(err.c_str());
    return;
  }
  check_magnified_bitmap_edges(b, 1);
}
#endif

// Releasing atlas textures keeps cached color glyphs on the CPU. Both a direct warm hit and a
// positioned-cache replay must set atlas.redraw so the frame rebuilds once upload recreates texture.
TEST(color_emoji_warm_hit_after_texture_drop_requests_redraw) {
  ColorFont f(Colr);
  text::FontCollection* c = collection(f);
  REQUIRE(c);
  Scene s(c, "\xF0\x9F\x91\x8D", 32);
  REQUIRE(s.draw(rgb(0x000000)));
  REQUIRE(s.draw(rgb(0x000000)));  // admits positioned cache
  REQUIRE(s.atlas.color && s.atlas.color->atlas.texture);
  const ui::PositionedGlyphCache* cache = ui::positioned_cache(s.t);
  REQUIRE(cache && cache->color);

  // Direct warm lookup after texture release.
  text::atlas_release_textures(&s.atlas, s.c.backend);
  REQUIRE_EQ(s.atlas.color->atlas.texture, 0u);
  text::atlas_begin_frame(&s.atlas);
  text::GlyphBitmap b;
  const text::Font& font = *s.t->faces[0].font;
  REQUIRE(text::atlas_color_glyph(&s.atlas, font, 1, 32, 0, 0, rgb(0x000000), &b));
  EXPECT(s.atlas.redraw);

  // Positioned-cache replay after texture release must also request a redraw.
  text::atlas_begin_frame(&s.atlas);
  s.dl.reset();
  text::TextDraw d;
  d.origin = {2, 2};
  d.color = rgb(0x000000);
  EXPECT(!text::text_draw(s.t, &s.dl, &s.atlas, s.atlas.texture, d));
  EXPECT(s.atlas.redraw);

  // Uploading and drawing again restores the color emoji on screen.
  REQUIRE(s.draw(rgb(0x000000)));
  EXPECT(s.count(reddish) > 20);
  EXPECT(s.count(blueish) > 20);
}

// A replayed run (the per-layout positioned cache) keeps color glyphs as images on the color
// atlas, at the text's alpha, without lookups or allocations.
TEST(color_emoji_positioned_replay_draws_images) {
  ColorFont f(Colr);
  text::FontCollection* c = collection(f);
  REQUIRE(c);
  Scene s(c, "\xF0\x9F\x91\x8D\xF0\x9F\x91\x8D", 20);
  REQUIRE(s.draw(rgb(0x000000)));
  REQUIRE(s.draw(rgb(0x000000)));  // admits the cache
  REQUIRE(s.atlas.color);
  const ui::PositionedGlyphCache* cache = ui::positioned_cache(s.t);
  REQUIRE(cache && cache->color && cache->entries.len == 2);
  text::TextDraw d;
  d.origin = {2, 2};
  d.color = with_alpha(rgb(0x000000), 0.5f);
  u32 lookups = s.atlas.lookups;
  u64 allocs = heap_alloc_count();
  text::atlas_begin_frame(&s.atlas);
  s.dl.reset();
  REQUIRE(text::text_draw(s.t, &s.dl, &s.atlas, s.atlas.texture, d));
  EXPECT_EQ(heap_alloc_count(), allocs);
  EXPECT_EQ(s.atlas.lookups, lookups);
  REQUIRE_EQ(s.dl.quads.len, 2u);
  for (const gpu::Quad& q : s.dl.quads) {
    EXPECT_EQ(q.kind, (u8)gpu::QuadImage);
    EXPECT(q.color == with_alpha(rgb(0xFFFFFF), 0.5f));
    const text::GlyphAtlas& ca = s.atlas.color->atlas;
    EXPECT_EQ(ca.plots[(q.v0 >> ca.plot_shift) * ca.grid + (q.u0 >> ca.plot_shift)].used, s.atlas.frame);
  }
  EXPECT_EQ(s.dl.batches.last().image, s.atlas.color->atlas.texture);
}

// Monochrome text skips per-glyph color checks and color-plot checks across uncached, recorded,
// and replayed draws; mixed monochrome + color emoji (and spliced-in emoji) still render and
// replay color glyphs identically.
TEST(color_emoji_monochrome_skips_color_checks_and_mixed_replays) {
  {
    Scene s(nullptr, "Plain monochrome label 0123456789", 16, 256, 40);
    u64 checks0 = iw_test_color_glyph_checks;
    u64 plots0 = iw_test_color_plot_checks;
    REQUIRE(s.draw(rgb(0x111111)));  // uncached first frame
    EXPECT_EQ(iw_test_color_glyph_checks - checks0, 0ull);
    EXPECT_EQ(iw_test_color_plot_checks - plots0, 0ull);

    checks0 = iw_test_color_glyph_checks;
    plots0 = iw_test_color_plot_checks;
    REQUIRE(s.draw(rgb(0x111111)));  // admits and records positioned cache
    EXPECT_EQ(iw_test_color_glyph_checks - checks0, 0ull);
    EXPECT_EQ(iw_test_color_plot_checks - plots0, 0ull);
    const ui::PositionedGlyphCache* cache = ui::positioned_cache(s.t);
    REQUIRE(cache && !cache->color && cache->entries.len > 0);

    checks0 = iw_test_color_glyph_checks;
    plots0 = iw_test_color_plot_checks;
    u32 lookups = s.atlas.lookups;
    text::atlas_begin_frame(&s.atlas);
    s.dl.reset();
    text::TextDraw d = {.origin = {2, 2}, .color = rgb(0x111111)};
    REQUIRE(text::text_draw(s.t, &s.dl, &s.atlas, s.atlas.texture, d));
    EXPECT_EQ(s.atlas.lookups, lookups);
    EXPECT_EQ(iw_test_color_glyph_checks - checks0, 0ull);
    EXPECT_EQ(iw_test_color_plot_checks - plots0, 0ull);
    EXPECT(!s.atlas.color);
  }
  {
    // Incremental splice (non-collapsing whitespace) introducing a color fallback draws in color
    // without doing color checks on the initial monochrome layout.
    ColorFont emoji(Colr);
    text::FontCollection* fc = text::fonts_create();
    REQUIRE(text::fonts_add(fc, text::Generic::Sans, false, {}, test_text::kCffFont, sizeof test_text::kCffFont));
    REQUIRE(text::fonts_add(fc, text::Generic::Sans, true, {}, emoji.bytes.data, emoji.bytes.len));
    Scene s(fc, "AOS AOS", 24, 160, 48);
    text::TextParams p;
    p.size = 24;
    p.white_space = ui::WhiteSpace::PreWrap;
    text::text_layout_set(s.t, "AOS AOS", p);
    text::text_layout(s.t, -1);
    u64 checks0 = iw_test_color_glyph_checks;
    REQUIRE(s.draw(rgb(0x000000)));
    EXPECT_EQ(iw_test_color_glyph_checks - checks0, 0ull);
    EXPECT(!s.atlas.color);
    u32 shapes0 = s.t->shapes;
    u32 splices0 = s.t->splices;
    text::text_layout_splice(s.t, 4, 4, "AOS \xF0\x9F\x91\x8D AOS", p);
    EXPECT_EQ(s.t->splices, splices0 + 1u);
    EXPECT_EQ(s.t->shapes, shapes0);
    text::text_layout(s.t, -1);
    checks0 = iw_test_color_glyph_checks;
    REQUIRE(s.draw(rgb(0x000000)));
    EXPECT(iw_test_color_glyph_checks > checks0);
    REQUIRE(s.atlas.color);
    EXPECT(s.count(reddish) > 20);
    EXPECT(s.count(blueish) > 20);
  }
#if IW_OS_WINDOWS
  {
    // Mixed monochrome + system fallback emoji replays both glyph and image quads identically.
    Scene s(nullptr, "Hi \xF0\x9F\x91\x8D ok", 24, 160, 48);
    REQUIRE(s.draw(rgb(0x000000)));
    REQUIRE(s.draw(rgb(0x000000)));
    REQUIRE(s.atlas.color);
    const ui::PositionedGlyphCache* cache = ui::positioned_cache(s.t);
    REQUIRE(cache && cache->color);
    EXPECT(s.count(chromatic) > 40);
    text::TextDraw d = {.origin = {2, 2}, .color = with_alpha(rgb(0x000000), 0.5f)};
    u32 lookups = s.atlas.lookups;
    text::atlas_begin_frame(&s.atlas);
    s.dl.reset();
    REQUIRE(text::text_draw(s.t, &s.dl, &s.atlas, s.atlas.texture, d));
    EXPECT_EQ(s.atlas.lookups, lookups);
    u32 glyphs = 0, images = 0;
    for (const gpu::Quad& q : s.dl.quads) {
      if (q.kind == gpu::QuadGlyph) glyphs++;
      else if (q.kind == gpu::QuadImage) {
        images++;
        EXPECT(q.color == with_alpha(rgb(0xFFFFFF), 0.5f));
      }
    }
    EXPECT_EQ(glyphs, 4u);  // H, i, o, k
    EXPECT_EQ(images, 1u);
  }
  {
    // Splicing a system emoji into a monochrome layout hits splice_shaping and draws in color.
    Scene s(nullptr, "hello world", 24, 160, 48);
    text::TextParams p;
    p.size = 24;
    p.white_space = ui::WhiteSpace::PreWrap;
    text::text_layout_set(s.t, "hello world", p);
    text::text_layout(s.t, -1);
    u64 checks0 = iw_test_color_glyph_checks;
    REQUIRE(s.draw(rgb(0x000000)));
    EXPECT_EQ(iw_test_color_glyph_checks - checks0, 0ull);
    EXPECT(!s.atlas.color);
    u32 shapes0 = s.t->shapes;
    u32 splices0 = s.t->splices;
    text::text_layout_splice(s.t, 6, 6, "hello \xF0\x9F\x91\x8D world", p);
    EXPECT_EQ(s.t->splices, splices0 + 1u);
    EXPECT_EQ(s.t->shapes, shapes0);
    text::text_layout(s.t, -1);
    checks0 = iw_test_color_glyph_checks;
    REQUIRE(s.draw(rgb(0x000000)));
    EXPECT(iw_test_color_glyph_checks > checks0);
    REQUIRE(s.atlas.color);
    EXPECT(s.count(chromatic) > 40);
  }
#endif
}

TEST(color_emoji_copy_run_does_not_leak_ellipsis_color_face) {
  // Primary monochrome font lacks U+2026; fallback is a COLR color font mapping U+2026.
  Array<Table> extra;
  colr_tables(extra, false);
  const u32 ellipsis_cp = 0x2026;
  Array<u8> cmap = make_cmap({&ellipsis_cp, 1});
  Array<u8> color_ellipsis = build_font(true, extra, cmap.slice());
  text::FontCollection* fc = text::fonts_create();
  REQUIRE(text::fonts_add(fc, text::Generic::Sans, false, {}, test_text::kCffFont, sizeof test_text::kCffFont));
  REQUIRE(text::fonts_add(fc, text::Generic::Sans, true, {}, color_ellipsis.data, color_ellipsis.len));

  auto* store = heap_new<text::label_internal::LabelStore>();
  auto make_label = [&] {
    text::TextLayout* t = IW_NEW(store->pool.alloc(sizeof(text::TextLayout))) text::TextLayout();
    t->fonts = fc;
    t->label_store = store;
    return t;
  };
  text::TextLayout* narrow = make_label();
  text::TextLayout* wide = make_label();

  text::TextParams p;
  p.size = 24;
  p.white_space = ui::WhiteSpace::NoWrap;
  p.overflow = ui::TextOverflow::Ellipsis;
  Str sample = "AOS AOS AOS";

  text::text_layout_set(narrow, sample, p);
  text::text_layout(narrow, 40);
  REQUIRE(narrow->ellipsis_count > 0);
  REQUIRE(narrow->shapes == 1u);

  // Cache hit via copy_run on an untruncated wide label must not inherit narrow's color ellipsis.
  text::text_layout_set(wide, sample, p);
  text::text_layout(wide, 400);
  REQUIRE(wide->shapes == 0u);
  REQUIRE(wide->ellipsis_count == 0u);

  text::GlyphAtlas atlas;
  text::atlas_init(&atlas, 256, 1024);
  gpu::DrawList dl;
  test_gpu::Canvas canvas(gpu::create_cpu_backend(nullptr, {.threads = 1}), 220, 48);
  auto draw_one = [&](text::TextLayout* t) {
    text::TextDraw d = {.origin = {2, 2}, .color = rgb(0x111111)};
    for (u32 tries = 0; tries < 3; tries++) {
      text::atlas_begin_frame(&atlas);
      text::atlas_upload(&atlas, canvas.backend);
      dl.reset();
      dl.clear = rgb(0xFFFFFF);
      bool ok = text::text_draw(t, &dl, &atlas, atlas.texture, d);
      text::atlas_upload(&atlas, canvas.backend);
      if (ok) {
        canvas.render(dl);
        return true;
      }
    }
    return false;
  };

  u64 checks0 = iw_test_color_glyph_checks;
  REQUIRE(draw_one(wide));
  EXPECT_EQ(iw_test_color_glyph_checks - checks0, 0ull);
  EXPECT(!atlas.color);
  u32 wide_images = 0;
  for (const gpu::Quad& q : dl.quads) wide_images += q.kind == gpu::QuadImage;
  EXPECT_EQ(wide_images, 0u);

  // Truncated narrow label still renders its color ellipsis as an image quad.
  REQUIRE(draw_one(narrow));
  REQUIRE(atlas.color);
  u32 narrow_images = 0;
  for (const gpu::Quad& q : dl.quads) narrow_images += q.kind == gpu::QuadImage;
  EXPECT_EQ(narrow_images, 1u);

  // Truncating wide later shapes its own color ellipsis and draws it in color.
  text::text_layout(wide, 40);
  REQUIRE(wide->ellipsis_count > 0);
  REQUIRE(draw_one(wide));
  u32 wide_trunc_images = 0;
  for (const gpu::Quad& q : dl.quads) wide_trunc_images += q.kind == gpu::QuadImage;
  EXPECT_EQ(wide_trunc_images, 1u);

  text::text_layout_free(wide);
  text::text_layout_free(narrow);
  heap_delete(store);
  text::atlas_destroy(&atlas);
  text::fonts_destroy(fc);
}

// Unsupported or malformed color tables must not set Font::color bits in font_init.
TEST(color_emoji_invalid_color_tables_are_rejected_by_font_init) {
  auto expect_no_color = [](const Array<Table>& extra, bool outlines = true) {
    Array<u8> bytes = build_font(outlines, extra);
    text::Font f;
    REQUIRE(text::font_init(&f, bytes.data, bytes.len, 0));
    EXPECT_EQ(f.color, 0u);
    text::font_unload(&f);
  };

  // COLR v1-only (0 v0 base records, 0 v0 layer records) with valid CPAL.
  {
    Array<Table> extra;
    colr_tables(extra, false);
    set16(extra[0].bytes.data + 2, 0);   // bases = 0
    set16(extra[0].bytes.data + 12, 0);  // layer_count = 0
    set32(extra[0].bytes.data + 14, 34); // non-zero v1 BaseGlyphList offset
    expect_no_color(extra);
  }

  // COLR with layer_count = 0 (even if bases > 0).
  {
    Array<Table> extra;
    colr_tables(extra, false);
    set16(extra[0].bytes.data + 12, 0);
    expect_no_color(extra);
  }

  // COLR with unsupported CPAL version 2.
  {
    Array<Table> extra;
    colr_tables(extra, false);
    set16(extra[1].bytes.data + 0, 2);
    expect_no_color(extra);
  }

  // COLR with CPAL entries = 0 or colors = 0.
  {
    Array<Table> extra;
    colr_tables(extra, false);
    set16(extra[1].bytes.data + 2, 0);  // entries = 0
    expect_no_color(extra);
  }
  {
    Array<Table> extra;
    colr_tables(extra, false);
    set16(extra[1].bytes.data + 6, 0);  // colors = 0
    expect_no_color(extra);
  }

  // COLR with out-of-bounds/wrapping layer offset must not set ColorLayers or ColorForeground.
  {
    Array<Table> extra;
    colr_tables(extra, true);
    set32(extra[0].bytes.data + 8, 0xFFFFFFFCu);
    expect_no_color(extra);
  }

  // CBLC/CBDT v2 (EBLC v2) and mismatched CBDT v2 must be rejected.
  {
    Array<Table> extra;
    cbdt_tables(extra);
    set32(extra[0].bytes.data, 0x00020000u);
    set32(extra[1].bytes.data, 0x00020000u);
    expect_no_color(extra);
  }
  {
    Array<Table> extra;
    cbdt_tables(extra);
    set32(extra[1].bytes.data, 0x00020000u);
    expect_no_color(extra);
  }

  // CBLC v3 with only a non-32-bit strike must be rejected.
  {
    Array<Table> extra;
    cbdt_tables(extra);
    extra[0].bytes[8 + 46] = 8;  // bitDepth = 8 (not 32)
    expect_no_color(extra);
  }

  // sbix with unsupported version or flags or zero strikes must be rejected.
  {
    Array<Table> extra;
    sbix_tables(extra);
    set16(extra[0].bytes.data + 0, 2);  // version = 2
    expect_no_color(extra);
  }
  {
    Array<Table> extra;
    sbix_tables(extra);
    set16(extra[0].bytes.data + 2, 0);  // flags = 0
    expect_no_color(extra);
  }
  {
    Array<Table> extra;
    sbix_tables(extra);
    set32(extra[0].bytes.data + 4, 0);  // count = 0
    expect_no_color(extra);
  }

  // Bitmap-only fonts (no glyf/loca/CFF outlines) with invalid sbix or CBLC/CBDT must fail font_init.
  auto expect_rejected_bitmap_only = [](const Array<Table>& extra) {
    Array<u8> bytes = build_font(false, extra);
    text::Font f;
    String err;
    EXPECT(!text::font_init(&f, bytes.data, bytes.len, 0, &err));
    EXPECT(find(err.str(), Str("no glyph outlines")) >= 0);
    if (f.data) text::font_unload(&f);
  };
  {
    Array<Table> extra;
    sbix_tables(extra);
    set16(extra[0].bytes.data + 0, 2);  // sbix version = 2
    expect_rejected_bitmap_only(extra);
  }
  {
    Array<Table> extra;
    cbdt_tables(extra);
    set32(extra[0].bytes.data, 0x00020000u);  // CBLC v2
    set32(extra[1].bytes.data, 0x00020000u);  // CBDT v2
    expect_rejected_bitmap_only(extra);
  }
  {
    Array<Table> extra;
    cbdt_tables(extra);
    extra[0].bytes[8 + 46] = 8;  // CBLC v3 non-32-bit strike only
    expect_rejected_bitmap_only(extra);
  }
}

// A fallback color font that covers an Emoji_Presentation code point in cmap but has no supported
// color entry for that glyph must neither discard a valid monochrome primary glyph nor shadow a
// later fallback font that does provide a color glyph for that code point.
TEST(color_emoji_fallback_without_color_glyph_keeps_primary_outline) {
  constexpr u32 kFire = 0x1F525;
  const u32 primary_cps[] = {'A', kThumbsUp, kFire};
  const u32 hybrid_cps[] = {kThumbsUp, kFire};  // glyph 1 = thumbs up (has color), glyph 2 = fire (no color)
  const u32 fire_cps[] = {kFire};               // glyph 1 = fire (has color)
  Array<u8> primary_cmap = make_cmap_distinct({primary_cps, IW_COUNT(primary_cps)});
  Array<u8> hybrid_cmap = make_cmap_distinct({hybrid_cps, IW_COUNT(hybrid_cps)});
  Array<u8> fire_cmap = make_cmap_distinct({fire_cps, IW_COUNT(fire_cps)});

  Array<Table> none, colr, cbdt, sbix;
  colr_tables(colr, false);  // color entry for glyph 1 only
  cbdt_tables(cbdt);         // bitmap strike for glyph 1 only
  sbix_tables(sbix);         // PNG strike for glyph 1 only

  Array<u8> primary_bytes = build_font(true, none, primary_cmap.slice());
  Array<u8> hybrid_fonts[3] = {
      build_font(true, colr, hybrid_cmap.slice()),
      build_font(true, cbdt, hybrid_cmap.slice()),
      build_font(true, sbix, hybrid_cmap.slice()),
  };
  Array<u8> fire_colr_bytes = build_font(true, colr, fire_cmap.slice());

  // Case 1: only primary + hybrid fallback. U+1F44D uses hybrid color face; U+1F525 keeps primary.
  for (u32 i = 0; i < IW_COUNT(hybrid_fonts); i++) {
    text::FontCollection* c = text::fonts_create();
    REQUIRE(text::fonts_add(c, text::Generic::Sans, false, "primary", primary_bytes.data, primary_bytes.len));
    REQUIRE(text::fonts_add(c, text::Generic::Sans, true, "hybrid", hybrid_fonts[i].data, hybrid_fonts[i].len));
    text::TextLayout* t = text::text_layout_new(c);
    text::text_layout_set(t, "\xF0\x9F\x91\x8D\xF0\x9F\x94\xA5", text::TextParams{.size = 24});
    text::text_layout(t, -1);
    REQUIRE_EQ(t->glyphs.len, 2u);
    EXPECT(t->glyphs[0].face != 0u);
    EXPECT(t->faces[t->glyphs[0].face].font->color != 0);
    EXPECT_EQ(t->glyphs[1].face, 0u);  // keeps primary's valid monochrome glyph
    EXPECT(t->glyphs[1].id != 0);
    text::text_layout_free(t);
    text::fonts_destroy(c);
  }

  // Case 2: primary + hybrid (no color for U+1F525) + second color fallback (has color for U+1F525).
  {
    text::FontCollection* c = text::fonts_create();
    REQUIRE(text::fonts_add(c, text::Generic::Sans, false, "primary", primary_bytes.data, primary_bytes.len));
    REQUIRE(text::fonts_add(c, text::Generic::Sans, true, "hybrid", hybrid_fonts[0].data, hybrid_fonts[0].len));
    REQUIRE(text::fonts_add(c, text::Generic::Sans, true, "fire-colr", fire_colr_bytes.data, fire_colr_bytes.len));
    Scene s(c, "\xF0\x9F\x94\xA5", 32, 64, 48);
    REQUIRE_EQ(s.t->glyphs.len, 1u);
    EXPECT(s.t->glyphs[0].face != 0u);
    REQUIRE(s.draw(rgb(0x000000)));
    EXPECT(s.count(reddish) > 20);
    EXPECT(s.count(blueish) > 20);
  }
}

// Emoji_Presentation boundary points and the CJK/Kana/Hangul gap short-circuit match the table.
TEST(color_emoji_presentation_boundaries_and_cjk_gap) {
  const u32 non_emoji[] = {0x2319, 0x2B56, 0x3042, 0x30A2, 0x4E00, 0xAC00, 0xFF01, 0x1F003, 0x1FAF9};
  const u32 emoji[] = {0x231A, 0x2B55, 0x1F004, 0x1FAF8};
  Array<u32> all;
  for (u32 cp : non_emoji) all.push(cp);
  for (u32 cp : emoji) all.push(cp);
  for (u32 i = 1; i < all.len; i++)
    for (u32 j = i; j > 0 && all[j - 1] > all[j]; j--) swap(all[j - 1], all[j]);

  Array<u8> cmap = make_cmap(all.slice());
  Array<Table> none, colr;
  colr_tables(colr, false);
  Array<u8> primary_bytes = build_font(true, none, cmap.slice());
  Array<u8> emoji_bytes = build_font(true, colr, cmap.slice());

  text::FontCollection* c = text::fonts_create();
  REQUIRE(text::fonts_add(c, text::Generic::Sans, false, "primary", primary_bytes.data, primary_bytes.len));
  REQUIRE(text::fonts_add(c, text::Generic::Sans, true, "emoji", emoji_bytes.data, emoji_bytes.len));
  auto check = [&](u32 cp, bool expect_color) {
    char utf8[4];
    u32 n = utf8_encode(cp, utf8);
    text::TextLayout* t = text::text_layout_new(c);
    text::text_layout_set(t, Str(utf8, n), text::TextParams{.size = 24});
    text::text_layout(t, -1);
    REQUIRE_EQ(t->glyphs.len, 1u);
    EXPECT_EQ(t->glyphs[0].face != 0u, expect_color);
    text::text_layout_free(t);
  };
  for (u32 cp : non_emoji) check(cp, false);
  for (u32 cp : emoji) check(cp, true);
  text::fonts_destroy(c);
}

// Shaping, fallback, and atlas rasterization against a multi-range unordered CBDT/CBLC font
// share the single Font-owned cbdt::Cache (for both FontCollection and standalone fonts) instead
// of re-validating the entire CBLC block on every character, fallback lookup, or draw.
TEST(color_emoji_cbdt_shape_reuses_prepared_lookup) {
  constexpr u32 kStar = 0x2B50;
  constexpr u32 kRanges = 256;
  constexpr u32 kChars = 100;
  constexpr u32 kDistinctEmoji = 32;  // U+1F300..U+1F31F (all Emoji_Presentation)
  // One cbdt::Lookup preparation reads ~11 * kRanges words; one prepared lookup reads <= 48 words.
  constexpr u32 kOnePrepareBudget = kRanges * 12 + 64;

  auto build_unordered_cbdt_tables = [](Array<Table>& out) {
    Array<u8>& loc = out.emplace().bytes;
    out.last().tag = ot_tag('C', 'B', 'L', 'C');
    u32 block_size = kRanges * 24;
    put32(loc, 0x30000);
    put32(loc, 1);
    put32(loc, 56);
    put32(loc, block_size);
    put32(loc, kRanges);
    put32(loc, 0);
    for (u32 i = 0; i < 24; i++) loc.push(0);
    put16(loc, 1);
    put16(loc, (u16)(100 + kRanges));
    loc.push(16);
    loc.push(16);
    loc.push(32);
    loc.push(1);
    u32 block_at = loc.len;
    loc.resize(block_at + block_size);
    memset(loc.data + block_at, 0, block_size);
    // Glyph 1 plus kRanges - 1 higher glyphs in scrambled physical subtable order (gcd(13, 256) == 1).
    for (u32 i = 0; i < kRanges; i++) {
      u16 gid = i == 0 ? 1 : (u16)(100 + i);
      u8* entry = loc.data + block_at + i * 8;
      set16(entry, gid);
      set16(entry + 2, gid);
      u32 start = kRanges * 8 + ((i * 13) % kRanges) * 16;
      set32(entry + 4, start);
      u8* sub = loc.data + block_at + start;
      sub[1] = 1;
      sub[3] = 17;
      set32(sub + 4, 4);
      set32(sub + 8, 0);
      set32(sub + 12, 9 + (u32)sizeof kPng);
    }
    Array<u8>& data = out.emplace().bytes;
    out.last().tag = ot_tag('C', 'B', 'D', 'T');
    put32(data, 0x30000);
    const u8 metrics[] = {1, 3, 1, 10, 4};
    data.append(metrics, sizeof metrics);
    put32(data, (u32)sizeof kPng);
    data.append(kPng, sizeof kPng);
  };

  Array<u32> star_and_distinct;
  star_and_distinct.push(kStar);
  for (u32 i = 0; i < kDistinctEmoji; i++) star_and_distinct.push(0x1F300u + i);
  Array<u8> star_cmap = make_cmap(star_and_distinct.slice());

  // Hybrid cmap: U+2B50 -> glyph 2 (absent from CBDT), U+1F300 -> glyph 1 (present in CBDT).
  Array<u8> hybrid_cmap;
  {
    put16(hybrid_cmap, 0);
    put16(hybrid_cmap, 1);
    put16(hybrid_cmap, 3);
    put16(hybrid_cmap, 10);
    put32(hybrid_cmap, 12);
    put16(hybrid_cmap, 12);
    put16(hybrid_cmap, 0);
    put32(hybrid_cmap, 16 + 12 * 2);
    put32(hybrid_cmap, 0);
    put32(hybrid_cmap, 2);
    put32(hybrid_cmap, kStar);
    put32(hybrid_cmap, kStar);
    put32(hybrid_cmap, 2);  // glyph 2: no CBDT bitmap
    put32(hybrid_cmap, 0x1F300u);
    put32(hybrid_cmap, 0x1F300u);
    put32(hybrid_cmap, 1);  // glyph 1: has CBDT bitmap
  }

  Array<Table> none, cbdt_extra;
  build_unordered_cbdt_tables(cbdt_extra);
  Array<u8> mono_bytes = build_font(true, none, star_cmap.slice());
  Array<u8> cbdt_bytes = build_font(false, cbdt_extra, star_cmap.slice());
  Array<u8> hybrid_cbdt_bytes = build_font(true, cbdt_extra, hybrid_cmap.slice());

  Array<text::ShapeChar> stars;
  stars.resize(kChars);
  for (u32 i = 0; i < kChars; i++) stars[i] = {kStar, i * 3};

  // Case 1: FontCollection-managed primary CBDT font, two shape() calls of 100 x U+2B50.
  {
    text::FontCollection* c = text::fonts_create();
    REQUIRE(text::fonts_add(c, text::Generic::Sans, false, "cbdt-primary", cbdt_bytes.data, cbdt_bytes.len));
    text::ShapeParams sp;
    sp.fonts = c;
    sp.size = 16;
    Array<text::FaceRef> faces;
    Array<text::Glyph> glyphs;

    iw_test_cbdt_reads = 0;
    text::shape(sp, stars.slice(), 0, &faces, &glyphs);
    u32 first_reads = iw_test_cbdt_reads;
    REQUIRE_EQ(glyphs.len, kChars);
    EXPECT_EQ(glyphs[0].face, 0u);
    EXPECT_EQ(glyphs[0].id, 1u);
    if (test::verbose()) log_info("CBDT shape primary 1st call: %u reads", first_reads);
    EXPECT(first_reads <= kOnePrepareBudget + kChars * 48);

    faces.clear();
    glyphs.clear();
    iw_test_cbdt_reads = 0;
    text::shape(sp, stars.slice(), 0, &faces, &glyphs);
    u32 second_reads = iw_test_cbdt_reads;
    REQUIRE_EQ(glyphs.len, kChars);
    if (test::verbose()) log_info("CBDT shape primary 2nd call: %u reads", second_reads);
    EXPECT(second_reads <= kChars * 48);

    // Drawing through the glyph atlas after shaping reuses the same Font-owned cache without re-preparing.
    text::GlyphAtlas atlas;
    text::atlas_init(&atlas, 256, 1024);
    text::GlyphBitmap b;
    iw_test_cbdt_reads = 0;
    REQUIRE(text::atlas_color_glyph(&atlas, *faces[0].font, 1, 16, 0, 0, rgb(0x000000), &b));
    u32 draw_reads = iw_test_cbdt_reads;
    EXPECT(b.w == 3 && b.h == 1);
    if (test::verbose()) log_info("CBDT atlas draw after shape: %u reads", draw_reads);
    EXPECT(draw_reads <= 48u);
    text::atlas_destroy(&atlas);
    text::fonts_destroy(c);
  }

  // Case 2: Monochrome primary + FontCollection-managed CBDT fallback, two shape() calls + 32 distinct fallback lookups.
  {
    text::FontCollection* c = text::fonts_create();
    REQUIRE(text::fonts_add(c, text::Generic::Sans, false, "mono-primary", mono_bytes.data, mono_bytes.len));
    REQUIRE(text::fonts_add(c, text::Generic::Sans, true, "cbdt-fallback", cbdt_bytes.data, cbdt_bytes.len));
    text::ShapeParams sp;
    sp.fonts = c;
    sp.size = 16;
    Array<text::FaceRef> faces;
    Array<text::Glyph> glyphs;

    iw_test_cbdt_reads = 0;
    text::shape(sp, stars.slice(), 0, &faces, &glyphs);
    u32 first_reads = iw_test_cbdt_reads;
    REQUIRE_EQ(glyphs.len, kChars);
    EXPECT(glyphs[0].face != 0u);
    EXPECT(faces[glyphs[0].face].font->color & text::ColorCbdt);
    if (test::verbose()) log_info("CBDT shape fallback 1st call: %u reads", first_reads);
    EXPECT(first_reads <= kOnePrepareBudget + (kChars + 1) * 48);

    faces.clear();
    glyphs.clear();
    iw_test_cbdt_reads = 0;
    text::shape(sp, stars.slice(), 0, &faces, &glyphs);
    u32 second_reads = iw_test_cbdt_reads;
    REQUIRE_EQ(glyphs.len, kChars);
    EXPECT(glyphs[0].face != 0u);
    if (test::verbose()) log_info("CBDT shape fallback 2nd call: %u reads", second_reads);
    EXPECT(second_reads <= kChars * 48);

    // 32 distinct uncached Emoji_Presentation code points through fonts_fallback must not re-prepare.
    text::FaceRef primary = text::fonts_match(c, sp.style);
    iw_test_cbdt_reads = 0;
    for (u32 i = 0; i < kDistinctEmoji; i++) {
      text::FaceRef fb = text::fonts_fallback(c, sp.style, primary, 0x1F300u + i);
      EXPECT(fb.font && (fb.font->color & text::ColorCbdt));
    }
    u32 distinct_reads = iw_test_cbdt_reads;
    if (test::verbose()) log_info("CBDT fonts_fallback 32 distinct emoji: %u reads", distinct_reads);
    EXPECT(distinct_reads <= kDistinctEmoji * 48);
    text::fonts_destroy(c);
  }

  // Case 3: Standalone external CBDT primary font not owned by FontCollection shares Font's cache across calls and draw.
  {
    text::Font standalone;
    REQUIRE(text::font_init(&standalone, cbdt_bytes.data, cbdt_bytes.len, 0));
    text::FontCollection* empty = text::fonts_create();
    text::ShapeParams sp;
    sp.fonts = empty;
    sp.size = 16;
    Array<text::FaceRef> faces;
    faces.push({&standalone, text::SynthNone});
    Array<text::Glyph> glyphs;

    iw_test_cbdt_reads = 0;
    text::shape(sp, stars.slice(), 0, &faces, &glyphs);
    u32 standalone_reads = iw_test_cbdt_reads;
    REQUIRE_EQ(glyphs.len, kChars);
    EXPECT_EQ(glyphs[0].face, 0u);
    if (test::verbose()) log_info("CBDT shape standalone 1st call 100x U+2B50: %u reads", standalone_reads);
    EXPECT(standalone_reads <= kOnePrepareBudget + kChars * 48);

    faces.clear();
    faces.push({&standalone, text::SynthNone});
    glyphs.clear();
    iw_test_cbdt_reads = 0;
    text::shape(sp, stars.slice(), 0, &faces, &glyphs);
    u32 standalone_second_reads = iw_test_cbdt_reads;
    REQUIRE_EQ(glyphs.len, kChars);
    EXPECT_EQ(glyphs[0].face, 0u);
    if (test::verbose()) log_info("CBDT shape standalone 2nd call 100x U+2B50: %u reads", standalone_second_reads);
    EXPECT(standalone_second_reads <= kChars * 48);

    text::GlyphAtlas atlas;
    text::atlas_init(&atlas, 256, 1024);
    text::GlyphBitmap b;
    iw_test_cbdt_reads = 0;
    REQUIRE(text::atlas_color_glyph(&atlas, standalone, 1, 16, 0, 0, rgb(0x000000), &b));
    u32 standalone_draw_reads = iw_test_cbdt_reads;
    EXPECT(b.w == 3 && b.h == 1);
    if (test::verbose()) log_info("CBDT standalone atlas draw after shape: %u reads", standalone_draw_reads);
    EXPECT(standalone_draw_reads <= 48u);
    text::atlas_destroy(&atlas);
    text::fonts_destroy(empty);
    text::font_unload(&standalone);
  }

  // Case 4: Hybrid CBDT fallback missing glyph 2 for U+2B50 (returned as outline fallback because
  // Generic::Sans is empty) keeps monochrome Mono primary without re-preparing on every miss.
  {
    text::FontCollection* c = text::fonts_create();
    REQUIRE(text::fonts_add(c, text::Generic::Mono, false, "mono-primary", mono_bytes.data, mono_bytes.len));
    REQUIRE(text::fonts_add(c, text::Generic::Sans, true, "cbdt-hybrid", hybrid_cbdt_bytes.data, hybrid_cbdt_bytes.len));
    text::ShapeParams sp;
    sp.fonts = c;
    sp.style.family = text::Generic::Mono;
    sp.size = 16;
    Array<text::FaceRef> faces;
    Array<text::Glyph> glyphs;

    iw_test_cbdt_reads = 0;
    text::shape(sp, stars.slice(), 0, &faces, &glyphs);
    u32 first_reads = iw_test_cbdt_reads;
    REQUIRE_EQ(glyphs.len, kChars);
    EXPECT_EQ(glyphs[0].face, 0u);
    if (test::verbose()) log_info("CBDT shape hybrid miss 1st call: %u reads", first_reads);
    EXPECT(first_reads <= kOnePrepareBudget + (kChars + 1) * 48);

    faces.clear();
    glyphs.clear();
    iw_test_cbdt_reads = 0;
    text::shape(sp, stars.slice(), 0, &faces, &glyphs);
    u32 second_reads = iw_test_cbdt_reads;
    REQUIRE_EQ(glyphs.len, kChars);
    EXPECT_EQ(glyphs[0].face, 0u);
    if (test::verbose()) log_info("CBDT shape hybrid miss 2nd call: %u reads", second_reads);
    EXPECT(second_reads <= kChars * 48);
    text::fonts_destroy(c);
  }
}

// COLR v0 layer stacks allow complex multi-layer emoji (e.g. 64-layer stacks and up to 256 layers)
// while safely rejecting corrupt >256-layer stacks without OOM or UB.
TEST(color_emoji_colr_caps_layer_count_at_256) {
  auto make_colr_font = [](u16 nlayers) {
    Array<Table> extra;
    Array<u8>& c = extra.emplace().bytes;
    extra.last().tag = ot_tag('C', 'O', 'L', 'R');
    put16(c, 0);   // version 0
    put16(c, 1);   // 1 base glyph record
    put32(c, 14);  // base records at +14
    put32(c, 20);  // layer records at +20
    put16(c, nlayers);
    put16(c, 1);   // glyph 1
    put16(c, 0);   // first layer 0
    put16(c, nlayers);
    for (u16 i = 0; i + 1 < nlayers; i++) {
      put16(c, 2);  // "O"
      put16(c, 0);  // palette entry 0 (red)
    }
    put16(c, 1);  // top layer "A"
    put16(c, 1);  // palette entry 1 (blue)
    Array<u8>& p = extra.emplace().bytes;
    extra.last().tag = ot_tag('C', 'P', 'A', 'L');
    put16(p, 0);
    put16(p, 2);
    put16(p, 1);
    put16(p, 2);
    put32(p, 14);
    put16(p, 0);
    const u8 bgra[] = {0, 0, 255, 255, 255, 0, 0, 255};  // red, blue
    p.append(bgra, sizeof bgra);
    return build_font(true, extra);
  };
  // 64-layer COLR v0 glyph (>32 layers, matching multi-layer emoji) renders all layers cleanly.
  Array<u8> mid_bytes = make_colr_font(64);
  text::FontCollection* col = text::fonts_create();
  bool added = text::fonts_add(col, text::Generic::Sans, false, "colr-64", mid_bytes.data, mid_bytes.len);
  if (!added) text::fonts_destroy(col);
  REQUIRE(added);
  {
    Scene s(col, "\xF0\x9F\x91\x8D", 40);
    REQUIRE(s.draw(rgb(0x000000)));
    EXPECT(s.count(reddish) > 20);
    EXPECT(s.count(blueish) > 20);
  }

  // Exact boundary: 256 layers allowed; 257 and 512 layers safely rejected.
  Array<u8> max_bytes = make_colr_font(256), over_bytes = make_colr_font(257), huge_bytes = make_colr_font(512);
  text::Font max_font, over_font, huge_font;
  REQUIRE(text::font_init(&max_font, max_bytes.data, max_bytes.len));
  REQUIRE(text::font_init(&over_font, over_bytes.data, over_bytes.len));
  REQUIRE(text::font_init(&huge_font, huge_bytes.data, huge_bytes.len));
  text::GlyphAtlas atlas;
  text::atlas_init(&atlas, 256, 1024);
  text::GlyphBitmap b;
  EXPECT(text::atlas_color_glyph(&atlas, max_font, 1, 24, 0, 0, rgb(0x000000), &b));
  EXPECT(b.w > 0 && b.h > 0);
  EXPECT(!text::atlas_color_glyph(&atlas, over_font, 1, 24, 0, 0, rgb(0x000000), &b));
  EXPECT(!text::atlas_color_glyph(&atlas, huge_font, 1, 24, 0, 0, rgb(0x000000), &b));
  text::atlas_destroy(&atlas);
  text::font_unload(&max_font);
  text::font_unload(&over_font);
  text::font_unload(&huge_font);
#if IW_OS_WINDOWS
  // Real-world check: U+1F46A (family, 33 layers in Windows Segoe UI Emoji) renders in color.
  Scene win(nullptr, "\xF0\x9F\x91\xAA", 32, 64, 56);
  REQUIRE(win.draw(rgb(0x000000)));
  EXPECT(win.count(chromatic) > 50);
#endif
}

// Repeated CBDT misses reuse the prepared CBLC index instead of re-validating every strike on each miss.
TEST(color_emoji_cbdt_caches_index_across_misses) {
  constexpr u32 count = 64;
  Array<Table> extra;
  Array<u8>& loc = extra.emplace().bytes;
  extra.last().tag = ot_tag('C', 'B', 'L', 'C');
  u32 block_size = count * 24;
  put32(loc, 0x30000);
  put32(loc, 1);
  put32(loc, 56);
  put32(loc, block_size);
  put32(loc, count);
  put32(loc, 0);
  for (u32 i = 0; i < 24; i++) loc.push(0);
  put16(loc, 1);
  put16(loc, 200);
  loc.push(16);
  loc.push(16);
  loc.push(32);
  loc.push(1);
  u32 block_at = loc.len;
  loc.resize(block_at + block_size);
  memset(loc.data + block_at, 0, block_size);
  // Glyph 1 plus 63 higher glyphs in scrambled physical subtable order so valid_block sorts them.
  for (u32 i = 0; i < count; i++) {
    u16 gid = i == 0 ? 1 : (u16)(100 + i);
    u8* entry = loc.data + block_at + i * 8;
    entry[0] = (u8)(gid >> 8);
    entry[1] = (u8)gid;
    entry[2] = (u8)(gid >> 8);
    entry[3] = (u8)gid;
    u32 start = count * 8 + ((i * 13) % count) * 16;
    set32(entry + 4, start);
    u8* sub = loc.data + block_at + start;
    sub[1] = 1;
    sub[3] = 17;
    set32(sub + 4, 4);
    set32(sub + 8, 0);
    set32(sub + 12, 9 + (u32)sizeof kPng);
  }
  Array<u8>& data = extra.emplace().bytes;
  extra.last().tag = ot_tag('C', 'B', 'D', 'T');
  put32(data, 0x30000);
  const u8 metrics[] = {1, 3, 1, 10, 4};
  data.append(metrics, sizeof metrics);
  put32(data, (u32)sizeof kPng);
  data.append(kPng, sizeof kPng);

  Array<u8> bytes = build_font(false, extra);
  text::Font f;
  REQUIRE(text::font_init(&f, bytes.data, bytes.len));
  text::GlyphAtlas atlas;
  text::atlas_init(&atlas, 256, 1024);
  text::GlyphBitmap b;
  // First lookup prepares the index and decodes glyph 1.
  REQUIRE(text::atlas_color_glyph(&atlas, f, 1, 16, 0, 0, rgb(0x000000), &b));
  EXPECT(b.w == 3 && b.h == 1);
  // 32 distinct misses (absent glyph 2 at 32 sizes) must not rebuild the 64-entry CBLC index.
  iw_test_cbdt_reads = 0;
  for (u32 i = 0; i < 32; i++) EXPECT(!text::atlas_color_glyph(&atlas, f, 2, 16.0f + (f32)i, 0, 0, rgb(0x000000), &b));
  if (test::verbose()) log_info("CBDT cached misses: %u word reads over 32 misses", iw_test_cbdt_reads);
  EXPECT(iw_test_cbdt_reads <= 2048u);
  text::atlas_destroy(&atlas);
  text::font_unload(&f);
}

}  // namespace iw::test_color_emoji
