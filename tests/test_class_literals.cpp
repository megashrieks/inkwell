#include "test.h"
#include "ui/components/components.h"

namespace iw::ui::test_class_literals {
using namespace components;
using components::kButtonBase;
namespace c = components::detail;

// The old runtime rule, independent of the compile-time generator and its indices.
static void expect_join(Str actual, Str a, Str b, Str c = {}, Str d = {}, Str e = {}) {
  String expected;
  Str parts[] = {a, b, c, d, e};
  for (Str s : parts) {
    if (!s.len()) continue;
    if (expected.len()) expected.append(' ');
    expected.append(s);
  }
  EXPECT_EQ(actual, expected.str());
}

template<class V, usize N> static void check_variants(Str (*get)(V), Str base, const Str (&variants)[N]) {
  for (usize i = 0; i < N; ++i) expect_join(get((V)i), base, variants[i]);
}
template<class V, class S, usize N, usize M>
static void check_sizes(Str (*get)(V, S), Str base, const Str (&variants)[N], const Str (&sizes)[M],
                        Str tail = {}, Str end = {}) {
  for (usize v = 0; v < N; ++v)
    for (usize s = 0; s < M; ++s) expect_join(get((V)v, (S)s), base, variants[v], sizes[s], tail, end);
}

TEST(ui_literal_classes_match_every_runtime_combination) {
  check_variants(alert_classes, kAlertBase, kAlertVariants);
  check_variants(badge_classes, kBadgeBase, kBadgeVariants);
  check_variants(bubble_classes, kBubbleBase, kBubbleVariants);
  expect_join(button_group_classes(Orientation::Horizontal), kButtonGroup, kButtonGroupOrientations[0]);
  expect_join(button_group_classes(Orientation::Unset), kButtonGroup, kButtonGroupOrientations[0]);
  expect_join(button_group_classes(Orientation::Vertical), kButtonGroup, kButtonGroupOrientations[1]);
  check_variants(callout_classes, kCalloutBase, kCalloutVariants);
  check_variants(callout_icon_classes, kCalloutIconBase, kCalloutIconVariants);
  check_variants(c::callout_custom_icon_classes, kCalloutIconBase, kCalloutCustomIconVariants);
  check_variants(empty_media_classes, kEmptyMediaBase, kEmptyMediaVariants);
  check_variants(field_classes, kFieldBase, kFieldOrientations);
  check_variants(c::input_group_addon_classes, kInputGroupAddon, kInputGroupAddonAligns);
  check_variants(item_media_classes, kItemMediaBase, kItemMediaVariants);
  check_variants(marker_classes, kMarkerBase, kMarkerVariants);
  check_variants(c::tabs_list_classes, kTabsListBase, kTabsListVariants);
  check_sizes(button_classes, kButtonBase, kButtonVariants, kButtonSizes);
  check_sizes(item_classes, kItemBase, kItemVariants, kItemSizes);
  check_sizes(toggle_classes, kToggleBase, kToggleVariants, kToggleSizes);
  check_sizes(c::toggle_group_item_classes, c::kToggleGroupItemBase, c::kToggleGroupItemVariants, c::kToggleGroupItemSizes,
              kToggleGroupItem, kToggleGroupItemSpacing);
  for (usize v = 0; v < IW_COUNT(kButtonVariants); ++v)
    expect_join(c::calendar_nav_classes((ButtonVariant)v), kButtonBase, kButtonVariants[v],
                kButtonSizes[(u32)ButtonSize::Default], c::kCalendarNavButton);
  expect_join(c::calendar_day_button_classes(), kButtonBase, kButtonVariants[(u32)ButtonVariant::Ghost],
              kButtonSizes[(u32)ButtonSize::Icon], c::kCalendarDayButton);
  expect_join(field_label_classes(), kLabel, kFieldLabel);
  expect_join(scroll_area_viewport_classes(), kScrollAreaViewport, kScrollAreaRails);

  for (u32 a = 0; a < 2; ++a) {
    expect_join(vl::kTableCells[a], vl::kTableCell, vl::kTableCellAlign[a]);
    expect_join(vl::kTableCellsFill[a], vl::kTableCell, vl::kTableFill, vl::kTableCellAlign[a]);
    expect_join(vl::kTableRows[a], vl::kTableRow, vl::kTableRowHeight[a]);
    expect_join(c::kCaptionContrastButtons[a], a ? kTitleBarButton10 : kTitleBarButton, c::kCaptionContrast);
    expect_join(c::kCaptionContrastClose[a], a ? kTitleBarClose10 : kTitleBarClose, c::kCaptionContrast);
    for (u32 b = 0; b < 2; ++b) {
      expect_join(c::kCaptionStrips[a][b], kTitleBarButtons, c::kCaptionStripBg[a], c::kCaptionStripFg[b]);
      expect_join(vl::kTableHeads[a][b], vl::kTableHead, vl::kTableHeadAlign[a], vl::kTableHeadSort[b]);
      expect_join(vl::kTableHeadsFill[a][b], vl::kTableHead, vl::kTableFill, vl::kTableHeadAlign[a],
                  vl::kTableHeadSort[b]);
    }
  }
}

TEST(ui_literal_classes_on_rendered_elements) {
  testing::Screen screen;
  screen.mount(+[]() {
    for (u32 v = 0; v < (u32)ButtonVariant::Count; ++v)
      for (u32 s = 0; s < (u32)InputGroupButtonSize::Count; ++s) {
        auto* el = static_cast<ElementNode*>(InputGroupButton({.variant = (ButtonVariant)v, .size = (InputGroupButtonSize)s}));
        expect_join(el->classes, kButtonBase, kButtonVariants[v], kButtonSizes[(u32)ButtonSize::Default],
                    kInputGroupButton, kInputGroupButtonSizes[s]);
        EXPECT(el->classes.ptr == kInputGroupButtonClasses(v, s).ptr);
      }
    for (u32 side = 0; side < (u32)BubbleReactionsSide::Count; ++side)
      for (u32 align = 0; align < (u32)BubbleAlign::Count; ++align) {
        auto* el = static_cast<ElementNode*>(BubbleReactions({.align = (BubbleAlign)align, .side = (BubbleReactionsSide)side}));
        expect_join(el->classes, kBubbleReactionsBase, kBubbleReactionsSide[side], kBubbleReactionsAlign[align]);
      }
    return div("", Progress({})->test_id("progress"), NativeSelect({}));
  });
  auto* progress = screen.get_by_test_id("progress");
  auto* trigger = screen.get_by_role(testing::Role::Combobox);
  REQUIRE(progress && progress->first && trigger);
  expect_join(progress->first->classes, kProgressIndicator, "translate-x-(--progress-x)");
  expect_join(trigger->classes, kNativeSelectUserAgent, kNativeSelect);

  for (u32 weeks = 0; weeks < 2; ++weeks) {
    testing::Screen calendar;
    calendar.mount(Calendar, CalendarProps{.month = {2025, 6, 1}, .show_week_number = weeks != 0, .today = {2025, 6, 12}});
    Element* day = calendar.get_by_role(testing::Role::GridCell, "Tuesday, June 3rd, 2025");
    REQUIRE(day);
    expect_join(day->classes, c::kCalendarDay, weeks ? c::kCalendarDayFirstWithWeekNumber : c::kCalendarDayFirst);
  }
}

TEST(ui_numeric_attributes_cover_byte_and_full_width_values) {
  for (u32 i = 0; i < 256; ++i) {
    char decimal[4];
    int n = snprintf(decimal, sizeof decimal, "%u", i);
    EXPECT_EQ(c::byte_decimal((u8)i), Str(decimal, (usize)n));
  }
  testing::Screen screen;
  screen.mount(+[]() {
    return Input({.max_length = 0xffffffffu})->test_id("large");
  });
  auto* input = screen.get_by_test_id("large");
  REQUIRE(input && find_attr(input, "maxlength"));
  EXPECT_EQ(find_attr(input, "maxlength")->value, "4294967295");
}
}  // namespace iw::ui::test_class_literals
