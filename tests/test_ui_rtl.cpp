// Right to left boxes: the dir attribute and inherited direction, flex rows, columns and grids
// mirrored, block placement, inline flow, logical utilities (ps/pe, ms/me, start/end, border-s/e,
// rounded-s/e, space-x, divide-x), rtl:/ltr: variants and text alignment.
#include "test.h"
#include "ui/components/components.h"
#include "ui/overlay.h"
#include "ui/testing.h"

namespace iw::ui::test_rtl {

using testing::Screen;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

static Str g_dir = "rtl";

Node* Row() {
  return div("flex w-[300px] h-10", div("w-10 h-4")->test_id("a"), div("w-20 h-4")->test_id("b"))
      ->attr("dir", g_dir)
      ->test_id("row");
}

TEST(rtl_flex_row_starts_at_the_right) {
  static const Str kDirs[] = {"rtl", "ltr"};
  for (Str dir : kDirs) {
    g_dir = dir;
    Screen s;
    route(s);
    s.mount(Row);
    Rect row = s.box(s.get_by_test_id("row")), a = s.box(s.get_by_test_id("a")), b = s.box(s.get_by_test_id("b"));
    if (dir == Str("rtl")) {
      EXPECT_EQ(a, (Rect{row.x1 - 40, row.y0, row.x1, row.y0 + 16}));
      EXPECT_EQ(b.x1, a.x0);
      EXPECT_EQ(s.get_by_test_id("row")->style->text.direction, Direction::Rtl);
      EXPECT_EQ(s.get_by_test_id("a")->style->text.direction, Direction::Rtl);  // inherited
    } else {
      EXPECT_EQ(a.x0, row.x0);
      EXPECT_EQ(b.x0, a.x1);
    }
  }
}

Node* Shapes() {
  return div(
      "w-[400px]",
      div("flex justify-end w-[300px] h-10", div("w-10 h-4")->test_id("end"))->test_id("justify"),
      div("flex flex-col items-start w-[300px]", div("w-10 h-4")->test_id("col"))->test_id("column"),
      div("grid grid-cols-2 w-[300px]", div("h-4")->test_id("g1"), div("h-4")->test_id("g2"))->test_id("grid"),
      div("w-[300px]", div("w-20 h-4")->test_id("block"))->test_id("flow"),
      div("flex w-[300px] space-x-4", div("w-10 h-4")->test_id("s1"), div("w-10 h-4")->test_id("s2")),
      div("ps-4 pe-2 ms-3 border-s-2 rounded-s-lg h-4")->test_id("logical"),
      div("relative w-[300px] h-10", div("absolute start-2 top-0 w-10 h-4")->test_id("abs"))->test_id("rel"),
      div("w-[300px] rtl:pl-5 ltr:pr-5 h-4")->test_id("variant"),
      div("flex w-[300px] divide-x-2", div("w-10 h-4")->test_id("d1"), div("w-10 h-4")->test_id("d2")))
      ->attr("dir", "rtl")
      ->test_id("root");
}

TEST(rtl_layouts_and_logical_utilities_mirror) {
  Screen s;
  route(s);
  s.mount(Shapes);
  auto box = [&](const char* id) { return s.box(s.get_by_test_id(cstr(id))); };
  auto style = [&](const char* id) { return s.get_by_test_id(cstr(id))->style; };
  // justify-content: flex-end is the left in a right to left row.
  EXPECT_EQ(box("end").x0, box("justify").x0);
  // A column's cross start is the right.
  EXPECT_EQ(box("col").x1, box("column").x1);
  // Grid column 1 is on the right.
  EXPECT_EQ(box("g1").x1, box("grid").x1);
  EXPECT_EQ(box("g2").x0, box("grid").x0);
  EXPECT(box("g1").x0 >= box("g2").x1);
  // A block narrower than its container sits at its right.
  EXPECT_EQ(box("block").x1, box("flow").x1);
  // space-x: margin-inline-end, the left in rtl: the second item 16px left of the first.
  EXPECT_EQ(box("s1").x0 - box("s2").x1, 16);
  // ps/pe/ms and border-s, rounded-s on the right.
  const Style* l = style("logical");
  EXPECT_EQ(l->layout.padding[SideRight].px, 16);
  EXPECT_EQ(l->layout.padding[SideLeft].px, 8);
  EXPECT_EQ(l->layout.margin[SideRight].px, 12);
  EXPECT_EQ(l->layout.margin[SideLeft].px, 0);
  EXPECT_EQ(l->layout.border[SideRight], 2);
  EXPECT_EQ(l->layout.border[SideLeft], 0);
  EXPECT(l->radius[CornerTopRight] > 0 && l->radius[CornerBottomRight] > 0);
  EXPECT(l->radius[CornerTopLeft] == 0 && l->radius[CornerBottomLeft] == 0);
  // start-2 is right: 8px.
  EXPECT_EQ(box("abs").x1, box("rel").x1 - 8);
  // rtl: and ltr: variants.
  EXPECT_EQ(style("variant")->layout.padding[SideLeft].px, 20);
  EXPECT_EQ(style("variant")->layout.padding[SideRight].px, 0);
  // divide-x: the border on the inline end (left) of every item but the last.
  EXPECT_EQ(style("d1")->layout.border[SideLeft], 2);
  EXPECT_EQ(style("d1")->layout.border[SideRight], 0);
  EXPECT_EQ(style("d2")->layout.border[SideLeft], 0);
}

static Str g_ends_dir = "rtl";

Node* Ends() {
  return div(
      "w-[400px]",
      div("pe-4 me-3 border-e-2 rounded-e-lg h-4")->test_id("ends"),
      div("rounded-ss-sm rounded-se-md rounded-ee-lg rounded-es-xl h-4")->test_id("corners"),
      div("relative w-[300px] h-10", div("absolute end-2 top-0 w-10 h-4")->test_id("end"),
             div("absolute inset-s-3 top-0 w-10 h-4")->test_id("inset-s"),
             div("absolute inset-e-5 top-0 w-10 h-4")->test_id("inset-e"))
          ->test_id("rel"),
      div("w-[300px] text-start", el(Tag::Span, "", "start")->test_id("ts"))->test_id("text-start"),
      div("w-[300px] text-end", el(Tag::Span, "", "end")->test_id("te"))->test_id("text-end"),
      div("w-[300px] scroll-ms-2 scroll-pe-2 h-4")->test_id("scroll"))
      ->attr("dir", g_ends_dir);
}

// The end forms, the four logical corners, logical insets and text alignment, in both directions.
TEST(rtl_logical_end_forms_corners_insets_and_text_align) {
  static const Str kDirs[] = {"rtl", "ltr"};
  for (Str dir : kDirs) {
    g_ends_dir = dir;
    bool rtl = dir == Str("rtl");
    Screen s;
    route(s);
    s.mount(Ends);
    auto box = [&](const char* id) { return s.box(s.get_by_test_id(cstr(id))); };
    auto style = [&](const char* id) { return s.get_by_test_id(cstr(id))->style; };
    Side end = rtl ? SideLeft : SideRight, start = rtl ? SideRight : SideLeft;
    const Style* e = style("ends");
    EXPECT_EQ(e->layout.padding[end].px, 16);
    EXPECT_EQ(e->layout.padding[start].px, 0);
    EXPECT_EQ(e->layout.margin[end].px, 12);
    EXPECT_EQ(e->layout.border[end], 2);
    EXPECT_EQ(e->layout.border[start], 0);
    Corner end_top = rtl ? CornerTopLeft : CornerTopRight, end_bottom = rtl ? CornerBottomLeft : CornerBottomRight;
    Corner start_top = rtl ? CornerTopRight : CornerTopLeft, start_bottom = rtl ? CornerBottomRight : CornerBottomLeft;
    EXPECT(e->radius[end_top] > 0 && e->radius[end_bottom] > 0);
    EXPECT(e->radius[start_top] == 0 && e->radius[start_bottom] == 0);
    // ss: top start, se: top end, ee: bottom end, es: bottom start (sm < md < lg < xl).
    const Style* c = style("corners");
    EXPECT(c->radius[start_top] < c->radius[end_top]);
    EXPECT(c->radius[end_top] < c->radius[end_bottom]);
    EXPECT(c->radius[end_bottom] < c->radius[start_bottom]);
    Rect rel = box("rel");
    if (rtl) {
      EXPECT_EQ(box("end").x0, rel.x0 + 8);
      EXPECT_EQ(box("inset-s").x1, rel.x1 - 12);
      EXPECT_EQ(box("inset-e").x0, rel.x0 + 20);
      EXPECT_NEAR(box("ts").x1, box("text-start").x1, 0.01);
      EXPECT_NEAR(box("te").x0, box("text-end").x0, 0.01);
    } else {
      EXPECT_EQ(box("end").x1, rel.x1 - 8);
      EXPECT_EQ(box("inset-s").x0, rel.x0 + 12);
      EXPECT_EQ(box("inset-e").x1, rel.x1 - 20);
      EXPECT_NEAR(box("ts").x0, box("text-start").x0, 0.01);
      EXPECT_NEAR(box("te").x1, box("text-end").x1, 0.01);
    }
    // Logical scroll margins and paddings are accepted like the physical ones (no effect on Style).
    EXPECT_EQ(style("scroll")->layout.padding[SideLeft].px, 0);
    EXPECT_EQ(style("scroll")->layout.margin[SideLeft].px, 0);
  }
}

Node* Inline() {
  return div("w-[300px]", el(Tag::Span, "", "one")->test_id("one"), el(Tag::Span, "", "two")->test_id("two"))
      ->attr("dir", "rtl")
      ->test_id("para");
}

TEST(rtl_inline_flow_starts_at_the_right) {
  Screen s;
  route(s);
  s.mount(Inline);
  Rect para = s.box(s.get_by_test_id("para")), one = s.box(s.get_by_test_id("one")), two = s.box(s.get_by_test_id("two"));
  EXPECT_EQ(one.x1, para.x1);
  EXPECT(two.x1 <= one.x0 + 0.01f);
}

TEST(rtl_anchored_start_is_the_right_end) {
  overlay::PlacementInput in;
  in.anchor = {100, 100, 200, 120};
  in.floating = {50, 40};
  in.boundary = {0, 0, 800, 600};
  in.side = SideBottom;
  in.align = overlay::AnchoredAlign::Start;
  in.align_offset = 4;
  overlay::Placement ltr = overlay::compute_placement(in);
  EXPECT_EQ(ltr.pos.x, 104);
  in.rtl = true;
  overlay::Placement rtl = overlay::compute_placement(in);
  EXPECT_EQ(rtl.pos.x + 50, 196);  // the right edges line up, the offset away from them
  EXPECT(rtl.align == overlay::AnchoredAlign::Start);
  // The sides left and right keep their vertical alignment.
  in.side = SideRight;
  overlay::Placement side = overlay::compute_placement(in);
  EXPECT_EQ(side.pos.y, 104);
}

Node* DirectionReader() {
  Direction d = components::use_direction();
  return div("", d == Direction::Rtl ? "rtl" : "ltr")->test_id("read");
}

Node* Provided() {
  return div("", components::DirectionProvider({.direction = Direction::Rtl}, div("", component(DirectionReader))->attr("dir", "rtl")),
                component(DirectionReader));
}

TEST(rtl_direction_provider) {
  Screen s;
  route(s);
  s.mount(Provided);
  EXPECT(s.query_by_text("rtl") != nullptr);
  EXPECT(s.query_by_text("ltr") != nullptr);
}

Node* RtlMenu() {
  using namespace components;
  Node* menu = DropdownMenu({},
                            DropdownMenuTrigger({}, el(Tag::Button, "absolute top-[100px] right-[100px] h-9 w-28", "Open")),
                            DropdownMenuContent({.classes = "w-56"},
                                                DropdownMenuItem({}, "Profile"),
                                                DropdownMenuSub({}, DropdownMenuSubTrigger({}, "Invite users"),
                                                                DropdownMenuSubContent({},
                                                                                       DropdownMenuItem({}, "Email"),
                                                                                       DropdownMenuItem({}, "Message")))));
  return components::DirectionProvider({.direction = Direction::Rtl},
                                       div("relative h-[600px] w-[800px]", menu)->attr("dir", "rtl"));
}

TEST(rtl_menu_content_and_submenu_keys_mirror) {
  using platform::Key;
  Screen s;
  route(s);
  s.mount(RtlMenu);
  s.click(s.get_by_role(testing::Role::Button, "Open"));
  Element* menu = s.get_by_role(testing::Role::Menu);
  REQUIRE(menu);
  // The portal content takes the provider's direction (the top layer is outside the dir="rtl" div).
  EXPECT(detail::is_rtl(menu));
  EXPECT_EQ(menu->style->text.direction, Direction::Rtl);
  Element* sub = s.get_by_role(testing::Role::MenuItem, "Invite users");
  // The chevron (ms-auto) sits at the left end of its row.
  REQUIRE(sub->last);
  EXPECT_NEAR(s.box(sub->last).x0, s.box(sub).x0 + 8, 0.5f);
  s.focus(sub);
  s.key(Key::Right);  // away from the submenu's side: nothing opens
  EXPECT(s.doc.focus == sub);
  s.key(Key::Left);  // opens the submenu, to the left of its trigger
  Element* email = s.get_by_role(testing::Role::MenuItem, "Email");
  EXPECT(s.doc.focus == email);
  EXPECT(s.box(email).x1 <= s.box(sub).x0 + 0.5f);
  s.key(Key::Left);  // not the closing key in right to left
  EXPECT(s.query_by_role(testing::Role::MenuItem, "Email") != nullptr);
  s.key(Key::Right);  // closes it, back to the trigger
  EXPECT(s.query_by_role(testing::Role::MenuItem, "Email") == nullptr);
  EXPECT(s.doc.focus == sub);
}

Node* RtlTabs() {
  using namespace components;
  return div("", Tabs({.default_value = "one"},
                         TabsList({},
                                  TabsTrigger({.value = "one"}, "One"),
                                  TabsTrigger({.value = "two"}, "Two"))))
      ->attr("dir", "rtl");
}

TEST(rtl_roving_arrows_follow_an_inherited_dir) {
  using platform::Key;
  Screen s;
  route(s);
  s.mount(RtlTabs);
  Element* one = s.get_by_role(testing::Role::Tab, "One");
  Element* two = s.get_by_role(testing::Role::Tab, "Two");
  EXPECT(s.box(one).x0 > s.box(two).x0);  // the first tab on the right
  s.focus(one);
  s.key(Key::Left);  // the next tab in right to left
  EXPECT(s.doc.focus == two);
  s.key(Key::Right);
  EXPECT(s.doc.focus == one);
}

static Str g_auto_dir = "rtl";

Node* AutoMargins() {
  return div("flex w-[300px]", div("w-10 h-4")->test_id("text"), div("ms-auto size-4")->test_id("push"),
                div("me-auto size-4")->test_id("pull"))
      ->attr("dir", g_auto_dir)
      ->test_id("row");
}

// Logical auto margins stay auto on the mirrored side (ms-auto pushes an item to the row's end).
TEST(rtl_logical_auto_margins) {
  static const Str kDirs[] = {"rtl", "ltr"};
  for (Str dir : kDirs) {
    g_auto_dir = dir;
    bool rtl = dir == Str("rtl");
    Screen s;
    route(s);
    s.mount(AutoMargins);
    Element* push = s.get_by_test_id("push");
    Side start = rtl ? SideRight : SideLeft, end = rtl ? SideLeft : SideRight;
    EXPECT(push->style->layout.margin[start].kind == LenKind::Auto);
    EXPECT(push->style->layout.margin[end].kind != LenKind::Auto);
    EXPECT(s.get_by_test_id("pull")->style->layout.margin[end].kind == LenKind::Auto);
    Rect row = s.box(s.get_by_test_id("row")), text = s.box(s.get_by_test_id("text"));
    Rect a = s.box(push), b = s.box(s.get_by_test_id("pull"));
    // The free space splits between push's start and pull's end.
    if (rtl) {
      EXPECT_EQ(text.x1, row.x1);
      EXPECT_NEAR(text.x0 - a.x1, 114, 0.01);
      EXPECT_EQ(b.x1, a.x0);
      EXPECT_NEAR(b.x0 - row.x0, 114, 0.01);
    } else {
      EXPECT_EQ(text.x0, row.x0);
      EXPECT_NEAR(a.x0 - text.x1, 114, 0.01);
      EXPECT_EQ(b.x0, a.x1);
      EXPECT_NEAR(row.x1 - b.x1, 114, 0.01);
    }
  }
}
Node* RtlToggles() {
  using namespace components;
  return div("", ToggleGroup({.variant = ToggleVariant::Outline, .label = "Align"},
                                ToggleGroupItem({.value = "a", .label = "First"}, "A"),
                                ToggleGroupItem({.value = "b", .label = "Last"}, "B")))
      ->attr("dir", "rtl");
}

// A joined group keeps sharp corners and overlaps 1px borders on the logical start (-ms-px).
TEST(rtl_joined_toggle_group_rounds_its_outer_ends) {
  Screen s;
  route(s);
  s.mount(RtlToggles);
  Element* first = s.get_by_role(testing::Role::Radio, "First");
  Element* last = s.get_by_role(testing::Role::Radio, "Last");
  REQUIRE(first && last);
  EXPECT_NEAR(s.box(first).x0, s.box(last).x1 - 1.f, 0.5f);
  EXPECT(first->style->radius[CornerTopRight] == 0 && first->style->radius[CornerTopLeft] == 0);
  EXPECT(last->style->radius[CornerTopLeft] == 0 && last->style->radius[CornerTopRight] == 0);
  EXPECT_EQ(first->style->layout.border[SideRight], 1.f);
  EXPECT_EQ(last->style->layout.border[SideRight], 1.f);
}


Node* RtlDialog() {
  using namespace components;
  Node* dialog = Dialog({},
                        DialogTrigger({}, Button({}, "Edit")),
                        DialogContent({}, DialogHeader({}, DialogTitle({}, "Profile"))));
  return components::DirectionProvider({.direction = Direction::Rtl}, div("", dialog)->attr("dir", "rtl"));
}

// A dialog in the top layer takes the provider's direction: its close button (end-4) on the left.
TEST(rtl_dialog_takes_the_provided_direction) {
  Screen s;
  route(s);
  s.mount(RtlDialog);
  s.click(s.get_by_role(testing::Role::Button, "Edit"));
  Element* dialog = s.get_by_role(testing::Role::Dialog, "Profile");
  REQUIRE(dialog);
  EXPECT_EQ(dialog->style->text.direction, Direction::Rtl);
  Element* close = s.within(dialog).get_by_role(testing::Role::Button, "Close");
  REQUIRE(close);
  EXPECT_NEAR(s.box(close).x0, s.box(dialog).x0 + 1 + 16, 0.5f);  // its border, then end-4
  // The header aligns its text to the start (sm:text-start, not text-left): the title at the right.
  Element* title = s.within(dialog).get_by_text("Profile");
  REQUIRE(title);
  EXPECT(title->style->text.align == TextAlign::Start);
}

Node* RtlAccents() {
  using namespace components;
  return div("w-[400px]", Alert({.variant = AlertVariant::Destructive}, "Alert")->test_id("alert"),
                Textarea({.id = "rtl-textarea"})->test_id("textarea"))
      ->attr("dir", "rtl");
}

// Accent borders on the inline start (alert) move to the right, with their color; textarea is flat 1 px.
TEST(rtl_start_accent_borders) {
  Screen s;
  route(s);
  s.mount(RtlAccents);
  const Style* alert = s.get_by_test_id("alert")->style;
  EXPECT_EQ(alert->layout.border[SideRight], 4);
  EXPECT_EQ(alert->layout.border[SideLeft], 0);
  EXPECT(alert->border_color[SideRight] != alert->border_color[SideTop]);
  const Style* area = s.get_by_test_id("textarea")->style;
  EXPECT_EQ(area->layout.border[SideRight], 1);
  EXPECT_EQ(area->layout.border[SideLeft], 1);
}


// dir="auto" on a box: the direction of the first strong character of its text in tree order,
// skipping text controls and descendants with their own dir; the parent's direction without one.
static const char kShalom[] = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";
static Str g_auto_a, g_auto_b, g_auto_outer;
static bool g_auto_own_dir = false;

Node* AutoRow() {
  Node* a = div("w-10 h-4", el(Tag::Span, "", g_auto_a))->test_id("a");
  if (g_auto_own_dir) a->attr("dir", "ltr");
  Node* row = div("flex w-[300px] h-10", el(Tag::Input, "w-10 h-4")->default_value("Hi")->test_id("input"), a,
                     div("w-20 h-4", g_auto_b)->test_id("b"))
                  ->attr("dir", "auto")
                  ->test_id("row");
  Node* outer = div("w-[300px]", row);
  if (g_auto_outer.len()) outer->attr("dir", g_auto_outer);
  return outer;
}

// The row's direction, inherited by b, and its flex order: the input first, then a.
static void expect_auto_row(Screen& s, bool rtl, int line) {
  Element* row_el = s.get_by_test_id("row");
  Rect row = s.box(row_el), input = s.box(s.get_by_test_id("input")), a = s.box(s.get_by_test_id("a"));
  Direction want = rtl ? Direction::Rtl : Direction::Ltr;
  EXPECTF(row_el->style->text.direction == want, "line %d: row direction", line);
  EXPECTF(s.get_by_test_id("b")->style->text.direction == want, "line %d: inherited direction", line);
  if (rtl) EXPECTF(input.x1 == row.x1 && a.x1 == input.x0, "line %d: not right to left", line);
  else EXPECTF(input.x0 == row.x0 && a.x0 == input.x1, "line %d: not left to right", line);
}

static void auto_row(Str a, Str b, Str outer, bool own_dir, bool rtl, int line) {
  g_auto_a = a;
  g_auto_b = b;
  g_auto_outer = outer;
  g_auto_own_dir = own_dir;
  Screen s;
  route(s);
  s.mount(AutoRow);
  expect_auto_row(s, rtl, line);
  g_auto_a = g_auto_b = g_auto_outer = {};
  g_auto_own_dir = false;
}

TEST(rtl_dir_auto_box_hebrew_first) { auto_row(kShalom, "Hello", {}, false, true, __LINE__); }

// "Hi" in the input comes first but does not count.
TEST(rtl_dir_auto_box_latin_first) { auto_row("Hello", kShalom, {}, false, false, __LINE__); }

TEST(rtl_dir_auto_box_neutral_takes_the_parent_direction) {
  auto_row("123", "4.5 !", {}, false, false, __LINE__);
  auto_row("123", "4.5 !", "rtl", false, true, __LINE__);
}

// a's "Hello" sits under its own dir="ltr": skipped, so b's Hebrew decides.
TEST(rtl_dir_auto_box_skips_a_child_with_its_own_dir) {
  auto_row("Hello", kShalom, {}, true, true, __LINE__);
}

static StateHandle<bool> g_auto_hebrew;

Node* AutoToggle() {
  StateHandle<bool> hebrew = g_auto_hebrew = use_state(false);
  return div("w-[300px]",
                div("flex w-[300px] h-10", el(Tag::Input, "w-10 h-4")->default_value("Hi")->test_id("input"),
                       div("w-10 h-4", el(Tag::Span, "", hebrew.get() ? Str(kShalom) : Str("Hello")))
                           ->test_id("a"),
                       div("w-20 h-4", "123")->test_id("b"))
                    ->attr("dir", "auto")
                    ->test_id("row"));
}

// Changing the text below a dir="auto" box changes its direction on the next frame, both ways.
TEST(rtl_dir_auto_box_follows_a_text_change) {
  Screen s;
  route(s);
  s.mount(AutoToggle);
  expect_auto_row(s, false, __LINE__);
  g_auto_hebrew.set(true);
  s.act();
  expect_auto_row(s, true, __LINE__);
  g_auto_hebrew.set(false);
  s.act();
  expect_auto_row(s, false, __LINE__);
}

// A text change inside a hidden subtree (display: none keeps its layout marks) still reaches the
// dir="auto" box above it, every time.
static StateHandle<Str> g_hidden_text;

Node* AutoHiddenText() {
  StateHandle<Str> text = g_hidden_text = use_state(Str("Hello"));
  return div("w-[300px]", div("flex w-[300px] h-10",
                                    div("", el(Tag::Span, "", text.get()))->attr("hidden", ""),
                                    el(Tag::Span, "", Str(kShalom)))
                                 ->attr("dir", "auto")
                                 ->test_id("row"));
}

TEST(rtl_dir_auto_box_follows_hidden_text) {
  Screen s;
  route(s);
  s.mount(AutoHiddenText);
  Element* row = s.get_by_test_id("row");
  EXPECT(row->style->text.direction == Direction::Ltr);
  g_hidden_text.set("123");
  s.act();
  EXPECT(row->style->text.direction == Direction::Rtl);
  g_hidden_text.set("Hello");
  s.act();
  EXPECT(row->style->text.direction == Direction::Ltr);
}

// A style change beside a large hidden subtree: the dir="auto" check before the style walk follows
// the changed path only, not the hidden rows.
Node* AutoHiddenRows() {
  constexpr u32 kRows = 2000;
  Node** rows = alloc<Node*>(kRows);
  for (u32 i = 0; i < kRows; i++) rows[i] = div("h-4", "Row")->key(i);
  return div("w-[300px]", div("", Slice<Node*>(rows, kRows))->attr("hidden", ""),
                div("", "Hello")->attr("dir", "auto")->test_id("chip"),
                el(Tag::Button, "h-6 w-10 hover:bg-red-500", "Go")->test_id("go"));
}

TEST(rtl_dir_auto_check_skips_hidden_subtrees) {
  Screen s;
  route(s);
  s.mount(AutoHiddenRows);
  EXPECT(s.get_by_test_id("chip")->style->text.direction == Direction::Ltr);
  Element* go = s.get_by_test_id("go");
  s.hover(go);
  s.unhover();
  u64 before = iw_test_dir_auto_visits;
  s.hover(go);
  EXPECT(go->style->background.a > 0);
  EXPECTF(iw_test_dir_auto_visits - before < 20, "%llu elements visited",
          (unsigned long long)(iw_test_dir_auto_visits - before));
}

TEST(rtl_switch_thumb_stays_inside_track) {
  using namespace components;
  static const Str kDirs[] = {"ltr", "rtl"};
  for (Str dir : kDirs) {
    for (u32 small = 0; small < 2; ++small) {
      Screen s;
      route(s);
      struct Props {
        Str dir;
        bool small;
      };
      s.mount(
          +[](const Props& p) {
            return div("p-4", Switch({.size = p.small ? SwitchSize::Sm : SwitchSize::Default, .label = "Toggle"}))
                ->attr("dir", p.dir);
          },
          Props{dir, small != 0});
      Element* sw = s.get_by_role(testing::Role::Switch, "Toggle");
      REQUIRE(sw && sw->first);
      Element* thumb = sw->first;
      Rect track = s.box(sw), off = s.box(thumb);
      EXPECT(off.x0 >= track.x0 && off.x1 <= track.x1);
      s.click(sw);
      Rect on = s.box(thumb);
      EXPECT(on.x0 >= track.x0 && on.x1 <= track.x1);
      if (dir == "rtl") {
        EXPECT(on.x0 < off.x0);
      } else {
        EXPECT(on.x0 > off.x0);
      }
      EXPECT_NEAR(off.x0 - track.x0, track.x1 - on.x1, 0.5f);
      EXPECT_NEAR(track.x1 - off.x1, on.x0 - track.x0, 0.5f);
    }
  }
}

TEST(rtl_code_block_copy_tooltip_and_language_tabs) {
  using platform::Key;
  using testing::Role;
  static constexpr CodeFile kFiles[] = {
      {"main.cpp", syntax::Lang::Cpp, "int main() { return 0; }", {}},
      {"main.py", syntax::Lang::Python, "print(1)", {}},
      {"main.rs", syntax::Lang::Rust, "fn main() {}", {}},
  };
  static const Str kDirs[] = {"rtl", "ltr"};
  for (Str dir : kDirs) {
    Screen s({.viewport = {420, 260}});
    route(s);
    s.mount(
        +[](const Str& d) {
          return div("w-[360px] p-4", CodeBlock({{kFiles, 3}, "Sample", false}))->attr("dir", d)->test_id("host");
        },
        dir);
    Element* host = s.get_by_test_id("host");
    Element* copy = s.get_by_role(Role::Button, "Copy code");
    REQUIRE(host && host->first && copy && copy->last);
    Element* block = host->first;
    Element* tip = copy->last;
    s.hover(copy);
    Rect tip_box = s.box(tip), block_box = s.box(block);
    EXPECT(tip_box.w() > 0 && tip_box.h() > 0);
    EXPECTF(tip_box.x0 >= block_box.x0 - 0.5f && tip_box.x1 <= block_box.x1 + 0.5f,
            "dir=%.*s tip=[%.1f, %.1f] block=[%.1f, %.1f]", (int)dir.len(), dir.ptr, tip_box.x0, tip_box.x1, block_box.x0,
            block_box.x1);

    Array<Element*> tabs = s.get_all_by_role(Role::Tab);
    REQUIRE_EQ(tabs.len, 3u);
    s.focus(tabs[0]);
    if (dir == "rtl") {
      EXPECT(s.box(tabs[0]).x0 > s.box(tabs[1]).x0);
      s.key(Key::Left);
      EXPECT(s.doc.focus == tabs[1]);
      s.key(Key::Left);
      EXPECT(s.doc.focus == tabs[2]);
      s.key(Key::Right);
      EXPECT(s.doc.focus == tabs[1]);
    } else {
      EXPECT(s.box(tabs[0]).x0 < s.box(tabs[1]).x0);
      s.key(Key::Right);
      EXPECT(s.doc.focus == tabs[1]);
      s.key(Key::Left);
      EXPECT(s.doc.focus == tabs[0]);
    }
    s.key(Key::End);
    EXPECT(s.doc.focus == tabs[2]);
    s.key(Key::Home);
    EXPECT(s.doc.focus == tabs[0]);
  }
}
}  // namespace iw::ui::test_rtl
