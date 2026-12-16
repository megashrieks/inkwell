#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return div(
      "flex flex-col gap-3",
      div("flex items-center gap-3", Checkbox({.default_checked = true, .id = "cb-sync"}),
             Label({.for_id = "cb-sync"}, "Sync folders automatically")),
      div("flex items-center gap-3", Checkbox({.id = "cb-digest"}),
             Label({.for_id = "cb-digest"}, "Send weekly summary")),
      div("flex items-center gap-3", Checkbox({.indeterminate = true, .id = "cb-some"}),
             Label({.for_id = "cb-some"}, "Select all notes (2 of 5)")),
      div("flex items-center gap-3", Checkbox({.invalid = true, .id = "cb-terms"}),
             Label({.for_id = "cb-terms"}, "Accept license terms")),
      div("flex items-center gap-3", Checkbox({.default_checked = true, .disabled = true, .id = "cb-lock"}),
             Label({.for_id = "cb-lock"}, "Encrypt backups (required)")));
}
