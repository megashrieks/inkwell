#include "ui/components/data_table.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr Str kCities[] = {"Lisbon", "Nairobi", "Osaka", "Quito", "Tromso"};
constexpr DataTableColumn kColumns[] = {{.title = "City"}};

Node* example() {
  DataTableHandle table = use_data_table({.columns = {kColumns, 1}, .count = IW_COUNT(kCities)});
  return div("flex w-72 flex-col gap-2",
                DataTable({.table = table,
                               .cell = [](u32 item, u32) { return txt("", kCities[item]); },
                               .classes = "h-[228px] rounded-md border",
                               .aria_label = "Cities"}),
                div("flex items-center justify-between text-sm text-muted-foreground",
                       fmt("%llu of %u selected", (unsigned long long)table.selected(), table.rows()),
                       Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm,
                                   .disabled = table.selected() == 0,
                                   .on_click = [table] { table.clear_selection(); }},
                              "Clear")));
}
