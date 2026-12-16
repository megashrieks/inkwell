#pragma once
// Alert: a margin rule marks the notice; title and body share the surface's reading ink.
#include "ui/components/common.h"

namespace iw::ui::components {

enum class AlertVariant : u8 { Default, Destructive, Count };

inline constexpr Str kAlertBase =
    "relative grid w-full items-start grid-cols-[0_1fr] gap-y-1 rounded-none border-0 border-s-4 px-4 py-3 text-sm "
    "has-[>svg]:grid-cols-[1rem_1fr] has-[>svg]:gap-x-2 [&>svg]:size-4 [&>svg]:translate-y-0.5";
inline constexpr Str kAlertVariants[] = {
    "bg-secondary text-secondary-foreground border-s-primary-text [&>svg]:text-primary-text",
    "bg-destructive/10 text-destructive border-s-destructive [&>svg]:text-destructive",
};
constexpr Str kAlertTitle = "col-start-2 min-w-0 line-clamp-1 font-semibold leading-5";
constexpr Str kAlertDescription =
    "col-start-2 min-w-0 grid justify-items-start gap-2 leading-5";
static_assert(IW_COUNT(kAlertVariants) == (u32)AlertVariant::Count);

struct AlertProps {
  AlertVariant variant = AlertVariant::Default;
  Str classes;
};

inline constexpr auto kAlertClasses = class_literals::variants<kAlertBase, kAlertVariants>();
inline constexpr Str alert_classes(AlertVariant v) {
  return kAlertClasses[(u32)v];
}

template<typename... C> Node* Alert(const AlertProps& p, C&&... children) {
  return div(detail::merge(alert_classes(p.variant), p.classes), forward<C>(children)...)
      ->data("slot", "alert")
      ->role("alert");
}

struct AlertPartProps {
  Str classes;
};

template<typename... C> Node* AlertTitle(const AlertPartProps& p, C&&... children) {
  return div(detail::merge(kAlertTitle, p.classes), forward<C>(children)...)->data("slot", "alert-title");
}

template<typename... C> Node* AlertDescription(const AlertPartProps& p, C&&... children) {
  return div(detail::merge(kAlertDescription, p.classes), forward<C>(children)...)->data("slot", "alert-description");
}

}  // namespace iw::ui::components
