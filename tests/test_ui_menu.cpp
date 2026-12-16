// The menu core and DropdownMenu (ui/components/menu.h) on the real pipeline: trigger attributes,
// opening from the pointer and the keyboard, roving focus (arrows, Home/End, loop, disabled items
// skipped), typeahead, selection (click, Enter/Space, release-to-select, checkbox and radio items),
// dismissal and the focus going back, submenus (hover delay, keys, the safe triangle), unmounting
// while open, controlled state, steady-state allocations, and the gallery's examples. ContextMenu
// (the same core at the pointer): right click, the keyboard, placement, focus return, nesting.
#include "test.h"
#include "menu_ellipsis_fixture.h"
#include "base/memory.h"
#include "platform/cocoa_pointer_internal.h"
#include "ui/components/components.h"
#include "ui/testing.h"
#include "ui/footprint.h"
#include "text/text_layout.h"
#include "text/label_store.h"
#include "../apps/gallery/gallery_app.h"

#include <stdio.h>

namespace iw::ui::test_menu {

using namespace components;
using platform::Key;
using testing::Role;
using testing::Screen;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

static Str attr_of(const Element* el, Str name) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a ? a->value : Str("(none)");
}

static V2 center_of(Rect r) { return {(r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2}; }

static void expect_classes_compile(Slice<const Str> all) {
  for (Str c : all) {
    const ClassSet* s = classes_compile(c);
    EXPECTF(s->unknown == 0 && s->unsupported == 0, "%.*s: %u unknown, %u unsupported", (int)c.len(), c.ptr,
            (unsigned)s->unknown, (unsigned)s->unsupported);
  }
}

TEST(ui_menu_classes_compile) {
  const Str all[] = {kDropdownMenuContent,   kDropdownMenuSubContent, kDropdownMenuItem, kDropdownMenuCheckboxItem,
                     kDropdownMenuLabel,     kDropdownMenuSubTrigger, kDropdownMenuSubChevron, kMenuSeparator,
                     kMenuShortcut,          kMenuItemIndicator};
  expect_classes_compile(Slice<const Str>(all, IW_COUNT(all)));
}

// ---------------------------------------------------------------------------------------------
// The test menu

struct Log {
  u32 profile = 0, billing = 0, settings = 0, log_out = 0, email = 0, page = 0;
  u32 open_changes = 0;
  bool last_open = false;
  bool status_bar = true;
  bool indeterminate = false;
  String position;
  Str pos() const { return position.len() ? position.str() : Str("bottom"); }
  bool keep_open = false;  // Profile's on_select prevents the close
  bool unmount_on_select = false;  // Profile's on_select unmounts the whole menu
  bool sub_disabled = false;       // "Invite users" is disabled
  u32 page_moves = 0;              // pointer moves the Page button got
  Element* capture_on_open = nullptr;  // on_open_change(true) captures the pointer here
  Document* doc = nullptr;
};
static Log g;
static StateHandle<bool> g_mounted;
static StateHandle<u32> g_tick;  // the page renders again (the props read g)

static void rerender() { g_tick.set(g_tick.get() + 1); }

struct MenuPageProps {
  bool modal = true;
  bool loop = false;
  overlay::Controlled<bool> open;
};

static Node* MenuPage(const MenuPageProps& p) {
  g_mounted = use_state(true);
  g_tick = use_state(0u);
  Node* menu =
      !g_mounted.get()
          ? nullptr
          : DropdownMenu({.open = p.open,
                          .on_open_change =
                              [](bool open) {
                                g.open_changes++;
                                g.last_open = open;
                                if (open && g.capture_on_open) set_pointer_capture(g.doc, g.capture_on_open);
                              },
                          .modal = p.modal},
                         DropdownMenuTrigger({},
                                             el(Tag::Button, "absolute top-[100px] left-[100px] h-9 w-28",
                                                   el(Tag::Span, "block h-6 w-10", "Open")->test_id("trigger-label"))),
                         DropdownMenuContent({.classes = "w-56", .align = overlay::AnchoredAlign::Start, .loop = p.loop},
                                             DropdownMenuLabel({}, "My Account"),
                                             DropdownMenuGroup({},
                                                 DropdownMenuItem({.on_select =
                                                                       [](Event& e) {
                                                                         g.profile++;
                                                                         if (g.keep_open) e.prevent_default();
                                                                         if (g.unmount_on_select) g_mounted.set(false);
                                                                       }},
                                                                  "Profile", DropdownMenuShortcut({}, "Shift+P")),
                                                 DropdownMenuItem({.on_select = [](Event&) { g.billing++; }}, "Billing"),
                                                 DropdownMenuItem({.disabled = true}, "API"),
                                                 DropdownMenuItem({.on_select = [](Event&) { g.settings++; }}, "Settings")),
                                             DropdownMenuSeparator({}),
                                             DropdownMenuCheckboxItem({.checked = g.status_bar,
                                                                       .indeterminate = g.indeterminate,
                                                                       .on_checked_change =
                                                                           [](bool v) {
                                                                             g.status_bar = v;
                                                                             g.indeterminate = false;
                                                                             rerender();
                                                                           }},
                                                                      "Status Bar"),
                                             DropdownMenuRadioGroup({.value = g.pos(), .on_value_change =
                                                                         [](Str v) {
                                                                           g.position.clear();
                                                                           g.position.append(v);
                                                                           rerender();
                                                                         }},
                                                                    DropdownMenuRadioItem({.value = "top"}, "Top"),
                                                                    DropdownMenuRadioItem({.value = "bottom"}, "Bottom")),
                                             DropdownMenuSeparator({}),
                                             DropdownMenuSub({},
                                                 DropdownMenuSubTrigger({.disabled = g.sub_disabled}, "Invite users"),
                                                 DropdownMenuSubContent({},
                                                     DropdownMenuItem({.on_select = [](Event&) { g.email++; }}, "Email"),
                                                     DropdownMenuItem({}, "Message"),
                                                     DropdownMenuItem({}, "More"))),
                                             DropdownMenuItem({.on_select = [](Event&) { g.log_out++; }}, "Log out")));
  return div("relative h-[768px] w-full",
                el(Tag::Button, "absolute top-[20px] left-[600px] h-8 w-24", "Page")
                    ->on_click([] { g.page++; })
                    ->on(EventType::PointerMove, [](Event&) { g.page_moves++; }),
                menu);
}

static Element* open_menu(Screen& s, const MenuPageProps& p = {}) {
  g = Log{};
  route(s);
  s.mount(MenuPage, p);
  s.click(s.get_by_role(Role::Button, "Open"));
  return s.query_by_role(Role::Menu);
}

static Element* item(Screen& s, Str name) { return s.get_by_role(Role::MenuItem, name, testing::Match::Substring); }

// ---------------------------------------------------------------------------------------------
// Opening and the trigger

TEST(ui_menu_trigger_attributes_and_pointer_open) {
  Screen s;
  g = Log{};
  route(s);
  s.mount(MenuPage, MenuPageProps{});
  Element* trigger = s.get_by_role(Role::Button, "Open");
  EXPECT_EQ(attr_of(trigger, "aria-haspopup"), "menu");
  EXPECT_EQ(attr_of(trigger, "aria-expanded"), "false");
  EXPECT_EQ(attr_of(trigger, "data-state"), "closed");
  EXPECT_EQ(attr_of(trigger, "data-slot"), "dropdown-menu-trigger");
  EXPECT(!s.query_by_role(Role::Menu));
  s.click(trigger);
  Element* menu = s.get_by_role(Role::Menu);
  REQUIRE(menu);
  EXPECT_EQ(g.open_changes, 1u);
  EXPECT(g.last_open);
  EXPECT_EQ(attr_of(trigger, "aria-expanded"), "true");
  EXPECT_EQ(attr_of(trigger, "data-state"), "open");
  EXPECT_EQ(attr_of(trigger, "aria-controls"), attr_of(menu, "id"));
  EXPECT_EQ(attr_of(menu, "aria-labelledby"), attr_of(trigger, "id"));
  EXPECT_EQ(attr_of(menu, "data-slot"), "dropdown-menu-content");
  EXPECT_EQ(attr_of(menu, "aria-orientation"), "vertical");
  EXPECT_EQ(attr_of(menu->parent->parent, "data-slot"), "dropdown-menu-portal");
  // Pointer open: the content takes the focus, no item highlighted.
  EXPECT(s.doc.focus == menu);
  // Below the trigger, aligned to its start.
  Rect t = s.box(trigger), c = s.box(menu);
  EXPECT_NEAR(c.y0, t.y1 + 4, 0.01);
  EXPECT_NEAR(c.x0, t.x0, 0.5);
  // Parts.
  Element* profile = item(s, "Profile");
  EXPECT_EQ(attr_of(profile, "data-slot"), "dropdown-menu-item");
  EXPECT_EQ(attr_of(profile, "data-variant"), "default");
  EXPECT_EQ(attr_of(item(s, "API"), "aria-disabled"), "true");
  EXPECT_EQ(s.query_all_by_role(Role::Separator).len, 2u);
  EXPECT_EQ(attr_of(s.get_by_role(Role::MenuItemCheckbox, "Status Bar"), "aria-checked"), "true");
  EXPECT_EQ(attr_of(s.get_by_role(Role::MenuItemRadio, "Bottom"), "aria-checked"), "true");
  EXPECT_EQ(attr_of(s.get_by_role(Role::MenuItemRadio, "Top"), "aria-checked"), "false");
  Element* sub = item(s, "Invite users");
  EXPECT_EQ(attr_of(sub, "aria-haspopup"), "menu");
  EXPECT_EQ(attr_of(sub, "aria-expanded"), "false");
  EXPECT_EQ(attr_of(sub, "data-slot"), "dropdown-menu-sub-trigger");
  // The trigger toggles it closed.
  s.click(trigger);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT_EQ(g.open_changes, 2u);
  EXPECT(s.doc.focus == trigger);
}

TEST(ui_menu_keyboard_open_focuses_the_first_item) {
  const Key keys[] = {Key::Enter, Key::Space, Key::Down};
  for (Key k : keys) {
    Screen s;
    g = Log{};
    route(s);
    s.mount(MenuPage, MenuPageProps{});
    Element* trigger = s.get_by_role(Role::Button, "Open");
    s.focus(trigger);
    s.key(k);
    REQUIRE(s.query_by_role(Role::Menu));
    EXPECT(s.doc.focus == item(s, "Profile"));
    s.key(Key::Escape);
    EXPECT(!s.query_by_role(Role::Menu));
    EXPECT(s.doc.focus == trigger);
  }
}

// ---------------------------------------------------------------------------------------------
// Roving focus and typeahead

TEST(ui_menu_arrows_home_end_skip_disabled_items) {
  Screen s;
  Element* menu = open_menu(s);
  REQUIRE(menu);
  s.key(Key::Down);  // from the content: the first item
  EXPECT(s.doc.focus == item(s, "Profile"));
  s.key(Key::Down);
  EXPECT(s.doc.focus == item(s, "Billing"));
  s.key(Key::Down);  // API is disabled
  EXPECT(s.doc.focus == item(s, "Settings"));
  s.key(Key::Up);
  EXPECT(s.doc.focus == item(s, "Billing"));
  s.key(Key::End);
  EXPECT(s.doc.focus == item(s, "Log out"));
  s.key(Key::Down);  // no loop: stays
  EXPECT(s.doc.focus == item(s, "Log out"));
  s.key(Key::Up);
  EXPECT(s.doc.focus == item(s, "Invite users"));
  s.key(Key::Home);
  EXPECT(s.doc.focus == item(s, "Profile"));
  s.key(Key::Up);
  EXPECT(s.doc.focus == item(s, "Profile"));
  // Tab is not a menu key: the focus stays in the open menu.
  s.tab();
  EXPECT(s.doc.focus == item(s, "Profile"));
  EXPECT(s.query_by_role(Role::Menu));
}

TEST(ui_menu_loop_wraps_around) {
  Screen s;
  REQUIRE(open_menu(s, {.loop = true}));
  s.key(Key::Up);  // from the content: the last item
  EXPECT(s.doc.focus == item(s, "Log out"));
  s.key(Key::Down);
  EXPECT(s.doc.focus == item(s, "Profile"));
  s.key(Key::Up);
  EXPECT(s.doc.focus == item(s, "Log out"));
}

static void type_char(Screen& s, Str ch) {
  Event e;
  e.type = EventType::Text;
  e.target = s.doc.focus;
  e.text = ch;
  s.dispatch(e);
  s.act();
}

TEST(ui_menu_typeahead) {
  Screen s;
  REQUIRE(open_menu(s));
  type_char(s, "b");
  EXPECT(s.doc.focus == item(s, "Billing"));
  s.advance(1100);
  type_char(s, "s");
  EXPECT(s.doc.focus == item(s, "Settings"));
  type_char(s, "s");  // the same letter again: the next match
  EXPECT(s.doc.focus == s.get_by_role(Role::MenuItemCheckbox, "Status Bar"));
  s.advance(1100);
  type_char(s, "a");  // only API starts with a, and it is disabled
  EXPECT(s.doc.focus == s.get_by_role(Role::MenuItemCheckbox, "Status Bar"));
  s.advance(1100);
  type_char(s, "l");
  type_char(s, "o");
  EXPECT(s.doc.focus == item(s, "Log out"));
  // Space while typing ahead is a character, not a selection.
  s.advance(1100);
  type_char(s, "i");
  EXPECT(s.doc.focus == item(s, "Invite users"));
}

// ---------------------------------------------------------------------------------------------
// Selection

TEST(ui_menu_enter_and_space_select_and_close) {
  const Key keys[] = {Key::Enter, Key::Space};
  for (Key k : keys) {
    Screen s;
    REQUIRE(open_menu(s));
    Element* trigger = s.get_by_role(Role::Button, "Open");
    s.key(Key::Down);
    s.key(Key::Down);
    EXPECT(s.doc.focus == item(s, "Billing"));
    s.key(k);
    EXPECT_EQ(g.billing, 1u);
    EXPECT(!s.query_by_role(Role::Menu));
    EXPECT(s.doc.focus == trigger);
    EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 0u);
    EXPECT_EQ(overlay::overlay_stats(&s.doc).scopes, 0u);
  }
}

