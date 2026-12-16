// The anchored overlay components on the real pipeline: Popover (ui/components/popover.h):
// trigger attributes, placement against the trigger or a PopoverAnchor (sides, aligns, flips, the
// variables), focus in and back, dismissal (Escape, presses and the focus outside, the trigger
// toggling), modal popovers, controlled state, exit animations, and the gallery's examples.
#include "test.h"
#include "ui/components/components.h"
#include "ui/testing.h"
#include "../apps/gallery/gallery_app.h"

#include <stdio.h>

namespace iw::ui::test_popover {

using namespace components;
using overlay::AnchoredAlign;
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

static bool within(const Element* ancestor, const Element* el) {
  for (const Element* p = el; p; p = p->parent)
    if (p == ancestor) return true;
  return false;
}

static void expect_classes_compile(Slice<const Str> all) {
  for (Str c : all) {
    const ClassSet* s = classes_compile(c);
    EXPECTF(s->unknown == 0 && s->unsupported == 0, "%.*s: %u unknown, %u unsupported", (int)c.len(), c.ptr,
            (unsigned)s->unknown, (unsigned)s->unsupported);
  }
}

// ---------------------------------------------------------------------------------------------
// Popover

TEST(ui_popover_classes_compile) {
  const Str all[] = {kPopoverContent, kPopoverHeader, kPopoverTitle, kPopoverDescription};
  expect_classes_compile(Slice<const Str>(all, IW_COUNT(all)));
}

static u32 g_page_clicks = 0;

struct PopoverPageProps {
  Str trigger = "absolute top-[100px] left-[400px] h-9 w-32";  // the trigger's box
  Side side = SideBottom;
  AnchoredAlign align = AnchoredAlign::Center;
  bool modal = false;
  bool anchor = false;  // a PopoverAnchor elsewhere
  overlay::Controlled<bool> open;
};

Node* PopoverPage(const PopoverPageProps& p) {
  return div(
      "relative h-[768px] w-full",
      el(Tag::Button, "absolute top-[20px] left-[20px] h-8 w-24", "Page")->on_click([] { g_page_clicks++; }),
      Popover({.open = p.open, .modal = p.modal},
              p.anchor ? PopoverAnchor({}, div("absolute top-[400px] left-[100px] h-10 w-40")->test_id("anchor"))
                       : nullptr,
              PopoverTrigger({}, Button({.variant = ButtonVariant::Outline, .classes = p.trigger}, "Dimensions")),
              PopoverContent({.side = p.side, .align = p.align},
                             PopoverHeader({}, PopoverTitle({}, "Layer"),
                                           PopoverDescription({}, "Set the dimensions.")),
                             Input({.id = "popover-test-width", .default_value = "100%"})->aria("label", "Width"),
                             el(Tag::Button, "h-8", "Apply"))));
}

TEST(ui_popover_opens_against_its_trigger_and_closes) {
  Screen s;
  route(s);
  g_page_clicks = 0;
  s.mount(PopoverPage, PopoverPageProps{});
  Element* trigger = s.get_by_role(Role::Button, "Dimensions");
  EXPECT_EQ(attr_of(trigger, "aria-haspopup"), "dialog");
  EXPECT_EQ(attr_of(trigger, "aria-expanded"), "false");
  EXPECT_EQ(attr_of(trigger, "data-state"), "closed");
  s.click(trigger);
  Element* content = s.get_by_role(Role::Dialog);
  REQUIRE(content);
  EXPECT_EQ(attr_of(trigger, "aria-expanded"), "true");
  EXPECT_EQ(content->style->radius[0], 8.f);
  EXPECT_EQ(content->style->text.size, 14.f);
  EXPECT_EQ(attr_of(trigger, "aria-controls"), attr_of(content, "id"));
  EXPECT_EQ(attr_of(content, "data-slot"), "popover-content");
  EXPECT_EQ(attr_of(content, "data-state"), "open");
  EXPECT_EQ(attr_of(content, "data-side"), "bottom");
  EXPECT_EQ(attr_of(content, "data-align"), "center");
  EXPECT(within(s.ui.overlay_root(), content));
  // Below the trigger (side_offset 4), centered on it, 18rem wide (w-72).
  Rect t = s.box(trigger), c = s.box(content);
  EXPECT_NEAR(c.y0, t.y1 + 4, 0.01);
  EXPECT_NEAR(center_of(c).x, center_of(t).x, 0.5);
  EXPECT_NEAR(c.w(), 288, 0.01);
  // the registry's origin-(--ui-popover-content-transform-origin): published (it is read), the reference's value
  // without an arrow: the aligned edge (center: 50%) on the side facing the trigger.
  EXPECT_EQ(attr_of(content->parent, "--ui-popover-content-transform-origin"), "50% 0px");
  EXPECT(s.doc.modal == nullptr);  // not modal: the page stays live
  // The focus moved to the first tabbable; Tab cycles inside (loop).
  Element* width = s.get_by_role(Role::Textbox, "Width");
  Element* apply = s.get_by_role(Role::Button, "Apply");
  EXPECT(s.doc.focus == width);
  s.tab();
  EXPECT(s.doc.focus == apply);
  s.tab();
  EXPECT(s.doc.focus == width);
  // Escape closes it and the focus returns to the trigger.
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == trigger);
  EXPECT_EQ(attr_of(trigger, "aria-expanded"), "false");
  // The trigger toggles it (a press on it is not outside).
  s.click(trigger);
  REQUIRE(s.query_by_role(Role::Dialog));
  s.click(trigger);
  EXPECT(!s.query_by_role(Role::Dialog));
  // A press outside closes it and clicks what it pressed; the focus stays there.
  s.click(trigger);
  Element* page = s.get_by_role(Role::Button, "Page");
  s.click(page);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT_EQ(g_page_clicks, 1u);
  EXPECT(s.doc.focus == page);
  // The focus moving outside closes it too.
  s.click(trigger);
  REQUIRE(s.query_by_role(Role::Dialog));
  s.focus(page);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == page);
}

