#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  auto field = use_ref<Element*>(nullptr);
  use_layout_effect([field] { if (field.get()) log_info("Field mounted"); });
}
