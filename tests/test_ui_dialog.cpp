// The dialog family (ui/components/dialog.h): Dialog, AlertDialog and Sheet on the real pipeline:
// triggers and their attributes, the modal layer (overlay, inert page, focus trap and return),
// dismissal (Escape, presses outside, close parts, what AlertDialog prevents), controlled and
// non-modal dialogs, exit animations through presence, the sheet's sides, the gallery's examples,
// and allocations while a dialog is in use.
#include "test.h"
#include "ui/components/components.h"
#include "ui/testing.h"
#include "../apps/gallery/gallery_app.h"

#include <stdio.h>

namespace iw::ui::test_dialog {

using namespace components;
using testing::Role;
using testing::Screen;
using platform::Key;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

static Str attr_of(const Element* el, Str name) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a ? a->value : Str("(none)");
}

static V2 center_of(Rect r) { return {(r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2}; }

static Element* find_by_id(Element* el, Str id) {
  if (!el) return nullptr;
  if (const Attr* a = find_attr(el, "id"); a && a->value == id) return el;
  for (Element* c = el->first; c; c = c->next)
    if (Element* f = find_by_id(c, id)) return f;
  return nullptr;
}

static bool within(const Element* ancestor, const Element* el) {
  for (const Element* p = el; p; p = p->parent)
    if (p == ancestor) return true;
  return false;
}

TEST(ui_drawer_cancel_then_dismiss_restores_focus) {
  Screen s;
  route(s);
  s.mount(gallery::DrawerPage);
  Element* trigger = s.get_by_role(Role::Button, "Open drawer");
  s.click(trigger);
  Element* panel = s.get_by_role(Role::Dialog, "Details");
  REQUIRE(panel && panel->first);
  Element* grip = panel->first;
  EXPECT_EQ(attr_of(grip, "data-slot"), "drawer-grip");
  EXPECT(is_inert(&s.doc, trigger));
  V2 start = center_of(s.box(grip));
  V2 past_half = {start.x, start.y + s.box(panel).h() * 0.6f};
  for (int escape = 0; escape < 2; ++escape) {
    s.pointer_down(start);
    s.pointer_move(past_half);
    EXPECT(within(grip, hit_test(&s.doc, past_half).el));
    if (escape) s.key(Key::Escape);
    else {
      platform::Event lost = {.kind = platform::EventKind::MouseCancel, .pos = past_half};
      lost.time = s.clock;
      s.rt.input(lost);
      s.act();
    }
    s.pointer_up(past_half);
    REQUIRE(s.query_by_role(Role::Dialog, "Details") == panel);
    EXPECT(within(grip, hit_test(&s.doc, start).el));
    EXPECT(within(panel, s.doc.focus));
  }
  s.drag_at(start, {0, 8});
  REQUIRE(s.query_by_role(Role::Dialog, "Details") == panel);
  s.pointer_down(start);
  s.pointer_move(past_half);
  s.pointer_up(past_half);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(!is_inert(&s.doc, trigger));
  EXPECT(s.doc.focus == trigger);
}

TEST(ui_drawer_escape_before_drag_render) {
  Screen s;
  route(s);
  static u32 closes, escapes;
  closes = escapes = 0;
  s.mount([]() -> Node* {
    return Dialog({.on_open_change = [](bool v) { if (!v) ++closes; }},
                  DialogTrigger({}, "Open"),
                  component(components::detail::DrawerContent,
                       DialogContentProps{.classes = "h-[200px]", .on_escape_key_down = [](Event&) { ++escapes; }},
                       DialogTitle({}, "Details")));
  });
  Element* trigger = s.get_by_role(Role::Button, "Open");
  s.click(trigger);
  Element* panel = s.get_by_role(Role::Dialog, "Details");
  REQUIRE(panel && panel->first);
  EXPECT_NEAR(s.box(panel).h(), 200, 0.1);
  Element* grip = panel->first;
  V2 start = center_of(s.box(grip)), end = {start.x, start.y + 120};
  s.pointer_down(start);
  Element* focus = s.doc.focus;
  REQUIRE(within(panel, focus));
  // Runtime input only: Screen::pointer_move and Screen::key would render between events.
  s.rt.input({.kind = platform::EventKind::MouseMove, .pos = end, .time = s.clock});
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = Key::Escape, .time = s.clock});
  s.rt.input({.kind = platform::EventKind::KeyUp, .key = Key::Escape, .time = s.clock});
  s.act();
  s.pointer_up(end);
  EXPECT_EQ(closes, 0u);
  EXPECT_EQ(escapes, 0u);
  REQUIRE(s.query_by_role(Role::Dialog, "Details") == panel);
  EXPECT(within(grip, hit_test(&s.doc, start).el));
  EXPECT(s.doc.focus == focus);
  s.key(Key::Escape);
  EXPECT_EQ(closes, 1u);
  EXPECT_EQ(escapes, 1u);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == trigger);
}

