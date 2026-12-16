// Overlays (ui/overlay.h): the top layer, modal layers (inert content below, scroll lock), anchored
// positioning (the placement math and the pipeline: data-side, variables, following the anchor),
// dismissal ordering, focus scopes, menus, and their benchmarks (-v prints them).
#include "test.h"
#include "ui/components/components.h"
#include "ui/overlay.h"
#include "ui/testing.h"

#include <stdio.h>

namespace iw::ui::test_overlay {

using testing::Role;
using testing::Screen;
using testing::ScreenOptions;
using platform::Key;
using overlay::Placement;
using overlay::PlacementInput;
using overlay::AnchoredAlign;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

static bool within(const Element* ancestor, const Element* el) {
  for (const Element* p = el; p; p = p->parent)
    if (p == ancestor) return true;
  return false;
}

static Str attr_of(const Element* el, Str name) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a ? a->value : Str("(none)");
}

// ---------------------------------------------------------------------------------------------
// Anchor placement, collision handling and alignment

static PlacementInput placement_in(Rect anchor, V2 size, Side side, AnchoredAlign align) {
  PlacementInput in;
  in.anchor = anchor;
  in.floating = size;
  in.boundary = {0, 0, 800, 600};
  in.side = side;
  in.align = align;
  return in;
}

TEST(ui_overlay_placement_sides_and_aligns) {
  Rect a = {300, 200, 400, 240};  // 100 x 40
  V2 f = {60, 30};
  struct Case {
    Side side;
    AnchoredAlign align;
    V2 pos;
  } cases[] = {
      {SideBottom, AnchoredAlign::Center, {320, 240}}, {SideBottom, AnchoredAlign::Start, {300, 240}},
      {SideBottom, AnchoredAlign::End, {340, 240}},    {SideTop, AnchoredAlign::Center, {320, 170}},
      {SideTop, AnchoredAlign::Start, {300, 170}},     {SideTop, AnchoredAlign::End, {340, 170}},
      {SideRight, AnchoredAlign::Center, {400, 205}},  {SideRight, AnchoredAlign::Start, {400, 200}},
      {SideRight, AnchoredAlign::End, {400, 210}},     {SideLeft, AnchoredAlign::Center, {240, 205}},
      {SideLeft, AnchoredAlign::Start, {240, 200}},    {SideLeft, AnchoredAlign::End, {240, 210}},
  };
  for (const Case& c : cases) {
    Placement p = overlay::compute_placement(placement_in(a, f, c.side, c.align));
    EXPECTF(p.pos == c.pos && p.side == c.side && p.align == c.align, "%s %s: (%g, %g)", overlay::side_name(c.side).ptr,
            overlay::align_name(c.align).ptr, (f64)p.pos.x, (f64)p.pos.y);
  }
}

TEST(ui_overlay_placement_offsets) {
  Rect a = {300, 200, 400, 240};
  V2 f = {60, 30};
  PlacementInput in = placement_in(a, f, SideBottom, AnchoredAlign::Start);
  in.side_offset = 4;
  in.align_offset = 10;
  EXPECT_EQ(overlay::compute_placement(in).pos, (V2{310, 244}));  // away from the side, along from the start
  in.align = AnchoredAlign::End;
  EXPECT_EQ(overlay::compute_placement(in).pos, (V2{330, 244}));  // from the end: back toward the start
  in.align = AnchoredAlign::Center;
  EXPECT_EQ(overlay::compute_placement(in).pos, (V2{320, 244}));  // the reference: no align offset when centered
  in.side = SideTop;
  EXPECT_EQ(overlay::compute_placement(in).pos, (V2{320, 166}));
  in.side = SideLeft;
  in.align = AnchoredAlign::Start;
  EXPECT_EQ(overlay::compute_placement(in).pos, (V2{236, 210}));
}

TEST(ui_overlay_placement_flips_and_shifts_at_the_edges) {
  V2 f = {200, 100};
  // Too close to the bottom: flips to the top.
  PlacementInput in = placement_in({300, 520, 400, 560}, f, SideBottom, AnchoredAlign::Center);
  in.side_offset = 8;
  Placement p = overlay::compute_placement(in);
  EXPECT_EQ(p.side, SideTop);
  EXPECT_EQ(p.pos, (V2{250, 412}));
  // Room on neither side: the least total overflow wins (8 px below, 48 above).
  in.anchor = {300, 260, 400, 300};
  in.floating = {200, 300};
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.side, SideBottom);
  EXPECT_EQ(p.pos.y, 308);
  // Near the right edge: shifted left to stay in view (minus the padding).
  in = placement_in({700, 100, 780, 140}, f, SideBottom, AnchoredAlign::Center);
  in.padding = 10;
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.side, SideBottom);
  EXPECT_EQ(p.pos, (V2{590, 140}));  // 800 - 10 - 200
  // Aligned to the start: shift (before flip, as in the reference) keeps it in view, so it does not flip.
  in = placement_in({700, 100, 780, 140}, f, SideBottom, AnchoredAlign::Start);
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.pos, (V2{600, 140}));
  EXPECT_EQ(p.align, AnchoredAlign::Start);
  // Without collision avoidance it stays where it was asked to be.
  in.avoid_collisions = false;
  EXPECT_EQ(overlay::compute_placement(in).pos, (V2{700, 140}));
  in = placement_in({300, 520, 400, 560}, f, SideBottom, AnchoredAlign::Center);
  in.avoid_collisions = false;
  EXPECT_EQ(overlay::compute_placement(in).side, SideBottom);
}

TEST(ui_overlay_placement_flip_tries_the_other_alignment) {
  // bottom-start overflows at the bottom: anchor-positioning tries bottom-end, then top-start (fits).
  PlacementInput in = placement_in({300, 520, 400, 560}, {200, 100}, SideBottom, AnchoredAlign::Start);
  Placement p = overlay::compute_placement(in);
  EXPECT_EQ(p.side, SideTop);
  EXPECT_EQ(p.align, AnchoredAlign::Start);
  EXPECT_EQ(p.pos, (V2{300, 420}));
  // A wide content left of an anchor near the left edge flips to the right.
  in = placement_in({20, 200, 60, 240}, {200, 100}, SideLeft, AnchoredAlign::Center);
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.side, SideRight);
  EXPECT_EQ(p.pos.x, 60);
}

TEST(ui_overlay_placement_sticky_partial_and_always) {
  V2 f = {200, 100};
  // The anchor mostly scrolled out at the left: partial sticky keeps the content attached to it.
  PlacementInput in = placement_in({-150, 100, 20, 140}, f, SideBottom, AnchoredAlign::Center);
  Placement p = overlay::compute_placement(in);
  EXPECT_EQ(p.pos.x, 0);  // shifted into view (the anchor still overlaps that far)
  in.anchor = {-300, 100, -250, 140};  // entirely out: the content does not leave it
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.pos.x, -250);  // limitShift: at most to the anchor's far edge
  in.sticky_always = true;
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.pos.x, 0);  // always in view
}

TEST(ui_overlay_placement_available_size) {
  V2 f = {200, 100};
  PlacementInput in = placement_in({300, 200, 400, 240}, f, SideBottom, AnchoredAlign::Center);
  in.padding = 8;
  in.side_offset = 4;
  Placement p = overlay::compute_placement(in);
  EXPECT_EQ(p.available_height, 600 - 244 - 8);  // from the content's top to the boundary minus padding
  EXPECT_EQ(p.available_width, 800 - 16);        // shifting lets it use the boundary's width
  in.side = SideTop;
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.side, SideTop);
  EXPECT_EQ(p.available_height, 196 - 8);  // above: from the boundary's top to the content's bottom
  in.side = SideRight;
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.available_width, 800 - 404 - 8);
  EXPECT_EQ(p.available_height, 600 - 16);
}

TEST(ui_overlay_placement_arrow_and_transform_origin) {
  V2 f = {200, 100};
  PlacementInput in = placement_in({300, 200, 400, 240}, f, SideBottom, AnchoredAlign::Center);
  // Without an arrow: the origin is the aligned edge on the anchor's side.
  Placement p = overlay::compute_placement(in);
  EXPECT(p.arrow_hidden);
  EXPECT(p.origin_x_pct && !p.origin_y_pct);
  EXPECT_EQ(p.origin_x, 50);
  EXPECT_EQ(p.origin_y, 0);
  in.align = AnchoredAlign::Start;
  EXPECT_EQ(overlay::compute_placement(in).origin_x, 0);
  in.align = AnchoredAlign::End;
  EXPECT_EQ(overlay::compute_placement(in).origin_x, 100);
  in.side = SideTop;
  in.align = AnchoredAlign::Center;
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.origin_y, 100);  // the bottom edge
  // An arrow 10 x 5: the content moves away by its height, the arrow centers on the anchor, the
  // origin is its tip.
  in.side = SideBottom;
  in.arrow = true;
  in.arrow_size = {10, 5};
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.pos, (V2{250, 245}));
  EXPECT(!p.arrow_hidden);
  EXPECT_EQ(p.arrow_offset, 95);  // 350 - 250 - 5
  EXPECT(!p.origin_x_pct);
  EXPECT_EQ(p.origin_x, 100);
  EXPECT_EQ(p.origin_y, -5);
  // Shifted at the right edge, the arrow still points at the anchor.
  in.anchor = {740, 200, 780, 240};
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.pos.x, 600);
  EXPECT_EQ(p.arrow_offset, 155);  // 760 - 600 - 5
  EXPECT(!p.arrow_hidden);
  // The anchor past the content's end (minus the arrow padding): the arrow clamps and hides.
  in.arrow_padding = 20;
  in.anchor = {796, 200, 800, 240};
  in.sticky_always = true;
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.arrow_offset, 200 - 10 - 20);
  EXPECT(p.arrow_hidden);
  EXPECT(p.origin_x_pct);
  // Left and right: the arrow runs along y.
  in = placement_in({300, 200, 400, 240}, f, SideRight, AnchoredAlign::Center);
  in.arrow = true;
  in.arrow_size = {10, 5};
  p = overlay::compute_placement(in);
  EXPECT_EQ(p.pos, (V2{405, 170}));
  EXPECT_EQ(p.arrow_offset, 47.5f);  // 220 - 170 - 2.5
  EXPECT_EQ(p.origin_x, -5);
  EXPECT_EQ(p.origin_y, 50);
}

TEST(ui_overlay_placement_hide_when_detached_and_rounding) {
  V2 f = {200, 100};
  PlacementInput in = placement_in({300, 200, 400, 240}, f, SideBottom, AnchoredAlign::Center);
  in.hide_when_detached = true;
  in.anchor_clip = {0, 300, 800, 500};  // a scroll container below the anchor: it scrolled out
  EXPECT(overlay::compute_placement(in).anchor_hidden);
  in.anchor_clip = {0, 230, 800, 500};  // partly visible
  EXPECT(!overlay::compute_placement(in).anchor_hidden);
  in.hide_when_detached = false;
  in.anchor_clip = {0, 300, 800, 500};
  EXPECT(!overlay::compute_placement(in).anchor_hidden);
  // Positions round to device pixels.
  in = placement_in({300.3f, 200.2f, 400.6f, 240.1f}, f, SideBottom, AnchoredAlign::Center);
  in.dpr = 2;
  Placement p = overlay::compute_placement(in);
  EXPECT_EQ(p.pos, (V2{250.5f, 240}));
}

// ---------------------------------------------------------------------------------------------
// A popover on the pipeline

