#pragma once
// Primitives: layout (flex, grid, absolute positioning, overflow and scrolling) and typography
// (the type scale, weights, families, wrapping, ellipsis and line clamping).
#include "examples.h"

namespace playground {

// ---------------------------------------------------------------------------------------------
// Layout

constexpr Str kFlexDirections[] = {"flex-row", "flex-col", "flex-row-reverse", "flex-col-reverse"};
constexpr Str kFlexJustify[] = {"justify-start", "justify-center", "justify-end", "justify-between", "justify-around", "justify-evenly"};
constexpr Str kFlexAlign[] = {"items-start", "items-center", "items-end", "items-stretch", "items-baseline"};
constexpr Str kFlexWrap[] = {"flex-nowrap", "flex-wrap"};
constexpr Str kFlexGap[] = {"gap-0", "gap-2", "gap-4", "gap-8"};

constexpr Str kFlexItems[] = {
    "flex h-10 min-w-12 items-center justify-center rounded-md bg-primary px-3 text-sm font-medium text-primary-foreground",
    "flex h-16 min-w-12 items-center justify-center rounded-md bg-primary px-3 text-lg font-medium text-primary-foreground",
    "flex h-12 min-w-12 items-center justify-center rounded-md bg-primary px-3 text-sm font-medium text-primary-foreground",
};

// The flex explorer: the container's classes are the options picked, joined. Like the class
// editor, it builds a class string at run time (the tool's purpose); each combination is compiled
// once.
inline Node* FlexExplorer() {
  StateHandle<u32> dir = use_state(0u);
  StateHandle<u32> justify = use_state(1u);
  StateHandle<u32> align = use_state(1u);
  StateHandle<u32> wrap = use_state(0u);
  StateHandle<u32> gap = use_state(2u);
  StateHandle<f32> items = use_state(3.0f);
  Str d = kFlexDirections[dir.get()], j = kFlexJustify[justify.get()], a = kFlexAlign[align.get()], w = kFlexWrap[wrap.get()],
      g = kFlexGap[gap.get()];
  Str classes = fmt("flex h-64 w-full rounded-lg border border-dashed p-3 %.*s %.*s %.*s %.*s %.*s", (int)d.len(), d.ptr, (int)j.len(),
                       j.ptr, (int)a.len(), a.ptr, (int)w.len(), w.ptr, (int)g.len(), g.ptr);
  u32 n = (u32)items.get();
  Node* stage = div(classes, repeat(n, [&](u32 i) { return div(kFlexItems[i % 3], fmt("%u", i + 1)); }))
                    ->test_id("flex-stage");
  Node* controls = fragment(OptionsControl("direction", kFlexDirections, dir), OptionsControl("justify", kFlexJustify, justify),
                               OptionsControl("align", kFlexAlign, align), OptionsControl("wrap", kFlexWrap, wrap),
                               OptionsControl("gap", kFlexGap, gap),
                               StepperControl<{1, 12, 1}>("items", items, fmt("%u", n)));
  return story("Flex", stage, controls, classes);
}

inline constexpr ClassExample kGridExamples[] = {
    {"grid-cols-3 gap-2", "w-full rounded-lg border border-dashed p-3", "grid grid-cols-3 gap-2 [&>*]:h-10 [&>*]:rounded-md [&>*]:bg-primary/70", ExampleContent::Boxes},
    {"grid-cols-[4rem_1fr] gap-2", "w-full rounded-lg border border-dashed p-3",
     "grid grid-cols-[4rem_1fr] gap-2 [&>*]:h-10 [&>*]:rounded-md [&>*]:bg-primary/70", ExampleContent::Boxes},
    {"grid-flow-col grid-rows-2", "w-full rounded-lg border border-dashed p-3",
     "grid grid-flow-col grid-rows-2 gap-2 [&>*]:h-8 [&>*]:rounded-md [&>*]:bg-primary/70", ExampleContent::Boxes},
};

inline constexpr ClassExample kPositionExamples[] = {
    {"absolute corners", "relative h-32 w-full rounded-lg border border-dashed",
     "absolute top-2 right-2 rounded-md bg-primary px-2 py-1 text-xs text-primary-foreground", ExampleContent::Text},
    {"inset-0 centered", "relative h-32 w-full rounded-lg border border-dashed",
     "absolute inset-0 m-auto size-16 rounded-full bg-primary", ExampleContent::None},
    {"translate to center", "relative h-32 w-full rounded-lg border border-dashed",
     "absolute top-1/2 left-1/2 size-16 -translate-x-1/2 -translate-y-1/2 rounded-md bg-emerald-500", ExampleContent::None},
};

inline constexpr ClassExample kOverflowExamples[] = {
    {"overflow-hidden", "h-24 w-full overflow-hidden rounded-lg border p-3 text-sm", "w-[40rem]", ExampleContent::Paragraph},
    {"overflow-auto", "h-24 w-full overflow-auto rounded-lg border p-3 text-sm", "w-[40rem]", ExampleContent::Paragraph},
    {"overflow-x-auto whitespace-nowrap", "w-full overflow-x-auto rounded-lg border p-3 text-sm whitespace-nowrap", "",
     ExampleContent::Paragraph},
};

// A sticky header in a scroll container.
inline Node* sticky_demo() {
  return div("h-48 overflow-auto rounded-lg border",
                repeat(4, [&](u32 g) {
                  return div("", div("sticky top-0 border-b bg-muted px-3 py-1.5 text-xs font-semibold", fmt("Group %c", 'A' + g)),
                                repeat(5, [&](u32 i) { return div("px-3 py-1.5 text-sm", fmt("Item %c%u", 'A' + g, i + 1)); }));
                }))
      ->test_id("sticky-demo");
}

inline Node* LayoutPage() {
  return page(page_header("Layout", "Flexbox, grid, absolute positioning, overflow and scrolling: layout follows Chrome's results "
                                        "(its fixtures are checked against headless Edge)."),
              block("Flexbox", "Pick the container's options: the items move as Chrome would place them.", component(FlexExplorer)),
              block("Grid", "Tracks, arbitrary templates and auto flow.", example_grid(kGridExamples)),
              block("Positioning", "Absolute boxes in a relative container.", example_grid(kPositionExamples)),
              block("Overflow", "Clipped, scrolled with overlay scrollbars, scrolled sideways.", example_grid(kOverflowExamples)),
              block("Sticky", "Group headers stick to the top of their scroll container.", sticky_demo()));
}

// ---------------------------------------------------------------------------------------------
// Typography

// Name and the whole class string of each sample.
struct NamedClasses {
  Str name;
  Str classes;
};
inline constexpr NamedClasses kTypeScale[] = {
    {"text-xs", "truncate text-xs"},   {"text-sm", "truncate text-sm"},   {"text-base", "truncate text-base"},
    {"text-lg", "truncate text-lg"},   {"text-xl", "truncate text-xl"},   {"text-2xl", "truncate text-2xl"},
    {"text-3xl", "truncate text-3xl"}, {"text-4xl", "truncate text-4xl"}, {"text-5xl", "truncate text-5xl"},
};
inline constexpr NamedClasses kWeights[] = {
    {"font-thin", "text-2xl font-thin"},         {"font-light", "text-2xl font-light"},   {"font-normal", "text-2xl font-normal"},
    {"font-medium", "text-2xl font-medium"},     {"font-semibold", "text-2xl font-semibold"}, {"font-bold", "text-2xl font-bold"},
    {"font-extrabold", "text-2xl font-extrabold"}, {"font-black", "text-2xl font-black"},
};
inline constexpr NamedClasses kFamilies[] = {
    {"font-sans", "text-xl font-sans"}, {"font-serif", "text-xl font-serif"}, {"font-mono", "text-xl font-mono"}};

inline constexpr ClassExample kTextStyleExamples[] = {
    {"tracking-tight", "", "text-lg tracking-tight", ExampleContent::Text},
    {"tracking-widest uppercase", "", "text-sm tracking-widest uppercase", ExampleContent::Text},
    {"leading-loose", "w-64", "text-sm leading-loose", ExampleContent::Paragraph},
    {"underline underline-offset-4", "", "text-lg underline underline-offset-4", ExampleContent::Text},
    {"line-through decoration-2", "", "text-lg line-through decoration-destructive decoration-2", ExampleContent::Text},
    {"italic text-muted-foreground", "", "text-lg text-muted-foreground italic", ExampleContent::Text},
};

// Wrapping modes, whole class strings.
constexpr Str kWrapNames[] = {"normal", "nowrap", "pre-wrap", "break-all", "truncate", "line-clamp-2", "line-clamp-3"};
constexpr Str kWrapClasses[] = {"whitespace-normal",  "whitespace-nowrap", "whitespace-pre-wrap", "break-all",
                                "truncate",           "line-clamp-2",      "line-clamp-3"};

constexpr Str kWrapText =
    "Inkwell lays text out with its own shaper and line breaker:   spaces collapse unless pre-wrap keeps them, "
    "a_very_long_identifier_without_any_break_opportunity breaks only with break-all, and truncate or line-clamp "
    "end the visible text with an ellipsis.";

inline Node* WrapExplorer() {
  StateHandle<u32> mode = use_state(0u);
  StateHandle<f32> width = use_state(320.0f);
  Str cls = kWrapClasses[mode.get()];
  Node* preview = div("w-(--w) rounded-md border p-3 text-sm", el(Tag::P, cls, kWrapText)->test_id("wrap-text"))
                      ->var("--w", fmt("%gpx", (f64)width.get()));
  Node* controls = fragment(OptionsControl("mode", kWrapNames, mode),
                               StepperControl<{120, 640, 40}>("width", width, fmt("%.0f px", (f64)width.get())));
  return story("Wrapping", preview, controls, fmt("<p class=\"%.*s\"> in a %.0f px box", (int)cls.len(), cls.ptr, (f64)width.get()));
}

inline Node* TypographyPage() {
  auto scale = map(Slice<const NamedClasses>(kTypeScale, IW_COUNT(kTypeScale)), [&](const NamedClasses& c, u32 i) {
    return div("flex items-baseline gap-4", txt("w-20 shrink-0 font-mono text-xs text-muted-foreground", c.name),
                  txt(c.classes, "The quick brown fox"))
        ->key(i);
  });
  auto weights = map(Slice<const NamedClasses>(kWeights, IW_COUNT(kWeights)), [&](const NamedClasses& c, u32 i) {
    return div("flex flex-col gap-1", txt(c.classes, "Aa"), txt(kExampleLabel, c.name))->key(i);
  });
  auto families = map(Slice<const NamedClasses>(kFamilies, IW_COUNT(kFamilies)), [&](const NamedClasses& c, u32 i) {
    return div("flex flex-col gap-1", txt(c.classes, "Sphinx of black quartz"), txt(kExampleLabel, c.name))->key(i);
  });
  return page(page_header("Typography and text", "The type scale, weights and families, then wrapping, ellipsis and line clamping."),
              block("Type scale", "", div("flex flex-col gap-3", scale)),
              block("Weights", "", div("grid grid-cols-4 gap-4 sm:grid-cols-8", weights)),
              block("Families", "", div("grid gap-4 sm:grid-cols-3", families)),
              block("Wrapping and clamping", "Change the mode and the width of the box.", component(WrapExplorer)),
              block("Tracking, leading and decoration", "", example_grid(kTextStyleExamples)));
}

}  // namespace playground
