#include "ui/components/feedback.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "flex w-72 flex-col gap-4 rounded-xl border p-4",
      div("flex items-center gap-3", Skeleton({.classes = "size-10 shrink-0 rounded-full"}),
             div("flex flex-col gap-2", Skeleton({.classes = "h-4 w-40"}), Skeleton({.classes = "h-3.5 w-28"}))),
      Skeleton({.classes = "h-16 w-full"}));
}
