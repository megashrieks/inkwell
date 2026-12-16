#include "ui/components/menubar.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto notes = use_state(true);
  return div("pt-4 pl-6",
      Menubar({},
          MenubarMenu({.value = "file"},
              MenubarTrigger({}, "File"),
              MenubarContent({},
                  MenubarItem({}, "New tab", MenubarShortcut({}, "Ctrl+T")),
                  MenubarItem({}, "Print", MenubarShortcut({}, "Ctrl+P")))),
          MenubarMenu({.value = "view"},
              MenubarTrigger({}, "View"),
              MenubarContent({},
                  MenubarLabel({}, "Reading"),
                  MenubarGroup({},
                      MenubarItem({}, "Zoom in", MenubarShortcut({}, "Ctrl++")),
                      MenubarItem({}, "Zoom out", MenubarShortcut({}, "Ctrl+-"))),
                  MenubarSeparator({}),
                  MenubarCheckboxItem({
                          .checked = notes.get(),
                          .on_checked_change = [notes](bool v) { notes.set(v); },
                          .on_select = [](Event& e) { e.prevent_default(); }},
                      "Show notes")))));
}
