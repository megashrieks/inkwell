// The Theme Picker (ui/components/theme_picker.h): filtering, previews, commits and restores, the
// mode control, the bounded rows, and the allocations of a warm preview.
#include "test.h"
#include "ui/components/dialog.h"
#include "ui/components/theme_picker.h"
#include "ui/testing.h"

namespace iw::ui::test_theme_picker {
using namespace components;
using platform::Key;
using testing::Role;
using testing::Screen;

static u32 commits, mode_changes;
static const ThemeRow* saved;
static ThemeMode saved_mode;

static Node* Picker() {
  return ThemePicker({.on_value_change = [](const ThemeRow& r) { commits++; saved = &r; },
                          .on_mode_change = [](ThemeMode mode) { mode_changes++; saved_mode = mode; }});
}

// Light mode, so Blue's swatches show its light row whatever the system says.
static void start(Screen& s, Node* (*page)() = Picker) {
  commits = mode_changes = 0;
  saved = nullptr;
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
  s.rt.theme.set_mode(ThemeMode::Light);
  s.mount(page);
}

static Str attr(const Element* el, Str name) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a ? a->value : Str("(none)");
}

// The previewed row: the option with aria-selected="true".
static Element* cursor_row(Screen& s) {
  Array<Element*> options = s.query_all_by_role(Role::Option);
  for (u32 i = 0; i < options.len; i++)
    if (attr(options[i], "aria-selected") == "true") return options[i];
  return nullptr;
}

static bool shows(Screen& s, const char* id) { return &s.rt.theme.row() == theme_find(cstr(id)); }

TEST(ui_theme_picker_filters_and_previews) {
  Screen s;
  start(s);
  Element* input = s.get_by_role(Role::Combobox, "Search themes");
  REQUIRE(input);
  EXPECT(shows(s, "inkwell"));
  EXPECT_EQ(s.query_all_by_text("Light and dark (43)").len >= 1, true);

  // "li" no longer matches Inkwell: the first match shows, and the input keeps the focus.
  s.type(input, "li");
  EXPECT(shows(s, "graphite-lime"));
  EXPECT(s.doc.focus == input);
  EXPECT_EQ(s.query_all_by_role(Role::Option).len, 13u);
  Element* row = cursor_row(s);
  REQUIRE(row);
  EXPECT_EQ(testing::accessible_name(row).str(), "Graphite Lime");
  EXPECT_EQ(attr(input, "aria-activedescendant"), attr(row, "id"));
  EXPECT_EQ(attr(row, "aria-posinset"), "1");
  EXPECT_EQ(attr(row, "aria-setsize"), "13");
  // The shown theme still matches "lime": it stays.
  s.type(input, "me");
  EXPECT(shows(s, "graphite-lime"));
  EXPECT_EQ(s.query_all_by_role(Role::Option).len, 11u);
  EXPECT_EQ(s.query_all_by_text("Dark only (9)").len >= 1, true);
  EXPECT_EQ(s.query_all_by_text("Light only (2)").len >= 1, true);
  EXPECT_EQ(s.query_all_by_text("Light and dark", testing::Match::Substring).len, 0u);

  // Arrows preview; nothing is committed and Escape puts Inkwell back.
  s.key(Key::Down);
  EXPECT(shows(s, "charcoal-lime"));
  s.key(Key::End);
  EXPECT(shows(s, "celadon-lime"));
  EXPECT_EQ(testing::accessible_name(cursor_row(s)).str(), "Celadon Lime");
  s.key(Key::Home);
  EXPECT(shows(s, "graphite-lime"));
  EXPECT_EQ(commits, 0u);
  s.key(Key::Escape);
  EXPECT(shows(s, "inkwell"));
  EXPECT(!cursor_row(s));
  EXPECT_EQ(attr(input, "aria-activedescendant"), "(none)");

  // Enter commits the preview: the callback hears it, the row is current and Escape keeps it.
  s.key(Key::Down);
  EXPECT(shows(s, "graphite-lime"));
  s.key(Key::Enter);
  EXPECT_EQ(commits, 1u);
  EXPECT(saved == theme_find("graphite-lime"));
  EXPECT_EQ(attr(cursor_row(s), "aria-current"), "true");
  s.key(Key::Escape);
  EXPECT(shows(s, "graphite-lime"));
  EXPECT_EQ(commits, 1u);

  // No match: the status says so and the window keeps its theme.
  s.type(input, "zz");
  EXPECT_EQ(s.query_all_by_role(Role::Option).len, 0u);
  Element* status = s.query_by_role(Role::Status);
  REQUIRE(status);
  EXPECT_EQ(testing::text_content(status).str(), "No themes match");
  EXPECT(shows(s, "graphite-lime"));
  s.key(Key::Down);
  s.key(Key::Enter);
  EXPECT_EQ(commits, 1u);
}

