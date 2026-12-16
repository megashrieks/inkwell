#include "ui/anim.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, Element* el, Fn<void()> fn) {
  return anim_on_idle(doc, el, fn);
}
