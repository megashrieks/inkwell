#pragma once
// Button Group: grouped controls in horizontal or vertical direction,
// plus helper text and separators.
#include "ui/components/button.h"
#include "ui/components/layout.h"

namespace iw::ui::components {

inline constexpr Str kButtonGroup =
    "flex w-fit items-stretch has-[>[data-slot=button-group]]:gap-2 [&>*]:focus-visible:relative "
    "[&>*]:focus-visible:z-10 has-[select[aria-hidden=true]:last-child]:[&>[data-slot=select-trigger]:last-of-type]:rounded-none "
    "[&>[data-slot=select-trigger]:not([class*='w-'])]:w-fit [&>input]:flex-1";
inline constexpr Str kButtonGroupOrientations[] = {
    "[&>*:not(:first-child)]:rounded-s-none [&>*:not(:first-child)]:border-s-0 [&>*:not(:last-child)]:rounded-e-none",
    "flex-col [&>*:not(:first-child)]:rounded-t-none [&>*:not(:first-child)]:border-t-0 "
    "[&>*:not(:last-child)]:rounded-b-none",
};
constexpr Str kButtonGroupText =
    "flex items-center gap-2 rounded-none border border-border bg-muted px-3 text-sm font-medium "
    "[&_svg]:pointer-events-none [&_svg:not([class*='size-'])]:size-4";
constexpr Str kButtonGroupSeparator =
    "relative m-0! self-stretch bg-border data-[orientation=vertical]:h-auto";
static_assert(IW_COUNT(kButtonGroupOrientations) == 2);  // horizontal (Unset too), vertical

struct ButtonGroupProps {
  Orientation orientation = Orientation::Horizontal;
  Str classes;
};

inline Str button_group_orientation(Orientation o) {
  return o == Orientation::Vertical ? Str("vertical") : Str("horizontal");
}

inline constexpr auto kButtonGroupClasses = class_literals::variants<kButtonGroup, kButtonGroupOrientations>();
inline constexpr Str button_group_classes(Orientation o) {
  return kButtonGroupClasses[o == Orientation::Vertical];
}

template<typename... C> Node* ButtonGroup(const ButtonGroupProps& p, C&&... children) {
  return div(detail::merge(button_group_classes(p.orientation), p.classes), forward<C>(children)...)
      ->role("group")
      ->data("slot", "button-group")
      ->data("orientation", button_group_orientation(p.orientation));
}

struct ButtonGroupPartProps {
  Str classes;
};

template<typename... C> Node* ButtonGroupText(const ButtonGroupPartProps& p, C&&... children) {
  return div(detail::merge(kButtonGroupText, p.classes), forward<C>(children)...);
}

struct ButtonGroupSeparatorProps {
  Orientation orientation = Orientation::Vertical;  // Unset: vertical
  Str classes;
};

inline Node* ButtonGroupSeparator(const ButtonGroupSeparatorProps& p = {}) {
  Orientation o = p.orientation == Orientation::Horizontal ? Orientation::Horizontal : Orientation::Vertical;
  return Separator({.orientation = o, .classes = detail::merge(kButtonGroupSeparator, p.classes)})
      ->data("slot", "button-group-separator");
}

}  // namespace iw::ui::components
