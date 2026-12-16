#include "ui/components/tabs.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex w-80 flex-col gap-5",
      Tabs({.default_value = "notes"},
          TabsList({.label = "Sections"},
              TabsTrigger({.value = "notes"}, "Notes"),
              TabsTrigger({.value = "links"}, "Links"),
              TabsTrigger({.value = "archive", .disabled = true}, "Archive")),
          TabsContent({.value = "notes", .classes = "rounded-md border p-3 text-sm"},
              "Three drafts waiting for review."),
          TabsContent({.value = "links", .classes = "rounded-md border p-3 text-sm"},
              "Four bookmarked references.")),
      Tabs({.default_value = "summary"},
          TabsList({.variant = TabsListVariant::Line, .label = "Views"},
              TabsTrigger({.value = "summary"}, "Summary"),
              TabsTrigger({.value = "history"}, "History")),
          TabsContent({.value = "summary", .classes = "rounded-md border p-3 text-sm"},
              "Line-variant tab strip.")));
}