TEST(ui_popover_sides_aligns_and_flips) {
  struct Case {
    Str trigger;
    Side side;
    AnchoredAlign align;
    Str data_side, data_align;
  } cases[] = {
      {"absolute top-[300px] left-[400px] h-9 w-32", SideBottom, AnchoredAlign::Start, "bottom", "start"},
      {"absolute top-[300px] left-[400px] h-9 w-32", SideBottom, AnchoredAlign::End, "bottom", "end"},
      {"absolute top-[300px] left-[400px] h-9 w-32", SideRight, AnchoredAlign::Center, "right", "center"},
      {"absolute top-[300px] left-[400px] h-9 w-32", SideTop, AnchoredAlign::Center, "top", "center"},
      // No room below: it flips to the top.
      {"absolute top-[700px] left-[400px] h-9 w-32", SideBottom, AnchoredAlign::Center, "top", "center"},
  };
  for (const Case& k : cases) {
    Screen s;
    route(s);
    s.mount(PopoverPage, PopoverPageProps{.trigger = k.trigger, .side = k.side, .align = k.align});
    Element* trigger = s.get_by_role(Role::Button, "Dimensions");
    s.click(trigger);
    Element* content = s.get_by_role(Role::Dialog);
    REQUIRE(content);
    EXPECT_EQ(attr_of(content, "data-side"), k.data_side);
    EXPECT_EQ(attr_of(content, "data-align"), k.data_align);
    Rect t = s.box(trigger), c = s.box(content);
    if (k.data_side == "bottom") EXPECT_NEAR(c.y0, t.y1 + 4, 0.01);
    if (k.data_side == "top") EXPECT_NEAR(c.y1, t.y0 - 4, 0.5);
    if (k.data_side == "right") EXPECT_NEAR(c.x0, t.x1 + 4, 0.01);
    if (k.data_align == "start" && k.data_side == "bottom") EXPECT_NEAR(c.x0, t.x0, 0.01);
    if (k.data_align == "end") EXPECT_NEAR(c.x1, t.x1, 0.01);
    if (k.data_side == "right") EXPECT_NEAR(center_of(c).y, center_of(t).y, 0.5);
  }
}

TEST(ui_popover_anchor_places_the_content) {
  Screen s;
  route(s);
  s.mount(PopoverPage, PopoverPageProps{.anchor = true});
  s.click(s.get_by_role(Role::Button, "Dimensions"));
  Element* content = s.get_by_role(Role::Dialog);
  REQUIRE(content);
  Element* anchor = s.get_by_test_id("anchor");
  EXPECT_EQ(attr_of(anchor, "data-slot"), "popover-anchor");
  Rect a = s.box(anchor), c = s.box(content);
  EXPECT_NEAR(c.y0, a.y1 + 4, 0.01);  // below the anchor, not the trigger
  EXPECT_NEAR(center_of(c).x, center_of(a).x, 0.5);
}

