#pragma once
// Marker: inline notes and separators in conversation timelines.
#include "ui/components/common.h"

namespace iw::ui::components {

enum class MarkerVariant : u8 { Default, Separator, Border, Count };

struct MarkerProps {
  MarkerVariant variant = MarkerVariant::Default;
  Str classes;
};

inline constexpr Str kMarkerBase =
    "group/marker relative flex min-h-4 w-full items-center gap-2 text-start text-sm text-muted-foreground "
    "[&_svg:not([class*='size-'])]:size-4 [a]:underline [a]:underline-offset-3 [a]:hover:text-foreground";
inline constexpr Str kMarkerVariants[] = {
    "",
    "before:mr-1 before:h-px before:min-w-0 before:flex-1 before:bg-border after:ml-1 after:h-px after:min-w-0 after:flex-1 "
    "after:bg-border",
    "border-b border-border pb-2",
};
static_assert(IW_COUNT(kMarkerVariants) == (u32)MarkerVariant::Count);
constexpr Str kMarkerVariantNames[] = {"default", "separator", "border"};
constexpr Str kMarkerIcon =
    "size-4 shrink-0 [&_svg:not([class*='size-'])]:size-4";
constexpr Str kMarkerContent =
    "min-w-0 wrap-break-word group-data-[variant=separator]/marker:flex-none "
    "group-data-[variant=separator]/marker:text-center *:[a]:underline *:[a]:underline-offset-3 *:[a]:hover:text-foreground";

inline constexpr auto kMarkerClasses = class_literals::variants<kMarkerBase, kMarkerVariants>();
inline constexpr Str marker_classes(MarkerVariant v) {
  return kMarkerClasses[(u32)v];
}

template<typename... C> Node* MarkerAs(Tag tag, const MarkerProps& p, C&&... children) {
  return el(tag, detail::merge(marker_classes(p.variant), p.classes), forward<C>(children)...)
      ->data("slot", "marker")
      ->data("variant", kMarkerVariantNames[(u32)p.variant]);
}

template<typename... C> Node* Marker(const MarkerProps& p, C&&... children) {
  return MarkerAs(Tag::Div, p, forward<C>(children)...);
}

struct MarkerPartProps {
  Str classes;
};

template<typename... C> Node* MarkerIcon(const MarkerPartProps& p, C&&... children) {
  return el(Tag::Span, detail::merge(kMarkerIcon, p.classes), forward<C>(children)...)->data("slot", "marker-icon")->aria("hidden", "true");
}

template<typename... C> Node* MarkerContent(const MarkerPartProps& p, C&&... children) {
  return el(Tag::Span, detail::merge(kMarkerContent, p.classes), forward<C>(children)...)->data("slot", "marker-content");
}

}  // namespace iw::ui::components
