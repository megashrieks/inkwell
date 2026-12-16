#include "test.h"
#include "../apps/gallery/combobox_page.h"
#include "ui/testing.h"

namespace iw::ui::test_gallery_combobox {
using platform::Key;
using testing::Role;

TEST(gallery_combobox_filter_choose_and_reopen) {
  testing::Screen s;
  s.mount(gallery::ComboboxPage);
  auto* trigger = s.get_by_role(Role::Button, "Choose workspace");
  s.focus(trigger);
  s.key(Key::Enter);
  auto* input = s.query_by_role(Role::Combobox, "Filter workspaces");
  REQUIRE(input && s.doc.focus == input);
  s.type(input, "TEAM");
  EXPECT(!s.query_by_role(Role::Option, "Personal notes"));
  auto* design = s.get_by_role(Role::Option, "Team design");
  EXPECT_EQ(find_attr(input, "aria-activedescendant")->value, find_attr(design, "id")->value);
  s.key(Key::Down);
  s.key(Key::Enter);
  REQUIRE(s.doc.focus == s.get_by_role(Role::Button, "Team research"));
  s.key(Key::Space);
  input = s.query_by_role(Role::Combobox, "Filter workspaces");
  REQUIRE(input && s.doc.focus == input);
  EXPECT_EQ(testing::value(input), "");
  EXPECT(s.query_by_role(Role::Option, "Personal notes"));
  s.type(input, "missing");
  EXPECT(s.query_by_text("No matching workspaces."));
  s.key(Key::Enter);
  EXPECT(s.doc.focus == input);
  s.key(Key::Escape);
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Team research"));
}

TEST(gallery_combobox_tab_skips_exiting_editor) {
  testing::Screen s({.animate = true});
  s.mount(gallery::workspace_picker::Picker);
  auto* trigger = s.get_by_role(Role::Button, "Choose workspace");
  s.click(trigger);
  s.advance(200);
  auto* input = s.get_by_role(Role::Combobox);
  auto* popup = s.get_by_role(Role::Dialog);
  REQUIRE(s.doc.focus == input);
  s.key(Key::Escape);
  REQUIRE(s.doc.focus == trigger);
  REQUIRE(s.query_by_role(Role::Dialog) == popup);
  s.key(Key::Tab);
  EXPECT(s.doc.focus == trigger);
  s.advance(200);
  EXPECT(!s.query_by_role(Role::Dialog));
}

TEST(gallery_combobox_cancel_before_frame_cannot_select) {
  testing::Screen s;
  s.mount(gallery::ComboboxPage);
  auto* trigger = s.get_by_role(Role::Button, "Choose workspace");
  s.click(trigger);
  REQUIRE(s.doc.focus == s.get_by_role(Role::Combobox));
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = Key::Escape});
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = Key::Enter});
  s.act();
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Choose workspace"));
}
}  // namespace iw::ui::test_gallery_combobox