TEST(ui_popover_modal_makes_the_page_inert) {
  Screen s;
  route(s);
  g_page_clicks = 0;
  s.mount(PopoverPage, PopoverPageProps{.modal = true});
  Element* trigger = s.get_by_role(Role::Button, "Dimensions");
  Element* page = s.get_by_role(Role::Button, "Page");
  s.click(trigger);
  REQUIRE(s.query_by_role(Role::Dialog));
  EXPECT(s.doc.modal != nullptr);
  EXPECT(is_inert(&s.doc, page));
  EXPECT(is_inert(&s.doc, trigger));  // the trigger is part of the page: inert too
  // A press on the page closes it without clicking the page; the focus returns to the trigger.
  s.click_at(center_of(s.box(page)));
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT_EQ(g_page_clicks, 0u);
  EXPECT(s.doc.focus == trigger);
  // A secondary press outside closes it too, and leaves the focus alone (for the context menu it opens).
  s.click(trigger);
  REQUIRE(s.query_by_role(Role::Dialog));
  Event press;
  press.type = EventType::PointerDown;
  press.target = nullptr;  // on the inert page: no target
  press.pos = center_of(s.box(page));
  press.button = platform::MouseButton::Right;
  s.dispatch(press);
  s.act();
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus != trigger);
}

static u32 g_open_changes = 0;

Node* ControlledPopover() {
  StateHandle<bool> open = use_state(false);
  return div("relative h-[768px] w-full",
                Popover({.open = open.get(), .on_open_change = [open](bool v) {
                               g_open_changes++;
                               open.set(v);
                             }},
                        PopoverTrigger({}, Button({}, "Toggle")),
                        PopoverContent({}, PopoverClose({}, Button({}, "Done")))));
}

TEST(ui_popover_controlled_and_closed_by_popover_close) {
  Screen s;
  route(s);
  g_open_changes = 0;
  s.mount(ControlledPopover);
  Element* trigger = s.get_by_role(Role::Button, "Toggle");
  s.click(trigger);
  EXPECT_EQ(g_open_changes, 1u);
  REQUIRE(s.query_by_role(Role::Dialog));
  Element* done = s.get_by_role(Role::Button, "Done");
  EXPECT_EQ(attr_of(done, "type"), "button");
  EXPECT(s.doc.focus == done);
  s.click(done);
  EXPECT_EQ(g_open_changes, 2u);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == trigger);
}

TEST(ui_popover_exit_animation_follows_the_trigger) {
  Screen s({.animate = true});
  route(s);
  s.mount(PopoverPage, PopoverPageProps{});
  Element* trigger = s.get_by_role(Role::Button, "Dimensions");
  s.click(trigger);
  s.advance(200);
  Element* content = s.get_by_role(Role::Dialog);
  REQUIRE(content);
  s.key(Key::Escape);
  EXPECT(s.query_by_role(Role::Dialog) == content);
  EXPECT_EQ(attr_of(content, "data-state"), "closed");
  EXPECT(s.doc.focus == trigger);
  // Closing (fade-out-0 zoom-out-95 toward the trigger: the transform origin), not dismissable:
  // presses go through its layer.
  EXPECT_EQ(attr_of(content->parent->parent, "data-state"), "closed");
  s.advance(80);
  EXPECT(content->style->opacity < 1 && content->style->opacity > 0);
  s.advance(100);
  EXPECT(!s.query_by_role(Role::Dialog));
}

TEST(ui_popover_gallery_examples_open_and_close) {
  Screen s;
  route(s);
  s.mount(gallery::PopoverPage);
  Array<Element*> triggers;
  for (Element* b : s.query_all_by_role(Role::Button))
    if (attr_of(b, "aria-haspopup") == "dialog") triggers.push(b);
  EXPECT_EQ(triggers.len, 6u);
  for (Element* t : triggers) {
    s.click(t);
    Array<Element*> open = s.query_all_by_role(Role::Dialog);
    REQUIRE_EQ(open.len, 1u);
    Rect tb = s.box(t), cb = s.box(open[0]);
    EXPECT_NEAR(cb.y0, tb.y1 + 4, 0.01);
    s.key(Key::Escape);
    EXPECT_EQ(s.query_all_by_role(Role::Dialog).len, 0u);
    EXPECT(s.doc.focus == t);
  }
}

// ---------------------------------------------------------------------------------------------
// Tooltip

TEST(ui_tooltip_and_hover_card_classes_compile) {
  const Str all[] = {kTooltipContent, kTooltipArrow, kHoverCardContent};
  expect_classes_compile(Slice<const Str>(all, IW_COUNT(all)));
}

static bool g_tooltip_hoverable_off = false;

