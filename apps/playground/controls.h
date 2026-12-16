#pragma once
// Live prop controls (stories, explorers): option groups, switches, text fields and steppers bound
// to state handles, and the story frame (a preview beside its controls, the code under it).
#include "common.h"

namespace playground {

// inkwell ui toggle.tsx (variant outline, size sm) for the options of a group.
constexpr Str kOption =
    "inline-flex h-8 min-w-8 items-center justify-center gap-2 rounded-md border border-input bg-transparent px-2 text-xs "
    "font-medium whitespace-nowrap shadow-xs transition-[color,box-shadow] outline-none hover:bg-accent "
    "hover:text-accent-foreground focus-visible:border-ring focus-visible:ring-[3px] focus-visible:ring-ring/50 "
    "disabled:pointer-events-none disabled:opacity-50 data-[state=on]:bg-accent data-[state=on]:text-accent-foreground "
    "[&_svg]:pointer-events-none [&_svg]:shrink-0 [&_svg:not([class*='size-'])]:size-4";
constexpr Str kControlLabel = "text-xs font-medium text-muted-foreground";

// A control with its label above it.
inline Node* control_row(Str label, Node* control) {
  return div("flex min-w-0 flex-col gap-1.5", txt(kControlLabel, label), control);
}

// One of several options (a radio group of toggle buttons); value holds the index (an enum).
template<typename E> Node* OptionsControl(Str label, Slice<const Str> names, StateHandle<E> value) {
  u32 cur = (u32)value.get();
  return control_row(label,
                     div("flex flex-wrap gap-1",
                            map(names,
                                   [&](const Str& name, u32 i) {
                                     bool on = i == cur;
                                     return el(Tag::Button, kOption, name)
                                         ->key(i)
                                         ->attr("type", "button")
                                         ->role("radio")
                                         ->aria("checked", on ? Str("true") : Str("false"))
                                         ->data("state", on ? Str("on") : Str("off"))
                                         ->on_click([value, i] { value.set((E)i); });
                                   }))
                         ->role("radiogroup")
                         ->aria("label", label));
}
template<typename E, usize N> Node* OptionsControl(Str label, const Str (&names)[N], StateHandle<E> value) {
  return OptionsControl(label, Slice<const Str>(names, N), value);
}

// A switch with its label beside it. id: the switch's id (unique on the page).
inline Node* SwitchControl(Str label, Str id, StateHandle<bool> value) {
  return div("flex items-center gap-2",
                Switch({.checked = value.get(), .id = id, .on_checked_change = [value](bool on) { value.set(on); }}),
                Label({.for_id = id}, label));
}

// A text field bound to value.
inline Node* TextControl(Str label, Str id, StateHandle<String> value, Str placeholder = {}) {
  return div("flex min-w-0 flex-col gap-1.5", el(Tag::Label, kControlLabel, label)->attr("for", id),
                Input({.classes = "h-8", .placeholder = placeholder, .id = id, .value = value.get().str(),
                           .on_input = [value](Event& e) { value.set(String(e.text)); }}));
}

// A number in [lo, hi] changed by step with - and + buttons; shown: the value as text ("12 px").
struct StepperRange { f32 lo, hi, step; };

template<StepperRange range> inline Node* StepperControl(Str label, StateHandle<f32> value, Str shown) {
  f32 v = value.get();
  return control_row(label,
      div("flex items-center gap-1",
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::IconSm, .disabled = v <= range.lo,
                         .on_click = [value] { value.set(max(range.lo, value.get() - range.step)); }},
                    icon("", icons::Minus))
                 ->aria("label", fmt("Less %.*s", (int)label.len(), label.ptr)),
             txt("min-w-16 text-center font-mono text-xs tabular-nums", shown),
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::IconSm, .disabled = v >= range.hi,
                         .on_click = [value] { value.set(min(range.hi, value.get() + range.step)); }},
                    icon("", icons::Plus))
                 ->aria("label", fmt("More %.*s", (int)label.len(), label.ptr))));
}

// A story: the preview (centered on a stage) beside its controls, then the code that renders it.
inline Node* story(Str name, Node* preview, Node* controls, Str code) {
  return div(
      "flex flex-col gap-3",
      div("grid overflow-hidden rounded-xl border lg:grid-cols-[minmax(0,1fr)_18rem]",
             div("flex min-h-56 min-w-0 items-center justify-center bg-background p-10", preview)
                 ->test_id("story-preview")
                 ->aria("label", fmt("%.*s preview", (int)name.len(), name.ptr))
                 ->role("region"),
             div("flex min-w-0 flex-col gap-4 border-t bg-muted/30 p-4 lg:border-t-0 lg:border-l", controls)
                 ->test_id("story-controls")
                 ->aria("label", fmt("%.*s props", (int)name.len(), name.ptr))
                 ->role("group")),
      code_line(code));
}

}  // namespace playground
