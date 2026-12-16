#pragma once
// Glyph cache. Glyphs are rasterized on first use into one 8-bit coverage atlas kept on the CPU;
// the renderer uploads the dirty rect once per frame (atlas_upload). Entries are keyed by font,
// glyph id, size (1/4 px steps), horizontal pen phase (1/4 px steps) and synthesis (bold,
// oblique). A hit is one hash lookup.
//
// Space: the atlas is a grid of square plots, each packed by its own skyline. When nothing fits,
// the atlas grows (its side doubles up to max_size; texels keep their coordinates and atlas_upload
// recreates the texture), and at max_size the least recently used plot is evicted: its glyphs are
// forgotten and epoch changes. Plots used in the current frame (stamped since atlas_begin_frame)
// are evicted only when every plot is. Both events set `redraw` when they can affect the frame
// being built (a new texture, or quads sampling texels that now hold other glyphs): build the
// frame again after atlas_upload. Glyphs too large for a plot are rasterized at a power-of-two
// reduced scale and drawn magnified (dw x dh).
//
// Color glyphs (atlas_color_glyph: COLR layers, sbix and CBDT bitmap strikes) live in a second
// atlas of premultiplied RGBA texels with the same plots, growth and eviction (ColorAtlas, created
// by the first color glyph: text without one allocates nothing for it). Its evictions change the
// coverage atlas's epoch and set its redraw, so callers check one atlas.
#include "gpu/gpu.h"
#include "text/font.h"

namespace iw::ui { struct PositionedGlyphCache; }

namespace iw::text {

struct ColorAtlas;

constexpr u32 kSubpixel = 4;  // horizontal pen phases per pixel

// Synthesis applied when rasterizing (values match text::Synth).
enum GlyphStyle : u8 { GlyphBold = 1, GlyphOblique = 2 };

// Coverage correction for the text color, Skia's "mask gamma" preblend: coverage is adjusted per
// luminance of the text color (8 buckets) so that blending in sRGB space looks like Chromium's
// grayscale antialiasing (fitted to Edge on Windows: contrast 1, sRGB transfer; dark text keeps
// about its geometric coverage, light text gains ink). The bucket is part of the glyph key.
u32 text_luminance_bucket(Color c);
// atlas_glyph style bits: synthesis (GlyphStyle) and the luminance bucket of the text color.
inline u32 glyph_style(u8 synth, Color text) { return (u32)synth | text_luminance_bucket(text) << 4; }
// The 256 entry coverage table of a bucket (0..7).
const u8* atlas_gamma_table(u32 bucket);

struct GlyphBitmap {
  u16 x = 0, y = 0;    // atlas texels
  u16 w = 0, h = 0;    // texels, 0 x 0 for glyphs without ink (space)
  i16 ox = 0, oy = 0;  // quad top-left relative to the pen (whole pixel x, baseline y), px
  u16 dw = 0, dh = 0;  // quad size, px (w x h unless the glyph was too large for a plot)
};

// Non-copyable: owns the pixel buffer.
struct GlyphAtlas {
  struct Node {
    i32 x, y, w;  // skyline segment: columns [x, x + w) of the plot are used down to row y
  };
  struct Plot {
    Array<Node> skyline;  // segments sorted by x, plot coordinates
    Array<u64> keys;      // glyphs packed here (forgotten on eviction)
    u32 used = 0;         // frame of the last use
  };
  i32 size = 0;          // width and height, texels
  i32 max_size = 0;      // growth limit
  i32 plot = 0;          // plot side, texels
  u32 plot_shift = 0;    // log2(plot)
  u32 grid = 0;          // plots per row of the max size grid
  u32 texel_bytes = 1;
  u8* pixels = nullptr;  // size * size texels: coverage, or premultiplied RGBA (texel_bytes 4)
  RectI dirty;           // texels written since the last upload
  RectI used;            // texels ever written (a recreated texture gets them all)
  Array<Plot> plots;     // grid * grid, row-major; those inside size are in use
  u32 current = 0;       // the plot that took the last allocation
  HashMap<u64, GlyphBitmap> glyphs;
  gfx::Path path;        // outline buffer, reused
  u32 frame = 1;         // stamp of plots used by the frame being built
  bool paint_finished = false;  // changes between paints first count toward the upcoming logical frame
  bool redraw = false;   // a plot used by this frame was evicted: build the frame again
  u32 epoch = 0;         // changes whenever texels are reclaimed: rects from atlas_alloc are stale
  u64 identity = 0;      // distinct across initialized atlases, also renewed if epoch wraps
  // Non-owning lists of layout-owned caches: ordinary and awaiting capacity reclamation.
  struct PositionedList { ui::PositionedGlyphCache *head = nullptr, *tail = nullptr; };
  PositionedList positioned[2];
  u64 paint_frame = 1;   // logical frames, excluding atlas retries within the same repaint
  gpu::Texture texture = 0;  // managed by atlas_upload
  i32 texture_size = 0;
  u32 rasterized = 0;    // stats: glyphs rasterized, time spent, clears, evictions, growths
  u64 raster_ns = 0;
  u32 clears = 0;
  u32 evictions = 0;
  u32 grows = 0;
  u32 lookups = 0;       // stats: atlas_glyph and atlas_find calls (hits and misses)
  ColorAtlas* color = nullptr;  // color glyphs, created on first use (atlas_color_glyph)