TEST(ui_theme_picker_click_commits_and_keeps_the_focus) {
  Screen s;
  start(s);
  Element* input = s.get_by_role(Role::Combobox, "Search themes");
  s.type(input, "blue");
  EXPECT(shows(s, "trench-blue"));
  Element* blue = s.get_by_role(Role::Option, "Blue");
  REQUIRE(blue);
  // Blue's swatches show its light row in Light mode: background, primary, foreground.
  Element* chip = blue->first;
  REQUIRE(chip && chip->first && chip->first->next && chip->last);
  EXPECT_EQ(chip->first->style->background, rgb(0xFAFAFA));
  EXPECT_EQ(chip->first->next->style->background, rgb(0x2563EB));
  EXPECT_EQ(chip->last->style->background, rgb(0x09090B));
  s.click(blue);
  EXPECT(shows(s, "blue"));
  EXPECT_EQ(commits, 1u);
  EXPECT(saved == theme_find("blue"));
  EXPECT(s.doc.focus == input);
  EXPECT_EQ(attr(s.get_by_role(Role::Option, "Blue"), "aria-current"), "true");
  // A header is not a theme (the pinned copy covers the list's own header row).
  Array<Element*> headers = s.query_all_by_text("Light and dark (7)");
  REQUIRE(headers.len == 2);
  s.click(headers[1]);
  EXPECT_EQ(commits, 1u);
  EXPECT(shows(s, "blue"));
}

static StateHandle<bool> mounted;
static Node* Toggled() {
  mounted = use_state(true);
  return div("", mounted.get() ? Picker() : nullptr);
}

TEST(ui_theme_picker_unmount_restores_and_outside_rows_commit) {
  Screen s;
  start(s, Toggled);
  s.type(s.get_by_role(Role::Combobox), "lime");
  EXPECT(shows(s, "graphite-lime"));
  mounted.set(false);
  s.act();
  EXPECT(!s.query_by_role(Role::Combobox));
  EXPECT(shows(s, "inkwell"));
  EXPECT_EQ(commits, 0u);

  // A row set elsewhere is the committed one: current, in view, and what Escape keeps.
  mounted.set(true);
  s.act();
  s.rt.theme.set_row(*theme_find("chalk-teal"));
  s.act();
  s.act();  // the list scrolls the row into view after layout
  Element* teal = s.query_by_role(Role::Option, "Chalk Teal");
  REQUIRE(teal);
  EXPECT_EQ(attr(teal, "aria-current"), "true");
  EXPECT_EQ(attr(teal, "aria-selected"), "true");
  s.focus(s.get_by_role(Role::Combobox));
  s.key(Key::Escape);
  EXPECT(shows(s, "chalk-teal"));
  s.key(Key::Down);
  EXPECT(shows(s, "chalk-sky"));
  mounted.set(false);
  s.act();
  EXPECT(shows(s, "chalk-teal"));
  EXPECT_EQ(commits, 0u);
}