TEST(ui_drawer_drag_frames_allocate_nothing) {
  Screen s;
  route(s);
  s.mount(gallery::DrawerPage);
  s.click(s.get_by_role(Role::Button, "Open drawer"));
  Element* panel = s.get_by_role(Role::Dialog, "Details");
  REQUIRE(panel && panel->first);
  Element* grip = panel->first;
  const Rect origin = s.box(panel);
  V2 start = center_of(s.box(grip));
  s.pointer_down(start);
  s.pointer_move({start.x, start.y + 10});  // start and commit the first drag frame
  s.pointer_move({start.x, start.y + 15});  // a second paint caches the panel's positioned glyphs
  u64 allocs = heap_alloc_count();
  for (int i = 0; i < 16; ++i) {
    f32 dy = 20.5f + i;
    s.clock += 16'000'000;
    s.pointer_move({start.x, start.y + dy});
    EXPECT_NEAR(s.box(panel).y0, origin.y0 + dy, 0.01);
  }
  EXPECT_EQ(heap_alloc_count() - allocs, 0u);
  s.pointer_up({start.x, start.y + 35.5f});
  REQUIRE(s.query_by_role(Role::Dialog, "Details") == panel);
  EXPECT_EQ(s.box(panel), origin);
}

TEST(ui_drawer_controlled_refusal_resets_grip) {
  Screen s;
  route(s);
  static unsigned closes;
  closes = 0;
  s.mount([]() -> Node* {
    return Dialog({.open = true, .on_open_change = [](bool v) { if (!v) ++closes; }},
                  component(components::detail::DrawerContent, DialogContentProps{},
                       DialogTitle({}, "Controlled"), el(Tag::Button, "h-12 w-20", "Action")));
  });
  Element* panel = s.get_by_role(Role::Dialog, "Controlled");
  REQUIRE(panel && panel->first);
  Element* grip = panel->first;
  s.drag(s.get_by_role(Role::Button, "Action"), {0, s.box(panel).h()});
  EXPECT_EQ(closes, 0u);
  V2 start = center_of(s.box(grip));
  s.drag_at(start, {0, s.box(panel).h() * 0.6f});
  EXPECT_EQ(closes, 1u);
  EXPECT(s.query_by_role(Role::Dialog) == panel);
  EXPECT(within(grip, hit_test(&s.doc, start).el));
}

TEST(ui_dialog_classes_compile) {
  const Str all[] = {kDialogOverlay, kDialogContent, kDialogClose, kDialogHeader, kDialogFooter, kDialogTitle,
                     kDialogDescription, kAlertDialogContent, kAlertDialogHeader, kAlertDialogFooter, kAlertDialogTitle,
                     kAlertDialogDescription, kAlertDialogMedia, kSheetContent, kSheetSides[0], kSheetSides[1],
                     kSheetSides[2], kSheetSides[3], kSheetClose, kSheetHeader, kSheetFooter, kSheetTitle,
                     kSheetDescription};
  for (Str c : all) {
    const ClassSet* s = classes_compile(c);
    EXPECTF(s->unknown == 0 && s->unsupported == 0, "%.*s: %u unknown, %u unsupported", (int)c.len(), c.ptr,
            (unsigned)s->unknown, (unsigned)s->unsupported);
  }
}

// ---------------------------------------------------------------------------------------------
// Dialog

static u32 g_page_clicks = 0;
static u32 g_open_changes = 0;
static bool g_last_open = false;

struct ProfileProps {
  overlay::Controlled<bool> open;
  bool modal = true;
  bool notify = false;  // count on_open_change calls
};

Node* ProfilePage(const ProfileProps& p) {
  Fn<void(bool)> changed = nullptr;
  if (p.notify)
    changed = [](bool open) {
      g_open_changes++;
      g_last_open = open;
    };
  return div(
      "flex h-[768px] w-full flex-col items-start gap-4 p-4",
      el(Tag::Button, "h-8 w-24", "Page")->on_click([] { g_page_clicks++; }),
      Dialog({.open = p.open, .on_open_change = changed, .modal = p.modal},
             DialogTrigger({}, Button({.variant = ButtonVariant::Outline}, "Edit profile")),
             DialogContent({},
                           DialogHeader({}, DialogTitle({}, "Profile"),
                                        DialogDescription({}, "Change your name.")),
                           Input({.id = "dialog-test-name", .default_value = "Pedro"})->aria("label", "Name"),
                           DialogFooter({},
                                        DialogClose({}, Button({.variant = ButtonVariant::Outline}, "Cancel")),
                                        Button({}, "Save")))));
}

