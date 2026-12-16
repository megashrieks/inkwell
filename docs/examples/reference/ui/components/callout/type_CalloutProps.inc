#include "ui/components/callout.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "flex flex-col gap-3",
      Callout(CalloutProps{.variant = CalloutVariant::Info, .title = "Theme tokens"},
              "Semantic surfaces update together when switching light and dark modes."),
      Callout(CalloutProps{.variant = CalloutVariant::Warning, .title = "Scale override"},
              "Changing a root spacing token resizes every component sharing that surface."),
      Callout(CalloutProps{.variant = CalloutVariant::Tip, .title = "Custom icon", .icon = icons::Sparkles},
              "Pass an IconId in CalloutProps::icon to override the default variant glyph."),
      Callout(CalloutProps{.variant = CalloutVariant::Danger, .title = "Permanent deletion"},
              "Removing a snapshot clears its local history and cannot be undone."));
}
