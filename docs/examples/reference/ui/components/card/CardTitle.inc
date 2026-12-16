#include "ui/components/card.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Card({},
              CardHeader({}, CardDescription({}, "Words written today"),
                         CardTitle({.classes = "text-3xl"}, "1,284")));
}
