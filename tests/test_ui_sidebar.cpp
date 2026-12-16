#include "test.h"
#include "ui/components/sidebar.h"
#include "ui/testing.h"
#include "../apps/gallery/sidebar_demo.h"

namespace iw::ui::test_sidebar {
using namespace components;
using testing::Role;
using testing::Screen;

static void report_screen_errors(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "%s", m); };
}

struct WorkspaceProps {
  SidebarProps sidebar;
  SidebarProviderProps provider;
};
static Node* workspace(const WorkspaceProps& p) {
  return SidebarProvider(p.provider,
      components::Sidebar(p.sidebar,
          SidebarContent({}, SidebarMenu({}, SidebarMenuItem({},
              SidebarMenuButton({.active = true, .label = "Inbox", .href = "/inbox"}, icon("", icons::Mail), "Inbox")),
              SidebarMenuItem({}, SidebarMenuButton({.disabled = true, .href = "/archive"}, "Archive")))),
          SidebarRail({})),
      SidebarInset({}, SidebarTrigger({}), el(Tag::Input, "")->aria("label", "Search")));
}

TEST(sidebar_ctrl_b_closes_portalled_mobile_sheet) {
  int writes = 0;
  Screen s;
  report_screen_errors(s);
  s.mount(workspace, WorkspaceProps{{}, {.on_open_change = [&writes](bool) { ++writes; }}});
  s.resize({767, 600});
  auto* toggle = s.get_by_role(Role::Button, "Toggle sidebar");
  REQUIRE(toggle);
  for (int on_close = 0; on_close < 2; ++on_close) {
    s.focus(toggle);
    s.key(platform::Key::B, platform::ModCtrl);
    auto* dialog = s.query_by_role(Role::Dialog, "Navigation");
    REQUIRE(dialog);
    auto* target = on_close ? s.within(dialog).get_by_role(Role::Button, "Close")
                           : s.within(dialog).get_by_role(Role::Link, "Inbox");
    REQUIRE(target);
    s.focus(target);
    s.key(platform::Key::B, platform::ModCtrl | platform::ModShift);
    REQUIRE(s.doc.focus == target);
    s.key(platform::Key::B, platform::ModCtrl);
    s.advance(600);
    REQUIRE(!s.query_by_role(Role::Dialog));
    EXPECT(s.doc.focus == toggle);
    EXPECT_EQ(writes, 0);
  }
}

TEST(sidebar_mobile_sheet_preserves_desktop_preference) {
  int writes = 0;
  Screen s;
  report_screen_errors(s);
  s.mount(workspace, WorkspaceProps{{.side = SidebarSide::Right},
      {.default_open = false, .on_open_change = [&writes](bool) { ++writes; }}});
  s.resize({767, 600});
  REQUIRE(!s.query_by_role(Role::Navigation));
  auto* toggle = s.get_by_role(Role::Button, "Toggle sidebar");
  REQUIRE(toggle);
  s.click(toggle);
  REQUIRE(s.query_by_role(Role::Dialog, "Navigation"));
  REQUIRE(s.query_by_role(Role::Link, "Inbox"));
  auto* close = s.get_by_role(Role::Button, "Close");
  s.focus(close);
  s.key(platform::Key::Tab);
  EXPECT(s.doc.focus == s.get_by_role(Role::Link, "Inbox"));
  s.key(platform::Key::Escape);
  EXPECT(s.doc.focus == toggle);
  s.advance(600);
  EXPECT(!s.query_by_role(Role::Dialog));
  s.focus(toggle);
  s.key(platform::Key::B, platform::ModCtrl);
  REQUIRE(s.query_by_role(Role::Dialog));
  s.advance(600);
  s.click_at({1, 200});
  s.advance(600);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == toggle);
  s.click(toggle);
  s.resize({768, 600});
  REQUIRE(!s.query_by_role(Role::Dialog));
  auto* nav = s.get_by_role(Role::Navigation);
  REQUIRE(nav);
  EXPECT(find_attr(nav, "data-state")->value == "collapsed");
  s.resize({390, 600});
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT_EQ(writes, 0);
}