TEST(ui_theme_picker_mode_control) {
  Screen s;
  start(s);
  Element* light = s.get_by_role(Role::Radio, "Light");
  Element* dark = s.get_by_role(Role::Radio, "Dark");
  REQUIRE(light && dark && s.get_by_role(Role::Radio, "System"));
  EXPECT_EQ(attr(light, "aria-checked"), "true");
  EXPECT_EQ(attr(dark, "disabled"), "(none)");
  s.click(dark);
  EXPECT(s.rt.theme.mode() == ThemeMode::Dark);
  EXPECT(s.rt.theme.dark());
  EXPECT_EQ(mode_changes, 1u);
  EXPECT(saved_mode == ThemeMode::Dark);
  EXPECT_EQ(attr(s.get_by_role(Role::Radio, "Dark"), "aria-checked"), "true");
  // The pressed item again changes nothing.
  s.click(s.get_by_role(Role::Radio, "Dark"));
  EXPECT_EQ(mode_changes, 1u);
  // A theme with one mode: the control is disabled beside a hint, and the mode stays.
  Element* input = s.get_by_role(Role::Combobox);
  s.type(input, "graphite lime");
  EXPECT(shows(s, "graphite-lime"));
  EXPECT(s.query_by_text("Graphite Lime has only a dark mode"));
  EXPECT(attr(s.get_by_role(Role::Radio, "Light"), "disabled") != "(none)");
  EXPECT(s.rt.theme.mode() == ThemeMode::Dark);
  s.rt.theme.set_row(*theme_find("chalk-teal"));
  s.act();
  EXPECT(s.query_by_text("Chalk Teal has only a light mode"));
  // Single-mode theme reflects its only mode as checked without mutating the user's saved mode.
  EXPECT_EQ(attr(s.get_by_role(Role::Radio, "Light"), "aria-checked"), "true");
  EXPECT_EQ(attr(s.get_by_role(Role::Radio, "Dark"), "aria-checked"), "false");
  EXPECT(s.rt.theme.mode() == ThemeMode::Dark);
  s.rt.theme.set_row(themes()[0]);
  s.act();
  EXPECT(!s.query_by_text("has only a", testing::Match::Substring));
  EXPECT_EQ(attr(s.get_by_role(Role::Radio, "Light"), "disabled"), "(none)");
  EXPECT_EQ(attr(s.get_by_role(Role::Radio, "Dark"), "aria-checked"), "true");
}

TEST(ui_theme_picker_renders_a_window_of_rows) {
  Screen s;
  start(s);
  u32 rendered = s.query_all_by_role(Role::Option).len;
  EXPECTF(rendered > 8 && rendered < 40, "%u of 205 theme rows rendered", rendered);
  if (test::verbose()) printf("  %u of 205 theme rows rendered\n", rendered);
  s.focus(s.get_by_role(Role::Combobox));
  s.key(Key::End);
  s.act();
  EXPECT(shows(s, "celadon-gray"));
  EXPECT(s.query_by_role(Role::Option, "Celadon Gray"));
  EXPECT(!s.query_by_role(Role::Option, "Inkwell"));
  rendered = s.query_all_by_role(Role::Option).len;
  EXPECTF(rendered > 8 && rendered < 40, "%u of 205 theme rows rendered", rendered);
}

TEST(ui_theme_picker_warm_preview_allocates_nothing) {
  Screen s;
  start(s);
  s.focus(s.get_by_role(Role::Combobox));
  auto press = [&](Key key) {
    s.rt.input({.kind = platform::EventKind::KeyDown, .key = key, .time = s.clock});
    s.act();
    s.rt.input({.kind = platform::EventKind::KeyUp, .key = key, .time = s.clock});
    s.act();
  };
  for (u32 i = 0; i < 3; i++) press(i & 1 ? Key::Up : Key::Down);
  press(Key::Up);
  EXPECT(shows(s, "inkwell"));
  u64 allocs = heap_alloc_count();
  press(Key::Down);
  press(Key::Up);
  allocs = heap_alloc_count() - allocs;
  EXPECT_EQ(allocs, (u64)0);
  EXPECT(shows(s, "inkwell"));
}

TEST(ui_theme_picker_screen_destroyed_during_a_preview) {
  {
    Screen s;
    start(s);
    s.type(s.get_by_role(Role::Combobox), "lime");
    EXPECT(shows(s, "graphite-lime"));
  }
  EXPECT_EQ(commits, 0u);
}

static Node* InDialog() {
  return Dialog({}, DialogTrigger({}, "Change theme"), DialogContent({}, DialogTitle({}, "Theme"), Picker()));
}

TEST(ui_theme_picker_escape_also_closes_its_dialog) {
  Screen s;
  start(s, InDialog);
  s.click(s.get_by_role(Role::Button, "Change theme"));
  REQUIRE(s.query_by_role(Role::Dialog, "Theme"));
  s.type(s.get_by_role(Role::Combobox), "lime");
  EXPECT(shows(s, "graphite-lime"));
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(shows(s, "inkwell"));
  EXPECT_EQ(commits, 0u);
}

#if IW_DEBUG
TEST(ui_theme_picker_without_a_runtime_warns) {
  static u32 warnings;
  warnings = 0;
  auto previous = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "ThemePicker needs a Runtime") && strstr(msg, "testing::Screen")) ++warnings;
  };
  Document doc;
  Ui ui;
  ui.mount(&doc, +[]() { return div("", ThemePicker({})); });
  ui.render();
  iw_test_log_observer = previous;
  EXPECT_EQ(warnings, 1u);
}
#endif

}  // namespace iw::ui::test_theme_picker
