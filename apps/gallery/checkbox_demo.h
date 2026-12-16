#pragma once
// Checkbox page: the component guide's checkbox-demo, checkbox-disabled and checkbox-with-text, and a select
// all checkbox that is indeterminate while some rows are selected (checkbox-table's).
#include "example.h"

namespace gallery {

// checkbox-demo: uncontrolled checkboxes; the last one is inside its label, which colors itself while
// it is checked (has-[[aria-checked=true]]).
inline Node* CheckboxDemo() {
  return div(
      "flex flex-col gap-6",
      div("flex items-center gap-3", Checkbox({.id = "terms"}),
             Label({.for_id = "terms"}, "Accept terms and conditions")),
      div("flex items-start gap-3", Checkbox({.default_checked = true, .id = "terms-2"}),
             div("grid gap-2", Label({.for_id = "terms-2"}, "Accept terms and conditions"),
                    el(Tag::P, "text-sm text-muted-foreground",
                          "By clicking this checkbox, you agree to the terms and conditions."))),
      div("flex items-start gap-3", Checkbox({.disabled = true, .id = "toggle"}), Label({.for_id = "toggle"}, "Enable notifications")),
      styled_label({},
                   "flex items-start gap-3 has-[[aria-checked=true]]:text-blue-700 dark:has-[[aria-checked=true]]:text-blue-300",
                   Checkbox({.default_checked = true,
                                 .id = "toggle-2",
                                 .classes = "data-[state=checked]:border-blue-600 data-[state=checked]:bg-blue-600 "
                                            "data-[state=checked]:text-white dark:data-[state=checked]:border-blue-700 "
                                            "dark:data-[state=checked]:bg-blue-700"}),
                   div("grid gap-1.5 font-normal", el(Tag::P, "text-sm leading-none font-medium", "Enable notifications"),
                          el(Tag::P, "text-sm text-muted-foreground",
                                "You can enable or disable notifications at any time."))));
}

// checkbox-disabled
inline Node* CheckboxDisabled() {
  return div("flex items-center space-x-2", Checkbox({.disabled = true, .id = "terms2"}),
                el(Tag::Label, "text-sm leading-none font-medium peer-disabled:cursor-not-allowed peer-disabled:opacity-70",
                      "Accept terms and conditions")
                    ->attr("for", "terms2"));
}

// checkbox-with-text (the component's example also has items-top, which is no utility class).
inline Node* CheckboxWithText() {
  return div("flex gap-2", Checkbox({.id = "terms1"}),
                div("grid gap-1.5 leading-none",
                       el(Tag::Label, "text-sm leading-none font-medium peer-disabled:cursor-not-allowed peer-disabled:opacity-70",
                             "Accept terms and conditions")
                           ->attr("for", "terms1"),
                       el(Tag::P, "text-sm text-muted-foreground", "You agree to our Terms of Service and Privacy Policy.")));
}

// Select all: checked when every row is, indeterminate when some are (controlled checkboxes).
inline Node* CheckboxSelectAll() {
  static constexpr Str kNames[] = {"Sarah Chen", "Marcus Rodriguez", "Priya Patel", "David Kim"};
  constexpr u32 kAll = (1u << IW_COUNT(kNames)) - 1;
  StateHandle<u32> selected = use_state(1u);
  u32 sel = selected.get();
  return div(
      "flex w-full max-w-xs flex-col gap-3",
      div("flex items-center gap-3 border-b pb-3",
             Checkbox({.checked = sel == kAll,
                           .indeterminate = sel != 0 && sel != kAll,
                           .id = "select-all-checkbox",
                           .on_checked_change = [selected](bool on) { selected.set(on ? kAll : 0); }}),
             Label({.for_id = "select-all-checkbox"}, "Select all")),
      repeat(IW_COUNT(kNames), [&](u32 i) {
        Str id = fmt("row-%u-checkbox", i + 1);
        return div("flex items-center gap-3",
                      Checkbox({.checked = (sel >> i & 1) != 0,
                                    .id = id,
                                    .on_checked_change = [selected, i](bool on) {
                                      selected.set(on ? selected.get() | 1u << i : selected.get() & ~(1u << i));
                                    }}),
                      Label({.for_id = id}, kNames[i]))
            ->key(i);
      }));
}

inline Node* CheckboxExamples() {
  return div(kExampleList, example("Demo", component(CheckboxDemo)), example("Disabled", component(CheckboxDisabled)),
                example("With text", component(CheckboxWithText)),
                example("Indeterminate", component(CheckboxSelectAll)));
}

}  // namespace gallery