TEST(ui_menu_click_selects_and_prevent_keeps_it_open) {
  Screen s;
  REQUIRE(open_menu(s));
  g.keep_open = true;
  s.click(item(s, "Profile"));
  EXPECT_EQ(g.profile, 1u);
  EXPECT(s.query_by_role(Role::Menu));
  g.keep_open = false;
  s.click(item(s, "Profile"));
  EXPECT_EQ(g.profile, 2u);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Open"));
}

TEST(ui_menu_disabled_item_ignores_the_pointer) {
  Screen s;
  Element* menu = open_menu(s);
  REQUIRE(menu);
  s.hover(item(s, "Billing"));
  EXPECT(s.doc.focus == item(s, "Billing"));
  V2 api = center_of(s.box(item(s, "API")));  // pointer-events-none: the content is under the pointer
  s.pointer_move(api);
  EXPECT(s.doc.focus == menu);  // the content takes the focus back
  s.click_at(api);
  EXPECT(s.query_by_role(Role::Menu));
  EXPECT_EQ(g.open_changes, 1u);
}

TEST(ui_menu_release_selects_after_a_press_on_the_trigger) {
  Screen s;
  g = Log{};
  route(s);
  s.mount(MenuPage, MenuPageProps{});
  Element* trigger = s.get_by_role(Role::Button, "Open");
  s.pointer_down(center_of(s.box(trigger)));
  REQUIRE(s.query_by_role(Role::Menu));
  V2 at = center_of(s.box(item(s, "Settings")));
  s.pointer_move(at);
  s.pointer_up(at);
  EXPECT_EQ(g.settings, 1u);
  EXPECT(!s.query_by_role(Role::Menu));
}

TEST(ui_menu_release_from_nested_trigger_content) {
  Screen s;
  g = Log{};
  route(s);
  s.mount(MenuPage, MenuPageProps{});
  Element* label = s.get_by_test_id("trigger-label");
  s.pointer_down(center_of(s.box(label)));
  REQUIRE(pointer_press(&s.doc) == label);
  REQUIRE(s.query_by_role(Role::Menu));
  V2 at = center_of(s.box(item(s, "Settings")));
  s.pointer_move(at);
  s.pointer_up(at);
  EXPECT_EQ(g.settings, 1u);
  EXPECT(!s.query_by_role(Role::Menu));
}

TEST(ui_menu_consumed_opening_drag_does_not_click) {
  const bool consume_times[] = {false, true};
  for (bool consume_on_up : consume_times) {
    Screen s;
    g = Log{};
    route(s);
    s.mount(MenuPage, MenuPageProps{});
    s.pointer_down(center_of(s.box(s.get_by_role(Role::Button, "Open"))));
    V2 at = center_of(s.box(item(s, "Settings")));
    s.pointer_move(at);
    // The entire PointerUp bubbles before the dispatcher decides whether to click.
    if (consume_on_up)
      add_document_listener(&s.doc, EventType::PointerUp, [doc = &s.doc](Event&) { consume_press(doc); });
    else
      consume_press(&s.doc);
    s.pointer_up(at);
    EXPECT_EQ(g.settings, 0u);
    EXPECT(s.query_by_role(Role::Menu));
  }
}

// Only the primary release of the press that opened the menu selects, once.
TEST(ui_menu_release_selects_only_for_the_opening_press) {
  Screen s;
  g = Log{};
  route(s);
  s.mount(MenuPage, MenuPageProps{});
  Element* trigger = s.get_by_role(Role::Button, "Open");
  auto release = [&](V2 at, platform::MouseButton b) {
    s.rt.input({.kind = platform::EventKind::MouseUp, .button = b, .pos = at});
    s.act();
  };
  // A secondary release over an item mid-drag selects nothing; the primary one then selects once.
  s.pointer_down(center_of(s.box(trigger)));
  V2 at = center_of(s.box(item(s, "Settings")));
  s.pointer_move(at);
  release(at, platform::MouseButton::Right);
  EXPECT_EQ(g.settings, 0u);
  REQUIRE(s.query_by_role(Role::Menu));
  release(at, platform::MouseButton::Left);
  EXPECT_EQ(g.settings, 1u);
  EXPECT(!s.query_by_role(Role::Menu));
  // Opened from the keyboard: a release with no press selects nothing.
  s.focus(trigger);
  s.key(Key::Enter);
  REQUIRE(s.query_by_role(Role::Menu));
  at = center_of(s.box(item(s, "Billing")));
  s.pointer_move(at);
  release(at, platform::MouseButton::Left);
  EXPECT_EQ(g.billing, 0u);
  EXPECT(s.query_by_role(Role::Menu));
  // Opened by a click (pressed and released on the trigger): a stray release selects nothing either.
  s.key(Key::Escape);
  s.click(trigger);
  REQUIRE(s.query_by_role(Role::Menu));
  at = center_of(s.box(item(s, "Billing")));
  s.pointer_move(at);
  release(at, platform::MouseButton::Left);
  EXPECT_EQ(g.billing, 0u);
  // A press and release on an item is a click: once.
  s.click(item(s, "Billing"));
  EXPECT_EQ(g.billing, 1u);
}

TEST(ui_menu_mixed_checkbox_paints_dash) {
  Screen s({.pixels = true});
  REQUIRE(open_menu(s));
  auto probe = [&](IconId expected) {
    Element* row = s.get_by_role(Role::MenuItemCheckbox, "Status Bar");
    REQUIRE(row && row->first && row->first->first);
    Element* glyph = row->first->first->first;
    REQUIRE(glyph && glyph->tag == Tag::Icon);
    EXPECT_EQ(glyph->icon, expected);
    Rect row_box = s.box(row), box = s.box(glyph);
    EXPECT_NEAR((box.y0 + box.y1) * 0.5f, (row_box.y0 + row_box.y1) * 0.5f, 0.5f);
    // Match icon_draw's integer-snapped origin so fractional row positions probe the same bitmap row.
    i32 x = (i32)roundf(box.x0) + (i32)(box.w() * 0.72f);
    i32 y = (i32)roundf(box.y0) + (i32)(box.h() * 0.5f);
    EXPECT_EQ(s.pixel(x, y) != s.pixel(x, y + 3), expected == icons::Minus);
  };
  s.advance(200);
  probe(icons::Check);
  g.indeterminate = true;
  rerender();
  s.act();
  EXPECT_EQ(attr_of(s.get_by_role(Role::MenuItemCheckbox, "Status Bar"), "aria-checked"), "mixed");
  probe(icons::Minus);
}

TEST(ui_menu_checkbox_and_radio_items) {
  Screen s;
  REQUIRE(open_menu(s));
  Element* cb = s.get_by_role(Role::MenuItemCheckbox, "Status Bar");
  EXPECT_EQ(attr_of(cb, "data-state"), "checked");
  s.click(cb);
  EXPECT(!g.status_bar);
  EXPECT(!s.query_by_role(Role::Menu));
  s.click(s.get_by_role(Role::Button, "Open"));
  cb = s.get_by_role(Role::MenuItemCheckbox, "Status Bar");
  EXPECT_EQ(attr_of(cb, "aria-checked"), "false");
  EXPECT_EQ(attr_of(cb, "data-state"), "unchecked");
  // Indeterminate: selecting it checks it.
  g.indeterminate = true;
  rerender();
  s.act();
  cb = s.get_by_role(Role::MenuItemCheckbox, "Status Bar");
  EXPECT_EQ(attr_of(cb, "aria-checked"), "mixed");
  EXPECT_EQ(attr_of(cb, "data-state"), "indeterminate");
  s.click(cb);
  EXPECT(g.status_bar);
  EXPECT(!g.indeterminate);
  // Radio.
  s.click(s.get_by_role(Role::Button, "Open"));
  s.click(s.get_by_role(Role::MenuItemRadio, "Top"));
  EXPECT_EQ(g.position.str(), "top");
  s.click(s.get_by_role(Role::Button, "Open"));
  Element* top = s.get_by_role(Role::MenuItemRadio, "Top");
  EXPECT_EQ(attr_of(top, "aria-checked"), "true");
  EXPECT_EQ(attr_of(s.get_by_role(Role::MenuItemRadio, "Bottom"), "aria-checked"), "false");
  REQUIRE(top && top->first && top->first->first && top->first->first->first);
  Rect rb = s.box(top), gb = s.box(top->first->first->first);
  EXPECT_NEAR((gb.y0 + gb.y1) * 0.5f, (rb.y0 + rb.y1) * 0.5f, 0.5f);
}

// ---------------------------------------------------------------------------------------------
// Dismissal

TEST(ui_menu_escape_and_outside_press) {
  Screen s;
  REQUIRE(open_menu(s));
  Element* trigger = s.get_by_role(Role::Button, "Open");
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(s.doc.focus == trigger);
  // Modal: a press outside closes it and the focus goes back to the trigger; the page is not clicked.
  s.click(trigger);
  s.click_at({10, 700});
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(s.doc.focus == trigger);
}

TEST(ui_menu_non_modal_outside_press_keeps_the_focus_there) {
  Screen s;
  REQUIRE(open_menu(s, {.modal = false}));
  Element* page = s.get_by_role(Role::Button, "Page");
  s.click(page);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT_EQ(g.page, 1u);
  EXPECT(s.doc.focus == page);
}

static StateHandle<bool> g_controlled;

static Node* ControlledPage() {
  g_controlled = use_state(true);
  return component(MenuPage, MenuPageProps{.open = overlay::Controlled<bool>(g_controlled.get())});
}

TEST(ui_menu_controlled) {
  Screen s;
  g = Log{};
  route(s);
  s.mount(ControlledPage);
  EXPECT(s.query_by_role(Role::Menu));
  s.key(Key::Escape);  // asks; the parent keeps it open
  EXPECT(s.query_by_role(Role::Menu));
  EXPECT_EQ(g.open_changes, 1u);
  EXPECT(!g.last_open);
  g_controlled.set(false);
  s.act();
  EXPECT(!s.query_by_role(Role::Menu));
}

