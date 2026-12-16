#include "ui/images.h"

using namespace iw;
using namespace iw::ui;

auto example(Slice<const u8> bytes) {
  return image_register("Notes", bytes);
}
