// Abstraction tax: static content. A component whose state changes renders a counter beside a
// static subtree (a card of 200 elements whose output never changes). The app side wraps the card
// inline in once so it builds once on mount and is skipped on every re-render. The hand side
// hoists the same card into a component of its own, without props, so it never renders again. Both
// apps show the same elements and draw the same frames:
//   tax_static_rerender   one state change of the component holding the static subtree
#include "tax.h"

using namespace iw;
using namespace iw::bench;

namespace {

constexpr u32 kStaticRows = 50;  // 4 elements each

Node* static_card() {
  return div("flex flex-col gap-1 rounded-lg border p-4",
                repeat(kStaticRows, [&](u32 i) {
                  return div("flex items-center gap-2", icon("size-4 text-muted-foreground", icons::GitBranch),
                                txt("text-sm", "A line that never changes"),
                                txt("ml-auto text-xs text-muted-foreground", "static"))
                      ->key(i);
                }));
}

StateHandle<u32> g_static_count;
Node* InlineStatic() {
  StateHandle<u32> n = use_state(0u);
  g_static_count = n;
  return div("flex flex-col gap-2 p-4", txt("text-sm tabular-nums", fmt("Count %u", n.get() & 1)),
                once([]() { return static_card(); }));
}

// The hand side: the static part in a component with no props renders once.
Node* HoistedCard() { return static_card(); }
StateHandle<u32> g_hoisted_count;
Node* HoistedStatic() {
  StateHandle<u32> n = use_state(0u);
  g_hoisted_count = n;
  return div("flex flex-col gap-2 p-4", txt("text-sm tabular-nums", fmt("Count %u", n.get() & 1)), component(HoistedCard));
}

}  // namespace

BENCH(tax_static_rerender) {
  TaxApp* a = heap_new<TaxApp>(InlineStatic);
  TaxApp* h = heap_new<TaxApp>(HoistedStatic);
  auto abs = [&] {
    g_static_count.set(g_static_count.get() + 1);
    a->frame();
  };
  auto hand = [&] {
    g_hoisted_count.set(g_hoisted_count.get() + 1);
    h->frame();
  };
  bool ok = same_full_frames(a, h);
  for (u32 i = 0; i < 3 && ok; i++) {
    abs();
    hand();
    ok = same_draw_list(a->rt.dl, h->rt.dl);
  }
  MemoryStats ma = a->rt.ui.memory(), mh = h->rt.ui.memory();
  report_bytes(b, (f64)(ma.region_bytes + ma.component_bytes), (f64)(mh.region_bytes + mh.component_bytes));
  b.metric("elements", ma.elements);
  b.pair(abs, hand, [&] { return ok; });
  heap_delete(h);
  heap_delete(a);
}

#include "unity_ui.inc"