constexpr Str kTestPopover = "z-50 w-40 h-20 origin-(--ui-popover-content-transform-origin) rounded-md border bg-popover p-4";

struct PopoverProps {
  Str label = "Open";
  Str trigger = "absolute top-[100px] left-[100px] h-10 w-24";  // 96 x 40 at (100, 100)
  Str content = kTestPopover;
  Side side = SideBottom;
  AnchoredAlign align = AnchoredAlign::Center;
  f32 side_offset = 4;
  bool modal = false;
  bool arrow = false;
  Str arrow_classes;      // empty: the default triangle
  f32 arrow_padding = 0;
  bool hide_when_detached = false;
  bool initially_open = false;
  bool scope = true;   // a focus scope: looping as in the reference Popover's, trapped when modal
  bool guards = false; // a scope that neither loops nor traps, with the focus guards of portalled content
  Str name = "popover";
};

static u32 g_popover_renders = 0;

// A reference popover built from the primitives, like wave 3's will be.
Node* Popover(const PopoverProps& p) {
  g_popover_renders++;
  StateHandle<bool> open = use_state(p.initially_open);
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  Ref<Element*> content = use_ref<Element*>(nullptr);
  overlay::Layer* layer = overlay::use_dismissable_layer(content,
      {.open = open.get(),
       .modal = p.modal,
       // Pressing or focusing the trigger is not outside (the reference PopoverContentNonModal): it toggles.
       .on_interact_outside = [trigger](Event& e) {
         if (e.target && trigger.get() && within(trigger.get(), e.target)) e.prevent_default();
       },
       .on_dismiss = [open] { open.set(false); }});
  overlay::use_focus_scope(content,
                           {.active = open.get() && p.scope,
                            .trapped = p.modal,
                            .loop = !p.guards,
                            .anchor = p.guards ? trigger : Ref<Element*>()});
  Node* arrow = p.arrow ? overlay::AnchoredArrow({.classes = p.arrow_classes}) : nullptr;
  Node* body = div(p.content, children(), arrow)
                   ->ref(content)
                   ->tab_index(-1)
                   ->role("dialog")
                   ->aria("label", p.label)
                   ->data("state", overlay::data_state(open.get()));
  return fragment(
      el(Tag::Button, p.trigger, p.label)->ref(trigger)->on_click([open] { open.set(!open.get()); }),
      open.get() ? overlay::Portal({},
                                   overlay::layer_scope(layer,
                                                        overlay::AnchoredContent({.anchor = trigger,
                                                                                  .side = p.side,
                                                                                  .align = p.align,
                                                                                  .side_offset = p.side_offset,
                                                                                  .hide_when_detached = p.hide_when_detached,
                                                                                  .arrow_padding = p.arrow_padding,
                                                                                  .name = p.name},
                                                                                 body)))
                 : nullptr);
}

static PopoverProps g_page_popover;

Node* PopoverPage() {
  return div("relative h-[768px] w-full", component(Popover, g_page_popover, el(Tag::Button, "h-8 w-20", "Inside")));
}

TEST(ui_overlay_popover_opens_below_its_trigger) {
  Screen s;
  route(s);
  g_page_popover = {};
  s.mount(PopoverPage);
  Element* trigger = s.get_by_role(Role::Button, "Open");
  EXPECT_EQ(s.box(trigger), (Rect{100, 100, 196, 140}));
  EXPECT(!s.query_by_role(Role::Dialog));
  s.click(trigger);
  Element* content = s.get_by_role(Role::Dialog, "Open");
  REQUIRE(content);
  // In the top layer: a portal container under the overlay root, a layer, the wrapper.
  Element* wrapper = content->parent;
  EXPECT(find_attr(wrapper, "data-ui-anchored-content-wrapper"));
  EXPECT(wrapper->parent && find_attr(wrapper->parent, "data-overlay-layer"));
  EXPECT(within(s.ui.overlay_root(), content));
  EXPECT_EQ(wrapper->style->layout.position, Position::Fixed);
  // Below the trigger, centered, 4 px away (w-40 h-20: 160 x 80).
  EXPECT_EQ(s.box(content), (Rect{68, 144, 228, 224}));
  EXPECT_EQ(attr_of(content, "data-side"), "bottom");
  EXPECT_EQ(attr_of(content, "data-align"), "center");
  // The content reads its transform origin: the wrapper publishes it (50% of the top edge), and
  // only it (nothing reads the sizes).
  EXPECT_EQ(attr_of(wrapper, "--ui-popover-content-transform-origin"), "50% 0px");
  EXPECT_EQ(attr_of(wrapper, "--ui-anchored-transform-origin"), "50% 0px");
  EXPECT_EQ(attr_of(wrapper, "--ui-popover-content-available-height"), "(none)");
  EXPECT(content->style->transform.origin_x == len_pct(50));
  EXPECT(content->style->transform.origin_y == len_px(0));
  // The focus scope focused the first tabbable inside.
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Inside"));
  // Escape closes it and the focus returns to the trigger.
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == trigger);
}

TEST(ui_overlay_popover_flips_at_the_viewport_bottom) {
  Screen s;
  route(s);
  g_page_popover = {.trigger = "absolute top-[700px] left-[100px] h-10 w-24"};
  s.mount(PopoverPage);
  s.click(s.get_by_role(Role::Button, "Open"));
  Element* content = s.get_by_role(Role::Dialog, "Open");
  REQUIRE(content);
  EXPECT_EQ(attr_of(content, "data-side"), "top");
  EXPECT_EQ(s.box(content), (Rect{68, 616, 228, 696}));  // above: 700 - 4 - 80
  EXPECT_EQ(attr_of(content->parent, "--ui-popover-content-transform-origin"), "50% 80px");
  // The viewport grows: room below again, it flips back.
  s.resize({1024, 1000});
  EXPECT_EQ(attr_of(content, "data-side"), "bottom");
  EXPECT_EQ(s.box(content).y0, 744);
}

// ---------------------------------------------------------------------------------------------
// Dismissal ordering with nested layers

static PopoverProps g_outer, g_inner;

Node* NestedPage() {
  return div("relative h-[768px] w-full", el(Tag::Button, "absolute top-[600px] left-[600px] h-8 w-20", "Page"),
                component(Popover, g_outer, component(Popover, g_inner, el(Tag::Button, "h-6 w-16", "Deep"))));
}

TEST(ui_overlay_nested_layers_dismiss_in_order) {
  Screen s;
  route(s);
  g_outer = {.label = "Outer"};
  g_inner = {.label = "Inner", .trigger = "h-8 w-20"};
  s.mount(NestedPage);
  s.click(s.get_by_role(Role::Button, "Outer"));
  Element* outer = s.get_by_role(Role::Dialog, "Outer");
  REQUIRE(outer);
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Inner"));  // the first tabbable inside
  s.click(s.get_by_role(Role::Button, "Inner"));
  Element* inner = s.get_by_role(Role::Dialog, "Inner");
  REQUIRE(inner);
  // Opened later: its layer is after the outer one in the top layer.
  Element* layers = s.ui.overlay_root();
  EXPECT(within(layers->first, outer) && within(layers->last, inner));
  // A press inside the child layer is inside its parent too: nothing closes.
  s.click(s.get_by_role(Role::Button, "Deep"));
  EXPECT(s.query_by_role(Role::Dialog, "Outer") && s.query_by_role(Role::Dialog, "Inner"));
  // A press in the parent, outside the child: only the child closes.
  Rect ob = s.box(outer), ib = s.box(inner);
  V2 in_outer = {ob.x1 - 4, ob.y0 + 4};
  EXPECT(!ib.contains(in_outer));
  s.click_at(in_outer);
  EXPECT(s.query_by_role(Role::Dialog, "Outer"));
  EXPECT(!s.query_by_role(Role::Dialog, "Inner"));
  // Escape closes the topmost layer only.
  s.click(s.get_by_role(Role::Button, "Inner"));
  EXPECT(s.query_by_role(Role::Dialog, "Inner"));
  s.key(Key::Escape);
  EXPECT(s.query_by_role(Role::Dialog, "Outer"));
  EXPECT(!s.query_by_role(Role::Dialog, "Inner"));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Inner"));  // returned to the child's trigger
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog, "Outer"));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Outer"));
  // A press outside both closes both.
  s.click(s.get_by_role(Role::Button, "Outer"));
  s.click(s.get_by_role(Role::Button, "Inner"));
  s.click(s.get_by_role(Role::Button, "Page"));
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Page"));  // the press moved it there: not returned
}

// An input that takes the focus as it mounts, from a layout effect: those run children first, so
// in a layer opened from another one it does before its own layer registers.
static bool g_auto_focus_in_effect = true;

Node* AutoFocusInput() {
  Ref<Element*> input = use_ref<Element*>(nullptr);
  Document* doc = document();
  if (g_auto_focus_in_effect) {
    use_layout_effect([doc, input] {
      if (Element* el = input.get()) focus(doc, el, false);
    });
  } else {
    use_effect([doc, input] {  // after the commit: every layer registered
      if (Element* el = input.get()) focus(doc, el, false);
    });
  }
  return el(Tag::Input, "h-8 w-32")->ref(input)->aria("label", "Auto");
}

Node* AutoFocusPage() {
  return div("relative h-[768px] w-full", el(Tag::Button, "absolute top-[600px] left-[600px] h-8 w-20", "Page"),
                component(Popover, g_outer, component(Popover, g_inner, component(AutoFocusInput))));
}

TEST(ui_overlay_focus_into_a_child_layer_as_it_mounts_keeps_the_parent_open) {
  for (u32 variant = 0; variant < 3; variant++) {
    Screen s;
    route(s);
    // 0: from a layout effect; 1: after the commit; 2: from a layout effect under a modal parent
    // with a trapped focus scope (which must not pull the focus back).
    g_auto_focus_in_effect = variant != 1;
    g_outer = {.label = "Outer", .modal = variant == 2, .scope = variant == 2};
    g_inner = {.label = "Inner", .trigger = "h-8 w-20", .scope = false};
    s.mount(AutoFocusPage);
    s.click(s.get_by_role(Role::Button, "Outer"));
    REQUIRE(s.query_by_role(Role::Dialog, "Outer"));
    s.click(s.get_by_role(Role::Button, "Inner"));
    EXPECTF(s.query_by_role(Role::Dialog, "Outer") != nullptr, "variant %u: the outer layer closed", variant);
    EXPECTF(s.query_by_role(Role::Dialog, "Inner") != nullptr, "variant %u: the inner layer closed", variant);
    Element* input = s.query_by_label_text("Auto");
    EXPECTF(input && s.doc.focus == input, "variant %u: the focus is not on the input", variant);
    // A press in the child is inside the parent too, a press outside both closes both.
    s.click(input);
    EXPECTF(s.query_by_role(Role::Dialog, "Outer") && s.query_by_role(Role::Dialog, "Inner"), "variant %u", variant);
    if (variant == 2) continue;  // (modal: the page is inert)
    s.click(s.get_by_role(Role::Button, "Page"));
    EXPECTF(!s.query_by_role(Role::Dialog), "variant %u", variant);
  }
  g_auto_focus_in_effect = true;
}

// A child layer closed but still mounted (animating out, so unregistered): the focus moving into it
// is not outside its parent either.
Node* FadingChild() {
  Ref<Element*> content = use_ref<Element*>(nullptr);
  overlay::Layer* layer = overlay::use_dismissable_layer(content, {.open = false});
  return overlay::Portal({.open = false},
                         overlay::layer_scope(layer,
                                              div("fixed top-[500px] left-[500px] h-20 w-40", el(Tag::Button, "size-full", "Fading"))
                                                  ->ref(content)));
}

