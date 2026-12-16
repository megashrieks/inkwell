// inkwell ui form controls and display components (ui/components): Checkbox and Switch (form.h), Radio
// Group, Toggle, Toggle Group, Tabs, Button Group, Alert, Empty and Item: the default semantics
// (roles, aria-*, data-state, keyboard and focus), the component's styles, and what renders when.
#include "test.h"
#include "ui/components/components.h"
#include "ui/testing.h"
#include "../apps/gallery/button_group_demo.h"
#include "../apps/gallery/gallery_app.h"

namespace iw::ui::test_controls {

using testing::Role;
using testing::Screen;
using testing::ScreenOptions;
using platform::Key;
using namespace components;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

static Str attr_of(const Element* el, Str name) {
  const Attr* a = el ? find_attr(el, name) : nullptr;
  return a ? a->value : Str("(none)");
}

static bool has_attr(const Element* el, Str name) { return el && find_attr(el, name); }

// The first element with data-slot=slot in el's subtree (el included), or null.
static Element* slot_in(Element* el, Str slot) {
  if (!el) return nullptr;
  if (attr_of(el, "data-slot") == slot) return el;
  for (Element* c = el->first; c; c = c->next)
    if (Element* f = slot_in(c, slot)) return f;
  return nullptr;
}

static bool near(Color a, Color b, i32 tol = 3) {
  return abs((i32)a.r - (i32)b.r) <= tol && abs((i32)a.g - (i32)b.g) <= tol && abs((i32)a.b - (i32)b.b) <= tol &&
         abs((i32)a.a - (i32)b.a) <= tol;
}

// the component's light theme tokens (default zinc-and-blue palette).
constexpr Color kPrimary = rgb(0x2563eb), kInputBorder = rgb(0xe4e4e7), kAccent = rgb(0xf4f4f5), kMuted = rgb(0xf4f4f5),
                kDestructive = rgb(0xef4444), kWhite = rgb(0xffffff);

// ---------------------------------------------------------------------------------------------
// Checkbox (form.h)

static u32 g_changes = 0;
static bool g_last = false;
static bool g_accept = true;  // the controlled parent takes the change
static StateHandle<bool> g_agree;

Node* CheckboxHost() {
  StateHandle<bool> agree = use_state(false);
  g_agree = agree;
  auto record = [](bool on) {
    g_changes++;
    g_last = on;
  };
  return div(
      "flex flex-col gap-4 p-4",
      div("flex items-center gap-3", Checkbox({.id = "terms", .on_checked_change = record}), Label({.for_id = "terms"}, "Accept terms")),
      div("flex items-center gap-3", Checkbox({.default_checked = true, .id = "news"}),
             Label({.for_id = "news"}, "Newsletter")),
      div("flex items-center gap-3",
             Checkbox({.checked = agree.get(),
                           .id = "agree",
                           .on_checked_change =
                               [agree](bool on) {
                                 if (g_accept) agree.set(on);
                               }}),
             Label({.for_id = "agree"}, "Controlled")),
      div("flex items-center gap-3", Checkbox({.indeterminate = true, .id = "some"}),
             Label({.for_id = "some"}, "Some")),
      div("flex items-center gap-3", Checkbox({.disabled = true, .id = "off"}), Label({.for_id = "off"}, "Disabled")));
}

TEST(ui_controls_checkbox_uncontrolled_controlled_and_indeterminate) {
  Screen s;
  route(s);
  g_changes = 0;
  g_accept = true;
  s.mount(CheckboxHost);
  Element* terms = s.get_by_role(Role::Checkbox, "Accept terms");
  Element* news = s.get_by_role(Role::Checkbox, "Newsletter");
  Element* agree = s.get_by_role(Role::Checkbox, "Controlled");
  Element* some = s.get_by_role(Role::Checkbox, "Some");
  Element* off = s.get_by_role(Role::Checkbox, "Disabled");
  REQUIRE(terms && news && agree && some && off);
  // the default attributes: a button of type button, aria-checked and data-state; the indicator (a span
  // with the check icon) only while checked.
  EXPECT_EQ(terms->tag, Tag::Button);
  EXPECT_EQ(attr_of(terms, "type"), "button");
  EXPECT_EQ(attr_of(terms, "data-slot"), "checkbox");
  EXPECT_EQ(attr_of(terms, "aria-checked"), "false");
  EXPECT_EQ(attr_of(terms, "data-state"), "unchecked");
  EXPECT(!slot_in(terms, "checkbox-indicator"));
  EXPECT_EQ(attr_of(news, "aria-checked"), "true");
  Element* mark = slot_in(news, "checkbox-indicator");
  REQUIRE(mark);
  EXPECT_EQ(mark->tag, Tag::Span);
  EXPECT_EQ(attr_of(mark, "data-state"), "checked");
  EXPECT(mark->first && mark->first->tag == Tag::Icon && mark->first->icon == icons::Check);
  EXPECT(near(news->style->background, kPrimary));
  EXPECT(news->style->background.a == 255 && terms->style->background.a == 0);
  EXPECT_EQ(news->style->border_color[0], kPrimary);
  EXPECT_EQ(terms->style->border_color[0], kInputBorder);
  // Uncontrolled: a press checks and unchecks, on_change hears the new state.
  s.click(terms);
  EXPECT_EQ(attr_of(terms, "aria-checked"), "true");
  EXPECT_EQ(attr_of(terms, "data-state"), "checked");
  EXPECT(slot_in(terms, "checkbox-indicator"));
  EXPECT(g_changes == 1 && g_last);
  s.click(terms);
  EXPECT_EQ(attr_of(terms, "data-state"), "unchecked");
  EXPECT(!slot_in(terms, "checkbox-indicator"));
  EXPECT(g_changes == 2 && !g_last);
  // Space toggles; Enter does not (WAI-ARIA checkboxes, the reference prevents it).
  s.focus(terms);
  s.key(Key::Space);
  EXPECT_EQ(attr_of(terms, "aria-checked"), "true");
  s.key(Key::Enter);
  EXPECT_EQ(attr_of(terms, "aria-checked"), "true");
  EXPECT_EQ(g_changes, 3);
  // A press on a checked one unchecks it.
  s.click(news);
  EXPECT_EQ(attr_of(news, "data-state"), "unchecked");
  // Controlled: shows what the parent passes; a parent that refuses keeps it unchecked.
  g_accept = false;
  s.click(agree);
  EXPECT_EQ(attr_of(agree, "aria-checked"), "false");
  EXPECT(!g_agree.get());
  g_accept = true;
  s.click(agree);
  EXPECT_EQ(attr_of(agree, "aria-checked"), "true");
  EXPECT(g_agree.get());
  g_agree.set(false);  // the parent changes it on its own
  s.act();
  EXPECT_EQ(attr_of(agree, "data-state"), "unchecked");
  // Indeterminate: aria-checked mixed, a dash over no fill; a press checks it.
  EXPECT_EQ(attr_of(some, "aria-checked"), "mixed");
  EXPECT_EQ(attr_of(some, "data-state"), "indeterminate");
  Element* dash = slot_in(some, "checkbox-indicator");
  REQUIRE(dash);
  EXPECT_EQ(attr_of(dash, "data-state"), "indeterminate");
  EXPECT_EQ(some->style->background.a, 0);
  s.click(some);
  EXPECT_EQ(attr_of(some, "aria-checked"), "true");
  s.click(some);
  EXPECT_EQ(attr_of(some, "aria-checked"), "false");
  // Disabled: data-disabled, no press, out of the tab order, half opacity.
  EXPECT(has_attr(off, "disabled") && has_attr(off, "data-disabled"));
  EXPECT_EQ(off->style->opacity, 0.5f);
  s.click(off);
  EXPECT_EQ(attr_of(off, "aria-checked"), "false");
  s.blur();
  Element* seen[8] = {};
  for (u32 i = 0; i < 8; i++) {
    s.tab();
    seen[i] = s.doc.focus;
    EXPECT(s.doc.focus != off);
  }
  EXPECT(seen[0] == terms && seen[1] == news && seen[2] == agree && seen[3] == some && seen[4] == terms);
}

// A controlled checkbox in a parent that renders again with the same props is skipped (memo), and
// toggling an uncontrolled one renders that checkbox only, without heap allocations once warm. The
// ids are the same views on each render: props compare a caller's text by pointer and length, so
// ids built with fmt on each render would render the 20 checkboxes again.
static StateHandle<u32> g_ticks;
constexpr Str kRowIds[] = {"c0",  "c1",  "c2",  "c3",  "c4",  "c5",  "c6",  "c7",  "c8",  "c9",
                           "c10", "c11", "c12", "c13", "c14", "c15", "c16", "c17", "c18", "c19"};

Node* CheckboxList() {
  g_ticks = use_state(0u);
  (void)g_ticks.get();
  return div("flex flex-col gap-2 p-4", repeat(20, [&](u32 i) {
    return div("flex items-center gap-2", Checkbox({.id = kRowIds[i]}), Label({.for_id = kRowIds[i]}, fmt("Row %u", i)))
        ->key(i);
  }));
}

TEST(ui_controls_checkbox_renders_alone) {
  Screen s;
  route(s);
  s.mount(CheckboxList);
  g_ticks.set(1);
  s.act();
  EXPECT_EQ(s.rt.stats.render.rendered, 1);  // the list only: the 20 checkboxes kept their props
  Element* row = s.get_by_role(Role::Checkbox, "Row 7");
  REQUIRE(row);
  for (u32 i = 0; i < 4; i++) s.click(row);  // warm up
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 10; i++) {
    s.click(row);
    EXPECT_EQ(s.rt.stats.render.rendered, 1);
  }
  EXPECT_EQ(heap_alloc_count() - a0, 0);
  EXPECT_EQ(attr_of(row, "aria-checked"), "false");
}

// Its parent's state String as the label: a rename frees the buffer the checkbox's last props
// viewed, and the props compare does not read it (pointer and length, not text).
Node* CheckboxNamedByState() {
  StateHandle<String> name = use_state_with([] { return String(Str("Alpha")); });
  return div("flex gap-2 p-4", Checkbox({.label = name.get().str()}),
                Button({.on_click = [name] { name.set(String(Str("Bravo"))); }}, "Rename"));
}

TEST(ui_controls_checkbox_label_from_parent_state) {
  Screen s;
  route(s);
  s.mount(CheckboxNamedByState);
  REQUIRE(s.query_by_role(Role::Checkbox, "Alpha"));
  s.click(s.get_by_role(Role::Button, "Rename"));
  EXPECT(s.query_by_role(Role::Checkbox, "Bravo"));
  EXPECT_EQ(s.errors, 0u);
}

// Ui::verify compares a view-compared label by text: a fmt label made again is pure, and one
// that reads a global (not state) is reported once the global changes.
static i32 g_label_row = 7;

Node* CheckboxRowLabel() { return div("flex gap-2 p-4", Checkbox({.label = fmt("Row %d", g_label_row)})); }

TEST(ui_controls_verify_compares_label_text) {
  g_label_row = 7;
  Screen s;
  route(s);
  s.mount(CheckboxRowLabel);
  String report;
  EXPECTF(s.ui.verify(&report), "%s", report.c_str());
  g_label_row = 8;  // read during render without being state
  EXPECT(!s.ui.verify(&report));
  EXPECT(find(report.str(), "props of a child differ") >= 0);
}

// ---------------------------------------------------------------------------------------------
// Switch (form.h)

Node* SwitchHost() {
  return div("flex flex-col gap-4 p-4",
                div("flex items-center space-x-2", Switch({.id = "airplane-mode"}), Label({.for_id = "airplane-mode"}, "Airplane Mode")),
                div("flex items-center space-x-2", Switch({.default_checked = true, .size = SwitchSize::Sm, .id = "wifi"}),
                       Label({.for_id = "wifi"}, "Wi-Fi")),
                div("flex items-center space-x-2", Switch({.disabled = true, .id = "bt"}),
                       Label({.for_id = "bt"}, "Bluetooth")));
}

TEST(ui_controls_state168_switch_invalid) {
  Screen s;
  s.mount(+[]() {
    return div("", Checkbox({.invalid = true, .label = "Reference"}),
                  Switch({.invalid = true, .label = "Alerts"}));
  });
  auto* control = s.get_by_role(Role::Switch, "Alerts");
  auto* reference = s.get_by_role(Role::Checkbox, "Reference");
  REQUIRE(control && reference);
  Color rim = reference->style->border_color[0], idle = control->style->background;
  EXPECT_EQ(attr_of(control, "aria-invalid"), "true");
  EXPECT_EQ(control->style->border_color[0], rim);
  s.tab();
  s.tab();
  REQUIRE(s.doc.focus == control);
  EXPECT_EQ(control->style->border_color[0], rim);
  s.click(control);
  EXPECT_EQ(control->style->border_color[0], rim);
  EXPECT(control->style->background != idle);
  EXPECT_EQ(attr_of(control, "aria-checked"), "true");
}

TEST(ui_controls_state168_mixed_glyph) {
  Screen s({.pixels = true});
  s.mount(+[]() {
    return div("p-4", Checkbox({.indeterminate = true, .label = "Rows"}));
  });
  auto* box = s.get_by_role(Role::Checkbox, "Rows");
  REQUIRE(box);
  auto* indicator = slot_in(box, "checkbox-indicator");
  REQUIRE(indicator && indicator->first);
  EXPECT_EQ(attr_of(box, "aria-checked"), "mixed");
  Rect glyph = s.box(indicator->first);
  i32 x = (i32)(glyph.x0 + glyph.w() * 0.72f), y = (i32)(glyph.y0 + glyph.h() * 0.5f);
  EXPECT(s.pixel(x, y) != s.pixel(x, y + 3));
  EXPECT_EQ(indicator->first->icon, icons::Minus);
  s.click(box);
  EXPECT_EQ(attr_of(box, "aria-checked"), "true");
  REQUIRE(slot_in(box, "checkbox-indicator"));
  EXPECT_EQ(slot_in(box, "checkbox-indicator")->first->icon, icons::Check);
}