static void select_team_workspace(Screen& s) {
  auto* trigger = s.query_by_role(Role::Button, "Personal workspace");
  REQUIRE(trigger);
  s.focus(trigger);
  s.key(platform::Key::Enter);
  REQUIRE(s.query_by_role(Role::MenuItem, "Team workspace"));
  s.key(platform::Key::End);
  s.key(platform::Key::Enter);
  EXPECT(!s.query_by_role(Role::Menu));
  auto* selected = s.get_by_role(Role::Button, "Team workspace");
  REQUIRE(selected);
  EXPECT(s.doc.focus == selected);
}

TEST(sidebar_popup_gallery_selects_workspace) {
  Screen s;
  report_screen_errors(s);
  s.mount(gallery::SidebarPage);
  s.resize({700, 840});
  auto* example = s.query_by_test_id("sidebar-offcanvas");
  REQUIRE(example);
  auto* toggle = s.within(example).query_by_role(Role::Button, "Toggle sidebar");
  REQUIRE(toggle);
  s.click(toggle);
  REQUIRE(s.query_by_role(Role::Dialog, "Offcanvas navigation"));
  select_team_workspace(s);
  EXPECT(s.query_by_role(Role::Dialog, "Offcanvas navigation"));
}

TEST(sidebar_gallery_choices_survive_completed_sheet_exit) {
  Screen s;
  report_screen_errors(s);
  s.mount(gallery::SidebarPage);
  s.resize({700, 840});
  auto toggle = [&](Str example) {
    auto* section = s.get_by_test_id(example);
    s.focus(s.within(section).get_by_role(Role::Button, "Toggle sidebar"));
    s.key(platform::Key::Enter);
  };
  auto close_sheet = [&] {
    s.key(platform::Key::Escape);
    s.advance(600);
    return !s.query_by_role(Role::Dialog);
  };
  auto show_notifications = [&] {
    s.focus(s.get_by_role(Role::Button, "Preferences"));
    s.key(platform::Key::Enter);
    return s.get_by_role(Role::MenuItemCheckbox, "Show notifications");
  };

  toggle("sidebar-offcanvas");
  select_team_workspace(s);
  REQUIRE(close_sheet());
  toggle("sidebar-offcanvas");
  EXPECT(s.query_by_role(Role::Button, "Team workspace"));
  REQUIRE(close_sheet());

  toggle("sidebar-icons");
  auto* item = show_notifications();
  REQUIRE(item && find_attr(item, "aria-checked"));
  EXPECT_EQ(find_attr(item, "aria-checked")->value, "true");
  s.focus(item);
  s.key(platform::Key::Enter);
  REQUIRE(!s.query_by_role(Role::Menu));
  REQUIRE(close_sheet());
  toggle("sidebar-icons");
  item = show_notifications();
  REQUIRE(item && find_attr(item, "aria-checked"));
  EXPECT_EQ(find_attr(item, "aria-checked")->value, "false");
}

TEST(sidebar_popup_gallery_selects_workspace_on_desktop) {
  Screen s;
  report_screen_errors(s);
  s.mount(gallery::SidebarPage);
  s.resize({1024, 840});
  REQUIRE(s.query_by_role(Role::Navigation, "Offcanvas navigation"));
  select_team_workspace(s);
}