// Two tooltips side by side under a provider with the reference's delays (700 ms, skip 300 ms), and one in a
// scroll container.
Node* TooltipPage() {
  auto tip = [&](Str label, Str text, Str box) {
    return Tooltip({},
                   TooltipTrigger({}, Button({.variant = ButtonVariant::Outline, .classes = box}, label)),
                   TooltipContent({}, el(Tag::P, "", text)));
  };
  return TooltipProvider({.delay_duration = 700, .disable_hoverable_content = g_tooltip_hoverable_off},
                         div("relative h-[768px] w-full",
                                tip("Bold", "Make it bold", "absolute top-[200px] left-[200px] h-9 w-24"),
                                tip("Italic", "Make it italic", "absolute top-[200px] left-[400px] h-9 w-24"),
                                el(Tag::Button, "absolute top-[600px] left-[20px] h-8 w-24", "Elsewhere"),
                                div("absolute top-[400px] left-[600px] h-[100px] w-[200px] overflow-auto",
                                       div("h-[400px] pt-[20px]", tip("Scrolled", "In a scroller", "h-9 w-24")))
                                    ->test_id("scroller")));
}

static Element* tooltip_of(Screen& s) { return s.query_by_role(Role::Tooltip); }

TEST(ui_tooltip_opens_after_the_delay_and_skips_it_between_triggers) {
  Screen s;
  route(s);
  g_tooltip_hoverable_off = false;
  s.mount(TooltipPage);
  Element* bold = s.get_by_role(Role::Button, "Bold");
  Element* italic = s.get_by_role(Role::Button, "Italic");
  EXPECT_EQ(attr_of(bold, "data-state"), "closed");
  EXPECT_EQ(attr_of(bold, "data-slot"), "button");
  EXPECT_EQ(attr_of(bold, "aria-describedby"), "(none)");
  s.hover(bold);
  s.advance(650);
  EXPECT(!tooltip_of(s));
  s.advance(100);
  Element* tip = tooltip_of(s);
  REQUIRE(tip);
  EXPECT_EQ(testing::accessible_name(tip).str(), "Make it bold");
  EXPECT_EQ(attr_of(tip, "data-state"), "delayed-open");
  EXPECT_EQ(attr_of(tip, "data-side"), "top");
  EXPECT_EQ(attr_of(tip, "data-slot"), "tooltip-content");
  EXPECT_EQ(attr_of(bold, "data-state"), "delayed-open");
  EXPECT_EQ(attr_of(bold, "aria-describedby"), attr_of(tip, "id"));
  // Above the trigger, centered, with its arrow pointing down at it: the reference adds the arrow's height
  // (size-2.5) to the side offset (0).
  Rect t = s.box(bold), c = s.box(tip);
  EXPECT_NEAR(c.y1, t.y0 - 10, 0.01);
  EXPECT_NEAR(center_of(c).x, center_of(t).x, 0.5);
  Element* arrow = tip->last;
  EXPECT_EQ(attr_of(arrow, "data-side"), "top");
  EXPECT_EQ(attr_of(arrow, "data-hidden"), "(none)");
  // Out of the trigger sideways (outside the grace area toward the tooltip), then onto the other
  // trigger: the first closes, and the second opens at once (within the skip delay).
  s.pointer_move({t.x1 + 2, center_of(t).y});
  EXPECT(tooltip_of(s) == tip);  // left: the grace area holds it
  s.pointer_move(center_of(s.box(italic)));
  tip = tooltip_of(s);
  REQUIRE(tip);
  EXPECT_EQ(testing::accessible_name(tip).str(), "Make it italic");
  EXPECT_EQ(attr_of(tip, "data-state"), "instant-open");
  EXPECT_EQ(s.query_all_by_role(Role::Tooltip).len, 1u);
  // Away (outside the grace area): closed; after the skip delay the next one waits again.
  Rect ib = s.box(italic);
  s.pointer_move({ib.x1 + 2, center_of(ib).y});
  s.pointer_move({900, 700});
  EXPECT(!tooltip_of(s));
  s.advance(400);
  s.hover(bold);
  s.advance(100);
  EXPECT(!tooltip_of(s));
  s.advance(700);
  EXPECT(tooltip_of(s));
}