TEST(ui_controls_checkbox_invalid_checked_and_focus_ring) {
  auto luminance = [](Color c) {
    auto ch = [](u8 v) {
      f64 s = v / 255.0;
      return s <= 0.04045 ? s / 12.92 : pow((s + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * ch(c.r) + 0.7152 * ch(c.g) + 0.0722 * ch(c.b);
  };
  auto contrast = [&](Color fg, Color bg) {
    f64 a = fg.a / 255.0;
    auto blend = [&](u8 f, u8 b) -> u8 { return (u8)(f * a + b * (1.0 - a) + 0.5); };
    Color flat = {blend(fg.r, bg.r), blend(fg.g, bg.g), blend(fg.b, bg.b), 255};
    f64 l1 = luminance(flat), l2 = luminance(bg);
    return (max(l1, l2) + 0.05) / (min(l1, l2) + 0.05);
  };
  auto ring_color = [](const Style* st, Color* out) {
    if (!st || !st->shadows) return false;
    for (u16 i = 0; i < st->shadows->count; ++i) {
      const Shadow& sh = st->shadows->layers[i];
      if (sh.source == ShadowFromRing && sh.spread > 0 && sh.color.a > 0) {
        *out = sh.color;
        return true;
      }
    }
    return false;
  };
  constexpr ThemeMode modes[] = {ThemeMode::Light, ThemeMode::Dark};
  for (ThemeMode mode : modes) {
    Screen s;
    route(s);
    s.rt.theme.set_mode(mode);
    s.mount(+[]() {
      return div("bg-background p-4 flex gap-3", Checkbox({.invalid = true, .label = "Unchecked"}),
                    Checkbox({.default_checked = true, .invalid = true, .label = "Checked"}),
                    div("size-2 border border-destructive bg-background")->test_id("ref"));
    });
    Element* unchecked = s.get_by_role(Role::Checkbox, "Unchecked");
    Element* checked = s.get_by_role(Role::Checkbox, "Checked");
    Element* ref = s.get_by_test_id("ref");
    REQUIRE(unchecked && checked && ref);
    Color destructive = ref->style->border_color[0], bg = ref->style->background;
    EXPECT_EQ(unchecked->style->border_color[0], destructive);
    EXPECT_EQ(checked->style->border_color[0], destructive);

    // Keyboard focus on invalid unchecked checkbox must show a visible focus ring.
    s.tab();
    REQUIRE(s.doc.focus == unchecked);
    Color ring{};
    EXPECT(ring_color(unchecked->style, &ring));
    EXPECTF(contrast(ring, bg) >= 2.9, "mode %u unchecked ring contrast %.2f", (u32)mode, contrast(ring, bg));

    // Keyboard focus on invalid checked checkbox keeps destructive border and focus ring.
    s.tab();
    REQUIRE(s.doc.focus == checked);
    EXPECT_EQ(checked->style->border_color[0], destructive);
    EXPECT(ring_color(checked->style, &ring));
    EXPECTF(contrast(ring, bg) >= 2.9, "mode %u checked ring contrast %.2f", (u32)mode, contrast(ring, bg));

    // Toggling an invalid checkbox to checked preserves its destructive border.
    s.click(unchecked);
    EXPECT_EQ(attr_of(unchecked, "aria-checked"), "true");
    EXPECT_EQ(unchecked->style->border_color[0], destructive);
  }
}

TEST(ui_controls_state168_warm_focus_allocations) {
  Screen s({.viewport = {320, 320}, .pixels = true});
  s.mount(+[]() {
    static constexpr NativeSelectOption rows[] = {{"pear", "Pear"}};
    return div("flex flex-col gap-2 p-2",
                  Input({}), Textarea({}), InputGroup({}, InputGroupInput({.invalid = true})),
                  Switch({.invalid = true}), Select({.options = {rows, 1}, .invalid = true}),
                  Checkbox({.indeterminate = true}));
  });
  auto cycle = [&] {
    for (u32 i = 0; i < 6; ++i) {
      s.tab();
      s.advance(200);
    }
  };
  cycle();
  cycle();
  u64 start = heap_alloc_count();
  cycle();
  EXPECT_EQ(heap_alloc_count() - start, 0u);
}

TEST(ui_controls_switch_toggles_and_sizes) {
  Screen s;
  route(s);
  s.mount(SwitchHost);
  Element* plane = s.get_by_role(Role::Switch, "Airplane Mode");
  Element* wifi = s.get_by_role(Role::Switch, "Wi-Fi");
  Element* bt = s.get_by_role(Role::Switch, "Bluetooth");
  REQUIRE(plane && wifi && bt);
  EXPECT_EQ(attr_of(plane, "type"), "button");
  EXPECT_EQ(attr_of(plane, "data-size"), "default");
  EXPECT_EQ(attr_of(plane, "aria-checked"), "false");
  Element* thumb = slot_in(plane, "switch-thumb");
  REQUIRE(thumb);
  EXPECT_EQ(attr_of(thumb, "data-state"), "unchecked");
  // Default size: 36 x 20 px (h-5 w-9), a 16 px thumb; the track is bg-input unchecked.
  Rect track = s.box(plane), t = s.box(thumb);
  EXPECT_NEAR(track.w(), 36, 0.01);
  EXPECT_NEAR(track.h(), 20, 0.01);
  EXPECT_NEAR(t.w(), 16, 0.01);
  EXPECT_NEAR(t.x0 - track.x0, 2, 0.01);  // inside the 2 px transparent border
  EXPECT(near(plane->style->background, kInputBorder));
  // A press: checked, bg-primary, the thumb slides by its full width.
  s.click(plane);
  EXPECT_EQ(attr_of(plane, "aria-checked"), "true");
  EXPECT_EQ(attr_of(thumb, "data-state"), "checked");
  EXPECT(near(plane->style->background, kPrimary));
  EXPECT_NEAR(s.box(thumb).x0 - track.x0, 2 + 16, 0.01);
  // A switch takes Enter and Space.
  s.focus(plane);
  s.key(Key::Enter);
  EXPECT_EQ(attr_of(plane, "aria-checked"), "false");
  s.key(Key::Space);
  EXPECT_EQ(attr_of(plane, "aria-checked"), "true");
  // Size sm: 28 x 16 px, a 12 px thumb; default_checked.
  EXPECT_EQ(attr_of(wifi, "data-size"), "sm");
  EXPECT_EQ(attr_of(wifi, "data-state"), "checked");
  EXPECT_NEAR(s.box(wifi).w(), 28, 0.01);
  EXPECT_NEAR(s.box(wifi).h(), 16, 0.01);
  EXPECT_NEAR(s.box(slot_in(wifi, "switch-thumb")).w(), 12, 0.01);
  // Disabled: data-disabled on the root and the thumb, no toggling.
  EXPECT(has_attr(bt, "data-disabled") && has_attr(slot_in(bt, "switch-thumb"), "data-disabled"));
  s.click(bt);
  EXPECT_EQ(attr_of(bt, "aria-checked"), "false");
}

// `checked` set: the parent owns the state. A press asks through on_checked_change with the state it
// leads to, and the control keeps what the parent passes.
static u32 g_check_asks = 0;
static bool g_check_to = true;
static StateHandle<bool> g_check_kept;

Node* CheckedFollowsParent() {
  StateHandle<bool> kept = use_state(true);
  g_check_kept = kept;
  auto ask = [](bool to) {
    g_check_asks++;
    g_check_to = to;
  };
  return div("flex gap-3 p-4", Checkbox({.checked = kept.get(), .label = "Kept box", .on_checked_change = ask}),
                Switch({.checked = kept.get(), .label = "Kept switch", .on_checked_change = ask}));
}

TEST(ui_controls_checked_follows_the_parent) {
  Screen s;
  route(s);
  g_check_asks = 0;
  s.mount(CheckedFollowsParent);
  Element* box = s.get_by_role(Role::Checkbox, "Kept box");
  Element* sw = s.get_by_role(Role::Switch, "Kept switch");
  REQUIRE(box && sw);
  EXPECT_EQ(attr_of(box, "aria-checked"), "true");
  EXPECT_EQ(attr_of(sw, "aria-checked"), "true");
  s.click(box);
  EXPECT(g_check_asks == 1 && !g_check_to);
  EXPECT_EQ(attr_of(box, "aria-checked"), "true");
  s.click(sw);
  EXPECT(g_check_asks == 2 && !g_check_to);
  EXPECT_EQ(attr_of(sw, "aria-checked"), "true");
  // The parent stores false: both controls follow.
  g_check_kept.set(false);
  s.act();
  EXPECT_EQ(attr_of(box, "aria-checked"), "false");
  EXPECT_EQ(attr_of(sw, "aria-checked"), "false");
}

// ---------------------------------------------------------------------------------------------
// Radio Group (radio_group.h) and roving focus (roving_focus.h)

static Node* MedallionChoices() {
  using namespace components;
  return div("p-4 bg-background",
      RadioGroup({.default_value = "atlas", .required = true, .classes = "flex gap-4", .label = "Map"},
                 RadioGroupItem({.value = "atlas", .label = "Atlas"}),
                 RadioGroupItem({.value = "locked", .disabled = true, .label = "Locked"}),
                 RadioGroupItem({.value = "leaf", .id = "leaf", .classes = "size-8 bg-destructive"}),
                 Label({.for_id = "leaf"}, "Leaf")));
}

TEST(ui_radio_medallion_private_themes_and_overrides) {
  Color light_paper{};
  for (int dark = 0; dark < 2; ++dark) {
    testing::Screen s({.viewport = {240, 80}, .pixels = true});
    route(s);
    s.rt.theme.set_mode(ThemeMode::System);
    s.mount(MedallionChoices);
    s.system_theme({.dark = dark != 0});
    using testing::Role;
    auto* group = s.get_by_role(Role::RadioGroup, "Map");
    auto* atlas = s.get_by_role(Role::Radio, "Atlas");
    auto* locked = s.get_by_role(Role::Radio, "Locked");
    auto* leaf = s.get_by_role(Role::Radio, "Leaf");
    auto* label = s.get_by_text("Leaf");
    REQUIRE(group && atlas && locked && leaf && label && label->tag == Tag::Label);
    REQUIRE(find_attr(group, "aria-required") && find_attr(locked, "disabled"));
    EXPECT_EQ(find_attr(group, "aria-required")->value, "true");
    Rect a = s.box(atlas), l = s.box(leaf);
    EXPECT_NEAR(a.w(), 16, 0.01f);
    EXPECT_NEAR(a.h(), 16, 0.01f);
    EXPECT_NEAR(l.w(), 32, 0.01f);
    EXPECT_NEAR(l.h(), 32, 0.01f);
    EXPECT_NEAR(s.box(locked).x0 - a.x1, 16, 0.01f);
    i32 x = (i32)(a.x0 + a.w() / 2), y = (i32)(a.y0 + a.h() / 2);
    Color ink = s.pixel(x, y);
    EXPECT(ink != s.pixel((i32)a.x0 + 2, y));
    EXPECT(leaf->style->background != atlas->style->background);
    EXPECT(s.pixel((i32)(l.x0 + l.w() / 2), (i32)(l.y0 + l.h() / 2)) == leaf->style->background);
    Color paper = s.pixel(x, (i32)a.y0 - 3);
    if (dark) EXPECT(paper != light_paper);
    else light_paper = paper;
    s.tab();
    REQUIRE(s.doc.focus == atlas);
    EXPECT(s.pixel(x, (i32)a.y0 - 1) != paper);
    EXPECT(s.pixel(x, (i32)a.y0 - 3) == paper);
    s.key(platform::Key::Right);
    REQUIRE(s.doc.focus == leaf && find_attr(leaf, "aria-checked"));
    EXPECT_EQ(find_attr(leaf, "aria-checked")->value, "true");
    s.key(platform::Key::Left);
    REQUIRE(s.doc.focus == atlas);
    s.click(label);
    EXPECT(s.doc.focus == leaf);
    EXPECT_EQ(find_attr(leaf, "aria-checked")->value, "true");
    s.click(locked);
    REQUIRE(find_attr(locked, "aria-checked"));
    EXPECT_EQ(find_attr(locked, "aria-checked")->value, "false");
    EXPECT_EQ(find_attr(leaf, "aria-checked")->value, "true");
    EXPECT_EQ(s.errors, 0u);
  }
}

TEST(ui_radio_medallion_selected_rim_precedence) {
  for (int dark = 0; dark < 2; ++dark) {
    testing::Screen s({.viewport = {240, 80}, .pixels = true});
    route(s);
    s.rt.theme.set_mode(ThemeMode::System);
    s.mount(+[]() {
      using namespace components;
      return div("p-4 bg-background",
          RadioGroup({.default_value = "plain", .classes = "flex gap-4"},
                     RadioGroupItem({.value = "plain", .label = "Plain"}),
                     RadioGroupItem({.value = "invalid", .invalid = true, .label = "Invalid"}),
                     RadioGroupItem({.value = "custom", .label = "Custom", .classes = "border-[#348765]"})),
          div("bg-destructive")->test_id("warning-ink"));
    });
    s.system_theme({.dark = dark != 0});
    auto* plain = s.get_by_role(testing::Role::Radio, "Plain");
    auto* invalid = s.get_by_role(testing::Role::Radio, "Invalid");
    auto* custom = s.get_by_role(testing::Role::Radio, "Custom");
    auto* warning = s.get_by_test_id("warning-ink");
    REQUIRE(plain && invalid && custom && warning);
    auto expect_rim = [&](Element* item, Color color) {
      Rect r = s.box(item);
      EXPECT(item->style->border_color[0] == color);
      Color px = s.pixel((i32)(r.x0 + r.w() / 2), (i32)r.y0);
      auto diff = [](u8 a, u8 b) { return a > b ? a - b : b - a; };
      EXPECT(diff(px.r, color.r) <= 32 && diff(px.g, color.g) <= 32 && diff(px.b, color.b) <= 32);
    };
    expect_rim(invalid, warning->style->background);
    expect_rim(custom, rgb(0x348765));
    s.tab();
    REQUIRE(s.doc.focus == plain);
    s.key(platform::Key::Right);
    REQUIRE(s.doc.focus == invalid && find_attr(invalid, "aria-invalid") && find_attr(invalid, "aria-checked"));
    EXPECT_EQ(find_attr(invalid, "aria-checked")->value, "true");
    expect_rim(invalid, warning->style->background);
    s.key(platform::Key::Right);
    REQUIRE(s.doc.focus == custom && find_attr(custom, "aria-checked"));
    EXPECT_EQ(find_attr(custom, "aria-checked")->value, "true");
    expect_rim(custom, rgb(0x348765));
    EXPECT_EQ(s.errors, 0u);
  }
}

static String g_log;

static Node* radio_row(Str value, Str id, Str label, bool disabled = false) {
  return div("flex items-center gap-3", RadioGroupItem({.value = value, .id = id, .disabled = disabled}),
                Label({.for_id = id}, label));
}

Node* RadioHost() {
  return div("flex flex-col gap-4 p-4", Button({}, "Before"),
                RadioGroup({.default_value = "comfortable",
                            .on_value_change =
                                [](Str v) {
                                  g_log.append(v);
                                  g_log.append(';');
                                }},
                           radio_row("default", "r1", "Default"), radio_row("comfortable", "r2", "Comfortable"),
                           radio_row("compact", "r3", "Compact"), radio_row("none", "r4", "Unavailable", true)),
                Button({}, "After"));
}

TEST(ui_controls_radio_group_roving_focus_and_checking) {
  Screen s;
  route(s);
  g_log.clear();
  s.mount(RadioHost);
  Element* group = s.get_by_role(Role::RadioGroup);
  Element* r1 = s.get_by_role(Role::Radio, "Default");
  Element* r2 = s.get_by_role(Role::Radio, "Comfortable");
  Element* r3 = s.get_by_role(Role::Radio, "Compact");
  Element* r4 = s.get_by_role(Role::Radio, "Unavailable");
  Element* before = s.get_by_role(Role::Button, "Before");
  Element* after = s.get_by_role(Role::Button, "After");
  REQUIRE(group && r1 && r2 && r3 && r4 && before && after);
  // the default attributes; the group is the tab stop, the radios are out of the tab order.
  EXPECT_EQ(attr_of(group, "data-slot"), "radio-group");
  EXPECT_EQ(group->tab_index, 0);
  EXPECT(r1->tab_index < -1 && r2->tab_index < -1);
  EXPECT_EQ(attr_of(r2, "type"), "button");
  EXPECT_EQ(attr_of(r2, "aria-checked"), "true");
  EXPECT_EQ(attr_of(r2, "data-state"), "checked");
  EXPECT_EQ(attr_of(r2, "value"), "comfortable");
  EXPECT_EQ(attr_of(r1, "aria-checked"), "false");
  Element* dot = slot_in(r2, "radio-group-indicator");
  REQUIRE(dot);
  EXPECT_EQ(attr_of(dot, "data-state"), "checked");
  EXPECT(!slot_in(r1, "radio-group-indicator"));
  EXPECT(has_attr(r4, "disabled") && has_attr(r4, "data-disabled"));
  // The dot: an 8 px circle filled with the primary color, centered in the 16 px radio.
  Element* icon = dot->first;
  REQUIRE(icon && icon->tag == Tag::Icon);
  Rect rb = s.box(r2), ib = s.box(icon);
  EXPECT_NEAR(ib.w(), 8, 0.01);
  EXPECT_NEAR((ib.x0 + ib.x1) * 0.5f, (rb.x0 + rb.x1) * 0.5f, 0.01);
  EXPECT(near(icon->style->text.fill, kPrimary));
  // Tab enters the group on the checked radio; arrows move and check, the disabled radio is skipped
  // and the ends wrap around.
  s.focus(before);
  s.tab();
  EXPECT(s.doc.focus == r2);
  EXPECT((r2->state & StateFocusVisible) != 0);
  EXPECT_EQ(r2->tab_index, 0);
  s.key(Key::Down);
  EXPECT(s.doc.focus == r3);
  EXPECT(r2->tab_index < -1 && r3->tab_index == 0);
  EXPECT_EQ(attr_of(r3, "aria-checked"), "true");
  EXPECT_EQ(attr_of(r2, "aria-checked"), "false");
  s.key(Key::Down);
  EXPECT(s.doc.focus == r1);
  EXPECT_EQ(attr_of(r1, "aria-checked"), "true");
  s.key(Key::Up);
  EXPECT(s.doc.focus == r3);
  s.key(Key::Right);  // no orientation: both pairs move
  EXPECT(s.doc.focus == r1);
  s.key(Key::Left);
  EXPECT(s.doc.focus == r3);
  EXPECT_EQ(g_log.str(), "compact;default;compact;default;compact;");
  // Home and End move without checking; Space checks; Enter does nothing.
  s.key(Key::Home);
  EXPECT(s.doc.focus == r1);
  EXPECT_EQ(attr_of(r1, "aria-checked"), "false");
  s.key(Key::Enter);
  EXPECT_EQ(attr_of(r1, "aria-checked"), "false");
  s.key(Key::Space);
  EXPECT_EQ(attr_of(r1, "aria-checked"), "true");
  s.key(Key::End);
  EXPECT(s.doc.focus == r3);
  // Arrows with a modifier are the app's.
  s.key(Key::Down, platform::ModCtrl);
  EXPECT(s.doc.focus == r3);
  // Tab leaves the group; Shift+Tab comes back to the checked radio, and leaves for what precedes it.
  s.tab();
  EXPECT(s.doc.focus == after);
  s.tab(true);
  EXPECT(s.doc.focus == r1);
  s.tab(true);
  EXPECT(s.doc.focus == before);
  // A press checks; on the checked radio it changes nothing.
  g_log.clear();
  s.click(r2);
  EXPECT(s.doc.focus == r2);
  EXPECT_EQ(attr_of(r2, "aria-checked"), "true");
  s.click(r2);
  s.click(r4);
  EXPECT_EQ(attr_of(r4, "aria-checked"), "false");
  EXPECT_EQ(g_log.str(), "comfortable;");
}

TEST(ui_controls_roving_focus_reaches_items_beyond_256) {
  Screen s;
  route(s);
  s.mount([]() {
    return div("", Button({}, "Before"), div("h-24 overflow-auto",
                RadioGroup({.default_value = "item-259"}, repeat(260, [&](u32 i) {
      Str value = fmt("item-%u", i);
      return RadioGroupItem({.value = value, .label = value});
    })))->test_id("scroller"));
  });
  Element* first = s.get_by_role(Role::Radio, "item-0");
  Element* last = s.get_by_role(Role::Radio, "item-259");
  REQUIRE(first && last);
  Element* scroller = s.get_by_test_id("scroller");
  REQUIRE(scroller);
  s.focus(s.get_by_role(Role::Button, "Before"));
  s.tab();
  EXPECT(s.doc.focus == last && s.box(last).y1 <= s.box(scroller).y1 + 1);
  s.key(Key::Home);
  EXPECT(s.doc.focus == first && scroller->scroll().y == 0);
  s.focus(first);
  s.key(Key::End);
  EXPECT(s.doc.focus == last);
  EXPECT(s.box(last).y1 <= s.box(scroller).y1 + 1);
  s.key(Key::Right);
  EXPECT(s.doc.focus == first);
}

// A FocusIn listener unmounts the radio group and renders while ArrowDown moves the focus: the
// released radio must not be scrolled into view or clicked, and the page keeps taking keys.
static StateHandle<bool> g_roving_shown;
static Screen* g_roving_screen = nullptr;
static u32 g_roving_clicks = 0;

static Node* RovingUnmountHost() {
  g_roving_shown = use_state(true);
  return div("flex flex-col gap-4 p-4",
                g_roving_shown.get() ? RadioGroup({.default_value = "a"}, radio_row("a", "u1", "First"),
                                                  radio_row("b", "u2", "Second"))
                                     : nullptr,
                el(Tag::Button, "h-8 w-20", "After")->on_click([] { g_roving_clicks++; }));
}

TEST(ui_controls_roving_focus_handler_unmounts_group) {
  Screen s;
  route(s);
  g_roving_screen = &s;
  g_roving_clicks = 0;
  s.mount(RovingUnmountHost);
  s.focus(s.get_by_role(Role::Radio, "First"));
  u32 listener = add_document_listener(&s.doc, EventType::FocusIn, [](Event&) {
    if (!g_roving_shown.get()) return;
    g_roving_shown.set(false);
    g_roving_screen->act();
  });
  s.key(Key::Down);
  remove_document_listener(&s.doc, listener);
  EXPECT(!s.query_by_role(Role::RadioGroup));
  EXPECT(!s.doc.focus);
  s.key(Key::Tab);
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "After"));
  s.key(Key::Enter);
  EXPECT_EQ(g_roving_clicks, 1u);
  g_roving_shown.set(true);
  s.act();
  s.focus(s.get_by_role(Role::Radio, "First"));
  s.key(Key::Down);
  Element* second = s.get_by_role(Role::Radio, "Second");
  EXPECT(s.doc.focus == second);
  EXPECT_EQ(attr_of(second, "aria-checked"), "true");
  g_roving_screen = nullptr;
}

// Without a checked radio, the group's entry is the radio focused last, else the first; horizontal
// groups ignore up and down, right to left swaps left and right; a controlled group shows what the
// parent passes back.
static StateHandle<String> g_size;
static bool g_take = true;

Node* RadioHost2() {
  StateHandle<String> size = use_state_with([] { return String(Str("m")); });
  g_size = size;
  Str v = str(size.get().str());
  return div("flex flex-col gap-4 p-4", Button({}, "Start"),
                RadioGroup({.orientation = Orientation::Horizontal, .loop = false},
                           radio_row("a", "h1", "First"), radio_row("b", "h2", "Second"),
                           radio_row("c", "h3", "Third")),
                RadioGroup({.value = v,
                            .rtl = true,
                            .on_value_change =
                                [size](Str to) {
                                  if (g_take) size.set(String(to));
                                }},
                           radio_row("s", "s1", "Small"), radio_row("m", "s2", "Medium"),
                           radio_row("l", "s3", "Large")));
}

TEST(ui_controls_radio_group_orientation_rtl_controlled) {
  Screen s;
  route(s);
  g_take = true;
  s.mount(RadioHost2);
  Element* start = s.get_by_role(Role::Button, "Start");
  Element* h1 = s.get_by_role(Role::Radio, "First");
  Element* h2 = s.get_by_role(Role::Radio, "Second");
  Element* h3 = s.get_by_role(Role::Radio, "Third");
  Element* sm = s.get_by_role(Role::Radio, "Small");
  Element* md = s.get_by_role(Role::Radio, "Medium");
  Element* lg = s.get_by_role(Role::Radio, "Large");
  REQUIRE(start && h1 && h2 && h3 && sm && md && lg);
  Element* group = h1->parent->parent;
  EXPECT_EQ(attr_of(group, "aria-orientation"), "horizontal");
  EXPECT_EQ(attr_of(group, "data-orientation"), "horizontal");
  EXPECT_EQ(attr_of(h1, "data-orientation"), "horizontal");
  // Nothing checked: Tab enters on the first radio; Right moves and checks, Down does nothing, the
  // ends do not wrap (loop off).
  s.focus(start);
  s.tab();
  EXPECT(s.doc.focus == h1);
  s.key(Key::Down);
  EXPECT(s.doc.focus == h1);
  s.key(Key::Left);
  EXPECT(s.doc.focus == h1);
  s.key(Key::Right);
  EXPECT(s.doc.focus == h2);
  EXPECT_EQ(attr_of(h2, "aria-checked"), "true");
  s.key(Key::End);
  EXPECT(s.doc.focus == h3);
  s.key(Key::Right);
  EXPECT(s.doc.focus == h3);
  // Into the controlled group (dir rtl): Medium is checked; Left goes to the next radio.
  s.tab();
  EXPECT(s.doc.focus == md);
  EXPECT_EQ(attr_of(md->parent->parent, "dir"), "rtl");
  s.key(Key::Left);
  EXPECT(s.doc.focus == lg);
  EXPECT_EQ(attr_of(lg, "aria-checked"), "true");
  EXPECT_EQ(g_size.get().str(), "l");
  s.key(Key::Right);
  EXPECT(s.doc.focus == md);
  // A parent that refuses: the focus moves, the check stays.
  g_take = false;
  s.key(Key::Right);
  EXPECT(s.doc.focus == sm);
  EXPECT_EQ(attr_of(sm, "aria-checked"), "false");
  EXPECT_EQ(attr_of(md, "aria-checked"), "true");
  // The parent changes the value on its own.
  g_size.set(String(Str("s")));
  s.act();
  EXPECT_EQ(attr_of(sm, "aria-checked"), "true");
  // Shift+Tab back into the first group: its checked radio is the entry.
  s.tab(true);
  EXPECT(s.doc.focus == h2);
}

// A group given `value` follows the parent: a press asks through on_value_change, and the check stays
// where the parent keeps it.
static StateHandle<String> g_kept;
static String g_asked;
static u32 g_asks = 0;

Node* RadioFollowsParent() {
  StateHandle<String> kept = use_state_with([] { return String(Str("b")); });
  g_kept = kept;
  return div("p-4", RadioGroup({.value = str(kept.get().str()),
                                   .on_value_change =
                                       [](Str v) {
                                         g_asks++;
                                         g_asked = String(v);
                                       }},
                                  radio_row("a", "f1", "Alpha"), radio_row("b", "f2", "Bravo"),
                                  radio_row("c", "f3", "Charlie")));
}

TEST(ui_controls_radio_group_value_follows_the_parent) {
  Screen s;
  route(s);
  g_asks = 0;
  s.mount(RadioFollowsParent);
  Element* a = s.get_by_role(Role::Radio, "Alpha");
  Element* b = s.get_by_role(Role::Radio, "Bravo");
  Element* c = s.get_by_role(Role::Radio, "Charlie");
  REQUIRE(a && b && c);
  EXPECT_EQ(attr_of(b, "aria-checked"), "true");
  s.click(c);
  EXPECT_EQ(g_asks, 1u);
  EXPECT_EQ(g_asked.str(), "c");
  EXPECT_EQ(attr_of(b, "aria-checked"), "true");
  EXPECT_EQ(attr_of(c, "aria-checked"), "false");
  // The parent stores another value: the check moves there.
  g_kept.set(String(Str("a")));
  s.act();
  EXPECT_EQ(attr_of(a, "aria-checked"), "true");
  EXPECT_EQ(attr_of(b, "aria-checked"), "false");
}

// A local String as the value: the group renders after the parent returned and freed it, so the call
// keeps a copy.
Node* RadioFromLocal() {
  String v(Str("b"));
  return div("p-4", RadioGroup({.value = v, .on_value_change = [](Str) {}}, radio_row("a", "local-a", "Alpha"),
                                  radio_row("b", "local-b", "Bravo")));
}

TEST(ui_controls_radio_group_value_from_a_local_string) {
  Screen s;
  route(s);
  s.mount(RadioFromLocal);
  Element* a = s.get_by_role(Role::Radio, "Alpha");
  Element* b = s.get_by_role(Role::Radio, "Bravo");
  REQUIRE(a && b);
  EXPECT_EQ(attr_of(b, "aria-checked"), "true");
  EXPECT_EQ(attr_of(a, "aria-checked"), "false");
}

#if IW_DEBUG
// Props holding a Controlled<Str> without own(): debug names the member once. The String outlives
// the renders here, so nothing reads freed memory.
struct UnownedProps {
  overlay::Controlled<Str> value;
  u32 render = 0;  // a new value each parent render: the view renders twice
};
static String g_unowned_value;
static StateHandle<u32> g_unowned_renders;

Node* UnownedView(const UnownedProps& p) {
  return div("", overlay::use_controllable_state(p.value, Str()).value);
}

TEST(ui_controls_controlled_string_without_own_reports_once) {
  Screen s;
  route(s);
  static u32 reports;
  reports = 0;
  auto previous = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "UnownedProps.value views a caller's String: copy it in UnownedProps::own()")) ++reports;
  };
  g_unowned_value = String(Str("kept"));
  s.mount(+[]() {
    g_unowned_renders = use_state(0u);
    return div("", component(UnownedView, UnownedProps{.value = g_unowned_value, .render = g_unowned_renders.get()}),
                  div("", fmt("render %u", g_unowned_renders.get())));
  });
  g_unowned_renders.set(1);
  s.act();
  iw_test_log_observer = previous;
  EXPECT(s.query_by_text("kept"));
  EXPECT(s.query_by_text("render 1"));
  EXPECT_EQ(reports, 1u);
}

