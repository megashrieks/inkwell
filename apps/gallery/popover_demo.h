#pragma once
// Popover: the component guide's docs examples (popover-demo, popover-basic, popover-alignments,
// popover-form) on ui/components/popover.h. The examples' Field parts are written out as the rows
// they lay out.
#include "section.h"

namespace gallery {

// popover-demo: the dimensions of a layer.
inline Node* PopoverDimensions() {
  auto field = [&](Str id, Str label, Str value) {
    return div("grid grid-cols-3 items-center gap-2", Label({.for_id = id}, label),
                  Input({.classes = "col-span-2 h-7 border-border text-xs", .id = id, .default_value = value}));
  };
  return Popover({},
                 PopoverTrigger({},
                                Button({.variant = ButtonVariant::Outline}, "Open popover")->test_id("popover-trigger")),
                 PopoverContent({.classes = "w-72"},
                                div("grid gap-3",
                                       div("space-y-1", el(Tag::H4, "text-sm leading-none font-medium", "Dimensions"),
                                              el(Tag::P, "text-xs text-muted-foreground", "Set the dimensions for the layer.")),
                                       div("grid gap-1.5", field("gallery-popover-width", "Width", "100%"),
                                              field("gallery-popover-max-width", "Max. width", "300px"),
                                              field("gallery-popover-height", "Height", "25px"),
                                              field("gallery-popover-max-height", "Max. height", "none")))
                                    ->test_id("popover-content")));
}

// popover-basic: a header with a title and a description, aligned to the trigger's start.
inline Node* PopoverBasic() {
  return Popover({},
                 PopoverTrigger({}, Button({.variant = ButtonVariant::Outline}, "Open Popover")),
                 PopoverContent({.align = overlay::AnchoredAlign::Start},
                                PopoverHeader({}, PopoverTitle({}, "Dimensions"),
                                              PopoverDescription({}, "Set the dimensions for the layer."))));
}

struct PopoverAlignProps {
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Center;
};

// popover-alignments: start, center and end.
inline Node* PopoverAligned(const PopoverAlignProps& p) {
  constexpr Str kNames[] = {"Start", "Center", "End"};
  constexpr Str kTexts[] = {"Aligned to start", "Aligned to center", "Aligned to end"};
  return Popover({},
                 PopoverTrigger({},
                                Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, kNames[(u32)p.align])),
                 PopoverContent({.classes = "w-40", .align = p.align}, kTexts[(u32)p.align]));
}

// popover-form: a header and two labelled fields side by side.
inline Node* PopoverForm() {
  auto field = [&](Str id, Str label, Str value) {
    return div("flex w-full flex-row items-center gap-2",
                  el(Tag::Label, components::detail::merge(kLabel, "w-2/5"), label)->attr("for", id)->data("slot", "label"),
                  Input({.classes = "h-7 flex-1 border-border text-xs", .id = id, .default_value = value}));
  };
  return Popover({},
                 PopoverTrigger({}, Button({.variant = ButtonVariant::Outline}, "Popover Form")),
                 PopoverContent({.classes = "w-64", .align = overlay::AnchoredAlign::Start},
                                PopoverHeader({}, PopoverTitle({}, "Dimensions"),
                                              PopoverDescription({}, "Set the dimensions for the layer.")),
                                div("mt-3 flex w-full flex-col gap-2", field("gallery-popover-form-width", "Width", "100%"),
                                       field("gallery-popover-form-height", "Height", "25px"))));
}

inline Node* PopoverExamples() {
  return div("flex flex-wrap items-center gap-3", component(PopoverDimensions), component(PopoverBasic), component(PopoverForm),
                div("flex gap-6", component(PopoverAligned, PopoverAlignProps{.align = overlay::AnchoredAlign::Start}),
                       component(PopoverAligned, PopoverAlignProps{.align = overlay::AnchoredAlign::Center}),
                       component(PopoverAligned, PopoverAlignProps{.align = overlay::AnchoredAlign::End})));
}

}  // namespace gallery
