#include "ui/components/button.h"
#include "ui/components/card.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Card({},
              CardHeader({}, CardTitle({}, "Weekly summary"),
                         CardDescription({}, "An email every Monday with what changed.")),
              CardFooter({.classes = "border-t justify-end gap-2"},
                         Button({.variant = ButtonVariant::Outline}, "Not now"),
                         Button({}, "Turn it on")));
}
