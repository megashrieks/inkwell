// Task 2: 10k-row file list with keyboard selection, context menu and a resizable column.
#include "ui/components/data_table.h"
#include "ui/components/menu.h"
#include "ui/testing.h"
#include <stdio.h>

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;
using namespace iw::ui::testing;

static constexpr u32 kFiles = 10000;
static char g_names[kFiles][16];
static u32 g_live[kFiles];
static u32 g_count = kFiles;

static Str name_of(u32 item) { return cstr(g_names[g_live[item]]); }
static u32 size_of(u32 item) { return (g_live[item] * 37) % 1000; }

static constexpr DataTableColumn columns[] = {
    {.title = "Name", .width = 200, .sortable = true},
    {.title = "Size", .width = 100, .sortable = true, .align_end = true},
};

static Node* FileList() {
  auto removed = use_state(0u);
  DataTableHandle table = use_data_table({.columns = {columns, 2}, .count = g_count, .version = removed.get(),
      .sort_key = [](u32 item, u32 column) -> u64 { return column == 0 ? g_live[item] : size_of(item); },
      .filter = [](u32 item, Str q) { return q.empty() || find(name_of(item), q) >= 0; },
      .key = [](u32 item) -> u64 { return g_live[item]; }});
  return div("flex flex-col gap-2 h-full",
      txt("", fmt("%u files, %llu selected", table.rows(), (unsigned long long)table.selected())),
      component(ContextMenu, ContextMenuProps{},
          component(ContextMenuTrigger, ContextMenuTriggerProps{},
              DataTable({.table = table,
                             .cell = [](u32 item, u32 column) {
                               return column == 0 ? txt("", name_of(item))
                                                  : txt("", fmt("%u KB", size_of(item)));
                             },
                             .classes = "h-96", .aria_label = "Files"})),
          component(ContextMenuContent, ContextMenuContentProps{},
              component(ContextMenuItem, MenuItemProps{.destructive = true, .on_select = [table, removed](Event&) {
                u32 kept = 0;
                for (u32 i = 0; i < g_count; i++)
                  if (!table.selection.get().contains(i)) g_live[kept++] = g_live[i];
                g_count = kept;
                removed.set(removed.get() + 1);
                table.clear_selection();
              }}, "Delete"))));
}

int main() {
  for (u32 i = 0; i < kFiles; i++) {
    snprintf(g_names[i], sizeof g_names[i], "file_%05u.txt", i);
    g_live[i] = i;
  }
  Screen sc;
  sc.mount(FileList);
  sc.click(sc.get_by_text("file_00000.txt"));
  sc.key(platform::Key::Down, platform::ModShift);
  sc.key(platform::Key::Down, platform::ModShift);
  if (!sc.query_by_text("10000 files, 3 selected")) { log_info("%s", sc.debug().c_str()); return 1; }
  sc.press(sc.get_by_text("file_00001.txt"), platform::MouseButton::Right);
  sc.click(sc.get_by_role(Role::MenuItem, "Delete"));
  if (!sc.query_by_text("9997 files, 0 selected")) { log_info("%s", sc.debug().c_str()); return 2; }
  if (!sc.query_by_text("file_00003.txt")) return 3;
  Element* header = sc.get_by_role(Role::ColumnHeader, "Name");
  Rect before = sc.box(header);
  Array<Element*> handles = sc.get_all_by_role(Role::Separator);
  sc.drag(handles[0], {60, 0});
  Rect after = sc.box(sc.get_by_role(Role::ColumnHeader, "Name"));
  log_info("name column %g -> %g", before.x1 - before.x0, after.x1 - after.x0);
  if (after.x1 - after.x0 < before.x1 - before.x0 + 50) return 4;
  log_info("task2 ok");
  return sc.errors != 0;
}
