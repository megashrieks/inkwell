#include "ui/virtual_list.h"

using namespace iw;
using namespace iw::ui;

u32 example(bool selected, bool cursor, bool cut) {
  return (selected ? kRowStateSelected : 0u) | (cursor ? kRowStateCursor : 0u) | (cut ? kRowStateApp : 0u);
}
