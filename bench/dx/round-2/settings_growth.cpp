// Growth check: task 1 plus tabs, a bio textarea with a live counter and a density radio group.
#include "ui/components/button.h"
#include "ui/components/dialog.h"
#include "ui/components/field.h"
#include "ui/components/form.h"
#include "ui/components/input.h"
#include "ui/components/label.h"
#include "ui/components/radio_group.h"
#include "ui/components/select.h"
#include "ui/components/tabs.h"
#include "ui/components/textarea.h"
#include "ui/testing.h"
#include <stdio.h>

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;
using namespace iw::ui::testing;

struct Settings {
  String name;
  String bio;
  Str theme = "system";
  Str density = "comfortable";
  bool notify = true;
  u32 saves = 0;
};

static constexpr NativeSelectOption themes[] = {{"system", "System"}, {"light", "Light"}, {"dark", "Dark"}};
static constexpr Str densities[] = {"compact", "comfortable"};

static Node* SettingsDialog() {
  auto form = use_state_with([] { return Settings{}; });
  const Settings& s = form.get();
  bool valid = s.name.len() >= 3 && s.bio.len() <= 160;
  return component(Dialog, DialogProps{.default_open = true},
      component(DialogContent, DialogContentProps{},
          component(DialogTitle, DialogTextProps{}, "Settings"),
          component(Tabs, TabsProps{.default_value = "general"},
              component(TabsList, TabsListProps{.label = "Sections"},
                  component(TabsTrigger, TabsTriggerProps{.value = "general"}, "General"),
                  component(TabsTrigger, TabsTriggerProps{.value = "profile"}, "Profile")),
              component(TabsContent, TabsContentProps{.value = "general", .classes = "flex flex-col gap-4"},
                  Label({.for_id = "name"}, "Display name"),
                  Input({.id = "name", .value = s.name.str(), .controlled = true, .invalid = s.name.len() < 3,
                             .on_input = [form](Event& e) {
                               form.update([&](Settings& v) { v.name.clear(); v.name.append(e.text); });
                             }}),
                  s.name.len() >= 3 ? nullptr : component(FieldError, FieldErrorProps{}, "At least 3 characters"),
                  Select({.options = {themes, 3}, .value = s.theme, .controlled = true, .label = "Theme",
                              .on_value_change = [form](Str v) {
                                // v is borrowed for the call: keep the matching static option value.
                                for (const NativeSelectOption& o : themes)
                                  if (o.value == v) form.update([&](Settings& x) { x.theme = o.value; });
                              }}),
                  Switch({.checked = s.notify, .label = "Notifications",
                              .on_change = [form](bool on) { form.update([&](Settings& x) { x.notify = on; }); }}),
                  component(RadioGroup, RadioGroupProps{.value = s.density, .controlled = true, .label = "Density",
                                                   .on_value_change = [form](Str v) {
                                                     for (Str d : densities)
                                                       if (d == v) form.update([&](Settings& x) { x.density = d; });
                                                   }},
                      component(RadioGroupItem, RadioGroupItemProps{.value = "compact", .id = "compact", .label = "Compact"}),
                      component(RadioGroupItem, RadioGroupItemProps{.value = "comfortable", .id = "comfortable", .label = "Comfortable"}))),
              component(TabsContent, TabsContentProps{.value = "profile", .classes = "flex flex-col gap-2"},
                  Label({.for_id = "bio"}, "Bio"),
                  Textarea({.id = "bio", .value = s.bio.str(), .controlled = true, .invalid = s.bio.len() > 160,
                                .on_input = [form](Event& e) {
                                  form.update([&](Settings& v) { v.bio.clear(); v.bio.append(e.text); });
                                }}),
                  txt("text-sm text-muted-foreground", fmt("%u/160", (u32)s.bio.len())))),
          Button({.disabled = !valid, .on_click = [form] { form.update([](Settings& x) { x.saves++; }); }}, "Save"),
          s.saves ? txt("", fmt("Saved %.*s %s %.*s", (int)s.theme.len(), s.theme.ptr, s.notify ? "on" : "off",
                                       (int)s.density.len(), s.density.ptr))
                  : nullptr));
}

int main() {
  Screen sc;
  sc.mount(SettingsDialog);
  if (!is_disabled(sc.get_by_role(Role::Button, "Save"))) return 1;
  sc.type(sc.get_by_label_text("Display name"), "Ada");
  sc.click(sc.get_by_role(Role::Radio, "Compact"));
  sc.click(sc.get_by_role(Role::Tab, "Profile"));
  sc.type(sc.get_by_label_text("Bio"), "Pioneer");
  if (!sc.query_by_text("7/160")) { log_info("%s", sc.debug().c_str()); return 2; }
  sc.click(sc.get_by_role(Role::Button, "Save"));
  if (!sc.query_by_text("Saved system on compact")) { fputs(sc.debug().c_str(), stdout); return 3; }
  log_info("growth ok");
  return sc.errors != 0;
}
