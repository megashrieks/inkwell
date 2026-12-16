#include "ui/components/button_group.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  const ButtonProps soft{.variant = ButtonVariant::Secondary, .size = ButtonSize::Sm};
  return ButtonGroup({},
                     Button(soft, "Copy"),
                     ButtonGroupSeparator(),
                     Button(soft, "Paste"));
}
