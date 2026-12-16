#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  Theme* theme = use_theme();
  Str name = theme ? cstr(theme->row().name) : Str("Inkwell");
  Str mode = theme ? theme_mode_name(theme->mode()) : Str("system");
  bool is_dark = theme && theme->dark();
  return div(
      "w-full rounded-lg border border-border bg-card p-3 flex items-center justify-between gap-3",
      div("flex flex-col gap-0.5",
             txt("text-sm font-medium text-foreground", name),
             txt("text-xs text-muted-foreground", fmt("Mode: %.*s", (int)mode.len(), mode.ptr))),
      div("px-2.5 py-1 rounded-md border border-border bg-accent text-accent-foreground text-xs font-medium",
             txt("", is_dark ? Str("Dark") : Str("Light"))));
}
