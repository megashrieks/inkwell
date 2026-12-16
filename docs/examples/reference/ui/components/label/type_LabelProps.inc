#include "ui/components/form.h"
#include "ui/components/label.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col gap-4",
      div("flex flex-col gap-1.5",
             Label({.for_id = "workspace-email", .classes = "text-xs uppercase tracking-wide text-muted-foreground"},
                   "Workspace email"),
             Input({.placeholder = "you@example.com", .type = "email", .id = "workspace-email"})),
      Label({.classes = "cursor-pointer gap-2"},
            Checkbox({.default_checked = true}),
            el(Tag::Span, "", "Enable desktop alerts")),
      div("group flex flex-col gap-1.5",
             Label({.for_id = "archived-key"}, "Archived key"),
             Input({.id = "archived-key", .default_value = "ink_live_9842", .disabled = true}))
          ->data("disabled", "true"));
}

