// Abstraction tax: hooks. 1000 item components re-render (their parent's state changes and passes
// it down), each reading a state value, a derived value and a context value through hooks
// (use_state, use_memo, use_context under provide), against the same components reading a
// global array, a cached value of their own and a global pointer. Both apps render the same
// elements and draw the same frames:
//   tax_hooks_rerender   one parent state change: every item renders again
#include "tax.h"

using namespace iw;
using namespace iw::bench;

namespace {

constexpr u32 kHookItems = 1000;

struct TaxTheme {
  bool dense = false;
};
const TaxTheme kTaxThemeValue = {true};
const Context<const TaxTheme*> kTaxTheme{nullptr};

struct ItemProps {
  u32 index = 0;
  u32 tick = 0;  // changes on every parent render: the items render again
};

u32 derive(u32 count) { return count * 7 + 1; }

Node* HookItem(const ItemProps& p) {
  StateHandle<u32> count = use_state(p.index * 3);
  const u32& label = use_memo([&] { return derive(count.get()); }, count.get());
  const TaxTheme* theme = use_context(kTaxTheme);
  return txt(theme->dense ? Str("text-xs") : Str("text-sm"), fmt("Item %u: %u", p.index, label));
}

StateHandle<u32> g_hook_tick;
Node* HookList() {
  StateHandle<u32> tick = use_state(0u);
  g_hook_tick = tick;
  return provide(kTaxTheme, &kTaxThemeValue,
                    div("flex flex-col", repeat(kHookItems, [&](u32 i) {
                             return component(HookItem, ItemProps{i, tick.get()})->key(i);
                           })));
}

// The hand side: what the hooks hold, in globals.
u32 g_counts[kHookItems];
u32 g_memo_key[kHookItems], g_memo_value[kHookItems];
const TaxTheme* g_theme = &kTaxThemeValue;

Node* HandItem(const ItemProps& p) {
  u32 count = g_counts[p.index];
  if (g_memo_key[p.index] != count) {
    g_memo_key[p.index] = count;
    g_memo_value[p.index] = derive(count);
  }
  return txt(g_theme->dense ? Str("text-xs") : Str("text-sm"), fmt("Item %u: %u", p.index, g_memo_value[p.index]));
}

StateHandle<u32> g_hand_tick;
Node* HandList() {
  StateHandle<u32> tick = use_state(0u);
  g_hand_tick = tick;
  return div("flex flex-col", repeat(kHookItems, [&](u32 i) { return component(HandItem, ItemProps{i, tick.get()})->key(i); }));
}

}  // namespace

BENCH(tax_hooks_rerender) {
  for (u32 i = 0; i < kHookItems; i++) {
    g_counts[i] = i * 3;
    g_memo_key[i] = ~0u;
  }
  TaxApp* a = heap_new<TaxApp>(HookList);
  TaxApp* h = heap_new<TaxApp>(HandList);
  auto abs = [&] {
    g_hook_tick.set(g_hook_tick.get() + 1);
    a->frame();
  };
  auto hand = [&] {
    g_hand_tick.set(g_hand_tick.get() + 1);
    h->frame();
  };
  bool ok = same_full_frames(a, h);
  for (u32 i = 0; i < 3 && ok; i++) {
    abs();
    hand();
    ok = same_draw_list(a->rt.dl, h->rt.dl);
  }
  MemoryStats ma = a->rt.ui.memory(), mh = h->rt.ui.memory();
  report_bytes(b, (f64)(ma.component_bytes + ma.region_bytes + ma.other_bytes),
               (f64)(mh.component_bytes + mh.region_bytes + mh.other_bytes) + (f64)sizeof(g_counts) * 3);
  b.metric("abs_hooks", ma.hooks);
  b.pair(abs, hand, [&] { return ok; });
  heap_delete(h);
  heap_delete(a);
}

namespace {
decltype(use_ref()) tax_thumb;
Node* TaxThumb() {
  tax_thumb = use_ref();
  return div("w-[8px] h-[8px] bg-black")->ref(tax_thumb);
}
}

// Time a single move from clean paint state, not the subsequent frame. The hand side
// writes only the x coordinate; liveness, dirty propagation and notification are the tax.
BENCH(tax_hooks_translate_move) {
  u32 requests = 0;
  TaxApp app(TaxThumb);
  app.rt.request_frame = [&] { requests++; };
  Element* el = app.rt.doc.root->first;
  f32 hand_x = 0;
  tax_thumb->set_translate(64, 0);
  bool notified = requests == 1;
  app.frame();
  bool same = notified && element_box(el, &app.rt.doc).border.x0 == 64;
  auto reset = [&] {
    tax_thumb->set_translate(0, 0);
    app.frame();
    requests = 0;
  };
  b.pair(steps(reset, [&] { tax_thumb->set_translate(64, 0); },
               [&] { b.require_work(requests == 1 && el->offset().x == 64 && (el->dirty & DirtyPaint),
                                    "move must notify the host exactly once"); }),
         steps([&] { hand_x = 0; }, [&] { *opaque(&hand_x) = 64; },
               [&] { b.require_work(hand_x == 64, "coordinate was not stored"); }),
         [&] { return same; });
}

#include "unity_ui.inc"