TEST(ui_tooltip_grace_area_lets_the_pointer_reach_it) {
  Screen s;
  route(s);
  g_tooltip_hoverable_off = false;
  s.mount(TooltipPage);
  Element* bold = s.get_by_role(Role::Button, "Bold");
  s.hover(bold);
  s.advance(800);
  Element* tip = tooltip_of(s);
  REQUIRE(tip);
  Rect t = s.box(bold), c = s.box(tip);
  V2 mid = center_of(t);
  // Up out of the trigger through its top edge and into the tooltip: it stays open, also while the
  // pointer rests on it.
  s.pointer_move({mid.x, t.y0 + 1});
  s.pointer_move({mid.x, t.y0 - 1});
  s.pointer_move({mid.x, center_of(c).y});
  EXPECT(tooltip_of(s) == tip);
  s.advance(1000);
  EXPECT(tooltip_of(s) == tip);
  // Out of the tooltip away from the trigger: closed.
  s.pointer_move({mid.x, c.y0 - 2});
  s.pointer_move({mid.x, c.y0 - 60});
  EXPECT(!tooltip_of(s));
  // Not hoverable: leaving the trigger closes it at once, even toward the tooltip.
  g_tooltip_hoverable_off = true;
  s.ui.unmount();
  s.mount(TooltipPage);
  bold = s.get_by_role(Role::Button, "Bold");
  s.hover(bold);
  s.advance(800);
  REQUIRE(tooltip_of(s));
  t = s.box(bold);
  s.pointer_move({center_of(t).x, t.y0 - 1});
  EXPECT(!tooltip_of(s));
  g_tooltip_hoverable_off = false;
}

TEST(ui_tooltip_focus_press_escape_and_scroll) {
  Screen s;
  route(s);
  g_tooltip_hoverable_off = false;
  s.mount(TooltipPage);
  Element* bold = s.get_by_role(Role::Button, "Bold");
  Element* italic = s.get_by_role(Role::Button, "Italic");
  // The keyboard focus opens it at once; the focus leaving closes it.
  s.focus(bold);
  Element* tip = tooltip_of(s);
  REQUIRE(tip);
  EXPECT_EQ(attr_of(tip, "data-state"), "instant-open");
  s.tab();
  EXPECT(s.doc.focus == italic);
  EXPECT_EQ(testing::accessible_name(tooltip_of(s)).str(), "Make it italic");
  EXPECT_EQ(s.query_all_by_role(Role::Tooltip).len, 1u);
  // Escape closes it (its layer is the topmost); the trigger keeps the focus.
  s.key(Key::Escape);
  EXPECT(!tooltip_of(s));
  EXPECT(s.doc.focus == italic);
  // A press on the trigger closes it, and the focus the press gives does not open it.
  s.focus(bold);
  REQUIRE(tooltip_of(s));
  s.click(bold);
  EXPECT(!tooltip_of(s));
  EXPECT(s.doc.focus == bold);
  // Opening one closes the other: Italic by the pointer while Bold has the focus (the pointer comes
  // from outside the window: no grace area).
  s.unhover();
  s.focus(s.get_by_role(Role::Button, "Elsewhere"));
  s.focus(bold);
  REQUIRE(tooltip_of(s));
  s.hover(italic);
  s.advance(800);
  EXPECT_EQ(s.query_all_by_role(Role::Tooltip).len, 1u);
  EXPECT_EQ(testing::accessible_name(tooltip_of(s)).str(), "Make it italic");
  // A scroll container holding the trigger scrolls: it closes.
  s.unhover();
  Element* scrolled = s.get_by_role(Role::Button, "Scrolled");
  s.focus(scrolled);
  REQUIRE(tooltip_of(s));
  s.wheel(s.get_by_test_id("scroller"), {0, -1});
  EXPECT(s.get_by_test_id("scroller")->scroll().y > 0);
  EXPECT(!tooltip_of(s));
}

TEST(ui_tooltip_exit_animation_and_allocations) {
  Screen s({.animate = true});
  route(s);
  g_tooltip_hoverable_off = false;
  s.mount(TooltipPage);
  Element* bold = s.get_by_role(Role::Button, "Bold");
  Element* italic = s.get_by_role(Role::Button, "Italic");
  // Warm up: open and close each once.
  Element* warm[] = {bold, italic, bold};
  for (Element* b : warm) {
    s.focus(b);
    s.advance(300);
    s.key(Key::Escape);
    s.advance(300);
  }
  u64 a0 = heap_alloc_count();
  s.focus(italic);
  s.advance(300);
  Element* tip = tooltip_of(s);
  REQUIRE(tip);
  s.key(Key::Escape);
  EXPECT_EQ(attr_of(tip, "data-state"), "closed");  // animating out (fade-out-0 zoom-out-95)
  s.advance(60);
  EXPECT(tooltip_of(s) == tip);
  s.advance(200);
  EXPECT(!tooltip_of(s));
  u64 cycle = heap_alloc_count() - a0;
  if (test::verbose()) printf("  tooltip open and close, animated: %llu heap allocations once warm\n", (unsigned long long)cycle);
}