// Props that only pass the value on, without own(): the library call's own() would copy it after the
// caller's String is gone, so debug reports the copy component() makes, once. The String outlives the
// renders here.
struct WrapProps {
  overlay::Controlled<Str> value;
};
static String g_wrapped_value;
static StateHandle<u32> g_wrap_renders;

Node* Wrap(const WrapProps& p) {
  return Tabs({.value = p.value, .on_value_change = [](Str) {}},
              TabsList({}, TabsTrigger({.value = "one"}, "One")));
}

TEST(ui_controls_controlled_string_passed_on_without_own_reports_once) {
  Screen s;
  route(s);
  static u32 reports;
  static bool named;
  reports = 0;
  named = false;
  auto previous = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (!strstr(msg, "views a caller's String")) return;
    ++reports;
    if (strstr(msg, "ui: WrapProps.value views a caller's String: copy it in WrapProps::own()")) named = true;
  };
  g_wrapped_value = String(Str("one"));
  s.mount(+[]() {
    g_wrap_renders = use_state(0u);
    return div("", component(Wrap, WrapProps{.value = g_wrapped_value}),
                  div("", fmt("render %u", g_wrap_renders.get())));
  });
  g_wrap_renders.set(1);
  s.act();
  iw_test_log_observer = previous;
  EXPECT(s.query_by_text("render 1"));
  EXPECT_EQ(attr_of(s.get_by_role(Role::Tab, "One"), "aria-selected"), "true");
  EXPECT_EQ(reports, 1u);
  EXPECT(named);
}

