#pragma once
#include "example.h"
#include "ui/components/carousel.h"

namespace gallery {

inline Node* CarouselExample() {
  constexpr Str names[] = {"Dawn", "Midday", "Dusk"};
  return Carousel({.count = IW_COUNT(names), .label = "Sky studies", .classes = "w-[256px]"}, [&](u32 i) {
    return div("flex h-40 items-center justify-center rounded-lg border bg-muted",
                  txt("text-2xl font-semibold", names[i]));
  })->test_id("sky-studies");
}

}  // namespace gallery
