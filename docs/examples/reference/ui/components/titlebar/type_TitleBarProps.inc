#include "ui/components/button.h"
#include "ui/components/titlebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  window_set_frame(document(), {.title_bar = platform::TitleBar::Custom, .active = true});
  return div(
      "w-full overflow-hidden rounded-md border",
      TitleBar({.title = "Files", .icon = icons::Folder},
           div("flex-1"),
           Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::Sm}, "New")),
      div("bg-card px-3 py-2 text-xs text-muted-foreground", "Workspace"));
}
