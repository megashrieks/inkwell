#include "ui/components/alert.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Alert(AlertProps{}, icon("", icons::Info),
               AlertTitle({}, "Changes saved"),
               AlertDescription({}, "Your three drafts are saved on this computer."));
}