TEST(sidebar_desktop_variants_rail_and_navigation) {
  constexpr SidebarVariant variants[] = {SidebarVariant::Sidebar, SidebarVariant::Floating, SidebarVariant::Inset};
  constexpr SidebarCollapsible modes[] = {SidebarCollapsible::Offcanvas, SidebarCollapsible::Icon, SidebarCollapsible::None};
  for (auto v : variants) {
    for (auto mode : modes) {
      Screen s;
      s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "%s", m); };
      int writes = 0;
      s.mount(workspace, WorkspaceProps{{.side = SidebarSide::Right, .variant = v, .collapsible = mode},
          {.on_open_change = [&writes](bool open) { EXPECT(open == (writes != 0)); ++writes; }, .classes = "h-48"}});
      auto* nav = s.get_by_role(Role::Navigation);
      auto* inbox = s.get_by_role(Role::Link, "Inbox");
      auto* disabled = s.get_by_role(Role::Link, "Archive");
      REQUIRE(nav && inbox && disabled);
      EXPECT(nav->rect.x0 > s.get_by_role(Role::Main)->rect.x0);
      EXPECT(!is_tabbable(disabled) && !find_attr(disabled, "href"));
      REQUIRE(find_attr(inbox, "aria-current"));
      EXPECT(find_attr(inbox, "aria-current")->value == "page");
      auto* trigger = s.query_by_role(Role::Button, "Toggle sidebar");
      if (mode == SidebarCollapsible::None) {
        EXPECT(!trigger && !s.query_by_role(Role::Button, "Toggle sidebar rail"));
        s.focus(inbox);
        s.key(platform::Key::B, platform::ModCtrl);
        EXPECT_EQ(writes, 0);
        continue;
      }
      REQUIRE(trigger);
      f32 expanded = nav->rect.w();
      s.click(s.get_by_role(Role::Button, "Toggle sidebar rail"));
      EXPECT_EQ(writes, 1);
      EXPECT(nav->rect.w() < expanded);
      EXPECT(is_tabbable(inbox) == (mode == SidebarCollapsible::Icon));
      EXPECT(find_attr(trigger, "aria-expanded")->value == "false");
      s.click(trigger);
      EXPECT_EQ(writes, 2);
      EXPECT(nav->rect.w() == expanded && is_tabbable(inbox));
    }
  }
}

TEST(sidebar_controlled_shortcut_scope_and_persistence) {
  int requests = 0;
  Screen s;
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "%s", m); };
  s.mount(+[](const SidebarProviderProps& p) {
    return div("", workspace({{.label = "Controlled"}, p}),
                  workspace({{.label = "Independent"}, {.default_open = false}}));
  }, SidebarProviderProps{.open = true,
        .on_open_change = [&requests](bool next) { EXPECT(!next); ++requests; }});
  auto* nav = s.get_by_role(Role::Navigation, "Controlled");
  auto* other = s.get_by_role(Role::Navigation, "Independent");
  REQUIRE(nav && other);
  auto inputs = s.get_all_by_role(Role::Textbox);
  s.focus(inputs[0]);
  s.key(platform::Key::B, platform::ModCtrl);
  EXPECT_EQ(requests, 0);
  auto triggers = s.get_all_by_role(Role::Button, "Toggle sidebar");
  REQUIRE_EQ(triggers.len, 2u);
  s.focus(triggers[0]);
  Event repeat{.type = EventType::KeyDown, .target = triggers[0], .key = platform::Key::B,
               .mods = platform::ModCtrl, .repeat = true};
  s.dispatch(repeat);
  repeat.repeat = false;
  repeat.prevent_default();
  s.dispatch(repeat);
  s.key(platform::Key::B, platform::ModCtrl | platform::ModShift);
  EXPECT_EQ(requests, 0);
  s.key(platform::Key::B, platform::ModCtrl);
  EXPECT_EQ(requests, 1);
  EXPECT(find_attr(nav, "data-state")->value == "expanded");
  EXPECT(find_attr(other, "data-state")->value == "collapsed");
  s.focus(triggers[1]);
  s.key(platform::Key::B, platform::ModCtrl);
  EXPECT_EQ(requests, 1);
  EXPECT(find_attr(other, "data-state")->value == "expanded");
}

static Node* two_resize_workspaces() {
  return div("", workspace({{.label = "First"}, {}}), workspace({{.label = "Second"}, {}}));
}