TEST(ui_dialog_opens_traps_the_focus_and_closes) {
  Screen s;
  route(s);
  g_page_clicks = 0;
  s.mount(ProfilePage, ProfileProps{});
  Element* trigger = s.get_by_role(Role::Button, "Edit profile");
  EXPECT_EQ(attr_of(trigger, "aria-haspopup"), "dialog");
  EXPECT_EQ(attr_of(trigger, "aria-expanded"), "false");
  EXPECT_EQ(attr_of(trigger, "data-state"), "closed");
  EXPECT_EQ(attr_of(trigger, "data-slot"), "button");  // asChild: the Button's own slot wins, as in the reference's Slot
  EXPECT_EQ(attr_of(trigger, "type"), "button");
  EXPECT(!s.query_by_role(Role::Dialog));
  s.click(trigger);
  Element* dialog = s.get_by_role(Role::Dialog, "Profile");  // named by its title (aria-labelledby)
  REQUIRE(dialog);
  EXPECT_EQ(attr_of(trigger, "aria-expanded"), "true");
  EXPECT_EQ(attr_of(trigger, "data-state"), "open");
  EXPECT_EQ(attr_of(trigger, "aria-controls"), attr_of(dialog, "id"));
  EXPECT_EQ(attr_of(dialog, "data-slot"), "dialog-content");
  EXPECT_EQ(attr_of(dialog, "data-state"), "open");
  Element* description = find_by_id(dialog, attr_of(dialog, "aria-describedby"));
  REQUIRE(description);
  EXPECT_EQ(attr_of(description, "data-slot"), "dialog-description");
  // In the top layer: the portal's layer holds the overlay, then the content.
  Element* layer = dialog->parent;
  EXPECT_EQ(attr_of(layer, "data-slot"), "dialog-portal");
  EXPECT(within(s.ui.overlay_root(), layer));
  Element* backdrop = layer->first;
  EXPECT_EQ(attr_of(backdrop, "data-slot"), "dialog-overlay");
  EXPECT_EQ(attr_of(backdrop, "data-state"), "open");
  // Centered by its translate, 32rem wide (sm:max-w-lg).
  Rect box = s.box(dialog);
  EXPECT_NEAR(center_of(box).x, 512, 0.5);
  EXPECT_NEAR(center_of(box).y, 384, 0.5);
  EXPECT_NEAR(box.w(), 512, 0.5);
  // The focus moved to the first tabbable; the page is inert, under the overlay.
  Element* name = s.get_by_role(Role::Textbox, "Name");
  Element* page = s.get_by_role(Role::Button, "Page");
  EXPECT(s.doc.focus == name);
  EXPECT(is_inert(&s.doc, page));
  EXPECT(hit_test(&s.doc, center_of(s.box(page))).el == backdrop);
  // Tab cycles inside: the input, Cancel, Save, the X button, the input again; Shift+Tab back.
  Element* cancel = s.get_by_role(Role::Button, "Cancel");
  Element* save = s.get_by_role(Role::Button, "Save");
  Element* x = s.get_by_role(Role::Button, "Close");
  EXPECT_EQ(attr_of(x, "data-slot"), "dialog-close");
  Element* order[] = {cancel, save, x, name};
  for (Element* el : order) {
    s.tab();
    EXPECT(s.doc.focus == el);
  }
  s.tab(true);
  EXPECT(s.doc.focus == x);
  // Escape closes it, and the focus returns to the trigger.
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(!is_inert(&s.doc, page));
  EXPECT(s.doc.focus == trigger);
  EXPECT_EQ(attr_of(trigger, "aria-expanded"), "false");
  // The X button, DialogClose (asChild: the Cancel button) and a press on the overlay close it.
  s.click(trigger);
  s.click(s.get_by_role(Role::Button, "Close"));
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == trigger);
  s.click(trigger);
  s.click(s.get_by_role(Role::Button, "Cancel"));
  EXPECT(!s.query_by_role(Role::Dialog));
  s.click(trigger);
  s.click_at(center_of(s.box(page)));
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT_EQ(g_page_clicks, 0u);  // the press hit the overlay, not the page
  EXPECT(s.doc.focus == trigger);
  // A secondary button press outside does not close it (the reference's isRightClick).
  s.click(trigger);
  Event press;
  press.type = EventType::PointerDown;
  press.target = s.get_by_role(Role::Dialog)->parent->first;  // the overlay
  press.pos = center_of(s.box(page));
  press.button = platform::MouseButton::Right;
  s.dispatch(press);
  s.act();
  EXPECT(s.query_by_role(Role::Dialog, "Profile"));
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog));
}

