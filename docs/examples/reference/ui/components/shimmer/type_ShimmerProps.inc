#include "ui/components/shimmer.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex flex-col items-start gap-2",
      Shimmer(ShimmerProps{.text = "Thinking..."}),
      Shimmer(ShimmerProps{.text = "Generating a response", .duration_s = 1.2f, .spread = 3, .classes = "text-lg font-medium"}));
}
