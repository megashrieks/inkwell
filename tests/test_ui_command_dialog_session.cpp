#include "test.h"
#include "ui/components/command.h"
#include "ui/testing.h"

namespace iw::ui::test_command_dialog_session {
using namespace components;
using platform::Key;
using testing::Role;

TEST(ui_command_dialog_session_consumed_before_frame) {
  const Key dismissals[] = {Key::Escape, Key::Enter};
  for (Key first : dismissals) {
    u32 calls = 0;
    testing::Screen s;
    s.mount(+[](u32* const& count) -> Node* {
      CommandItem row{"Run", {}};
      return CommandDialog({.command = {.items = {&row, 1}, .on_select = [count](u32) { ++*count; }}});
    }, &calls);
    s.click(s.get_by_role(Role::Button, "Open commands"));
    REQUIRE(s.doc.focus == s.get_by_role(Role::Combobox));
    s.rt.input({.kind = platform::EventKind::KeyDown, .key = first});
    s.rt.input({.kind = platform::EventKind::KeyDown, .key = Key::Enter});
    EXPECT_EQ(calls, first == Key::Escape ? 0u : 1u);
  }
}
}  // namespace iw::ui::test_command_dialog_session