// ---------------------------------------------------------------------------------------------
// Hover card

Node* HoverCardPage() {
  return div("relative h-[768px] w-full",
                HoverCard({},
                          HoverCardTrigger({},
                                           el(Tag::A, "absolute top-[200px] left-[200px] h-6 w-24", "@nextjs")->attr("href", "https://nextjs.org")),
                          HoverCardContent({},
                                           div("font-semibold", "Next.js"), el(Tag::Button, "h-8", "Follow"))),
                el(Tag::Button, "absolute top-[600px] left-[20px] h-8 w-24", "Elsewhere"));
}

static Element* hover_trigger(Screen& s) {
  Element* t = s.get_by_text("@nextjs");
  while (t && attr_of(t, "data-slot") != "hover-card-trigger") t = t->parent;
  return t;
}

static Element* card_of(Screen& s) {
  for (Element* el : s.query_all_by_text("Next.js"))
    for (Element* p = el; p; p = p->parent)
      if (attr_of(p, "data-slot") == "hover-card-content") return p;
  return nullptr;
}

TEST(ui_hover_card_delays_and_grace) {
  Screen s;
  route(s);
  s.mount(HoverCardPage);
  // (A link: asChild.)
  Element* trigger = hover_trigger(s);
  REQUIRE(trigger);
  EXPECT(trigger->tag == Tag::A);
  EXPECT_EQ(attr_of(trigger, "data-slot"), "hover-card-trigger");
  // Opens 700 ms after the pointer enters.
  s.hover(trigger);
  s.advance(650);
  EXPECT(!card_of(s));
  s.advance(100);
  Element* card = card_of(s);
  REQUIRE(card);
  EXPECT_EQ(attr_of(trigger, "data-state"), "open");
  EXPECT_EQ(card->style->radius[0], 0.f);
  EXPECT_EQ(card->style->text.size, 12.f);
  EXPECT_EQ(attr_of(card, "data-side"), "bottom");
  Rect t = s.box(trigger), c = s.box(card);
  EXPECT_NEAR(c.y0, t.y1 + 4, 0.01);
  // Leaving the trigger for the card within the close delay keeps it open, and so does resting there.
  s.pointer_move({center_of(t).x, t.y1 + 2});  // the gap
  s.advance(200);
  s.pointer_move(center_of(c));
  s.advance(1000);
  EXPECT(card_of(s) == card);
  // Leaving the card: closed 300 ms later.
  s.pointer_move({900, 700});
  s.advance(250);
  EXPECT(card_of(s) == card);
  s.advance(100);
  EXPECT(!card_of(s));
  // A press inside the card keeps it open while the pointer leaves, until the release.
  s.hover(trigger);
  s.advance(800);
  card = card_of(s);
  REQUIRE(card);
  V2 in = center_of(s.box(card));
  s.pointer_move(in);
  s.rt.input({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = in});
  s.act();
  s.pointer_move({900, 700});
  s.advance(1000);
  EXPECT(card_of(s) == card);
  s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = {900, 700}});
  s.act();
  s.pointer_move({910, 700});  // leaving again after the release closes it
  s.pointer_move(center_of(s.box(card)));
  s.pointer_move({900, 700});
  s.advance(400);
  EXPECT(!card_of(s));
}

TEST(ui_hover_card_focus_escape_and_press_outside) {
  Screen s;
  route(s);
  s.mount(HoverCardPage);
  Element* trigger = hover_trigger(s);
  REQUIRE(trigger);
  Element* elsewhere = s.get_by_role(Role::Button, "Elsewhere");
  // The focus opens it after the delay too; the focus moving into the card does not dismiss it.
  s.focus(trigger);
  s.advance(800);
  REQUIRE(card_of(s));
  // Escape closes it at once.
  s.key(Key::Escape);
  EXPECT(!card_of(s));
  // A press outside closes it at once.
  s.hover(trigger);
  s.advance(800);
  REQUIRE(card_of(s));
  s.click(elsewhere);
  EXPECT(!card_of(s));
}

