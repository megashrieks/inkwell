#pragma once
// Tooltip and Hover Card: the component guide's docs examples (tooltip-demo, tooltip-sides,
// tooltip-disabled, tooltip-keyboard; hover-card-demo, hover-card-sides) on
// ui/components/tooltip.h and hover_card.h. The tooltips share a TooltipProvider (the registry's
// delay_duration 0): moving from one trigger to the next shows each at once.
#include "section.h"

namespace gallery {

struct TooltipExampleProps {
  Str label;      // the trigger's
  Str text;       // the tooltip's
  Side side = SideTop;
  bool capitalize = false;
};

inline Node* TooltipExample(const TooltipExampleProps& p) {
  return Tooltip({},
                 TooltipTrigger({},
                                Button({.variant = ButtonVariant::Outline,
                                            .classes = p.capitalize ? Str("w-fit capitalize") : Str()},
                                       p.label)),
                 TooltipContent({.side = p.side}, el(Tag::P, "", p.text)));
}

// tooltip-disabled: a disabled button (pointer-events-none) inside a span that takes the pointer.
inline Node* TooltipDisabled() {
  return Tooltip({},
                 TooltipTrigger({},
                                el(Tag::Span, "inline-block w-fit", Button({.variant = ButtonVariant::Outline, .disabled = true}, "Disabled"))),
                 TooltipContent({}, el(Tag::P, "", "This feature is currently unavailable")));
}

// tooltip-keyboard: an icon button with a shortcut in its tooltip.
inline Node* TooltipKeyboard() {
  return Tooltip({},
                 TooltipTrigger({},
                                Button({.variant = ButtonVariant::Outline, .size = ButtonSize::IconSm},
                                       icon("", icons::Save))
                                    ->aria("label", "Save")),
                 TooltipContent({}, div("flex items-center gap-2", txt("", "Save Changes"), Kbd({}, "S"))));
}

inline Node* TooltipExamples() {
  constexpr Side kSides[] = {SideLeft, SideTop, SideBottom, SideRight};
  constexpr Str kNames[] = {"top", "right", "bottom", "left"};
  return TooltipProvider({},
                         div("flex flex-wrap items-center gap-3",
                                component(TooltipExample,
                                     TooltipExampleProps{.label = "Hover", .text = "Add to library"})->key("demo"),
                                repeat(4,
                                          [&](u32 i) {
                                            return component(TooltipExample, TooltipExampleProps{.label = kNames[kSides[i]],
                                                                                            .text = "Add to library",
                                                                                            .side = kSides[i],
                                                                                            .capitalize = true})
                                                ->key(i);
                                          }),
                                component(TooltipDisabled), component(TooltipKeyboard)));
}

// ---- Hover Card

// hover-card-demo: a profile preview behind a link.
inline Node* HoverCardProfile() {
  return HoverCard({.open_delay = 10, .close_delay = 100},
                   HoverCardTrigger({}, Button({.variant = ButtonVariant::Link}, "Hover Here")),
                   HoverCardContent({.classes = "flex w-64 flex-col gap-1"},
                                    div("text-sm font-semibold", "@inkwell"),
                                    div("text-xs text-muted-foreground", "The rich text editor, created and maintained by @inkwell-team."),
                                    div("mt-0.5 text-xs text-muted-foreground", "Joined December 2021")));
}

struct HoverCardSideProps {
  Side side = SideBottom;
};

// hover-card-sides: a card on each side of its trigger.
inline Node* HoverCardOnSide(const HoverCardSideProps& p) {
  constexpr Str kNames[] = {"top", "right", "bottom", "left"};
  Str name = kNames[p.side];
  return HoverCard({.open_delay = 100, .close_delay = 100},
                   HoverCardTrigger({}, Button({.variant = ButtonVariant::Outline, .classes = "capitalize"}, name)),
                   HoverCardContent({.side = p.side},
                                    div("flex flex-col gap-1", el(Tag::H4, "text-sm font-medium", "Hover Card"),
                                           el(Tag::P, "text-xs text-muted-foreground",
                                                 fmt("This hover card appears on the %.*s side of the trigger.", (int)name.len(), name.ptr)))));
}

inline Node* HoverCardExamples() {
  return div("flex flex-wrap items-center gap-3", component(HoverCardProfile),
                div("flex flex-wrap justify-center gap-2", component(HoverCardOnSide, HoverCardSideProps{.side = SideLeft}),
                       component(HoverCardOnSide, HoverCardSideProps{.side = SideTop}),
                       component(HoverCardOnSide, HoverCardSideProps{.side = SideBottom}),
                       component(HoverCardOnSide, HoverCardSideProps{.side = SideRight})));
}

}  // namespace gallery