// Root props follow the mount contract: mount copies them as they are (no own()), and what they view,
// a String here, outlives the root. TabsProps has own(), so nothing is reported.
TEST(ui_controls_controlled_string_at_mount_reports_nothing) {
  static u32 reports;
  reports = 0;
  auto previous = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "views a caller's String")) ++reports;
  };
  String value(Str("one"));  // declared before the screen: the root unmounts first
  Screen s;
  route(s);
  s.mount(Tabs, {.value = value, .on_value_change = [](Str) {}});
  iw_test_log_observer = previous;
  EXPECT(slot_in(s.root(), "tabs"));
  EXPECT_EQ(reports, 0u);
}
#endif

// ---------------------------------------------------------------------------------------------
// Toggle (toggle.h)

static u32 g_presses = 0;

Node* ToggleHost() {
  StateHandle<bool> held = use_state(false);
  return div("flex items-center gap-2 p-4",
                Toggle({.label = "Toggle italic", .on_pressed_change = [](bool) { g_presses++; }}, icon("", icons::Italic)),
                Toggle({.default_pressed = true,
                        .variant = ToggleVariant::Outline,
                        .size = ToggleSize::Sm,
                        .label = "Toggle bookmark",
                        .classes = "data-[state=on]:bg-transparent data-[state=on]:*:[svg]:fill-blue-500 "
                                   "data-[state=on]:*:[svg]:stroke-blue-500"},
                       icon("", icons::Bookmark), "Bookmark"),
                Toggle(ToggleProps{.size = ToggleSize::Lg, .label = "Large"}, icon("", icons::Italic)),
                Toggle({.pressed = held.get(),
                        .label = "Held",
                        .on_pressed_change =
                            [held](bool on) {
                              if (g_take) held.set(on);
                            }},
                       "Held"),
                Toggle({.disabled = true, .label = "Off"}, icon("h-4 w-4", icons::Underline)));
}

TEST(ui_controls_toggle_pressed_variants_sizes) {
  Screen s;
  route(s);
  g_presses = 0;
  g_take = true;
  s.mount(ToggleHost);
  Element* italic = s.get_by_role(Role::Button, "Toggle italic");
  Element* bookmark = s.get_by_role(Role::Button, "Toggle bookmark");
  Element* large = s.get_by_role(Role::Button, "Large");
  Element* held = s.get_by_role(Role::Button, "Held");
  Element* off = s.get_by_role(Role::Button, "Off");
  REQUIRE(italic && bookmark && large && held && off);
  EXPECT_EQ(attr_of(italic, "type"), "button");
  EXPECT_EQ(attr_of(italic, "data-slot"), "toggle");
  EXPECT_EQ(attr_of(italic, "aria-pressed"), "false");
  EXPECT_EQ(attr_of(italic, "data-state"), "off");
  // Sizes: h-8 min-w-8 px-3, h-7 min-w-7 px-2.5, h-9 min-w-9 px-3.5; icons 16 px.
  EXPECT_NEAR(s.box(italic).h(), 32, 0.01);
  EXPECT_NEAR(s.box(italic).w(), 40, 0.01);
  EXPECT_NEAR(s.box(large).h(), 36, 0.01);
  EXPECT_NEAR(s.box(bookmark).h(), 28, 0.01);
  EXPECT_NEAR(s.box(italic->first).w(), 16, 0.01);
  EXPECT_EQ(bookmark->style->layout.border[0], 1);  // outline
  EXPECT_EQ(italic->style->layout.border[0], 0);
  EXPECT_EQ(g_presses, 0);
  EXPECT_EQ(attr_of(italic, "data-state"), "off");
  EXPECT_EQ(italic->style->background.a, 0);
  // The bookmark's icon fills while on (data-[state=on]:*:[svg]:fill-blue-500), over no background.
  bookmark = s.get_by_role(Role::Button, "Toggle bookmark");
  Element* mark = bookmark ? bookmark->first : nullptr;
  REQUIRE(mark && mark->tag == Tag::Icon);
  EXPECT_EQ(attr_of(bookmark, "aria-pressed"), "true");
  EXPECT_EQ(mark->style->text.fill.a, 255);
  EXPECT(mark->style->text.fill.b > mark->style->text.fill.r);
  EXPECT_EQ(bookmark->style->background.a, 0);
  EXPECT_EQ(attr_of(held, "aria-pressed"), "false");
  // Disabled.
  EXPECT(has_attr(off, "disabled") && has_attr(off, "data-disabled"));
  EXPECT_EQ(attr_of(off, "aria-pressed"), "false");
}

// ---------------------------------------------------------------------------------------------
// Toggle Group (toggle_group.h)

static String g_value;

static Node* format_group(const ToggleGroupProps& p) {
  return ToggleGroup(p,
                     ToggleGroupItem({.value = "bold", .label = "Bold"}, icon("h-4 w-4", icons::Bold)),
                     ToggleGroupItem({.value = "italic", .label = "Italic"}, icon("h-4 w-4", icons::Italic)),
                     ToggleGroupItem({.value = "underline", .label = "Underline"},
                                     icon("h-4 w-4", icons::Underline)));
}

Node* ToggleGroupHost() {
  auto record = [](Str v) {
    g_value.clear();
    g_value.append(v);
    g_value.append(';');
  };
  return div("flex flex-col items-start gap-4 p-4", Button({}, "Start"),
                div("", format_group({.multiple = true, .variant = ToggleVariant::Outline, .on_value_change = record}))
                    ->test_id("multiple"),
                div("", format_group({.default_value = "italic", .on_value_change = record}))->test_id("single"),
                div("", format_group({.multiple = true, .disabled = true}))->test_id("disabled"),
                div("", format_group({.multiple = true, .variant = ToggleVariant::Outline, .spacing = 2}))
                    ->test_id("spaced"),
                div("", format_group({.orientation = Orientation::Vertical, .spacing = 1, .classes = "flex-col"}))
                    ->test_id("vertical"),
                Button({}, "End"));
}

TEST(ui_controls_toggle_group_paper_frame_168) {
  constexpr ThemeMode modes[] = {ThemeMode::Light, ThemeMode::Dark};
  for (auto mode : modes) {
    Screen s({.viewport = {240, 160}, .pixels = true});
    route(s);
    s.rt.theme.set_mode(mode);
    s.mount(+[]() {
      return div("flex flex-col items-start gap-4 p-4 bg-muted",
                    format_group({.default_value = "italic", .variant = ToggleVariant::Outline, .label = "Joined"}),
                    format_group({.spacing = 2, .classes = "bg-muted", .label = "Spaced"}),
                    div("size-2 bg-background")->test_id("paper"));
    });
    auto* joined = s.get_by_role(Role::Group, "Joined");
    auto* spaced = s.get_by_role(Role::Group, "Spaced");
    auto* paper = s.get_by_test_id("paper");
    REQUIRE(joined && spaced && paper);
    auto* off = s.within(joined).get_by_role(Role::Radio, "Bold");
    auto* on = s.within(joined).get_by_role(Role::Radio, "Italic");
    REQUIRE(off && on);
    Rect a = s.box(off), b = s.box(on), r = s.box(spaced);
    Color stock = paper->style->background, surround = s.pixel(2, 2);
    EXPECT(!near(stock, surround));
    EXPECT(near(s.pixel((i32)a.x0 + 5, (i32)a.y0 + 5), stock));
    EXPECT(!near(s.pixel((i32)b.x0 + 5, (i32)b.y0 + 5), stock));
    EXPECT(!near(s.pixel((i32)b.x0 + 5, (i32)b.y0 + 5), surround));
    EXPECT_EQ(off->style->layout.border[SideLeft], 1);
    EXPECT(near(s.pixel((i32)r.x0 + 5, (i32)r.y0 + 5), surround));
    EXPECT(near(s.pixel((i32)r.x0 - 1, (i32)(r.y0 + r.h() / 2)), surround));
  }
}

