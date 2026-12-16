#pragma once
// Inputs, labels, checkboxes and switches (inkwell ui input, label, checkbox and switch demos).
#include "section.h"

namespace gallery {

inline Node* FormDemo() {
  StateHandle<bool> terms = use_state(false);
  StateHandle<bool> terms2 = use_state(true);
  StateHandle<bool> airplane = use_state(false);
  return div(
      "grid gap-8 md:grid-cols-2",
      div("flex flex-col gap-6",
             div("grid w-full max-w-sm items-center gap-3", Label({.for_id = "gallery-email"}, "Email"),
                    Input({.placeholder = "Email", .type = "email", .id = "gallery-email"})),
             div("grid w-full max-w-sm items-center gap-3", Label({.for_id = "gallery-disabled"}, "Disabled"),
                    Input({.placeholder = "Email", .type = "email", .id = "gallery-disabled", .disabled = true})),
             div("grid w-full max-w-sm items-center gap-3", Label({.for_id = "gallery-invalid"}, "Invalid"),
                    Input({.placeholder = "Email", .type = "email", .id = "gallery-invalid", .invalid = true}),
                    el(Tag::P, "text-sm text-destructive", "Enter a valid email address."))),
      div("flex flex-col gap-6",
             div("flex items-center gap-3",
                    Checkbox({.checked = terms.get(), .id = "gallery-terms", .on_checked_change = [terms](bool on) { terms.set(on); }}),
                    Label({.for_id = "gallery-terms"}, "Accept terms and conditions")),
             div("flex items-start gap-3",
                    Checkbox({.checked = terms2.get(), .id = "gallery-terms-2", .on_checked_change = [terms2](bool on) { terms2.set(on); }}),
                    div("grid gap-2", Label({.for_id = "gallery-terms-2"}, "Accept terms and conditions"),
                           el(Tag::P, "text-sm text-muted-foreground",
                                 "By clicking this checkbox, you agree to the terms and conditions."))),
             div("flex items-center gap-3", Checkbox({.disabled = true, .id = "gallery-toggle"}),
                    Label({.for_id = "gallery-toggle"}, "Enable notifications")),
             div("flex items-center space-x-2",
                    Switch({.checked = airplane.get(), .id = "gallery-airplane",
                                .on_checked_change = [airplane](bool on) { airplane.set(on); }}),
                    Label({.for_id = "gallery-airplane"}, "Airplane Mode"))));
}

}  // namespace gallery