TEST(ui_tooltip_and_hover_card_gallery_examples) {
  {
    Screen s;
    route(s);
    s.mount(gallery::TooltipPage);
    Array<Element*> triggers;
    for (Element* b : s.query_all_by_role(Role::Button))
      if (attr_of(b, "data-state") == "closed") triggers.push(b);
    EXPECT_EQ(triggers.len, 6u);  // the disabled one is inside its span trigger
    for (Element* t : triggers) {
      s.focus(t);
      Element* tip = tooltip_of(s);
      REQUIRE(tip);
      EXPECT_EQ(attr_of(t, "aria-describedby"), attr_of(tip, "id"));
      EXPECT_EQ(tip->style->radius[0], 8.f);
      s.blur();
      EXPECT(!tooltip_of(s));
    }
    // The disabled button's span takes the pointer (the registry's Button: disabled:pointer-events-none).
    Element* disabled = s.get_by_role(Role::Button, "Disabled");
    s.hover(disabled->parent);
    s.advance(50);
    Element* tip = tooltip_of(s);
    REQUIRE(tip);
    EXPECT_EQ(testing::accessible_name(tip).str(), "This feature is currently unavailable");
  }
  {
    Screen s;
    route(s);
    s.mount(gallery::HoverCardPage);
    Array<Element*> triggers;
    for (Element* b : s.query_all_by_role(Role::Button))
      if (attr_of(b, "data-slot") == "button" && attr_of(b, "data-state") == "closed") triggers.push(b);
    EXPECT_EQ(triggers.len, 5u);
    for (Element* t : triggers) {
      s.hover(t);
      s.advance(200);
      Array<Element*> cards;
      for (Element* el = s.ui.overlay_root()->first; el; el = el->next) cards.push(el);
      EXPECT_EQ(cards.len, 1u);
      s.unhover();
      s.advance(200);
    }
  }
}

TEST(ui_tooltip_unmount_in_on_open_change) {
  // Trigger handlers (Focus, PointerMove, PointerDown, PointerLeave) must not dereference freed
  // TooltipState after on_open_change synchronously unmounts the Tooltip.
  for (u32 step = 0; step < 4; ++step) {
    struct Probe {
      Screen* s;
      u32 step;
      bool armed = true;
      usize seen = 0;
    } probe{nullptr, step, step != 3, 0};
    Screen s;
    route(s);
    probe.s = &s;
    s.mount(
        +[](Probe* const& p) -> Node* {
          return TooltipProvider({.delay_duration = 0, .skip_delay_duration = 0},
                                 Tooltip({.default_open = p->step == 2,
                                          .on_open_change =
                                              [p, marker = usize(613)](bool) {
                                                if (!p->armed) return;
                                                p->s->ui.unmount();
                                                p->seen = marker;
                                              },
                                          .disable_hoverable_content = p->step == 3},
                                         TooltipTrigger({},
                                                        el(Tag::Button, "absolute top-[100px] left-[100px] h-9 w-24", "Tip")),
                                         TooltipContent({}, "Body")));
        },
        &probe);
    Element* trigger = s.get_by_role(Role::Button, "Tip");
    REQUIRE(trigger);
    if (step == 0) {
      s.focus(trigger);
    } else if (step == 1) {
      s.hover(trigger);
    } else if (step == 2) {
      s.pointer_down(center_of(s.box(trigger)));
    } else {
      s.hover(trigger);
      REQUIRE(tooltip_of(s));
      probe.armed = true;
      s.unhover();
    }
    EXPECT_EQ(probe.seen, 613u);
    EXPECT(!s.query_by_role(Role::Button, "Tip"));
  }

  // Cross-tooltip unmount in tooltip_changed: closing A unmounts B while B is opening.
  {
    struct CrossProbe {
      Screen* s;
      usize closed_a = 0;
      usize opened_b = 0;
    } probe{nullptr};
    Screen s;
    route(s);
    probe.s = &s;
    s.mount(
        +[](CrossProbe* const& p) -> Node* {
          return TooltipProvider({.delay_duration = 0, .skip_delay_duration = 0},
              div("relative h-[400px] w-full",
                     Tooltip({.on_open_change =
                                  [p, marker = usize(701)](bool open) {
                                    if (!open) {
                                      p->s->ui.unmount();
                                      p->closed_a = marker;
                                    }
                                  }},
                             TooltipTrigger({},
                                            el(Tag::Button, "absolute top-[50px] left-[50px] h-9 w-24", "First")),
                             TooltipContent({}, "Tip A")),
                     Tooltip({.on_open_change = [p, marker = usize(702)](bool) { p->opened_b = marker; }},
                             TooltipTrigger({},
                                            el(Tag::Button, "absolute top-[50px] left-[200px] h-9 w-24", "Second")),
                             TooltipContent({}, "Tip B"))));
        },
        &probe);
    s.focus(s.get_by_role(Role::Button, "First"));
    REQUIRE(tooltip_of(s));
    s.focus(s.get_by_role(Role::Button, "Second"));
    EXPECT_EQ(probe.closed_a, 701u);
    EXPECT_EQ(probe.opened_b, 0u);
    EXPECT(!s.query_by_role(Role::Button, "Second"));
  }
}

