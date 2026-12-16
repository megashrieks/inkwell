#pragma once
// Shimmer: a label with a band of light sweeping across it, the default, then a slower sweep, a
// wider band and larger text.
#include "section.h"
#include "ui/components/shimmer.h"

namespace gallery {

inline Node* ShimmerDemo() { return Shimmer({.text = "This text is loading..."}); }

inline Node* ShimmerVariants() {
  return div("flex flex-col items-start gap-4", Shimmer({.text = "A slower sweep, 4 seconds", .duration_s = 4}),
                Shimmer({.text = "A wider band", .spread = 5}),
                Shimmer({.text = "Generating a response", .classes = "text-2xl font-semibold"}));
}

inline Node* BackgroundTiles() {
  return div("flex items-center gap-4",
                div("w-24 h-12 bg-size-[16px_16px] bg-[linear-gradient(90deg,transparent_50%,#182744_50%),linear-gradient(#7de0ce,#4779dc)]"),
                div("w-24 h-12 bg-muted bg-no-repeat bg-size-[50%_50%] bg-[linear-gradient(#7de0ce,#4779dc)] "
                       "transition-[background-position] duration-1000 ease-linear hover:bg-position-[100%_100%]")->test_id("moving-tile"),
                div("bg-clip-text text-transparent text-2xl font-bold bg-[linear-gradient(90deg,#4779dc,#185e58)]",
                       div("", "Nested ink")))->test_id("background-tiles");
}

}  // namespace gallery