#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

auto example(Ref<Element*> container, const FocusScopeOptions& o) {
  return use_focus_scope(container, o);
}
