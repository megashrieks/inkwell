#include "ui/components/button.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Button(ButtonProps{.variant = ButtonVariant::Outline}, "Notes");
}
