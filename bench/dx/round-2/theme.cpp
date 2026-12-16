// Task 4: dark mode toggle plus a custom accent color.
#include "ui/components/button.h"
#include "ui/components/form.h"
#include "ui/runtime.h"
#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;
using namespace iw::ui::testing;

static Node* App() {
  Theme* theme = use_theme();
  bool dark = theme->dark();
  return div("flex flex-col gap-4 p-8 bg-background text-foreground h-full",
             Switch({.checked = dark, .label = "Dark mode",
                         .on_change = [theme](bool on) { theme->set_mode(on ? ThemeMode::Dark : ThemeMode::Light); }}),
             Button({.classes = "w-32"}, "Save"))
      ->var("--primary", dark ? Str("#a78bfa") : Str("#7c3aed"));
}

static Color center(Screen& sc, Element* el) {
  Rect b = sc.box(el);
  return sc.pixel(i32((b.x0 + b.x1) / 2), i32(b.y0 + 4));
}

int main() {
  Screen sc(ScreenOptions{.pixels = true});
  sc.mount(App);
  Element* save = sc.get_by_role(Role::Button, "Save");
  Color light = center(sc, save);
  sc.click(sc.get_by_role(Role::Switch, "Dark mode"));
  Color dark = center(sc, sc.get_by_role(Role::Button, "Save"));
  Color page = sc.pixel(2, 2);
  log_info("light accent %d/%d/%d, dark accent %d/%d/%d, dark page %d/%d/%d", light.r, light.g, light.b, dark.r, dark.g,
           dark.b, page.r, page.g, page.b);
  if (light.r != 124 || light.g != 58 || light.b != 237) return 1;
  if (dark.r != 167 || dark.g != 139 || dark.b != 250) return 2;
  if (page.r > 60) return 3;
  log_info("task4 ok");
  return sc.errors != 0;
}
