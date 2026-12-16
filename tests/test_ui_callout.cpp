// Callout component tests: all four variants, single-div dashed border with colored 2px start
// edge, two-tone filled default icons vs stroke-only custom icons, light/dark themes, and RTL.
#include "test.h"
#include "ui/components/callout.h"
#include "ui/testing.h"

namespace iw::ui::style_test { f64 contrast_ratio(Color text, Color surface); }

namespace iw::ui::test_callout {
using namespace components;
using testing::Role;
using testing::Screen;

static Str attr_of(const Element* el, Str name) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a ? a->value : Str();
}

TEST(ui_callout_variants_borders_and_pixels) {
  struct Case {
    CalloutVariant variant;
    Str name;
    Color light_accent;
    Color dark_accent;
    IconId icon;
  };
  static constexpr Case kCases[] = {
      {CalloutVariant::Info, "info", rgb(0x3B82F6), rgb(0x3B82F6), icons::Info},
      {CalloutVariant::Warning, "warning", rgb(0xF59E0B), rgb(0xF59E0B), icons::TriangleAlert},
      {CalloutVariant::Tip, "tip", rgb(0x10B981), rgb(0x10B981), icons::Lightbulb},
      {CalloutVariant::Danger, "danger", rgb(0xEF4444), rgb(0xF87171), icons::CircleX},
  };

  for (int dark = 0; dark < 2; ++dark) {
    Screen s({.viewport = {420, 420}, .pixels = true});
    s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
    s.mount(+[]() -> Node* {
      return div("flex flex-col gap-3 bg-background p-4",
                    Callout({.variant = CalloutVariant::Info, .title = "Info"}, "Info body")->test_id("c-info"),
                    Callout({.variant = CalloutVariant::Warning, .title = "Warning"}, "Warning body")->test_id("c-warning"),
                    Callout({.variant = CalloutVariant::Tip, .title = "Tip"}, "Tip body")->test_id("c-tip"),
                    Callout({.variant = CalloutVariant::Danger, .title = "Error"}, "Danger body")->test_id("c-danger"));
    });

    auto notes = s.get_all_by_role(Role::Note);
    REQUIRE_EQ(notes.len, 4u);

    for (const Case& tc : kCases) {
      Color accent = dark ? tc.dark_accent : tc.light_accent;
      String tid("c-");
      tid.append(tc.name);
      Element* el = s.get_by_test_id(tid.str());
      REQUIRE(el && el->first);
      EXPECT_EQ(attr_of(el, "data-slot"), "callout");
      EXPECT_EQ(attr_of(el, "data-variant"), tc.name);
      EXPECT_EQ(el->style->radius[0], 0.f);
      EXPECT_EQ(el->style->border_style, LineStyle::Dashed);
      EXPECT_EQ(el->style->layout.border[SideLeft], 2.f);
      EXPECT_EQ(el->style->layout.border[SideTop], 1.f);
      EXPECT_EQ(el->style->layout.border[SideRight], 1.f);
      EXPECT_EQ(el->style->layout.border[SideBottom], 1.f);
      EXPECT_EQ(el->style->border_color[SideLeft], accent);
      EXPECT(el->style->border_color[SideTop] != accent);
      EXPECT(style_test::contrast_ratio(accent, el->style->background) >= 2.1);

      Element* glyph = el->first;
      EXPECT_EQ(attr_of(glyph, "data-slot"), "callout-icon");
      EXPECT_EQ(glyph->icon, tc.icon);
      EXPECT_EQ(glyph->style->text.fill, accent);
      EXPECT_EQ(glyph->style->text.color, el->style->background);

      // Verify the 2px start border paints dashed accent pixels (both accent dashes and gaps).
      Rect r = s.box(el);
      u32 accent_px = 0, gap_px = 0;
      for (i32 y = (i32)r.y0 + 1; y < (i32)r.y1 - 1; ++y) {
        if (s.pixel((i32)r.x0, y) == accent) ++accent_px;
        else ++gap_px;
      }
      EXPECT(accent_px > 0 && gap_px > 0);
    }
  }
}

