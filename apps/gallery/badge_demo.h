#pragma once
// Badges and separators (inkwell ui badge-demo and separator-demo).
#include "section.h"

namespace gallery {

inline Node* BadgeDemo() {
  return div("flex w-full flex-col items-start gap-2",
                div("flex w-full flex-wrap gap-2", Badge({}, "Badge"),
                       Badge({.variant = BadgeVariant::Secondary}, "Secondary"),
                       Badge({.variant = BadgeVariant::Destructive}, "Destructive"),
                       Badge({.variant = BadgeVariant::Outline}, "Outline"),
                       Badge({.variant = BadgeVariant::Ghost}, "Ghost"),
                       Badge({.variant = BadgeVariant::Link, .as = Tag::A}, "Open link", icon("", icons::ArrowUpRight))
                           ->attr("href", "#link")),
                el(Tag::H3, "mt-2 text-sm font-semibold", "Edition ledger"),
                el(Tag::P, "text-sm text-muted-foreground", "A side rule marks the item waiting for a correction."),
                div("flex w-full flex-wrap gap-2",
                       Badge({}, "First edition"),
                       Badge({.variant = BadgeVariant::Secondary}, icon("", icons::BadgeCheck), "Proof read"),
                       Badge({.variant = BadgeVariant::Destructive}, "Plate on hold"),
                       Badge({.variant = BadgeVariant::Outline, .classes = "font-mono tabular-nums"}, "12 sheets")));
}

inline Node* SeparatorDemo() {
  return div("w-64",
                el(Tag::H4, "font-medium", "Bindery ticket"),
                el(Tag::P, "text-sm text-muted-foreground", "Leave the fold untrimmed."),
                Separator({.decorative = false, .classes = "my-3"}),
                div("flex h-5 items-center gap-3 text-sm", txt("", "Folio 12"),
                       Separator({.orientation = Orientation::Vertical}),
                       txt("", "Eight leaves")));
}

}  // namespace gallery
