#include "ui/tree.h"
#include "ui/components/tabs.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Tabs({.default_value = "general"},
      TabsList({.label = "Settings"}, TabsTrigger({.value = "general"}, "General")),
      TabsContent({.value = "general"}, "Language and region"))->key("settings");
}
