#pragma once
// Badge: a compact type label. Filled labels mark a stage, a side rule flags a hold,
// and underlined links open its details. Child icons stay at 12 px.
#include "ui/components/common.h"

namespace iw::ui::components {

enum class BadgeVariant : u8 { Default, Secondary, Destructive, Outline, Ghost, Link, Count };

struct BadgeProps {
  BadgeVariant variant = BadgeVariant::Default;
  Str classes;
  Tag as = Tag::Span;
};

inline constexpr Str kBadgeBase =
    "inline-flex w-fit shrink-0 items-center justify-center gap-1 rounded-none px-2 py-0.5 text-xs "
    "font-semibold whitespace-nowrap outline-none focus-visible:ring-1 focus-visible:ring-ring "
    "aria-invalid:border aria-invalid:border-destructive "
    "[&>svg]:pointer-events-none [&>svg]:size-3";
inline constexpr Str kBadgeVariants[] = {
    "bg-primary text-primary-foreground [a&]:hover:bg-primary/90",
    "border border-border bg-secondary text-secondary-foreground [a&]:hover:bg-secondary/80",
    "bg-destructive-fill text-destructive-foreground [a&]:hover:bg-destructive-fill/90",
    "border border-input bg-transparent text-foreground [a&]:hover:bg-primary/10 [a&]:hover:text-primary-text [a&]:hover:border-primary-text",
    "bg-transparent text-muted-foreground [a&]:hover:bg-accent [a&]:hover:text-foreground",
    "bg-transparent text-primary-text underline-offset-2 [a&]:hover:underline",
};
static_assert(IW_COUNT(kBadgeVariants) == (u32)BadgeVariant::Count);

inline constexpr auto kBadgeClasses = class_literals::variants<kBadgeBase, kBadgeVariants>();
inline constexpr Str badge_classes(BadgeVariant v) {
  return kBadgeClasses[(u32)v];
}

namespace detail {
template<typename... C> Node* badge_element(const BadgeProps& p, C&&... children) {
  static constexpr Str kVariantNames[] = {"default", "secondary", "destructive", "outline", "ghost", "link"};
  return el(p.as, merge(badge_classes(p.variant), p.classes), forward<C>(children)...)
      ->attr("data-slot", "badge")
      ->attr("data-variant", kVariantNames[(u32)p.variant]);
}
}  // namespace detail

template<typename... C> Node* Badge(const BadgeProps& p, C&&... children) {
  return detail::badge_element(p, detail::child_view(forward<C>(children))...);
}

}  // namespace iw::ui::components