TEST(sidebar_resize_notifies_host_after_breakpoint_and_scale) {
  int requests = 0;
  Screen s;
  report_screen_errors(s);
  s.mount(two_resize_workspaces);
  s.resize({768, 600});
  REQUIRE_EQ(s.get_all_by_role(Role::Navigation).len, 2u);
  s.rt.request_frame = [&] {
    ++requests;
    EXPECT_EQ(s.doc.scale, 2.f);
  };
  s.rt.resize({767, 600}, 2);
  s.rt.request_frame = {};
  EXPECT_EQ(requests, 1);
  s.act();
  EXPECT(!s.query_by_role(Role::Navigation));
}

TEST(sidebar_mobile_toggle_controls_dialog_only_when_open) {
  Screen s;
  report_screen_errors(s);
  s.mount(workspace, WorkspaceProps{});
  s.resize({767, 600});
  auto* toggle = s.get_by_role(Role::Button, "Toggle sidebar");
  REQUIRE(toggle);
  EXPECT(!find_attr(toggle, "aria-controls"));
  s.click(toggle);
  auto* dialog = s.get_by_role(Role::Dialog, "Navigation");
  REQUIRE(dialog && find_attr(dialog, "id") && find_attr(toggle, "aria-controls"));
  EXPECT_EQ(find_attr(toggle, "aria-controls")->value, find_attr(dialog, "id")->value);
  s.key(platform::Key::Escape);
  s.advance(600);
  REQUIRE(!s.query_by_role(Role::Dialog));
  EXPECT(!find_attr(toggle, "aria-controls"));
}

TEST(sidebar_dismissed_sheet_skips_tab_during_exit) {
  Screen s({.animate = true});
  report_screen_errors(s);
  s.mount(workspace, WorkspaceProps{});
  s.resize({767, 600});
  auto* toggle = s.get_by_role(Role::Button, "Toggle sidebar");
  REQUIRE(toggle);
  s.click(toggle);
  s.advance(600);
  s.key(platform::Key::Escape);
  auto* closing = s.query_by_role(Role::Dialog, "Navigation");
  REQUIRE(closing && find_attr(closing, "data-state")->value == "closed");
  REQUIRE(s.doc.focus == toggle);
  auto* inbox = s.within(closing).get_by_role(Role::Link, "Inbox");
  REQUIRE(inbox);
  EXPECT(!is_tabbable(inbox));
  for (int i = 0; i < 4; ++i) {
    s.key(platform::Key::Tab);
    EXPECT(!(closing->state & StateFocusWithin));
  }
  s.advance(600);
  EXPECT(!s.query_by_role(Role::Dialog));
}

TEST(sidebar_desktop_to_mobile_repairs_only_outgoing_nav_focus) {
  Screen s;
  report_screen_errors(s);
  s.mount(two_resize_workspaces);
  s.resize({768, 600});
  auto* second = s.get_by_role(Role::Navigation, "Second");
  REQUIRE(second);
  auto* inbox = s.within(second).get_by_role(Role::Link, "Inbox");
  REQUIRE(inbox);
  s.focus(inbox);
  REQUIRE(s.doc.focus == inbox);
  s.resize({767, 600});
  auto toggles = s.get_all_by_role(Role::Button, "Toggle sidebar");
  REQUIRE_EQ(toggles.len, 2u);
  EXPECT(s.doc.focus == toggles[1]);

  s.resize({768, 600});
  auto inputs = s.get_all_by_role(Role::Textbox, "Search");
  REQUIRE_EQ(inputs.len, 2u);
  auto* input = inputs[0];
  s.focus(input);
  REQUIRE(s.doc.focus == input);
  s.resize({767, 600});
  EXPECT(s.doc.focus == input);
}