Node* FadingPage() {
  return div("relative h-[768px] w-full", el(Tag::Button, "absolute top-[600px] left-[600px] h-8 w-20", "Page"),
                component(Popover, g_outer, component(FadingChild)));
}

TEST(ui_overlay_focus_into_a_closing_child_layer_keeps_the_parent_open) {
  Screen s;
  route(s);
  g_outer = {.label = "Outer", .scope = false};
  s.mount(FadingPage);
  s.click(s.get_by_role(Role::Button, "Outer"));
  REQUIRE(s.query_by_role(Role::Dialog, "Outer"));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 1);  // the child is closed
  s.focus(s.get_by_role(Role::Button, "Fading"));
  EXPECT(s.query_by_role(Role::Dialog, "Outer"));
  s.focus(s.get_by_role(Role::Button, "Page"));
  EXPECT(!s.query_by_role(Role::Dialog, "Outer"));
}

static u32 g_escapes = 0, g_outside = 0, g_dismissals = 0;
static bool g_keep_open = false;
static StateHandle<bool> g_guarded_open;

Node* GuardedPage() {
  StateHandle<bool> open = g_guarded_open = use_state(true);
  Ref<Element*> content = use_ref<Element*>(nullptr);
  Ref<Element*> toasts = use_ref<Element*>(nullptr);
  overlay::Layer* layer = overlay::use_dismissable_layer(content,
                                                         {.open = open.get(),
                                                          .on_escape_key_down = [](Event& e) {
                                                            g_escapes++;
                                                            if (g_keep_open) e.prevent_default();
                                                          },
                                                          .on_pointer_down_outside = [](Event&) { g_outside++; },
                                                          .on_interact_outside = [](Event& e) {
                                                            if (g_keep_open) e.prevent_default();
                                                          },
                                                          .on_dismiss = [open] {
                                                            g_dismissals++;
                                                            open.set(false);
                                                          }});
  overlay::use_dismissable_branch(toasts);
  return div(
      "relative h-[768px] w-full", el(Tag::Button, "absolute top-[600px] left-[600px] h-8 w-20", "Page"),
      overlay::Portal({.tier = 1}, div("fixed bottom-4 right-4 w-40 h-10", el(Tag::Button, "size-full", "Toast"))->ref(toasts)),
      open.get() ? overlay::Portal({}, overlay::layer_scope(layer,
                                                               div("fixed top-10 left-10 w-40 h-20", "Guarded")
                                                                   ->ref(content)
                                                                   ->role("dialog")
                                                                   ->aria("label", "Guarded")))
                 : nullptr);
}

TEST(ui_overlay_dismissal_can_be_prevented) {
  Screen s;
  route(s);
  g_escapes = g_outside = g_dismissals = 0;
  g_keep_open = true;
  s.mount(GuardedPage);
  REQUIRE(s.query_by_role(Role::Dialog, "Guarded"));
  s.key(Key::Escape);
  s.click(s.get_by_role(Role::Button, "Page"));
  EXPECT_EQ(g_escapes, 1);
  EXPECT_EQ(g_outside, 1);
  EXPECT_EQ(g_dismissals, 0);
  EXPECT(s.query_by_role(Role::Dialog, "Guarded"));
  // A branch (the toast viewport) is inside every layer: no outside press.
  s.click(s.get_by_role(Role::Button, "Toast"));
  EXPECT_EQ(g_outside, 1);
  g_keep_open = false;
  s.click(s.get_by_role(Role::Button, "Toast"));
  EXPECT(s.query_by_role(Role::Dialog, "Guarded"));
  s.click(s.get_by_role(Role::Button, "Page"));  // dismissed once, though the focus also moved out
  EXPECT_EQ(g_dismissals, 1);
  EXPECT(!s.query_by_role(Role::Dialog, "Guarded"));
  g_guarded_open.set(true);
  s.act();
  s.key(Key::Escape);
  EXPECT_EQ(g_dismissals, 2);
  EXPECT(!s.query_by_role(Role::Dialog, "Guarded"));
}

// ---------------------------------------------------------------------------------------------
// Modal layers: inert content below, focus trap, scroll lock

static u32 g_page_clicks = 0;
static bool g_dialog_backdrop = true;
static bool g_dialog_guarded = false;  // presses outside do not dismiss (AlertDialog)
static u32 g_page_scroller_rows = 40;

constexpr Str kTestDialog = "fixed top-[200px] left-[300px] flex h-[200px] w-[300px] flex-col gap-2 rounded-lg border bg-background p-4";

Node* DialogPage() {
  StateHandle<bool> open = use_state(false);
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  return div(
      "relative h-[768px] w-full",
      el(Tag::Button, "absolute top-[20px] left-[20px] h-8 w-28", "Open dialog")->ref(trigger)->on_click([open] { open.set(true); }),
      el(Tag::Button, "absolute top-[100px] left-[20px] h-8 w-24 hover:bg-accent", "Page A")->on_click([] { g_page_clicks++; }),
      el(Tag::Button, "absolute top-[140px] left-[20px] h-8 w-24", "Page B")->on_click([] { g_page_clicks++; }),
      div("absolute top-[200px] left-[700px] h-[200px] w-[200px] overflow-auto",
             repeat(g_page_scroller_rows, [&](u32 i) { return div("h-8", fmt("Row %u", i))->key(i); }))
          ->test_id("page-scroller"),
      !open.get() ? nullptr : overlay::Modal({.open = open.get(),
            .backdrop = g_dialog_backdrop ? Str("fixed inset-0 z-50 bg-black/50") : Str(),
            .layer = {.on_pointer_down_outside = g_dialog_guarded ? Fn<void(Event&)>([](Event& e) { e.prevent_default(); })
                                                                  : Fn<void(Event&)>(),
                      .on_dismiss = [open] { open.set(false); }}},
           div(kTestDialog, el(Tag::Button, "h-8", "First"), el(Tag::Button, "h-8", "Middle"),
                               div("h-12 overflow-auto", repeat(10, [&](u32 i) { return div("h-6", fmt("Line %u", i))->key(i); }))
                                   ->test_id("dialog-scroller"),
                               el(Tag::Button, "h-8", "Last"))
                            ->role("dialog")
                            ->aria("label", "Settings")));
}

TEST(ui_overlay_modal_traps_focus_and_returns_it) {
  Screen s;
  route(s);
  g_dialog_backdrop = true;
  g_dialog_guarded = false;
  s.mount(DialogPage);
  Element* trigger = s.get_by_role(Role::Button, "Open dialog");
  s.click(trigger);
  REQUIRE(s.query_by_role(Role::Dialog, "Settings"));
  Element* first = s.get_by_role(Role::Button, "First");
  Element* middle = s.get_by_role(Role::Button, "Middle");
  Element* last = s.get_by_role(Role::Button, "Last");
  EXPECT(s.doc.focus == first);  // the initial focus: the first tabbable
  EXPECT(s.doc.modal != nullptr);
  // Tab cycles inside (the page's buttons are inert, not in the tab order).
  s.tab();
  EXPECT(s.doc.focus == middle);
  s.tab();
  EXPECT(s.doc.focus == last);
  s.tab();
  EXPECT(s.doc.focus == first);
  s.tab(true);
  EXPECT(s.doc.focus == last);
  for (u32 i = 0; i < 7; i++) {
    s.tab(i % 3 == 0);
    EXPECT(within(s.get_by_role(Role::Dialog, "Settings"), s.doc.focus));
  }
  // Focus from code cannot reach inert content.
  s.focus(s.get_by_role(Role::Button, "Page A"));
  EXPECT(within(s.get_by_role(Role::Dialog, "Settings"), s.doc.focus));
  // Escape closes it: the page is interactive again and the focus is back on the trigger.
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.modal == nullptr);
  EXPECT(s.doc.focus == trigger);
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Page A"));
}

TEST(ui_overlay_modal_makes_the_page_inert) {
  Screen s;
  route(s);
  g_page_clicks = 0;
  g_dialog_backdrop = false;  // nothing covers the page: inertness alone keeps it out of reach
  g_dialog_guarded = true;    // and presses outside do not close the dialog (AlertDialog)
  s.mount(DialogPage);
  Element* page_a = s.get_by_role(Role::Button, "Page A");
  Rect pa = s.box(page_a);
  V2 on_a = {(pa.x0 + pa.x1) / 2, (pa.y0 + pa.y1) / 2};
  s.click_at(on_a);
  EXPECT_EQ(g_page_clicks, 1);  // interactive while no modal is open
  s.click(s.get_by_role(Role::Button, "Open dialog"));
  Element* first = s.get_by_role(Role::Button, "First");
  EXPECT(s.doc.focus == first);
  // Presses and hovers on the page reach nothing: no click, no hover, and the focus stays inside.
  s.click_at(on_a);
  EXPECT_EQ(g_page_clicks, 1);
  EXPECT(!(page_a->state & StateHover));
  EXPECT(page_a->style->background.a == 0);  // hover:bg-accent does not apply
  EXPECT(s.doc.focus == first);
  EXPECT(s.query_by_role(Role::Dialog, "Settings"));
  EXPECT(is_inert(&s.doc, page_a));
  EXPECT(!is_inert(&s.doc, first));
  // The scroll lock: the wheel over the page's scroll container does nothing, inside the dialog it
  // scrolls.
  Element* page_scroller = s.get_by_test_id("page-scroller");
  Element* dialog_scroller = s.get_by_test_id("dialog-scroller");
  s.wheel(page_scroller, {0, -3});
  EXPECT_EQ(page_scroller->scroll().y, 0);
  s.wheel(dialog_scroller, {0, -1});
  EXPECT(dialog_scroller->scroll().y > 0);
  // A press on the inert page is outside the dialog: without the guard it closes, and the press
  // clicks nothing (it hit nothing).
  g_dialog_guarded = false;
  s.key(Key::Escape);
  s.click(s.get_by_role(Role::Button, "Open dialog"));
  REQUIRE(s.query_by_role(Role::Dialog, "Settings"));
  s.click_at(on_a);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT_EQ(g_page_clicks, 1);
}

TEST(ui_overlay_modal_backdrop_press_dismisses_or_keeps_the_focus) {
  Screen s;
  route(s);
  g_page_clicks = 0;
  g_dialog_backdrop = true;
  g_dialog_guarded = false;
  s.mount(DialogPage);
  Element* trigger = s.get_by_role(Role::Button, "Open dialog");
  s.click(trigger);
  REQUIRE(s.query_by_role(Role::Dialog, "Settings"));
  // The backdrop (the component's DialogOverlay) covers the page under the dialog box.
  Rect pa = s.box(s.get_by_role(Role::Button, "Page A"));
  V2 on_a = {(pa.x0 + pa.x1) / 2, (pa.y0 + pa.y1) / 2};
  Element* backdrop = hit_test(&s.doc, on_a).el;
  EXPECT_EQ(attr_of(backdrop, "data-slot"), "overlay");
  EXPECT_EQ(attr_of(backdrop, "data-state"), "open");
  EXPECT_EQ(attr_of(s.get_by_role(Role::Dialog, "Settings"), "data-state"), "open");
  EXPECT(within(s.ui.overlay_root(), backdrop));
  // A press on it closes the dialog and clicks nothing below; the focus returns to the trigger.
  s.click_at(on_a);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT_EQ(g_page_clicks, 0);
  EXPECT(s.doc.focus == trigger);
  // An alert dialog (presses outside prevented): a backdrop press keeps the focus where it was.
  g_dialog_guarded = true;
  s.click(trigger);
  s.tab();
  Element* middle = s.get_by_role(Role::Button, "Middle");
  EXPECT(s.doc.focus == middle);
  s.click_at(on_a);
  EXPECT(s.query_by_role(Role::Dialog, "Settings"));
  EXPECT(s.doc.focus == middle);
}

