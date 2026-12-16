#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(Ref<Element*> el, const LayerOptions& o) {
  return use_dismissable_layer(el, o);
}