TEST(sidebar_ctrl_b_returns_focus_to_a_visible_control) {
  Screen s;
  s.mount([]() {
    return div("", workspace({{.label = "First"}, {}}), workspace({{.label = "Second"}, {}}));
  });
  auto* a = s.get_by_role(Role::Navigation, "First");
  auto* b = s.get_by_role(Role::Navigation, "Second");
  REQUIRE(a && b);
  auto* link = s.within(b).get_by_role(Role::Link, "Inbox");
  auto* rail = s.within(b).get_by_role(Role::Button, "Toggle sidebar rail");
  auto triggers = s.get_all_by_role(Role::Button, "Toggle sidebar");
  REQUIRE(link && rail && triggers.len == 2);
  s.focus(link);
  s.key(platform::Key::B, platform::ModCtrl);
  REQUIRE(s.doc.focus == rail || s.doc.focus == triggers[1]);
  EXPECT(is_tabbable(s.doc.focus));
  EXPECT(find_attr(a, "data-state")->value == "expanded");
  EXPECT(find_attr(b, "data-state")->value == "collapsed");
  s.key(platform::Key::B, platform::ModCtrl);
  EXPECT(find_attr(a, "data-state")->value == "expanded");
  EXPECT(find_attr(b, "data-state")->value == "expanded");
  EXPECT(is_tabbable(link));
}

TEST(sidebar_nested_inset_uses_nearest_provider_variant) {
  Screen s;
  s.mount([]() -> Node* {
    return SidebarProvider({},
        components::Sidebar({.variant = SidebarVariant::Inset}),
        SidebarInset({}, div("", SidebarProvider({},
            components::Sidebar({}),
            SidebarInset({}, "Inner content")->aria("label", "Inner workspace")->test_id("inner-main"))))
            ->aria("label", "Outer workspace"));
  });
  auto* outer = s.get_by_role(Role::Main, "Outer workspace");
  auto* inner = s.get_by_role(Role::Main, "Inner workspace");
  REQUIRE(outer && inner && outer != inner);
  EXPECT(inner == s.get_by_test_id("inner-main"));
  EXPECT_EQ(outer->style->layout.margin[SideTop].px, 8.f);
  EXPECT_EQ(inner->style->layout.margin[SideTop].px, 0.f);
  EXPECT(outer->style->radius[0] > 0 && outer->style->shadows);
  EXPECT(inner->style->radius[0] == 0 && !inner->style->shadows);
}

TEST(sidebar_ctrl_b_without_controls_keeps_focus_in_shortcut_workspace) {
  for (int with_save = 0; with_save <= 1; ++with_save) {
    Screen s;
    s.mount(+[](const int& save) {
      return div("", workspace({{.label = "A"}, {}}),
          SidebarProvider({},
              components::Sidebar({.label = "B"},
                  SidebarContent({}, el(Tag::Button, "", "Inbox"))),
              SidebarInset({}, workspace({{.label = "Nested"}, {}}), el(Tag::Input, ""),
                  save ? el(Tag::Button, "", "Save") : nullptr)));
    }, with_save);
    auto* a = s.get_by_role(Role::Navigation, "A");
    auto* b = s.get_by_role(Role::Navigation, "B");
    auto* nested = s.get_by_role(Role::Navigation, "Nested");
    REQUIRE(a && b && nested);
    s.focus(s.within(b).get_by_role(Role::Button, "Inbox"));
    s.key(platform::Key::B, platform::ModCtrl);
    REQUIRE(s.doc.focus);
    if (with_save) EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Save"));
    else EXPECT(s.doc.focus == b->parent && !is_tabbable(s.doc.focus));
    EXPECT(find_attr(b, "data-state")->value == "collapsed");
    EXPECT(find_attr(a, "data-state")->value == "expanded");
    EXPECT(find_attr(nested, "data-state")->value == "expanded");
    s.key(platform::Key::B, platform::ModCtrl);
    EXPECT(find_attr(b, "data-state")->value == "expanded");
    EXPECT(find_attr(a, "data-state")->value == "expanded");
    EXPECT(find_attr(nested, "data-state")->value == "expanded");
  }
}