Node* DialogPopoverPage() {
  StateHandle<bool> open = use_state(true);
  return div(
      "relative h-[768px] w-full", el(Tag::Button, "absolute top-[20px] left-[20px] h-8 w-28", "Page"),
      open.get() ? overlay::Modal({.backdrop = "fixed inset-0 bg-black/50", .layer = {.on_dismiss = [open] { open.set(false); }}},
                                  div(kTestDialog, component(Popover, PopoverProps{.label = "Options", .trigger = "h-8 w-24"},
                                                           el(Tag::Button, "h-8 w-20", "Choice")))
                                      ->role("dialog")
                                      ->aria("label", "Settings"))
                 : nullptr);
}

TEST(ui_overlay_escape_closes_a_popover_inside_a_dialog_first) {
  Screen s;
  route(s);
  s.mount(DialogPopoverPage);
  Element* options = s.get_by_role(Role::Button, "Options");
  EXPECT(s.doc.focus == options);  // the dialog's first tabbable
  s.click(options);
  Element* popover = s.get_by_role(Role::Dialog, "Options");
  REQUIRE(popover);
  Element* modal = s.doc.modal;
  REQUIRE(modal);
  // Opened from the dialog, the popover is a layer above the modal one: interactive.
  EXPECT(!is_inert(&s.doc, popover));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Choice"));
  s.click(s.get_by_role(Role::Button, "Choice"));
  EXPECT(s.query_by_role(Role::Dialog, "Options"));
  // Escape closes the popover only; the dialog stays modal and the focus is back on its trigger.
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog, "Options"));
  EXPECT(s.query_by_role(Role::Dialog, "Settings"));
  EXPECT(s.doc.modal == modal);
  EXPECT(s.doc.focus == options);
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.modal == nullptr);
}

// A modal layer whose element is replaced (a keyed step of a wizard remounts its portal) or mounts
// after the layer opened: the page behind it stays inert.
struct ModalStepProps {
  Ref<Element*> content;
  u32 step = 0;
};

Node* ModalStep(const ModalStepProps& p) {
  return overlay::Portal({},
                         div("fixed top-[200px] left-[300px] h-[200px] w-[300px]", el(Tag::Button, "h-8 w-24", fmt("Step %u", p.step)))
                             ->ref(p.content)
                             ->role("dialog")
                             ->aria("label", "Wizard"));
}

static StateHandle<u32> g_wizard_step;
static bool g_wizard_late = false;  // the step mounts one pass after the layer opened
static u32 g_wizard_page_clicks = 0;

Node* WizardPage() {
  StateHandle<u32> step = g_wizard_step = use_state(0u);
  StateHandle<bool> mounted = use_state(!g_wizard_late);
  Ref<Element*> content = use_ref<Element*>(nullptr);
  overlay::use_dismissable_layer(content, {.open = true, .modal = true});
  use_layout_effect([mounted] { mounted.set(true); });
  return div("relative h-[768px] w-full",
                el(Tag::Button, "absolute top-[20px] left-[20px] h-8 w-24", "Page")->on_click([] { g_wizard_page_clicks++; }),
                div("absolute top-[100px] left-[20px] h-[100px] w-[200px] overflow-auto", div("h-[400px]"))->test_id("page-scroller"),
                mounted.get() ? component(ModalStep, ModalStepProps{content, step.get()})->key(step.get()) : nullptr);
}

TEST(ui_overlay_modal_boundary_follows_a_replaced_or_late_element) {
  for (u32 variant = 0; variant < 2; variant++) {
    Screen s;
    route(s);
    g_wizard_late = variant == 1;
    g_wizard_page_clicks = 0;
    s.mount(WizardPage);
    Element* page = s.get_by_role(Role::Button, "Page");
    Element* scroller = s.get_by_test_id("page-scroller");
    for (u32 step = 0; step < 3; step++) {
      if (step) {
        g_wizard_step.set(step);
        s.act();
      }
      Element* wizard = s.query_by_role(Role::Dialog, "Wizard");
      REQUIRE(wizard);
      EXPECTF(s.doc.modal && is_inert(&s.doc, page) && !is_inert(&s.doc, wizard), "variant %u step %u: the page is not inert",
              variant, step);
      // Presses, Tab and the wheel do not reach the page.
      Rect pb = s.box(page);
      s.click_at({(pb.x0 + pb.x1) / 2, (pb.y0 + pb.y1) / 2});
      EXPECTF(g_wizard_page_clicks == 0, "variant %u step %u: the page was clicked", variant, step);
      s.tab();
      EXPECTF(within(wizard, s.doc.focus), "variant %u step %u: Tab left the dialog", variant, step);
      s.wheel(scroller, {0, -1});
      EXPECTF(scroller->scroll().y == 0, "variant %u step %u: the page scrolled", variant, step);
    }
  }
  g_wizard_late = false;
}

// ---------------------------------------------------------------------------------------------
// The top layer: opening order, a stacking context per layer, tiers

static StateHandle<bool> g_stack_a, g_stack_b, g_stack_modal;
static u32 g_toast_clicks = 0;

Node* StackPage() {
  StateHandle<bool> a = g_stack_a = use_state(false);
  StateHandle<bool> b = g_stack_b = use_state(false);
  StateHandle<bool> m = g_stack_modal = use_state(false);
  Ref<Element*> modal = use_ref<Element*>(nullptr);
  overlay::use_dismissable_layer(modal, {.open = m.get(), .modal = true});
  return div(
      "relative h-[768px] w-full", el(Tag::Button, "absolute top-[600px] left-[600px] h-8 w-20", "Page"),
      overlay::Portal({.tier = 1, .slot = "toaster"},
                      el(Tag::Button, "fixed top-[100px] left-[100px] h-20 w-40", "Toast")->on_click([] { g_toast_clicks++; })),
      a.get() ? overlay::Portal({}, el(Tag::Button, "fixed top-[120px] left-[120px] z-50 h-20 w-40", "A")) : nullptr,
      b.get() ? overlay::Portal({}, el(Tag::Button, "fixed top-[140px] left-[140px] h-20 w-40", "B")) : nullptr,
      m.get() ? overlay::Portal({}, div("fixed top-[400px] left-[400px] h-20 w-40", el(Tag::Button, "size-full", "M"))->ref(modal))
              : nullptr);
}

TEST(ui_overlay_top_layer_stacks_in_opening_order_and_tiers) {
  Screen s;
  route(s);
  g_toast_clicks = 0;
  s.mount(StackPage);
  g_stack_a.set(true);
  s.act();
  g_stack_b.set(true);
  s.act();
  auto top = [&](V2 p) {  // the button hit (or holding the text node hit)
    Element* h = hit_test(&s.doc, p).el;
    return h && is_text_node(h) ? h->parent : h;
  };
  Element* toast = s.get_by_role(Role::Button, "Toast");
  EXPECT_EQ(attr_of(toast->parent, "data-slot"), "toaster");
  // B opened after A paints above it: each layer is a stacking context, so A's z-50 stays inside A.
  EXPECT(top({270, 190}) == s.get_by_role(Role::Button, "B"));
  // The toast's tier stays above both, though it opened first.
  EXPECT(top({150, 150}) == toast);
  // Opening A again puts it on top.
  g_stack_a.set(false);
  s.act();
  g_stack_a.set(true);
  s.act();
  EXPECT(top({270, 190}) == s.get_by_role(Role::Button, "A"));
  // A modal layer: the page and the layers opened before it are inert; the toast's tier paints above
  // it and stays interactive.
  g_stack_modal.set(true);
  s.act();
  REQUIRE(s.doc.modal);
  EXPECT(is_inert(&s.doc, s.get_by_role(Role::Button, "Page")));
  EXPECT(is_inert(&s.doc, s.get_by_role(Role::Button, "A")));
  EXPECT(is_inert(&s.doc, s.get_by_role(Role::Button, "B")));
  EXPECT(!is_inert(&s.doc, s.get_by_role(Role::Button, "M")));
  EXPECT(!is_inert(&s.doc, toast));
  s.click(toast);
  EXPECT_EQ(g_toast_clicks, 1);
  g_stack_modal.set(false);
  s.act();
  EXPECT(s.doc.modal == nullptr);
  EXPECT(!is_inert(&s.doc, s.get_by_role(Role::Button, "A")));
}

// ---------------------------------------------------------------------------------------------
// Anchored content following its anchor

static PopoverProps g_scroll_popover;

// The trigger in a 300 x 300 scroll container at (100, 100), 100 px down its content.
Node* ScrollPage() {
  return div("relative h-[768px] w-full",
                div("absolute top-[100px] left-[100px] h-[300px] w-[300px] overflow-auto",
                       div("relative h-[1000px]", component(Popover, g_scroll_popover)))
                    ->test_id("scroller"));
}

static void wheel_frame(Screen& s, V2 at, f32 notches) {
  s.rt.input({.kind = platform::EventKind::Wheel, .pos = at, .wheel = {0, notches}});
  s.rt.frame(s.canvas);
}

// What one wheel notch scrolls (wheel_delta: 100 px on Windows and Linux, 40 on macOS).
static f32 notch_px() { return wheel_delta({.kind = platform::EventKind::Wheel, .wheel = {0, -1}}).y; }

TEST(ui_overlay_popover_follows_its_anchor_through_scrolling) {
  Screen s;
  route(s);
  g_scroll_popover = {.trigger = "absolute top-[100px] left-[20px] h-10 w-24"};
  s.mount(ScrollPage);
  Element* trigger = s.get_by_role(Role::Button, "Open");
  EXPECT_EQ(s.box(trigger), (Rect{120, 200, 216, 240}));
  s.click(trigger);
  Element* content = s.get_by_role(Role::Dialog, "Open");
  REQUIRE(content);
  EXPECT_EQ(s.box(content), (Rect{88, 244, 248, 324}));
  // A wheel notch scrolls the container: the content follows in the same frame, paint only.
  V2 at = {380, 380};  // over the scroller, away from the trigger and the content
  s.pointer_move(at);
  u64 placed = overlay::overlay_stats(&s.doc).placements;
  wheel_frame(s, at, -1);
  f32 d = notch_px();
  EXPECT_EQ(s.box(content), (Rect{88, 244 - d, 248, 324 - d}));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).placements - placed, 1);
  EXPECT_EQ(s.rt.stats.render.rendered, 0);
  EXPECT_EQ(s.rt.stats.style.changed, 0);
  EXPECT_EQ(s.rt.stats.layout.runs, 0);
  s.act();
  // A frame that moves nothing near the anchor or the content places nothing.
  placed = overlay::overlay_stats(&s.doc).placements;
  s.hover(s.get_by_role(Role::Button, "Open"));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).placements, placed);
  // Scrolled back, it is back below the trigger.
  wheel_frame(s, at, 1);
  EXPECT_EQ(s.box(content).y0, 244);
  EXPECT_EQ(attr_of(content, "data-side"), "bottom");
}

