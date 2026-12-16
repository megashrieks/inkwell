#include "ui/components/button.h"
#include "ui/components/card.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Card({},
              CardHeader({}, CardTitle({}, "Shared folder"),
                         CardDescription({}, "Notes that everyone on your team can read.")),
              CardContent({}, txt("text-sm", "12 notes, the last one changed today.")),
              CardFooter({}, Button({}, "Open the folder")));
}
