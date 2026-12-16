#include "ui/components/data_table.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

u32 example() {
  static constexpr u32 kPrices[] = {40, 15, 99, 15, 60};
  const TableSort cheapest_first{.column = 0, .direction = SortDirection::Ascending};
  DataTableOrder order;
  order.build(5, {&cheapest_first, 1}, "",
              [](u32 item, Str) { return kPrices[item] < 90; },
              [](u32 item, u32) -> u64 { return kPrices[item]; }, {});
  return order.at(0);  // 1: the rows are the items 1, 3, 0 and 4
}
