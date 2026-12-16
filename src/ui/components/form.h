#pragma once
// Form controls: re-exports Input, Textarea and Label. Checkbox and Switch are optionally controlled
// buttons of type button (role checkbox and switch: in a form they toggle, they do not submit) whose
// data-state drives their styles, as in the reference; they report toggles through on_checked_change.
#include "ui/components/input.h"
#include "ui/components/textarea.h"
#include "ui/components/label.h"
#include "ui/icons.h"
#include "ui/overlay.h"

namespace iw::ui::components {

constexpr Str kCheckbox =
    "peer size-4 shrink-0 rounded-none border border-input shadow transition-shadow outline-none "
    "focus-visible:ring-1 focus-visible:ring-ring disabled:cursor-not-allowed disabled:opacity-50 "
    "aria-invalid:border-destructive data-[state=checked]:border-primary data-[state=checked]:bg-primary "
    "data-[state=checked]:text-primary-foreground aria-invalid:data-[state=checked]:border-destructive";
constexpr Str kCheckboxIndicator = "grid place-content-center text-current transition-none";
constexpr Str kSwitch =
    "peer group/switch inline-flex shrink-0 items-center rounded-full border-2 border-transparent shadow-sm transition-all "
    "outline-none focus-visible:ring-1 focus-visible:ring-ring disabled:cursor-not-allowed disabled:opacity-50 "
    "data-[size=default]:h-5 data-[size=default]:w-9 data-[size=sm]:h-4 data-[size=sm]:w-7 "
    "data-[state=checked]:bg-primary data-[state=unchecked]:bg-input aria-invalid:border-destructive";
constexpr Str kSwitchThumb =
    "pointer-events-none block rounded-full bg-background shadow-lg ring-0 transition-transform "
    "group-data-[size=default]/switch:size-4 group-data-[size=sm]/switch:size-3 "
    "data-[state=checked]:translate-x-full rtl:data-[state=checked]:-translate-x-full "
    "data-[state=unchecked]:translate-x-0";

// Checkbox and Switch (the default Checkbox and Switch primitives) are components: buttons of type button
// (in a form they toggle, they do not submit) with role checkbox or switch, whose data-state drives
// their styles. Uncontrolled by default, from default_checked; with `checked` set they are
// controlled: a press calls on_checked_change only and shows what the parent passes back. on_checked_change
// gets the state a press leads to (the default onCheckedChange). A checkbox ignores Enter (WAI-ARIA: Space checks
// it), a switch takes both; disabled ones get data-disabled too.
//   div("flex items-center gap-3", Checkbox({.id = "terms"}), Label({.for_id = "terms"}, "Accept terms"))
//   Checkbox({.checked = agree.get(), .on_checked_change = [agree](bool on) { agree.set(on); }})
struct CheckboxProps {
  overlay::Controlled<bool> checked;  // set: controlled
  bool default_checked = false;       // uncontrolled: the state at mount
  // the default "indeterminate" checked state, of `checked` when controlled, else of the state at mount:
  // data-state indeterminate, aria-checked mixed, a dash without the fill; a press checks it.
  bool indeterminate = false;
  bool disabled = false;
  bool invalid = false;   // aria-invalid
  bool required = false;  // aria-required
  Str id;
  Str label;              // aria-label (when no Label names it)
  Str classes;
  Fn<void(bool checked)> on_checked_change{};
  bool operator==(const CheckboxProps& o) const {
    return checked == o.checked && default_checked == o.default_checked && indeterminate == o.indeterminate &&
           disabled == o.disabled && invalid == o.invalid && required == o.required && detail::same_view(id, o.id) &&
           detail::same_view(label, o.label) && detail::same_view(classes, o.classes) &&
           detail::callbacks_equal(on_checked_change, o.on_checked_change);
  }
};

enum class SwitchSize : u8 { Default, Sm };

struct SwitchProps {
  overlay::Controlled<bool> checked;  // set: controlled
  bool default_checked = false;       // uncontrolled: the state at mount
  bool disabled = false;
  bool invalid = false;   // aria-invalid
  bool required = false;  // aria-required
  SwitchSize size = SwitchSize::Default;
  Str id;
  Str label;              // aria-label (when no Label names it)
  Str classes;
  Fn<void(bool checked)> on_checked_change{};
  bool operator==(const SwitchProps& o) const {
    return checked == o.checked && default_checked == o.default_checked && disabled == o.disabled && invalid == o.invalid &&
           required == o.required && size == o.size && detail::same_view(id, o.id) && detail::same_view(label, o.label) &&
           detail::same_view(classes, o.classes) && detail::callbacks_equal(on_checked_change, o.on_checked_change);
  }
};

namespace detail {

enum class CheckState : u8 { Unchecked, Checked, Indeterminate };

// the default getState: the data-state of a checkbox (and of a switch, never indeterminate).
inline Str check_state_name(CheckState s) {
  return s == CheckState::Checked ? Str("checked") : s == CheckState::Indeterminate ? Str("indeterminate") : Str("unchecked");
}

// The checked state of a checkbox or a switch: the parent's (controlled) or its own.
struct CheckControl {
  CheckState state = CheckState::Unchecked;
  StateHandle<u8> own;  // uncontrolled storage (a CheckState)
  bool controlled = false;
};

inline CheckControl use_check(overlay::Controlled<bool> checked, bool default_checked, bool indeterminate,
                              Site site = Site()) {
  HookScope scope(site);
  CheckState init = indeterminate ? CheckState::Indeterminate : default_checked ? CheckState::Checked : CheckState::Unchecked;
  CheckControl c;
  c.own = use_state((u8)init);
  c.controlled = checked.set;
  if (!checked.set) c.state = (CheckState)c.own.get();
  else if (indeterminate) c.state = CheckState::Indeterminate;
  else c.state = checked.value ? CheckState::Checked : CheckState::Unchecked;
  return c;
}

struct CheckButtonArgs {
  bool disabled, invalid, required;
  Str id, label;
  const Fn<void(bool)>* on_change;
};

// The attributes the reference sets on the button of a checkbox or a switch, and its press: unchecked and
// indeterminate check, checked unchecks.
inline Node* check_button(Node* n, const CheckControl& c, const CheckButtonArgs& a) {
  CheckState s = c.state;
  n->attr("type", "button")
      ->aria("checked", s == CheckState::Indeterminate ? Str("mixed") : s == CheckState::Checked ? Str("true") : Str("false"))
      ->data("state", check_state_name(s));
  if (a.required) n->aria("required", "true");
  if (a.invalid) n->aria("invalid", "true");
  if (a.disabled) n->data("disabled", "")->disabled();
  if (a.id.len()) n->attr("id", a.id);
  if (a.label.len()) n->aria("label", a.label);
  Fn<void(bool)>* cb = nullptr;
  if (*a.on_change) {
    cb = alloc<Fn<void(bool)>>(1);  // callbacks capture 32 bytes: point at a copy
    *cb = *a.on_change;
  }
  StateHandle<u8> own = c.own;
  bool controlled = c.controlled, next = s != CheckState::Checked;
  return n->on_click([cb, own, controlled, next] {
    Fn<void(bool)> fn = cb ? *cb : Fn<void(bool)>{};
    bool to = next;
    if (!controlled) {  // from the current state: two presses before a render toggle twice
      to = (CheckState)own.get() != CheckState::Checked;
      own.set((u8)(to ? CheckState::Checked : CheckState::Unchecked));
    }
    if (fn) fn(to);
  });
}

inline Node* CheckboxRoot(const CheckboxProps& p) {
  CheckControl c = use_check(p.checked, p.default_checked, p.indeterminate);
  Str state = check_state_name(c.state);
  // the default Indicator: present while checked or indeterminate.
  Node* indicator = nullptr;
  if (c.state != CheckState::Unchecked) {
    indicator = el(Tag::Span, kCheckboxIndicator,
                      icon("size-3", c.state == CheckState::Indeterminate ? icons::Minus : icons::Check))
                    ->data("slot", "checkbox-indicator")
                    ->data("state", state);
    if (p.disabled) indicator->data("disabled", "");
  }
  Node* n = el(Tag::Button, merge(kCheckbox, p.classes), indicator)->role("checkbox")->data("slot", "checkbox");
  check_button(n, c, {p.disabled, p.invalid, p.required, p.id, p.label, &p.on_checked_change});
  return n->on_key_down([](Event& e) {
    if (e.key == platform::Key::Enter || e.key == platform::Key::KpEnter) e.prevent_default();
  });
}

inline Node* SwitchRoot(const SwitchProps& p) {
  CheckControl c = use_check(p.checked, p.default_checked, false);
  Node* thumb = el(Tag::Span, kSwitchThumb)->data("slot", "switch-thumb")->data("state", check_state_name(c.state));
  if (p.disabled) thumb->data("disabled", "");
  Node* n = el(Tag::Button, merge(kSwitch, p.classes), thumb)
                ->role("switch")
                ->data("slot", "switch")
                ->data("size", p.size == SwitchSize::Sm ? Str("sm") : Str("default"));
  return check_button(n, c, {p.disabled, p.invalid, p.required, p.id, p.label, &p.on_checked_change});
}

}  // namespace detail

// A component descriptor is a child, not an element: do not permit element modifiers on it.
inline const Node* Checkbox(const CheckboxProps& p) { return component(detail::CheckboxRoot, p); }

// <Switch>: a pill with a sliding thumb.
inline const Node* Switch(const SwitchProps& p) { return component(detail::SwitchRoot, p); }

}  // namespace iw::ui::components
