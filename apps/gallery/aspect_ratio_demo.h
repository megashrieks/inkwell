#pragma once
#include "example.h"
#include "images_demo.h"

namespace gallery {
inline Node* AspectRatioExamples() {
  Str src = gallery_picture(), portrait = gallery_portrait();
  auto ratio_example = [&](Str title, f32 ratio) {
    return example(title, div("w-full max-w-xs overflow-hidden rounded-lg",
        iw::ui::components::AspectRatio({.ratio = ratio},
                                        img("size-full object-cover", ratio < 1 ? portrait : src, title))));
  };
  return div(kExampleList, ratio_example("Landscape", 16.f / 9), ratio_example("Square", 1), ratio_example("Portrait", 9.f / 16));
}
}  // namespace gallery
