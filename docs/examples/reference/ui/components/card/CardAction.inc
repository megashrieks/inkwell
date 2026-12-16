#include "ui/components/button.h"
#include "ui/components/card.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  ButtonProps edit{.variant = ButtonVariant::Outline, .size = ButtonSize::Sm};
  return Card({},
              CardHeader({}, CardTitle({}, "Shopping list"),
                         CardDescription({}, "Changed 5 minutes ago"),
                         CardAction({}, Button(edit, "Edit"))),
              CardContent({}, txt("text-sm", "Bread, milk and two lemons.")));
}