static Node* ControlledNonModalPage() {
  g_controlled = use_state(true);
  return component(MenuPage, MenuPageProps{.modal = false, .open = overlay::Controlled<bool>(g_controlled.get())});
}

TEST(ui_menu_non_modal_secondary_trigger_press_dismisses) {
  Screen s;
  REQUIRE(open_menu(s, {.modal = false}));
  Element* trigger = s.get_by_role(Role::Button, "Open");
  V2 at = center_of(s.box(trigger));
  s.pointer_down(at, platform::MouseButton::Right);
  s.pointer_up(at, platform::MouseButton::Right);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT_EQ(g.open_changes, 2u);
  EXPECT(s.doc.focus == trigger);
}

TEST(ui_menu_non_modal_independent_trigger_focus_dismisses) {
  Screen s;
  REQUIRE(open_menu(s, {.modal = false}));
  Element* trigger = s.get_by_role(Role::Button, "Open");
  s.focus(trigger);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT_EQ(g.open_changes, 2u);
  EXPECT(s.doc.focus == trigger);
}

// A press on the trigger of an open non-modal menu is the trigger's (a toggle), not a press outside
// as well: one close request.
TEST(ui_menu_controlled_non_modal_trigger_press_asks_once) {
  Screen s;
  g = Log{};
  route(s);
  s.mount(ControlledNonModalPage);
  REQUIRE(s.query_by_role(Role::Menu));
  s.click(s.get_by_role(Role::Button, "Open"));
  EXPECT_EQ(g.open_changes, 1u);
  EXPECT(!g.last_open);
  EXPECT(s.query_by_role(Role::Menu));  // the prop is still true
}

// ---------------------------------------------------------------------------------------------
// Submenus

TEST(ui_menu_submenu_opens_on_hover_after_a_delay) {
  Screen s;
  REQUIRE(open_menu(s));
  Element* st = item(s, "Invite users");
  s.hover(st);
  EXPECT(s.doc.focus == st);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 1u);
  s.advance(50);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 1u);
  s.advance(60);
  Array<Element*> menus = s.query_all_by_role(Role::Menu);
  REQUIRE_EQ(menus.len, 2u);
  Element* sub = menus[1];
  EXPECT_EQ(attr_of(sub, "data-slot"), "dropdown-menu-sub-content");
  EXPECT_EQ(attr_of(st, "aria-expanded"), "true");
  EXPECT_EQ(attr_of(st, "data-state"), "open");
  EXPECT_EQ(attr_of(st, "aria-controls"), attr_of(sub, "id"));
  EXPECT(s.doc.focus == st);  // opened by the pointer: the focus stays on the sub trigger
  // Right of the sub trigger, top-aligned.
  Rect t = s.box(st), c = s.box(sub);
  EXPECT_NEAR(c.x0, t.x1, 0.5);
  // The submenu's item takes the focus on hover, and a click selects it and closes everything.
  s.hover(s.within(sub).get_by_role(Role::MenuItem, "Email"));
  s.click(s.within(sub).get_by_role(Role::MenuItem, "Email"));
  EXPECT_EQ(g.email, 1u);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 0u);
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Open"));
}

TEST(ui_menu_submenu_keys) {
  Screen s;
  REQUIRE(open_menu(s));
  Element* st = item(s, "Invite users");
  s.focus(st);
  s.key(Key::Right);
  Array<Element*> menus = s.query_all_by_role(Role::Menu);
  REQUIRE_EQ(menus.len, 2u);
  EXPECT(s.doc.focus == s.within(menus[1]).get_by_role(Role::MenuItem, "Email"));
  s.key(Key::Down);
  EXPECT(s.doc.focus == s.within(menus[1]).get_by_role(Role::MenuItem, "Message"));
  s.key(Key::Left);  // closes the submenu, back to its trigger
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 1u);
  EXPECT(s.doc.focus == st);
  s.key(Key::Enter);
  REQUIRE_EQ(s.query_all_by_role(Role::Menu).len, 2u);
  s.key(Key::Escape);  // Escape in a submenu closes the whole menu
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 0u);
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Open"));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 0u);
}

TEST(ui_menu_submenu_right_when_already_open_moves_in) {
  Screen s;
  REQUIRE(open_menu(s));
  Element* st = item(s, "Invite users");
  s.hover(st);
  s.advance(110);
  Array<Element*> menus = s.query_all_by_role(Role::Menu);
  REQUIRE_EQ(menus.len, 2u);
  EXPECT(s.doc.focus == st);
  s.key(Key::Right);
  EXPECT(s.doc.focus == s.within(menus[1]).get_by_role(Role::MenuItem, "Email"));
}

static Element* open_sub_by_hover(Screen& s) {
  Element* st = item(s, "Invite users");
  s.hover(st);
  s.advance(110);
  Array<Element*> menus = s.query_all_by_role(Role::Menu);
  return menus.len == 2 ? menus[1] : nullptr;
}

TEST(ui_menu_safe_triangle_keeps_the_submenu_open) {
  Screen s;
  REQUIRE(open_menu(s));
  Element* st = item(s, "Invite users");
  Element* sub = open_sub_by_hover(s);
  REQUIRE(sub);
  // Toward the submenu, across the item below the sub trigger near its right edge.
  Rect t = s.box(st);
  Element* below = item(s, "Log out");
  Rect b = s.box(below);
  V2 p = {t.x1 - 6, b.y0 + 4};
  s.pointer_move(p);
  EXPECT(s.doc.focus != below);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 2u);
  // On into the submenu.
  Element* email = s.within(sub).get_by_role(Role::MenuItem, "Email");
  s.hover(email);
  EXPECT(s.doc.focus == email);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 2u);
}

TEST(ui_menu_safe_triangle_moving_away_closes_the_submenu) {
  Screen s;
  REQUIRE(open_menu(s));
  Element* st = item(s, "Invite users");
  REQUIRE(open_sub_by_hover(s));
  Rect t = s.box(st);
  Element* below = item(s, "Log out");
  s.pointer_move({t.x0 + 10, s.box(below).y0 + 4});  // down and to the left: away from the submenu
  EXPECT(s.doc.focus == below);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 1u);
}

TEST(ui_menu_safe_triangle_expires) {
  Screen s;
  REQUIRE(open_menu(s));
  Element* st = item(s, "Invite users");
  REQUIRE(open_sub_by_hover(s));
  Rect t = s.box(st);
  Element* below = item(s, "Log out");
  V2 p = {t.x1 - 6, s.box(below).y0 + 4};
  s.pointer_move(p);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 2u);
  s.advance(350);  // the pointer rested: the grace area ends
  s.pointer_move({p.x - 1, p.y + 1});
  EXPECT(s.doc.focus == below);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 1u);
}

TEST(ui_menu_submenu_closes_with_its_parent) {
  Screen s;
  REQUIRE(open_menu(s));
  REQUIRE(open_sub_by_hover(s));
  s.click(s.get_by_role(Role::Button, "Open"));
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 0u);
  s.click(s.get_by_role(Role::Button, "Open"));  // reopens without the submenu
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 1u);
  EXPECT_EQ(attr_of(item(s, "Invite users"), "aria-expanded"), "false");
}

TEST(ui_menu_disabled_sub_trigger) {
  Screen s;
  g = Log{};
  route(s);
  s.mount(+[]() -> Node* {
    return DropdownMenu({.default_open = true}, DropdownMenuTrigger({}, "Open"),
                        DropdownMenuContent({},
                                            DropdownMenuItem({}, "First"),
                                            DropdownMenuSub({}, DropdownMenuSubTrigger({.disabled = true}, "More"),
                                                            DropdownMenuSubContent({}, DropdownMenuItem({}, "Inner")))));
  });
  Element* st = item(s, "More");
  EXPECT_EQ(attr_of(st, "aria-disabled"), "true");
  s.hover(st);
  s.advance(150);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 1u);
  s.key(Key::Down);
  EXPECT(s.doc.focus == item(s, "First"));
  s.key(Key::Down);  // skipped
  EXPECT(s.doc.focus == item(s, "First"));
}

// Disabled while its hover delay runs: the submenu does not open.
TEST(ui_menu_sub_trigger_disabled_during_the_hover_delay) {
  Screen s;
  REQUIRE(open_menu(s));
  s.hover(item(s, "Invite users"));
  s.advance(50);
  g.sub_disabled = true;
  rerender();
  s.act();
  s.advance(150);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 1u);
  EXPECT_EQ(attr_of(item(s, "Invite users"), "aria-expanded"), "false");
  // Enabled again, it opens as usual.
  g.sub_disabled = false;
  rerender();
  s.act();
  s.hover(item(s, "Log out"));
  s.hover(item(s, "Invite users"));
  s.advance(150);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 2u);
}

// ---------------------------------------------------------------------------------------------
// Lifetimes

// on_open_change starts a gesture of its own (a pointer capture elsewhere): the trigger's press,
// done with the press before notifying, leaves it alone.
TEST(ui_menu_open_change_keeps_a_capture_it_sets) {
  Screen s;
  g = Log{};
  route(s);
  s.mount(MenuPage, MenuPageProps{});
  g.doc = &s.doc;
  g.capture_on_open = s.get_by_role(Role::Button, "Page");
  s.pointer_down(center_of(s.box(s.get_by_role(Role::Button, "Open"))));
  EXPECT_EQ(g.open_changes, 1u);
  REQUIRE(s.query_by_role(Role::Menu));
  V2 at = center_of(s.box(item(s, "Settings")));
  s.pointer_move(at);
  EXPECT(g.page_moves >= 1u);
  s.pointer_up(at);
  EXPECT_EQ(g.settings, 0u);  // the release went to the capture
}

TEST(ui_menu_unmount_while_open) {
  Screen s;
  REQUIRE(open_menu(s));
  REQUIRE(open_sub_by_hover(s));
  // A pending grace timer and a pending open timer must not fire into the unmounted levels.
  Element* st = item(s, "Invite users");
  s.pointer_move({s.box(st).x1 - 6, s.box(item(s, "Log out")).y0 + 4});
  g_mounted.set(false);
  s.act();
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 0u);
  EXPECT(!s.query_by_role(Role::Button, "Open"));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 0u);
  EXPECT_EQ(overlay::overlay_stats(&s.doc).scopes, 0u);
  s.advance(500);
  EXPECT_EQ(s.errors, 0u);
}

// An item's handler unmounting the whole menu while the item closes it.
TEST(ui_menu_item_handler_unmounts_the_menu) {
  Screen s;
  REQUIRE(open_menu(s));
  g.unmount_on_select = true;
  s.click(item(s, "Profile"));
  EXPECT_EQ(g.profile, 1u);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(!s.query_by_role(Role::Button, "Open"));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 0u);
  EXPECT_EQ(overlay::overlay_stats(&s.doc).scopes, 0u);
}

// ---------------------------------------------------------------------------------------------
// Allocations

TEST(ui_menu_steady_state_does_not_allocate) {
  Screen s;
  REQUIRE(open_menu(s));
  Element* items[] = {item(s, "Profile"), item(s, "Billing"), item(s, "Settings"), item(s, "Log out")};
  auto round = [&] {
    for (Element* el : items) s.hover(el);
    s.key(Key::Home);
    s.key(Key::Down);
    s.key(Key::End);
  };
  round();
  round();
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 4; i++) round();
  EXPECT_EQ(heap_alloc_count() - a0, 0u);
}

// ---------------------------------------------------------------------------------------------
// The gallery's examples

TEST(ui_menu_gallery_examples_open_and_close) {
  Screen s;
  route(s);
  s.mount(gallery::DropdownMenuPage);
  Array<Element*> triggers;
  for (Element* b : s.query_all_by_role(Role::Button))
    if (attr_of(b, "aria-haspopup") == "menu") triggers.push(b);
  EXPECT(triggers.len >= 4);
  for (Element* t : triggers) {
    s.click(t);
    Array<Element*> open = s.query_all_by_role(Role::Menu);
    REQUIRE_EQ(open.len, 1u);
    s.key(Key::Escape);
    EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 0u);
    EXPECT(s.doc.focus == t);
  }
}

