#pragma once

#include "ui/virtual_list.h"

namespace iw::editor::detail {

// The height a block counts until it renders and is measured (logical px).
constexpr f32 kBlockEstimate = 32;

// One keyed component root per top-level block. Keep component-local state with
// the block, not a recycled screen slot. Supply stable IDs, bump revision for
// content changes and call layout.splice before a structural edit renders.
// on_scroll: ui::VirtualListProps::on_scroll.
inline ui::Node* block_viewport(ui::VirtualListHandle layout, u32 count, Fn<u64(u32)> id,
                                Fn<ui::Node*(u32)> view, u64 revision, Str classes, Fn<void()> on_scroll = {}) {
  return ui::VirtualList({.count = count,
                              .recycle = false,
                              .focusable = false,
                              .row = view,
                              .key = id,
                              .estimate = kBlockEstimate,
                              .version = revision,
                              .classes = classes,
                              .handle = layout,
                              .on_scroll = on_scroll});
}

// Smallest contiguous block range covering [top, bottom)'s intersections.
// Collapsed blocks between two hits remain inside the range. Offscreen blocks
// use layout's estimates; the lookup never mounts views.
inline ui::IndexRange blocks_intersecting(const ui::VirtualListHandle& layout, f64 top, f64 bottom) {
  const u32 n = layout.count();
  if (!n || !(top < bottom)) return {};
  top = max(top, layout.row_offset(0));
  bottom = min(bottom, layout.row_offset(n));
  if (!(top < bottom)) return {};

  u32 first = layout.index_at(top);
  if (layout.row_offset(first + 1) <= top) {
    // At the document origin the point lookup clamps to row zero, even when
    // several rows end there. Find the first row ending strictly after top.
    u32 hi = n - 1;
    while (first < hi) {
      const u32 mid = first + (hi - first) / 2;
      if (layout.row_offset(mid + 1) <= top) first = mid + 1;
      else hi = mid;
    }
  }

  const u32 last = layout.index_at(bottom);
  if (layout.row_offset(last) < bottom) return {first, last + 1};
  if (layout.row_offset(last - 1) < bottom) return {first, last};

  // The point lookup steps over equal starts. For an exclusive end we need
  // the *first* such start, without walking a possibly long collapsed run.
  u32 lo = first + 1, hi = last;
  while (lo < hi) {
    const u32 mid = lo + (hi - lo) / 2;
    if (layout.row_offset(mid) < bottom) lo = mid + 1;
    else hi = mid;
  }
  return {first, lo};
}

}  // namespace iw::editor::detail
