#pragma once
// Internal storage for element-owned layouts. Standalone layouts use the ordinary heap.
#include "text/text_layout.h"
#include "base/size_pool_internal.h"

namespace iw::text::label_internal {
struct LabelStore {
  static constexpr usize kQuantum = 8;  // the packing alignment of shaping arrays
  static constexpr usize kMaxBlock = 4096;
  static_assert(alignof(TextLayout) <= kQuantum && sizeof(TextLayout) <= kMaxBlock);
  pool_internal::SizePool<kMaxBlock / kQuantum, kQuantum> pool;
  TextLayout* runs[64] = {};  // weak: removed before their text or shaping changes
  u64 font_revision = 0;
  bool detached = false;  // external elements can outlive the runtime
  ~LabelStore() { pool.destroy(); }
};
u64 font_revision(const FontCollection* fonts);
bool single_label_ink(TextLayout* t, f32 width, Rect* bounds);
Slice<const TextLine> paint_lines(TextLayout* t, f32 width, TextLine* single);
// run_lines false: no color run sets underline or strike (TextRuns::lines), so color runs keep the
// plain per-glyph path.
bool draw_lines(const TextLayout* t, Slice<const TextLine> lines, gpu::DrawList* dl, GlyphAtlas* atlas,
                gpu::Texture texture, const TextDraw& d, bool run_lines = true);
}
