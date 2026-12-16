#pragma once
// Radio Group page: the component guide's radio-group-demo, a disabled radio (the reference docs'
// radio-group-disabled) and a horizontal group (orientation: only left and right move).
#include "example.h"

namespace gallery {

inline Node* radio_choice(Str value, Str id, Str label, bool disabled = false, Str label_classes = {}) {
  return div("flex items-center gap-3", RadioGroupItem({.value = value, .id = id, .disabled = disabled}),
                label_classes.len() ? styled_label(id, label_classes, label) : Label({.for_id = id}, label));
}

// radio-group-demo
inline Node* RadioGroupDemo() {
  return RadioGroup({.default_value = "comfortable", .label = "Density"}, radio_choice("default", "r1", "Default"),
                    radio_choice("comfortable", "r2", "Comfortable"), radio_choice("compact", "r3", "Compact"));
}

inline Node* RadioGroupDisabled() {
  return RadioGroup({.default_value = "option2", .classes = "w-fit"},
                    radio_choice("option1", "disabled-1", "Disabled", true, "font-normal"),
                    radio_choice("option2", "disabled-2", "Option 2", false, "font-normal"),
                    radio_choice("option3", "disabled-3", "Option 3", false, "font-normal"));
}

inline Node* RadioGroupHorizontal() {
  return RadioGroup({.default_value = "card", .orientation = Orientation::Horizontal, .classes = "flex gap-6"},
                    radio_choice("card", "pay-card", "Card"), radio_choice("paypal", "pay-paypal", "PayPal"),
                    radio_choice("apple", "pay-apple", "Apple Pay"));
}

inline Node* RadioGroupExamples() {
  return div(kExampleList, example("Demo", component(RadioGroupDemo)), example("Disabled", component(RadioGroupDisabled)),
                example("Horizontal", component(RadioGroupHorizontal)));
}

}  // namespace gallery