TEST(sidebar_childless_links_skip_unchanged_views_and_callbacks) {
  struct Model {
    StateHandle<u32> tick;
    u32 clicked = 0;
    char first[3] = "/a", second[3] = "/a";
  } m;
  Screen s;
  s.mount(+[](Model* const& model) {
    model->tick = use_state(0u);
    u32 tick = model->tick.get();
    return div("", repeat(100, [&](u32 i) {
      Str href{i == 0 && tick >= 3 ? model->second : model->first, 2};
      Fn<void()> cb = [model] { model->clicked = 1; };
      if (i == 0 && tick >= 2) cb = [model] { model->clicked = 2; };
      return SidebarMenuButton({.label = "Page", .href = href, .on_click = cb})->key(i);
    }));
  }, &m);
  m.tick.set(1);
  s.act();
  EXPECT_EQ(s.rt.stats.render.rendered, 1);  // parent, no links
  m.tick.set(2);
  s.act();
  EXPECT_EQ(s.rt.stats.render.rendered, 2);  // parent and the changed callback
  auto links = s.get_all_by_role(Role::Link, "Page");
  REQUIRE_EQ(links.len, 100u);
  s.focus(links[0]);
  s.key(platform::Key::Enter);
  EXPECT_EQ(m.clicked, 2u);
  m.tick.set(3);
  s.act();
  EXPECT_EQ(s.rt.stats.render.rendered, 2);  // equal text but a different borrowed view
}

TEST(sidebar_controlled_parent_updates_and_link_activation) {
  constexpr static Route home{.index = true};
  constexpr static Route inbox{.path = "inbox"};
  constexpr static const Route* routes[] = {&home, &inbox};
  Router router(routes);
  Screen s;
  s.mount(+[](Router* const& r) {
    auto open = use_state(false);
    auto* nav = workspace({{}, {.open = open.get(),
        .on_open_change = [open](bool next) { open.set(next); }}});
    return RouterProvider(r, nav);
  }, &router);
  EXPECT(!is_tabbable(s.get_by_role(Role::Link, "Inbox")));
  s.click(s.get_by_role(Role::Button, "Toggle sidebar"));
  auto* link = s.get_by_role(Role::Link, "Inbox");
  REQUIRE(link);
  s.focus(link);
  s.key(platform::Key::Enter);
  EXPECT_EQ(router.location().path, "/inbox");
}

TEST(sidebar_orphan_part_diagnostic_names_the_provider) {
  const char* message = components::detail::sidebar_diagnostic({});
  REQUIRE(message);
  EXPECT(find(cstr(message), "wrap the sidebar and trigger in SidebarProvider(ui, {...}, ...)") >= 0);
}

TEST(sidebar_duplicate_panel_preserves_first_registration_and_releases_only_owner) {
  StateHandle<int> stage;
  Screen s;
  s.mount(+[](StateHandle<int>* const& handle) -> Node* {
    *handle = use_state(0);
    int step = handle->get();
    return SidebarProvider({},
        step < 3 ? components::Sidebar({.label = "Files"}, "Folders")->key("owner") : nullptr,
        step < 2 ? components::Sidebar({.side = SidebarSide::Right,
            .collapsible = SidebarCollapsible::None, .label = "Duplicate"}, step ? "Changed" : "Ignored")->key("duplicate") : nullptr,
        step == 4 ? components::Sidebar({.side = SidebarSide::Right, .label = "New owner"},
                                        "New contents")->key("replacement") : nullptr,
        SidebarInset({}, SidebarTrigger({})));
  }, &stage);
  for (int step = 0; step < 3; ++step) {
    stage.set(step);
    s.act();
    auto panels = s.query_all_by_role(Role::Navigation);
    REQUIRE_EQ(panels.len, 1u);
    auto* owner = s.get_by_role(Role::Navigation, "Files");
    auto* toggle = s.get_by_role(Role::Button, "Toggle sidebar");
    REQUIRE(owner && toggle);
    EXPECT(!s.query_by_role(Role::Navigation, "Duplicate"));
    EXPECT(find_attr(owner, "data-side")->value == "left");
    EXPECT(find_attr(toggle, "aria-controls")->value == find_attr(owner, "id")->value);
    s.focus(toggle);
    s.key(platform::Key::B, platform::ModCtrl);
    EXPECT(find_attr(owner, "data-state")->value == (step == 1 ? Str("expanded") : Str("collapsed")));
  }
  stage.set(3);
  s.act();
  EXPECT(!s.query_by_role(Role::Navigation));
  EXPECT(!s.query_by_role(Role::Button, "Toggle sidebar"));
  stage.set(4);
  s.act();
  auto* replacement = s.get_by_role(Role::Navigation, "New owner");
  REQUIRE(replacement);
  EXPECT(find_attr(replacement, "data-side")->value == "right");
  s.click(s.get_by_role(Role::Button, "Toggle sidebar"));
  EXPECT(find_attr(replacement, "data-state")->value == "expanded");
}