TEST(ui_dialog_controlled_open_state) {
  Screen s;
  route(s);
  g_open_changes = 0;
  // Controlled closed: a press on the trigger asks the parent, which does not change it.
  s.mount(ProfilePage, ProfileProps{.open = false, .notify = true});
  s.click(s.get_by_role(Role::Button, "Edit profile"));
  EXPECT_EQ(g_open_changes, 1u);
  EXPECT(g_last_open);
  EXPECT(!s.query_by_role(Role::Dialog));
  // Controlled open: Escape asks, it stays open.
  s.ui.unmount();
  s.mount(ProfilePage, ProfileProps{.open = true, .notify = true});
  REQUIRE(s.query_by_role(Role::Dialog, "Profile"));
  g_open_changes = 0;
  s.key(Key::Escape);
  EXPECT_EQ(g_open_changes, 1u);
  EXPECT(!g_last_open);
  EXPECT(s.query_by_role(Role::Dialog, "Profile"));
  // Uncontrolled with a listener: it closes and tells.
  s.ui.unmount();
  s.mount(ProfilePage, ProfileProps{.notify = true});
  g_open_changes = 0;
  s.click(s.get_by_role(Role::Button, "Edit profile"));
  s.key(Key::Escape);
  EXPECT_EQ(g_open_changes, 2u);
  EXPECT(!g_last_open);
  EXPECT(!s.query_by_role(Role::Dialog));
}

TEST(ui_dialog_not_modal_leaves_the_page_interactive) {
  Screen s;
  route(s);
  g_page_clicks = 0;
  s.mount(ProfilePage, ProfileProps{.modal = false});
  Element* trigger = s.get_by_role(Role::Button, "Edit profile");
  s.click(trigger);
  Element* dialog = s.get_by_role(Role::Dialog, "Profile");
  REQUIRE(dialog);
  EXPECT_EQ(attr_of(dialog->parent->first, "data-slot"), "dialog-content");  // no overlay
  EXPECT(s.doc.modal == nullptr);
  Element* page = s.get_by_role(Role::Button, "Page");
  EXPECT(!is_inert(&s.doc, page));
  // A press on the trigger toggles it closed (rather than closing it as outside and opening it again).
  s.click(trigger);
  EXPECT(!s.query_by_role(Role::Dialog));
  // A press on the page clicks the page and closes the dialog; the focus stays where the press put it.
  s.click(trigger);
  REQUIRE(s.query_by_role(Role::Dialog, "Profile"));
  s.click(page);
  EXPECT_EQ(g_page_clicks, 1u);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == page);
}

TEST(ui_dialog_exit_animation_keeps_it_mounted_while_the_page_is_live) {
  Screen s({.animate = true});
  route(s);
  s.mount(ProfilePage, ProfileProps{});
  Element* trigger = s.get_by_role(Role::Button, "Edit profile");
  s.click(trigger);
  s.advance(300);  // fade-in-0 zoom-in-95 (duration-200), the overlay's fade-in
  Element* dialog = s.get_by_role(Role::Dialog, "Profile");
  REQUIRE(dialog);
  Element* backdrop = dialog->parent->first;
  EXPECT_NEAR(dialog->style->opacity, 1, 1e-4);
  s.key(Key::Escape);
  // Closing: both stay mounted with data-state="closed" and animate out; the page is live at once
  // and the focus is back on the trigger.
  EXPECT(s.query_by_role(Role::Dialog, "Profile") == dialog);
  EXPECT_EQ(attr_of(dialog, "data-state"), "closed");
  EXPECT_EQ(attr_of(backdrop, "data-state"), "closed");
  EXPECT_EQ(attr_of(dialog->parent, "data-state"), "closed");  // the layer lets the pointer through
  EXPECT(s.doc.modal == nullptr);
  EXPECT(!is_inert(&s.doc, s.get_by_role(Role::Button, "Page")));
  EXPECT(s.doc.focus == trigger);
  s.advance(100);
  // Halfway through the animation classes' exit (the exit curve cubic-bezier(0.38, 0, 0.70, 0.62) is
  // at 0.3214 at the middle) from opacity 1 and scale 1 to fade-out-0 and zoom-out-95; the fade waits
  // for the first quarter of the curve.
  EXPECT_NEAR(dialog->style->opacity, 1 - (0.3214 - 0.25) / 0.75, 0.01);
  EXPECT_NEAR(dialog->style->transform.scale_x, 1 - 0.05 * 0.3214, 0.002);
  // The overlay's fade (150 ms) ends first, then the content's (duration-200), and the portal goes.
  s.advance(60);
  EXPECT(dialog->parent->first == dialog);
  s.advance(60);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(!s.ui.overlay_root()->first);
  // Reopened during its exit, it stays mounted and opens again.
  s.click(trigger);
  s.advance(300);
  dialog = s.get_by_role(Role::Dialog, "Profile");
  s.key(Key::Escape);
  s.advance(50);
  s.click(trigger);
  EXPECT(s.query_by_role(Role::Dialog, "Profile") == dialog);
  EXPECT_EQ(attr_of(dialog, "data-state"), "open");
  s.advance(300);
  EXPECT_NEAR(dialog->style->opacity, 1, 1e-4);
  EXPECT(s.doc.modal != nullptr);
}

