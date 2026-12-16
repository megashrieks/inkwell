#pragma once
// Toggle: a two-state button, a button of type button with
// aria-pressed and data-state on / off. Pressing inks the face with the primary color;
// keyboard focus draws a separate outer rim. Uncontrolled by default, from
// default_pressed; with `pressed` set it is controlled (a press calls on_pressed_change only). Two
// variants (default, outline) and three sizes; icons inside are 16 px unless sized.
//
//   Toggle({.variant = ToggleVariant::Outline, .label = "Toggle italic"}, icon("", icons::Italic))
#include "ui/components/common.h"
#include "ui/overlay.h"

namespace iw::ui::components {

enum class ToggleVariant : u8 { Default, Outline, Count };
enum class ToggleSize : u8 { Default, Sm, Lg, Count };

inline constexpr Str kToggleBase =
    "inline-flex items-center justify-center whitespace-nowrap gap-1.5 rounded-none text-sm font-semibold "
    "outline-none cursor-pointer hover:bg-accent hover:text-foreground data-[state=on]:bg-primary "
    "data-[state=on]:text-primary-foreground data-[state=on]:border-primary "
    "data-[state=on]:hover:bg-primary/90 data-[state=on]:hover:text-primary-foreground "
    "focus-visible:ring-1 focus-visible:ring-ring "
    "aria-invalid:border-destructive aria-invalid:ring-1 aria-invalid:ring-destructive "
    "disabled:pointer-events-none disabled:opacity-50 [&_svg]:shrink-0 [&_svg]:pointer-events-none "
    "[&_svg:not([class*='size-'])]:size-4";
inline constexpr Str kToggleVariants[] = {
    "bg-transparent text-foreground",
    "border border-input bg-background text-foreground",
};
inline constexpr Str kToggleSizes[] = {
    "h-8 min-w-8 px-3 gap-2",
    "h-7 min-w-7 px-2.5 gap-1.5 text-xs",
    "h-9 min-w-9 px-3.5 gap-2",
};
static_assert(IW_COUNT(kToggleVariants) == (u32)ToggleVariant::Count && IW_COUNT(kToggleSizes) == (u32)ToggleSize::Count);

// The complete class string for this variant and size.
inline constexpr auto kToggleClasses = class_literals::variants<kToggleBase, kToggleVariants, kToggleSizes>();
inline constexpr Str toggle_classes(ToggleVariant v, ToggleSize s) {
  return kToggleClasses[(u32)v][(u32)s];
}

struct ToggleProps {
  overlay::Controlled<bool> pressed;  // set: controlled
  bool default_pressed = false;       // uncontrolled: the state at mount
  bool disabled = false;
  bool invalid = false;  // aria-invalid
  ToggleVariant variant = ToggleVariant::Default;
  ToggleSize size = ToggleSize::Default;
  Str label;  // aria-label
  Str classes;
  Fn<void(bool pressed)> on_pressed_change;
};

namespace detail {

// the default Toggle press: from the current state, so two presses before a render toggle twice.
inline void toggle_press(overlay::ControllableSetter<bool> set) {
  overlay::ControllableSlot<bool>* slot = set.slot.ptr();
  if (!slot) return;
  set(!(slot->prop.set ? slot->prop.value : set.own.get()));
}

inline Node* ToggleRoot(const ToggleProps& p) {
  overlay::Controllable<bool> pressed = overlay::use_controllable_state(p.pressed, p.default_pressed, p.on_pressed_change);
  overlay::ControllableSetter<bool> set = pressed.set;
  Node* n = el(Tag::Button, merge(toggle_classes(p.variant, p.size), p.classes), children())
                ->attr("type", "button")
                ->aria("pressed", pressed.value ? Str("true") : Str("false"))
                ->data("state", pressed.value ? Str("on") : Str("off"))
                ->data("slot", "toggle")
                ->on_click([set] { toggle_press(set); });
  if (p.disabled) n->data("disabled", "")->disabled();
  if (p.invalid) n->aria("invalid", "true");
  if (p.label.len()) n->aria("label", p.label);
  return n;
}

}  // namespace detail

// <Toggle>: the children are its icon and label.
template<typename... C> Node* Toggle(const ToggleProps& p, C&&... children) {
  return component(detail::ToggleRoot, p, forward<C>(children)...);
}

}  // namespace iw::ui::components
