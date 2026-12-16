// inkwell icons: the compact data of icons_data.inc (concatenated strings and offsets, no pointer
// tables), its decoder, and rasterization: stroke outline (gfx::stroke_path) plus filled elements,
// as two layers of the exact filler, straight into the glyph atlas.
#include "ui/icons.h"
#include "gfx/stroke.h"
#include "gfx/weighted_internal.h"
#include "gfx/svg.h"
#include "text/font.h"
#include <stdlib.h>

namespace iw::ui {

namespace icon_data {

// Element strings, kebab-case names and PascalCase names of the icons in id order, concatenated.
constexpr char kElements[] =
#define IW_ICON(name, kebab, data) data
#define IW_ICON_ALIAS(name, icon, kebab)
#include "ui/icons_data.inc"
#undef IW_ICON
#undef IW_ICON_ALIAS
    ;
constexpr u16 kElementsLen[] = {
#define IW_ICON(name, kebab, data) (u16)(sizeof(data) - 1),
#define IW_ICON_ALIAS(name, icon, kebab)
#include "ui/icons_data.inc"
#undef IW_ICON
#undef IW_ICON_ALIAS
};
constexpr char kNames[] =
#define IW_ICON(name, kebab, data) kebab #name
#define IW_ICON_ALIAS(name, icon, kebab) kebab #name
#include "ui/icons_data.inc"
#undef IW_ICON
#undef IW_ICON_ALIAS
    ;
// Lengths of each icon's and then each alias's two names.
constexpr u8 kNamesLen[][2] = {
#define IW_ICON(name, kebab, data) {(u8)(sizeof(kebab) - 1), (u8)(sizeof(#name) - 1)},
#define IW_ICON_ALIAS(name, icon, kebab) {(u8)(sizeof(kebab) - 1), (u8)(sizeof(#name) - 1)},
#include "ui/icons_data.inc"
#undef IW_ICON
#undef IW_ICON_ALIAS
};
constexpr IconId kNameIds[] = {
#define IW_ICON(name, kebab, data) icons::name,
#define IW_ICON_ALIAS(name, icon, kebab) icons::name,
#include "ui/icons_data.inc"
#undef IW_ICON
#undef IW_ICON_ALIAS
};
static_assert(IW_COUNT(kElementsLen) == kIconCount, "one element string per icon");
static_assert(IW_COUNT(kNamesLen) == IW_COUNT(kNameIds), "two names per icon and alias");

template<usize N> struct Offsets {
  u32 at[N + 1];
};
template<usize N> constexpr Offsets<N> offsets(const u16 (&len)[N]) {
  Offsets<N> o = {};
  for (usize i = 0; i < N; i++) o.at[i + 1] = o.at[i] + len[i];
  return o;
}
constexpr Offsets<kIconCount> kElementsAt = offsets(kElementsLen);
static_assert(kElementsAt.at[kIconCount] == sizeof(kElements) - 1, "element offsets");

Str elements(IconId id) { return Str(kElements + kElementsAt.at[id - 1], kElementsLen[id - 1]); }

// Bytes of read-only icon data in the binary (elements, names, offsets), for the memory report.
constexpr usize kStaticBytes =
    sizeof(kElements) + sizeof(kElementsLen) + sizeof(kNames) + sizeof(kNamesLen) + sizeof(kNameIds) + sizeof(kElementsAt);
usize static_bytes() { return kStaticBytes; }

// Every name (both spellings, aliases included) to its icon, built on the first lookup.
HashMap<Str, IconId> g_names;
Str g_kebab[kIconCount + 1];
usize name_map_bytes() { return (usize)g_names.cap * (sizeof(u32) + sizeof(Str) + sizeof(IconId)); }

void build_names() {
  g_names.reserve((u32)(2 * IW_COUNT(kNameIds)));
  const char* p = kNames;
  for (u32 i = 0; i < IW_COUNT(kNameIds); i++) {
    Str kebab(p, kNamesLen[i][0]);
    Str pascal(p + kNamesLen[i][0], kNamesLen[i][1]);
    p += kNamesLen[i][0] + kNamesLen[i][1];
    g_names.set(kebab, kNameIds[i]);
    g_names.set(pascal, kNameIds[i]);
    if (i < kIconCount) g_kebab[kNameIds[i]] = kebab;
  }
}

// Tag letters separate the elements; they never occur in path data or numbers.
IW_INLINE bool is_tag(char c) {
  switch (c | 0x20) {
    case 'p': case 'o': case 'u': case 'r': case 'i': case 'y': case 'g':
      return true;
    default:
      return false;
  }
}

// All of s as min..max numbers.
bool numbers(Str s, f32* v, u32 min, u32 max, u32* n) {
  u32 k = 0;
  f32 x;
  while (gfx::svg_number(&s, &x)) {
    if (k == max) return false;
    v[k++] = x;
  }
  for (char c : s)
    if (c != ' ') return false;
  *n = k;
  return k >= min;
}

// Decodes elements (see icons_data.inc) into stroke, the filled ones into fill too, and (if starts is
// not null) the verb and point index where each element begins in stroke. Filled circles,
// ellipses and rects no thicker than 2 * covered (every point inside within covered of the edge)
// are left out of fill: a stroke covered * 2 wide covers them. Untrusted-input safe like the SVG
// parser; false for malformed data.
bool decode(Str data, gfx::Path* stroke, gfx::Path* fill, Array<u32>* starts, f32 covered) {
  const char* p = data.ptr;
  const char* end = p + data.len();
  if (p < end && *p == '~') ++p;
  bool ok = true;
  while (p < end) {
    char tag = *p++;
    const char* q = p;
    while (q < end && !is_tag(*q)) q++;
    Str args(p, (usize)(q - p));
    p = q;
    u32 verbs = stroke->verbs.len, points = stroke->points.len;
    if (starts) {
      starts->push(verbs);
      starts->push(points);
    }
    f32 v[6];
    u32 n = 0;
    f32 inradius = -1;  // of circles, ellipses and rects; -1: unknown
    switch (is_tag(tag) ? tag | 0x20 : 0) {
      case 'p': ok = gfx::svg_path(args, stroke) && ok; break;
      case 'o':
        if (!numbers(args, v, 3, 3, &n)) return false;
        gfx::svg_circle(v[0], v[1], v[2], stroke);
        inradius = v[2];
        break;
      case 'u':
        if (!numbers(args, v, 4, 4, &n)) return false;
        gfx::svg_ellipse(v[0], v[1], v[2], v[3], stroke);
        inradius = min(v[2], v[3]);
        break;
      case 'r':
        if (!numbers(args, v, 4, 6, &n)) return false;
        gfx::svg_rect(v[0], v[1], v[2], v[3], n > 4 ? v[4] : 0, n > 5 ? v[5] : n > 4 ? v[4] : 0, stroke);
        inradius = 0.5f * min(v[2], v[3]);
        break;
      case 'i':
        if (!numbers(args, v, 4, 4, &n)) return false;
        gfx::svg_line(v[0], v[1], v[2], v[3], stroke);
        break;
      case 'y': ok = gfx::svg_polyline(args, false, stroke) && ok; break;
      case 'g': ok = gfx::svg_polyline(args, true, stroke) && ok; break;
      default: return false;
    }
    if (fill && tag >= 'a' && !(inradius >= 0 && inradius <= covered)) {
      fill->verbs.append(stroke->verbs.data + verbs, stroke->verbs.len - verbs);
      fill->points.append(stroke->points.data + points, stroke->points.len - points);
    }
  }
  return ok;
}

// Reused geometry buffers: no allocation once they have grown to the largest icon.
struct Workspace {
  gfx::weighted::Interior inner;
  gfx::Path stroke, fill, outline;
  Array<u32> starts;          // element starts in stroke (IconPaint::Fill and StrokeAndFill)
  Array<gfx::Path> elements;  // one per element when every element is filled; never shrinks
  Array<gfx::FillLayer> layers;
};
Workspace g_work;

// Decodes icon id and strokes it at a size of `size` px: the layers to fill, in viewBox units
// (the callers set their transforms). Empty for unknown ids.
Slice<gfx::FillLayer> prepare(IconId id, f32 size, f32 stroke_width, f32 tolerance, IconPaint paint) {
  Workspace& w = g_work;
  w.inner = {};
  w.stroke.clear();
  w.fill.clear();
  w.outline.clear();
  w.starts.clear();
  w.layers.clear();
  bool fill_all = paint == IconPaint::Fill || paint == IconPaint::StrokeAndFill;
  if (paint == IconPaint::Duotone && stroke_width <= 0 && id > 0 && id <= kIconCount && size > 0) {
    Str data = elements(id);
    if (data.ptr[0] == '~') {
      usize end = 2;
      while (end < data.len() && !is_tag(data.ptr[end])) ++end;
      if (decode({data.ptr, end}, &w.stroke, nullptr, nullptr, 0)) {
        w.inner = {0, w.stroke.verbs.len, true};
        w.layers.push({&w.stroke});
      }
    }
    return w.layers.slice();
  }
  // Stroke paints the fill of the set's solid dots too, unless the stroke covers them.
  f32 covered = !fill_all && stroke_width > 0 ? 0.5f * stroke_width : 0;
  if (id == 0 || id > kIconCount || !(size > 0) ||
      !decode(elements(id), &w.stroke, &w.fill, fill_all ? &w.starts : nullptr, covered))
    return {};
  if (paint != IconPaint::Fill && stroke_width > 0) {
    gfx::StrokeStyle style = {.width = stroke_width, .cap = gfx::LineCap::Round, .join = gfx::LineJoin::Round};
    if (paint == IconPaint::Duotone && elements(id).ptr[0] == '~')
      gfx::weighted::stroke(w.stroke, style, tolerance * kIconGrid / size, &w.outline, &w.inner);
    else
      gfx::stroke_path(w.stroke, style, tolerance * kIconGrid / size, &w.outline);
    w.layers.push({&w.outline});
  }
  if (!fill_all) {
    if (w.fill.verbs.len) w.layers.push({&w.fill});  // the set's solid dots
    return w.layers.slice();
  }

  // SVG fills each element on its own (its open subpaths closed): one non-zero layer each.
  u32 count = w.starts.len / 2;
  while (w.elements.len < count) w.elements.emplace();
  for (u32 i = 0; i < count; i++) {
    u32 v0 = w.starts[2 * i], p0 = w.starts[2 * i + 1];
    u32 v1 = i + 1 < count ? w.starts[2 * i + 2] : w.stroke.verbs.len;
    u32 p1 = i + 1 < count ? w.starts[2 * i + 3] : w.stroke.points.len;
    gfx::Path& e = w.elements[i];
    e.clear();
    e.verbs.append(w.stroke.verbs.data + v0, v1 - v0);
    e.points.append(w.stroke.points.data + p0, p1 - p0);
    w.layers.push({&e});
  }
  return w.layers.slice();
}

void raster(Slice<gfx::FillLayer> layers, u8* out, i32 w, i32 h, i32 stride, f32 tolerance) {
  if (g_work.inner.end > g_work.inner.begin)
    gfx::weighted::fill(layers, g_work.inner, out, w, h, stride, tolerance);
  else
    gfx::fill_layers(layers, out, w, h, stride, tolerance);
}

}  // namespace icon_data

IconId icon_find(Str name) {
  using namespace icon_data;
  if (g_names.len == 0) build_names();
  const IconId* id = g_names.find(name);
  return id ? *id : icons::None;
}

Str icon_name(IconId id) {
  using namespace icon_data;
  if (id == 0 || id > kIconCount) return {};
  if (g_names.len == 0) build_names();
  return g_kebab[id];
}

bool icon_paths(IconId id, gfx::Path* stroke, gfx::Path* fill) {
  if (id == 0 || id > kIconCount) return false;
  return icon_data::decode(icon_data::elements(id), stroke, fill, nullptr, 0);
}

void icon_raster(IconId id, f32 size, f32 stroke_width, f32 x, f32 y, u8* out, i32 w, i32 h, i32 stride,
                 IconPaint paint, f32 tolerance) {
  using namespace icon_data;
  Slice<gfx::FillLayer> layers = prepare(id, size, stroke_width, tolerance, paint);
  f32 s = size / kIconGrid;
  for (gfx::FillLayer& l : layers) l.m = {s, 0, 0, s, x, y};
  raster(layers, out, w, h, stride, tolerance);
}

namespace caption_data {

// The system's icon fonts, opened on first use: [0] Segoe Fluent Icons (Windows 11), [1] Segoe MDL2
// Assets (Windows 10).
struct CaptionFont {
  text::Font font;
  bool tried = false, ok = false;
};
CaptionFont g_fonts[2];
gfx::Path g_outline, g_glyph;

const text::Font* caption_font(u32 which) {
  CaptionFont& c = g_fonts[which];
  if (!c.tried) {
    c.tried = true;
#if IW_OS_WINDOWS
    ArenaScope scope(scratch());
    String path;
    const char* w = getenv("WINDIR");
    path.append(w && *w ? cstr(w) : Str("C:\\Windows"));
    path.append(which == 0 ? Str("\\Fonts\\SegoeIcons.ttf") : Str("\\Fonts\\segmdl2.ttf"));
    c.ok = text::font_load(&c.font, path.str());
#endif
  }
  return c.ok ? &c.font : nullptr;
}

// Stand-ins in the fonts' design units (an em of 2048, y up, the glyph filling the em), measured
// on the fonts: strokes 205 units (1 px at 100%), Windows 11's corners rounded.
constexpr f32 kEm = 2048, kStem = 205;

void add_rect(gfx::Path* p, f32 x0, f32 y0, f32 x1, f32 y1, f32 r, bool reverse) {
  r = min(r, 0.5f * min(x1 - x0, y1 - y0));
  constexpr f32 k = 0.5523f;  // cubic arc
  V2 pts[4][3] = {{{x1 - r, y0}, {x1 - r + r * k, y0}, {x1, y0 + r - r * k}},  // bottom right (y up)
                  {{x1, y1 - r}, {x1, y1 - r + r * k}, {x1 - r + r * k, y1}},
                  {{x0 + r, y1}, {x0 + r - r * k, y1}, {x0, y1 - r + r * k}},
                  {{x0, y0 + r}, {x0, y0 + r - r * k}, {x0 + r - r * k, y0}}};
  V2 ends[4] = {{x1, y0 + r}, {x1 - r, y1}, {x0, y1 - r}, {x0 + r, y0}};
  if (!reverse) {
    p->move_to(ends[3]);
    for (u32 i = 0; i < 4; i++) {
      p->line_to(pts[i][0]);
      if (r > 0) p->cubic_to(pts[i][1], pts[i][2], ends[i]);
    }
  } else {
    p->move_to(ends[3]);
    for (u32 i = 4; i-- > 0;) {
      V2 c1 = pts[i][2], c2 = pts[i][1];
      p->line_to(ends[i]);
      if (r > 0) p->cubic_to(c1, c2, pts[i][0]);
    }
  }
  p->close();
}

void add_poly(gfx::Path* p, const V2* v, u32 n) {
  p->move_to(v[0]);
  for (u32 i = 1; i < n; i++) p->line_to(v[i]);
  p->close();
}

// glyph: 0 minimize, 1 maximize, 2 restore, 3 close. Windows 11 rounds the corners.
void stand_in(u32 glyph, bool win11, gfx::Path* p) {
  f32 r = win11 ? 302 : 0, ri = win11 ? r - kStem : 0;
  switch (glyph) {
    case 0: add_rect(p, 0, 1024, kEm, 1024 + kStem, win11 ? kStem * 0.5f : 0, false); break;
    case 1:
      add_rect(p, 0, 0, kEm, kEm, r, false);
      add_rect(p, kStem, kStem, kEm - kStem, kEm - kStem, ri, true);
      break;
    case 2: {
      f32 f = 1638, o = 410;  // the front square's side, the back one's offset
      add_rect(p, 0, 0, f, f, r, false);
      add_rect(p, kStem, kStem, f - kStem, f - kStem, ri, true);
      // The back square's top and right edges, beyond the front one.
      V2 top[4] = {{o, kEm - kStem}, {kEm - kStem, kEm - kStem}, {kEm - kStem, kEm}, {o, kEm}};
      V2 right[4] = {{kEm - kStem, o}, {kEm, o}, {kEm, kEm - kStem}, {kEm - kStem, kEm - kStem}};
      add_poly(p, top, 4);
      add_poly(p, right, 4);
      break;
    }
    default: {
      f32 a = 145;  // the arms' half thickness along the axes
      V2 up[4] = {{0, a}, {a, 0}, {kEm, kEm - a}, {kEm - a, kEm}};
      V2 down[4] = {{kEm - a, 0}, {kEm, a}, {a, kEm}, {0, kEm - a}};
      add_poly(p, up, 4);
      add_poly(p, down, 4);
    }
  }
}

}  // namespace caption_data

bool icon_caption_path(IconId id, gfx::Path* out, bool* from_font) {
  using namespace caption_data;
  if (from_font) *from_font = false;
  if (!icon_is_caption(id)) return false;
  u32 glyph = (id - icons::CaptionMinimize) % 4;
  bool win11 = id < icons::Caption10Minimize;
  static constexpr u32 kCodepoints[4] = {0xE921, 0xE922, 0xE923, 0xE8BB};
  g_outline.clear();
  f32 em = kEm, top = kEm;
  const text::Font* f = caption_font(win11 ? 0 : 1);
  u16 g = f ? text::font_glyph(*f, kCodepoints[glyph]) : 0;
  if (g && text::font_outline(*f, g, &g_outline) && g_outline.verbs.len) {
    em = f->upem;
    top = f->upem;
    if (from_font) *from_font = true;
  } else {
    g_outline.clear();
    stand_in(glyph, win11, &g_outline);
  }
  out->verbs.append(g_outline.verbs.data, g_outline.verbs.len);
  for (V2 p : g_outline.points) out->points.push({p.x / em, (top - p.y) / em});
  return true;
}

namespace caption_data {

// A caption glyph's bitmap at device px: the outline filled, the minimize bar one crisp line.
bool caption_bitmap(text::GlyphAtlas* atlas, IconId id, f32 device, text::GlyphBitmap* out) {
  u32 size_q = (u32)min(device * 4 + 0.5f, 65535.0f);
  if (size_q == 0) return true;
  u64 key = (u64)id << 32 | (u64)size_q << 16;
  if (const text::GlyphBitmap* g = text::atlas_find(atlas, key)) {
    *out = *g;
    return true;
  }
  u64 t0 = time_ns();
  f32 size = (f32)size_q * 0.25f;
  g_glyph.clear();
  gfx::Xform m = {size, 0, 0, size, 0, 0};
  if ((id - icons::CaptionMinimize) % 4 == 0) {
    // The system draws the minimize bar as whole device rows from the box's middle down (one row at
    // 100% and 150%), where the font's bar would straddle two.
    f32 t = max(1.0f, floorf(size * kStem / kEm + 0.25f)), y = floorf(size * 0.5f);
    add_rect(&g_glyph, 0, y, size, y + t, 0, false);
    m = {1, 0, 0, 1, 0, 0};
  } else {
    icon_caption_path(id, &g_glyph);
  }
  Rect r = gfx::bounds(g_glyph, m);
  text::GlyphBitmap b;
  if (!r.empty()) {
    RectI c = rect_cover(r);
    RectI slot;
    if (text::atlas_alloc(atlas, c.w(), c.h(), &slot) && !slot.empty()) {
      m.e = -(f32)c.x0;
      m.f = -(f32)c.y0;
      gfx::FillLayer layer = {&g_glyph, m};
      u8* dst = atlas->pixels + (usize)slot.y0 * (usize)atlas->size + (usize)slot.x0;
      gfx::fill_layers({&layer, 1}, dst, c.w(), c.h(), atlas->size);
      b = {(u16)slot.x0, (u16)slot.y0, (u16)c.w(), (u16)c.h(), (i16)c.x0, (i16)c.y0, (u16)c.w(), (u16)c.h()};
    }
  }
  atlas->rasterized++;
  atlas->raster_ns += time_ns() - t0;
  text::atlas_remember(atlas, key, b);
  *out = b;
  return true;
}

}  // namespace caption_data

bool icon_bitmap(text::GlyphAtlas* atlas, IconId id, f32 size_px, f32 stroke_width, f32 scale,
                 text::GlyphBitmap* out, IconPaint paint) {
  using namespace icon_data;
  static_assert(kIconCount < (1u << 14), "icon ids and the paint share 16 bits of the atlas key");
  static_assert(icons::CaptionEnd_ <= (1u << 14) && icons::CaptionMinimize > kIconCount, "caption glyph ids");
  *out = {};
  f32 device = size_px * scale;
  if (icon_is_caption(id)) return device > 0 ? caption_data::caption_bitmap(atlas, id, device, out) : true;
  if (id == 0 || id > kIconCount || !(device > 0) || (u32)paint > (u32)IconPaint::Duotone) return true;
  if (!(stroke_width >= 0) || paint == IconPaint::Fill) stroke_width = 0;  // also NaN
  u32 size_q = (u32)min(device * 4 + 0.5f, 65535.0f);
  u32 stroke_q = (u32)min(stroke_width * 16 + 0.5f, 65535.0f);
  if (size_q == 0) return true;
  // Font ids start at 1, so keys with a zero font id (the top 16 bits) are free for icons.
  u64 key = (u64)paint << 46 | (u64)id << 32 | (u64)size_q << 16 | stroke_q;
  if (const text::GlyphBitmap* g = text::atlas_find(atlas, key)) {
    *out = *g;
    return true;
  }

  IW_ZONE("icon raster");
  u64 t0 = time_ns();
  f32 size = (f32)size_q * 0.25f, s = size / kIconGrid;
  Slice<gfx::FillLayer> layers = prepare(id, size, (f32)stroke_q / 16, gfx::kFillTolerance, paint);
  gfx::Xform m = {s, 0, 0, s, 0, 0};
  Rect r;
  for (const gfx::FillLayer& l : layers) r = unite(r, gfx::bounds(*l.path, m));
  text::GlyphBitmap b;
  if (!r.empty() && r.x0 > -16384 && r.y0 > -16384 && r.x1 < 16384 && r.y1 < 16384) {
    RectI c = rect_cover(r);
    RectI slot;
    // The atlas finds space by growing or evicting (atlas->redraw); only bitmaps larger than one of
    // its plots fail, and those icons stay empty.
    if (text::atlas_alloc(atlas, c.w(), c.h(), &slot) && !slot.empty()) {
      m.e = -(f32)c.x0;
      m.f = -(f32)c.y0;
      for (gfx::FillLayer& l : layers) l.m = m;
      u8* dst = atlas->pixels + (usize)slot.y0 * (usize)atlas->size + (usize)slot.x0;
      raster(layers, dst, c.w(), c.h(), atlas->size, gfx::kFillTolerance);
      b = {(u16)slot.x0, (u16)slot.y0, (u16)c.w(), (u16)c.h(), (i16)c.x0, (i16)c.y0, (u16)c.w(), (u16)c.h()};
    }
  }
  atlas->rasterized++;
  atlas->raster_ns += time_ns() - t0;
  text::atlas_remember(atlas, key, b);
  *out = b;
  return true;
}

bool icon_draw(gpu::DrawList* dl, text::GlyphAtlas* atlas, gpu::Texture atlas_texture, IconId id, Rect box,
               Color color, f32 stroke_width, IconPaint paint) {
  f32 size = min(box.w(), box.h());
  if (!(size > 0)) return true;
  text::GlyphBitmap b;
  if (!icon_bitmap(atlas, id, size, stroke_width, 1, &b, paint)) return false;
  if (b.w == 0) return true;
  // Caption glyphs center like the system's, halves rounding down the box (float noise from
  // fractional logical sizes must not move them a row up).
  f32 bias = icon_is_caption(id) ? 1e-3f : 0;
  f32 x = roundf(box.x0 + (box.w() - size) * 0.5f + bias) + (f32)b.ox;
  f32 y = roundf(box.y0 + (box.h() - size) * 0.5f + bias) + (f32)b.oy;
  dl->glyph({x, y, x + (f32)b.w, y + (f32)b.h}, {b.x, b.y, b.x + b.w, b.y + b.h}, color, atlas_texture);
  return true;
}

}  // namespace iw::ui
