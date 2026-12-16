#pragma once
// Empty: centered reading column with a compact media stamp above the title
// and a separate group for actions. The surrounding surface supplies the title ink.
#include "ui/components/common.h"

namespace iw::ui::components {

enum class EmptyMediaVariant : u8 { Default, Icon, Count };

constexpr Str kEmpty =
    "flex flex-1 min-w-0 flex-col justify-center items-center gap-5 rounded-none px-5 py-7 text-center md:px-8 md:py-10";
constexpr Str kEmptyHeader = "flex w-full max-w-[28rem] min-w-0 flex-col items-center gap-1.5";
inline constexpr Str kEmptyMediaBase =
    "flex shrink-0 items-center justify-center mb-1 [&_svg]:shrink-0 [&_svg]:pointer-events-none";
inline constexpr Str kEmptyMediaVariants[] = {
    "",
    "size-10 rounded-none border border-border bg-secondary text-secondary-foreground [&_svg:not([class*='size-'])]:size-5",
};
constexpr Str kEmptyTitle = "text-xl font-semibold text-balance";
constexpr Str kEmptyDescription =
    "text-sm leading-6 text-muted-foreground text-pretty [&>a]:underline [&>a]:underline-offset-2 [&>a:hover]:text-foreground";
constexpr Str kEmptyContent = "flex w-full min-w-0 max-w-[28rem] flex-col items-center gap-3 text-sm";
static_assert(IW_COUNT(kEmptyMediaVariants) == (u32)EmptyMediaVariant::Count);

inline constexpr auto kEmptyMediaClasses = class_literals::variants<kEmptyMediaBase, kEmptyMediaVariants>();
inline constexpr Str empty_media_classes(EmptyMediaVariant v) {
  return kEmptyMediaClasses[(u32)v];
}

struct EmptyPartProps {
  Str classes;
};

template<typename... C> Node* Empty(const EmptyPartProps& p, C&&... children) {
  return div(detail::merge(kEmpty, p.classes), forward<C>(children)...)->data("slot", "empty");
}

template<typename... C> Node* EmptyHeader(const EmptyPartProps& p, C&&... children) {
  return div(detail::merge(kEmptyHeader, p.classes), forward<C>(children)...)->data("slot", "empty-header");
}

struct EmptyMediaProps {
  EmptyMediaVariant variant = EmptyMediaVariant::Default;
  Str classes;
};

template<typename... C> Node* EmptyMedia(const EmptyMediaProps& p, C&&... children) {
  static constexpr Str kVariantNames[] = {"default", "icon"};
  return div(detail::merge(empty_media_classes(p.variant), p.classes), forward<C>(children)...)
      ->data("slot", "empty-icon")
      ->data("variant", kVariantNames[(u32)p.variant]);
}

template<typename... C> Node* EmptyTitle(const EmptyPartProps& p, C&&... children) {
  return div(detail::merge(kEmptyTitle, p.classes), forward<C>(children)...)->data("slot", "empty-title");
}

template<typename... C> Node* EmptyDescription(const EmptyPartProps& p, C&&... children) {
  return div(detail::merge(kEmptyDescription, p.classes), forward<C>(children)...)->data("slot", "empty-description");
}

template<typename... C> Node* EmptyContent(const EmptyPartProps& p, C&&... children) {
  return div(detail::merge(kEmptyContent, p.classes), forward<C>(children)...)->data("slot", "empty-content");
}

}  // namespace iw::ui::components
