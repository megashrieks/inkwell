#pragma once
// inkwell icons (src/ui/icons_data.inc, generated from tools/icon-sketches.txt): ids,
// names, geometry, and rasterization into the glyph atlas. An icon draws like a glyph: a gray
// coverage bitmap in the atlas, tinted with the icon color by a glyph quad, so text and icons share
// one texture and one batch. Rotations (rotate-180 chevrons, spinning loaders) come from the
// quad's transform, never from rasterizing rotated bitmaps.
//
//   ui::icon_draw(&dl, &atlas, atlas_texture, ui::icons::ChevronDown, {x, y, x + 16 * scale, y + 16 * scale},
//                 color);  // false: the atlas is full, clear it and redraw the frame
//
// Like the glyph atlas, these functions are for one thread (the UI thread).
#include "gpu/gpu.h"
#include "text/glyph_atlas.h"

namespace iw::ui {

// An icon: 0 is none, the inkwell icons count from 1 in name order (dom.h's Element::icon).
using IconId = u32;

namespace icons {
// Constants for current and previous PascalCase icon names: icons::ChevronDown, icons::Loader2 (a previous name
// of LoaderCircle) and so on. None is 0.
enum : IconId {
  None = 0,
#define IW_ICON(name, kebab, data) name,
#define IW_ICON_ALIAS(name, icon, kebab)
#include "ui/icons_data.inc"
#undef IW_ICON
#undef IW_ICON_ALIAS
  Count_  // not an icon: one past the last id
};
#define IW_ICON(name, kebab, data)
#define IW_ICON_ALIAS(name, icon, kebab) constexpr IconId name = icon;
#include "ui/icons_data.inc"
#undef IW_ICON
#undef IW_ICON_ALIAS
}  // namespace icons

// Number of icons: their ids are 1 to kIconCount.
constexpr u32 kIconCount = icons::Count_ - 1;
// Icons use a 24 x 24 viewBox with 1.75-unit strokes and an 18% interior on primary shapes.
constexpr f32 kIconGrid = 24;

// Duotone (default) adds an 18% tint inside the primary silhouette. Stroke is outline-only.
// Fill closes each element's open subpaths; StrokeAndFill unites its fill and stroke.
// To compose two colors without tinting the fill:
//   icon_draw(dl, atlas, tex, icons::Circle, box, rgb(0x0000ff), 1.75f, IconPaint::Fill);
//   icon_draw(dl, atlas, tex, icons::Circle, box, rgb(0xff0000), 1.75f, IconPaint::Stroke);
enum class IconPaint : u8 { Stroke, Fill, StrokeAndFill, Duotone };

// The icon with this kebab-case name ("chevron-down") or PascalCase name ("ChevronDown"), current or
// previous ("loader-2", "Loader2"). icons::None when there is none.
IconId icon_find(Str name);
// The canonical kebab-case name ("chevron-down"); empty for None and unknown ids.
Str icon_name(IconId id);

// The icon's geometry in its 24 x 24 viewBox, appended: every element to stroke, and the elements
// marked for solid fill to fill as well (fill may be null). A tint is not a solid fill;
// use icon_raster for the Duotone mask. Returns false for an unknown id.
bool icon_paths(IconId id, gfx::Path* stroke, gfx::Path* fill);

// Rasterizes into a coverage mask of w x h pixels (stride bytes per row) the icon scaled from its
// viewBox to size x size device px with its top-left at (x, y) in the mask, stroked stroke_width
// viewBox units wide (inkwell icons: 1.75) with round caps and joins, and filled as paint says. Exact
// coverage of the union of every element (overlaps never darken). tolerance: curve flattening, px.
void icon_raster(IconId id, f32 size, f32 stroke_width, f32 x, f32 y, u8* out, i32 w, i32 h, i32 stride,
                 IconPaint paint = IconPaint::Duotone, f32 tolerance = gfx::kFillTolerance);

// The icon's bitmap in the glyph atlas for a size_px x size_px logical px box at scale device px
// per logical px, rasterized on first use and cached in the atlas by (id, device size in 1/4 px,
// stroke width in 1/16 units, paint), so equal device sizes share it. out: the atlas texels (empty
// for None, for unknown ids and for icons larger than the atlas), and ox, oy: the bitmap's
// top-left relative to the box's top-left in device px (strokes reach a little past the box).
// Space comes from the atlas growing or evicting, like glyphs: check atlas->redraw after building a
// frame. Icons larger than an atlas plot come back empty. Entries live in the atlas's glyph cache
// with font id 0, which no font has (atlas_remember), so evicting their plot forgets them.
bool icon_bitmap(text::GlyphAtlas* atlas, IconId id, f32 size_px, f32 stroke_width, f32 scale,
                 text::GlyphBitmap* out, IconPaint paint = IconPaint::Duotone);

// Draws icon id with a glyph quad tinted with color. box: the icon's box in device px; the icon is
// as large as its smaller side and centered (SVG's default "xMidYMid meet"), and its top-left is
// rounded to whole device pixels, so the bitmap maps 1:1 to the screen and stays sharp. Returns
// true (kept for callers written against the version that could fail).
bool icon_draw(gpu::DrawList* dl, text::GlyphAtlas* atlas, gpu::Texture atlas_texture, IconId id, Rect box,
               Color color, f32 stroke_width = 1.75f, IconPaint paint = IconPaint::Duotone);

// Windows' window button glyphs, for a title bar that draws its buttons like the system's
// (ui/components/titlebar.h): the glyph fills the icon's box (the system's is 10 px at 100%,
// round(10 * scale) device px). Windows 11's come from Segoe Fluent Icons, Windows 10's from Segoe
// MDL2 Assets (ChromeMinimize U+E921, ChromeMaximize U+E922, ChromeRestore U+E923, ChromeClose
// U+E8BB), read from %WINDIR%\Fonts on first use; where the font is missing (other systems, a
// stripped install) vector paths of the same shapes stand in. Like the system's, the minimize bar
// is one crisp line (whole device pixels, the box's middle row), the others keep the font's
// coverage. Filled with the icon color: stroke width and paint do not apply.
//   icon("size-[10px]", icons::CaptionClose)
namespace icons {
enum : IconId {
  CaptionMinimize = 0x3F00,  // Windows 11
  CaptionMaximize,
  CaptionRestore,
  CaptionClose,
  Caption10Minimize,  // Windows 10
  Caption10Maximize,
  Caption10Restore,
  Caption10Close,
  CaptionEnd_  // not an icon
};
}  // namespace icons
inline bool icon_is_caption(IconId id) { return id >= icons::CaptionMinimize && id < icons::CaptionEnd_; }
// The caption glyph's outline in its em box (0..1 both ways, y down) appended to out, from the
// system's font or the stand-in. from_font (optional): whether the font had it. False for ids that
// are not caption glyphs.
bool icon_caption_path(IconId id, gfx::Path* out, bool* from_font = nullptr);

}  // namespace iw::ui
