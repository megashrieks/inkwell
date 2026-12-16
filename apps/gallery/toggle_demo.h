#pragma once
// Toggle page: the component guide's toggle-demo, toggle-outline, toggle-with-text, toggle-sm, toggle-lg and
// toggle-disabled.
#include "example.h"

namespace gallery {

// toggle-demo: an outlined bookmark whose icon fills blue while on.
inline Node* ToggleDemo() {
  return Toggle({.variant = ToggleVariant::Outline,
                 .size = ToggleSize::Sm,
                 .label = "Toggle bookmark",
                 .classes = "data-[state=on]:bg-transparent data-[state=on]:text-foreground "
                            "data-[state=on]:border-input data-[state=on]:hover:bg-accent "
                            "data-[state=on]:hover:text-foreground data-[state=on]:*:[svg]:fill-blue-500 "
                            "data-[state=on]:*:[svg]:stroke-blue-500"},
                icon("", icons::Bookmark), "Bookmark");
}

inline Node* ToggleOutline() {
  return Toggle({.variant = ToggleVariant::Outline, .label = "Toggle italic"}, icon("", icons::Italic));
}

inline Node* ToggleWithText() { return Toggle({.label = "Toggle italic"}, icon("", icons::Italic), "Italic"); }

inline Node* ToggleSm() { return Toggle({.size = ToggleSize::Sm, .label = "Toggle italic"}, icon("", icons::Italic)); }

inline Node* ToggleLg() { return Toggle({.size = ToggleSize::Lg, .label = "Toggle italic"}, icon("", icons::Italic)); }

inline Node* ToggleDisabled() {
  return Toggle({.disabled = true, .label = "Toggle italic"}, icon("h-4 w-4", icons::Underline));
}

inline Node* ToggleExamples() {
  return div(kExampleList, example("Demo", component(ToggleDemo)), example("Outline", component(ToggleOutline)),
                example("With text", component(ToggleWithText)), example("Small", component(ToggleSm)),
                example("Large", component(ToggleLg)), example("Disabled", component(ToggleDisabled)));
}

}  // namespace gallery
