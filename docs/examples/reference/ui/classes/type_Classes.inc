#include "ui/classes.h"

using namespace iw;
using namespace iw::ui;

constexpr Classes kRow = "flex items-center gap-2";

auto example(Str dynamic_classes) {
  Classes runtime = dynamic_classes;
  return kRow.len() + runtime.len();
}