static StateHandle<bool> g_wide;

Node* GrowPage() {
  StateHandle<bool> wide = g_wide = use_state(false);
  PopoverProps p = {.trigger = wide.get() ? Str("absolute top-[100px] left-[100px] h-10 w-48") : Str("absolute top-[100px] left-[100px] h-10 w-24"),
                    .initially_open = true,
                    .scope = false};
  return div("relative h-[768px] w-full", component(Popover, p));
}

TEST(ui_overlay_popover_follows_layout_changes_and_hides_when_detached) {
  Screen s;
  route(s);
  s.mount(GrowPage);
  Element* content = s.get_by_role(Role::Dialog, "Open");
  REQUIRE(content);
  EXPECT_EQ(s.box(content).x0, 68);  // centered under the 96 px trigger
  g_wide.set(true);
  s.act();
  EXPECT_EQ(s.box(content).x0, 116);  // the trigger grew to 192 px: centered again
  // Scrolled out of its scroll container, the anchor is detached: the content hides.
  Screen d;
  route(d);
  g_scroll_popover = {.trigger = "absolute top-[100px] left-[20px] h-10 w-24", .hide_when_detached = true};
  d.mount(ScrollPage);
  d.click(d.get_by_role(Role::Button, "Open"));
  Element* c = d.get_by_role(Role::Dialog, "Open");
  REQUIRE(c);
  Element* wrapper = c->parent;
  EXPECT(!find_attr(wrapper, "data-detached"));
  Element* scroller = d.get_by_test_id("scroller");
  scroll_to(scroller, {0, 300});  // the trigger is above the scrollport
  d.act();
  EXPECT(find_attr(wrapper, "data-detached"));
  EXPECT_EQ(c->style->visibility, Visibility::Hidden);
  EXPECT_EQ(wrapper->style->pointer_events, PointerEvents::None);
  scroll_to(scroller, {0, 0});
  d.act();
  EXPECT(!find_attr(wrapper, "data-detached"));
  EXPECT_EQ(c->style->visibility, Visibility::Visible);
}

TEST(ui_overlay_arrow_points_at_the_anchor) {
  Screen s;
  route(s);
  // the component's tooltip: content above, its arrow a 10 x 10 square turned 45 degrees.
  g_page_popover = {.trigger = "absolute top-[300px] left-[400px] h-10 w-24",
                    .content = "z-50 w-40 h-10 bg-foreground",
                    .side = SideTop,
                    .side_offset = 0,
                    .arrow = true,
                    .arrow_classes = "z-50 size-2.5 translate-y-[calc(-50%_-_2px)] rotate-45 rounded-[2px] bg-foreground",
                    .scope = false,
                    .name = "tooltip"};
  s.mount(PopoverPage);
  s.click(s.get_by_role(Role::Button, "Open"));
  Element* content = s.get_by_role(Role::Dialog, "Open");
  REQUIRE(content);
  // The arrow's height moves the content away: 300 - 10 - 40.
  EXPECT_EQ(s.box(content), (Rect{368, 250, 528, 290}));
  Element* span = content->last;
  REQUIRE(span && span->tag == Tag::Span);
  EXPECT_EQ(attr_of(span, "data-side"), "top");
  EXPECT(!find_attr(span, "data-hidden"));
  EXPECT_EQ(s.box(span), (Rect{443, 290, 453, 300}));  // on the bottom edge, centered on the trigger
  // The transform origin is the arrow's tip.
  EXPECT_EQ(attr_of(content->parent, "--ui-tooltip-content-transform-origin"), "(none)");  // not read
  // At the viewport's edge the content shifts and the arrow follows the anchor; with arrow padding
  // it cannot reach it and hides (the reference shouldHideArrow).
  Screen e;
  route(e);
  g_page_popover.trigger = "absolute top-[300px] left-[1010px] h-10 w-2.5";
  e.mount(PopoverPage);
  e.click(e.get_by_role(Role::Button, "Open"));
  content = e.get_by_role(Role::Dialog, "Open");
  REQUIRE(content);
  EXPECT_EQ(e.box(content).x0, 864);  // shifted left to stay in view
  span = content->last;
  EXPECT_EQ(e.box(span).x0, 1010);  // 864 + 146: under the trigger's center
  EXPECT(!find_attr(span, "data-hidden"));
  Screen f;
  route(f);
  g_page_popover.arrow_padding = 20;
  f.mount(PopoverPage);
  f.click(f.get_by_role(Role::Button, "Open"));
  span = f.get_by_role(Role::Dialog, "Open")->last;
  EXPECT(find_attr(span, "data-hidden"));
  EXPECT_EQ(span->style->visibility, Visibility::Hidden);
}

TEST(ui_overlay_size_variables_follow_the_trigger_and_the_viewport) {
  Screen s;
  route(s);
  // the component's SelectContent (anchored position) reads the trigger's width and the available height.
  g_page_popover = {.content = "w-(--ui-select-trigger-width) max-h-(--ui-select-content-available-height) overflow-y-auto",
                    .scope = false,
                    .name = "select"};
  s.mount(PopoverPage);
  s.click(s.get_by_role(Role::Button, "Open"));
  Element* content = s.get_by_role(Role::Dialog, "Open");
  REQUIRE(content);
  Element* wrapper = content->parent;
  // Its child is "Inside" (h-8): tall content would be capped at the room below the trigger.
  EXPECT_EQ(attr_of(wrapper, "--ui-select-trigger-width"), "96px");
  EXPECT_EQ(attr_of(wrapper, "--ui-anchored-anchor-width"), "96px");
  EXPECT_EQ(attr_of(wrapper, "--ui-select-content-available-height"), "624px");  // 768 - 144
  EXPECT_EQ(attr_of(wrapper, "--ui-select-content-available-width"), "(none)");   // not read
  EXPECT_EQ(attr_of(wrapper, "--ui-select-trigger-height"), "(none)");
  EXPECT_EQ(s.box(content).w(), 96);
  EXPECT(content->style->layout.max_height == len_px(624));
  s.resize({1024, 600});
  EXPECT_EQ(attr_of(wrapper, "--ui-select-content-available-height"), "456px");
  EXPECT(content->style->layout.max_height == len_px(456));
}

// The content starts reading a variable after it was placed (a reader mounts, a rule starts reading
// one): it is published at once, though nothing moved.
static StateHandle<bool> g_late_reader;

Node* LateReader() {
  StateHandle<bool> late = g_late_reader = use_state(false);
  return (late.get() ? div("h-4 w-(--ui-popover-trigger-width)") : div("h-4 w-10"))->test_id("reader");
}

Node* LateReaderPage() {
  return div("relative h-[768px] w-full",
                component(Popover, PopoverProps{.content = "w-40 h-20", .initially_open = true, .scope = false}, component(LateReader)));
}

TEST(ui_overlay_variables_publish_when_the_content_starts_reading_them) {
  Screen s;
  route(s);
  s.mount(LateReaderPage);
  Element* content = s.get_by_role(Role::Dialog, "Open");
  REQUIRE(content);
  Element* wrapper = content->parent;
  EXPECT_EQ(attr_of(wrapper, "--ui-popover-trigger-width"), "(none)");  // nothing reads it
  g_late_reader.set(true);
  s.act();
  EXPECT_EQ(attr_of(wrapper, "--ui-popover-trigger-width"), "96px");
  EXPECT_EQ(attr_of(wrapper, "--ui-anchored-anchor-width"), "96px");
  EXPECT_EQ(s.box(s.get_by_test_id("reader")).w(), 96);
}

static StateHandle<Rect> g_menu_at;

Node* ContextMenuPage() {
  StateHandle<Rect> at = g_menu_at = use_state(Rect{300, 200, 300, 200});
  return div("relative h-[768px] w-full",
                overlay::Portal({},
                                overlay::AnchoredContent({.virtual_anchor = true,
                                                          .anchor_rect = at.get(),
                                                          .side = SideRight,
                                                          .align = AnchoredAlign::Start,
                                                          .name = "context-menu"},
                                                         div("w-40 h-20")->role("menu"))));
}

TEST(ui_overlay_virtual_anchor_places_a_context_menu_at_the_pointer) {
  Screen s;
  route(s);
  s.mount(ContextMenuPage);
  Element* menu = s.get_by_role(Role::Menu);
  REQUIRE(menu);
  EXPECT_EQ(s.box(menu), (Rect{300, 200, 460, 280}));
  EXPECT_EQ(attr_of(menu, "data-side"), "right");
  EXPECT_EQ(attr_of(menu, "data-align"), "start");
  // Near the bottom-right corner it flips to the left and shifts up into view.
  g_menu_at.set(Rect{1000, 700, 1000, 700});
  s.act();
  EXPECT_EQ(s.box(menu), (Rect{840, 688, 1000, 768}));
  EXPECT_EQ(attr_of(menu, "data-side"), "left");
}

// Anchored content whose anchor lives in other anchored content (a submenu): both follow a scroll
// in one frame.
Node* NestedScrollPage() {
  return div("relative h-[768px] w-full",
                div("absolute top-[100px] left-[100px] h-[300px] w-[300px] overflow-auto",
                       div("relative h-[1000px]",
                              component(Popover, PopoverProps{.label = "Outer", .trigger = "absolute top-[100px] left-[20px] h-10 w-24",
                                                         .content = "w-60 h-24 p-2", .initially_open = true, .scope = false},
                                   component(Popover, PopoverProps{.label = "Inner", .trigger = "h-8 w-20", .content = "w-32 h-16",
                                                              .side = SideRight, .side_offset = 2, .initially_open = true, .scope = false}))))
                    ->test_id("scroller"));
}

TEST(ui_overlay_nested_anchored_content_follows_in_the_same_frame) {
  Screen s;
  route(s);
  s.mount(NestedScrollPage);
  Element* inner_trigger = s.get_by_role(Role::Button, "Inner");
  Element* inner = s.get_by_role(Role::Dialog, "Inner");
  REQUIRE(inner_trigger && inner);
  auto attached = [&] {
    Rect t = s.box(inner_trigger), c = s.box(inner);
    return c.x0 == t.x1 + 2 && c.y0 + c.h() / 2 == t.y0 + t.h() / 2;
  };
  EXPECT(attached());  // (both mounted together: the inner one is placed after the outer moved)
  s.pointer_move({390, 390});
  wheel_frame(s, {390, 390}, -1);
  // 100 + 100 + 40 + 4 (offset) + 8 (padding), minus what the notch scrolled.
  EXPECT_EQ(s.box(inner_trigger).y0, 252 - notch_px());
  EXPECT(attached());
}

// Five levels of anchored content mounted in one commit (each anchored to a trigger inside the
// previous level's content): every level is placed against its trigger in that frame, and follows
// it through a scroll.
Node* DeepNestPage() {
  Node* n = nullptr;
  for (u32 i = 5; i >= 1; i--) {
    PopoverProps p = {.label = fmt("L%u", i),
                      .trigger = i == 1 ? Str("absolute top-[100px] left-[20px] h-10 w-24") : Str("h-6 w-10"),
                      .content = "w-24 h-12 p-1",
                      .side = SideRight,
                      .initially_open = true,
                      .scope = false};
    n = n ? component(Popover, p, n) : component(Popover, p);
  }
  return div("relative h-[768px] w-full",
                div("absolute top-[100px] left-[100px] h-[300px] w-[300px] overflow-auto", div("relative h-[1000px]", n))
                    ->test_id("scroller"));
}

