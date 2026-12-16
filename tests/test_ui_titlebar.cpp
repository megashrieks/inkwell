// The window's title bar drawn by the UI (ui/window.h, ui/components/titlebar.h) on the frame
// pipeline: the regions the platform answers the system's hit tests with (the caption, the app's
// content in the bar, the window buttons), following layout and the window's state, and the
// commands the window buttons send.
#include "test.h"
#include "ui/components/components.h"
#include "ui/testing.h"

namespace iw::ui::test_titlebar {

using platform::HitArea;
using testing::Role;
using testing::Screen;
using namespace components;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

platform::WindowFrame app_frame(bool active = true) {
  platform::WindowFrame f;
  f.title_bar = platform::TitleBar::Custom;
  f.active = active;
  return f;
}

V2 center(Screen& s, const Element* el) {
  Rect b = s.box(el);
  return {(b.x0 + b.x1) * 0.5f, (b.y0 + b.y1) * 0.5f};
}

// A file manager's bar: tabs (a click handler, a press handler), empty space, a search field.
Node* FilesBar() {
  return div("flex h-screen flex-col",
                TitleBar({.title = "Files", .icon = icons::Folder},
                         div("flex h-full items-center gap-1 px-2",
                                div("flex h-8 w-32 items-center px-3 text-sm", "Downloads")->test_id("tab")->on_click([] {}),
                                div("flex h-8 w-32 items-center px-3 text-sm", "Music")
                                    ->test_id("tab2")
                                    ->on_pointer_down([](Event&) {})),
                         div("h-full flex-1")->test_id("gap"),
                         el(Tag::Input, "me-2 h-7 w-48 rounded border px-2")->placeholder("Search")),
                div("flex-1 text-muted-foreground")->test_id("content"));
}

TEST(ui_titlebar_regions_map_the_bar_to_hit_areas) {
  Screen s;
  route(s);
  s.window_frame(app_frame());
  s.mount(FilesBar);
  Element* bar = s.get_by_role(Role::Banner);
  REQUIRE(bar);
  EXPECT_EQ(s.box(bar), (Rect{0, 0, 1024, 40}));
  EXPECT_EQ(s.hit_region_changes, 1);
  // The bar moves the window; what takes input in it stays the app's.
  EXPECT_EQ(s.hit_area(center(s, s.get_by_test_id("gap"))), HitArea::Caption);
  EXPECT_EQ(s.hit_area(center(s, s.get_by_text("Files"))), HitArea::Caption);
  EXPECT_EQ(s.hit_area({300, 2}), HitArea::Caption);
  EXPECT_EQ(s.hit_area(center(s, s.get_by_test_id("tab"))), HitArea::Client);
  EXPECT_EQ(s.hit_area(center(s, s.get_by_test_id("tab2"))), HitArea::Client);
  EXPECT_EQ(s.hit_area(center(s, s.get_by_placeholder("Search"))), HitArea::Client);
  // Between the tabs (gap-1) the bar shows through.
  Rect tab = s.box(s.get_by_test_id("tab"));
  EXPECT_EQ(s.hit_area({tab.x1 + 2, 20}), HitArea::Caption);
  // The window buttons, 47 px each at the end (Windows 11's), and the icon opens the system menu.
  Element* min = s.get_by_role(Role::Button, "Minimize");
  Element* max = s.get_by_role(Role::Button, "Maximize");
  Element* close = s.get_by_role(Role::Button, "Close");
  REQUIRE(min && max && close);
  EXPECT_EQ(s.box(close), (Rect{977, 0, 1024, 39}));
  EXPECT_EQ(s.box(max), (Rect{930, 0, 977, 39}));
  EXPECT_EQ(s.box(min), (Rect{883, 0, 930, 39}));
  EXPECT_EQ(s.hit_area(center(s, min)), HitArea::Minimize);
  EXPECT_EQ(s.hit_area(center(s, max)), HitArea::Maximize);
  EXPECT_EQ(s.hit_area({1023, 0}), HitArea::Close);
  EXPECT_EQ(s.hit_area({14, 20}), HitArea::SystemMenu);
  // Below the bar: the app's.
  EXPECT_EQ(s.hit_area(center(s, s.get_by_test_id("content"))), HitArea::Client);
  EXPECT_EQ(s.hit_area({500, 41}), HitArea::Client);
}

TEST(ui_titlebar_follows_the_window_state) {
  Screen s;
  route(s);
  s.window_frame(app_frame());
  s.mount(FilesBar);
  Element* bar = s.get_by_role(Role::Banner);
  Element* title = s.get_by_text("Files");
  REQUIRE(bar && title);
  EXPECT_EQ(find_attr(bar, "data-active")->value, "true");
  Color active = title->style->text.color;
  // An inactive window dims the title (the theme's muted foreground).
  s.window_frame(app_frame(false));
  EXPECT_EQ(find_attr(bar, "data-active")->value, "false");
  EXPECT_EQ(title->style->text.color, s.get_by_test_id("content")->style->text.color);
  EXPECT(!(title->style->text.color == active));
  // Maximized: the maximize button restores (the same area: Windows 11's snap layouts).
  platform::WindowFrame f = app_frame();
  f.maximized = true;
  s.window_frame(f);
  EXPECT(!s.query_by_role(Role::Button, "Maximize"));
  Element* restore = s.get_by_role(Role::Button, "Restore");
  REQUIRE(restore);
  EXPECT_EQ(s.hit_area(center(s, restore)), HitArea::Maximize);
  s.click(restore);
  REQUIRE_EQ(s.window_commands.len, 1);
  EXPECT(s.window_commands[0] == WindowCommand::Restore);
  // Fullscreen: no window buttons, nor their regions.
  f = app_frame();
  f.fullscreen = true;
  s.window_frame(f);
  EXPECT(!s.query_by_role(Role::Button, "Minimize"));
  EXPECT_EQ(s.hit_area(center(s, s.get_by_test_id("gap"))), HitArea::Caption);
  for (const platform::HitRegion& r : s.hit_regions) EXPECT(r.area == HitArea::Caption || r.area == HitArea::Client || r.area == HitArea::SystemMenu);
  // macOS: the system's traffic lights stay; the bar leaves them room and draws no buttons.
  f = app_frame();
  f.system_buttons = {0, 0, 68, 40};
  s.window_frame(f);
  EXPECT(!s.query_by_role(Role::Button, "Close"));
  Element* inset = bar->first;
  REQUIRE(inset);
  EXPECT_EQ(s.box(inset), (Rect{0, 0, 76, 39}));
  EXPECT(s.box(title).x0 >= 76);
  // Windows 10: the frame's top border went with the system's caption: a line one device pixel
  // thick along the top, in the accent when the user shows it on borders.
  f = app_frame();
  f.top_border = 1;
  f.top_border_color = rgb(0x0078D4);
  s.window_frame(f);
  Element* top = bar->last;
  REQUIRE(top);
  EXPECT_EQ(s.box(top), (Rect{0, 0, 1024, 1}));
  EXPECT_EQ(top->style->background, rgb(0x0078D4));
  // The system's title bar: a plain row of the app's content, nothing of a caption.
  u32 changes = s.hit_region_changes;
  s.window_frame({});
  EXPECT(!s.query_by_text("Files"));
  EXPECT(!s.query_by_role(Role::Button, "Close"));
  EXPECT_EQ(s.hit_region_changes, changes + 1);
  EXPECT_EQ(s.hit_area({300, 20}), HitArea::Client);
  EXPECT_EQ(s.hit_area(center(s, s.get_by_test_id("tab"))), HitArea::Client);
}

TEST(ui_titlebar_window_buttons_send_commands_and_keep_the_focus) {
  Screen s;
  route(s);
  s.window_frame(app_frame());
  s.mount(FilesBar);
  Element* search = s.get_by_placeholder("Search");
  REQUIRE(search);
  s.click(search);
  REQUIRE(s.doc.focus == search);
  s.click(s.get_by_role(Role::Button, "Minimize"));
  s.click(s.get_by_role(Role::Button, "Maximize"));
  s.click(s.get_by_role(Role::Button, "Close"));
  REQUIRE_EQ(s.window_commands.len, 3);
  EXPECT(s.window_commands[0] == WindowCommand::Minimize);
  EXPECT(s.window_commands[1] == WindowCommand::Maximize);
  EXPECT(s.window_commands[2] == WindowCommand::Close);
  EXPECT(s.doc.focus == search);  // the buttons take no focus, and pressing them blurs nothing
  // Tab never stops on them.
  for (u32 i = 0; i < 4; i++) {
    s.tab();
    EXPECT(!s.doc.focus || !find_attr(s.doc.focus, "data-window-area"));
  }
}

// The bar of the test below, which a state takes away.
StateHandle<bool> g_bar_on;
Node* RemovableBar() {
  StateHandle<bool> on = use_state(true);
  g_bar_on = on;
  return div("flex h-screen flex-col", on.get() ? TitleBar({.title = "Files"}) : nullptr,
                div("flex-1"));
}

TEST(ui_titlebar_regions_are_reported_when_they_change) {
  Screen s;
  route(s);
  s.window_frame(app_frame());
  s.mount(RemovableBar);
  EXPECT_EQ(s.hit_region_changes, 1);
  // A hover repaints a button: the regions stay, nothing is reported.
  Element* close = s.get_by_role(Role::Button, "Close");
  REQUIRE(close);
  s.hover(close);
  EXPECT(close->state & StateHover);
  EXPECT_EQ(s.hit_region_changes, 1);
  s.unhover();
  EXPECT_EQ(s.hit_region_changes, 1);
  // A narrower window moves the buttons: one report.
  s.resize({800, 600});
  EXPECT_EQ(s.hit_region_changes, 2);
  EXPECT_EQ(s.box(close), (Rect{753, 0, 800, 39}));
  EXPECT_EQ(s.hit_area({790, 20}), HitArea::Close);
  EXPECT_EQ(s.hit_area({1000, 20}), HitArea::Client);  // outside the window now
  // The bar goes away: no regions.
  g_bar_on.set(false);
  s.act();
  EXPECT_EQ(s.hit_region_changes, 3);
  EXPECT_EQ(s.hit_regions.len, 0);
  EXPECT_EQ(s.hit_area({790, 20}), HitArea::Client);
  g_bar_on.set(true);
  s.act();
  EXPECT_EQ(s.hit_region_changes, 4);
  EXPECT_EQ(s.hit_area({790, 20}), HitArea::Close);
}

// Areas declared by hand: a grip that moves the window from inside a button, a handle that stays
// the app's in the caption, content that ignores the pointer, hidden areas, scrolled content.
Node* HandAreas() {
  Ref<Element*> areas = use_window_areas();
  return div("relative h-40 w-[480px]",
                el(Tag::Button, "absolute top-0 left-0 h-10 w-40",
                      div("absolute top-0 right-0 h-10 w-10")->window_area(HitArea::Caption)->test_id("grip")),
                div("absolute top-0 left-40 h-10 w-20")->window_area(HitArea::Client)->test_id("handle"),
                div("pointer-events-none absolute top-0 left-60 h-10 w-20")->on_click([] {})->test_id("ghost"),
                div("hidden")->window_area(HitArea::Close),
                div("invisible absolute top-0 left-80 h-10 w-10")->window_area(HitArea::Close),
                div("absolute top-0 left-100 h-10 w-20 overflow-auto", div("h-10 w-20"),
                       div("h-10 w-20")->on_click([] {})->test_id("row"))
                    ->test_id("scroller"))
      ->window_area(HitArea::Caption)
      ->ref(areas);
}

TEST(ui_titlebar_areas_declared_on_elements) {
  Screen s;
  route(s);
  s.mount(HandAreas);
  EXPECT_EQ(s.hit_area({20, 20}), HitArea::Client);       // the button
  EXPECT_EQ(s.hit_area({150, 20}), HitArea::Caption);     // the grip inside it
  EXPECT_EQ(s.hit_area({200, 20}), HitArea::Client);      // the handle
  EXPECT_EQ(s.hit_area({260, 20}), HitArea::Caption);     // pointer-events: none
  EXPECT_EQ(s.hit_area({325, 20}), HitArea::Caption);     // invisible: no Close there
  EXPECT_EQ(s.hit_area({300, 100}), HitArea::Caption);    // the root's empty space
  EXPECT_EQ(s.hit_area({500, 20}), HitArea::Client);      // outside every region
  // The row with a click handler is scrolled out of view (clipped by its scroller): the scroller's
  // box shows caption, until the wheel brings the row in.
  EXPECT_EQ(s.hit_area({410, 20}), HitArea::Caption);
  Element* row = s.get_by_test_id("row");
  REQUIRE(row);
  u32 changes = s.hit_region_changes;
  s.wheel(s.get_by_test_id("scroller"), {0, -1});
  EXPECT_EQ(s.box(row).y0, 0);
  EXPECT_EQ(s.hit_region_changes, changes + 1);
  EXPECT_EQ(s.hit_area({410, 20}), HitArea::Client);
  for (const platform::HitRegion& r : s.hit_regions) EXPECT(r.area != HitArea::Close);
}

// The bar of the tests below with props: colors, classes, a direction.
Str g_dir;
Node* PropsBar(const TitleBarProps& p) {
  Node* root = div("flex h-screen flex-col", TitleBar(p), div("flex-1"));
  return g_dir.len() ? root->attr("dir", g_dir) : root;
}

Element* glyph(Element* button) { return button ? button->first : nullptr; }

Node* CustomToolbar() {
  return div("relative h-10", TitleBarButtons(use_window_frame(), {})->ref(use_window_areas()));
}

void check_activation(Node* (*toolbar)()) {
  Screen s({.animate = true});
  route(s);
  s.window_frame(app_frame(false));
  s.mount(toolbar);
  Element* icon = glyph(s.get_by_role(Role::Button, "Close"));
  REQUIRE(icon);
  EXPECT_EQ(s.hit_area(center(s, icon)), HitArea::Close);
  EXPECT_EQ(icon->style->opacity, 0.4f);
  s.window_frame(app_frame());
  EXPECT(s.ui.verify());
  EXPECT_EQ(icon->style->opacity, 1.0f);
  u64 first = s.rt.stats.frame;
  s.advance(150);
  EXPECT_EQ(s.rt.stats.frame, first);

  s.window_frame(app_frame(false));
  s.advance(75);
  EXPECT(icon->style->opacity > 0.4f && icon->style->opacity < 1);
  s.advance(80);
  EXPECT_EQ(icon->style->opacity, 0.4f);
  s.window_frame(app_frame());
  s.advance(75);
  EXPECT(icon->style->opacity > 0.4f && icon->style->opacity < 1);
  s.advance(80);
  EXPECT_EQ(icon->style->opacity, 1.0f);
  EXPECT(!s.rt.animating());
}

TEST(ui_titlebar_first_activation_snaps_then_focus_changes_fade) { check_activation(FilesBar); }
TEST(ui_titlebar_buttons_helper_refocus_fades) { check_activation(CustomToolbar); }

TEST(ui_titlebar_first_activation_snaps_high_contrast_colors_without_idle_frames) {
  Screen s({.animate = true});
  route(s);
  auto f = app_frame(false);
  f.contrast_caption = rgb(0x101010);
  f.contrast_caption_text = rgb(0x888888);
  f.contrast_highlight = rgb(0xEEDD22);
  f.contrast_highlight_text = rgb(0x112233);
  s.window_frame(f);
  s.mount(FilesBar);
  Element* close = s.get_by_role(Role::Button, "Close");
  REQUIRE(close && glyph(close));
  EXPECT_EQ(glyph(close)->style->text.color, f.contrast_caption_text);
  f.active = true;
  f.contrast_caption_text = rgb(0xFFFFFF);
  s.window_frame(f);
  EXPECT_EQ(glyph(close)->style->text.color, f.contrast_caption_text);
  u64 first = s.rt.stats.frame;
  s.advance(150);
  EXPECT_EQ(s.rt.stats.frame, first);
  s.hover(close);
  s.advance(75);
  Color c = close->style->text.color;
  EXPECT(!(c == f.contrast_caption_text || c == f.contrast_highlight_text));
}

TEST(ui_titlebar_buttons_look_like_the_systems) {
  Screen s;
  route(s);
  s.window_frame(app_frame());
  s.mount(FilesBar);
  Element* bar = s.get_by_role(Role::Banner);
  Element* min = s.get_by_role(Role::Button, "Minimize");
  Element* max = s.get_by_role(Role::Button, "Maximize");
  Element* close = s.get_by_role(Role::Button, "Close");
  REQUIRE(bar && min && max && close);
  // Windows 11's glyphs from its icon font, 10 px square in the middle of the button.
  REQUIRE(glyph(min) && glyph(min)->tag == Tag::Icon);
  EXPECT_EQ(glyph(min)->icon, ui::icons::CaptionMinimize);
  EXPECT_EQ(glyph(max)->icon, ui::icons::CaptionMaximize);
  EXPECT_EQ(glyph(close)->icon, ui::icons::CaptionClose);
  Rect g = s.box(glyph(close));
  EXPECT_EQ(g, (Rect{995.5f, 14.5f, 1005.5f, 24.5f}));
  EXPECT_EQ(glyph(close)->style->opacity, 1.0f);
  // Under the pointer: the glyph color at 10% (Chromium's 0x1A), the close button red, white glyph.
  Color fg = bar->style->text.color;
  EXPECT_EQ(min->style->background.a, 0);
  s.hover(min);
  Color h = min->style->background;
  EXPECT(h.r == fg.r && h.g == fg.g && h.b == fg.b && h.a >= 25 && h.a <= 26);
  s.hover(close);
  EXPECT_EQ(min->style->background.a, 0);
  EXPECT_EQ(close->style->background, rgb(0xC42B1C));
  EXPECT_EQ(glyph(close)->style->text.color, rgb(0xFFFFFF));
  s.unhover();
  EXPECT_EQ(glyph(close)->style->text.color, fg);
  // Inactive: the glyphs dim to 40%, but the hovered button's.
  s.window_frame(app_frame(false));
  EXPECT_EQ(glyph(min)->style->opacity, 0.4f);
  EXPECT_EQ(glyph(close)->style->opacity, 0.4f);
  s.hover(min);
  EXPECT_EQ(glyph(min)->style->opacity, 1.0f);
  EXPECT_EQ(glyph(close)->style->opacity, 0.4f);
  s.unhover();
  // Maximized: the restore glyph.
  platform::WindowFrame f = app_frame();
  f.maximized = true;
  s.window_frame(f);
  EXPECT_EQ(glyph(s.get_by_role(Role::Button, "Restore"))->icon, ui::icons::CaptionRestore);
  // Windows 10's: 46 px, Segoe MDL2 Assets' glyphs, the close button #E81123.
  f = app_frame();
  f.caption_buttons = platform::CaptionButtons::Windows10;
  s.window_frame(f);
  close = s.get_by_role(Role::Button, "Close");
  min = s.get_by_role(Role::Button, "Minimize");
  REQUIRE(close && min);
  EXPECT_EQ(s.box(close), (Rect{978, 0, 1024, 39}));
  EXPECT_EQ(s.box(min), (Rect{886, 0, 932, 39}));
  EXPECT_EQ(glyph(close)->icon, ui::icons::Caption10Close);
  s.hover(close);
  EXPECT_EQ(close->style->background, rgb(0xE81123));
  s.unhover();
  // A higher DPI keeps the layout in logical px.
  s.resize({1024, 768}, 1.5f);
  EXPECT_EQ(s.box(close), (Rect{978, 0, 1024, 39}));
}

TEST(ui_titlebar_insets_keep_content_from_the_buttons) {
  platform::WindowFrame f = app_frame();
  EXPECT(title_bar_insets(f) == (TitleBarInsets{0, 141}));
  f.caption_buttons = platform::CaptionButtons::Windows10;
  EXPECT(title_bar_insets(f) == (TitleBarInsets{0, 138}));
  f.fullscreen = true;
  EXPECT(title_bar_insets(f) == (TitleBarInsets{0, 0}));
  f = app_frame();
  f.system_buttons = {0, 0, 68, 40};
  EXPECT(title_bar_insets(f) == (TitleBarInsets{76, 0}));
  EXPECT(title_bar_insets({}) == (TitleBarInsets{0, 0}));

  Screen s;
  route(s);
  s.window_frame(app_frame());
  s.mount(FilesBar);
  Element* bar = s.get_by_role(Role::Banner);
  REQUIRE(bar);
  EXPECT_EQ(find_attr(bar, "--titlebar-inset-start")->value, "0px");
  EXPECT_EQ(find_attr(bar, "--titlebar-inset-end")->value, "141px");
  // The bar's children end where the buttons start: the search field's margin from them.
  EXPECT_EQ(s.box(s.get_by_placeholder("Search")).x1, 1024 - 141 - 8);
  f = app_frame();
  f.fullscreen = true;
  s.window_frame(f);
  EXPECT_EQ(find_attr(bar, "--titlebar-inset-end")->value, "0px");
  EXPECT_EQ(s.box(s.get_by_placeholder("Search")).x1, 1024 - 8);
  f = app_frame();
  f.system_buttons = {0, 0, 68, 40};
  s.window_frame(f);
  EXPECT_EQ(find_attr(bar, "--titlebar-inset-start")->value, "76px");
  EXPECT_EQ(find_attr(bar, "--titlebar-inset-end")->value, "0px");
}

TEST(ui_titlebar_button_colors_follow_the_bar) {
  Screen s;
  route(s);
  s.window_frame(app_frame());
  g_dir = {};
  // A dark toolbar: the buttons show its background and take its text color (titleBarOverlay).
  s.mount(PropsBar, TitleBarProps{.classes = "bg-zinc-900 text-zinc-100"});
  Element* strip = s.get_by_role(Role::Group, "Window");
  Element* close = s.get_by_role(Role::Button, "Close");
  REQUIRE(strip && close);
  EXPECT_EQ(strip->style->background.a, 0);
  Color bar, ink;
  REQUIRE(theme_palette("zinc-900", &bar) && theme_palette("zinc-100", &ink));
  EXPECT_EQ(s.get_by_role(Role::Banner)->style->background, bar);
  EXPECT_EQ(glyph(close)->style->text.color, ink);
  s.hover(s.get_by_role(Role::Button, "Minimize"));
  Color h = s.get_by_role(Role::Button, "Minimize")->style->background;
  EXPECT(h.r == ink.r && h.g == ink.g && h.b == ink.b && h.a >= 25 && h.a <= 26);
}

TEST(ui_titlebar_button_colors_from_props_and_high_contrast) {
  Screen s;
  route(s);
  s.window_frame(app_frame());
  // Their own colors (color and symbolColor).
  s.mount(PropsBar, TitleBarProps{.button_color = rgb(0x112233), .symbol_color = rgb(0xDDEEFF)});
  Element* strip = s.get_by_role(Role::Group, "Window");
  Element* close = s.get_by_role(Role::Button, "Close");
  REQUIRE(strip && close);
  EXPECT_EQ(strip->style->background, rgb(0x112233));
  EXPECT_EQ(glyph(close)->style->text.color, rgb(0xDDEEFF));
  // High contrast: the system's colors over the app's, the highlight under the pointer.
  platform::WindowFrame f = app_frame();
  f.contrast_caption = rgb(0x000000);
  f.contrast_caption_text = rgb(0xFFFFFF);
  f.contrast_highlight = rgb(0x1AEBFF);
  f.contrast_highlight_text = rgb(0x000000);
  s.window_frame(f);
  strip = s.get_by_role(Role::Group, "Window");
  close = s.get_by_role(Role::Button, "Close");
  Element* min = s.get_by_role(Role::Button, "Minimize");
  REQUIRE(strip && close && min);
  EXPECT_EQ(strip->style->background, rgb(0x000000));
  EXPECT_EQ(glyph(min)->style->text.color, rgb(0xFFFFFF));
  s.hover(min);
  EXPECT_EQ(min->style->background, rgb(0x1AEBFF));
  EXPECT_EQ(glyph(min)->style->text.color, rgb(0x000000));
  s.hover(close);
  EXPECT_EQ(close->style->background, rgb(0x1AEBFF));
  EXPECT_EQ(glyph(close)->style->text.color, rgb(0x000000));
  const ClassSet* classes = close->class_set;
  f.contrast_highlight = rgb(0x257913);
  s.window_frame(f);
  EXPECT_EQ(close->class_set, classes);
  EXPECT_EQ(close->style->background, rgb(0x257913));
}

TEST(ui_titlebar_mirrors_right_to_left) {
  Screen s;
  route(s);
  s.window_frame(app_frame());
  g_dir = "rtl";
  s.mount(PropsBar, TitleBarProps{.title = "Files", .icon = icons::Folder});
  Element* close = s.get_by_role(Role::Button, "Close");
  Element* max = s.get_by_role(Role::Button, "Maximize");
  Element* min = s.get_by_role(Role::Button, "Minimize");
  REQUIRE(close && max && min);
  // The buttons at the start (the left), close first; the title at the right.
  EXPECT_EQ(s.box(close), (Rect{0, 0, 47, 39}));
  EXPECT_EQ(s.box(max), (Rect{47, 0, 94, 39}));
  EXPECT_EQ(s.box(min), (Rect{94, 0, 141, 39}));
  EXPECT_EQ(s.hit_area({10, 20}), HitArea::Close);
  Rect title = s.box(s.get_by_text("Files"));
  EXPECT(title.x0 > 900 && title.x1 <= 1024 - 28);
  EXPECT_EQ(s.hit_area({1024 - 20, 20}), HitArea::SystemMenu);
  EXPECT_EQ(s.hit_area({500, 20}), HitArea::Caption);
  g_dir = {};
}

// Window state readers render again when it changes, and only they do; steady state allocates nothing.
u32 g_watcher_renders = 0, g_other_renders = 0;
Node* Watcher() {
  g_watcher_renders++;
  const platform::WindowFrame& f = use_window_frame();
  return div("h-4 w-4")->data("active", f.active ? Str("true") : Str("false"))->test_id("watcher");
}
Node* Other() {
  g_other_renders++;
  return div("h-4 w-4");
}
Node* WatcherPage() { return div("flex", component(Watcher), component(Other)); }

TEST(ui_titlebar_window_state_renders_its_readers_only) {
  Screen s;
  route(s);
  g_watcher_renders = g_other_renders = 0;
  s.mount(WatcherPage);
  EXPECT_EQ(g_watcher_renders, 1);
  EXPECT_EQ(g_other_renders, 1);
  s.window_frame(app_frame(true));
  EXPECT_EQ(g_watcher_renders, 2);
  EXPECT_EQ(g_other_renders, 1);
  EXPECT_EQ(find_attr(s.get_by_test_id("watcher"), "data-active")->value, "true");
  s.window_frame(app_frame(true));  // the same state: nothing
  EXPECT_EQ(g_watcher_renders, 2);
  for (u32 i = 0; i < 4; i++) s.window_frame(app_frame(i % 2 == 0));  // warm up
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 20; i++) s.window_frame(app_frame(i % 2 == 0));
  EXPECT_EQ(heap_alloc_count() - a0, 0);
  EXPECT_EQ(g_other_renders, 1);
}

static Node* BelowMdWatcher() {
  bool narrow = iw::ui::detail::use_below_md();
  return div("h-4 w-4")->data("narrow", narrow ? Str("true") : Str("false"));
}

TEST(ui_titlebar_use_below_md_cleanup_after_window_shutdown) {
  Runtime rt;
  rt.resize({500, 400}, 1);
  rt.mount(BelowMdWatcher);
  rt.frame(nullptr);
  REQUIRE(rt.doc.window_state != nullptr);
  window_shutdown(&rt.doc);
  EXPECT(rt.doc.window_state == nullptr);
  rt.ui.unmount();
}

}  // namespace iw::ui::test_titlebar
