#include "ui/components/menubar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto density = use_state(String("wide"));
  return div("pt-4 pl-6",
      Menubar({.default_value = "view"},
          MenubarMenu({.value = "file"},
              MenubarTrigger({}, "File"),
              MenubarContent({},
                  MenubarItem({}, "Save"))),
          MenubarMenu({.value = "view"},
              MenubarTrigger({}, "View"),
              MenubarContent({},
                  MenubarItem({}, "Sidebar"),
                  MenubarSub({},
                      MenubarSubTrigger({}, "Density"),
                      MenubarSubContent({},
                          MenubarRadioGroup({
                                  .value = density.get().str(),
                                  .on_value_change = [density](Str v) { density.set(String(v)); }},
                              MenubarRadioItem({.value = "wide"}, "Wide"),
                              MenubarRadioItem({.value = "comfortable"}, "Comfortable"),
                              MenubarRadioItem({.value = "tight"}, "Tight"))))))));
}