// ---------------------------------------------------------------------------------------------
// ContextMenu

TEST(ui_context_menu_classes_compile) {
  const Str all[] = {kContextMenuContent, kContextMenuSubContent, kContextMenuLabel, kContextMenuSubTrigger,
                     kContextMenuSubChevron};
  expect_classes_compile(Slice<const Str>(all, IW_COUNT(all)));
}

struct CmLog {
  u32 copy = 0, paste = 0, page = 0, outer = 0, inner = 0, open_changes = 0;
  u32 area_down = 0, area_up = 0;
  u32 inside_clicks = 0;
  bool last_open = false;
  bool unmount_on_copy = false;
};
static CmLog cm;
static StateHandle<bool> g_cm_mounted;

struct ContextPageProps {
  bool modal = true;
  bool disabled = false;
};

// An area (top-left 100,100, 300 x 200) holding a button, with its context menu.
static Node* ContextPage(const ContextPageProps& p) {
  g_cm_mounted = use_state(true);
  Node* menu =
      !g_cm_mounted.get()
          ? nullptr
          : ContextMenu({.on_open_change =
                             [](bool open) {
                               cm.open_changes++;
                               cm.last_open = open;
                             },
                         .modal = p.modal},
                        ContextMenuTrigger({.disabled = p.disabled},
                                           div("absolute top-[100px] left-[100px] h-[200px] w-[300px]",
                                                  el(Tag::Button, "m-4 h-8 w-24",
                                                        "Inside")->on_click([] { cm.inside_clicks++; }))
                                               ->test_id("area")->on(EventType::PointerDown, [](Event&) { cm.area_down++; })
                                               ->on(EventType::PointerUp, [](Event&) { cm.area_up++; })),
                        ContextMenuContent({.classes = "w-48"}, ContextMenuLabel({}, "Edit"),
                                           ContextMenuItem({.on_select =
                                                                [](Event&) {
                                                                  cm.copy++;
                                                                  if (cm.unmount_on_copy) g_cm_mounted.set(false);
                                                                }},
                                                           "Copy", ContextMenuShortcut({}, "Ctrl+C")),
                                           ContextMenuItem({.disabled = true}, "Cut"),
                                           ContextMenuItem({.on_select = [](Event&) { cm.paste++; }}, "Paste"),
                                           ContextMenuSeparator({}),
                                           ContextMenuSub({}, ContextMenuSubTrigger({}, "Share"),
                                                          ContextMenuSubContent({}, ContextMenuItem({}, "Email"),
                                                                                ContextMenuItem({}, "Link")))));
  return div("relative h-[768px] w-full",
                el(Tag::Button, "absolute top-[20px] left-[600px] h-8 w-24", "Page")->on_click([] { cm.page++; }), menu);
}

static void mount_context(Screen& s, const ContextPageProps& p = {}) {
  cm = CmLog{};
  route(s);
  s.mount(ContextPage, p);
}

static void right_click(Screen& s, V2 at) {
  s.pointer_move(at);
  s.pointer_down(at, platform::MouseButton::Right);
  s.pointer_up(at, platform::MouseButton::Right);
}

static void collect_slot(Element* el, Str slot, Array<Element*>* out) {
  for (; el; el = el->next) {
    if (attr_of(el, "data-slot") == slot) out->push(el);
    collect_slot(el->first, slot, out);
  }
}

static Node* reopen_page(const bool& context) {
  Node* trigger = el(Tag::Button, "h-10 w-24", "Menu")->test_id("trigger");
  auto row = [&](Str label) { return context ? ContextMenuItem({}, label) : DropdownMenuItem({}, label); };
  Node* rows[] = {row("Profile"), row("Billing"), row("Settings"), row("Share"), row("Help"), row("Log out")};
  if (context)
    return ContextMenu({}, ContextMenuTrigger({}, trigger),
                       ContextMenuContent({}, rows[0], rows[1], rows[2], rows[3], rows[4], rows[5]));
  return DropdownMenu({}, DropdownMenuTrigger({}, trigger),
                      DropdownMenuContent({}, rows[0], rows[1], rows[2], rows[3], rows[4], rows[5]));
}

static void check_warm_reopen(bool context) {
  Screen s;
  route(s);
  s.mount(reopen_page, context);
  Element* trigger = s.get_by_test_id("trigger");
  V2 at = center_of(s.box(trigger));
  u64 allocs[64];
  for (u32 i = 0; i < IW_COUNT(allocs); ++i) {
    bool report = test::verbose() && (i < 6 || i + 1 == IW_COUNT(allocs));
    u64 before_open = heap_alloc_count();
    if (context) right_click(s, at);
    else s.click(trigger);
    u64 open_allocs = heap_alloc_count() - before_open;
    HeapUse open_heap = report ? heap_use() : HeapUse{};
    u64 open_arena = report ? arena_committed_bytes() : 0;
    REQUIRE_EQ(s.query_all_by_role(Role::MenuItem).len, 6u);
    u64 before_close = heap_alloc_count();
    s.key(Key::Escape);
    s.advance(300);
    u64 close_allocs = heap_alloc_count() - before_close;
    if (report) {
      HeapUse closed_heap = heap_use();
      printf("  cycle %u: open/close allocs %llu/%llu, heap live %llu/%llu (exact %d), arena %llu/%llu\n",
             i + 1, (unsigned long long)open_allocs, (unsigned long long)close_allocs,
             (unsigned long long)open_heap.live, (unsigned long long)closed_heap.live, closed_heap.exact,
             (unsigned long long)open_arena, (unsigned long long)arena_committed_bytes());
    }
    EXPECT(!s.query_by_role(Role::Menu));
    Array<Element*> left_mounted;
    collect_slot(s.doc.root, context ? Str("context-menu-item") : Str("dropdown-menu-item"), &left_mounted);
    EXPECT_EQ(left_mounted.len, 0u);  // not merely invisible to role queries
    allocs[i] = open_allocs + close_allocs;
  }
  // Failure reports themselves allocate. Keep them out of every base-side memory sample.
  for (u32 i = 1; i < IW_COUNT(allocs); ++i) EXPECT_EQ(allocs[i], 0u);
}

TEST(ui_menu_dropdown_warm_reopen) { check_warm_reopen(false); }
TEST(ui_menu_context_warm_reopen) { check_warm_reopen(true); }

static void check_label_reopen(bool truncated) {
  static char word[200];
  memset(word, 'W', sizeof word);
  Screen s;
  route(s);
  s.mount(+[](const bool& clip) -> Node* {
    Node* label = (clip ? txt("block w-12 truncate", "Ellipsis sample text")
                        : txt("block whitespace-nowrap", Str(word, sizeof word)))->test_id("label");
    return DropdownMenu({},
                        DropdownMenuTrigger({}, el(Tag::Button, "h-10 w-24", "Menu")->test_id("trigger")),
                        DropdownMenuContent({}, DropdownMenuItem({}, label)));
  }, truncated);
  Element* trigger = s.get_by_test_id("trigger");
  for (int i = 0; i < 3; ++i) {
    u64 before = heap_alloc_count();
    s.click(trigger);
    u64 open = heap_alloc_count() - before;
    const auto* t = s.get_by_test_id("label")->text_layout;
    REQUIRE(t && t->label_store == s.rt.label_store);
    if (truncated) { REQUIRE(t->ellipsis_count); }
    else { REQUIRE(t->label_block_on_heap && t->block_size > 4096 && t->block_size < 8192); }
    before = heap_alloc_count();
    s.key(Key::Escape);
    s.advance(300);
    u64 close = heap_alloc_count() - before;
    if (i) {
      EXPECT_EQ(open, 0u);
      EXPECT_EQ(close, 0u);
    }
  }
}

TEST(ui_menu_heap_shaped_label_reopen) { check_label_reopen(false); }
TEST(ui_menu_ellipsis_label_reopen) { check_label_reopen(true); }

TEST(ui_menu_fallback_ellipsis_warm_reopen) {
  using namespace text;
  test_menu_ellipsis::Fonts fonts;
  REQUIRE(fonts.init());
  FaceRef primary = fonts_match(fonts.collection, {});
  REQUIRE(primary.font && !font_glyph(*primary.font, 0x2026));
  FaceRef ell = fonts_fallback(fonts.collection, {}, primary, 0x2026);
  REQUIRE(ell.font && ell.font != primary.font && font_glyph(*ell.font, 0x2026) == 2);
  Screen s;
  route(s);
  s.rt.fonts = fonts.collection;
  s.mount(test_menu_ellipsis::page);
  Element* trigger = s.get_by_test_id("trigger");
  for (int cycle = 0; cycle < 3; ++cycle) {
    TextWork start = text_work();
    u64 before = heap_alloc_count();
    s.click(trigger);
    u64 open = heap_alloc_count() - before;
    TextWork opened = text_work();
    REQUIRE_EQ(s.query_all_by_role(Role::MenuItem).len, 6u);
    Element* clip = s.get_by_test_id("clip");
    const auto* t = clip->text_layout;
    REQUIRE(t && t->ellipsis_count == 1 && t->lines.len == 1);
    // At 14 px only "AS" and the fallback circle fit in 40 px. Locate that exact
    // face's atlas texels at the expected pen and baseline in the menu's emitted quads.
    Rect box = s.box(clip);
    u32 sub = 0;
    f32 prefix = (font_advance(*primary.font, font_glyph(*primary.font, 'A')) +
                  font_advance(*primary.font, font_glyph(*primary.font, 'S'))) * t->params.size / primary.font->upem;
    i32 pen = pen_snap(box.x0 + prefix, &sub);
    TextDraw d;
    text_draw_style(*clip->style, &d);
    GlyphBitmap bitmap;
    atlas_glyph(&s.rt.atlas, *ell.font, 2, t->params.size, sub, &bitmap, glyph_style(ell.synth, d.color));
    REQUIRE(bitmap.w && bitmap.h);
    Rect dst = glyph_rect(bitmap, (f32)pen, roundf(box.y0 + t->lines[0].baseline));
    bool drawn = false;
    for (const auto& q : s.rt.dl.quads)
      drawn |= q.kind == gpu::QuadGlyph && q.u0 == bitmap.x && q.v0 == bitmap.y &&
               q.u1 == bitmap.x + bitmap.w && q.v1 == bitmap.y + bitmap.h &&
               q.x0 == dst.x0 && q.y0 == dst.y0 && q.x1 == dst.x1 && q.y1 == dst.y1;
    REQUIRE(drawn);
    TextWork closing = text_work();
    before = heap_alloc_count();
    s.key(Key::Escape);
    s.advance(300);
    u64 close = heap_alloc_count() - before;
    TextWork closed = text_work();
    EXPECT(!s.query_by_test_id("clip"));
    if (test::verbose())
      printf("  cycle %d: allocs open/close %llu/%llu, shapes %llu/%llu, lines %llu/%llu\n", cycle + 1,
             (unsigned long long)open, (unsigned long long)close, (unsigned long long)(opened.shapes - start.shapes),
             (unsigned long long)(closed.shapes - closing.shapes), (unsigned long long)(opened.lines - start.lines),
             (unsigned long long)(closed.lines - closing.lines));
    if (cycle) {
      EXPECT(opened.shapes - start.shapes <= 6u);
      EXPECT(opened.lines - start.lines <= 1u);
      EXPECT_EQ(closed.shapes - closing.shapes, 0u);
      EXPECT_EQ(closed.lines - closing.lines, 0u);
      EXPECT_EQ(open, 0u);
      EXPECT_EQ(close, 0u);
    }
  }
}

