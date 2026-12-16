#include "ui/components/titlebar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  platform::WindowFrame active_normal = {.title_bar = platform::TitleBar::Custom, .active = true};
  platform::WindowFrame inactive_max = {
      .title_bar = platform::TitleBar::Custom, .active = false, .maximized = true};
  return div(
      "flex w-full flex-col gap-2",
      div("relative flex h-10 items-center rounded-md border bg-background px-3 text-sm",
             "Active", TitleBarButtons(active_normal, {.interactive = false})),
      div("relative flex h-10 items-center rounded-md border bg-background px-3 text-sm text-muted-foreground",
             "Inactive, maximized", TitleBarButtons(inactive_max, {.interactive = false})));
}