TEST(ui_tooltip_switching_three_triggers_stays_instant) {
  Screen s;
  route(s);
  s.mount(+[]() -> Node* {
    return TooltipProvider({.delay_duration = 700, .skip_delay_duration = 300, .disable_hoverable_content = true},
                           div("relative h-[400px] w-full",
                                  Tooltip({},
                                          TooltipTrigger({},
                                                         el(Tag::Button, "absolute top-[100px] left-[50px] h-9 w-20", "A")),
                                          TooltipContent({}, "Tip A")),
                                  Tooltip({},
                                          TooltipTrigger({},
                                                         el(Tag::Button, "absolute top-[100px] left-[160px] h-9 w-20", "B")),
                                          TooltipContent({}, "Tip B")),
                                  Tooltip({},
                                          TooltipTrigger({},
                                                         el(Tag::Button, "absolute top-[100px] left-[270px] h-9 w-20", "C")),
                                          TooltipContent({}, "Tip C"))));
  });
  Element* a = s.get_by_role(Role::Button, "A");
  Element* b = s.get_by_role(Role::Button, "B");
  Element* c = s.get_by_role(Role::Button, "C");
  // Open A via focus, then hover B while A is still open: B takes over and closes A.
  s.focus(a);
  REQUIRE(tooltip_of(s));
  EXPECT_EQ(testing::accessible_name(tooltip_of(s)).str(), "Tip A");
  s.hover(b);
  REQUIRE(tooltip_of(s));
  EXPECT_EQ(testing::accessible_name(tooltip_of(s)).str(), "Tip B");
  EXPECT_EQ(attr_of(b, "data-state"), "instant-open");
  // Rest on B longer than skip_delay_duration (300 ms): A's close must not have armed skip_timer
  // while B is open.
  s.advance(350);
  REQUIRE(tooltip_of(s));
  EXPECT_EQ(testing::accessible_name(tooltip_of(s)).str(), "Tip B");
  // Switch B -> C: must still open instantly without waiting 700 ms.
  s.hover(c);
  REQUIRE(tooltip_of(s));
  EXPECT_EQ(testing::accessible_name(tooltip_of(s)).str(), "Tip C");
  EXPECT_EQ(attr_of(c, "data-state"), "instant-open");
  // Leaving all tooltips for longer than skip_delay_duration restores the open delay.
  s.unhover();
  s.advance(350);
  s.hover(a);
  EXPECT(!tooltip_of(s));
}

TEST(ui_hover_card_dismiss_after_content_hover_does_not_reopen) {
  // 1. Hover trigger -> open -> hover card -> return to trigger -> Escape: must not reopen after open_delay.
  {
    Screen s;
    route(s);
    s.mount(HoverCardPage);
    Element* trigger = hover_trigger(s);
    REQUIRE(trigger);
    s.hover(trigger);
    s.advance(800);
    Element* card = card_of(s);
    REQUIRE(card);
    s.hover(card);
    s.advance(100);
    s.hover(trigger);
    s.advance(100);
    s.key(Key::Escape);
    EXPECT(!card_of(s));
    s.advance(800);
    EXPECT(!card_of(s));
  }
  // 2. Animated exit with short open_delay: hovering the open card then pressing Escape must not
  // let a stale open_timer reopen the card during or after its exit animation.
  {
    Screen s({.animate = true});
    route(s);
    s.mount(+[]() {
      return div(
          "relative h-[768px] w-full",
          HoverCard({.open_delay = 80, .close_delay = 300},
                    HoverCardTrigger({},
                                     el(Tag::A, "absolute top-[200px] left-[200px] h-6 w-24", "@nextjs")->attr("href", "https://nextjs.org")),
                    HoverCardContent({}, div("font-semibold", "Next.js"),
                                     el(Tag::Button, "h-8", "Follow"))),
          el(Tag::Button, "absolute top-[600px] left-[20px] h-8 w-24", "Elsewhere"));
    });
    Element* trigger = hover_trigger(s);
    REQUIRE(trigger);
    s.hover(trigger);
    s.advance(120);
    Element* card = card_of(s);
    REQUIRE(card);
    s.hover(card);
    s.advance(20);
    s.key(Key::Escape);
    s.advance(300);
    EXPECT(!card_of(s));
  }
}
}  // namespace iw::ui::test_popover
