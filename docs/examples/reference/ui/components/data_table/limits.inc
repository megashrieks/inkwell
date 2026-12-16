#include "ui/components/data_table.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

bool example(u32 columns, u32 sort_levels) {
  return columns <= kDataTableMaxColumns && sort_levels <= kDataTableMaxSorts;
}
