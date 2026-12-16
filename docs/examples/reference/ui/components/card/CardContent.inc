#include "ui/components/card.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Card({},
              CardHeader({}, CardTitle({}, "Storage")),
              CardContent({.classes = "flex flex-col gap-2 text-sm"}, txt("", "Notes: 1.2 GB"),
                          txt("", "Photos: 3.4 GB"), txt("", "Free: 5.4 GB")));
}
