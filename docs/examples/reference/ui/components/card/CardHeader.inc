#include "ui/components/card.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Card({},
              CardHeader({.classes = "border-b"}, CardTitle({}, "Reading list"),
                         CardDescription({}, "Three books to finish this month.")),
              CardContent({}, txt("text-sm", "Next up: chapter 4 of the garden book.")));
}