TEST(ui_controls_toggle_group_sizes_preserve_padding) {
  Screen s;
  route(s);
  s.mount(+[]() {
    return div(
        "flex flex-col items-start gap-2 p-4",
        ToggleGroup({.size = ToggleSize::Sm, .label = "Small"},
                    ToggleGroupItem({.value = "a"}, "Padding check")),
        ToggleGroup({.size = ToggleSize::Default, .label = "Default"},
                    ToggleGroupItem({.value = "a"}, "Padding check")),
        ToggleGroup({.size = ToggleSize::Lg, .label = "Large"},
                    ToggleGroupItem({.value = "a"}, "Padding check")),
        format_group({.size = ToggleSize::Sm, .label = "Small icons"}),
        format_group({.size = ToggleSize::Default, .label = "Default icons"}),
        format_group({.size = ToggleSize::Lg, .label = "Large icons"}),
        format_group({.variant = ToggleVariant::Outline, .size = ToggleSize::Sm, .spacing = 0, .label = "Small outline"}),
        format_group({.variant = ToggleVariant::Outline, .size = ToggleSize::Default, .spacing = 0, .label = "Default outline"}),
        format_group({.variant = ToggleVariant::Outline, .size = ToggleSize::Lg, .spacing = 0, .label = "Large outline"}));
  });
  Element* sm = s.within(s.get_by_role(Role::Group, "Small")).get_by_role(Role::Radio, "Padding check");
  Element* def = s.within(s.get_by_role(Role::Group, "Default")).get_by_role(Role::Radio, "Padding check");
  Element* lg = s.within(s.get_by_role(Role::Group, "Large")).get_by_role(Role::Radio, "Padding check");
  REQUIRE(sm && def && lg);
  EXPECT_NEAR(sm->style->layout.padding[SideLeft].px, 10.f, 0.01f);
  EXPECT_NEAR(sm->style->layout.padding[SideRight].px, 10.f, 0.01f);
  EXPECT_NEAR(def->style->layout.padding[SideLeft].px, 12.f, 0.01f);
  EXPECT_NEAR(def->style->layout.padding[SideRight].px, 12.f, 0.01f);
  EXPECT_NEAR(lg->style->layout.padding[SideLeft].px, 14.f, 0.01f);
  EXPECT_NEAR(lg->style->layout.padding[SideRight].px, 14.f, 0.01f);
  EXPECT(s.box(sm).w() < s.box(def).w());
  EXPECT(s.box(def).w() < s.box(lg).w());
  struct IconGroupSpec {
    Str label;
    f32 min_w;
  };
  constexpr IconGroupSpec kIconGroups[] = {
      {"Small icons", 28.f},   {"Default icons", 32.f},   {"Large icons", 36.f},
      {"Small outline", 28.f}, {"Default outline", 32.f}, {"Large outline", 36.f},
  };
  for (const IconGroupSpec& spec : kIconGroups) {
    testing::Queries g = s.within(s.get_by_role(Role::Group, spec.label));
    Element* bold = g.get_by_role(Role::Radio, "Bold");
    Element* italic = g.get_by_role(Role::Radio, "Italic");
    Element* underline = g.get_by_role(Role::Radio, "Underline");
    REQUIRE(bold && italic && underline);
    EXPECT(s.box(bold).w() >= spec.min_w);
    EXPECT(s.box(italic).w() >= spec.min_w);
    EXPECT(s.box(underline).w() >= spec.min_w);
    EXPECT_NEAR(s.box(bold).w(), s.box(italic).w(), 0.01f);
    EXPECT_NEAR(s.box(italic).w(), s.box(underline).w(), 0.01f);
  }
}

TEST(ui_controls_toggle_group_single_multiple_spacing_keys) {
  Screen s;
  route(s);
  g_value.clear();
  s.mount(ToggleGroupHost);
  testing::Queries multiple = s.within(s.get_by_test_id("multiple")), single = s.within(s.get_by_test_id("single"));
  testing::Queries disabled = s.within(s.get_by_test_id("disabled")), spaced = s.within(s.get_by_test_id("spaced"));
  testing::Queries vertical = s.within(s.get_by_test_id("vertical"));
  Element* mb = multiple.get_by_role(Role::Button, "Bold");
  Element* mi = multiple.get_by_role(Role::Button, "Italic");
  Element* mu = multiple.get_by_role(Role::Button, "Underline");
  REQUIRE(mb && mi && mu);
  Element* group = mb->parent;
  EXPECT_EQ(testing::role_of(group), Role::Group);
  EXPECT_EQ(attr_of(group, "data-slot"), "toggle-group");
  EXPECT_EQ(attr_of(group, "data-variant"), "outline");
  EXPECT_EQ(attr_of(group, "data-spacing"), "0");
  EXPECT_EQ(attr_of(mb, "data-slot"), "toggle-group-item");
  EXPECT_EQ(attr_of(mb, "aria-pressed"), "false");
  EXPECT(!has_attr(mb, "role"));
  // Joined (spacing 0): no gap, sharp corners, overlapping 1px borders (-ms-px first:ms-0).
  EXPECT_NEAR(s.box(mi).x0, s.box(mb).x1 - 1.f, 0.01f);
  EXPECT(mb->style->radius[0] == 0 && mb->style->radius[1] == 0);
  EXPECT(mi->style->radius[0] == 0 && mi->style->radius[1] == 0);
  EXPECT(mu->style->radius[0] == 0 && mu->style->radius[1] == 0);
  EXPECT(mb->style->layout.border[SideLeft] == 1 && mi->style->layout.border[SideLeft] == 1);
  // Multiple: each press adds or removes its value; active outline items raise z-index and
  // match primary border, with a subtle inner divider between adjacent pressed items.
  s.click(mb);
  EXPECT_EQ(g_value.str(), "bold;");
  EXPECT_EQ(mb->style->z_index, 10);  // focused active item rises above peers
  s.unhover();
  EXPECT(mb->style->border_color[SideLeft] == mb->style->background);
  EXPECT(mb->style->border_color[SideRight] == mb->style->background);
  s.click(mi);
  EXPECT_EQ(g_value.str(), "bold italic;");
  s.unhover();
  EXPECT_EQ(mb->style->z_index, 1);  // unfocused active item stays above unpressed peers
  EXPECT(mi->style->border_color[SideLeft] != mi->style->background);
  EXPECT(mi->style->border_color[SideRight] == mi->style->background);
  s.click(mi);
  EXPECT_EQ(g_value.str(), "bold;");
  s.click(mu);
  EXPECT_EQ(g_value.str(), "bold underline;");
  EXPECT_EQ(attr_of(mu, "data-state"), "on");
  s.click(mb);
  EXPECT_EQ(g_value.str(), "underline;");
  EXPECT_EQ(attr_of(mb, "aria-pressed"), "false");
  // Single: radios; a press on the pressed one releases it.
  Element* sb = single.get_by_role(Role::Radio, "Bold");
  Element* si = single.get_by_role(Role::Radio, "Italic");
  REQUIRE(sb && si);
  EXPECT_EQ(attr_of(si, "aria-checked"), "true");
  EXPECT(!has_attr(si, "aria-pressed"));
  s.click(sb);
  EXPECT_EQ(g_value.str(), "bold;");
  EXPECT_EQ(attr_of(sb, "aria-checked"), "true");
  EXPECT_EQ(attr_of(si, "aria-checked"), "false");
  s.click(sb);
  EXPECT_EQ(g_value.str(), ";");
  EXPECT_EQ(attr_of(sb, "aria-checked"), "false");
  s.click(si);
  // Keys: Tab enters each group on its pressed item (else the first), arrows move without pressing;
  // the disabled group is skipped.
  s.focus(s.get_by_role(Role::Button, "Start"));
  s.tab();
  EXPECT(s.doc.focus == mu);
  s.key(Key::Right);
  EXPECT(s.doc.focus == mb);  // loops
  EXPECT_EQ(attr_of(mb, "aria-pressed"), "false");
  s.key(Key::Space);
  EXPECT_EQ(attr_of(mb, "aria-pressed"), "true");
  s.tab();
  EXPECT(s.doc.focus == si);
  s.tab();
  Element* first_spaced = spaced.get_by_role(Role::Button, "Bold");
  EXPECT(s.doc.focus == first_spaced);
  EXPECT(disabled.get_by_role(Role::Button, "Bold")->tab_index < -1);
  // Spacing 2: 8 px apart, every item sharp with its own borders.
  Element* spaced_italic = spaced.get_by_role(Role::Button, "Italic");
  EXPECT_NEAR(s.box(spaced_italic).x0 - s.box(first_spaced).x1, 8, 0.01);
  EXPECT(spaced_italic->style->radius[0] == 0 && spaced_italic->style->layout.border[SideLeft] == 1);
  // Vertical: up and down move, left and right do not.
  s.tab();
  Element* vb = vertical.get_by_role(Role::Radio, "Bold");
  Element* vi = vertical.get_by_role(Role::Radio, "Italic");
  EXPECT(s.doc.focus == vb);
  s.key(Key::Right);
  EXPECT(s.doc.focus == vb);
  s.key(Key::Down);
  EXPECT(s.doc.focus == vi);
  EXPECT_NEAR(s.box(vi).y0 - s.box(vb).y1, 4, 0.01);
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "End"));
  // Pressing items again and again allocates nothing once warm (the state is edited in place).
  Element* spaced_bold = spaced.get_by_role(Role::Button, "Bold");
  Element* spaced_underline = spaced.get_by_role(Role::Button, "Underline");
  REQUIRE(spaced_bold && spaced_underline);
  for (u32 i = 0; i < 8; i++) s.click(i % 2 ? spaced_bold : spaced_underline);
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 10; i++) s.click(i % 2 ? spaced_bold : spaced_underline);
  EXPECT_EQ(heap_alloc_count() - a0, 0);
}

TEST(ui_controls_toggle_bookmark_and_spacing_contrast) {
  for (u32 di = 0; di < 2; ++di) {
    ThemeMode mode = di ? ThemeMode::Dark : ThemeMode::Light;
    {
      Screen s;
      route(s);
      s.rt.theme.set_mode(mode);
      s.mount(gallery::ToggleDemo);
      Element* b = s.get_by_role(Role::Button, "Toggle bookmark");
      REQUIRE(b);
      s.click(b);
      s.unhover();
      EXPECT_EQ(attr_of(b, "data-state"), "on");
      EXPECT(b->style->text.color != b->style->background);
    }
    {
      Screen s;
      route(s);
      s.rt.theme.set_mode(mode);
      s.mount(gallery::ToggleGroupSpacing);
      Element* star = s.get_by_role(Role::Button, "Toggle star");
      REQUIRE(star);
      s.click(star);
      s.unhover();
      EXPECT_EQ(attr_of(star, "data-state"), "on");
      EXPECT(star->style->text.color != star->style->background);
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Tabs (tabs.h)

Node* TabsHost() {
  return div(
      "flex flex-col gap-4 p-4", Button({}, "Before"),
      Tabs({.default_value = "account"},
           TabsList({},
                    TabsTrigger({.value = "account"}, "Account"),
                    TabsTrigger({.value = "password"}, "Password"),
                    TabsTrigger({.value = "settings", .disabled = true}, "Settings")),
           TabsContent({.value = "account"}, txt("", "account-panel")),
           TabsContent({.value = "password"}, txt("", "password-panel"))),
      Tabs({.default_value = "profile", .orientation = Orientation::Vertical, .manual = true},
           TabsList({.variant = TabsListVariant::Line, .classes = "w-40"},
                    TabsTrigger({.value = "profile"}, "Profile"),
                    TabsTrigger({.value = "billing"}, "Billing"),
                    TabsTrigger({.value = "team"}, "Team")),
           TabsContent({.value = "profile"}, txt("", "profile-panel")),
           TabsContent({.value = "billing"}, txt("", "billing-panel")),
           TabsContent({.value = "team"}, txt("", "team-panel"))),
      Button({}, "After"));
}

TEST(ui_controls_tabs_activation_orientation_and_manual_mode) {
  Screen s;
  route(s);
  s.mount(TabsHost);
  Element* before = s.get_by_role(Role::Button, "Before");
  Element* after = s.get_by_role(Role::Button, "After");
  Element* account = s.get_by_role(Role::Tab, "Account");
  Element* password = s.get_by_role(Role::Tab, "Password");
  Element* settings = s.get_by_role(Role::Tab, "Settings");
  Element* profile = s.get_by_role(Role::Tab, "Profile");
  Element* billing = s.get_by_role(Role::Tab, "Billing");
  Element* team = s.get_by_role(Role::Tab, "Team");
  REQUIRE(before && after && account && password && settings && profile && billing && team);
  Element* list = account->parent;
  REQUIRE(list);
  EXPECT_EQ(attr_of(list, "data-slot"), "tabs-list");
  EXPECT_EQ(attr_of(list->parent, "data-slot"), "tabs");
  EXPECT_EQ(attr_of(account, "data-state"), "active");
  EXPECT_EQ(attr_of(account, "aria-selected"), "true");
  EXPECT_EQ(attr_of(password, "aria-selected"), "false");
  EXPECT(has_attr(settings, "disabled") && has_attr(settings, "data-disabled"));
  EXPECT(s.get_by_text("account-panel") != nullptr && s.query_by_text("password-panel") == nullptr);
  // Automatic activation: arrow keys move focus and selection.
  s.focus(before);
  s.tab();
  EXPECT(s.doc.focus == account);
  s.key(Key::Right);
  EXPECT(s.doc.focus == password);
  EXPECT_EQ(attr_of(password, "aria-selected"), "true");
  EXPECT(s.get_by_text("password-panel") != nullptr && s.query_by_text("account-panel") == nullptr);
  s.key(Key::Right);  // disabled tab skipped
  EXPECT(s.doc.focus == account);
  s.key(Key::End);
  EXPECT(s.doc.focus == password);
  EXPECT_EQ(attr_of(password, "aria-selected"), "true");
  s.focus(account);
  EXPECT_EQ(attr_of(account, "aria-selected"), "true");
  s.press(password, platform::MouseButton::Right);
  EXPECT_EQ(attr_of(password, "aria-selected"), "false");
  s.click(password);
  EXPECT_EQ(attr_of(password, "aria-selected"), "true");
  Element* panel = s.get_by_role(Role::TabPanel, "Password");
  REQUIRE(panel);
  EXPECT_EQ(attr_of(panel, "id"), attr_of(password, "aria-controls"));
  EXPECT_EQ(attr_of(panel, "aria-labelledby"), attr_of(password, "id"));
  s.tab();
  EXPECT(s.doc.focus == panel);
  s.tab();
  EXPECT(s.doc.focus == profile);
  // Manual vertical tabs: Down moves focus only, Space and Enter activate.
  EXPECT_EQ(attr_of(profile->parent, "data-variant"), "line");
  EXPECT_EQ(attr_of(profile->parent->parent, "data-orientation"), "vertical");
  s.key(Key::Down);
  EXPECT(s.doc.focus == billing);
  EXPECT_EQ(attr_of(profile, "aria-selected"), "true");
  s.key(Key::Space);
  EXPECT_EQ(attr_of(billing, "aria-selected"), "true");
  EXPECT(s.get_by_text("billing-panel") != nullptr);
  s.key(Key::Right);
  EXPECT(s.doc.focus == billing);
  s.key(Key::End);
  EXPECT(s.doc.focus == team);
  s.key(Key::Enter);
  EXPECT_EQ(attr_of(team, "aria-selected"), "true");
  s.tab();
  EXPECT_EQ(testing::role_of(s.doc.focus), Role::TabPanel);
  s.tab();
  EXPECT(s.doc.focus == after);
}

// A library call gives a handle to the component it mounts, not an element: element modifiers on it do
// not compile (compile_fail/call_form.cpp). Through a Node* variable, debug stops with the component's
// name and release refuses the write.
#if IW_DEBUG
ISOLATED_TEST(ui_controls_library_node_modifier_names_the_component) {
  Screen s;
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "detail::Tabs") && strstr(msg, "test_id") ? 0 : 1); });
  s.mount(+[]() {
    Node* n = Tabs({});
    n->test_id("x");
    return div("", n);
  });
  EXPECT(false);
}
#else
TEST(ui_controls_library_node_modifier_is_refused) {
  Screen s;
  route(s);
  iw_test_library_node_misuses = 0;
  s.mount(+[]() {
    Node* n = Tabs({.default_value = "a"}, TabsList({}, TabsTrigger({.value = "a"}, "Alpha")));
    n->test_id("x");
    return div("", n);
  });
  EXPECT_EQ(iw_test_library_node_misuses, 1u);
  EXPECT(!s.query_by_test_id("x"));
  Element* tab = s.get_by_role(Role::Tab, "Alpha");
  REQUIRE(tab && tab->parent && tab->parent->parent);
  EXPECT_EQ(attr_of(tab, "aria-selected"), "true");
  EXPECT_EQ(attr_of(tab->parent->parent, "data-slot"), "tabs");
}
#endif