// ---------------------------------------------------------------------------------------------
// AlertDialog

static u32 g_actions = 0;
static bool g_action_prevents = false;

struct AlertProps {
  AlertDialogSize size = AlertDialogSize::Default;
};

Node* AlertPage(const AlertProps& p) {
  return div(
      "flex h-[768px] w-full flex-col items-start gap-4 p-4", el(Tag::Button, "h-8 w-24", "Page")->on_click([] { g_page_clicks++; }),
      AlertDialog({},
                  AlertDialogTrigger({}, Button({.variant = ButtonVariant::Outline}, "Delete account")),
                  AlertDialogContent({.size = p.size},
                                     AlertDialogHeader({}, AlertDialogTitle({}, "Are you absolutely sure?"),
                                                       AlertDialogDescription({}, "This action cannot be undone.")),
                                     AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
                                                       AlertDialogAction({.on_click = [](Event& e) {
                                                                           g_actions++;
                                                                           if (g_action_prevents) e.prevent_default();
                                                                         }},
                                                                         "Continue")))));
}

TEST(ui_alert_dialog_focuses_cancel_and_ignores_presses_outside) {
  Screen s;
  route(s);
  g_page_clicks = g_actions = 0;
  g_action_prevents = false;
  s.mount(AlertPage, AlertProps{});
  Element* trigger = s.get_by_role(Role::Button, "Delete account");
  s.click(trigger);
  Element* dialog = s.get_by_role(Role::AlertDialog, "Are you absolutely sure?");
  REQUIRE(dialog);
  EXPECT_EQ(attr_of(dialog, "data-slot"), "alert-dialog-content");
  EXPECT_EQ(attr_of(dialog, "data-size"), "default");
  EXPECT_EQ(attr_of(dialog->parent->first, "data-slot"), "alert-dialog-overlay");
  EXPECT(!s.query_by_role(Role::Button, "Close"));  // no X button
  Element* cancel = s.get_by_role(Role::Button, "Cancel");
  Element* action = s.get_by_role(Role::Button, "Continue");
  EXPECT_EQ(attr_of(cancel, "data-slot"), "alert-dialog-cancel");
  EXPECT_EQ(attr_of(action, "data-slot"), "alert-dialog-action");
  EXPECT(s.doc.focus == cancel);  // the reference focuses Cancel, the safe choice
  EXPECT_NEAR(s.box(dialog).w(), 512, 0.5);  // data-[size=default]:sm:max-w-lg
  // A press outside (on the overlay) does nothing; Escape closes it.
  s.click_at({100, 700});
  EXPECT(s.query_by_role(Role::AlertDialog));
  EXPECT(s.doc.focus == cancel);
  EXPECT_EQ(g_page_clicks, 0u);
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::AlertDialog));
  EXPECT(s.doc.focus == trigger);
  // The action runs its handler and closes, unless the handler prevented it.
  s.click(trigger);
  g_action_prevents = true;
  s.click(s.get_by_role(Role::Button, "Continue"));
  EXPECT_EQ(g_actions, 1u);
  EXPECT(s.query_by_role(Role::AlertDialog));
  g_action_prevents = false;
  s.click(s.get_by_role(Role::Button, "Continue"));
  EXPECT_EQ(g_actions, 2u);
  EXPECT(!s.query_by_role(Role::AlertDialog));
  EXPECT(s.doc.focus == trigger);
  // Cancel closes it too.
  s.click(trigger);
  s.click(s.get_by_role(Role::Button, "Cancel"));
  EXPECT(!s.query_by_role(Role::AlertDialog));
  EXPECT_EQ(g_actions, 2u);
}

