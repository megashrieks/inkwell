#pragma once
// Label and square icon buttons share four heights; an explicit icon size wins.
#include "ui/components/common.h"

namespace iw::ui::components {

enum class ButtonVariant : u8 { Default, Destructive, Outline, Secondary, Ghost, Link, Count };
enum class ButtonSize : u8 { Default, Xs, Sm, Lg, Icon, IconXs, IconSm, IconLg, Count };

struct ButtonProps {
  ButtonVariant variant = ButtonVariant::Default;
  ButtonSize size = ButtonSize::Default;
  Str classes;  // merged last (cn)
  bool disabled = false;
  Fn<void()> on_click;
  Tag as = Tag::Button;  // e.g. Tag::A with href: a styled link, not a link inside a button
};

inline constexpr Str kButtonBase =
    "inline-flex shrink-0 items-center justify-center gap-2 rounded-none text-sm font-semibold whitespace-nowrap "
    "outline-none select-none cursor-pointer focus-visible:ring-1 focus-visible:ring-ring "
    "disabled:pointer-events-none disabled:cursor-not-allowed "
    "aria-invalid:border-destructive aria-invalid:ring-destructive [&_svg]:pointer-events-none [&_svg]:shrink-0 "
    "[&_svg:not([class*='size-'])]:size-4";
inline constexpr Str kButtonVariants[] = {
    "bg-primary text-primary-foreground hover:bg-primary/90 active:bg-primary/80 disabled:bg-muted disabled:text-muted-foreground",
    "bg-destructive-fill text-destructive-foreground hover:bg-destructive-fill/90 active:bg-destructive-fill/80 disabled:bg-muted disabled:text-muted-foreground",
    "border border-input bg-background text-foreground hover:bg-primary/10 hover:text-primary-text hover:border-primary-text active:bg-primary/15 disabled:bg-muted disabled:text-muted-foreground disabled:border-border",
    "bg-secondary text-secondary-foreground hover:bg-secondary/80 active:bg-secondary/70 disabled:bg-muted disabled:text-muted-foreground",
    "bg-transparent text-foreground hover:bg-primary/10 hover:text-primary-text active:bg-primary/15 disabled:text-muted-foreground",
    "bg-transparent text-primary-text font-normal hover:underline p-0! h-auto! disabled:text-muted-foreground disabled:no-underline",
};
inline constexpr Str kButtonSizes[] = {
    "h-8 px-4 py-1",
    "h-6 px-2 gap-1 text-xs [&_svg:not([class*='size-'])]:size-3",
    "h-7 px-3 text-xs",
    "h-9 px-5",
    "size-8",
    "size-6 [&_svg:not([class*='size-'])]:size-3",
    "size-7",
    "size-9",
};
static_assert(IW_COUNT(kButtonVariants) == (u32)ButtonVariant::Count && IW_COUNT(kButtonSizes) == (u32)ButtonSize::Count);

// One lookup, including the first render.
inline constexpr auto kButtonClasses = class_literals::variants<kButtonBase, kButtonVariants, kButtonSizes>();
inline constexpr Str button_classes(ButtonVariant v, ButtonSize s) {
  return kButtonClasses[(u32)v][(u32)s];
}

namespace detail {
inline constexpr Str kButtonSizeNames[] = {"default", "xs", "sm", "lg", "icon", "icon-xs", "icon-sm", "icon-lg"};
template<typename... C> Node* button_element(const ButtonProps& p, Str base, Str size, C&&... children) {
  static constexpr Str kVariantNames[] = {"default", "destructive", "outline", "secondary", "ghost", "link"};
  Node* n = el(p.as, merge(base, p.classes), forward<C>(children)...)
                ->attr("data-slot", "button")
                ->attr("data-variant", kVariantNames[(u32)p.variant])
                ->attr("data-size", size);
  if (p.disabled) n->disabled();
  if (p.on_click) n->on_click(p.on_click);
  return n;
}
}  // namespace detail

// <Button>: the children are its label and icons.
template<typename... C> Node* Button(const ButtonProps& p, C&&... children) {
  return detail::button_element(p, button_classes(p.variant, p.size), detail::kButtonSizeNames[(u32)p.size],
                                detail::child_view(forward<C>(children))...);
}

}  // namespace iw::ui::components