// ---------------------------------------------------------------------------------------------
// Button, Badge, Card and Separator verification

TEST(ui_controls_badge_warning_rail_and_link_focus) {
  Screen s({.pixels = true});
  route(s);
  s.rt.theme.set_mode(ThemeMode::System);
  s.mount(+[]() {
    return div("flex gap-3 p-4",
                  Badge({.variant = BadgeVariant::Destructive}, "Held")->test_id("held"),
                  Badge({.variant = BadgeVariant::Link, .as = Tag::A}, "Read note")->attr("href", "#note"));
  });
  Element* held = s.get_by_test_id("held");
  Element* link = s.get_by_role(Role::Link, "Read note");
  REQUIRE(held && link);
  s.tab();
  REQUIRE(s.doc.focus == link);
  for (u32 mode = 0; mode < 2; ++mode) {
    s.system_theme({.dark = mode != 0});
    Rect h = s.box(held), l = s.box(link);
    EXPECT_EQ(h.h(), 20);
    i32 y = (i32)((h.y0 + h.y1) / 2);
    Color fill = s.pixel((i32)h.x0 + 2, y);
    EXPECT(fill.r > fill.g + 35 && near(fill, held->style->background));
    Color ring_px = s.pixel((i32)floorf(l.x0 + 0.5f) - 1, y);
    Color expected_ring = mode ? rgb(0x1d4ed8) : rgb(0x3b82f6);
    EXPECTF(near(ring_px, expected_ring, 3), "mode=%u l=(%g,%g,%g,%g) y=%d px=#%02x%02x%02x exp=#%02x%02x%02x",
            mode, l.x0, l.y0, l.x1, l.y1, y, ring_px.r, ring_px.g, ring_px.b, expected_ring.r, expected_ring.g,
            expected_ring.b);
  }
}

TEST(ui_controls_separator_rule_weights) {
  Screen s;
  route(s);
  s.mount([]() {
    return div("w-40", Separator()->test_id("section-rule"),
                  div("flex h-6", Separator({.orientation = Orientation::Vertical})->test_id("inline-rule")));
  });
  Element* section = s.get_by_test_id("section-rule");
  Element* column = s.get_by_test_id("inline-rule");
  REQUIRE(section && column);
  EXPECT_EQ(s.box(section).w(), 160.f);
  EXPECT_EQ(s.box(section).h(), 1.f);
  EXPECT_EQ(s.box(column).w(), 1.f);
  EXPECT_EQ(s.box(column).h(), 24.f);
}

Node* VerifiedComponentsHost() {
  return div("flex flex-col gap-4 p-4",
                Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Icon}, icon("", icons::ArrowUpRight))
                    ->aria("label", "Submit"),
                Badge({.variant = BadgeVariant::Secondary}, "Secondary"),
                Button({.as = Tag::A}, "Login")->attr("href", "#login"),
                Badge({.variant = BadgeVariant::Link, .as = Tag::A}, "Docs")->attr("href", "#docs"),
                Card({},
                     CardHeader({}, CardTitle({}, "Title"), CardDescription({}, "Description"),
                                CardAction({}, Button({.variant = ButtonVariant::Link}, "Action"))),
                     CardContent({}, "Body"), CardFooter({}, "Footer")),
                Separator()->test_id("sep-decorative"),
                Separator({.orientation = Orientation::Vertical, .decorative = false})->test_id("sep-aria"));
}

TEST(ui_controls_verified_button_badge_card_separator_attributes) {
  Screen s;
  route(s);
  s.mount(VerifiedComponentsHost);
  Element* button = s.get_by_role(Role::Button, "Submit");
  Element* badge = s.get_by_text("Secondary");
  Element* card_title = s.get_by_text("Title");
  Element* card = card_title ? card_title->parent->parent : nullptr;
  Element* sep_decorative = s.get_by_test_id("sep-decorative");
  Element* sep_aria = s.get_by_test_id("sep-aria");
  REQUIRE(button && badge && card && sep_decorative && sep_aria);
  EXPECT_EQ(attr_of(button, "data-slot"), "button");
  EXPECT_EQ(attr_of(button, "data-variant"), "outline");
  EXPECT_EQ(attr_of(button, "data-size"), "icon");
  EXPECT_EQ(attr_of(badge, "data-slot"), "badge");
  EXPECT_EQ(attr_of(badge, "data-variant"), "secondary");
  EXPECT_EQ(attr_of(card, "data-slot"), "card");
  EXPECT(slot_in(card, "card-header"));
  EXPECT(slot_in(card, "card-action"));
  EXPECT(slot_in(card, "card-content"));
  EXPECT(slot_in(card, "card-footer"));
  EXPECT_EQ(attr_of(sep_decorative, "data-slot"), "separator");
  EXPECT_EQ(testing::role_of(sep_decorative), Role::None);
  EXPECT_EQ(testing::role_of(sep_aria), Role::Separator);
  EXPECT_EQ(attr_of(sep_aria, "data-orientation"), "vertical");
  EXPECT_EQ(attr_of(sep_aria, "aria-orientation"), "vertical");
  EXPECT_EQ(attr_of(s.get_by_role(Role::Link, "Login"), "data-slot"), "button");
  EXPECT_EQ(attr_of(s.get_by_role(Role::Link, "Docs"), "data-slot"), "badge");
}

// ---------------------------------------------------------------------------------------------
// Button Group, Alert, Empty and Item

Node* GroupDisplayHost() {
  return div(
      "flex flex-col gap-4 p-4",
      ButtonGroup({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Copy"),
                  ButtonGroupSeparator(), Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Paste"))
          ->test_id("button-group"),
      Alert({.variant = AlertVariant::Destructive}, icon("", icons::CircleHelp), AlertTitle({}, "Error"),
            AlertDescription({}, "Your session has expired."))
          ->test_id("alert"),
      Empty({}, EmptyHeader({}, EmptyMedia({.variant = EmptyMediaVariant::Icon}, icon("", icons::Bell)),
                                EmptyTitle({}, "No Notifications"),
                                EmptyDescription({}, "New notifications appear here.")),
            EmptyContent({}, Button({.size = ButtonSize::Sm}, "Refresh")))
          ->test_id("empty"),
      ItemGroup({},
                Item({.variant = ItemVariant::Outline},
                     ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::ShieldAlert)),
                     ItemContent({}, ItemTitle({}, "Security Alert"),
                                 ItemDescription({}, "New login detected from unknown device.")),
                     ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Review"))),
                ItemSeparator(),
                Item({.variant = ItemVariant::Muted, .size = ItemSize::Sm},
                     ItemHeader({}, ItemTitle({}, "Header"), ItemActions({}, icon("", icons::ChevronRight))),
                     ItemContent({}, ItemDescription({}, "Second item"))))
          ->test_id("item-group"));
}

TEST(ui_controls_button_group_alert_empty_and_item_slots) {
  Screen s;
  route(s);
  s.mount(GroupDisplayHost);
  Element* group = s.get_by_test_id("button-group");
  Element* alert = s.get_by_test_id("alert");
  Element* empty = s.get_by_test_id("empty");
  Element* items = s.get_by_test_id("item-group");
  REQUIRE(group && alert && empty && items);
  Element* copy = s.get_by_role(Role::Button, "Copy");
  Element* paste = s.get_by_role(Role::Button, "Paste");
  REQUIRE(copy && paste);
  EXPECT(copy->parent == group && paste->parent == group);
  EXPECT(slot_in(group, "button-group-separator"));
  EXPECT_EQ(testing::role_of(group), Role::Group);
  EXPECT_EQ(attr_of(group, "data-slot"), "button-group");
  EXPECT_EQ(attr_of(group, "data-orientation"), "horizontal");
  EXPECT_EQ(testing::role_of(alert), Role::Alert);
  EXPECT_EQ(attr_of(alert, "data-slot"), "alert");
  EXPECT_EQ(attr_of(slot_in(alert, "alert-title"), "data-slot"), "alert-title");
  EXPECT_EQ(attr_of(slot_in(alert, "alert-description"), "data-slot"), "alert-description");
  EXPECT_EQ(attr_of(empty, "data-slot"), "empty");
  EXPECT_EQ(attr_of(slot_in(empty, "empty-header"), "data-slot"), "empty-header");
  EXPECT_EQ(attr_of(slot_in(empty, "empty-icon"), "data-slot"), "empty-icon");
  EXPECT_EQ(attr_of(slot_in(empty, "empty-content"), "data-slot"), "empty-content");
  EXPECT_EQ(testing::role_of(items), Role::List);
  EXPECT_EQ(attr_of(items, "data-slot"), "item-group");
  Element* item = slot_in(items, "item");
  REQUIRE(item);
  EXPECT_EQ(attr_of(item, "data-variant"), "outline");
  EXPECT_EQ(attr_of(item, "data-size"), "default");
  EXPECT(slot_in(items, "item-media"));
  EXPECT(slot_in(items, "item-actions"));
  EXPECT(slot_in(items, "item-separator"));
}

TEST(ui_controls_button_group_nested_gallery_keeps_both_groups) {
  Screen s;
  route(s);
  s.mount(gallery::ButtonGroupNestedDemo);
  Element* first = s.get_by_role(Role::Button, "1");
  Element* next = s.get_by_role(Role::Button, "Next");
  REQUIRE(first && next);
  EXPECT(first->parent != next->parent);
  EXPECT(first->parent->parent == next->parent->parent);
  EXPECT_EQ(attr_of(first->parent->parent, "data-slot"), "button-group");
}

template<typename N> concept CanChainControlAttr = requires(N n) { n->test_id("terms"); };
template<typename N> concept CanChainControlRef = requires(N n, Ref<Element*> r) { n->ref(r); };
template<typename N> concept CanChainControlClick = requires(N n) { n->on_click([] {}); };
static_assert(!CanChainControlAttr<decltype(Checkbox({}))> &&
              !CanChainControlRef<decltype(Switch({}))> &&
              !CanChainControlClick<decltype(Checkbox({}))>);

TEST(ui_controls_typed_checkbox_props) {
  Screen s;
  route(s);
  s.mount([]() {
    return div("", Checkbox(CheckboxProps{.checked = true, .label = "Terms"}));
  });
  EXPECT_EQ(attr_of(s.get_by_role(Role::Checkbox, "Terms"), "aria-checked"), "true");
}

TEST(ui_controls_typed_small_switch_props) {
  Screen s;
  route(s);
  s.mount([]() {
    return div("", Switch(SwitchProps{.checked = true, .size = SwitchSize::Sm, .label = "Wi-Fi"}));
  });
  Element* wifi = s.get_by_role(Role::Switch, "Wi-Fi");
  REQUIRE(wifi);
  EXPECT_EQ(attr_of(wifi, "aria-checked"), "true");
  EXPECT_EQ(attr_of(wifi, "data-size"), "sm");
}

TEST(ui_controls_default_callbacks_have_stable_memo_bytes) {
  using Callback = Fn<void(bool)>;
  alignas(Callback) u8 left[sizeof(Callback)], right[sizeof(Callback)];
  memset(left, 0x55, sizeof(left));
  memset(right, 0xaa, sizeof(right));
  Callback* a = IW_NEW(left) Callback;
  Callback* b = IW_NEW(right) Callback;
  EXPECT_EQ(memcmp(a, b, sizeof(Callback)), 0);
  EXPECT(!*a && !*b);
  // Default props built over other bytes on every parent render (the padding after the bools
  // differs): the memo's copies clear it, so neither control renders again.
  Screen s;
  route(s);
  s.mount([]() {
    g_ticks = use_state(0u);
    alignas(CheckboxProps) u8 check[sizeof(CheckboxProps)];
    alignas(SwitchProps) u8 toggle[sizeof(SwitchProps)];
    memset(check, 0x55 ^ (int)g_ticks.get(), sizeof(check));
    memset(toggle, 0xaa ^ (int)g_ticks.get(), sizeof(toggle));
    CheckboxProps* c = IW_NEW(check) CheckboxProps;
    SwitchProps* w = IW_NEW(toggle) SwitchProps;
    c->label = "Check";
    w->label = "Wi-Fi";
    return div("", Checkbox(*c), Switch(*w));
  });
  for (u32 i = 1; i <= 10; i++) {
    g_ticks.set(i);
    s.act();
    EXPECT_EQ(s.rt.stats.render.rendered, 1);  // the parent only
  }
}

TEST(ui_controls_literal_group_items_stay_memoized) {
  Screen s;
  route(s);
  s.mount([]() {
    g_ticks = use_state(0u);
    RadioGroupItemProps radio{.value = "a", .label = "A"};
    ToggleGroupItemProps toggle{.value = "c", .label = "C"};
    // Simulate differing stack contents in the alignment holes without changing any field.
    static_assert(offsetof(RadioGroupItemProps, label) - offsetof(RadioGroupItemProps, invalid) > sizeof(bool));
    static_assert(offsetof(ToggleGroupItemProps, label) - offsetof(ToggleGroupItemProps, disabled) > sizeof(bool));
    for (usize i = offsetof(RadioGroupItemProps, invalid) + sizeof(radio.invalid); i < offsetof(RadioGroupItemProps, label); i++)
      ((u8*)&radio)[i] = (u8)g_ticks.get();
    for (usize i = offsetof(ToggleGroupItemProps, disabled) + sizeof(toggle.disabled); i < offsetof(ToggleGroupItemProps, label); i++)
      ((u8*)&toggle)[i] = (u8)g_ticks.get();
    return div("", RadioGroup({},
                                 RadioGroupItem(radio),
                                 RadioGroupItem({.value = "b", .label = "B"})),
                  ToggleGroup({},
                              ToggleGroupItem({.value = "a", .label = "A"}, "A"),
                              ToggleGroupItem({.value = "b", .label = "B"}, "B"),
                              ToggleGroupItem(toggle)),
                  Checkbox({.label = "Check"}));
  });
  u32 first_regions = 0;
  for (u32 i = 1; i <= 32; i++) {
    g_ticks.set(i);
    s.act();
    u32 regions = s.ui.memory().regions;
    if (i == 1) first_regions = regions;
    if (test::verbose()) log_info("parent render %u: %u components, %u regions", i, s.rt.stats.render.rendered, regions);
    EXPECT_EQ(s.rt.stats.render.rendered, 5);  // parent, two groups and the two toggles with fresh children
    EXPECT_EQ(regions, first_regions);
  }
}

TEST(ui_controls_borrowed_selection_replaced_across_three_providers) {
  Screen s;
  route(s);
  s.mount([]() {
    auto state = use_state_with([] { return String("a"); });
    Str v = state.get().str();
    return div("", Button({.on_click = [state] { state.set(String("b")); }}, "Replace"),
                  RadioGroup({.value = v},
                             RadioGroupItem({.value = "b", .label = "B"})),
                  ToggleGroup({.multiple = true, .value = v},
                              ToggleGroupItem({.value = "b", .label = "Toggle B"})),
                  Tabs({.value = v},
                       TabsList({}, TabsTrigger({.value = "b"}, "Tab B"))));
  });
  s.click(s.get_by_role(Role::Button, "Replace"));
  EXPECT_EQ(attr_of(s.get_by_role(Role::Radio, "B"), "aria-checked"), "true");
  EXPECT_EQ(attr_of(s.get_by_role(Role::Button, "Toggle B"), "aria-pressed"), "true");
  EXPECT_EQ(attr_of(s.get_by_role(Role::Tab, "Tab B"), "aria-selected"), "true");
}

TEST(ui_controls_radio_click_and_arrow_roundtrip_before_render) {
  Screen s;
  route(s);
  s.mount(RadioHost);
  auto* a = s.get_by_role(Role::Radio, "Comfortable");
  auto* b = s.get_by_role(Role::Radio, "Compact");
  REQUIRE(a && b);
  g_log.clear();
  click(&s.doc, b);
  click(&s.doc, a);
  s.act();
  s.focus(a);
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = Key::Right});
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = Key::Left});
  s.act();
  EXPECT_EQ(g_log.str(), "compact;comfortable;compact;comfortable;");
  EXPECT_EQ(attr_of(a, "aria-checked"), "true");
}