TEST(ui_overlay_deeply_nested_anchored_content_is_placed_in_one_frame) {
  Screen s;
  route(s);
  s.mount(DeepNestPage);
  auto check = [&](const char* when) {
    for (u32 i = 1; i <= 5; i++) {
      char name[8];
      snprintf(name, sizeof name, "L%u", i);
      Element* t = s.query_by_role(Role::Button, cstr(name));
      Element* c = s.query_by_role(Role::Dialog, cstr(name));
      if (!t || !c) {
        EXPECTF(false, "%s: level %u missing", when, i);
        continue;
      }
      Rect tb = s.box(t), cb = s.box(c);  // right of the trigger, 4 px away, centered on it
      EXPECTF(cb.x0 == tb.x1 + 4 && cb.y0 + cb.h() / 2 == tb.y0 + tb.h() / 2, "%s: level %u at (%g, %g), trigger [%g %g %g %g]",
              when, i, (f64)cb.x0, (f64)cb.y0, (f64)tb.x0, (f64)tb.y0, (f64)tb.x1, (f64)tb.y1);
    }
  };
  check("mounted");
  s.pointer_move({390, 390});
  wheel_frame(s, {390, 390}, -1);
  check("scrolled");
  s.act();
  s.pointer_move({391, 391});
  check("settled");
}

// Pixels: the content paints where its offset puts it, and its old place repaints when it moves.
TEST(ui_overlay_offset_content_paints_and_repaints_where_it_moves) {
  Screen s(ScreenOptions{.pixels = true});
  route(s);
  g_scroll_popover = {.trigger = "absolute top-[100px] left-[20px] h-10 w-24", .content = "w-40 h-20 bg-[#ff0000]", .scope = false};
  s.mount(ScrollPage);
  Color page = s.pixel(168, 300);
  REQUIRE_EQ(page, s.doc.root->style->background);
  s.click(s.get_by_role(Role::Button, "Open"));
  Element* content = s.get_by_role(Role::Dialog, "Open");
  REQUIRE(content);
  EXPECT_EQ(s.box(content), (Rect{88, 244, 248, 324}));
  EXPECT_EQ(s.pixel(168, 300), rgb(0xFF0000));
  EXPECT_EQ(s.pixel(168, 284), rgb(0xFF0000));
  s.pointer_move({380, 380});
  wheel_frame(s, {380, 380}, -1);
  i32 y = 284 - (i32)notch_px();
  EXPECT_EQ(s.pixel(168, y), rgb(0xFF0000));    // moved up with the scrolled trigger
  EXPECT_EQ(s.pixel(168, 300), page);            // its old place shows the page again
  EXPECT(within(content, hit_test(&s.doc, {168, (f32)y}).el));
}

// Content that moves under a resting pointer (following its scrolled anchor) gets the hover, its
// hover styles and the enter event, without the pointer moving.
static u32 g_content_entered = 0;

Node* HoverScrollPage() {
  return div("relative h-[768px] w-full",
                div("absolute top-[100px] left-[100px] h-[300px] w-[300px] overflow-auto",
                       div("relative h-[1000px]",
                              component(Popover, g_scroll_popover,
                                   div("size-full")->on_pointer_enter([] { g_content_entered++; })->test_id("inside"))))
                    ->test_id("scroller"));
}

TEST(ui_overlay_hover_follows_content_that_moves_under_the_pointer) {
  Screen s;
  route(s);
  g_content_entered = 0;
  g_scroll_popover = {.trigger = "absolute top-[100px] left-[20px] h-10 w-24", .content = "w-40 h-20 hover:bg-[#00ff00]", .scope = false};
  s.mount(HoverScrollPage);
  s.click(s.get_by_role(Role::Button, "Open"));
  Element* content = s.get_by_role(Role::Dialog, "Open");
  REQUIRE(content);
  EXPECT_EQ(s.box(content), (Rect{88, 244, 248, 324}));
  // The pointer rests over the page, where the content comes after one notch.
  f32 d = notch_px();
  V2 at = {230, 244 - d + 20};
  s.pointer_move(at);
  EXPECT(!(content->state & StateHover));
  wheel_frame(s, at, -1);
  EXPECT(within(content, hit_test(&s.doc, at).el));
  EXPECT(content->state & StateHover);
  EXPECT(within(content, s.doc.hover));
  EXPECT_EQ(g_content_entered, 1);
  s.act();
  EXPECT(content->style->background == rgb(0x00FF00));
}

// ---------------------------------------------------------------------------------------------
// Dismissal and focus

Node* FocusPage() {
  return div("relative h-[768px] w-full", el(Tag::Button, "absolute top-[600px] left-[600px] h-8 w-20", "Page"),
                component(Popover, g_page_popover, el(Tag::Button, "h-8 w-20", "Inside")));
}

TEST(ui_overlay_focus_outside_dismisses_a_non_modal_layer) {
  Screen s;
  route(s);
  g_page_popover = {};
  s.mount(FocusPage);
  s.click(s.get_by_role(Role::Button, "Open"));
  REQUIRE(s.query_by_role(Role::Dialog, "Open"));
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Inside"));
  // The focus moving to the page (from code here) dismisses it; the focus stays where it went.
  Element* page = s.get_by_role(Role::Button, "Page");
  s.focus(page);
  EXPECT(!s.query_by_role(Role::Dialog));
  EXPECT(s.doc.focus == page);
  // the reference Popover's scope loops: Tab stays inside.
  s.click(s.get_by_role(Role::Button, "Open"));
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Inside"));
  EXPECT(s.query_by_role(Role::Dialog, "Open"));
}

static u32 g_scope_mode = 0;  // 0: first tabbable, 1: a chosen element, 2: nothing tabbable, 3: prevented

Node* ScopePage() {
  StateHandle<bool> open = use_state(false);
  Ref<Element*> box = use_ref<Element*>(nullptr);
  Ref<Element*> two = use_ref<Element*>(nullptr);
  overlay::use_focus_scope(box,
                           {.active = open.get(),
                            .initial_focus = g_scope_mode == 1 ? two : Ref<Element*>(),
                            .on_mount_auto_focus = g_scope_mode == 3 ? Fn<void(Event&)>([](Event& e) { e.prevent_default(); })
                                                                     : Fn<void(Event&)>()});
  Node* inside = g_scope_mode == 2 ? txt("", "Nothing to focus")
                                   : fragment(el(Tag::A, "", "Docs")->attr("href", "#docs"), el(Tag::Button, "h-8", "One"),
                                                 el(Tag::Button, "h-8", "Two")->ref(two));
  return div("relative h-[768px] w-full",
                el(Tag::Button, "h-8 w-20", "Trigger")->on_click([open] { open.set(!open.get()); }),
                open.get() ? div("flex gap-2", inside)->ref(box)->tab_index(-1)->role("dialog")->aria("label", "Box") : nullptr,
                el(Tag::Button, "h-8 w-20", "Close")->on_click([open] { open.set(false); }));
}

TEST(ui_overlay_focus_scope_initial_focus_and_return) {
  const char* expected[] = {"One", "Two", nullptr, "Trigger"};
  for (u32 mode = 0; mode < 4; mode++) {
    Screen s;
    route(s);
    g_scope_mode = mode;
    s.mount(ScopePage);
    Element* trigger = s.get_by_role(Role::Button, "Trigger");
    s.click(trigger);
    Element* box = s.get_by_role(Role::Dialog, "Box");
    REQUIRE(box);
    Element* want = expected[mode] ? s.get_by_role(Role::Button, cstr(expected[mode])) : box;
    EXPECTF(s.doc.focus == want, "mode %u: the focus is on %s", mode, s.doc.focus ? testing::accessible_name(s.doc.focus).c_str() : "nothing");
    // Closing returns the focus to the trigger (the focus was inside: nothing else took it).
    if (mode == 3) continue;
    s.key(Key::Enter);  // nothing to do with the focus inside, but a key is the last input
    s.click(trigger);
    EXPECTF(s.doc.focus == trigger, "mode %u: not returned", mode);
  }
}

static PopoverProps g_guard_popover;

Node* GuardPage() {
  return div("relative h-[768px] w-full", el(Tag::Button, "absolute top-[10px] left-[10px] h-8 w-20", "Before"),
                component(Popover, g_guard_popover, el(Tag::Button, "h-8 w-20", "One"), el(Tag::Button, "h-8 w-20", "Two")),
                el(Tag::Button, "hidden", "Not rendered"),
                el(Tag::Button, "absolute top-[10px] left-[200px] h-8 w-20", "After"));
}

TEST(ui_overlay_focus_guards_keep_portalled_content_after_its_trigger) {
  Screen s;
  route(s);
  g_guard_popover = {.trigger = "absolute top-[10px] left-[100px] h-8 w-20", .content = "flex w-60 gap-2 p-2", .guards = true};
  s.mount(GuardPage);
  Element* trigger = s.get_by_role(Role::Button, "Open");
  s.click(trigger);
  Element* one = s.get_by_role(Role::Button, "One");
  EXPECT(s.doc.focus == one);
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Two"));
  // Tab past the last tabbable: what follows the trigger, not the start of the document. The focus
  // left the layer: it closes.
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "After"));
  EXPECT(!s.query_by_role(Role::Dialog));
  // Shift+Tab before the first one goes back to the trigger (which the popover treats as inside: it
  // stays open), and Tab on the trigger goes in again.
  s.click(trigger);
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "One"));
  s.tab(true);
  EXPECT(s.doc.focus == trigger);
  EXPECT(s.query_by_role(Role::Dialog, "Open"));
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "One"));
  s.tab(true);
  s.tab(true);  // from the trigger: the page's order
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Before"));
  EXPECT(!s.query_by_role(Role::Dialog));
}

// ---------------------------------------------------------------------------------------------
// Menus, controllable state, exit animations

static i32 g_menu_selected = -1;

Node* MenuPage() {
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  Ref<Element*> content = use_ref<Element*>(nullptr);
  overlay::use_focus_scope(content, {.active = true});
  Document* doc = document();
  Ui* u = &current_ui();
  auto keys = [doc, content, u](Event& e) { overlay::menu_key(doc, content.get(), e, u->now()); };
  const char* labels[] = {"Profile", "Billing", "Team", "Settings", "Sign out"};
  Node* items = repeat(5, [&](u32 i) {
    Node* n = div("h-8", cstr(labels[i]))->role("menuitem")->tab_index(-1)->on_click([i] { g_menu_selected = (i32)i; })->key(i);
    if (i == 2) n->data("disabled", Str());
    return n;
  });
  return div("relative h-[768px] w-full", el(Tag::Button, "absolute top-[10px] left-[10px] h-8 w-20", "Actions")->ref(trigger),
                overlay::Portal({},
                                overlay::AnchoredContent({.anchor = trigger, .align = AnchoredAlign::Start, .name = "dropdown-menu"},
                                                         div("flex w-40 flex-col p-1", items)
                                                             ->ref(content)
                                                             ->tab_index(-1)
                                                             ->role("menu")
                                                             ->on(EventType::KeyDown, keys)
                                                             ->on(EventType::Text, keys))));
}

static void type_char(Screen& s, char c) {
  s.rt.input({.kind = platform::EventKind::Text, .codepoint = (u32)c});
  s.act();
}

