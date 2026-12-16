#pragma once
// Separator and ScrollArea.
#include "ui/components/common.h"

namespace iw::ui::components {

// Hairline dividers on the border token.
constexpr Str kSectionRule = "h-px w-full shrink-0 bg-border";
constexpr Str kInlineRule = "h-full w-px shrink-0 bg-border";
constexpr Str kScrollArea = "relative";
inline constexpr Str kScrollAreaViewport =
    "size-full rounded-[inherit] transition-[color,box-shadow] outline-none focus-visible:ring-1 "
    "focus-visible:ring-ring";
// Native rails rotate the same metrics for the horizontal axis. A 10px track has
// 1px padding and an extra transparent 1px on the content-facing edge.
inline constexpr Str kScrollAreaRails =
    "overflow-auto scrollbar-overlay scrollbar-show-hover scrollbar-size-2.5 scrollbar-track-transparent "
    "scrollbar-p-px scrollbar-pl-[2px] scrollbar-thumb-border scrollbar-thumb-rounded-full";

struct SeparatorProps {
  Orientation orientation = Orientation::Horizontal;  // Unset: horizontal
  bool decorative = true;  // no role (role none); false: role separator, aria-orientation when vertical
  Str classes;
};

// Decorative by default (no role), as in the reference.
inline Node* Separator(const SeparatorProps& p = {}) {
  bool vertical = p.orientation == Orientation::Vertical;
  Node* n = div(detail::merge(vertical ? kInlineRule : kSectionRule, p.classes))
      ->data("slot", "separator")
      ->data("orientation", vertical ? Str("vertical") : Str("horizontal"));
  if (!p.decorative) {
    n->role("separator");
    if (vertical) n->aria("orientation", "vertical");
  } else {
    n->role("none");
  }
  return n;
}

inline Str scroll_area_viewport_classes() {
  return class_literals::join([] { return class_literals::parts(kScrollAreaViewport, kScrollAreaRails); });
}
struct ScrollAreaProps {
  Str classes;  // the root's: its size, border and radius
};

// ScrollArea({.classes = "h-72 w-48 rounded-md border"}, rows): size the root; the
// focusable viewport owns both axes without adding rail nodes or event handlers.
template<typename... C> Node* ScrollArea(const ScrollAreaProps& p, C&&... children) {
  return div(detail::merge(kScrollArea, p.classes),
                div(scroll_area_viewport_classes(), forward<C>(children)...)->data("slot", "scroll-area-viewport")->tab_index(0))
      ->data("slot", "scroll-area");
}

}  // namespace iw::ui::components