TEST(ui_alert_dialog_small_lays_its_footer_in_two_columns) {
  Screen s;
  route(s);
  s.mount(AlertPage, AlertProps{.size = AlertDialogSize::Sm});
  s.click(s.get_by_role(Role::Button, "Delete account"));
  Element* dialog = s.get_by_role(Role::AlertDialog);
  REQUIRE(dialog);
  EXPECT_EQ(attr_of(dialog, "data-size"), "sm");
  EXPECT_NEAR(s.box(dialog).w(), 320, 0.5);  // data-[size=sm]:max-w-xs
  // group-data-[size=sm]/alert-dialog-content:grid-cols-2: Cancel and Continue side by side, equal.
  Rect cancel = s.box(s.get_by_role(Role::Button, "Cancel"));
  Rect action = s.box(s.get_by_role(Role::Button, "Continue"));
  EXPECT_NEAR(cancel.y0, action.y0, 0.5);
  EXPECT_NEAR(cancel.w(), action.w(), 0.5);
  EXPECT(cancel.x1 < action.x0);
  // The header centers its text (place-items-center text-center) in the small size.
  Element* title = s.get_by_text("Are you absolutely sure?");
  Rect t = s.box(title);
  EXPECT_NEAR(center_of(t).x, center_of(s.box(dialog)).x, 1);
}

// ---------------------------------------------------------------------------------------------
// Sheet

struct SheetPageProps {
  Side side = SideRight;
};

Node* SheetPage(const SheetPageProps& p) {
  return div("h-[768px] w-full p-4",
                Sheet({},
                      SheetTrigger({}, Button({.variant = ButtonVariant::Outline}, "Open sheet")),
                      SheetContent({.side = p.side},
                                   SheetHeader({}, SheetTitle({}, "Settings"),
                                               SheetDescription({}, "Your preferences.")),
                                   SheetFooter({}, SheetClose({}, Button({}, "Done"))))));
}

TEST(ui_sheet_sides_slide_in_and_out) {
  struct Case {
    Side side;
    Rect expect;  // -1: not checked
  } cases[] = {
      {SideRight, {640, 0, 1024, 768}},
      {SideLeft, {0, 0, 384, 768}},
      {SideTop, {0, 0, 1024, -1}},
      {SideBottom, {0, -1, 1024, 768}},
  };
  for (const Case& c : cases) {
    Screen s;
    route(s);
    s.mount(SheetPage, SheetPageProps{.side = c.side});
    s.click(s.get_by_role(Role::Button, "Open sheet"));
    Element* sheet = s.get_by_role(Role::Dialog, "Settings");
    REQUIRE(sheet);
    EXPECT_EQ(attr_of(sheet, "data-slot"), "sheet-content");
    EXPECT_EQ(attr_of(sheet, "data-side"), overlay::side_name(c.side));
    EXPECT_EQ(attr_of(sheet->parent, "data-slot"), "sheet-portal");
    EXPECT_EQ(attr_of(sheet->parent->first, "data-slot"), "sheet-overlay");
    Rect b = s.box(sheet);
    EXPECT_NEAR(b.x0, c.expect.x0, 0.5);
    EXPECT_NEAR(b.x1, c.expect.x1, 0.5);
    if (c.expect.y0 >= 0) EXPECT_NEAR(b.y0, c.expect.y0, 0.5);
    if (c.expect.y1 >= 0) EXPECT_NEAR(b.y1, c.expect.y1, 0.5);
    // Its X button has no data-slot (SheetPrimitive.Close); the focus went to the first tabbable,
    // the footer's button (the X button comes last).
    Element* x = s.get_by_role(Role::Button, "Close");
    EXPECT_EQ(attr_of(x, "data-slot"), "(none)");
    EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Done"));
    s.click(s.get_by_role(Role::Button, "Done"));
    EXPECT(!s.query_by_role(Role::Dialog));
  }
  // Animated: it slides in from its side (duration-500) and out to it (duration-300).
  Screen s({.animate = true});
  route(s);
  s.mount(SheetPage, SheetPageProps{});
  s.click(s.get_by_role(Role::Button, "Open sheet"));
  Element* sheet = s.get_by_role(Role::Dialog, "Settings");
  REQUIRE(sheet);
  s.advance(250);
  f32 x0 = s.box(sheet).x0;
  EXPECTF(x0 > 641 && x0 < 1023, "halfway in: x %g", (f64)x0);
  s.advance(300);
  EXPECT_NEAR(s.box(sheet).x0, 640, 0.5);
  s.key(Key::Escape);
  s.advance(150);
  x0 = s.box(sheet).x0;
  EXPECTF(x0 > 641 && x0 < 1023, "halfway out: x %g", (f64)x0);
  EXPECT(s.query_by_role(Role::Dialog, "Settings") == sheet);
  s.advance(200);
  EXPECT(!s.query_by_role(Role::Dialog));
}