TEST(ui_menu_hidden_siblings_do_not_reserve_paint_storage) {
  u64 retained[2];
  for (u32 sample = 0; sample < 2; ++sample) {
    u32 count = sample * 10000;
    Screen s;
    route(s);
    u64 visits = iw_test_popup_visits;
    s.mount(+[](const u32& n) {
      Node** children = n ? alloc<Node*>(n) : nullptr;
      for (u32 i = 0; i < n; ++i) children[i] = div("")->key(i + 1);
      return div("", component(reopen_page, false), div("hidden", Slice<Node*>{children, n})->test_id("hidden"));
    }, count);
    const Element* hidden = s.get_by_test_id("hidden");
    REQUIRE_EQ(hidden->child_count, count);
    for (const Element* c = hidden->first; c; c = c->next) REQUIRE(!c->paint_cache);
    Footprint f;
    footprint(&s.rt, &f);
    retained[sample] = f.paint;
    EXPECT_EQ(iw_test_popup_visits - visits, 0u);
  }
  if (test::verbose()) printf("  closed menu, 0/10000 never-shown children: paint bytes %llu/%llu\n",
                              (unsigned long long)retained[0], (unsigned long long)retained[1]);
  EXPECT_EQ(retained[1], retained[0]);
}

TEST(ui_menu_popup_overflow_is_reserved_before_paint) {
  Screen s;
  route(s);
  s.mount(+[]() {
    constexpr u32 count = 55;
    Node** boxes = alloc<Node*>(count);
    for (u32 i = 0; i < count; ++i) boxes[i] = div("")->key(i + 1);
    return div("", component(reopen_page, false), div("", Slice<Node*>{boxes, count}));
  });
  Footprint closed, opened;
  footprint(&s.rt, &closed);
  REQUIRE(closed.paint_caches <= 64);
  u64 before = iw_test_paint_slot_grows;
  s.click(s.get_by_test_id("trigger"));
  footprint(&s.rt, &opened);
  REQUIRE(opened.paint_caches > 64);
  if (test::verbose()) printf("  %u -> %u caches: %llu in-paint chunk allocations\n", closed.paint_caches,
                              opened.paint_caches, (unsigned long long)(iw_test_paint_slot_grows - before));
  EXPECT_EQ(iw_test_paint_slot_grows, before);
}

TEST(ui_menu_unpainted_root_lifetime) {
  auto render_only = [] {
    Document doc;
    Ui ui;
    ui.mount(&doc, +[]() -> Node* { return DropdownMenu({}); });
    ui.render();
    return doc.paint_state != nullptr;
  };
  render_only();
  HeapUse before = heap_use();
  bool allocated = false;
  for (int i = 0; i < 4; ++i) allocated |= render_only();
  HeapUse after = heap_use();
  EXPECT(!allocated);
  if (after.exact) EXPECT_EQ(after.live, before.live);
}

TEST(ui_menu_remount_reuses_capacity_not_text_or_lines) {
  static StateHandle<bool> changed;
  Screen s;
  route(s);
  s.mount(+[]() -> Node* {
    changed = use_state(false);
    auto* label = txt("block whitespace-pre", changed.get() ? Str("C\nA") : Str("ABC\nABC"))->test_id("label");
    return DropdownMenu({},
                        DropdownMenuTrigger({}, el(Tag::Button, "h-10 w-24", "Menu")->test_id("trigger")),
                        DropdownMenuContent({}, DropdownMenuItem({}, label)));
  });
  Element* trigger = s.get_by_test_id("trigger");
  s.click(trigger);
  REQUIRE(s.rt.label_store);
  REQUIRE(s.get_by_test_id("label")->text_layout->label_store == s.rt.label_store);
  s.key(Key::Escape);
  s.advance(300);
  changed.set(true);
  s.act();
  u64 before = heap_alloc_count();
  s.click(trigger);
  EXPECT_EQ(heap_alloc_count() - before, 0u);
  const TextLayout* t = s.get_by_test_id("label")->text_layout;
  REQUIRE(t);
  EXPECT(t->label_store == s.rt.label_store);
  EXPECT(t->block && !t->label_block_on_heap);
  REQUIRE_EQ(t->lines.len, 2u);
  EXPECT_EQ(t->lines[1].char_start, 2u);
  REQUIRE_EQ(t->chars.len, 3u);
  EXPECT_EQ((u32)t->chars[0].cp, (u32)'C');
  EXPECT_EQ((u32)t->chars[2].cp, (u32)'A');
}

TEST(ui_menu_queried_compact_label_remounts_without_line_work) {
  Screen s;
  route(s);
  s.mount(+[]() -> Node* {
    return DropdownMenu({},
                        DropdownMenuTrigger({}, el(Tag::Button, "h-10 w-24", "Menu")->test_id("trigger")),
                        DropdownMenuContent({}, DropdownMenuItem({},
                                            txt("block", "Profile")->test_id("label"))));
  });
  for (int i = 0; i < 2; ++i) {
    s.click(s.get_by_test_id("trigger"));
    Element* label = s.get_by_test_id("label");
    const auto* t = label->text_layout;
    REQUIRE(t && t->label_store == s.rt.label_store);
    EXPECT_EQ(t->layouts, 0u);
    EXPECT_EQ(t->lines.len, 0u);
    REQUIRE(s.rt.text_of(label) == t);
    REQUIRE_EQ(t->lines.len, 1u);
    EXPECT_EQ(t->lines[0].char_end, 7u);
    s.key(Key::Escape);
    s.advance(300);
  }
}

TEST(ui_menu_label_recycling_excludes_siblings_and_ends_on_unmount) {
  static StateHandle<bool> menu, sibling, portal;
  Screen s;
  route(s);
  s.mount(+[]() {
    menu = use_state(true);
    sibling = use_state(true);
    auto other_portal = +[]() -> Node* {
      portal = use_state(true);
      return portal.get() ? iw::ui::portal(txt("block", "Other portal")->test_id("separate-portal")) : nullptr;
    };
    Node* popup = menu.get() ? DropdownMenu({},
        DropdownMenuTrigger({}, el(Tag::Button, "h-10 w-24", "Menu")->test_id("trigger")),
        DropdownMenuContent({}, DropdownMenuItem({}, "Item", component(other_portal)))) : nullptr;
    return div("", popup, sibling.get() ? txt("block", "Unrelated")->test_id("sibling") : nullptr);
  });
  s.click(s.get_by_test_id("trigger"));
  s.rt.repaint();  // a consecutive full paint caches every label's positioned glyphs before the count
  s.act();
  REQUIRE_EQ(s.query_all_by_role(Role::MenuItem).len, 1u);
  auto text_bytes = [&] { Footprint f; footprint(&s.rt, &f); return f.text; };
  u64 opened = text_bytes();
  auto non_slab_bytes = [&](Str id) {
    const auto* t = s.get_by_test_id(id)->text_layout;
    return text::text_layout_bytes(t) - sizeof(*t) - (t->label_block_on_heap ? 0 : t->block_size);
  };
  u64 outside = non_slab_bytes("sibling") + non_slab_bytes("separate-portal");
  sibling.set(false);
  portal.set(false);
  s.act();
  EXPECT_EQ(text_bytes(), opened - outside);
  s.key(Key::Escape);
  s.advance(300);
  u64 closed = text_bytes();
  sibling.set(true);
  s.act();
  EXPECT_EQ(text_bytes(), closed + non_slab_bytes("sibling"));
  sibling.set(false);
  menu.set(false);
  s.act();
  const auto& store = *s.rt.label_store;
  EXPECT_EQ(store.pool.in_use, 0u);
  EXPECT_EQ(text_bytes(), sizeof(store) + store.pool.reserved + store.pool.chunks.cap * sizeof(*store.pool.chunks.data));
}

TEST(ui_context_menu_right_click_opens_at_the_pointer) {
  Screen s;
  mount_context(s);
  Element* area = s.get_by_test_id("area");
  EXPECT_EQ(attr_of(area, "data-slot"), "context-menu-trigger");
  EXPECT_EQ(attr_of(area, "data-state"), "closed");
  EXPECT(!s.query_by_role(Role::Menu));
  right_click(s, {250, 250});
  Element* menu = s.query_by_role(Role::Menu);
  REQUIRE(menu);
  EXPECT_EQ(attr_of(menu, "data-slot"), "context-menu-content");
  EXPECT_EQ(attr_of(menu, "data-state"), "open");
  EXPECT_EQ(attr_of(menu, "data-side"), "right");
  EXPECT_EQ(attr_of(menu, "data-align"), "start");
  EXPECT_EQ(attr_of(menu, "aria-labelledby"), "(none)");
  EXPECT_EQ(attr_of(area, "data-state"), "open");
  Rect b = s.box(menu);
  EXPECT_EQ(b.x0, 252);  // 2 px right of the pointer, its top at the pointer
  EXPECT_EQ(b.y0, 250);
  EXPECT_EQ(b.w(), 192);
  EXPECT(s.doc.focus == menu);  // opened by the pointer: no item highlighted
  EXPECT_EQ(cm.open_changes, 1u);
  EXPECT(cm.last_open);
  EXPECT_EQ(attr_of(item(s, "Copy"), "data-slot"), "context-menu-item");
  EXPECT_EQ(attr_of(s.get_by_text("Edit"), "data-slot"), "context-menu-label");
  EXPECT_EQ(attr_of(s.get_by_text("Ctrl+C"), "data-slot"), "context-menu-shortcut");
  EXPECT_EQ(attr_of(s.get_by_role(Role::Separator), "data-slot"), "context-menu-separator");
  // A primary click outside the menu closes it; nothing else happens to the page (modal).
  s.click(s.get_by_role(Role::Button, "Page"));
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT_EQ(cm.page, 0u);
  EXPECT_EQ(attr_of(area, "data-state"), "closed");
  EXPECT_EQ(s.errors, 0u);
}

TEST(ui_context_menu_cocoa_control_primary_on_nested_button) {
  Screen s;
  mount_context(s);
  V2 at = center_of(s.box(s.get_by_role(Role::Button, "Inside")));
  platform::cocoa_detail::ButtonGesture gesture;
  using platform::MouseButton;
  MouseButton down = gesture.translate(MouseButton::Left, true, platform::ModCtrl);
  s.rt.input({.kind = platform::EventKind::MouseDown, .mods = platform::ModCtrl, .button = down, .pos = at});
  // Release Control before the mouse: both events must still describe the same secondary gesture.
  MouseButton up = gesture.translate(MouseButton::Left, false, 0);
  s.rt.input({.kind = platform::EventKind::MouseUp, .button = up, .pos = at});
  s.act();
  EXPECT(down == MouseButton::Right && up == down);
  EXPECT_EQ(cm.open_changes, 1u);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 1u);
  EXPECT_EQ(cm.inside_clicks, 0u);
}

// Near the window's corner the content flips and shifts to stay in view.
TEST(ui_context_menu_stays_in_view) {
  Screen s;
  mount_context(s);
  Element* area = s.get_by_test_id("area");
  Rect a = s.box(area);
  right_click(s, {a.x1 - 2, a.y1 - 2});
  Element* menu = s.query_by_role(Role::Menu);
  REQUIRE(menu);
  EXPECT(s.box(menu).x0 >= 0 && s.box(menu).x1 <= s.doc.viewport.x);
  EXPECT(s.box(menu).y1 <= s.doc.viewport.y);
}

TEST(ui_context_menu_modal_owner_secondary_press_without_intermediate_frame) {
  Screen s;
  mount_context(s);
  right_click(s, {250, 250});
  Element* original = s.get_by_role(Role::Menu);
  u32 downs = cm.area_down, ups = cm.area_up;
  V2 at = {150, 200};
  s.rt.input({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Right, .pos = at});
  s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Right, .pos = at});
  s.act();
  REQUIRE(s.query_by_role(Role::Menu) == original);
  EXPECT_EQ(s.box(original).x0, 152);
  EXPECT_EQ(s.box(original).y0, 200);
  EXPECT_EQ(cm.open_changes, 1u);
  EXPECT_EQ(cm.area_down, downs);
  EXPECT_EQ(cm.area_up, ups);
}

// Another right click on the owner moves the open menu without clicking through it.
TEST(ui_context_menu_right_click_again_moves_it) {
  Screen s;
  mount_context(s);
  right_click(s, {250, 250});
  REQUIRE(s.query_by_role(Role::Menu));
  right_click(s, {150, 200});
  Array<Element*> menus = s.query_all_by_role(Role::Menu);
  REQUIRE_EQ(menus.len, 1u);
  EXPECT_EQ(s.box(menus[0]).x0, 152);
  EXPECT_EQ(s.box(menus[0]).y0, 200);
  EXPECT_EQ(attr_of(menus[0], "data-state"), "open");
  // A right click outside the trigger only closes it.
  right_click(s, {600, 600});
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 0u);
  EXPECT_EQ(s.errors, 0u);
}

