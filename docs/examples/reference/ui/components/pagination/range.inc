#include "ui/components/pagination.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

u32 example(u32 current, u32 (&pages)[7]) {
  return pagination_range(current, 30, 1, pages, 7);  // zero entries stand for gaps
}
