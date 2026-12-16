// Table (ui/components/table.h): the parts' tags, roles, slots and registry classes; columns that line
// up across the header, body and footer (display: table); the gallery's selection example; and a
// warm re-render without heap allocations.
#include "test.h"
#include "ui/components/components.h"
#include "ui/testing.h"
#include "../apps/gallery/table_demo.h"

namespace iw::ui::test_table {

using testing::Role;
using testing::Screen;
using namespace components;

static Str attr_of(const Element* el, Str name) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a ? a->value : Str("(none)");
}

static bool near(Color a, Color b, i32 tol = 3) {
  return abs((i32)a.r - (i32)b.r) <= tol && abs((i32)a.g - (i32)b.g) <= tol && abs((i32)a.b - (i32)b.b) <= tol &&
         abs((i32)a.a - (i32)b.a) <= tol;
}

static Node* Invoices() { return div("w-[640px] p-4", component(gallery::TableDemo)); }

// Every part is its native element with its data-slot; the caller's classes come last; roles come
// from the tags; and the caption names the table.
TEST(ui_table_parts_roles_and_slots) {
  Screen s;
  s.mount(Invoices);
  Element* table = s.get_by_role(Role::Table, "A list of your recent invoices.");
  REQUIRE(table);
  EXPECT(table->tag == Tag::Table);
  EXPECT_EQ(attr_of(table, "data-slot"), "table");
  EXPECT_EQ(attr_of(table->parent, "data-slot"), "table-container");
  EXPECT(table->parent->style->layout.overflow_x != Overflow::Visible);
  Element* caption = s.get_by_role(Role::Caption);
  EXPECT_EQ(attr_of(caption, "data-slot"), "table-caption");
  EXPECT_EQ(s.get_all_by_role(Role::RowGroup).len, 3);
  EXPECT_EQ(attr_of(table->first->next, "data-slot"), "table-header");
  EXPECT_EQ(s.get_all_by_role(Role::Row).len, 9);  // a header row, 7 invoices and the total
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 4);
  EXPECT_EQ(attr_of(heads[0], "data-slot"), "table-head");
  EXPECT_NEAR(heads[0]->rect.w(), 100, 0.5);  // w-[100px], merged after the base classes
  EXPECT_EQ(s.get_all_by_role(Role::Cell).len, 7 * 4 + 2);
  Element* total = s.get_by_role(Role::Cell, "Total");
  EXPECT_EQ(attr_of(total, "data-slot"), "table-cell");
  EXPECT_EQ(attr_of(total->parent, "data-slot"), "table-row");
  EXPECT_EQ(attr_of(total->parent->parent, "data-slot"), "table-footer");
  // The total is the invoices' sum.
  EXPECT_EQ(testing::text_content(total->next).str(), "$2,250.00");
}

// The columns line up across the header, body and footer: each column is as wide as its widest
// cell, the colspan of the total covers the first three, the table fills its container and the
// caption sits below it (caption-bottom).
TEST(ui_table_columns_line_up) {
  Screen s;
  s.mount(Invoices);
  Element* table = s.get_by_role(Role::Table);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 4);
  EXPECT_NEAR(table->rect.w(), 608, 0.5);
  static const Str ids[] = {"INV001", "INV003", "INV007"};
  for (Str id : ids) {
    Element* cell = s.get_by_role(Role::Cell, id);
    REQUIRE(cell);
    Element* row = cell->parent;
    u32 c = 0;
    for (Element* td = row->first; td; td = td->next, c++) {
      EXPECT_NEAR(td->rect.x0, heads[c]->rect.x0, 0.5);
      EXPECT_NEAR(td->rect.w(), heads[c]->rect.w(), 0.5);
    }
  }
  Element* total = s.get_by_role(Role::Cell, "Total");
  EXPECT_NEAR(total->rect.x0, heads[0]->rect.x0, 0.5);
  EXPECT_NEAR(total->rect.x1, heads[2]->rect.x1, 0.5);
  EXPECT_NEAR(total->next->rect.x1, heads[3]->rect.x1, 0.5);
  EXPECT_NEAR(heads[3]->rect.x1, table->rect.x1, 0.5);
  Element* caption = s.get_by_role(Role::Caption);
  EXPECT(caption->rect.y0 >= total->rect.y1);
  EXPECT_NEAR(caption->rect.y0 - total->parent->parent->rect.y1, 16, 0.5);  // mt-4
}