TEST(ui_controls_gallery_labels_activate_radio_checkbox_and_switch) {
  Screen radio;
  route(radio);
  radio.mount(gallery::RadioGroupPage);
  Element* compact = radio.get_by_role(Role::Radio, "Compact");
  Element* comfortable = radio.get_by_role(Role::Radio, "Comfortable");
  Element* label = radio.get_by_text("Compact");
  REQUIRE(compact && comfortable && label && label->tag == Tag::Label);
  EXPECT_EQ(attr_of(comfortable, "aria-checked"), "true");
  radio.click(label);
  EXPECT_EQ(attr_of(compact, "aria-checked"), "true");
  EXPECT_EQ(attr_of(comfortable, "aria-checked"), "false");
  EXPECT(radio.doc.focus == compact);

  Screen form;
  route(form);
  form.mount([]() { return div("", component(gallery::CheckboxWithText), component(gallery::SwitchDemo)); });
  constexpr struct { Role role; Str name; } cases[] = {
      {Role::Checkbox, "Accept terms and conditions"}, {Role::Switch, "Airplane Mode"}};
  for (auto [role, name] : cases) {
    Element* control = form.get_by_role(role, name);
    Element* text = form.get_by_text(name);
    REQUIRE(control && text && text->tag == Tag::Label);
    EXPECT_EQ(attr_of(control, "aria-checked"), "false");
    form.click(text);
    EXPECT_EQ(attr_of(control, "aria-checked"), "true");
    EXPECT(form.doc.focus == control);
  }
}

TEST(ui_controls_empty_disabled_and_portalled_entry_stops) {
  Screen s;
  route(s);
  s.mount([]() {
    auto enabled = use_state(false);
    return div("", Button({.on_click = [enabled] { enabled.set(!enabled.get()); }}, "Change"),
                  RadioGroup({}, RadioGroupItem({.value = "a", .disabled = !enabled.get(), .label = "A"})),
                  ToggleGroup({}),
                  Tabs({},
                       TabsList({}, TabsTrigger({.value = "x"}, "Available")),
                       TabsList({}, TabsTrigger({.value = "y", .disabled = true}, "Disabled"))),
                  Button({}, "After"));
  });
  auto* change = s.get_by_role(Role::Button, "Change");
  auto* after = s.get_by_role(Role::Button, "After");
  s.focus(change);
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Tab, "Available"));
  s.tab();
  EXPECT(s.doc.focus == after);
  s.click(change);
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Radio, "A"));
  s.click(change);
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Tab, "Available"));
  s.tab();
  EXPECT(s.doc.focus == after);

  Screen portal;
  route(portal);
  portal.mount([]() {
    return div("", component(test_overlay::Popover, test_overlay::PopoverProps{.guards = true},
                        RadioGroup({}, RadioGroupItem({.value = "a", .label = "A"}))),
                  Button({}, "Outside"));
  });
  auto* trigger = portal.get_by_role(Role::Button, "Open");
  portal.click(trigger);
  portal.focus(portal.get_by_role(Role::Radio, "A"));
  portal.tab(true);
  EXPECT(portal.doc.focus == trigger);
}

TEST(ui_controls_large_multiple_toggle_notifies_one_item) {
  Screen s;
  route(s);
  s.mount([]() -> Node* {
    String initial;
    for (u32 i = 0; i < 1000; ++i) initial.appendf("v%u ", i);
    return ToggleGroup({.multiple = true, .default_value = str(initial.str())}, repeat(1000, [&](u32 i) {
      Str v = fmt("v%u", i);
      return ToggleGroupItem({.value = v, .label = v});
    }));
  });
  auto* target = s.get_by_role(Role::Button, "v500");
  REQUIRE(target);
  EXPECT_EQ(attr_of(target, "aria-pressed"), "true");
  click(&s.doc, target);
  s.act();
  EXPECT_EQ(attr_of(target, "aria-pressed"), "false");
  EXPECT_EQ(s.rt.stats.render.rendered, 1);
  EXPECT_EQ(attr_of(s.get_by_role(Role::Button, "v999"), "aria-pressed"), "true");
}

TEST(ui_controls_tab_ids_and_list_link_roles) {
  Screen s;
  route(s);
  s.mount([]() {
    return div("", Tabs({.default_value = "billing address"},
                           TabsList({}, TabsTrigger({.value = "billing address"}, "Billing")),
                           TabsContent({.value = "billing address"}, "Details")),
                  ItemGroup({}, Item({}, "Normal"), ItemSeparator(),
                            fragment(ItemAs(Tag::A, {.variant = ItemVariant::Outline, .size = ItemSize::Sm}, "More")->attr("href", "#more"))));
  });
  auto* tab = s.get_by_role(Role::Tab, "Billing");
  auto* panel = s.get_by_role(Role::TabPanel, "Billing");
  REQUIRE(tab && panel);
  EXPECT_EQ(attr_of(tab, "aria-controls"), attr_of(panel, "id"));
  EXPECT(find(attr_of(panel, "aria-labelledby"), " ") < 0);
  auto items = s.get_all_by_role(Role::ListItem);
  REQUIRE_EQ(items.len, 2);
  EXPECT(s.get_by_role(Role::Link, "More")->parent == items[1]);
}

TEST(ui_gallery_theme_choice_controls_and_tracks_the_runtime_without_a_window) {
  Router router(gallery::routes::kTable);
  Screen s({.viewport = {1280, 820}});
  route(s);
  s.mount(gallery::Gallery, gallery::GalleryProps{.router = &router, .stats = false});
  Element* dark = s.get_by_test_id("theme-dark");
  Element* system = s.get_by_test_id("theme-system");
  REQUIRE(dark && system);
  s.click(dark);
  EXPECT_EQ(s.doc.root->classes, "dark");
  s.system_theme({.dark = true});
  s.rt.theme.set_mode(ThemeMode::System);  // same root classes, different selected mode
  s.act();
  EXPECT_EQ(attr_of(system, "aria-pressed"), "true");
  EXPECT_EQ(attr_of(dark, "aria-pressed"), "false");
}

TEST(ui_gallery_theme_choice_host_can_close_after_pointer_release) {
  Screen* s = heap_new<Screen>();
  route(*s);
  s->mount(gallery::ThemeChoice);
  Element* dark = s->get_by_test_id("theme-dark");
  Rect b = s->box(dark);
  V2 pos{(b.x0 + b.x1) * 0.5f, (b.y0 + b.y1) * 0.5f};
  s->pointer_down(pos);
  EXPECT(dark->state & StateActive);
  u32 requests = 0;
  s->rt.request_frame = [&s, &requests] {
    ++requests;
    EXPECT(s->rt.theme.dark());
    EXPECT(!s->doc.active);  // release finished, not just the button's click handler
    heap_delete(s);
    s = nullptr;
  };
  s->rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = pos});
  EXPECT_EQ(requests, 1);
  if (s) heap_delete(s);
}

TEST(ui_gallery_index_opens_left_aligned_examples) {
  Router router(gallery::routes::kTable);
  Screen s({.viewport = {1280, 820}, .scale = 1.5f});
  route(s);
  s.mount(gallery::Gallery, gallery::GalleryProps{.router = &router, .stats = false});
  auto page = s.within(s.get_by_test_id("page"));
  auto entries = page.get_all_by_role(Role::Link);
  REQUIRE_EQ(entries.len, IW_COUNT(gallery::kNavItems) - 1);
  auto* checkbox = page.get_by_role(Role::Link, "Checkbox");
  REQUIRE(checkbox);
  auto* description = page.get_by_text("Select individual items or an entire group.");
  REQUIRE(description && has_attr(description, "id"));
  EXPECT_EQ(attr_of(checkbox, "aria-describedby"), attr_of(description, "id"));
  scroll_into_view(checkbox);
  s.act();
  s.click(checkbox);
  auto* heading = page.get_by_role(Role::Heading, "Disabled");
  REQUIRE(heading);
  auto* control = s.within(heading->parent).get_by_role(Role::Checkbox);
  REQUIRE(control);
  Rect title = s.box(heading), box = s.box(control);
  EXPECT_NEAR(title.x0, box.x0, 1);
  EXPECT(box.y0 >= title.y1 && box.y0 - title.y1 < 16);
}

