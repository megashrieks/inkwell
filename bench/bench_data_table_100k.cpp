// bench_data_table_100k: the DataTable (ui/components/data_table.h) over 100k rows: the first frame
// (mount, render, style, layout and paint of the rows in view, with the checkbox column, the
// filter and the columns menu), a wheel notch (down on odd iterations, up on even ones: inside the
// overscan window, so no row renders and the frame is the scroll's paint), a jump out of the window
// (rows mount their new items) and a sort (Amount, ascending and descending in turn: the counting
// sort of 100k keys, then the frame); headless (the UI's CPU work only).
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;
using namespace iw::ui::components;

namespace {

constexpr u32 kRows = 100000;
constexpr Str kStatuses[] = {"pending", "processing", "success", "failed"};

u32 status_of(u32 i) { return (i * 2654435761u >> 7) % 4; }
u32 cents_of(u32 i) { return (i * 7919u + 13) % 100000; }

enum Col : u32 { Status, Email, Amount };
constexpr DataTableColumn kColumns[] = {
    {.title = "Status", .width = 130, .sortable = true, .cell_classes = "capitalize"},
    {.title = "Email", .width = 260, .sortable = true, .hideable = false},
    {.title = "Amount", .width = 120, .sortable = true, .align_end = true},
};

DataTableHandle g_table;

Node* cell(u32 item, u32 column) {
  if (column == Status) return txt("", kStatuses[status_of(item)]);
  if (column == Email) return txt("lowercase", fmt("user%u@example.com", item));
  u32 c = cents_of(item);
  return txt("font-medium tabular-nums", fmt("$%u.%02u", c / 100, c % 100));
}

Node* Page() {
  DataTableHandle t = use_data_table({.columns = Slice<const DataTableColumn>(kColumns, 3),
           .count = kRows,
           .sort_key = [](u32 item, u32 column) -> u64 {
             return column == Status ? status_of(item) : column == Amount ? cents_of(item) : item;
           },
           .filter = [](u32 item, Str q) { return !q.len() || item % 2 == 0; }});
  g_table = t;
  return div("flex h-screen flex-col gap-4 p-4",
                div("flex items-center gap-2", DataTableFilter(t, {.placeholder = "Filter emails..."}),
                       DataTableColumnsMenu(t, {})),
                DataTable({.table = t,
                               .cell = [](u32 item, u32 column) { return cell(item, column); },
                               .classes = "min-h-0 flex-1 rounded-md border",
                               .aria_label = "Payments"}),
                txt("text-sm text-muted-foreground",
                        fmt("%llu of %u row(s) selected.", (unsigned long long)t.selected(), t.rows())));
}

struct TableScene {
  Runtime rt;
  TableScene() : rt(Scene::options()) {
    rt.resize({1280, 800}, 1);
    rt.mount(Page);
    iw::ui::detail::replace_root_element_classes(rt.ui, kSceneLight);
  }
  void frame() { rt.frame(nullptr); }
  void settle() {
    for (u32 i = 0; i < 16 && rt.pending(); i++) frame();
  }
  Element* find(Element* el, Str name, Str value) {
    if (const Attr* a = find_attr(el, name); a && a->value == value) return el;
    for (Element* c = el->first; c; c = c->next)
      if (Element* f = find(c, name, value)) return f;
    return nullptr;
  }
  V2 center(Element* el) {
    Rect b = element_box(el, &rt.doc).border;
    return {(b.x0 + b.x1) * 0.5f, (b.y0 + b.y1) * 0.5f};
  }
  // The items whose emails the rendered rows show: how many, the lowest, the highest.
  struct Shown {
    u32 count = 0, lo = kNoIndex, hi = 0;
    u32 n = 0;  // the items in a list
    u32 items[128];
  };
  void items_shown(Element* el, Shown* out) {
    if (el->tag == Tag::Text && el->text.len() > 4 && memcmp(el->text.ptr, "user", 4) == 0) {
      u32 v = 0;
      for (usize i = 4; i < el->text.len() && el->text[i] >= '0' && el->text[i] <= '9'; i++)
        v = v * 10 + (u32)(el->text[i] - '0');
      out->count++;
      out->lo = min(out->lo, v);
      out->hi = max(out->hi, v);
      if (out->n < 128) out->items[out->n++] = v;
    }
    for (Element* c = el->first; c; c = c->next) items_shown(c, out);
  }
  Shown shown(Element* list) {
    Shown x;
    items_shown(list, &x);
    return x;
  }
  // Every item from lo to hi once, nothing else.
  static bool contiguous(const Shown& x) {
    if (x.count == 0 || x.count != x.n || x.hi - x.lo + 1 != x.count || x.count > 128) return false;
    bool seen[128] = {};
    for (u32 i = 0; i < x.n; i++) {
      if (seen[x.items[i] - x.lo]) return false;
      seen[x.items[i] - x.lo] = true;
    }
    return true;
  }
  // The rows' scroller: the rowgroup after the header's.
  Element* rows_scroller(Element* grid) {
    Element* list = nullptr;
    for (Element* c = grid->first; c && !list; c = c->next)
      if (!find(c, "data-slot", "table-header")) list = find(c, "role", "rowgroup");
    if (!list) IW_PANIC("bench_data_table_100k: no rows scroller");
    return list;
  }
  void wheel(V2 at, f32 notches) {
    platform::Event e{.kind = platform::EventKind::Wheel, .pos = at, .wheel = {0, notches}};
    e.time = kSceneClock;
    rt.input(e);
    frame();
  }
};

}  // namespace