TEST(ui_callout_optional_title_custom_icon_and_rtl) {
  Screen s({.viewport = {420, 320}, .pixels = true});
  s.rt.theme.set_mode(ThemeMode::Light);
  s.mount(+[]() -> Node* {
    return div("flex flex-col gap-3 bg-background p-4",
                  Callout({.variant = CalloutVariant::Tip, .icon = icons::Sparkles, .classes = "mt-1"},
                          "Body only notice")
                      ->test_id("body-only"),
                  div("w-full",
                         Callout({.variant = CalloutVariant::Info, .title = "RTL"}, "Mirrored accent")
                             ->test_id("rtl-callout"))
                      ->attr("dir", "rtl"),
                  div("[--foreground:#112233] [--card:#223344] [--card-foreground:#eeddcc] [--destructive:#ff6655]",
                         Callout({.variant = CalloutVariant::Danger, .title = "Card Title", .icon = icons::Sparkles},
                                 "Custom card tokens")
                             ->test_id("token-callout")));
  });

  Element* plain = s.get_by_test_id("body-only");
  REQUIRE(plain && plain->first);
  EXPECT_EQ(attr_of(plain->first, "data-slot"), "callout-icon");
  EXPECT_EQ(plain->first->icon, icons::Sparkles);
  EXPECT_EQ(plain->first->style->text.color, rgb(0x10B981));
  EXPECT_EQ(plain->first->style->text.fill.a, 0u);
  EXPECT(!s.within(plain).query_by_text("Info"));
  EXPECT(s.within(plain).query_by_text("Body only notice"));

  Element* rtl = s.get_by_test_id("rtl-callout");
  REQUIRE(rtl && rtl->first);
  EXPECT_EQ(rtl->style->border_style, LineStyle::Dashed);
  EXPECT_EQ(rtl->style->layout.border[SideRight], 2.f);
  EXPECT_EQ(rtl->style->layout.border[SideLeft], 1.f);
  EXPECT_EQ(rtl->style->border_color[SideRight], rgb(0x3B82F6));
  EXPECT(rtl->style->border_color[SideLeft] != rgb(0x3B82F6));

  Rect r = s.box(rtl);
  u32 accent_px = 0, gap_px = 0;
  for (i32 y = (i32)r.y0 + 1; y < (i32)r.y1 - 1; ++y) {
    if (s.pixel((i32)r.x1 - 1, y) == rgb(0x3B82F6)) ++accent_px;
    else ++gap_px;
  }
  EXPECT(accent_px > 0 && gap_px > 0);

  // Title follows card-foreground (not foreground), and Danger follows the destructive token.
  Element* tok = s.get_by_test_id("token-callout");
  Element* tok_title = s.get_by_text("Card Title");
  REQUIRE(tok && tok->first && tok_title);
  EXPECT_EQ(tok->style->border_color[SideLeft], rgb(0xff6655));
  EXPECT_EQ(tok->first->style->text.color, rgb(0xff6655));
  EXPECT_EQ(tok_title->style->text.color, rgb(0xeeddcc));

  // Dark mode custom icon keeps the 500-shade semantic hexes.
  s.rt.theme.set_mode(ThemeMode::Dark);
  s.act();
  EXPECT_EQ(plain->first->style->text.color, rgb(0x10B981));
  EXPECT_EQ(rtl->style->border_color[SideRight], rgb(0x3B82F6));
}

TEST(ui_callout_out_of_range_variant_clamps_to_info) {
  EXPECT_EQ(callout_classes(CalloutVariant::Count), callout_classes(CalloutVariant::Info));
  EXPECT_EQ(callout_classes((CalloutVariant)99), callout_classes(CalloutVariant::Info));
  EXPECT_EQ(callout_icon_classes(CalloutVariant::Count), callout_icon_classes(CalloutVariant::Info));
  EXPECT_EQ(callout_icon_classes((CalloutVariant)99), callout_icon_classes(CalloutVariant::Info));
  EXPECT_EQ(components::detail::callout_custom_icon_classes(CalloutVariant::Count),
            components::detail::callout_custom_icon_classes(CalloutVariant::Info));
  EXPECT_EQ(components::detail::callout_custom_icon_classes((CalloutVariant)99),
            components::detail::callout_custom_icon_classes(CalloutVariant::Info));

  Screen s({.viewport = {420, 220}});
  s.mount(+[]() -> Node* {
    return div("flex flex-col gap-2 p-2",
                  Callout({.variant = (CalloutVariant)99, .title = "Clamped99"}, "Fallback body")->test_id("c-99"),
                  Callout({.variant = CalloutVariant::Count, .icon = icons::Sparkles}, "Fallback count")->test_id("c-cnt"));
  });
  Element* c99 = s.get_by_test_id("c-99");
  Element* ccnt = s.get_by_test_id("c-cnt");
  REQUIRE(c99 && c99->first && ccnt && ccnt->first);
  EXPECT_EQ(attr_of(c99, "data-variant"), "info");
  EXPECT_EQ(c99->style->border_color[SideLeft], rgb(0x3B82F6));
  EXPECT_EQ(c99->first->icon, icons::Info);
  EXPECT_EQ(attr_of(ccnt, "data-variant"), "info");
  EXPECT_EQ(ccnt->first->style->text.color, rgb(0x3B82F6));
}

}  // namespace iw::ui::test_callout
