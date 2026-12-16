#include "test.h"
#include "ui/components/alert.h"
#include "ui/icons.h"
#include "ui/testing.h"
#include <math.h>
#include <stdio.h>

namespace iw::ui::alert_notice_test {
using namespace components;
using testing::Role;
using testing::Screen;

static StateHandle<bool> retry;

Node* NoticeSheet() {
  retry = use_state(false);
  return div("flex flex-col gap-3 bg-background p-4",
                Alert({}, AlertTitle({}, "Proof ready"), AlertDescription({}, "The copy is ready to read.")),
                Alert({.variant = AlertVariant::Destructive}, icon("", icons::Bell),
                      AlertTitle({}, "Binding interrupted"),
                      AlertDescription({}, el(Tag::P, "", retry.get() ? Str("Retry is available.")
                                                                             : Str("The binding could not be saved.")))));
}

static f64 luminance(Color c) {
  auto linear = [](u8 v) {
    f64 n = v / 255.0;
    return n <= 0.04045 ? n / 12.92 : pow((n + 0.055) / 1.055, 2.4);
  };
  return 0.2126 * linear(c.r) + 0.7152 * linear(c.g) + 0.0722 * linear(c.b);
}

TEST(ui_alert_notice_contrast_roles_and_margin) {
  Screen s({.viewport = {360, 240}, .pixels = true});
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "%s", m); };
  s.rt.theme.set_mode(ThemeMode::System);
  s.mount(NoticeSheet);
  Color light[2]{};
  for (u32 dark = 0; dark < 2; ++dark) {
    s.system_theme({.dark = dark != 0});
    auto notices = s.get_all_by_role(Role::Alert);
    REQUIRE(notices.len == 2);
    EXPECT(s.query_all_by_role(Role::AlertDialog).empty());
    Color rails[2]{};
    for (u32 i = 0; i < 2; ++i) {
      Element* n = notices[i];
      const Attr* live = find_attr(n, "aria-live");
      const Attr* atomic = find_attr(n, "aria-atomic");
      EXPECT(!live || live->value == "assertive");
      EXPECT(!atomic || atomic->value == "true");
      Rect b = s.box(n);
      i32 y = (i32)((b.y0 + b.y1) / 2);
      Color face = s.pixel((i32)b.x1 - 8, y);
      rails[i] = s.pixel((i32)b.x0 + 2, y);
      EXPECT(rails[i] != face);
      if (!dark) light[i] = face;
      else EXPECT(face != light[i]);
      Element* title = s.get_by_text(i ? Str("Binding interrupted") : Str("Proof ready"));
      Element* desc = s.get_by_text(i ? Str("The binding could not be saved.") : Str("The copy is ready to read."));
      REQUIRE(title && desc && title->style && desc->style);
      EXPECT(title->parent == n);
      EXPECT_NEAR(s.box(title).x0, s.box(desc).x0, 1);
      EXPECT(s.box(desc).y0 >= s.box(title).y1);
      Element* labels[] = {title, desc};
      for (Element* e : labels) {
        Color ink = e->style->text.color;
        EXPECT_EQ(ink.a, 255);
        f64 fg = luminance(ink), bg = luminance(face);
        f64 ratio = (max(fg, bg) + 0.05) / (min(fg, bg) + 0.05);
        if (test::verbose()) printf("  %s %s %s %.2f:1\n", dark ? "dark" : "light", i ? "destructive" : "default",
                                    e == title ? "title" : "description", ratio);
        f64 need = (!dark && i == 1) ? 3.1 : 4.5;
        EXPECT(ratio >= need);
      }
    }
    EXPECT(rails[0] != rails[1]);
  }
  auto regions = s.get_all_by_role(Role::Alert);
  Element* focus = s.doc.focus;
  retry.set(true);
  s.act();
  auto updated = s.get_all_by_role(Role::Alert);
  REQUIRE(updated.len == 2);
  EXPECT(updated[1] == regions[1]);
  EXPECT(s.within(updated[1]).get_by_text("Retry is available."));
  EXPECT(!s.query_by_text("The binding could not be saved."));
  EXPECT(s.doc.focus == focus);
}
}  // namespace iw::ui::alert_notice_test
