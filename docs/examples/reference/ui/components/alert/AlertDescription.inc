#include "ui/components/alert.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Alert(AlertProps{}, AlertTitle({}, "Before you share"),
               AlertDescription({}, el(Tag::P, "", "Anyone with the link can read your notes."),
                                el(Tag::P, "", "You can stop sharing at any time.")));
}