TEST(ui_overlay_menu_keyboard_navigation_and_typeahead) {
  Screen s;
  route(s);
  g_menu_selected = -1;
  s.mount(MenuPage);
  Element* menu = s.get_by_role(Role::Menu);
  REQUIRE(menu);
  EXPECT(s.doc.focus == menu);  // no tabbable items: the content holds the focus
  auto focused = [&] { return s.doc.focus ? testing::text_content(s.doc.focus) : String(); };
  s.key(Key::Down);
  EXPECT_EQ(focused().str(), "Profile");
  EXPECT(s.doc.focus_visible);
  s.key(Key::Down);
  EXPECT_EQ(focused().str(), "Billing");
  s.key(Key::Down);
  EXPECT_EQ(focused().str(), "Settings");  // Team is disabled
  s.key(Key::End);
  EXPECT_EQ(focused().str(), "Sign out");
  s.key(Key::Down);
  EXPECT_EQ(focused().str(), "Profile");  // loops
  s.key(Key::Up);
  EXPECT_EQ(focused().str(), "Sign out");
  s.key(Key::Home);
  EXPECT_EQ(focused().str(), "Profile");
  // Typeahead: letters typed within a second search; a repeated letter cycles.
  type_char(s, 'b');
  EXPECT_EQ(focused().str(), "Billing");
  s.advance(1100);
  type_char(s, 's');
  EXPECT_EQ(focused().str(), "Settings");
  type_char(s, 's');
  EXPECT_EQ(focused().str(), "Sign out");
  type_char(s, 't');  // "sst": nothing starts with it, the focus stays
  EXPECT_EQ(focused().str(), "Sign out");
  // Enter and Space click the focused item.
  s.key(Key::Enter);
  EXPECT_EQ(g_menu_selected, 4);
  s.advance(1100);
  s.key(Key::Home);
  s.key(Key::Space);
  EXPECT_EQ(g_menu_selected, 0);
}

// The menu's navigation options live in state its unmount releases. A FocusIn listener unmounts
// the menu and renders while ArrowDown moves the focus: menu_key must not read the released
// options, the released root or the released item afterwards, and the page keeps taking keys.
static overlay::MenuNavOptions* g_nav_options = nullptr;
static StateHandle<bool> g_nav_shown;
static Screen* g_nav_screen = nullptr;
static u32 g_nav_clicks = 0;

static Node* OwnedNavMenu() {
  Ref<Element*> content = use_ref<Element*>(nullptr);
  use_effect([] {
    g_nav_options = heap_new<overlay::MenuNavOptions>();
    return [] {
      heap_delete(g_nav_options);
      g_nav_options = nullptr;
    };
  });
  Document* doc = document();
  Ui* u = &current_ui();
  auto keys = [doc, content, u](Event& e) {
    if (g_nav_options) overlay::menu_key(doc, content.get(), e, u->now(), *g_nav_options);
  };
  const char* labels[] = {"Profile", "Billing", "Team"};
  Node* items = repeat(3, [&](u32 i) { return div("h-8", cstr(labels[i]))->role("menuitem")->tab_index(-1)->key(i); });
  return div("flex h-16 w-40 flex-col overflow-y-auto", items)->ref(content)->tab_index(-1)->role("menu")->on(EventType::KeyDown, keys);
}

static Node* OwnedNavPage() {
  g_nav_shown = use_state(true);
  return div("", g_nav_shown.get() ? component(OwnedNavMenu) : nullptr,
                el(Tag::Button, "h-8 w-20", "Other")->on_click([] { g_nav_clicks++; }));
}

TEST(ui_overlay_menu_key_focus_handler_unmounts_menu) {
  Screen s;
  route(s);
  g_nav_screen = &s;
  g_nav_clicks = 0;
  s.mount(OwnedNavPage);
  auto focused = [&] { return s.doc.focus ? testing::text_content(s.doc.focus) : String(); };
  s.focus(s.get_by_role(Role::Menu));
  s.key(Key::Down);
  EXPECT_EQ(focused().str(), "Profile");
  REQUIRE(g_nav_options);
  u32 listener = add_document_listener(&s.doc, EventType::FocusIn, [](Event&) {
    if (!g_nav_shown.get()) return;
    g_nav_shown.set(false);
    g_nav_screen->act();
  });
  s.key(Key::Down);
  remove_document_listener(&s.doc, listener);
  EXPECT(!g_nav_options);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(!s.doc.focus);
  s.key(Key::Tab);
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Other"));
  s.key(Key::Enter);
  EXPECT_EQ(g_nav_clicks, 1u);
  g_nav_shown.set(true);
  s.act();
  s.focus(s.get_by_role(Role::Menu));
  s.key(Key::Down);
  s.key(Key::Down);
  EXPECT_EQ(focused().str(), "Billing");
  g_nav_screen = nullptr;
}

// A dropdown menu opened by a press on its trigger, which the press does not focus (the reference
// DropdownMenuTrigger prevents it): the focus returns to the trigger anyway (return_focus).
static bool g_dropdown_return = true;

Node* DropdownPage() {
  StateHandle<bool> open = use_state(false);
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  Ref<Element*> content = use_ref<Element*>(nullptr);
  overlay::Layer* layer = overlay::use_dismissable_layer(content, {.open = open.get(), .modal = true, .on_dismiss = [open] { open.set(false); }});
  overlay::use_focus_scope(content,
                           {.active = open.get(), .trapped = true, .return_focus = g_dropdown_return ? trigger : Ref<Element*>()});
  return div(
      "relative h-[768px] w-full",
      el(Tag::Button, "absolute top-[10px] left-[10px] h-8 w-20", "Menu")->ref(trigger)->on_pointer_down([open](Event& e) {
        open.set(!open.get());
        e.prevent_default();
      }),
      open.get() ? overlay::Portal({},
                                   overlay::layer_scope(layer,
                                                        overlay::AnchoredContent({.anchor = trigger},
                                                                                 div("w-40 h-20", div("h-8", "Item")->role("menuitem")->tab_index(-1))
                                                                                     ->ref(content)
                                                                                     ->tab_index(-1)
                                                                                     ->role("menu"))))
                 : nullptr);
}

TEST(ui_overlay_focus_returns_to_a_trigger_the_press_did_not_focus) {
  for (u32 variant = 0; variant < 2; variant++) {
    Screen s;
    route(s);
    g_dropdown_return = variant == 0;
    s.mount(DropdownPage);
    Element* trigger = s.get_by_role(Role::Button, "Menu");
    s.click(trigger);
    Element* menu = s.get_by_role(Role::Menu);
    REQUIRE(menu);
    EXPECT(s.doc.focus == menu);  // nothing tabbable inside: the content
    // A press on the page (inert: it hits nothing) is outside: the menu closes, and the focus goes to
    // the trigger rather than where it was before the menu opened (nowhere).
    s.click_at({900, 700});
    EXPECT(s.query_by_role(Role::Menu) == nullptr);
    EXPECTF(s.doc.focus == (variant == 0 ? trigger : nullptr), "variant %u", variant);
  }
}

struct ToggleProps {
  Str label;
  overlay::Controlled<bool> on;
  bool default_on = false;
  Fn<void(bool)> on_change;
};

Node* Toggle(const ToggleProps& p) {
  overlay::Controllable<bool> on = overlay::use_controllable_state(p.on, p.default_on, p.on_change);
  return el(Tag::Button, "h-8 w-20", on.value ? Str("On") : Str("Off"))
      ->aria("label", p.label)
      ->data("state", on.value ? Str("on") : Str("off"))
      ->on_click([set = on.set, v = on.value] { set(!v); });
}

static u32 g_toggle_changes = 0;
static bool g_toggle_follow = true;  // the parent accepts the change

Node* TogglePage() {
  StateHandle<bool> held = use_state(false);
  return div("flex gap-2", component(Toggle, ToggleProps{.label = "Free", .default_on = true}),
                component(Toggle, ToggleProps{.label = "Held", .on = held.get(), .on_change = [held](bool v) {
                                           g_toggle_changes++;
                                           if (g_toggle_follow) held.set(v);
                                         }}));
}

TEST(ui_overlay_controllable_state) {
  Screen s;
  route(s);
  g_toggle_changes = 0;
  g_toggle_follow = true;
  s.mount(TogglePage);
  Element* free = s.get_by_role(Role::Button, "Free");
  Element* held = s.get_by_role(Role::Button, "Held");
  // Uncontrolled: its own state from the default.
  EXPECT_EQ(attr_of(free, "data-state"), "on");
  s.click(free);
  EXPECT_EQ(attr_of(free, "data-state"), "off");
  // Controlled: it asks the parent, which decides.
  EXPECT_EQ(attr_of(held, "data-state"), "off");
  s.click(held);
  EXPECT_EQ(g_toggle_changes, 1);
  EXPECT_EQ(attr_of(held, "data-state"), "on");
  g_toggle_follow = false;
  s.click(held);
  EXPECT_EQ(g_toggle_changes, 2);
  EXPECT_EQ(attr_of(held, "data-state"), "on");  // the parent kept it on
}

// Presence's seam: the content stays mounted while it animates out, with open false.
static StateHandle<bool> g_exit_open;

Node* ExitPage() {
  StateHandle<bool> open = g_exit_open = use_state(false);
  StateHandle<bool> exiting = use_state(false);
  use_timeout([exiting] { exiting.set(false); }, exiting.get() ? 150.0 : -1.0, exiting.get());
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  Ref<Element*> content = use_ref<Element*>(nullptr);
  bool is_open = open.get();
  overlay::Layer* layer = overlay::use_dismissable_layer(content,
                                                         {.open = is_open, .modal = true, .on_dismiss = [open, exiting] {
                                                            open.set(false);
                                                            exiting.set(true);
                                                          }});
  overlay::use_focus_scope(content, {.active = is_open, .trapped = true, .loop = true});
  bool present = is_open || exiting.get();
  return div(
      "relative h-[768px] w-full",
      el(Tag::Button, "absolute top-[100px] left-[100px] h-10 w-24", "Open")->ref(trigger)->on_click([open] { open.set(true); }),
      el(Tag::Button, "absolute top-[150px] left-[80px] h-10 w-20", "Below"),
      present ? overlay::Portal({.open = is_open},
                                overlay::layer_scope(layer,
                                                     overlay::AnchoredContent({.anchor = trigger, .side_offset = 4},
                                                                              div("w-40 h-20",
                                                                                     el(Tag::Button, "h-8", "Inside"))
                                                                                  ->ref(content)
                                                                                  ->tab_index(-1)
                                                                                  ->role("dialog")
                                                                                  ->aria("label", "Exit")
                                                                                  ->data("state", overlay::data_state(is_open)))))
              : nullptr);
}

TEST(ui_overlay_closed_content_stays_mounted_for_an_exit_animation) {
  Screen s;
  route(s);
  s.mount(ExitPage);
  Element* trigger = s.get_by_role(Role::Button, "Open");
  s.click(trigger);
  Element* content = s.get_by_role(Role::Dialog, "Exit");
  REQUIRE(content);
  EXPECT(s.doc.modal != nullptr);
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Inside"));
  EXPECT(within(content, hit_test(&s.doc, {120, 170}).el));  // the content covers the button below
  // Closed, it stays mounted while it animates out: not modal, not dismissable, the pointer goes
  // through it, the focus is back on the trigger, and it still follows its anchor.
  s.key(Key::Escape);
  REQUIRE(s.query_by_role(Role::Dialog, "Exit") == content);
  EXPECT_EQ(attr_of(content, "data-state"), "closed");
  EXPECT_EQ(attr_of(content->parent->parent, "data-state"), "closed");  // the Portal's layer
  EXPECT(s.doc.modal == nullptr);
  EXPECT(s.doc.focus == trigger);
  EXPECT(within(s.get_by_role(Role::Button, "Below"), hit_test(&s.doc, {120, 170}).el));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 0);
  EXPECT_EQ(overlay::overlay_stats(&s.doc).scopes, 0);
  EXPECT_EQ(overlay::overlay_stats(&s.doc).anchored_overlays, 1);
  s.advance(150);
  EXPECT(!s.query_by_role(Role::Dialog, "Exit"));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).anchored_overlays, 0);
}

