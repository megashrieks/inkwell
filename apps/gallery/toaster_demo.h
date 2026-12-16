#pragma once
// Toaster (the reference docs' demo and types examples): toasts in the app's Toaster (gallery_app.h),
// stacked at the bottom right. Hover the stack to expand it, swipe a toast down or right to dismiss
// it, Alt+T to reach it from the keyboard.
#include "section.h"
#include "ui/components/toaster.h"

namespace gallery {

// toaster-demo.tsx
inline Node* ToasterDemo() {
  return Button({.variant = ButtonVariant::Outline, .classes = "w-fit", .on_click = [] {
                       toast("Event has been created",
                             {.description = "Sunday, December 03, 2023 at 9:00 AM",
                              .action = {.label = "Undo", .on_click = [](Event&) { log_info("Undo"); }}});
                     }},
                "Show Toast");
}

// toaster-types.tsx: Promise shows a loading toast that the promise's result replaces 2 s later.
inline Node* ToasterTypes() {
  Ui* u = &current_ui();
  auto button = [&](Str label, Fn<void()> fn) {
    return Button({.variant = ButtonVariant::Outline, .on_click = fn}, label);
  };
  return div("flex flex-wrap gap-2", button("Default", [] { toast("Event has been created"); }),
                button("Success", [] { toast_success("Event has been created"); }),
                button("Info", [] { toast_info("Be at the area 10 minutes before the event time"); }),
                button("Warning", [] { toast_warning("Event start time cannot be earlier than 8am"); }),
                button("Error", [] { toast_error("Event has not been created"); }),
                button("Promise", [u] {
                  toast_promise("Loading...", [u](ToastCompletion done) {
                    u->set_timeout([done] { done.success("Event has been created"); }, 2000);
                  });
                }));
}

}  // namespace gallery