// The reference's remaining parts: input, separator, group and menu actions, sub-buttons, and
// use_sidebar for a custom trigger.
static u32 g_parts_adds = 0, g_parts_more = 0;
static SidebarHandle g_parts_sidebar;
static Node* parts_toggle() {
  SidebarHandle h = use_sidebar();
  g_parts_sidebar = h;
  return el(Tag::Button, "", h.open ? Str("Collapse") : Str("Expand"))->on_click([h] { h.toggle(); });
}
static Node* parts_workspace(const SidebarProviderProps& p) {
  return SidebarProvider(p,
      components::Sidebar({.collapsible = SidebarCollapsible::Icon},
          SidebarHeader({}, SidebarInput({.placeholder = "Search"})->aria("label", "Search docs")),
          SidebarSeparator(),
          SidebarContent({}, SidebarGroup({}, SidebarGroupLabel({}, "Projects"),
              SidebarGroupAction({.label = "Add project", .on_click = [] { g_parts_adds++; }}, icon("", icons::Plus)),
              SidebarGroupContent({}, SidebarMenu({}, SidebarMenuItem({},
                  SidebarMenuButton({.size = SidebarMenuButtonSize::Lg, .label = "Design"}, "Design"),
                  SidebarMenuAction({.label = "More", .show_on_hover = true, .on_click = [] { g_parts_more++; }},
                                    icon("", icons::Ellipsis)),
                  SidebarMenuSub({},
                      SidebarMenuSubItem({}, SidebarMenuSubButton({.active = true, .href = "/design/tokens"},
                                                                      el(Tag::Span, "", "Tokens"))),
                      SidebarMenuSubItem({}, SidebarMenuSubButton({.size = SidebarMenuSubButtonSize::Sm,
                                                                           .href = "/design/icons"}, "Icons"))))))))),
      SidebarInset({}, component(parts_toggle)));
}

