#pragma once
#include "codec/png.h"
#include "gpu/gpu.h"

namespace iw::text::sbix {

// One natural-size draw on the caller's CPU backend. Pass decode_png's owned
// pixels and the selected record's bearings; no encoded storage is needed.
// Keep the returned texture until the list is rendered, then destroy it.
// Zero leaves the list untouched so the caller can draw its ordinary glyph.
[[nodiscard]] inline gpu::Texture draw_cpu(gpu::Backend& cpu, gpu::DrawList& dl, const codec::Image& pixels,
                                           i16 bearing_x, i16 bearing_y, V2 pen) {
  const i32 w = pixels.w, h = pixels.h;
  // DrawList image texel endpoints are u16.
  if (w <= 0 || h <= 0 || w > 65535 || h > 65535 || !pixels.rgba.data ||
      pixels.rgba.len != (u64)w * (u64)h * 4) return 0;
  gpu::Texture tex = cpu.texture_create(w, h, gpu::TexFormat::RGBA8);
  if (!tex) return 0;
  RectI src{0, 0, w, h};
  cpu.texture_update(tex, src, pixels.rgba.data, w);
  // sbix places the lower-left corner relative to a y-up glyph origin.
  const f32 left = pen.x + bearing_x, bottom = pen.y - bearing_y;
  dl.image({left, bottom - (f32)h, left + (f32)w, bottom}, src, tex);
  return tex;
}

}  // namespace iw::text::sbix