BENCH(data_table_first_frame_100k) {
  TableScene* s = nullptr;
  b.run(steps(
      [&] {
        if (s) heap_delete(s);
        s = nullptr;
      },
      [&] {
        s = heap_new<TableScene>();
        s->frame();
      },
      [&] {
        b.require_work(g_table.rows() == kRows && s->find(s->rt.doc.root, "aria-label", "Payments"),
                       "the table should mount with every row");
        count_frame(b, s->rt.stats);
      }));
  b.metric("rows", kRows);
  b.metric("elements", s->rt.ui.memory().elements);
  heap_delete(s);
}

// A wheel notch down and up in turn: inside the overscan window, so no row renders (the frame is the
// scroll's restyle and paint).
BENCH(data_table_scroll_100k) {
  TableScene* s = heap_new<TableScene>();
  s->settle();
  b.metric("elements", s->rt.ui.memory().elements);
  Element* grid = s->find(s->rt.doc.root, "aria-label", "Payments");
  V2 at = s->center(grid);
  Element* list = s->rows_scroller(grid);
  bool down = false;
  f32 before = 0;
  b.run(steps([&] { before = list->scroll().y; },
              [&] {
                down = !down;
                s->wheel(at, down ? -1.0f : 1.0f);
              },
              [&] {
                b.require_work(down ? list->scroll().y > before : list->scroll().y < before,
                               "the wheel should move the rows");
                count_frame(b, s->rt.stats);
              }));
  heap_delete(s);
}

// Jumps of 40 notches down and up in turn: each one leaves the overscan window, so every row renders
// a new item into a recycled slot. Warm (both directions jumped before timing), it allocates nothing:
// the heap counter is read around each jump, in --smoke runs too. Every jump shows the rows the
// viewport, the overscan and the row height call for, each item of a range once.
BENCH(data_table_scroll_jump_100k) {
  TableScene* s = heap_new<TableScene>();
  s->settle();
  Element* grid = s->find(s->rt.doc.root, "aria-label", "Payments");
  V2 at = s->center(grid);
  Element* list = s->rows_scroller(grid);
  // The rows a recycling list of fixed rows renders anywhere: as many as a window of the viewport
  // and the overscan on both sides can intersect (ui/virtual_list.cpp plan()).
  Rect port = element_box(list, &s->rt.doc).padding;
  f64 span = (f64)(port.y1 - port.y0) + 2.0 * (f64)VirtualListProps{}.overscan;
  u32 rows = (u32)ceil(span / (f64)DataTableProps{}.row_height) + 1;
  if (port.y1 - port.y0 < 400 || s->shown(list).count != rows) b.fail("the table should render the rows its viewport needs");
  for (u32 i = 0; i < 4; i++) {
    s->wheel(at, -40.0f);
    s->wheel(at, 40.0f);
  }
  bool down = false;
  u64 jump_allocs = 0;
  TableScene::Shown before;
  b.run(steps(
      [&] { before = s->shown(list); },
      [&] {
        down = !down;
        u64 a0 = heap_alloc_count();
        s->wheel(at, down ? -40.0f : 40.0f);
        jump_allocs += heap_alloc_count() - a0;
      },
      [&] {
        TableScene::Shown after = s->shown(list);
        b.require_work(s->rt.stats.render.rendered > 0 && TableScene::contiguous(after) &&
                           after.count == rows &&
                           (down ? after.lo > before.hi : after.hi < before.lo),
                       "the jump should leave the overscan window: the rows show every item of another range");
        count_frame(b, s->rt.stats);
      }));
  b.metric("rows_rendered", rows);
  if (jump_allocs > 0) b.fail("a warm jump out of the overscan window should not allocate");
  heap_delete(s);
}

BENCH(data_table_sort_100k) {
  TableScene* s = heap_new<TableScene>();
  s->settle();
  bool ascending = false;
  b.run(steps([&] {},
              [&] {
                ascending = !ascending;
                TableSort level{.column = Amount,
                                .direction = ascending ? SortDirection::Ascending : SortDirection::Descending};
                g_table.set_sorts(Slice<const TableSort>(&level, 1));
                s->frame();
              },
              [&] {
                u32 a = cents_of(g_table.item(0)), z = cents_of(g_table.item(kRows - 1));
                b.require_work(ascending ? a <= z : a >= z, "the rows should sort by amount");
                count_frame(b, s->rt.stats);
              }));
  heap_delete(s);
}

// Implementation files last (unity build).
#include "ui/virtual_list.cpp"
#include "unity_ui.inc"