// Shift+F10 and the Menu key open it with the focus inside the trigger, at the focused element,
// with the first item focused; Escape returns the focus there.
TEST(ui_context_menu_keyboard_open_and_focus_return) {
  Screen s;
  mount_context(s);
  Element* inside = s.get_by_role(Role::Button, "Inside");
  s.key(Key::Tab);
  s.key(Key::Tab);
  REQUIRE(s.doc.focus == inside);
  s.key(Key::F10, platform::ModShift);
  Element* menu = s.query_by_role(Role::Menu);
  REQUIRE(menu);
  EXPECT(s.doc.focus == item(s, "Copy"));
  V2 c = center_of(s.box(inside));
  EXPECT_EQ(s.box(menu).x0, c.x + 2);
  EXPECT_EQ(s.box(menu).y0, c.y);
  s.key(Key::Down);  // Cut is disabled
  EXPECT(s.doc.focus == item(s, "Paste"));
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(s.doc.focus == inside);
  s.key(Key::Menu);
  REQUIRE(s.query_by_role(Role::Menu));
  EXPECT(s.doc.focus == item(s, "Copy"));
  s.key(Key::Enter);
  EXPECT_EQ(cm.copy, 1u);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(s.doc.focus == inside);
}

// The focus goes back where it was when the menu opened (the right click's press moved it to the
// button under the pointer), not to the trigger area.
TEST(ui_context_menu_returns_the_focus_to_where_it_was) {
  Screen s;
  mount_context(s);
  Element* inside = s.get_by_role(Role::Button, "Inside");
  right_click(s, center_of(s.box(inside)));
  REQUIRE(s.query_by_role(Role::Menu));
  s.click(item(s, "Paste"));
  EXPECT_EQ(cm.paste, 1u);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(s.doc.focus == inside);
}

static Ref<Element*> g_caller_button;

TEST(ui_context_menu_preserves_cloned_button_ref) {
  Screen s;
  route(s);
  s.mount(+[]() -> Node* {
    g_caller_button = use_ref<Element*>(nullptr);
    return ContextMenu({},
                       ContextMenuTrigger({}, el(Tag::Button, "h-8 w-32", "Actions")->ref(g_caller_button)),
                       ContextMenuContent({}, ContextMenuItem({}, "Copy")));
  });
  Element* button = s.get_by_role(Role::Button, "Actions");
  EXPECT(g_caller_button.get() == button);
  s.focus(button);
  s.key(Key::Menu);
  REQUIRE(s.query_by_role(Role::Menu));
  EXPECT(g_caller_button.get() == button);
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(g_caller_button.get() == button);
  EXPECT(s.doc.focus == button);
}

TEST(ui_context_menu_disabled_trigger) {
  Screen s;
  mount_context(s, {.disabled = true});
  Element* area = s.get_by_test_id("area");
  EXPECT_EQ(attr_of(area, "data-disabled"), "");
  right_click(s, {250, 250});
  EXPECT(!s.query_by_role(Role::Menu));
  s.focus(s.get_by_role(Role::Button, "Inside"));
  s.key(Key::Menu);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT_EQ(cm.open_changes, 0u);
}

TEST(ui_context_menu_submenu) {
  Screen s;
  mount_context(s);
  s.focus(s.get_by_role(Role::Button, "Inside"));
  s.key(Key::Menu);
  REQUIRE(s.query_by_role(Role::Menu));
  s.key(Key::End);
  Element* st = item(s, "Share");
  REQUIRE(s.doc.focus == st);
  EXPECT_EQ(attr_of(st, "data-slot"), "context-menu-sub-trigger");
  s.key(Key::Right);
  Array<Element*> menus = s.query_all_by_role(Role::Menu);
  REQUIRE_EQ(menus.len, 2u);
  Element* sub = menus[1];
  EXPECT_EQ(attr_of(sub, "data-slot"), "context-menu-sub-content");
  EXPECT(s.doc.focus == item(s, "Email"));
  EXPECT_EQ(attr_of(item(s, "Email"), "data-slot"), "context-menu-item");
  EXPECT(s.box(sub).x0 >= s.box(st).x1 - 1);
  s.key(Key::Left);
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 1u);
  EXPECT(s.doc.focus == st);
  s.key(Key::Right);
  s.key(Key::Escape);  // closes the whole menu
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 0u);
}

TEST(ui_context_menu_non_modal) {
  Screen s;
  mount_context(s, {.modal = false});
  right_click(s, {250, 250});
  REQUIRE(s.query_by_role(Role::Menu));
  s.click(s.get_by_role(Role::Button, "Page"));  // the page takes the press
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT_EQ(cm.page, 1u);
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Page"));
}

// A trigger inside another trigger: the inner menu opens, not the outer one.
static Node* NestedContextPage() {
  auto menu = [&](Node* area, Str label, u32* count) {
    return ContextMenu({}, ContextMenuTrigger({}, area),
                       ContextMenuContent({},
                                          ContextMenuItem({.on_select = [count](Event&) { (*count)++; }}, label)));
  };
  Node* inner = menu(div("m-10 h-20 w-40")->test_id("inner"), "Inner item", &cm.inner);
  return div("relative h-[768px] w-full", menu(div("absolute top-[50px] left-[50px] h-[300px] w-[400px]", inner), "Outer item", &cm.outer));
}

TEST(ui_context_menu_nested_triggers) {
  Screen s;
  cm = CmLog{};
  route(s);
  s.mount(NestedContextPage);
  right_click(s, center_of(s.box(s.get_by_test_id("inner"))));
  REQUIRE_EQ(s.query_all_by_role(Role::Menu).len, 1u);
  EXPECT(s.query_by_role(Role::MenuItem, "Inner item"));
  s.key(Key::Escape);
  right_click(s, {70, 340});
  REQUIRE_EQ(s.query_all_by_role(Role::Menu).len, 1u);
  EXPECT(s.query_by_role(Role::MenuItem, "Outer item"));
}

TEST(ui_context_menu_unmount_while_open) {
  Screen s;
  mount_context(s);
  right_click(s, {250, 250});
  REQUIRE(s.query_by_role(Role::Menu));
  s.hover(item(s, "Share"));
  g_cm_mounted.set(false);
  s.act();
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 0u);
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 0u);
  EXPECT_EQ(overlay::overlay_stats(&s.doc).scopes, 0u);
  s.advance(500);
  EXPECT_EQ(s.errors, 0u);
}

TEST(ui_context_menu_item_handler_unmounts_the_menu) {
  Screen s;
  mount_context(s);
  right_click(s, {250, 250});
  REQUIRE(s.query_by_role(Role::Menu));
  cm.unmount_on_copy = true;
  s.click(item(s, "Copy"));
  EXPECT_EQ(cm.copy, 1u);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(!s.query_by_test_id("area"));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 0u);
  EXPECT_EQ(overlay::overlay_stats(&s.doc).scopes, 0u);
}

TEST(ui_context_menu_steady_state_does_not_allocate) {
  Screen s;
  mount_context(s);
  // Also cover the shortcut, disabled item and submenu trigger of the richer fixture.
  u64 cycle = 0;
  for (u32 i = 0; i < 3; i++) {
    u64 a0 = heap_alloc_count();
    right_click(s, {250, 250});
    s.key(Key::Escape);
    s.advance(300);
    cycle = heap_alloc_count() - a0;
    // Debug also grows the live render-region diagnostic map on the second open of this
    // nested fixture; the six-item tests above gate every warm cycle in either build.
    if (i > (IW_DEBUG ? 1u : 0u)) EXPECT_EQ(cycle, 0u);
  }
  right_click(s, {250, 250});
  REQUIRE(s.query_by_role(Role::Menu));
  Element* copy = item(s, "Copy");
  Element* paste = item(s, "Paste");
  auto round = [&] {
    s.hover(copy);
    s.hover(paste);
    s.key(Key::Home);
    s.key(Key::Down);
    s.key(Key::End);
  };
  round();
  round();
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 4; i++) round();
  EXPECT_EQ(heap_alloc_count() - a0, 0u);
  if (test::verbose()) printf("  context menu open and close: %llu heap allocations once warm\n", (unsigned long long)cycle);
}

TEST(ui_context_menu_gallery_examples_open_and_close) {
  Screen s;
  route(s);
  s.mount(gallery::ContextMenuPage);
  Array<Element*> triggers;
  collect_slot(s.doc.root, "context-menu-trigger", &triggers);
  EXPECT(triggers.len >= 10);
  for (Element* t : triggers) {
    s.focus(t);
    s.key(Key::F10, platform::ModShift);
    REQUIRE_EQ(s.query_all_by_role(Role::Menu).len, 1u);
    s.key(Key::Escape);
    EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 0u);
    EXPECT(s.doc.focus == t);
  }
  right_click(s, center_of(s.box(triggers[0])));
  EXPECT_EQ(s.query_all_by_role(Role::Menu).len, 1u);
  EXPECT_EQ(s.errors, 0u);
}

TEST(ui_menubar_orphan_part_diagnostic) {
  const char* message = components::detail::menubar_diagnostic({}, nullptr);
  REQUIRE(message);
  EXPECT(find(cstr(message), "wrap the menus in Menubar(ui, {...}, ...)") >= 0);
}

TEST(ui_menubar_gallery_keyboard_and_hover) {
  Screen s;
  route(s);
  s.mount(gallery::MenubarPage);
  auto* file = item(s, "File");
  auto* edit = item(s, "Edit");
  REQUIRE(file && edit);
  s.hover(edit);
  EXPECT(!s.query_by_role(Role::Menu));
  s.key(Key::F10);
  EXPECT(s.doc.focus == file);
  s.key(Key::Right);
  EXPECT(s.doc.focus == edit);
  s.key(Key::Down);
  EXPECT(s.doc.focus == item(s, "Undo"));
  s.key(Key::Left);
  EXPECT(s.doc.focus == item(s, "New Tab"));
  s.key(Key::Right);
  EXPECT(s.doc.focus == item(s, "Undo"));
  s.hover(file);
  REQUIRE(item(s, "New Tab"));
  EXPECT_EQ(attr_of(file, "aria-expanded"), "true");
  EXPECT_EQ(attr_of(edit, "aria-expanded"), "false");
  s.key(Key::Escape);
  EXPECT(s.doc.focus == file);
  EXPECT(!s.query_by_role(Role::Menu));
  s.blur();
  s.key(Key::F10, platform::ModShift);
  EXPECT(s.doc.focus != file);
  events_handle(&s.doc, {.kind = platform::EventKind::KeyDown, .mods = platform::ModAlt, .key = Key::Alt});
  s.key(Key::F, platform::ModAlt);
  events_handle(&s.doc, {.kind = platform::EventKind::KeyUp, .key = Key::Alt});
  EXPECT(s.doc.focus != file);
  s.key(Key::Alt);
  EXPECT(s.doc.focus == file);
}

TEST(ui_menubar_controlled_switch_skips_disabled_and_respects_edges) {
  Screen s;
  route(s);
  String request;
  u32 calls = 0;
  auto page = +[](const MenubarProps& p) -> Node* {
    auto menu = [&](Str label, bool disabled) {
      return MenubarMenu({.value = label},
                         MenubarTrigger({.disabled = disabled}, label),
                         MenubarContent({}, MenubarItem({}, "Action")));
    };
    return Menubar(p, menu("File", false), menu("Unavailable", true), menu("Edit", false));
  };
  s.mount(page, MenubarProps{.value = "File", .loop = false,
                             .on_value_change = [&](Str next) { request = String(next); ++calls; }});
  Element* file = item(s, "File");
  Element* edit = item(s, "Edit");
  auto* content = s.get_by_role(Role::Menu);
  REQUIRE(file && edit && content);
  EXPECT_EQ(attr_of(file, "aria-controls"), attr_of(content, "id"));
  EXPECT_EQ(attr_of(content, "aria-labelledby"), attr_of(file, "id"));
  s.key(Key::Left);
  EXPECT_EQ(calls, 0u);
  s.key(Key::Right);
  EXPECT_EQ(calls, 1u);
  EXPECT_EQ(request.str(), "Edit");
  EXPECT_EQ(attr_of(edit, "aria-expanded"), "false");
  s.key(Key::Escape);
  EXPECT_EQ(calls, 2u);
  EXPECT_EQ(request.str(), "");
  EXPECT_EQ(attr_of(file, "aria-expanded"), "true");
}

