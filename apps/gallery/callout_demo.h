#pragma once
// Callout page: single-element dashed-border callouts with 2px colored start accents and two-tone filled icons.
#include "example.h"

namespace gallery {

inline Node* CalloutDemo() {
  return div(
      "grid w-full max-w-2xl items-start gap-4",
      Callout({.variant = CalloutVariant::Info, .title = "Info"},
              "Default theme tokens update light and dark surfaces together when switching modes."),
      Callout({.variant = CalloutVariant::Warning, .title = "Warning"},
              "Changing a layout scale or token row affects every component sharing that surface."),
      Callout({.variant = CalloutVariant::Tip, .title = "Tip"},
              "All semantic color pairs meet the 4.5:1 contrast floor across light and dark palettes."),
      Callout({.variant = CalloutVariant::Danger, .title = "Error"},
              "Deleting a workspace removes its local snapshots permanently and cannot be undone."));
}

inline Node* CalloutCompact() {
  return div(
      "grid w-full max-w-2xl items-start gap-4",
      Callout({.variant = CalloutVariant::Info},
              "A callout without a title renders its body text directly beside the variant icon."),
      Callout({.variant = CalloutVariant::Tip, .title = "Custom icon", .icon = icons::Sparkles},
              "Pass an explicit IconId in CalloutProps::icon to override the default variant glyph."));
}

inline Node* CalloutExamples() {
  return div(kExampleList,
                example("Variants", component(CalloutDemo)),
                example("Without title and custom icon", component(CalloutCompact)));
}

}  // namespace gallery