// ---------------------------------------------------------------------------------------------
// Benchmarks (numbers print with -v)

static f64 median_of(Array<f64>& v) {
  for (u32 i = 1; i < v.len; i++)
    for (u32 j = i; j > 0 && v[j - 1] > v[j]; j--) {
      f64 t = v[j];
      v[j] = v[j - 1];
      v[j - 1] = t;
    }
  return v.len ? v[v.len / 2] : 0;
}

// A page of 60 rows of 10 buttons (about 1300 elements) around a popover's trigger.
Node* BenchPage() {
  Node* rows = repeat(60, [&](u32 r) {
    return div("flex gap-1", repeat(10, [&](u32 c) { return el(Tag::Button, "h-6 w-16 hover:bg-accent", fmt("B%u", c))->key(c); }))
        ->key(r);
  });
  return div("relative h-[768px] w-full overflow-auto",
                div("relative flex flex-col gap-1 p-2", rows, component(Popover, g_page_popover, el(Tag::Button, "h-8 w-20", "Inside"))))
      ->test_id("page");
}

TEST(ui_overlay_bench_open_popover) {
  Screen s;
  route(s);
  g_page_popover = {.trigger = "absolute top-[300px] left-[400px] h-10 w-24"};
  s.mount(BenchPage);
  Element* trigger = s.get_by_role(Role::Button, "Open");
  Rect tb = s.box(trigger);
  V2 at = {(tb.x0 + tb.x1) / 2, (tb.y0 + tb.y1) / 2};
  u32 rounds = test::verbose() ? 40 : 3;
  Array<f64> ms;
  u32 restyled = 0, rendered = 0, laid_out = 0, passes = 0;
  u64 placed = 0;
  for (u32 i = 0; i < rounds; i++) {
    s.pointer_move(at);
    s.rt.input({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = at});
    s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = at});
    u64 p0 = overlay::overlay_stats(&s.doc).placements;
    s.rt.frame(nullptr);
    const FrameStats& f = s.rt.stats;
    ms.push(f.total_ms);
    restyled = f.style.changed;
    rendered = f.render.rendered;
    laid_out = (u32)f.layout.runs;
    passes = f.passes;
    placed = overlay::overlay_stats(&s.doc).placements - p0;
    Element* content = s.query_by_role(Role::Dialog, "Open");
    REQUIRE(content);
    EXPECT_EQ(s.box(content).y0, tb.y1 + 4);  // placed in the frame that opened it
    EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Inside"));  // and focused before it painted
    EXPECT(!s.rt.pending());
    s.key(Key::Escape);
    EXPECT(!s.query_by_role(Role::Dialog));
  }
  // Opening touches the popover and the focus: the page around it does not restyle.
  EXPECT(restyled < 20);
  EXPECT_EQ(placed, 1);
  if (test::verbose())
    printf("  open a popover on a %u element page: %.3f ms (median of %u), %u renders, %u restyled, %u laid out, %u passes, "
           "%llu placement\n",
           s.ui.memory().elements, median_of(ms), rounds, rendered, restyled, laid_out, passes, (unsigned long long)placed);
}

// A tooltip (arrow, side top) on a button in a 200 row scroll container.
Node* TooltipScrollPage() {
  Node* rows = repeat(200, [&](u32 i) { return div("h-8 px-2", fmt("Row %u", i))->key(i); });
  return div("relative h-[768px] w-full",
                div("absolute top-[100px] left-[100px] h-[400px] w-[400px] overflow-auto",
                       div("relative", rows, component(Popover, g_scroll_popover)))
                    ->test_id("scroller"));
}

TEST(ui_overlay_bench_tooltip_follows_scrolling) {
  Screen s;
  route(s);
  g_scroll_popover = {.trigger = "absolute top-[3000px] left-[150px] h-8 w-24",
                      .content = "z-50 w-fit rounded-md bg-foreground px-3 py-1.5 text-xs text-background "
                                 "origin-(--ui-tooltip-content-transform-origin)",
                      .side = SideTop,
                      .side_offset = 0,
                      .arrow = true,
                      .arrow_classes = "z-50 size-2.5 translate-y-[calc(-50%_-_2px)] rotate-45 rounded-[2px] bg-foreground fill-foreground",
                      .scope = false,
                      .name = "tooltip"};
  s.mount(TooltipScrollPage);
  Element* scroller = s.get_by_test_id("scroller");
  scroll_to(scroller, {0, 2800});
  s.act();
  s.click(s.get_by_role(Role::Button, "Open"));
  Element* content = s.get_by_role(Role::Dialog, "Open");
  REQUIRE(content);
  Element* trigger = s.get_by_role(Role::Button, "Open");
  V2 at = {480, 480};
  s.pointer_move(at);
  for (u32 i = 0; i < 8; i++) wheel_frame(s, at, (i / 4) % 2 ? 0.25f : -0.25f);  // warm up (paint's arrays grow)
  u32 frames = test::verbose() ? 400 : 20;
  Array<f64> ms;
  ms.reserve(frames);
  u64 p0 = overlay::overlay_stats(&s.doc).placements;
  u64 a0 = heap_alloc_count();
  u32 rendered = 0, restyled = 0, laid_out = 0, attached = 0;
  for (u32 i = 0; i < frames; i++) {
    wheel_frame(s, at, (i / 4) % 2 ? 0.25f : -0.25f);  // a quarter notch a frame, down and up
    const FrameStats& f = s.rt.stats;
    ms.push(f.total_ms);
    rendered += f.render.rendered;
    restyled += f.style.changed;
    laid_out += (u32)f.layout.runs;
    Rect t = s.box(trigger), c = s.box(content);
    attached += c.y1 + 10 == t.y0;
  }
  u64 allocs = heap_alloc_count() - a0;
  u64 placements = overlay::overlay_stats(&s.doc).placements - p0;
  EXPECT_EQ(attached, frames);  // every frame: right above the trigger (10 px of arrow)
  EXPECT_EQ(rendered, 0);
  EXPECT_EQ(restyled, 0);
  EXPECT_EQ(laid_out, 0);
  EXPECT_EQ(placements, frames);
  EXPECT_EQ(allocs, 0);
  if (test::verbose())
    printf("  tooltip following its trigger while scrolling: %.3f ms a frame (median of %u), %llu placements, %u renders, "
           "%u restyled, %u laid out, %llu heap allocations\n",
           median_of(ms), frames, (unsigned long long)placements, rendered, restyled, laid_out, (unsigned long long)allocs);
}

TEST(ui_overlay_tooltip_scroll_positioned_admissions) {
  Screen s;
  route(s);
  g_scroll_popover = {.trigger = "absolute top-[3000px] left-[150px] h-8 w-24",
                      .content = "z-50 w-fit rounded-md bg-foreground px-3 py-1.5 text-xs text-background "
                                 "origin-(--ui-tooltip-content-transform-origin)",
                      .side = SideTop, .side_offset = 0, .arrow = true,
                      .arrow_classes = "z-50 size-2.5 translate-y-[calc(-50%_-_2px)] rotate-45 rounded-[2px] bg-foreground fill-foreground",
                      .scope = false, .name = "tooltip"};
  s.mount(TooltipScrollPage);
  scroll_to(s.get_by_test_id("scroller"), {0, 2800});
  s.act();
  s.click(s.get_by_role(Role::Button, "Open"));
  V2 at = {480, 480};
  s.pointer_move(at);
  auto wheel = [&](u32 i) { wheel_frame(s, at, (i / 4) % 2 ? 0.25f : -0.25f); };
  for (u32 i = 0; i < 8; i++) wheel(i);
  u64 before = iw_test_positioned_admissions;
  for (u32 i = 0; i < 20; i++) wheel(i);
  EXPECT_EQ(iw_test_positioned_admissions - before, 0u);
}

// 50 popovers open at once, each a layer of its own, anchored to buttons of a scrolling page.
Node* StackedPage() {
  Node* items = repeat(50, [&](u32 i) {
    PopoverProps p = {.label = fmt("Layer %u", i),
                      .trigger = fmt("absolute top-[%upx] left-[%upx] h-8 w-20", 40 + (i / 10) * 120, 20 + (i % 10) * 98),
                      .content = "w-20 h-10 bg-popover",
                      .initially_open = true,
                      .scope = false};
    return component(Popover, p)->key(i);
  });
  return div("relative h-[768px] w-full overflow-auto", div("relative h-[2000px]", items))->test_id("page");
}

TEST(ui_overlay_bench_50_stacked_layers) {
  Screen s;
  route(s);
  u64 t0 = time_ns();
  s.mount(StackedPage);
  f64 mount_ms = (f64)(time_ns() - t0) * 1e-6;
  overlay::OverlayStats st = overlay::overlay_stats(&s.doc);
  EXPECT_EQ(st.layers, 50);
  EXPECT_EQ(st.anchored_overlays, 50);
  EXPECT_EQ(s.ui.overlay_root()->child_count, 50);
  // A frame that changes something unrelated (hover on the page) places nothing.
  u64 p0 = overlay::overlay_stats(&s.doc).placements;
  s.pointer_move({1000, 700});
  s.pointer_move({1000, 720});
  EXPECT_EQ(overlay::overlay_stats(&s.doc).placements, p0);
  // Scrolling the page moves the 50 anchors: 50 placements in one frame, paint only.
  u32 frames = test::verbose() ? 100 : 10;
  Array<f64> ms;
  ms.reserve(frames);
  V2 at = {1010, 760};
  s.pointer_move(at);
  for (u32 i = 0; i < 4; i++) wheel_frame(s, at, i % 2 ? 0.1f : -0.1f);  // warm up (paint's arrays grow)
  p0 = overlay::overlay_stats(&s.doc).placements;
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < frames; i++) {
    wheel_frame(s, at, i % 2 ? 0.1f : -0.1f);
    ms.push(s.rt.stats.total_ms);
    EXPECT_EQ(s.rt.stats.render.rendered, 0);
  }
  u64 allocs = heap_alloc_count() - a0;
  EXPECT_EQ(overlay::overlay_stats(&s.doc).placements - p0, 50 * frames);
  EXPECT_EQ(allocs, 0);
  // Escape closes the top layer only; a press outside every layer closes them all.
  s.key(Key::Escape);
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 49);
  EXPECT(!s.query_by_role(Role::Dialog, "Layer 49"));
  t0 = time_ns();
  s.click_at({1000, 750});
  f64 close_ms = (f64)(time_ns() - t0) * 1e-6;
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 0);
  EXPECT(!s.query_by_role(Role::Dialog));
  if (test::verbose())
    printf("  50 stacked layers: mount %.2f ms, a scroll frame moving all of them %.3f ms (median of %u, 50 placements, "
           "%llu heap allocations), closing all %.2f ms\n",
           mount_ms, median_of(ms), frames, (unsigned long long)allocs, close_ms);
}

}  // namespace iw::ui::test_overlay
