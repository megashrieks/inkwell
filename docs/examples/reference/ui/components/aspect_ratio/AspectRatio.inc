#include "ui/components/aspect_ratio.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return AspectRatio({.ratio = 16.f / 9.f},
                     div("flex size-full items-center justify-center rounded-md bg-muted", "16:9"));
}
