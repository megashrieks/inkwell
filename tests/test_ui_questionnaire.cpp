#include "test.h"
#include "ui/components/form.h"
#include "ui/components/questionnaire.h"
#include "ui/testing.h"

namespace iw::ui::test_questionnaire {
using namespace components;
using platform::Key;
using testing::Role;

TEST(ui_questionnaire_submits_current_answers_only_on_activation) {
  struct Result { int count; bool grid, labels; } result{};
  testing::Screen s;
  s.mount(+[](Result* const& out) {
    auto grid = use_state(false), labels = use_state(false);
    return Questionnaire({.on_submit = [out, grid, labels] { *out = {out->count + 1, grid.get(), labels.get()}; },
                              .submit_label = "Apply"},
        Checkbox({.checked = grid.get(), .label = "Grid", .on_checked_change = [grid](bool on) { grid.set(on); }}),
        Checkbox({.checked = labels.get(), .label = "Labels", .on_checked_change = [labels](bool on) { labels.set(on); }}));
  }, &result);
  auto* grid = s.get_by_role(Role::Checkbox, "Grid");
  auto* labels = s.get_by_role(Role::Checkbox, "Labels");
  auto* submit = s.get_by_role(Role::Button, "Apply");
  REQUIRE(grid && labels && submit);
  s.focus(grid);
  s.key(Key::Space);
  s.tab();
  s.tab();
  EXPECT_EQ(result.count, 0);
  s.key(Key::Enter);
  EXPECT(result.count == 1 && result.grid && !result.labels);
  s.click(labels);
  EXPECT_EQ(result.count, 1);
  s.click(submit);
  EXPECT(result.count == 2 && result.grid && result.labels);
}

#if IW_DEBUG
TEST(ui_questionnaire_missing_submit_warns_once_per_mount) {
  StateHandle<int> stage;
  auto before = components::detail::questionnaire_missing_submits;
  testing::Screen s;
  s.mount(+[](StateHandle<int>* const& handle) {
    *handle = use_state(0);
    int step = handle->get();
    return step == 2 ? div("") : Questionnaire({}, txt("", step ? Str("Second") : Str("First")));
  }, &stage);
  EXPECT(testing::is_disabled(s.get_by_role(Role::Button, "Submit")));
  EXPECT_EQ(components::detail::questionnaire_missing_submits, before + 1);
  stage.set(1);
  s.act();
  EXPECT_EQ(components::detail::questionnaire_missing_submits, before + 1);
  stage.set(2);
  s.act();
  stage.set(3);
  s.act();
  EXPECT_EQ(components::detail::questionnaire_missing_submits, before + 2);
}
#endif
}  // namespace iw::ui::test_questionnaire
