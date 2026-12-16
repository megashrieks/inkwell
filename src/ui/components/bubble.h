#pragma once
// Bubble: a message surface with variants, alignment, optional reactions,
// and grouped consecutive bubbles.
#include "ui/components/common.h"

namespace iw::ui::components {

enum class BubbleVariant : u8 { Default, Secondary, Muted, Tinted, Outline, Ghost, Destructive, Count };
enum class BubbleAlign : u8 { Start, End, Count };
enum class BubbleReactionsSide : u8 { Top, Bottom, Count };

struct BubbleProps {
  BubbleVariant variant = BubbleVariant::Default;
  BubbleAlign align = BubbleAlign::Start;
  Str classes;
};

struct BubbleReactionsProps {
  BubbleAlign align = BubbleAlign::End;
  BubbleReactionsSide side = BubbleReactionsSide::Bottom;
  Str classes;
};

constexpr Str kBubbleGroup = "flex min-w-0 flex-col gap-2";
inline constexpr Str kBubbleBase =
    "group/bubble relative flex w-fit max-w-[80%] min-w-0 select-text flex-col gap-1 group-data-[align=end]/message:self-end "
    "data-[align=end]:self-end data-[variant=ghost]:max-w-full";
inline constexpr Str kBubbleVariants[] = {
    "*:data-[slot=bubble-content]:bg-primary *:data-[slot=bubble-content]:text-primary-foreground "
    "[&>[data-slot=bubble-content]:is(button,a):hover]:bg-primary/80",
    "*:data-[slot=bubble-content]:bg-secondary *:data-[slot=bubble-content]:text-secondary-foreground "
    "[&>[data-slot=bubble-content]:is(button,a):hover]:bg-[color-mix(in_oklch,var(--secondary),var(--foreground)_5%)]",
    "*:data-[slot=bubble-content]:bg-muted [&>[data-slot=bubble-content]:is(button,a):hover]:bg-[color-mix(in_oklch,var(--muted),var(--foreground)_5%)]",
    "*:data-[slot=bubble-content]:bg-[oklch(from_var(--primary)_0.93_calc(c*0.4)_h)] "
    "*:data-[slot=bubble-content]:text-foreground dark:*:data-[slot=bubble-content]:bg-[oklch(from_var(--primary)_0.3_calc(c*0.4)_h)] "
    "[&>[data-slot=bubble-content]:is(button,a):hover]:bg-[oklch(from_var(--primary)_0.88_calc(c*0.5)_h)] "
    "dark:[&>[data-slot=bubble-content]:is(button,a):hover]:bg-[oklch(from_var(--primary)_0.35_calc(c*0.5)_h)]",
    "*:data-[slot=bubble-content]:border-border *:data-[slot=bubble-content]:bg-background "
    "[&>[data-slot=bubble-content]:is(button,a):hover]:bg-muted [&>[data-slot=bubble-content]:is(button,a):hover]:text-foreground "
    "dark:[&>[data-slot=bubble-content]:is(button,a):hover]:bg-input/30",
    "border-none *:data-[slot=bubble-content]:rounded-none *:data-[slot=bubble-content]:bg-transparent "
    "*:data-[slot=bubble-content]:p-0 [&>[data-slot=bubble-content]:is(button,a):hover]:bg-muted "
    "[&>[data-slot=bubble-content]:is(button,a):hover]:text-foreground dark:[&>[data-slot=bubble-content]:is(button,a):hover]:bg-muted/50",
    "*:data-[slot=bubble-content]:bg-destructive/10 *:data-[slot=bubble-content]:text-destructive "
    "dark:*:data-[slot=bubble-content]:bg-destructive/20 "
    "[&>[data-slot=bubble-content]:is(button,a):hover]:bg-destructive/20 "
    "dark:[&>[data-slot=bubble-content]:is(button,a):hover]:bg-destructive/30",
};
static_assert(IW_COUNT(kBubbleVariants) == (u32)BubbleVariant::Count);

constexpr Str kBubbleContent =
    "w-fit max-w-full min-w-0 overflow-hidden rounded-md border border-transparent px-3 py-2 text-sm leading-relaxed "
    "wrap-break-word group-data-[align=end]/bubble:self-end [button]:text-start [button,a]:transition-colors "
    "[button,a]:outline-none [button,a]:focus-visible:border-ring [button,a]:focus-visible:ring-1 "
    "[button,a]:focus-visible:ring-ring";

inline constexpr Str kBubbleReactionsBase =
    "absolute z-10 flex w-fit shrink-0 items-center justify-center gap-1 rounded-full bg-muted px-1.5 py-0.5 text-sm "
    "ring-3 ring-card has-[button]:p-0 [&_button]:select-none [&_a]:select-none";
inline constexpr Str kBubbleReactionsSide[] = {"top-0 -translate-y-3/4", "bottom-0 translate-y-3/4"};
inline constexpr Str kBubbleReactionsAlign[] = {"left-3", "right-3"};
constexpr Str kBubbleVariantNames[] = {"default", "secondary", "muted", "tinted", "outline", "ghost", "destructive"};
constexpr Str kBubbleAlignNames[] = {"start", "end"};
static_assert(IW_COUNT(kBubbleReactionsSide) == (u32)BubbleReactionsSide::Count);
static_assert(IW_COUNT(kBubbleReactionsAlign) == (u32)BubbleAlign::Count && IW_COUNT(kBubbleAlignNames) == (u32)BubbleAlign::Count);

inline constexpr auto kBubbleClasses = class_literals::variants<kBubbleBase, kBubbleVariants>();
inline constexpr Str bubble_classes(BubbleVariant v) {
  return kBubbleClasses[(u32)v];
}

struct BubblePartProps {
  Str classes;
};

template<typename... C> Node* BubbleGroup(const BubblePartProps& p, C&&... children) {
  return div(detail::merge(kBubbleGroup, p.classes), forward<C>(children)...)->data("slot", "bubble-group");
}

template<typename... C> Node* Bubble(const BubbleProps& p, C&&... children) {
  return div(detail::merge(bubble_classes(p.variant), p.classes), forward<C>(children)...)
      ->data("slot", "bubble")
      ->data("variant", kBubbleVariantNames[(u32)p.variant])
      ->data("align", kBubbleAlignNames[(u32)p.align]);
}

template<typename... C> Node* BubbleContentAs(Tag tag, const BubblePartProps& p, C&&... children) {
  return el(tag, detail::merge(kBubbleContent, p.classes), forward<C>(children)...)->data("slot", "bubble-content");
}

template<typename... C> Node* BubbleContent(const BubblePartProps& p, C&&... children) {
  return BubbleContentAs(Tag::Div, p, forward<C>(children)...);
}

inline constexpr auto kBubbleReactionClasses =
    class_literals::variants<kBubbleReactionsBase, kBubbleReactionsSide, kBubbleReactionsAlign>();

template<typename... C> Node* BubbleReactions(const BubbleReactionsProps& p, C&&... children) {
  Str base = kBubbleReactionClasses[(u32)p.side][(u32)p.align];
  return div(detail::merge(base, p.classes), forward<C>(children)...)
      ->data("slot", "bubble-reactions")
      ->data("side", p.side == BubbleReactionsSide::Top ? Str("top") : Str("bottom"))
      ->data("align", p.align == BubbleAlign::Start ? Str("start") : Str("end"));
}

}  // namespace iw::ui::components
