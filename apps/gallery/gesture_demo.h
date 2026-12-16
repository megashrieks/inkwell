#pragma once
// Gestures (ui/gesture.h): a carousel that follows the pointer and snaps to the slide a fling lands
// on (the component guide's carousel-demo slides), a card swiped away like a toast, and two panes split by a
// handle (the Resizable pattern). Motion after a release is a transition towards the target.
#include "example.h"
#include "ui/gesture.h"

namespace gallery {

constexpr f32 kSlideW = 320;
constexpr u32 kSlides = 5;
constexpr Str kGlideStrip =
    "flex translate-x-(--x) transition-transform duration-(--glide) ease-[cubic-bezier(0.32,0.72,0,1)]";

// Drags the strip of slides; a release moves at most one slide from where the drag started.
inline Node* PagerDemo() {
  StateHandle<u32> index = use_state(0u);
  StateHandle<f32> drag = use_state(0.f);  // the strip's offset from the current slide while dragging
  StateHandle<f64> glide = use_state(300.0);
  Drag d = use_drag({.axis = DragAxis::X,
                         .on_move = [index, drag](const DragInfo& i) {
                           f32 at = -(f32)index.get() * kSlideW + i.offset.x;
                           f32 lo = -(f32)(kSlides - 1) * kSlideW;
                           drag.set(rubber_band(at, lo, 0, kSlideW) + (f32)index.get() * kSlideW);
                         },
                         .on_end = [index, drag, glide](const DragInfo& i) {
                           u32 from = index.get();
                           u32 to = from;
                           if (!i.cancelled) {
                             f32 lands = drag.get() + fling_distance(i.velocity.x, kDecelerationFast);
                             if (lands < -kSlideW / 2 && from + 1 < kSlides) to = from + 1;
                             else if (lands > kSlideW / 2 && from > 0) to = from - 1;
                           }
                           f32 left = drag.get() + ((f32)to - (f32)from) * kSlideW;
                           glide.set(glide_ms(left, i.velocity.x));
                           index.set(to);
                           drag.set(0);
                         }});
  auto go = [index, drag, glide](i32 step) {
    i32 to = (i32)index.get() + step;
    if (to < 0 || to >= (i32)kSlides) return;
    glide.set(500);
    index.set((u32)to);
    drag.set(0);
  };
  f32 x = -(f32)index.get() * kSlideW + drag.get();
  Node* strip = div(d.dragging ? Str("flex translate-x-(--x)") : Str(kGlideStrip),
                       repeat(kSlides,
                                 [&](u32 n) {
                                   return div("flex aspect-square w-[320px] shrink-0 items-center justify-center bg-muted",
                                                 txt("text-4xl font-semibold", fmt("%u", n + 1)))
                                       ->key(n);
                                 }))
                    ->var("--x", fmt("%gpx", (f64)x))
                    ->var("--glide", fmt("%gms", glide.get()))
                    ->test_id("pager-strip");
  return div(
      "flex flex-col items-center gap-4",
      d.bind(div("w-[320px] cursor-grab overflow-hidden select-none", strip))->test_id("pager"),
      div("flex items-center gap-2",
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Icon, .classes = "size-8 rounded-full",
                         .disabled = index.get() == 0, .on_click = [go] { go(-1); }},
                    icon("", icons::ArrowLeft), txt("sr-only", "Previous slide")),
             txt("text-sm text-muted-foreground", fmt("Slide %u of %u", index.get() + 1, kSlides))->test_id("pager-status"),
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Icon, .classes = "size-8 rounded-full",
                         .disabled = index.get() + 1 == kSlides, .on_click = [go] { go(1); }},
                    icon("", icons::ArrowRight), txt("sr-only", "Next slide"))));
}

// A card that leaves when swiped far or fast enough (Toaster's rule: 45 px, or 0.11 px/ms), and
// springs back otherwise.
inline Node* SwipeDemo() {
  StateHandle<f32> x = use_state(0.f);
  StateHandle<bool> gone = use_state(false);
  Drag d = use_drag({.axis = DragAxis::X,
                         .on_move = [x](const DragInfo& i) { x.set(i.offset.x); },
                         .on_end = [x, gone](const DragInfo& i) {
                           bool away = !i.cancelled && (fabsf(i.offset.x) >= 45 || fabsf(i.velocity.x) > 110);
                           if (away) gone.set(true);
                           x.set(away ? (i.offset.x < 0 ? -400.f : 400.f) : 0.f);
                         }});
  Node* card = div(d.dragging ? Str("w-[320px] translate-x-(--x)")
                                 : Str("w-[320px] translate-x-(--x) transition-transform duration-300 ease-out"),
                      div("flex items-center gap-3 rounded-md bg-muted p-4 text-sm",
                             icon("size-4", icons::Bell),
                             div("flex flex-col gap-1", txt("font-medium", "Event has been created"),
                                    txt("text-muted-foreground", "Swipe it away to the left or right"))))
                   ->var("--x", fmt("%gpx", (f64)x.get()))
                   ->test_id("swipe-card");
  return div("flex flex-col items-start gap-4",
                div("w-[320px] overflow-hidden", gone.get() ? card : d.bind(card)),
                Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .disabled = !gone.get(),
                            .on_click = [x, gone] {
                              gone.set(false);
                              x.set(0);
                            }},
                       "Bring it back")
                    ->test_id("swipe-reset"));
}

