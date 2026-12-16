#include "ui/paint.h"

using namespace iw;
using namespace iw::ui;

auto example(const Element* el, const Document* doc, V2 window, V2* local) {
  return element_local_point(el, doc, window, local);
}
