#include "ui/components/label.h"
#include "ui/components/textarea.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex w-80 flex-col gap-3",
      div("flex flex-col gap-1.5",
          Label({.for_id = "notes"}, "Release notes"),
          Textarea(InputProps{.id = "notes",
                                  .default_value = "Added dark-mode theme preview.\nFixed table footer alignment."})),
      div("flex flex-col gap-1.5",
          Label({.for_id = "summary"}, "Summary"),
          Textarea(InputProps{.placeholder = "Enter a short summary...", .id = "summary", .invalid = true})),
      div("flex flex-col gap-1.5",
          Label({.for_id = "locked"}, "Archived comment"),
          Textarea(InputProps{.id = "locked", .default_value = "Read-only historical note.", .disabled = true})));
}