// Two panes and the handle between them: a drag from the first pixel (threshold 0) resizes.
inline Node* SplitDemo() {
  StateHandle<f32> w = use_state(200.f);
  StateHandle<f32> base = use_state(200.f);
  Drag d = use_drag({.axis = DragAxis::X,
                         .threshold = 0,
                         .on_start = [w, base](const DragInfo&) { base.set(w.get()); },
                         .on_move = [w, base](const DragInfo& i) { w.set(clamp(base.get() + i.offset.x, 80.f, 400.f)); },
                         .on_end = [w, base](const DragInfo& i) {
                           if (i.cancelled) w.set(base.get());
                         }});
  return div("flex h-[200px] w-[480px] overflow-hidden rounded-lg border",
                div("flex w-(--w) min-w-0 shrink-0 items-center justify-center overflow-hidden p-6",
                       txt("font-semibold", fmt("%.0f px", (f64)w.get())))
                    ->var("--w", fmt("%gpx", (f64)w.get()))
                    ->test_id("split-left"),
                d.bind(div("relative flex w-px shrink-0 cursor-col-resize items-center justify-center bg-border "
                              "after:absolute after:inset-y-0 after:left-1/2 after:w-1 after:-translate-x-1/2",
                              div("z-10 flex h-4 w-3 items-center justify-center rounded-xs border bg-border",
                                     icon("size-2.5", icons::GripVertical))))
                    ->test_id("split-handle"),
                div("flex min-w-0 flex-1 items-center justify-center overflow-hidden p-6",
                       txt("font-semibold", "Content"))
                    ->test_id("split-right"));
}

// Two knobs on a pad, each following its own pointer: two fingers move both at once, and a pen's
// pressure and tilt show under the pad (DragInfo::pointer). touch-none: the pad is not a pan.
inline Node* TouchDemo() {
  StateHandle<V2> a = use_state(V2{60, 80});
  StateHandle<V2> b = use_state(V2{200, 80});
  StateHandle<platform::PointerInfo> last = use_state(platform::PointerInfo{});
  auto knob = [&](StateHandle<V2> at, Str id) {
    StateHandle<V2> base = use_state(V2{});
    Drag d = use_drag({.threshold = 0,
                           .on_start = [at, base, last](const DragInfo& i) {
                             base.set(at.get());
                             last.set(i.pointer);
                           },
                           .on_move = [at, base, last](const DragInfo& i) {
                             V2 p = base.get() + i.offset;
                             at.set({clamp(p.x, 0.f, 240.f), clamp(p.y, 0.f, 120.f)});
                             last.set(i.pointer);
                           }});
    return d.bind(div(d.dragging ? Str("absolute top-(--y) left-(--x) size-10 rounded-full bg-primary")
                                    : Str("absolute top-(--y) left-(--x) size-10 rounded-full bg-muted-foreground"))
                      ->var("--x", fmt("%gpx", (f64)at.get().x))
                      ->var("--y", fmt("%gpx", (f64)at.get().y))
                      ->test_id(id));
  };
  Node* ka = knob(a, "touch-knob-a");
  Node* kb = knob(b, "touch-knob-b");
  platform::PointerInfo p = last.get();
  const char* kind = p.type == platform::PointerType::Touch ? "Touch" : p.type == platform::PointerType::Pen ? "Pen" : "Mouse";
  return div("flex flex-col gap-3",
                div("relative h-[160px] w-[280px] touch-none rounded-lg border bg-muted", ka, kb)->test_id("touch-pad"),
                txt("text-sm text-muted-foreground",
                        fmt("%s %u, pressure %.2f, tilt %.0f %.0f", kind, p.id, (f64)p.pressure, (f64)p.tilt.x,
                               (f64)p.tilt.y))
                    ->test_id("touch-status"));
}

inline Node* GestureDemo() {
  return div("flex flex-wrap items-start gap-12", example("Carousel", component(PagerDemo)),
                example("Swipe to dismiss", component(SwipeDemo)), example("Resizable panes", component(SplitDemo)),
                example("Touch and pen", component(TouchDemo)));
}

}  // namespace gallery