  GlyphAtlas() = default;
  ~GlyphAtlas();
  GlyphAtlas(const GlyphAtlas&) = delete;
  GlyphAtlas& operator=(const GlyphAtlas&) = delete;
};

// GlyphAtlas::color. Glyph keys: font id, glyph id, size (1/4 px, 18 bits), a hash of the text color
// (10 bits, foreground layers only), synthesis and pen phase (COLR only: bitmaps are drawn at whole
// pixels). Glyphs without a color form are remembered as 0 x 0 entries with dw kNoColor.
struct ColorAtlas {
  GlyphAtlas atlas;  // RGBA texels, initialized by the first glyph with ink
  HashMap<u64, Color> foreground;  // the exact text color of each glyph with foreground layers
  Array<u8> mask;    // a layer's coverage, reused
  static constexpr u16 kNoColor = 0xFFFF;
};

// size and max_size are powers of two (max_size below size means no growth). Plots are 512
// texels (the whole atlas when it is smaller). texel_bytes 4: premultiplied RGBA texels (the color
// atlas; atlas_alloc and atlas_glyph are for coverage atlases).
void atlas_init(GlyphAtlas* a, i32 size = 1024, i32 max_size = 4096, u32 texel_bytes = 1);
void atlas_destroy(GlyphAtlas* a);
// Forgets every glyph and rect (epoch changes). Cheap: texels are reused without clearing (each
// glyph zeroes its border).
void atlas_clear(GlyphAtlas* a);
// Starts a frame: plots used from now on are kept when space runs out, redraw is reset.
void atlas_begin_frame(GlyphAtlas* a);
// Reserves a w x h texel rect for content rasterized by the caller (icons, shapes), packed with the
// glyphs. Its texels start zeroed, with a zero border so linear filtering never mixes neighbors,
// and are marked dirty: write the coverage before the next upload. The rect stays valid while
// a->epoch is unchanged; after a change, allocate and rasterize again. Space is found by growing
// or evicting (see above; check a->redraw after building a frame). Returns false only for rects
// larger than a plot. A 0 x 0 request succeeds with an empty rect.
bool atlas_alloc(GlyphAtlas* a, i32 w, i32 h, RectI* out);
// Marks the plot of a rect from atlas_alloc as used by this frame (rects drawn every frame stay).
void atlas_touch(GlyphAtlas* a, RectI r);
// Caches a client bitmap (a rect from atlas_alloc) under key in the glyph map: atlas_find finds it,
// and evicting its plot forgets it, like a glyph. Keys with font id 0 (the top 16 bits) are free
// for clients (fonts start at 1); icons use them.
void atlas_remember(GlyphAtlas* a, u64 key, const GlyphBitmap& b);
// The cached glyph, rasterized on first use. sub is the pen phase (0..kSubpixel-1), style the
// glyph_style bits (synthesis and text luminance bucket; 0 is regular dark text). Always succeeds
// (space comes from growth or eviction, see redraw); glyphs without ink come back 0 x 0. Returns
// false only for malformed requests (never today: kept for callers written against the failing
// version).
inline bool atlas_glyph(GlyphAtlas* a, const Font& f, u16 glyph, f32 px, u32 sub, GlyphBitmap* out, u32 style = 0);
// Quad of a glyph drawn with its pen at whole pixel x and baseline y (device px).
inline Rect glyph_rect(const GlyphBitmap& b, f32 x, f32 y) {
  return {x + (f32)b.ox, y + (f32)b.oy, x + (f32)b.ox + (f32)b.dw, y + (f32)b.oy + (f32)b.dh};
}
inline RectI glyph_texels(const GlyphBitmap& b) { return {b.x, b.y, b.x + b.w, b.y + b.h}; }

// Uploads the dirty texels, creating the texture first (or again after the atlas grew: every
// used texel is uploaded to the new one). The color atlas's texture too.
void atlas_upload(GlyphAtlas* a, gpu::Backend* b);
// Forgets the textures without destroying them (their backend is gone): the next upload creates them.
void atlas_drop_texture(GlyphAtlas* a);
// Destroys the textures (b: the backend that created them) and forgets them.
void atlas_release_textures(GlyphAtlas* a, gpu::Backend* b);

// Textures a render thread could not create after all (Backend::texture_failed, out of video
// memory): the atlas's are released and created again by a later upload. The first failure lets
// the next upload create them at once; each later one waits, from 25 ms doubling up to 1 s, so a
// device that stays short of memory gets no create per frame. A second without failures starts
// over.
struct AtlasRecovery {
  u64 retry_at = 0;      // no upload before this (time_ns on the caller's clock; 0: none)
  u64 last_failure = 0;
  u32 failures = 0;
};
// t, from texture_failed: true when it is one of a's textures (the coverage or the color page's),
// which are then destroyed and forgotten. The caller repaints what drew with them.
bool atlas_texture_failed(GlyphAtlas* a, AtlasRecovery* r, gpu::Backend* b, gpu::Texture t, u64 now);
// False while a failure's wait runs (upload nothing). *recovered: the wait just ended (the caller
// repaints the text drawn meanwhile, without the textures).
bool atlas_may_upload(AtlasRecovery* r, u64 now, bool* recovered);

// Splits a pen x position into a whole pixel and a pen phase. (The floor without floorf: a library
// call on the x86-64 baseline, once per glyph; x is in the i32 range, as the result is.)
inline i32 pen_snap(f32 x, u32* sub) {
  i32 ix = (i32)x;
  ix -= (f32)ix > x;
  f32 fl = (f32)ix;
  u32 s = (u32)((x - fl) * (f32)kSubpixel + 0.5f);
  if (s == kSubpixel) {
    s = 0;
    ix++;
  }
  *sub = s;
  return ix;
}

// atlas_glyph's rasterization path (a cache miss). key: font id, glyph, size, style and phase.
bool atlas_glyph_miss(GlyphAtlas* a, const Font& f, u16 glyph, u64 key, GlyphBitmap* out, u32 style);

inline bool atlas_glyph(GlyphAtlas* a, const Font& f, u16 glyph, f32 px, u32 sub, GlyphBitmap* out, u32 style) {
  IW_ASSERT(sub < kSubpixel && px > 0 && px < 65536);
  u32 q = (u32)(px * 4.0f + 0.5f);  // size in 1/4 px
  u64 key = (u64)f.id << 48 | (u64)glyph << 32 | (u64)q << 8 | (u64)((style >> 4 & 7) << 4 | (style & 3) << 2 | sub);
  a->lookups++;
  if (const GlyphBitmap* g = a->glyphs.find(key)) {
    if (g->w) a->plots[((u32)g->y >> a->plot_shift) * a->grid + ((u32)g->x >> a->plot_shift)].used = a->frame;
    *out = *g;
    return true;
  }
  return atlas_glyph_miss(a, f, glyph, key, out, style);
}

// The color form of a glyph of a font with color tables (f.color != 0): its COLR layers (palette 0,
// foreground layers in the text color fg), or the sbix or CBDT strike nearest px, scaled. Drawn on
// first use into a->color (created then), premultiplied RGBA: draw out with DrawList::image on
// a->color->atlas.texture, at glyph_rect like atlas_glyph's. False when the glyph has no color form
// (draw it with atlas_glyph). Space comes from growth and eviction like atlas_glyph's; both, and the
// first texture, show in a->redraw and a->epoch.
inline bool atlas_color_glyph(GlyphAtlas* a, const Font& f, u16 glyph, f32 px, u32 sub, u8 synth, Color fg, GlyphBitmap* out);

inline u64 color_glyph_key(const Font& f, u16 glyph, f32 px, u32 sub, u8 synth, Color fg) {
  u64 q = (u64)(px * 4.0f + 0.5f) & 0x3FFFF;
  u64 key = (u64)f.id << 48 | (u64)glyph << 32 | q << 14;
  if (!(f.color & ColorLayers)) return key;
  key |= (u64)((synth & 3) << 2 | sub);
  if (f.color & ColorForeground) key |= (u64)(((u32)fg.r | (u32)fg.g << 8 | (u32)fg.b << 16 | (u32)fg.a << 24) * 0x9E3779B1u >> 22) << 4;
  return key;
}

inline bool foreground_matches(const ColorAtlas* c, u64 key, Color fg) {
  const Color* baked = c->foreground.find(key);
  return baked && *baked == fg;
}

// atlas_color_glyph's drawing path (a cache miss, or a foreground hash collision).
bool atlas_color_glyph_miss(GlyphAtlas* a, const Font& f, u16 glyph, f32 px, u64 key, Color fg, GlyphBitmap* out);

inline bool atlas_color_glyph(GlyphAtlas* a, const Font& f, u16 glyph, f32 px, u32 sub, u8 synth, Color fg, GlyphBitmap* out) {
  IW_ASSERT(f.color && sub < kSubpixel && px > 0 && px < 65536);
  fg.a = 255;  // the quad applies the text's alpha to the whole glyph
  u64 key = color_glyph_key(f, glyph, px, sub, synth, fg);
  if (ColorAtlas* c = a->color) {
    const GlyphBitmap* g = c->atlas.glyphs.find(key);
    if (g && (!(f.color & ColorForeground) || g->dw == ColorAtlas::kNoColor || foreground_matches(c, key, fg))) {
      a->lookups++;
      if (g->dw == ColorAtlas::kNoColor) return false;
      if (g->w) {
        c->atlas.plots[((u32)g->y >> c->atlas.plot_shift) * c->atlas.grid + ((u32)g->x >> c->atlas.plot_shift)].used = a->frame;
        if (!c->atlas.texture) a->redraw = true;
      }
      *out = *g;
      return true;
    }
  }
  return atlas_color_glyph_miss(a, f, glyph, px, key, fg, out);
}

// The client bitmap cached under key by atlas_remember (its plot marked used by this frame), or null.
inline const GlyphBitmap* atlas_find(GlyphAtlas* a, u64 key) {
  a->lookups++;
  const GlyphBitmap* g = a->glyphs.find(key);
  if (g && g->w) a->plots[((u32)g->y >> a->plot_shift) * a->grid + ((u32)g->x >> a->plot_shift)].used = a->frame;
  return g;
}

}  // namespace iw::text
