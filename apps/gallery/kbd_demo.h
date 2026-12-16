#pragma once
// Shortcut card for a proofreader's desk.
#include "example.h"

namespace gallery {

inline Node* KbdDemo() {
  return div("flex flex-col items-start gap-3 rounded-sm border bg-card p-4 text-card-foreground",
                el(Tag::P, "text-xs font-semibold text-muted-foreground", "PROOF DESK / KEY INDEX"),
                div("flex items-center gap-3", Kbd({}, "J"), txt("", "Next marginal note")),
                div("flex items-center gap-3", Kbd({}, "Home"), txt("", "First proof sheet")));
}

inline Node* KbdGroupExample() {
  return div("flex flex-wrap items-center gap-3",
                KbdGroup({}, Kbd({}, "Shift"), el(Tag::Span, "", "+"), Kbd({}, "J")),
                txt("text-sm", "Return to the previous note"));
}

inline Node* KbdButton() {
  return Button({.variant = ButtonVariant::Outline}, "Mark proof", Kbd({}, "M"));
}

// inkwell ui button-group.tsx, horizontal (ButtonGroup is the form controls' family; its classes here).
constexpr Str kKbdButtonGroup =
    "flex w-fit items-stretch has-[>[data-slot=button-group]]:gap-2 [&>*]:focus-visible:relative "
    "[&>*]:focus-visible:z-10 has-[select[aria-hidden=true]:last-child]:[&>[data-slot=select-trigger]:last-of-type]:rounded-r-md "
    "[&>[data-slot=select-trigger]:not([class*='w-'])]:w-fit [&>input]:flex-1 [&>*:not(:first-child)]:rounded-l-none "
    "[&>*:not(:first-child)]:border-l-0 [&>*:not(:last-child)]:rounded-r-none";

inline Node* KbdTooltip() {
  return Tooltip({.delay_duration = 0},
                 TooltipTrigger({},
                                Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Show proof shortcut")),
                 TooltipContent({},
                                div("flex items-center gap-2", txt("", "File proof"),
                                       KbdGroup({}, Kbd({}, "Alt"), Kbd({}, "F")))));
}

inline Node* KbdExamples() {
  return div(kExampleList, example("Reading keys", component(KbdDemo)), example("Chord", component(KbdGroupExample)),
                example("Action label", component(KbdButton)), example("Shortcut hint", component(KbdTooltip)));
}

}  // namespace gallery