// The registry styles: a 36 px header row, 12 px header horizontal padding, semibold header weight,
// 8 px cell vertical padding, a bottom border on every row but the body's last, the footer's muted
// background and top border, and the muted caption text.
TEST(ui_table_registry_styles) {
  Screen s;
  s.mount(Invoices);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 4);
  EXPECT_NEAR(heads[0]->rect.h(), 36, 0.5);
  EXPECT_EQ(heads[0]->style->layout.padding[SideLeft].px, 12);
  EXPECT(heads[0]->style->text.weight == 600);
  Element* first = s.get_by_role(Role::Cell, "INV001");
  Element* last = s.get_by_role(Role::Cell, "INV007");
  EXPECT_EQ(first->style->layout.padding[SideTop].px, 8);
  EXPECT_EQ(heads[0]->parent->style->layout.border[SideBottom], 1);
  EXPECT_EQ(first->parent->style->layout.border[SideBottom], 1);
  EXPECT_EQ(last->parent->style->layout.border[SideBottom], 0);
  Element* footer = s.get_by_role(Role::Cell, "Total")->parent->parent;
  EXPECT_EQ(footer->style->layout.border[SideTop], 1);
  EXPECT(footer->style->background.a > 0 && footer->style->background.a < 255);  // bg-muted/50
  Element* caption = s.get_by_role(Role::Caption);
  EXPECT(near(caption->style->text.color, rgb(0x71717a)));  // muted-foreground
}

// The selection example: a row checkbox selects its row (data-state=selected, bg-muted), the
// header checkbox is indeterminate while some rows are selected and selects all, then none.
TEST(ui_table_selection_example) {
  Screen s;
  s.mount([]() { return div("w-[640px] p-4", component(gallery::TableSelection)); });
  Element* all = s.get_by_role(Role::Checkbox, "Select all");
  REQUIRE(all);
  EXPECT_EQ(attr_of(all, "aria-checked"), "mixed");
  EXPECT(s.get_by_text("2 of 7 row(s) selected."));
  Element* box = s.get_by_role(Role::Checkbox, "Select INV002");
  Element* row = box->parent->parent;
  EXPECT_EQ(attr_of(row, "data-state"), "(none)");
  s.click(box);
  EXPECT_EQ(attr_of(row, "data-state"), "selected");
  EXPECT(near(row->style->background, rgb(0xF4F4F5)));  // bg-muted
  EXPECT_NEAR(box->parent->style->layout.padding[SideRight].px, 0, 0.01);  // [&:has([role=checkbox])]:pr-0
  EXPECT(s.get_by_text("3 of 7 row(s) selected."));
  s.click(all);
  EXPECT_EQ(attr_of(all, "aria-checked"), "true");
  EXPECT(s.get_by_text("7 of 7 row(s) selected."));
  s.click(all);
  EXPECT_EQ(attr_of(all, "aria-checked"), "false");
  EXPECT_EQ(attr_of(row, "data-state"), "(none)");
  EXPECT(s.get_by_text("0 of 7 row(s) selected."));
}

// Selecting rows again and again re-renders the table without heap allocations once warm.
TEST(ui_table_warm_rerender_allocates_nothing) {
  Screen s;
  s.mount([]() { return div("w-[640px] p-4", component(gallery::TableSelection)); });
  Element* box = s.get_by_role(Role::Checkbox, "Select INV004");
  REQUIRE(box);
  // Warm up: the row's background transitions and the caches settle over the first presses.
  for (u32 i = 0; i < 24; i++) s.click(box);
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 10; i++) s.click(box);
  EXPECT_EQ(heap_alloc_count() - a0, 0);
  EXPECT(s.rt.stats.render.rendered >= 1);
}

}  // namespace iw::ui::test_table
