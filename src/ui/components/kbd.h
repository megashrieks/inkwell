#pragma once
// Each key has a monospaced legend, a thin rim and a heavier lower lip.
// Chords leave space between caps; in tooltip content the rim and legend invert.
//
//   KbdGroup({}, Kbd({}, "Ctrl"), el(Tag::Span, "", "+"), Kbd({}, "B"))
#include "ui/components/common.h"

namespace iw::ui::components {

constexpr Str kKbd =
    "pointer-events-none inline-flex h-6 w-fit min-w-6 items-center justify-center gap-1 rounded-none "
    "border border-b-2 border-input dark:border-muted-foreground/40 bg-muted px-1.5 font-mono text-xs font-semibold "
    "text-foreground select-none [&_svg:not([class*='size-'])]:size-3 "
    "[[data-slot=tooltip-content]_&]:h-5 [[data-slot=tooltip-content]_&]:min-w-5 "
    "[[data-slot=tooltip-content]_&]:px-1 [[data-slot=tooltip-content]_&]:text-[11px] "
    "[[data-slot=tooltip-content]_&]:border-background [[data-slot=tooltip-content]_&]:bg-foreground "
    "[[data-slot=tooltip-content]_&]:text-background";
constexpr Str kKbdGroup = "inline-flex items-center gap-1.5 [[data-slot=tooltip-content]_&]:gap-1";

struct KbdPartProps {
  Str classes;
};

// Each takes extra classes (merged last) and its children (the key's text, icons).
template<typename... C> Node* Kbd(const KbdPartProps& p, C&&... children) {
  return el(Tag::Kbd, detail::merge(kKbd, p.classes), forward<C>(children)...)->data("slot", "kbd");
}
template<typename... C> Node* KbdGroup(const KbdPartProps& p, C&&... children) {
  return el(Tag::Kbd, detail::merge(kKbdGroup, p.classes), forward<C>(children)...)->data("slot", "kbd-group");
}

}  // namespace iw::ui::components
