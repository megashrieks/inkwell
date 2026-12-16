#pragma once
#include "ui/components/common.h"

namespace iw::ui::components {

struct AspectRatioProps {
  f32 ratio = 1;  // width / height (16.f / 9)
  Str classes;
};

// One box, sized by layout from the available width. Children can fill it with size-full.
template<typename... C> Node* AspectRatio(const AspectRatioProps& p, C&&... content) {
  f32 ratio = p.ratio;
  Str classes = "relative w-full self-start min-h-0 overflow-hidden aspect-square";
  bool custom = false;
  if (ratio == 16.f / 9) classes = "relative w-full self-start min-h-0 overflow-hidden aspect-video";
  else if (ratio == 9.f / 16) classes = "relative w-full self-start min-h-0 overflow-hidden aspect-[9/16]";
  else if (ratio > 0 && isfinite(ratio) && ratio != 1) {
    classes = "relative w-full self-start min-h-0 overflow-hidden aspect-(--frame-ratio)";
    custom = true;
  }
  Node* n = div(detail::merge(classes, p.classes), forward<C>(content)...)->data("slot", "aspect-ratio");
  if (custom) n->var("--frame-ratio", fmt("%.9g", (f64)ratio));
  return n;
}

}  // namespace iw::ui::components
