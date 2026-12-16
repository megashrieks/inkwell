// Abstraction tax: callbacks and event dispatch.
//   tax_fn_invoke   4096 Fn<u32(u32)> callbacks (four lambdas with a captured value) called in a loop,
//                   against a hand-written table of function pointers with their value (the same
//                   indirect call, 16 bytes per entry instead of 40). Codegen (clang-cl /O2 /FA):
//                   both loops are one indirect call per entry with one load of the captured value
//                   (the hand loop loads it before the call, the Fn thunk inside it)
//   tax_fn_click    a click (MouseDown + MouseUp through Runtime::input: hit test, active and focus
//                   handling, Click dispatched to the button's on_click Fn) against a hand-written
//                   button: its rect tested on press and release, and its handler called through the
//                   function pointer it holds (read at run time: one indirect call, as #158 asks;
//                   /FA shows one call per click in the hand loop, `call qword ptr [rax + 16]`);
//                   16 clicks per iteration, reported per click
#include "tax.h"

using namespace iw;
using namespace iw::bench;

namespace {

constexpr u32 kCallbacks = 4096;
constexpr u32 kClickSeq = 16;  // clicks per iteration (tax_fn_click): the ratio is steady from 16

u32 hand_add(u32 k, u32 x) { return x + k; }
u32 hand_mul(u32 k, u32 x) { return x * k; }
u32 hand_xor(u32 k, u32 x) { return x ^ k; }
u32 hand_shift(u32 k, u32 x) { return (x << (k & 7)) | 1; }

struct HandCallback {
  u32 (*fn)(u32 k, u32 x);
  u32 k;
};

u32 g_clicks_abs = 0, g_clicks_hand = 0;

Node* ClickApp() {
  return div("flex h-screen items-center justify-center",
                el(Tag::Button, "h-9 rounded-md border px-4 text-sm font-medium", "Increment")
                    ->on_click([] { g_clicks_abs++; })
                    ->test_id("button"));
}

void hand_on_click() { g_clicks_hand++; }

// What a hand-written app keeps per button: its rect and its handler.
struct HandButton {
  Rect r;
  void (*on_click)();
};

}  // namespace

BENCH(tax_fn_invoke) {
  Array<Fn<u32(u32)>> fns;
  Array<HandCallback> hand;
  u64 seed = 0x9E3779B97F4A7C15ull;
  for (u32 i = 0; i < kCallbacks; i++) {
    seed = seed * 6364136223846793005ull + 1442695040888963407ull;
    u32 kind = (u32)(seed >> 60) & 3, k = (u32)(seed >> 32) | 1;
    switch (kind) {
      case 0: fns.push([k](u32 x) { return x + k; }); hand.push({hand_add, k}); break;
      case 1: fns.push([k](u32 x) { return x * k; }); hand.push({hand_mul, k}); break;
      case 2: fns.push([k](u32 x) { return x ^ k; }); hand.push({hand_xor, k}); break;
      default: fns.push([k](u32 x) { return (x << (k & 7)) | 1; }); hand.push({hand_shift, k}); break;
    }
  }
  u32 out_a = 0, out_h = 0;
  auto abs = [&] {
    u32 x = 1;
    for (const Fn<u32(u32)>& f : fns) x = f(x);
    out_a = x;
  };
  auto hand_loop = [&] {
    u32 x = 1;
    for (const HandCallback* c = hand.data, *e = hand.data + hand.len; c != e; c++) x = c->fn(c->k, x);
    out_h = x;
  };
  abs();
  hand_loop();
  report_bytes(b, (f64)kCallbacks * sizeof(Fn<u32(u32)>), (f64)kCallbacks * sizeof(HandCallback));
  b.pair(abs, hand_loop, [&] { return out_a == out_h; });
}

BENCH(tax_fn_click) {
  TaxApp* a = heap_new<TaxApp>(ClickApp);
  Element* button = nullptr;
  {
    Array<Element*> all;
    collect_elements(a->rt.doc.root, &all);
    for (Element* e : all)
      if (const Attr* t = find_attr(e, "data-testid"); t && t->value == "button") button = e;
  }
  Rect r = element_box(button, &a->rt.doc).border;
  V2 at = {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f};
  a->send({.kind = platform::EventKind::MouseMove, .pos = at});
  a->frame();
  auto abs = [&] {
    a->send({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = at});
    a->send({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = at});
  };
  // The hand side: the button's rect tested on press and on release, then its handler.
  HandButton button_h = {r, hand_on_click};
  bool pressed = false;
  auto hand = [&] {
    const HandButton* h = opaque(&button_h);  // the handler is data: not known at compile time
    V2 down = *opaque(&at);  // each event brings its own position
    pressed = down.x >= h->r.x0 && down.x < h->r.x1 && down.y >= h->r.y0 && down.y < h->r.y1;
    V2 up = *opaque(&at);
    if (pressed && up.x >= h->r.x0 && up.x < h->r.x1 && up.y >= h->r.y0 && up.y < h->r.y1) h->on_click();
  };
  g_clicks_abs = g_clicks_hand = 0;
  for (u32 i = 0; i < 3; i++) {
    abs();
    hand();
  }
  // A sequence of clicks per iteration, reported per click (the hand click takes nanoseconds).
  b.abs_ops = b.hand_ops = kClickSeq;
  b.pair(
      [&] {
        for (u32 i = 0; i < kClickSeq; i++) abs();
      },
      [&] {
        for (u32 i = 0; i < kClickSeq; i++) hand();
      },
      [&] { return g_clicks_abs == 3 && g_clicks_hand == 3; });
  heap_delete(a);
}

#include "unity_ui.inc"
