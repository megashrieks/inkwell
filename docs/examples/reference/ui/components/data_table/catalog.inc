#include "ui/components/data_table.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

struct Plant {
  Str name;
  Str light;
  u32 cents;
};

constexpr Plant kPlants[] = {{"Fern", "Shade", 1250}, {"Cactus", "Sun", 800}, {"Basil", "Sun", 350},
                             {"Ivy", "Shade", 975}, {"Mint", "Part sun", 300}};

constexpr DataTableColumn kColumns[] = {
    {.title = "Plant", .sortable = true, .hideable = false},
    {.title = "Light", .width = 140, .sortable = true},
    {.title = "Price", .width = 120, .sortable = true, .align_end = true},
};

// The first 8 letters of a word as one number: the numbers sort as the words do.
u64 letters(Str s) {
  u64 key = 0;
  for (usize i = 0; i < 8; i++) key = key << 8 | (i < s.len() ? (u8)s[i] : 0);
  return key;
}

Node* example() {
  DataTableHandle table = use_data_table({
      .columns = {kColumns, IW_COUNT(kColumns)},
      .count = IW_COUNT(kPlants),
      .sort_key = [](u32 item, u32 column) -> u64 {
        const Plant& p = kPlants[item];
        return column == 0 ? letters(p.name) : column == 1 ? letters(p.light) : p.cents;
      },
      .filter = [](u32 item, Str query) { return find(kPlants[item].name, query) >= 0; }});
  return div("flex w-[480px] flex-col gap-4",
                div("flex items-center gap-2", DataTableFilter(table, {.placeholder = "Filter plants..."}),
                       DataTableColumnsMenu(table, {})),
                DataTable({.table = table,
                               .cell = [](u32 item, u32 column) {
                                 const Plant& p = kPlants[item];
                                 if (column == 0) return txt("", p.name);
                                 if (column == 1) return txt("", p.light);
                                 return txt("", fmt("$%u.%02u", p.cents / 100, p.cents % 100));
                               },
                               .label = [](u32 item) { return kPlants[item].name; },
                               .classes = "h-[228px] rounded-md border",
                               .aria_label = "Plants"}));
}
