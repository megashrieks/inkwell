#include "test.h"
#include "ui/components/form.h"
#include "ui/testing.h"
#include <math.h>
#include <stdio.h>

namespace iw::ui::test_label_168 {
using namespace components;

static Node* caption_sheet() {
  return div("flex flex-col items-start gap-2 p-4 bg-background text-foreground",
                Checkbox({.id = "mark"}), Label({.for_id = "mark"}, "Proof mark")->test_id("on"),
                div("flex items-center", Checkbox({.disabled = true, .id = "locked"}),
                       Label({.for_id = "locked"}, "Proof mark")->test_id("peer")),
                div("group", Label({}, "Proof mark")->test_id("group"))->data("disabled", "true"));
}

static double linear(u8 channel) {
  double s = channel / 255.0;
  return s <= 0.04045 ? s / 12.92 : pow((s + 0.055) / 1.055, 2.4);
}

static double luminance(Color c) {
  return 0.2126 * linear(c.r) + 0.7152 * linear(c.g) + 0.0722 * linear(c.b);
}

TEST(ui_label_168_caption_contrast) {
  testing::Screen s({.viewport = {240, 180}, .pixels = true});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  s.rt.theme.set_mode(ThemeMode::System);
  s.mount(caption_sheet);
  constexpr Str ids[] = {"on", "peer", "group"};
  for (int mode = 0; mode < 2; ++mode) {
    bool dark = mode != 0;
    s.system_theme({.dark = dark});
    double paper = luminance(s.pixel(1, 1));
    REQUIRE(dark ? paper < 0.2 : paper > 0.8);
    double enabled = 0;
    for (Str id : ids) {
      Element* el = s.get_by_test_id(id);
      REQUIRE(el);
      Rect r = s.box(el);
      double strongest = 1;
      for (int y = (int)ceil(r.y0); y < (int)r.y1; ++y)
        for (int x = (int)ceil(r.x0); x < (int)r.x1; ++x) {
          double ink = luminance(s.pixel(x, y));
          double ratio = (max(ink, paper) + 0.05) / (min(ink, paper) + 0.05);
          strongest = max(strongest, ratio);
        }
      if (test::verbose()) printf("%s %.*s %.2f:1\n", dark ? "dark" : "light", (int)id.len(), id.ptr, strongest);
      if (id == Str("on")) {
        EXPECT(strongest >= 4.5);
        enabled = strongest;
      } else {
        EXPECT(strongest >= 2.5);
        EXPECT(strongest < enabled);
      }
    }
  }
}
}  // namespace iw::ui::test_label_168
