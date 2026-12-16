#pragma once
// Callout: a single-element dashed-border note box with a 2px colored dashed start accent and two-tone filled icon.
// Variants cover Info (blue), Warning (amber), Tip (emerald), and Danger/Error (red).
#include "ui/components/common.h"
#include "ui/icons.h"

namespace iw::ui::components {

enum class CalloutVariant : u8 { Info, Warning, Tip, Danger, Count };

inline constexpr Str kCalloutBase =
    "flex w-full items-start gap-3 rounded-none border border-s-2 border-dashed border-border "
    "bg-card p-4 text-sm text-card-foreground shadow-sm";
inline constexpr Str kCalloutVariants[] = {
    "border-s-[#3B82F6]",
    "border-s-[#F59E0B]",
    "border-s-[#10B981]",
    "border-s-destructive",
};
inline constexpr Str kCalloutIconBase = "mt-0.5 size-5 shrink-0";
inline constexpr Str kCalloutIconVariants[] = {
    "text-card fill-[#3B82F6]",
    "text-card fill-[#F59E0B]",
    "text-card fill-[#10B981]",
    "text-card fill-destructive",
};
inline constexpr Str kCalloutCustomIconVariants[] = {
    "text-[#3B82F6]",
    "text-[#F59E0B]",
    "text-[#10B981]",
    "text-destructive",
};
constexpr Str kCalloutTitle = "mb-1 font-semibold leading-5 text-card-foreground";
constexpr Str kCalloutContent = "leading-5 text-muted-foreground";
inline constexpr Str kCalloutVariantNames[] = {"info", "warning", "tip", "danger"};
inline constexpr IconId kCalloutDefaultIcons[] = {
    icons::Info,
    icons::TriangleAlert,
    icons::Lightbulb,
    icons::CircleX,
};
static_assert(IW_COUNT(kCalloutVariants) == (u32)CalloutVariant::Count);
static_assert(IW_COUNT(kCalloutIconVariants) == (u32)CalloutVariant::Count);
static_assert(IW_COUNT(kCalloutCustomIconVariants) == (u32)CalloutVariant::Count);
static_assert(IW_COUNT(kCalloutVariantNames) == (u32)CalloutVariant::Count);
static_assert(IW_COUNT(kCalloutDefaultIcons) == (u32)CalloutVariant::Count);

struct CalloutProps {
  CalloutVariant variant = CalloutVariant::Info;
  Str title;                  // optional heading rendered above the body
  IconId icon = icons::None;  // None picks the variant's default filled icon
  Str classes;                // merged onto the callout frame
};

inline constexpr auto kCalloutClasses = class_literals::variants<kCalloutBase, kCalloutVariants>();
inline constexpr Str callout_classes(CalloutVariant v) {
  return kCalloutClasses[(u32)v < (u32)CalloutVariant::Count ? (u32)v : 0u];
}

inline constexpr auto kCalloutIconClasses = class_literals::variants<kCalloutIconBase, kCalloutIconVariants>();
inline constexpr Str callout_icon_classes(CalloutVariant v) {
  return kCalloutIconClasses[(u32)v < (u32)CalloutVariant::Count ? (u32)v : 0u];
}

namespace detail {
inline constexpr auto kCalloutCustomIconClasses = class_literals::variants<kCalloutIconBase, kCalloutCustomIconVariants>();
inline constexpr Str callout_custom_icon_classes(CalloutVariant v) {
  return kCalloutCustomIconClasses[(u32)v < (u32)CalloutVariant::Count ? (u32)v : 0u];
}
}  // namespace detail

inline constexpr IconId callout_default_icon(CalloutVariant v) {
  return (u32)v < IW_COUNT(kCalloutDefaultIcons) ? kCalloutDefaultIcons[(u32)v] : icons::Info;
}

inline constexpr Str callout_variant_name(CalloutVariant v) {
  return (u32)v < IW_COUNT(kCalloutVariantNames) ? kCalloutVariantNames[(u32)v] : Str("info");
}

template<typename... C> Node* Callout(const CalloutProps& p, C&&... children) {
  bool custom_icon = p.icon != icons::None;
  IconId glyph = custom_icon ? p.icon : callout_default_icon(p.variant);
  Str icon_cls = custom_icon ? detail::callout_custom_icon_classes(p.variant) : callout_icon_classes(p.variant);
  Node* heading = p.title.len() ? el(Tag::P, kCalloutTitle, p.title)->data("slot", "callout-title") : nullptr;
  Node* content = div(kCalloutContent, forward<C>(children)...)->data("slot", "callout-content");
  return div(detail::merge(callout_classes(p.variant), p.classes),
                icon(icon_cls, glyph)->data("slot", "callout-icon"),
                div("min-w-0 flex-1", heading, content))
      ->data("slot", "callout")
      ->data("variant", callout_variant_name(p.variant))
      ->role("note");
}

}  // namespace iw::ui::components
