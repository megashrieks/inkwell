#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

// A carousel's Next button: eases to the slide after the one it shows (scroll_snap stops).
auto example(Element* carousel) {
  return scroll_to(carousel, {carousel->scroll().x + 300, 0}, {.behavior = ScrollBehavior::Smooth, .snap = true});
}
