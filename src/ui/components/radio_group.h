#pragma once
// Radio Group: one checked value among radio
// buttons. The group is a roving focus group (ui/components/roving_focus.h): one Tab stop, arrow keys
// move between the radios and check the one they reach (the reference), Enter does nothing (WAI-ARIA: Space
// checks). A radio is a button of type button, role radio, aria-checked and data-state; pressing the
// checked one changes nothing. the default root attributes: role radiogroup, aria-required,
// aria-orientation, data-disabled, dir.
//
//   RadioGroup({.default_value = "comfortable"},
//              div("flex items-center gap-3", RadioGroupItem({.value = "default", .id = "r1"}),
//                     Label({.for_id = "r1"}, "Default")),
//              div("flex items-center gap-3", RadioGroupItem({.value = "comfortable", .id = "r2"}),
//                     Label({.for_id = "r2"}, "Comfortable")));
#include "ui/components/roving_focus.h"
#include "ui/icons.h"
#include "ui/overlay.h"

namespace iw::ui::components {

constexpr Str kRadioGroup = "grid gap-2";
constexpr Str kRadioGroupItem =
    "inline-flex size-4 shrink-0 items-center justify-center rounded-full border "
    "bg-background outline-none focus-visible:ring-1 focus-visible:ring-ring "
    "aria-invalid:border-destructive disabled:cursor-not-allowed disabled:opacity-50";
constexpr Str kRadioGroupIndicator = "flex size-2";
constexpr Str kRadioGroupIndicatorIcon = "size-full fill-primary";

struct RadioGroupProps {
  Str default_value;  // uncontrolled: the value checked at mount (empty: none)
  // Controlled when set: the checked value; presses call on_value_change only.
  overlay::Controlled<Str> value;
  bool disabled = false;
  bool required = false;                         // aria-required
  Orientation orientation = Orientation::Unset;  // the arrows that move (Unset: all four)
  bool loop = true;
  bool rtl = false;  // dir="rtl": left and right swap
  Str classes;
  Str label;  // accessible name for the group itself
  Fn<void(Str value)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
  void own() { value.own(); }  // component calls it: copies a String value (overlay::Controlled)
};

struct RadioGroupItemProps {
  Str value;  // unique within its group
  Str id;
  bool disabled = false;
  bool invalid = false;  // aria-invalid
  Str label;             // aria-label (when no Label names it)
  Str classes;
  bool operator==(const RadioGroupItemProps& o) const {
    return detail::same_view(value, o.value) && detail::same_view(id, o.id) && disabled == o.disabled &&
           invalid == o.invalid && detail::same_view(label, o.label) && detail::same_view(classes, o.classes);
  }
};

namespace detail {

// What a radio group gives its radios (trivially copyable).
struct RadioGroupContext {
  Str value;  // the checked value (this render's)
  overlay::ControllableSetter<Str> set;
  RovingCurrent current;
  Orientation orientation = Orientation::Unset;
  bool disabled = false;
  bool operator==(const RadioGroupContext& o) const {
    return value == o.value && set.own.index == o.set.own.index && set.own.gen == o.set.own.gen &&
           orientation == o.orientation && disabled == o.disabled;
  }
};
inline const Context<RadioGroupContext> kRadioGroupContext{};

struct RadioPress {
  RadioGroupContext group;
  Str value;
};

// <RadioGroup>: its children hold the RadioGroupItem components (with their labels).
inline Node* RadioGroup(const RadioGroupProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.value, p.on_value_change || p.disabled,
                                    "RadioGroup: .value with no on_value_change drops every change; "
                                    "use .default_value for a starting value");
#endif
  overlay::Controllable<Str> value = overlay::use_controllable_state(p.value, p.default_value, p.on_value_change);
  detail::RovingCurrent current = use_ref(detail::RovingState{});
  detail::RadioGroupContext c;
  c.value = value.value;
  c.set = value.set;
  c.current = current;
  c.orientation = p.orientation;
  c.disabled = p.disabled;
  Node* n = div(detail::merge(kRadioGroup, p.classes), children())->role("radiogroup")->data("slot", "radio-group");
  if (p.required) n->aria("required", "true");
  if (p.label.len()) n->aria("label", p.label);
  if (p.orientation != Orientation::Unset) n->aria("orientation", orientation_name(p.orientation));
  if (p.disabled) n->data("disabled", "");
  if (p.rtl) n->attr("dir", "rtl");
  roving_group(n,
               {.group_slot = "radio-group",
                .item_slot = "radio-group-item",
                .active_state = "checked",
                .orientation = p.orientation,
                .loop = p.loop,
                .rtl = p.rtl,
                .click_on_arrow = true},
               current, p.disabled);
  return provide(detail::kRadioGroupContext, c, n);
}

// <RadioGroupItem value=...>: a medallion with a centered dot when checked.
inline Node* RadioGroupItem(const RadioGroupItemProps& p) {
  const detail::RadioGroupContext& g = use_context(detail::kRadioGroupContext);
  Ref<Element*> self = use_ref<Element*>(nullptr);
  bool checked = p.value.len() && g.value == p.value;
  bool disabled = g.disabled || p.disabled;
  Str state = checked ? Str("checked") : Str("unchecked");
  // the default Indicator: present while checked.
  Node* indicator = nullptr;
  if (checked) {
    indicator = el(Tag::Span, kRadioGroupIndicator, icon(kRadioGroupIndicatorIcon, icons::Circle))
                    ->data("slot", "radio-group-indicator")
                    ->data("state", state);
    if (disabled) indicator->data("disabled", "");
  }
  static constexpr Str idle = class_literals::join([] { return class_literals::parts(kRadioGroupItem, "border-input"); });
  static constexpr Str selected = class_literals::join([] { return class_literals::parts(kRadioGroupItem, "border-primary"); });
  Str value = str(p.value);
  Node* n = el(Tag::Button, detail::merge(checked ? selected : idle, p.classes), indicator)
                ->attr("type", "button")
                ->role("radio")
                ->aria("checked", checked ? Str("true") : Str("false"))
                ->data("state", state)
                ->data("slot", "radio-group-item")
                ->attr("value", value);
  if (disabled) n->data("disabled", "")->disabled();
  if (p.invalid) n->aria("invalid", "true");
  if (p.id.len()) n->attr("id", p.id);
  if (p.label.len()) n->aria("label", p.label);
  if (!disabled) {
    detail::RadioPress* press = alloc<detail::RadioPress>(1);  // callbacks capture 32 bytes
    IW_NEW(press) detail::RadioPress{g, value};
    n->on_click([press] { press->group.set(press->value); });
  }
  n->on_key_down([](Event& e) {
    if (e.key == platform::Key::Enter || e.key == platform::Key::KpEnter) e.prevent_default();
  });
  return roving_item(n, g.orientation, g.current, self, disabled);
}

}  // namespace detail

inline constexpr LibraryComponent<detail::RadioGroup> RadioGroup{};
inline constexpr LibraryComponent<detail::RadioGroupItem> RadioGroupItem{};

}  // namespace iw::ui::components
