// Task 1: settings dialog with validation, select, switch, Save disabled until valid.
#include "ui/components/button.h"
#include "ui/components/dialog.h"
#include "ui/components/field.h"
#include "ui/components/form.h"
#include "ui/components/input.h"
#include "ui/components/label.h"
#include "ui/components/select.h"
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;
using namespace iw::ui::testing;

struct Settings {
  String name;
  Str theme = "system";
  bool notify = true;
  u32 saves = 0;
};

static constexpr NativeSelectOption themes[] = {{"system", "System"}, {"light", "Light"}, {"dark", "Dark"}};

static Node* SettingsDialog() {
  auto form = use_state_with([] { return Settings{}; });
  const Settings& s = form.get();
  bool valid = s.name.len() >= 3;
  return component(Dialog, DialogProps{.default_open = true},
      component(DialogContent, DialogContentProps{},
          component(DialogTitle, DialogTextProps{}, "Settings"),
          div("flex flex-col gap-4",
              Label({.for_id = "name"}, "Display name"),
              Input({.id = "name", .value = s.name.str(), .controlled = true, .invalid = !valid,
                         .on_input = [form](Event& e) {
                           form.update([&](Settings& v) { v.name.clear(); v.name.append(e.text); });
                         }}),
              valid ? nullptr : component(FieldError, FieldErrorProps{}, "At least 3 characters"),
              Select({.options = {themes, 3}, .value = s.theme, .controlled = true, .label = "Theme",
                          .on_value_change = [form](Str v) {
                            // v is borrowed for the call: keep the matching static option value.
                            for (const NativeSelectOption& o : themes)
                              if (o.value == v) form.update([&](Settings& x) { x.theme = o.value; });
                          }}),
              Switch({.checked = s.notify, .label = "Notifications",
                          .on_change = [form](bool on) { form.update([&](Settings& x) { x.notify = on; }); }}),
              Button({.disabled = !valid, .on_click = [form] { form.update([](Settings& x) { x.saves++; }); }},
                     "Save"),
              s.saves ? txt("", fmt("Saved %.*s %s", (int)s.theme.len(), s.theme.ptr, s.notify ? "on" : "off"))
                      : nullptr)));
}

int main() {
  Screen sc;
  sc.mount(SettingsDialog);
  Element* save = sc.get_by_role(Role::Button, "Save");
  if (!is_disabled(save)) return 1;
  sc.type(sc.get_by_label_text("Display name"), "Ada");
  if (is_disabled(sc.get_by_role(Role::Button, "Save"))) return 2;
  sc.click(sc.get_by_role(Role::Combobox, "Theme"));
  sc.click(sc.get_by_role(Role::Option, "Dark"));
  sc.click(sc.get_by_role(Role::Switch, "Notifications"));
  sc.click(sc.get_by_role(Role::Button, "Save"));
  if (!sc.query_by_text("Saved dark off")) {
    log_info("%s", sc.debug().c_str());
    return 3;
  }
  log_info("task1 ok");
  return sc.errors != 0;
}