TEST(ui_controls_sidebar_rows_and_fixed_target_navigation) {
  Router router(gallery::routes::kTable);
  Screen s({.viewport = {1280, 820}});
  route(s);
  s.mount(gallery::Gallery, gallery::GalleryProps{.router = &router, .stats = false});
  Element* nav = s.get_by_role(Role::Navigation, "Sections");
  REQUIRE(nav);
  auto links = s.within(nav);
  Element* badge = links.get_by_role(Role::Link, "Badge");
  Element* card = links.get_by_role(Role::Link, "Card");
  Element* last = links.get_by_role(Role::Link, "Item");
  REQUIRE(badge && card && last);
  EXPECT_NEAR(s.box(last).h(), 32, 0.01);
  EXPECT(scroll_max(nav).y > 0);
  s.focus(badge);
  for (u32 navigate = 0; navigate < 2; ++navigate) {
    u64 dispatch_ns = 0, frame_ns = 0, layouts = 0, styles = 0;
    for (u32 i = 0; i < 36; ++i) {
      Element* target = i % 2 ? badge : card;
      u64 begin = time_ns();
      if (navigate) click(&s.doc, target);
      else s.rt.input({.kind = platform::EventKind::KeyDown, .mods = (u8)(i % 2 ? platform::ModShift : 0), .key = Key::Tab});
      u64 end = time_ns();
      s.act();
      if (!navigate) EXPECT(s.doc.focus == target);
      if (i < 4) continue;
      dispatch_ns += end - begin;
      frame_ns += time_ns() - end;
      layouts += s.rt.stats.layout.runs;
      styles += s.rt.stats.style.changed;
    }
    if (!navigate) EXPECT_EQ(layouts, 0);
    if (test::verbose())
      printf("  fixed Badge/Card %s: dispatch %.2f us, frame %.2f us, %.1f restyles, %.1f layouts\n",
             navigate ? "link activation" : "Tab", dispatch_ns / 32000., frame_ns / 32000., styles / 32., layouts / 32.);
  }
}

TEST(ui_controls_checkbox_and_switch_unmount_in_on_change) {
  struct Props {
    Screen* screen;
    u32* after;
    bool* last;
    bool use_switch;
    bool rerender_only;
    bool operator==(const Props&) const = default;
  };
  auto Host = +[](const Props& p) -> Node* {
    StateHandle<bool> show = use_state(true);
    if (!show.get()) return div("", "Gone")->key("gone");
    Screen* sc = p.screen;
    u32* done = p.after;
    bool* last = p.last;
    Fn<void(bool)> on_change = p.rerender_only ? Fn<void(bool)>([sc, done, last](bool on) {
      *last = on;
      sc->ui.render();
      // Reading a captured pointer after synchronous re-render catches UAF on render-arena storage.
      (*done)++;
    })
                                               : Fn<void(bool)>([sc, done, last, show](bool on) {
                                                   *last = on;
                                                   show.set(false);
                                                   sc->act();
                                                   // Reading a captured pointer after synchronous unmount catches UAF on render-arena storage.
                                                   (*done)++;
                                                 });
    if (p.use_switch)
      return div("p-4", Switch({.id = "sw-unmount", .label = "Dismiss switch", .on_checked_change = on_change}))->key("shown");
    return div("p-4", Checkbox({.id = "cb-unmount", .label = "Dismiss box", .on_checked_change = on_change}))->key("shown");
  };

  for (int mode = 0; mode < 2; ++mode) {
    bool use_switch = mode != 0;
    Screen s;
    route(s);
    u32 after = 0;
    bool last = false;
    s.mount(Host, Props{&s, &after, &last, use_switch, false});
    Element* control = s.get_by_role(use_switch ? Role::Switch : Role::Checkbox);
    REQUIRE(control);
    s.click(control);
    EXPECT(!s.query_by_role(use_switch ? Role::Switch : Role::Checkbox));
    EXPECT(s.query_by_text("Gone"));
    EXPECT(last);
    EXPECT_EQ(after, 1u);
    EXPECT_EQ(s.errors, 0u);
  }

  {
    Screen s;
    route(s);
    u32 after = 0;
    bool last = false;
    s.mount(Host, Props{&s, &after, &last, false, true});
    Element* control = s.get_by_role(Role::Checkbox);
    REQUIRE(control);
    s.click(control);
    EXPECT(last);
    EXPECT_EQ(after, 1u);
    EXPECT_EQ(attr_of(control, "aria-checked"), "true");
    EXPECT_EQ(s.errors, 0u);
  }

  // Synchronous request_frame -> ui.render() inside own.set(...) frees CheckboxRoot's old render
  // region before on_change runs; check_button must copy *cb before mutating own.
  {
    auto SyncFrameHost = +[](const Props& p) -> Node* {
      u32* done = p.after;
      bool* last = p.last;
      return div("p-4", Checkbox({.id = "cb-sync-frame", .label = "Sync frame box", .on_checked_change = [done, last](bool on) {
                                           *last = on;
                                           (*done)++;
                                         }}));
    };
    Screen s;
    route(s);
    u32 after = 0;
    bool last = false;
    s.mount(SyncFrameHost, Props{&s, &after, &last, false, false});
    Element* control = s.get_by_role(Role::Checkbox);
    REQUIRE(control);
    bool rendered = false;
    auto normal = s.ui.options.request_frame;
    s.ui.options.request_frame = [&] {
      if (rendered) return;
      rendered = true;
      s.ui.render();
    };
    s.click(control);
    s.ui.options.request_frame = normal;
    EXPECT(rendered);
    EXPECT(last);
    EXPECT_EQ(after, 1u);
    EXPECT_EQ(attr_of(control, "aria-checked"), "true");
    EXPECT_EQ(s.errors, 0u);
  }
}

TEST(ui_controls_toggle_group_roving_focus_toggle_resets_state) {
  StateHandle<bool> roving;
  Screen s;
  route(s);
  s.mount(
      +[](StateHandle<bool>* const& handle) {
        *handle = use_state(false);
        return div("flex gap-2 p-4", Button({}, "Before"),
                      ToggleGroup({.roving_focus = handle->get(), .orientation = Orientation::Vertical},
                                  ToggleGroupItem({.value = "bold", .label = "Bold"}, "B"),
                                  ToggleGroupItem({.value = "italic", .label = "Italic"}, "I")),
                      Button({}, "After"));
      },
      &roving);
  u32 comps = s.ui.memory().components;
  Element* before = s.get_by_role(Role::Button, "Before");
  Element* after = s.get_by_role(Role::Button, "After");
  Element* bold = s.get_by_role(Role::Radio, "Bold");
  Element* italic = s.get_by_role(Role::Radio, "Italic");
  REQUIRE(before && after && bold && italic);
  Element* group = bold->parent;
  REQUIRE(group);
  EXPECT(!has_attr(group, "data-orientation"));
  EXPECT(!has_attr(bold, "data-orientation"));
  EXPECT(!has_attr(italic, "data-orientation"));
  s.focus(before);
  s.tab();
  EXPECT(s.doc.focus == bold);
  s.tab();
  EXPECT(s.doc.focus == italic);
  s.tab();
  EXPECT(s.doc.focus == after);

  for (int round = 0; round < 2; ++round) {
    roving.set(true);
    s.act();
    EXPECT(s.ui.verify());
    EXPECT_EQ(s.ui.memory().components, comps);
    EXPECT_EQ(attr_of(group, "data-orientation"), "vertical");
    EXPECT_EQ(attr_of(bold, "data-orientation"), "vertical");
    EXPECT_EQ(attr_of(italic, "data-orientation"), "vertical");
    s.focus(before);
    s.tab();
    EXPECT(s.doc.focus == bold);
    s.key(Key::Down);
    EXPECT(s.doc.focus == italic);
    s.tab();
    EXPECT(s.doc.focus == after);

    roving.set(false);
    s.act();
    EXPECT(s.ui.verify());
    EXPECT_EQ(s.ui.memory().components, comps);
    EXPECT(!has_attr(group, "data-orientation"));
    EXPECT(!has_attr(bold, "data-orientation"));
    EXPECT(!has_attr(italic, "data-orientation"));
    s.focus(before);
    s.tab();
    EXPECT(s.doc.focus == bold);
    s.tab();
    EXPECT(s.doc.focus == italic);
    s.tab();
    EXPECT(s.doc.focus == after);
  }
}

TEST(ui_controls_roving_item_dead_current_does_not_mutate_dead_value) {
  struct DeadStateReset {
    DeadStateReset() { ui::detail::dead_value<components::detail::RovingState>() = {}; }
    ~DeadStateReset() { ui::detail::dead_value<components::detail::RovingState>() = {}; }
  } reset;
  components::detail::RovingCurrent stale{};
  {
    Screen owned;
    route(owned);
    owned.mount(
        +[](components::detail::RovingCurrent* const& out) {
          *out = use_ref(components::detail::RovingState{});
          return div("");
        },
        &stale);
    REQUIRE(stale.index != 0 && stale.ptr() != nullptr);
  }
  REQUIRE(stale.ptr() == nullptr);

  struct OrphanProps {
    components::detail::RovingCurrent current;
    Ref<Element*>* outside_ref;
  };
  Ref<Element*> outside_ref{};
  OrphanProps props{stale, &outside_ref};
  Screen s;
  route(s);
  s.mount(
      +[](OrphanProps* const& p) {
        Ref<Element*> self = use_ref<Element*>(nullptr);
        Ref<Element*> outside = use_ref<Element*>(nullptr);
        *p->outside_ref = outside;
        return div("", roving_item(el(Tag::Button, "", "Orphan"), Orientation::Horizontal, p->current, self, false),
                      el(Tag::Button, "", "Outside")->ref(outside));
      },
      &props);

  Element* orphan = s.get_by_role(Role::Button, "Orphan");
  Element* outside = s.get_by_role(Role::Button, "Outside");
  REQUIRE(orphan && outside && outside_ref.get() == outside);
  auto& dead = ui::detail::dead_value<components::detail::RovingState>();
  dead.group = outside_ref;
  dead.enabled = 1;
  outside->tab_index = 7;

  s.focus(orphan);
  EXPECT_EQ(dead.last.index, 0u);
  EXPECT_EQ(dead.last.gen, 0u);
  EXPECT_EQ(outside->tab_index, 7);

  s.focus(outside);
  EXPECT_EQ(outside->tab_index, 7);
}

static Str g_transient_item_value;

TEST(ui_controls_radio_item_copies_transient_value) {
  String chosen;
  Screen s;
  route(s);
  {
    String transient(Str("radio-beta-0123456789abcdef0123456789"));
    g_transient_item_value = transient.str();
    s.mount(
        +[](String* const& out) -> Node* {
          return RadioGroup({.value = "alpha",
                             .on_value_change =
                                 [out](Str v) {
                                   out->clear();
                                   out->append(v);
                                 }},
                            RadioGroupItem({.value = "alpha", .label = "Alpha"}),
                            RadioGroupItem({.value = g_transient_item_value, .label = "Beta"}));
        },
        &chosen);
    memset(transient.buf.data, 'X', transient.len());
  }
  g_transient_item_value = {};
  Element* beta = s.get_by_role(Role::Radio, "Beta");
  REQUIRE(beta);
  s.click(beta);
  EXPECT_EQ(chosen.str(), "radio-beta-0123456789abcdef0123456789");
}

TEST(ui_controls_tabs_trigger_copies_transient_value) {
  String chosen;
  Screen s;
  route(s);
  {
    String transient(Str("tab-beta-0123456789abcdef0123456789"));
    g_transient_item_value = transient.str();
    s.mount(
        +[](String* const& out) -> Node* {
          return Tabs({.value = "alpha",
                       .on_value_change =
                           [out](Str v) {
                             out->clear();
                             out->append(v);
                           }},
                      TabsList({}, TabsTrigger({.value = "alpha"}, "Alpha"),
                               TabsTrigger({.value = g_transient_item_value}, "Beta")));
        },
        &chosen);
    memset(transient.buf.data, 'X', transient.len());
  }
  g_transient_item_value = {};
  Element* beta = s.get_by_role(Role::Tab, "Beta");
  REQUIRE(beta);
  s.click(beta);
  EXPECT_EQ(chosen.str(), "tab-beta-0123456789abcdef0123456789");
}

TEST(ui_controls_tabs_parts_outside_provider_avoid_null_memcpy) {
  struct IdOut {
    const char* empty_ptr = nullptr;
    usize empty_len = 1;
    String hex_only;
  } out;
  Screen s;
  route(s);
  s.mount(
      +[](IdOut* const& ids) {
        Str empty = components::detail::tabs_id({}, {}, {});
        ids->empty_ptr = empty.ptr;
        ids->empty_len = empty.len();
        ids->hex_only.clear();
        ids->hex_only.append(components::detail::tabs_id({}, {}, "a"));
        return div("", TabsTrigger({.value = "a"}, "Orphan tab"),
                      TabsContent({.value = "a"}, "Orphan panel"));
      },
      &out);
  Element* tab = s.get_by_role(Role::Tab, "Orphan tab");
  REQUIRE(tab && tab->next);
  Element* panel = tab->next;
  EXPECT_EQ(attr_of(panel, "data-slot"), "tabs-content");
  EXPECT_EQ(attr_of(tab, "id"), "-trigger-61");
  EXPECT_EQ(attr_of(tab, "aria-controls"), "-content-61");
  EXPECT_EQ(attr_of(panel, "id"), "-content-61");
  EXPECT_EQ(attr_of(panel, "aria-labelledby"), "-trigger-61");
  EXPECT(out.empty_ptr == nullptr);
  EXPECT_EQ(out.empty_len, 0u);
  EXPECT_EQ(out.hex_only.str(), "61");
}

}  // namespace iw::ui::test_controls