TEST(ui_menubar_pointer_open_switch_and_select) {
  Screen s;
  route(s);
  s.mount(gallery::MenubarExample);
  auto* file = item(s, "File");
  auto* edit = item(s, "Edit");
  s.click(file);
  REQUIRE(s.doc.focus == s.get_by_role(Role::Menu));
  s.key(Key::Left);  // wrap from the pointer-opened content, not an item
  EXPECT_EQ(attr_of(item(s, "Profiles"), "aria-expanded"), "true");
  s.hover(edit);
  s.click(item(s, "Undo"));
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(s.doc.focus == edit);
}

TEST(ui_menubar_submenu_arrow_precedence) {
  Screen s;
  route(s);
  s.mount(gallery::MenubarExample);
  s.key(Key::F10);
  s.key(Key::Enter);
  auto* share = item(s, "Share");
  REQUIRE(share);
  s.focus(share);
  s.key(Key::Right);
  EXPECT(s.doc.focus == item(s, "Email Link"));
  s.key(Key::Left);
  EXPECT(s.doc.focus == share);
  s.key(Key::Right);
  s.key(Key::Right);
  EXPECT(s.doc.focus == item(s, "Undo"));
  s.key(Key::Escape);
  EXPECT(s.doc.focus == item(s, "Edit"));
}

struct BarProbe {
  StateHandle<bool> file, outside;
  StateHandle<Str> value;
  MenuContentCallbacks on;
  Fn<void(Str)> change;
};

static Node* ProbeMenubar(BarProbe* const& p) {
  p->file = use_state(true);
  p->outside = use_state(true);
  p->value = use_state(Str("File"));
  auto menu = [&](Str name) {
    return MenubarMenu({.value = name}, MenubarTrigger({}, name),
                       MenubarContent({.on = p->on}, MenubarItem({}, "Action")))->key(name);
  };
  return div("", Menubar({.value = p->value.get(), .on_value_change = p->change},
                            p->file.get() ? menu("File") : nullptr, menu("Edit")),
                p->outside.get() ? el(Tag::Button, "absolute top-20 left-96", "Outside") : nullptr);
}

TEST(ui_menubar_outside_target_replaced_during_callback) {
  BarProbe p;
  Screen s;
  route(s);
  bool interact = false, stale = false, reused = false;
  p.on.on_pointer_down_outside = [&](Event& e) {
    Element* old = e.target;
    p.outside.set(false);
    s.ui.render();
    p.outside.set(true);
    s.ui.render();
    reused = s.get_by_role(Role::Button, "Outside") == old;
  };
  p.on.on_interact_outside = [&](Event& e) {
    if (e.type == EventType::PointerDown) { interact = true; stale = e.target != nullptr; }
  };
  s.mount(ProbeMenubar, &p);
  s.click(s.get_by_role(Role::Button, "Outside"));
  EXPECT(reused);
  EXPECT(!interact || !stale);
  REQUIRE(s.query_by_role(Role::Menu));
}

TEST(ui_menubar_callback_capture_survives_synchronous_unmount) {
  BarProbe p;
  Screen s;
  route(s);
  usize seen = 0;
  p.on.on_escape_key_down = [&s, &seen, marker = usize(271)](Event& e) {
    e.prevent_default();
    s.ui.unmount();
    seen = marker;
  };
  s.mount(ProbeMenubar, &p);
  s.key(Key::Escape);
  EXPECT_EQ(seen, 271u);
}

TEST(ui_menubar_listener_requests_and_nested_argument) {
  BarProbe p;
  Screen s;
  route(s);
  struct { bool nested = false, outer = false, arm = false; Element* edit = nullptr; u32 calls = 0; } log;
  p.change = [&](Str next) {
    ++log.calls;
    if (!log.arm) return;
    if (next == "File") {
      Event key{.type = EventType::KeyDown, .target = log.edit, .key = Key::Down};
      dispatch(&s.doc, key);
      log.outer = next == "File";
    } else {
      s.ui.unmount();
      log.nested = next == "Edit";
    }
  };
  s.mount(ProbeMenubar, &p);
  p.value.set({});
  s.act();
  auto* file = item(s, "File");
  log.edit = item(s, "Edit");
  auto request = [&](Element* t) {
    Event key{.type = EventType::KeyDown, .target = t, .key = Key::Down};
    dispatch(&s.doc, key);
  };
  request(file);
  u64 start = heap_alloc_count();
  request(file);
  request(log.edit);
  EXPECT_EQ(heap_alloc_count() - start, 0u);
  log.arm = true;
  request(file);
  EXPECT(log.nested && log.outer);
  EXPECT_EQ(log.calls, 5u);
}

TEST(ui_menubar_close_callback_capture_survives_unmount) {
  BarProbe p;
  Screen s;
  route(s);
  usize seen = 0;
  p.on.on_close_auto_focus = [&s, &seen, marker = usize(813)](Event&) {
    s.ui.unmount();
    seen = marker;
  };
  s.mount(ProbeMenubar, &p);
  p.value.set({});
  s.ui.render();
  s.ui.flush_layout_effects();
  EXPECT_EQ(seen, 813u);
}

TEST(ui_menubar_controlled_decline_and_removed_active_trigger) {
  BarProbe p;
  Screen s;
  route(s);
  u32 switches = 0;
  p.change = [&](Str v) {
    if (!v.len()) p.value.set({});
    else ++switches;
  };
  s.mount(ProbeMenubar, &p);
  auto* edit = item(s, "Edit");
  s.click(edit);
  REQUIRE(s.query_by_role(Role::Menu));
  s.key(Key::Escape);
  EXPECT(s.doc.focus == item(s, "File"));
  p.value.set("File");
  s.act();
  p.file.set(false);
  s.act();
  REQUIRE(!s.query_by_role(Role::Menu));
  s.unhover();
  u32 before = switches;
  s.hover(edit);
  EXPECT_EQ(switches, before);
}

TEST(ui_menubar_alt_pointer_activation_keeps_outside_focus) {
  BarProbe p;
  Screen s;
  route(s);
  s.mount(ProbeMenubar, &p);
  p.value.set({});
  s.act();
  auto* outside = s.get_by_role(Role::Button, "Outside");
  events_handle(&s.doc, {.kind = platform::EventKind::KeyDown, .mods = platform::ModAlt, .key = Key::Alt});
  s.click(outside);
  events_handle(&s.doc, {.kind = platform::EventKind::KeyUp, .key = Key::Alt});
  EXPECT(s.doc.focus == outside);
}

static void check_sibling_cache_growth(u32 live, bool menu, u32 max_slots, u32 max_grows, u32 hidden = 0) {
  struct Scene { u32 boxes, hidden; bool menu; };
  static StateHandle<bool> shown;
  Screen s;
  route(s);
  paint_invalidate(&s.doc);
  Footprint empty, mounted, removed;
  footprint(&s.rt, &empty);  // paint state, no cache slots yet
  u64 grows = iw_test_paint_slot_grows;
  s.mount(+[](const Scene& scene) {
    shown = use_state(true);
    if (!shown.get()) return div("")->key("empty");
    auto box = [&](u32 i) { return div("h-1")->key(i); };
    return div("", scene.menu ? component(gallery::MenubarExample) : nullptr, repeat(scene.boxes, box),
                  scene.hidden ? div("hidden", repeat(scene.hidden, box)) : nullptr)->key("full");
  }, Scene{live - (menu ? 11u : 2u) - (hidden ? 1u : 0u), hidden, menu});
  grows = iw_test_paint_slot_grows - grows;
  footprint(&s.rt, &mounted);
  shown.set(false);
  s.act();
  footprint(&s.rt, &removed);
  REQUIRE_EQ(mounted.paint_caches, live);
  REQUIRE_EQ(mounted.elements, live + hidden);
  REQUIRE_EQ(removed.paint_caches, 2u);
  REQUIRE_EQ(removed.child_indexes, 0u);
  u64 chunks = removed.paint - empty.paint;
  if (test::verbose()) printf("  %s %u -> 2 live (%u hidden descendants): %llu -> %llu paint bytes; %llu chunk bytes; %llu in-paint grows\n",
                              menu ? "menu" : "ordinary", live, hidden, (unsigned long long)mounted.paint,
                              (unsigned long long)removed.paint, (unsigned long long)chunks, (unsigned long long)grows);
  EXPECTF(chunks < (max_slots + 1) * sizeof(PaintCache), "%u live: %llu retained chunk bytes", live, (unsigned long long)chunks);
  EXPECTF(grows <= max_grows, "%u live: %llu in-paint grows", live, (unsigned long long)grows);
  if (!menu) {
    EXPECT_EQ(chunks / sizeof(PaintCache), max_slots);
    EXPECT_EQ(grows, max_grows);
  }
}

TEST(ui_menubar_siblings_bound_paint_cache_growth) {
  check_sibling_cache_growth(83, true, 128, 1);
  check_sibling_cache_growth(83, true, 128, 1, 512);
  check_sibling_cache_growth(257, true, 320, 1);
  check_sibling_cache_growth(320, true, 320, 1);
  check_sibling_cache_growth(321, true, 384, 2);
  check_sibling_cache_growth(513, true, 576, 2);
  check_sibling_cache_growth(257, false, 512, 2);
}

// #361: a settled, never-opened Menubar document with 53 ordinary boxes (64 live caches). One
// update adds 64, 64, 64 and 1 fresh children under four already-painted boxes (257 live). The
// fresh runs are separated by cached parents, yet the update should size one chunk for all of them,
// like the cold 257 mount above (one grow, 320 slots).
TEST(ui_menubar_incremental_growth_across_parents) {
  static StateHandle<bool> shown, grown;
  Screen s;
  route(s);
  paint_invalidate(&s.doc);
  Footprint empty, settled, grown_fp, removed;
  footprint(&s.rt, &empty);
  u64 mount_grows = iw_test_paint_slot_grows;
  s.mount(+[]() {
    shown = use_state(true);
    grown = use_state(false);
    if (!shown.get()) return div("")->key("empty");
    static constexpr u32 kParents[] = {0, 17, 34, 52}, kAdded[] = {64, 64, 64, 1};
    auto leaf = [&](u32 i) { return div("h-1")->key(i); };
    auto box = [&](u32 i) {
      u32 n = 0;
      for (u32 k = 0; k < 4; ++k)
        if (grown.get() && kParents[k] == i) n = kAdded[k];
      return div("h-1", repeat(n, leaf))->key(i);
    };
    return div("", component(gallery::MenubarExample), repeat(53, box))->key("full");
  });
  mount_grows = iw_test_paint_slot_grows - mount_grows;
  s.rt.frame(s.canvas);
  footprint(&s.rt, &settled);
  REQUIRE_EQ(settled.paint_caches, 64u);
  REQUIRE(!s.query_by_role(Role::Menu));
  u64 grows = iw_test_paint_slot_grows;
  grown.set(true);
  s.act();
  grows = iw_test_paint_slot_grows - grows;
  footprint(&s.rt, &grown_fp);
  REQUIRE_EQ(grown_fp.paint_caches, 257u);
  shown.set(false);
  s.act();
  footprint(&s.rt, &removed);
  REQUIRE_EQ(removed.paint_caches, 2u);
  REQUIRE_EQ(removed.child_indexes, 0u);
  u64 chunks = removed.paint - empty.paint;
  if (test::verbose()) printf("  64 -> 257 live in one update: %llu in-paint grows (mount %llu); %llu chunk bytes, %llu slots\n",
                              (unsigned long long)grows, (unsigned long long)mount_grows, (unsigned long long)chunks,
                              (unsigned long long)(chunks / sizeof(PaintCache)));
  EXPECT_EQ(mount_grows, 0u);
  EXPECTF(grows <= 1, "%llu in-paint grows for one update", (unsigned long long)grows);
  EXPECTF(chunks < 321 * sizeof(PaintCache), "%llu retained chunk bytes", (unsigned long long)chunks);
}