TEST(sidebar_actions_sub_buttons_input_and_use_sidebar) {
  int writes = 0;
  bool last = true;
  Screen s;
  report_screen_errors(s);
  g_parts_adds = g_parts_more = 0;
  s.mount(parts_workspace, SidebarProviderProps{.on_open_change = [&writes, &last](bool open) { ++writes; last = open; },
                                                        .classes = "h-96"});
  auto* input = s.get_by_role(Role::Textbox, "Search docs");
  auto* add = s.get_by_role(Role::Button, "Add project");
  auto* more = s.get_by_role(Role::Button, "More");
  auto* design = s.get_by_role(Role::Button, "Design");
  auto* tokens = s.get_by_role(Role::Link, "Tokens");
  auto* icons_link = s.get_by_role(Role::Link, "Icons");
  REQUIRE(input && add && more && design && tokens && icons_link);
  EXPECT(find_attr(input, "data-slot")->value == "sidebar-input");
  EXPECT(find_attr(input, "placeholder")->value == "Search");
  EXPECT_EQ(input->rect.y1 - input->rect.y0, 32.0f);  // h-8 overrides the Input's h-9
  EXPECT(find_attr(add, "data-slot")->value == "sidebar-group-action");
  EXPECT(find_attr(more, "data-slot")->value == "sidebar-menu-action");
  EXPECT(find_attr(design, "data-size")->value == "lg");
  EXPECT(find_attr(tokens, "data-slot")->value == "sidebar-menu-sub-button");
  EXPECT(find_attr(tokens, "data-size")->value == "md" && find_attr(icons_link, "data-size")->value == "sm");
  EXPECT(find_attr(tokens, "data-active")->value == "true" && find_attr(tokens, "aria-current")->value == "page");
  EXPECT(find_attr(icons_link, "href")->value == "/design/icons");
  // The menu action shows on desktop while its item is hovered.
  EXPECT_EQ(more->style->opacity, 0.0f);
  s.hover(design);
  EXPECT_EQ(more->style->opacity, 1.0f);
  s.click(add);
  s.click(more);
  EXPECT_EQ(g_parts_adds, 1u);
  EXPECT_EQ(g_parts_more, 1u);
  // use_sidebar: a custom trigger reads and toggles the desktop state (the callback persists it).
  EXPECT(g_parts_sidebar.open && !g_parts_sidebar.mobile && !g_parts_sidebar.open_mobile);
  s.click(s.get_by_role(Role::Button, "Collapse"));
  EXPECT_EQ(writes, 1);
  EXPECT(!last && !g_parts_sidebar.open);
  EXPECT(find_attr(s.get_by_role(Role::Navigation), "data-collapsible")->value == "icon");
  // Collapsed to icons: the sub-buttons and the actions are hidden, the menu button stays.
  EXPECT(!is_tabbable(tokens) && !is_tabbable(add) && is_tabbable(design));
  g_parts_sidebar.set_open(true);
  s.act();
  EXPECT_EQ(writes, 2);
  EXPECT(last && is_tabbable(tokens));
  g_parts_sidebar.set_open(true);  // no change: no callback
  EXPECT_EQ(writes, 2);
  // Below md the handle drives the sheet and keeps the desktop preference.
  s.resize({767, 600});
  EXPECT(g_parts_sidebar.mobile);
  g_parts_sidebar.toggle();
  s.act();
  EXPECT(g_parts_sidebar.open_mobile && g_parts_sidebar.open);
  EXPECT(s.query_by_role(Role::Dialog));
  g_parts_sidebar.set_open_mobile(false);
  s.advance(600);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT_EQ(writes, 2);
}

// Below md, set_open changes the desktop preference while the sheet stays closed: a use_sidebar
// consumer that renders only when the context changes still sees it.
TEST(sidebar_use_sidebar_sees_the_desktop_preference_while_mobile) {
  int writes = 0;
  Screen s;
  report_screen_errors(s);
  s.mount(parts_workspace, SidebarProviderProps{.on_open_change = [&writes](bool) { ++writes; }, .classes = "h-96"});
  s.resize({767, 600});
  REQUIRE(g_parts_sidebar.mobile && g_parts_sidebar.open && !g_parts_sidebar.open_mobile);
  g_parts_sidebar.set_open(false);
  s.act();
  EXPECT_EQ(writes, 1);
  EXPECT(!g_parts_sidebar.open && !g_parts_sidebar.open_mobile);
  EXPECT(!s.query_by_role(Role::Dialog));
  g_parts_sidebar.set_open(true);
  s.act();
  EXPECT_EQ(writes, 2);
  EXPECT(g_parts_sidebar.open && !g_parts_sidebar.open_mobile);
  // The sheet's state reaches it too.
  g_parts_sidebar.set_open_mobile(true);
  s.act();
  EXPECT(g_parts_sidebar.open_mobile && g_parts_sidebar.open);
  s.resize({1024, 600});
  EXPECT(!g_parts_sidebar.mobile && !g_parts_sidebar.open_mobile && g_parts_sidebar.open);
}
}  // namespace iw::ui::test_sidebar
