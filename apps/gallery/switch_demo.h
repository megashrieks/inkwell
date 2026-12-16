#pragma once
// Switch page: the component guide's switch-demo, both sizes and a disabled switch (the reference docs' switch-sizes
// and switch-disabled, with a Label for their FieldLabel).
#include "example.h"

namespace gallery {

// switch-demo
inline Node* SwitchDemo() {
  return div("flex items-center space-x-2", Switch({.id = "airplane-mode"}),
                Label({.for_id = "airplane-mode"}, "Airplane Mode"));
}

inline Node* SwitchSizes() {
  return div("flex w-full max-w-[10rem] flex-col gap-4",
                div("flex items-center gap-3", Switch({.size = SwitchSize::Sm, .id = "switch-size-sm"}), Label({.for_id = "switch-size-sm"}, "Small")),
                div("flex items-center gap-3", Switch({.id = "switch-size-default"}),
                       Label({.for_id = "switch-size-default"}, "Default")));
}

inline Node* SwitchDisabled() {
  return div("flex w-fit items-center gap-3", Switch({.disabled = true, .id = "switch-disabled-unchecked"}),
                Label({.for_id = "switch-disabled-unchecked"}, "Disabled"));
}

inline Node* SwitchExamples() {
  return div(kExampleList, example("Demo", component(SwitchDemo)), example("Sizes", component(SwitchSizes)),
                example("Disabled", component(SwitchDisabled)),
                example("Invalid", div("flex w-fit items-center gap-3",
                    Switch({.invalid = true, .id = "switch-invalid"}),
                    Label({.for_id = "switch-invalid"}, "Enable alerts"))
                    ->test_id("invalid-switch-example")));
}

}  // namespace gallery