// #361: an ordinary-first document (its first chunk holds 256 ordinary slots) mounts a closed
// dropdown, reaches 256 live caches, opens it (a 64-slot reservation outside paint), closes it and
// grows to 321 live caches. Ordinary growth should fill the partial 256 block: 512 slots, not 576.
TEST(ui_menu_late_reservation_counts_toward_ordinary_growth) {
  static StateHandle<bool> shown, menu;
  static StateHandle<u32> boxes;
  Screen s;
  route(s);
  paint_invalidate(&s.doc);
  Footprint empty, first, at256, opened, closed, at321, removed;
  footprint(&s.rt, &empty);
  u64 early = iw_test_paint_slot_grows;
  s.mount(+[]() {
    shown = use_state(true);
    menu = use_state(false);
    boxes = use_state(16u);
    if (!shown.get()) return div("")->key("empty");
    auto box = [&](u32 i) { return div("h-1")->key(i); };
    return div("", menu.get() ? component(reopen_page, false) : nullptr, repeat(boxes.get(), box))->key("full");
  });
  footprint(&s.rt, &first);
  REQUIRE(!s.doc.transient_labels);
  REQUIRE_EQ(first.paint - empty.paint, 256 * sizeof(PaintCache) + sizeof(void*));  // one ordinary chunk
  menu.set(true);
  s.act();
  Footprint with_menu;
  footprint(&s.rt, &with_menu);
  REQUIRE(s.doc.transient_labels);
  boxes.set(boxes.get() + 256 - with_menu.paint_caches);
  s.act();
  footprint(&s.rt, &at256);
  REQUIRE_EQ(at256.paint_caches, 256u);
  REQUIRE_EQ(iw_test_paint_slot_grows - early, 1u);  // still the first ordinary chunk
  // 256 live caches fill the first chunk: new popup caches without an in-paint grow prove the reservation.
  u64 grows = iw_test_paint_slot_grows;
  s.click(s.get_by_test_id("trigger"));
  REQUIRE(s.query_by_role(Role::Menu));
  footprint(&s.rt, &opened);
  REQUIRE(opened.paint_caches > 256u);
  EXPECT_EQ(iw_test_paint_slot_grows, grows);  // reserved before paint
  REQUIRE(opened.paint - at256.paint >= 64 * sizeof(PaintCache));
  s.key(Key::Escape);
  s.advance(300);
  REQUIRE(!s.query_by_role(Role::Menu));
  footprint(&s.rt, &closed);
  REQUIRE(closed.paint_caches < 321u);
  grows = iw_test_paint_slot_grows;
  boxes.set(boxes.get() + 321 - closed.paint_caches);
  s.act();
  grows = iw_test_paint_slot_grows - grows;
  footprint(&s.rt, &at321);
  REQUIRE_EQ(at321.paint_caches, 321u);
  shown.set(false);
  s.act();
  footprint(&s.rt, &removed);
  REQUIRE(removed.paint_caches <= 3u);  // the root, its empty div and a closed menu's portal layer
  REQUIRE_EQ(removed.child_indexes, 0u);
  u64 chunks = removed.paint - empty.paint;
  if (test::verbose()) printf("  ordinary 256, open %u (+%llu B), closed %u, 321 live: %llu in-paint grows; %llu chunk bytes, %llu slots\n",
                              opened.paint_caches, (unsigned long long)(opened.paint - at256.paint), closed.paint_caches, (unsigned long long)grows,
                              (unsigned long long)chunks, (unsigned long long)(chunks / sizeof(PaintCache)));
  EXPECT_EQ(grows, 1u);
  EXPECT_EQ(chunks, 512 * sizeof(PaintCache) + 3 * sizeof(void*));
}

TEST(ui_menubar_scroll_spare_ends_with_last_lease) {
  static StateHandle<bool> bar, scroll;
  Screen s;
  route(s);
  s.mount(+[]() {
    bar = use_state(true);
    scroll = use_state(false);
    return div("", bar.get() ? component(gallery::MenubarExample) : nullptr,
                  scroll.get() ? div("h-4 overflow-auto")->test_id("scroll") : nullptr);
  });
  auto paint_bytes = [&] { Footprint f; footprint(&s.rt, &f); return f.paint; };
  auto cycle_scroll = [&] {
    scroll.set(true);
    s.act();
    auto* box = s.get_by_test_id("scroll");
    REQUIRE(box && box->paint_cache && box->paint_cache->scrolled);
    scroll.set(false);
    s.act();
  };
  u64 initial = paint_bytes();
  REQUIRE(s.doc.transient_labels);
  cycle_scroll();
  u64 leased = paint_bytes();
  bar.set(false);
  s.act();
  REQUIRE(!s.doc.transient_labels);
  u64 released = paint_bytes();
  cycle_scroll();
  u64 ordinary = paint_bytes();
  if (test::verbose()) printf("  paint bytes: initial %llu, with spare %llu, last lease gone %llu, ordinary cycle %llu\n",
                              (unsigned long long)initial, (unsigned long long)leased,
                              (unsigned long long)released, (unsigned long long)ordinary);
  EXPECT_EQ(leased, initial + sizeof(ScrollPainted));
  EXPECT_EQ(released, initial);
  EXPECT_EQ(ordinary, initial);
}

TEST(ui_menubar_closed_frames_and_warm_cycles) {
  Screen s;
  route(s);
  // Opening content also opts into recycling, so warm cycles alone cannot detect a missing root lease.
  u64 before_mount = iw_test_paint_slot_grows;
  s.mount(gallery::MenubarExample);
  u64 mount_grows = iw_test_paint_slot_grows - before_mount;
  s.key(Key::F10);
  u64 opened = 0, closed_menu = 0;
  for (u32 i = 0; i < 4; ++i) {
    u64 start = heap_alloc_count();
    s.key(Key::Down);
    opened = heap_alloc_count() - start;
    REQUIRE(s.query_by_role(Role::Menu));
    start = heap_alloc_count();
    s.key(Key::Escape);
    s.advance(300);
    closed_menu = heap_alloc_count() - start;
    REQUIRE(!s.query_by_role(Role::Menu));
    if (i) {
      EXPECT_EQ(opened, 0u);
      EXPECT_EQ(closed_menu, 0u);
    }
  }
  REQUIRE(s.doc.focus == item(s, "File"));
  REQUIRE(!s.query_by_role(Role::Menu));
  auto frame = [&] { s.rt.frame(s.canvas); };
  frame();
  u64 start = heap_alloc_count();
  for (u32 i = 0; i < 32; ++i) frame();
  u64 closed = heap_alloc_count() - start;
  EXPECT_EQ(closed, 0u);
  EXPECT_EQ(mount_grows, 0u);
  if (test::verbose()) printf("  initially closed Menubar: %llu in-paint chunk allocations\n", (unsigned long long)mount_grows);
  if (test::verbose()) printf("  menubar: 32 closed frames %llu allocations; warm open %llu, close %llu allocations\n",
                             (unsigned long long)closed, (unsigned long long)opened, (unsigned long long)closed_menu);
}

TEST(ui_menu_radio_group_controlled_string_update) {
  for (u32 mode = 0; mode < 2; ++mode) {
    Screen s;
    route(s);
    s.mount(
        +[](const u32& m) -> Node* {
          StateHandle<String> pos = use_state_with([] { return String("top"); });
          return DropdownMenu({},
                              DropdownMenuTrigger({}, el(Tag::Button, "h-9 w-24", "Open")),
                              DropdownMenuContent({},
                                                  DropdownMenuRadioGroup({.value = pos.get().str(),
                                                                          .on_value_change =
                                                                              [pos, m](Str v) {
                                                                                if (m == 0)
                                                                                  pos.update([v](String& cur) {
                                                                                    cur.clear();
                                                                                    cur.append(v);
                                                                                  });
                                                                                else pos.set(String(v));
                                                                              }},
                                                                         DropdownMenuRadioItem({.value = "top"}, "Top"),
                                                                         DropdownMenuRadioItem({.value = "end"}, "End"))));
        },
        mode);
    Element* trigger = s.get_by_role(Role::Button, "Open");
    s.click(trigger);
    EXPECT_EQ(attr_of(s.get_by_role(Role::MenuItemRadio, "Top"), "aria-checked"), "true");
    EXPECT_EQ(attr_of(s.get_by_role(Role::MenuItemRadio, "End"), "aria-checked"), "false");
    s.click(s.get_by_role(Role::MenuItemRadio, "End"));
    s.click(trigger);
    EXPECT_EQ(attr_of(s.get_by_role(Role::MenuItemRadio, "End"), "aria-checked"), "true");
    EXPECT_EQ(attr_of(s.get_by_role(Role::MenuItemRadio, "Top"), "aria-checked"), "false");
  }
}

TEST(ui_menu_item_callbacks_survive_synchronous_unmount) {
  // Plain MenuItem on_select, MenuCheckboxItem on_checked_change, and MenuRadioGroup on_value_change.
  for (u32 kind = 0; kind < 3; ++kind) {
    struct Probe {
      Screen* s;
      u32 kind;
      usize seen = 0;
      bool checked = false;
      String radio;
    } probe{nullptr, kind};
    Screen s;
    route(s);
    probe.s = &s;
    s.mount(
        +[](Probe* const& p) -> Node* {
          Str end_val = fmt("end-%u", p->kind);
          return DropdownMenu({.default_open = true},
                              DropdownMenuTrigger({}, el(Tag::Button, "h-9 w-24", "Open")),
                              DropdownMenuContent({},
                                                  DropdownMenuItem({.on_select =
                                                                        [p, marker = usize(419)](Event&) {
                                                                          p->s->ui.unmount();
                                                                          p->seen = marker;
                                                                        }},
                                                                   "Run"),
                                                  DropdownMenuCheckboxItem({.checked = false,
                                                                            .on_checked_change =
                                                                                [p, marker = usize(421)](bool v) {
                                                                                  p->s->ui.unmount();
                                                                                  p->seen = marker;
                                                                                  p->checked = v;
                                                                                }},
                                                                           "Flag"),
                                                  DropdownMenuRadioGroup({.value = "top",
                                                                          .on_value_change =
                                                                              [p, marker = usize(431)](Str v) {
                                                                                p->s->ui.unmount();
                                                                                p->seen = marker;
                                                                                p->radio = String(v);
                                                                              }},
                                                                         DropdownMenuRadioItem({.value = "top"}, "Top"),
                                                                         DropdownMenuRadioItem({.value = end_val}, "End"))));
        },
        &probe);
    if (kind == 0) {
      s.click(s.get_by_role(Role::MenuItem, "Run"));
      EXPECT_EQ(probe.seen, 419u);
    } else if (kind == 1) {
      s.click(s.get_by_role(Role::MenuItemCheckbox, "Flag"));
      EXPECT_EQ(probe.seen, 421u);
      EXPECT(probe.checked);
    } else {
      s.click(s.get_by_role(Role::MenuItemRadio, "End"));
      EXPECT_EQ(probe.seen, 431u);
      EXPECT_EQ(probe.radio.str(), "end-2");
    }
    EXPECT(!s.query_by_role(Role::Menu));
  }
}

TEST(ui_menubar_clicking_open_trigger_closes_menu) {
  Screen s;
  route(s);
  s.mount(gallery::MenubarExample);
  Element* file = item(s, "File");
  REQUIRE(file);
  s.click(file);
  REQUIRE(s.query_by_role(Role::Menu));
  EXPECT_EQ(attr_of(file, "aria-expanded"), "true");
  s.click(file);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT_EQ(attr_of(file, "aria-expanded"), "false");
  s.click(file);
  EXPECT(s.query_by_role(Role::Menu));
  EXPECT_EQ(attr_of(file, "aria-expanded"), "true");
}
}  // namespace iw::ui::test_menu
