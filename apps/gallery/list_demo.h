#pragma once
// A list of 200 rows in a scroll area (inkwell ui scroll-area-demo, with rows that highlight on
// hover like a menu's).
#include "example.h"

namespace gallery {

constexpr u32 kListRows = 200;

inline Node* ListDemo() {
  return ScrollArea({.classes = "h-72 w-full max-w-md rounded-md border"},
                    div("p-2", el(Tag::H4, "px-2 pt-2 pb-3 text-sm leading-none font-medium", "Releases"),
                           repeat(kListRows, [&](u32 i) {
                             return div("flex items-center gap-2 rounded-sm px-2 py-1.5 text-sm hover:bg-accent "
                                           "hover:text-accent-foreground",
                                           icon("size-4 text-muted-foreground", icons::GitBranch),
                                           txt("", fmt("v1.%u.0-beta.%u", 3 - i / 100, kListRows - i)),
                                           txt("ml-auto text-xs text-muted-foreground", i ? fmt("%u days ago", i + 1) : Str("1 day ago")))
                                 ->key(i);
                           })))
      ->test_id("list");
}

inline Node* ScrollAreaExamples() {
  return div(kExampleList, example("Vertical releases", component(ListDemo)),
                example("Horizontal milestones",
                        ScrollArea({.classes = "h-24 w-full max-w-sm rounded-md border"},
                                   div("flex w-max gap-3 p-3", repeat(8, [&](u32 i) {
                                     return div("w-28 rounded-md bg-muted p-3 text-sm",
                                                   fmt("Milestone %u", i + 1))->key(i);
                                   })))));
}

// A build log with its warnings and errors marked on the scrollbar (scrollbar_markers: a press
// on a mark scrolls its line to the middle) and a thumb the list paints itself (scrollbar_painters).
constexpr u32 kLogRows = 240;
inline u32 log_level(u32 i) { return i % 47 == 21 ? 2 : i % 17 == 9 ? 1 : 0; }  // 2: error, 1: warning

inline Node* MarkedLogDemo() {
  Ref<Element*> area = use_ref<Element*>(nullptr);
  Document* doc = document();
  use_layout_effect([area, doc] {
    Element* viewport = area.get();
    Element* lines = viewport ? viewport->first : nullptr;
    if (!lines) return;
    // Warnings first: where bands overlap, the later marker (an error) draws on top and takes the press.
    ScrollbarMarker marks[kLogRows];
    u32 n = 0;
    for (u32 level = 1; level <= 2; level++) {
      u32 i = 0;
      for (Element* line = lines->first; line && n < kLogRows; line = line->next, i++)
        if (log_level(i) == level)
          marks[n++] = {lines->rect.y0 + line->rect.y0, line->rect.h(), level == 2 ? rgb(0xE5484D) : rgb(0xF5A524)};
    }
    scrollbar_markers(doc, viewport, 1, {marks, n}, ScrollbarMarkerPress::Jump);
    scrollbar_painters(doc, viewport, {.thumb = [](const ScrollbarPartPaint& p) {
      // A slim thumb that widens to the default while dragged.
      Rect r = p.rect;
      if (p.state != ScrollbarActive) r.x0 = r.x1 - max(r.w() * 0.5f, p.scale);
      p.dl->rounded(r, p.color, min(p.radius, r.w() * 0.5f));
    }});
  });
  return div("h-72 w-full max-w-md overflow-auto rounded-md border scrollbar-show-always",
                div("p-2 font-mono text-xs", repeat(kLogRows, [&](u32 i) {
                         u32 level = log_level(i);
                         Str cls = level == 2 ? Str("rounded-sm px-2 py-1 text-destructive bg-destructive/10") :
                                   level == 1 ? Str("rounded-sm px-2 py-1 text-amber-600 bg-amber-500/10") :
                                                Str("px-2 py-1 text-muted-foreground");
                         Str text = level == 2 ? fmt("error: src/ui/paint.cpp:%u: expected ';'", 100 + i * 7) :
                                    level == 1 ? fmt("warning: unused variable 'row%u'", i) :
                                                 fmt("[%u/%u] compiling unit_%u.cpp", i + 1, kLogRows, i);
                         return div(cls, txt("", text))->key(i);
                       })))
      ->ref(area)
      ->test_id("marked-log");
}

// A carousel of 300 px slides that snaps to each (scroll_snap): a wheel notch, an arrow key or
// a track press goes to the next slide, a drag or a touch pan settles on the nearest, and a fling
// glides to a slide its way. Prev and Next scroll smoothly to a stop.
constexpr u32 kSnapSlides = 6;
constexpr f32 kSnapSlideWidth = 300;
inline constexpr f32 kSnapSlideStops[kSnapSlides] = {0, 300, 600, 900, 1200, 1500};
static_assert(kSnapSlideStops[kSnapSlides - 1] == (kSnapSlides - 1) * kSnapSlideWidth);

inline Node* SnapCarouselDemo() {
  Ref<Element*> area = use_ref<Element*>(nullptr);
  Document* doc = document();
  use_layout_effect([area, doc] {
    if (Element* viewport = area.get() ? area.get()->first : nullptr)
      scroll_snap(doc, viewport, {.x = {kSnapSlideStops, kSnapSlides}});
  });
  auto go = [area](f32 by) {
    Element* viewport = area.get() ? area.get()->first : nullptr;
    if (!viewport) return;
    f32 at = roundf(viewport->scroll().x / kSnapSlideWidth) * kSnapSlideWidth;
    scroll_to(viewport, {at + by, 0}, {.behavior = ScrollBehavior::Smooth, .snap = true});
  };
  return div("flex flex-col items-start gap-3",
                ScrollArea({.classes = "w-[300px] rounded-md border"},
                           div("flex w-max", repeat(kSnapSlides, [&](u32 i) {
                             return div("flex h-40 w-[300px] shrink-0 items-center justify-center p-3",
                                           div("flex size-full items-center justify-center rounded-md bg-muted text-2xl font-semibold",
                                                  fmt("%u", i + 1)))
                                 ->key(i);
                           })))
                    ->ref(area)
                    ->aria("label", "Slides")
                    ->test_id("snap-carousel"),
                div("flex gap-2",
                       Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .on_click = [go] { go(-kSnapSlideWidth); }},
                              "Previous")
                           ->test_id("snap-prev"),
                       Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .on_click = [go] { go(kSnapSlideWidth); }},
                              "Next")
                           ->test_id("snap-next")));
}

}  // namespace gallery
