#include "ui/tree.h"
#include "ui/components/tabs.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

// Tabs(...) returns LibraryNode<&detail::Tabs>: ->key() and Node* work; ->test_id() does not compile.
Node* example() {
  Node* tabs = Tabs({.default_value = "general"},
      TabsList({.label = "Settings"}, TabsTrigger({.value = "general"}, "General")),
      TabsContent({.value = "general"}, "Language and region"))->key("settings");
  return div("p-4", tabs)->test_id("settings-panel");
}