// ---------------------------------------------------------------------------------------------
// The gallery's examples (apps/gallery/dialog_demo.h): every trigger opens its dialog, named by
// its title, and Escape closes it, returning the focus.

TEST(ui_dialog_gallery_examples_open_and_close) {
  struct Page {
    Node* (*fn)();
    Role role;
    u32 triggers;
  } pages[] = {{gallery::DialogPage, Role::Dialog, 5}, {gallery::AlertDialogPage, Role::AlertDialog, 5},
               {gallery::SheetPage, Role::Dialog, 6}};
  for (const Page& page : pages) {
    Screen s;
    route(s);
    s.mount(page.fn);
    Array<Element*> triggers;
    for (Element* b : s.query_all_by_role(Role::Button))
      if (attr_of(b, "aria-haspopup") == "dialog") triggers.push(b);
    EXPECT_EQ(triggers.len, page.triggers);
    for (Element* t : triggers) {
      s.click(t);
      Array<Element*> open = s.query_all_by_role(page.role);
      REQUIRE_EQ(open.len, 1u);
      EXPECT(testing::accessible_name(open[0]).len() > 0);
      EXPECT(within(open[0], s.doc.focus));
      s.key(Key::Escape);
      EXPECT_EQ(s.query_all_by_role(page.role).len, 0u);
      EXPECT(s.doc.focus == t);
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Cost: opening a dialog (time, renders, restyled elements, heap allocations once warm), and
// using it (Tab, hover) allocates nothing.

static f64 median_ms(Array<f64>& v) {
  for (usize i = 1; i < v.len; i++)
    for (usize j = i; j > 0 && v[j - 1] > v[j]; j--) {
      f64 t = v[j];
      v[j] = v[j - 1];
      v[j - 1] = t;
    }
  return v.len ? v[v.len / 2] : 0;
}

TEST(ui_dialog_bench_open_and_use) {
  Screen s;
  route(s);
  s.mount(ProfilePage, ProfileProps{});
  Element* trigger = s.get_by_role(Role::Button, "Edit profile");
  V2 at = center_of(s.box(trigger));
  u32 rounds = test::verbose() ? 40 : 4;
  Array<f64> ms;
  u32 restyled = 0, rendered = 0, created = 0;
  u64 open_allocs = 0;
  for (u32 i = 0; i < rounds; i++) {
    s.pointer_move(at);
    u64 a0 = heap_alloc_count();
    s.rt.input({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = at});
    s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = at});
    s.rt.frame(nullptr);
    if (i + 1 == rounds) open_allocs = heap_alloc_count() - a0;
    const FrameStats& f = s.rt.stats;
    ms.push(f.total_ms);
    restyled = f.style.changed;
    rendered = f.render.rendered;
    created = f.render.created;
    REQUIRE(s.query_by_role(Role::Dialog, "Profile"));
    EXPECT(s.doc.focus == s.get_by_role(Role::Textbox, "Name"));  // focused in the frame that opened it
    s.act();  // the pointer rests on the trigger, which the overlay now covers: the hover follows
    s.key(Key::Escape);
    EXPECT(!s.query_by_role(Role::Dialog));
  }
  // (Opening creates elements: their layout, text and paint records come from the heap; the count is
  // reported, not asserted.)
  // In use: Tab around and hover the buttons.
  s.click(trigger);
  Element* cancel = s.get_by_role(Role::Button, "Cancel");
  Element* save = s.get_by_role(Role::Button, "Save");
  u64 use_allocs = 0;
  for (u32 round = 0; round < 2; round++) {  // the first round warms up
    u64 a1 = heap_alloc_count();
    for (u32 i = 0; i < 10; i++) {
      s.tab(i % 3 == 2);
      s.hover(i % 2 ? cancel : save);
    }
    use_allocs = heap_alloc_count() - a1;
  }
  EXPECT_EQ(use_allocs, 0u);
  if (test::verbose())
    printf("  open a dialog on a %u element page: %.3f ms (median of %u), %u renders, %u elements created, %u restyled, "
           "%llu heap allocations; Tab and hover inside: %llu\n",
           s.ui.memory().elements, median_ms(ms), rounds, rendered, created, restyled, (unsigned long long)open_allocs,
           (unsigned long long)use_allocs);
}

TEST(ui_dialog_root_toggling_content_id_keeps_hook_slots_stable) {
  {
    struct RootProps {
      Str content_id;
      bool operator==(const RootProps&) const = default;
    };
    struct Local {
      static Node* CustomDialog(const RootProps& p) {
        return components::detail::dialog_root(components::detail::kDialogContext, true, false, {}, false, p.content_id);
      }
    };
    auto Host = +[]() -> Node* {
      StateHandle<bool> use_custom = use_state(true);
      return div("", Button({.on_click = [use_custom] { use_custom.set(!use_custom.get()); }}, "Toggle id"),
                    component(Local::CustomDialog, RootProps{use_custom.get() ? Str("custom-dialog") : Str{}},
                         DialogTrigger({}, Button({}, "Open")),
                         DialogContent({}, DialogTitle({}, "Title"))));
    };
    Screen s;
    route(s);
    s.mount(Host);
    Element* toggle = s.get_by_role(Role::Button, "Toggle id");
    Element* trigger = s.get_by_role(Role::Button, "Open");
    Element* dialog = s.get_by_role(Role::Dialog, "Title");
    REQUIRE(toggle && trigger && dialog);
    EXPECT_EQ(attr_of(trigger, "aria-controls"), "custom-dialog");
    EXPECT_EQ(attr_of(dialog, "id"), "custom-dialog");
    u32 hooks_initial = s.ui.memory().hooks;

    s.click(toggle);
    EXPECT_EQ(s.ui.memory().hooks, hooks_initial);
    String generated(attr_of(trigger, "aria-controls"));
    EXPECT(generated.len() > 0 && generated.str() != "custom-dialog");
    EXPECT_EQ(attr_of(dialog, "id"), generated.str());

    s.click(toggle);
    EXPECT_EQ(s.ui.memory().hooks, hooks_initial);
    EXPECT_EQ(attr_of(trigger, "aria-controls"), "custom-dialog");
    EXPECT_EQ(attr_of(dialog, "id"), "custom-dialog");

    s.click(toggle);
    EXPECT_EQ(s.ui.memory().hooks, hooks_initial);
    EXPECT_EQ(attr_of(trigger, "aria-controls"), generated.str());
    EXPECT_EQ(attr_of(dialog, "id"), generated.str());
    EXPECT_EQ(s.errors, 0u);
  }

  {
    struct PairProps {
      bool first_custom;
      bool operator==(const PairProps&) const = default;
    };
    struct Local {
      static Node* Pair(const PairProps& p) {
        (void)components::detail::dialog_root(components::detail::kDialogContext, false, false, {}, true,
                                              p.first_custom ? Str("custom-first") : Str{});
        return components::detail::dialog_root(components::detail::kAlertDialogContext, false, false, {}, true);
      }
    };
    auto Host = +[]() -> Node* {
      StateHandle<bool> first_custom = use_state(false);
      return div("", Button({.on_click = [first_custom] { first_custom.set(!first_custom.get()); }}, "Toggle first"),
                    component(Local::Pair, PairProps{first_custom.get()},
                         AlertDialogTrigger({}, Button({}, "Second"))));
    };
    Screen s;
    route(s);
    s.mount(Host);
    Element* toggle = s.get_by_role(Role::Button, "Toggle first");
    Element* second = s.get_by_role(Role::Button, "Second");
    REQUIRE(toggle && second);
    String second_initial(attr_of(second, "aria-controls"));
    EXPECT(second_initial.len() > 0);
    u32 hooks_initial = s.ui.memory().hooks;

    s.click(toggle);
    EXPECT_EQ(s.ui.memory().hooks, hooks_initial);
    EXPECT_EQ(attr_of(second, "aria-controls"), second_initial.str());

    s.click(toggle);
    EXPECT_EQ(s.ui.memory().hooks, hooks_initial);
    EXPECT_EQ(attr_of(second, "aria-controls"), second_initial.str());
    EXPECT_EQ(s.errors, 0u);
  }
}

}  // namespace iw::ui::test_dialog
