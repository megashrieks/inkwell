// The text and form-field components (ui/components: label.h, kbd.h, field.h, input_group.h,
// otp_input.h, native_select.h, bubble.h, message.h, marker.h, trace.h) on the testing Screen.
#include "test.h"
#include "ui/components/components.h"
#include "ui/testing.h"
#include "../apps/gallery/kbd_demo.h"
#include "test_ui_native_select_index.cpp"

namespace iw::ui::test_fields {

using platform::Key;
using testing::Role;
using testing::Screen;
using namespace components;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

static bool aria_checked(const Element* el) {
  const Attr* a = el ? find_attr(el, "aria-checked") : nullptr;
  return a && a->value == Str("true");
}

static V2 center(const Rect& r) { return {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f}; }

// ---------------------------------------------------------------------------------------------
// Label

u32 g_label_link_clicks = 0;

Node* LabelForm() {
  StateHandle<bool> terms = use_state(false);
  StateHandle<bool> airplane = use_state(false);
  StateHandle<bool> wrapped = use_state(false);
  return div(
      "flex flex-col items-start gap-4 p-4",
      div("flex items-center gap-2",
             Checkbox({.checked = terms.get(), .id = "terms", .on_checked_change = [terms](bool on) { terms.set(on); }}),
             Label({.for_id = "terms"}, "Accept terms")),
      div("flex items-center gap-2",
             Switch({.checked = airplane.get(), .id = "airplane", .on_checked_change = [airplane](bool on) { airplane.set(on); }}),
             Label({.for_id = "airplane"}, "Airplane mode")),
      Label({}, Checkbox({.checked = wrapped.get(), .on_checked_change = [wrapped](bool on) { wrapped.set(on); }}), "Wrapped"),
      div("grid gap-2", Label({.for_id = "email"}, "Email"), Input({.id = "email"})),
      div("flex items-center gap-2", Checkbox({.disabled = true, .id = "off"}), Label({.for_id = "off"}, "Disabled")),
      Label({.for_id = "terms"}, "Read the",
            el(Tag::A, "underline", "conditions")->attr("href", "#")->on_click([](Event& e) {
              g_label_link_clicks++;
              e.prevent_default();
            })),
      Label({.for_id = "nowhere"}, "Names nothing"));
}

TEST(ui_fields_label_activates_its_control) {
  Screen s;
  route(s);
  s.mount(LabelForm);
  Element* terms = s.get_by_role(Role::Checkbox, "Accept terms");  // named by its label
  REQUIRE(terms);
  Element* label = s.get_by_text("Accept terms");
  REQUIRE(label && label->tag == Tag::Label);
  // A click on the label toggles the checkbox it names; one on the checkbox toggles it once.
  s.click(label);
  EXPECT(aria_checked(terms));
  EXPECT(s.doc.focus == terms && !(terms->state & StateFocusVisible));  // focused like a press, not shown
  s.click(terms);
  EXPECT(!aria_checked(terms));
  s.click(label);
  EXPECT(aria_checked(terms));
  // A switch, and a checkbox wrapped by its label (no htmlFor).
  Element* airplane = s.get_by_role(Role::Switch, "Airplane mode");
  s.click(s.get_by_text("Airplane mode"));
  EXPECT(aria_checked(airplane));
  Element* wrapped = s.get_by_role(Role::Checkbox, "Wrapped");
  REQUIRE(wrapped);
  s.click(s.get_by_text("Wrapped"));
  EXPECT(aria_checked(wrapped));
  s.click(wrapped);  // the control itself: its own click only
  EXPECT(!aria_checked(wrapped));
  // A text field takes the focus, shown.
  Element* email = s.get_by_label_text("Email");
  REQUIRE(email && email->tag == Tag::Input);
  s.click(s.get_by_text("Email"));
  EXPECT(s.doc.focus == email && (email->state & StateFocusVisible));
  // A disabled control is not activated; interactive content inside a label keeps its click; a
  // label naming no element does nothing.
  Element* off = s.query_by_role(Role::Checkbox, "Disabled");
  REQUIRE(off);
  s.click(s.get_by_text("Disabled"));
  EXPECT(!aria_checked(off) && s.doc.focus != off);
  bool before = aria_checked(terms);
  s.click(s.get_by_role(Role::Link, "conditions"));
  EXPECT_EQ(g_label_link_clicks, 1u);
  EXPECT_EQ(aria_checked(terms), before);
  s.click(s.get_by_text("Names nothing"));
  EXPECT_EQ(aria_checked(terms), before);
  EXPECT_EQ(s.errors, 0u);
  // Steady state: toggling through the label allocates nothing.
  for (u32 i = 0; i < 4; i++) s.click(label);
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 20; i++) s.click(label);
  EXPECT_EQ(heap_alloc_count() - a0, 0u);
  EXPECT_EQ(aria_checked(terms), before);
}

// A label of a submit button submits its form, like a click on the button.
u32 g_label_submits = 0;
Node* LabelledSubmit() {
  return el(Tag::Form, "flex gap-2 p-4", Label({.for_id = "go"}, "Send it"),
               Button({}, "Go")->attr("id", "go")->attr("type", "submit"))
      ->on_submit([](Event&) { g_label_submits++; });
}

TEST(ui_fields_label_of_a_submit_button_submits) {
  Screen s;
  route(s);
  s.mount(LabelledSubmit);
  s.click(s.get_by_text("Send it"));
  EXPECT_EQ(g_label_submits, 1u);
}

// ---------------------------------------------------------------------------------------------
// Kbd

u32 g_kbd_button_clicks = 0;

Node* KbdSample() {
  return div("flex flex-col items-start gap-4 p-4",
                KbdGroup({}, Kbd({}, "Ctrl")->test_id("ctrl"), el(Tag::Span, "", "+"), Kbd({}, "B")->test_id("b"))
                    ->test_id("group"),
                Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .classes = "pr-2",
                            .on_click = [] { g_kbd_button_clicks++; }},
                       "Accept", Kbd({}, "Enter")->test_id("in-button")),
                div("rounded-md bg-foreground px-3 py-1.5 text-xs text-background", "Save", Kbd({}, "S")->test_id("tip"))
                    ->data("slot", "tooltip-content"));
}

TEST(ui_fields_kbd_keys_and_groups) {
  Screen s({.pixels = true});
  route(s);
  s.rt.theme.set_mode(ThemeMode::System);
  s.mount(KbdSample);
  Element* ctrl = s.get_by_test_id("ctrl");
  Element* b = s.get_by_test_id("b");
  REQUIRE(ctrl && b);
  EXPECT(ctrl->tag == Tag::Kbd && s.get_by_test_id("group")->tag == Tag::Kbd);
  Rect rc = s.box(ctrl), rb = s.box(b);
  EXPECT_NEAR(rc.h(), 24, 0.01);
  EXPECT(rb.w() >= 24 - 0.01f);
  EXPECT_NEAR(s.box(s.get_by_text("+")).x0 - rc.x1, 6, 0.01);
  EXPECT_NEAR(rc.y0, rb.y0, 0.01);  // one row
  // A key in a button lets the press through to the button (pointer-events-none).
  s.click_at(center(s.box(s.get_by_test_id("in-button"))));
  EXPECT_EQ(g_kbd_button_clicks, 1u);
  // In a tooltip's content a key takes the tooltip's colors.
  Color light_face{}, light_ink{};
  for (u32 mode = 0; mode < 2; ++mode) {
    s.system_theme({.dark = mode != 0});
    Element* tip = s.get_by_test_id("tip");
    REQUIRE(tip && tip->style && b->style);
    if (mode == 0) {
      light_face = b->style->background;
      light_ink = b->style->text.color;
    } else {
      EXPECT(b->style->background != light_face);
      EXPECT(b->style->text.color != light_ink);
    }
    EXPECT(b->style->background != tip->style->background);
    EXPECT(tip->style->text.color != b->style->text.color);
    Element* caps[] = {b, tip};
    for (Element* cap : caps) {
      Rect r = s.box(cap);
      i32 x = (i32)center(r).x, y = (i32)floorf(r.y1 + 0.5f);
      EXPECT(s.pixel(x, y - 2) != s.pixel(x, y - 4));
      EXPECT(s.pixel(x, y - 2) == s.pixel(x, y - 1));
    }
  }
  EXPECT_EQ(s.errors, 0u);
}

TEST(ui_fields_kbd_proof_card_and_shortcut_hint) {
  Screen s;
  route(s);
  s.rt.theme.set_root_classes("[--foreground:#111111] [--card:#111111] [--card-foreground:#ffffff]");
  s.mount(gallery::KbdExamples);
  Element* note = s.get_by_text("Next marginal note");
  REQUIRE(note && note->style);
  EXPECT(note->style->text.color == rgb(0xffffff));

  Element* trigger = s.get_by_role(Role::Button, "Show proof shortcut");
  REQUIRE(trigger);
  s.tab();  // Mark proof
  s.tab();
  REQUIRE(s.doc.focus == trigger);
  Element* hint = s.get_by_role(Role::Tooltip);
  REQUIRE(hint);
  const Attr* description = find_attr(trigger, "aria-describedby");
  const Attr* id = find_attr(hint, "id");
  REQUIRE(description && id && id->value.len());
  EXPECT(description->value == id->value);
  EXPECT(s.within(hint).get_by_text("File proof"));
  Element* alt = s.within(hint).get_by_text("Alt");
  Element* f = s.within(hint).get_by_text("F");
  REQUIRE(alt && f);
  Rect hb = s.box(hint), fb = s.box(f);
  EXPECT_NEAR(fb.h(), 20.f, 0.5f);
  EXPECT_NEAR(fb.y0 - hb.y0, hb.y1 - fb.y1, 0.5f);
  EXPECT_NEAR(hb.x1 - fb.x1, fb.y0 - hb.y0, 0.5f);
  EXPECT_EQ(s.errors, 0u);
}

// ---------------------------------------------------------------------------------------------
// Field

StateHandle<bool> g_field_wide;

Node* FieldSample() {
  StateHandle<bool> wide = use_state(true);
  StateHandle<bool> sync = use_state(false);
  StateHandle<bool> card = use_state(false);
  g_field_wide = wide;
  static const Str kErrors[] = {"Too short.", "Not an email.", "Too short."};
  return div(
      wide.get() ? Str("w-[600px] p-4") : Str("w-[400px] p-4"),
      FieldGroup({},
          Field({.invalid = true}, FieldLabel({.for_id = "fx-email"}, "Email")->test_id("invalid-label"),
                Input({.id = "fx-email", .invalid = true}), FieldError({.errors = {kErrors, 3}})->test_id("errors")),
          Field({.disabled = true}, FieldLabel({.for_id = "fx-name"}, "Name")->test_id("disabled-label"),
                Input({.id = "fx-name", .disabled = true})),
          Field({.orientation = FieldOrientation::Horizontal},
                Checkbox({.checked = sync.get(), .id = "fx-sync", .on_checked_change = [sync](bool on) { sync.set(on); }}),
                FieldContent({}, FieldLabel({.for_id = "fx-sync"}, "Sync folders"), FieldDescription({}, "Synced with the cloud.")))
              ->test_id("horizontal"),
          Field({.orientation = FieldOrientation::Responsive},
                FieldContent({}, FieldLabel({.for_id = "fx-full"}, "Full name"),
                             FieldDescription({}, "For identification."))
                    ->test_id("responsive-content"),
                Input({.id = "fx-full"})),
          FieldSeparator({}, "Or")->test_id("separator"),
          // A choice card: the label wraps a whole field.
          FieldLabel({.for_id = "fx-card"},
                     Field({.orientation = FieldOrientation::Horizontal},
                           FieldContent({}, FieldTitle({}, "Kubernetes"), FieldDescription({}, "GPU workloads.")),
                           Checkbox({.checked = card.get(), .id = "fx-card", .on_checked_change = [card](bool on) { card.set(on); }})))
              ->test_id("card"),
          FieldError({.errors = {kErrors, 1}})->test_id("one-error"), FieldError({}),
          FieldError({}, "Pick one.")->test_id("child-error")));
}

TEST(ui_fields_field_states_orientations_and_errors) {
  Screen s;
  route(s);
  s.mount(FieldSample);
  // data-invalid turns the field's text destructive, like its error; data-disabled dims its labels.
  Element* errors = s.get_by_test_id("errors");
  REQUIRE(errors);
  EXPECT(find_attr(errors, "role") && find_attr(errors, "role")->value == Str("alert"));
  EXPECT_EQ(s.get_by_test_id("invalid-label")->style->text.color, errors->style->text.color);
  EXPECT_NEAR(s.get_by_test_id("disabled-label")->style->opacity, 0.5, 1e-6);
  // Errors: duplicates once, several as a list; one as text; none: no element; children as given.
  REQUIRE(errors->first && errors->first->tag == Tag::Ul);
  EXPECT_EQ(errors->first->child_count, 2u);
  EXPECT_EQ(testing::text_content(errors).str(), "Too short.Not an email.");
  EXPECT_EQ(testing::text_content(s.get_by_test_id("one-error")).str(), "Too short.");
  EXPECT_EQ(s.query_all_by_role(Role::Alert).len, 3u);  // the error without messages rendered nothing
  EXPECT_EQ(testing::text_content(s.get_by_test_id("child-error")).str(), "Pick one.");
  // Horizontal with content: the control aligns to the top, a pixel down.
  Element* row = s.get_by_test_id("horizontal");
  Element* box = s.get_by_role(Role::Checkbox, "Sync folders");
  REQUIRE(row && box);
  EXPECT_NEAR(s.box(box).y0 - s.box(row).y0, 1, 0.01);
  EXPECT(s.box(box).x1 < s.box(s.get_by_text("Sync folders")).x0);
  // Responsive: a row in a group at least 28rem wide, a column below.
  Element* content = s.get_by_test_id("responsive-content");
  Element* input = s.get_by_label_text("Full name");
  REQUIRE(content && input);
  EXPECT(s.box(input).x0 >= s.box(content).x1 && s.box(input).y0 < s.box(content).y1);
  g_field_wide.set(false);
  s.act();
  EXPECT(s.box(input).y0 >= s.box(content).y1);
  EXPECT_NEAR(s.box(input).w(), s.box(content).w(), 0.01);
  g_field_wide.set(true);
  s.act();
  EXPECT(s.box(input).x0 >= s.box(content).x1);
  // The separator's text sits over its line.
  Element* sep = s.get_by_test_id("separator");
  EXPECT(find_attr(sep, "data-content")->value == Str("true"));
  // A choice card toggles from anywhere on it and outlines itself while checked.
  Element* card = s.get_by_test_id("card");
  Element* card_box = card ? s.within(card).get_by_role(Role::Checkbox) : nullptr;
  REQUIRE(card && card_box);
  Color before = card->style->border_color[0];
  s.click(s.get_by_text("Kubernetes"));
  EXPECT(aria_checked(card_box));
  EXPECT(card->style->border_color[0] != before);
  s.click(s.get_by_text("GPU workloads."));
  EXPECT(!aria_checked(card_box));
  EXPECT_EQ(card->style->border_color[0], before);
  EXPECT_EQ(s.errors, 0u);
}

// A fieldset's legend is its rendered legend, outside the flex content: no gap after it, only its
// margin (and the description's pull towards it).
Node* LegendSample() {
  return div("w-96 p-4", FieldSet({}, FieldLegend({}, "Payment Method")->test_id("legend"),
                                     FieldDescription({}, "All transactions are secure.")->test_id("description"),
                                     FieldGroup({}, Input({.placeholder = "Name"}))->test_id("group"))
                                ->test_id("set"));
}

TEST(ui_fields_fieldset_legend_is_outside_the_gap) {
  Screen s;
  route(s);
  s.mount(LegendSample);
  Rect legend = s.box(s.get_by_test_id("legend")), desc = s.box(s.get_by_test_id("description"));
  Rect group = s.box(s.get_by_test_id("group")), set = s.box(s.get_by_test_id("set"));
  EXPECT_NEAR(desc.y0 - legend.y1, 12 - 6, 0.01);  // mb-3, then [[data-variant=legend]+&]:-mt-1.5
  EXPECT_NEAR(group.y0 - desc.y1, 24, 0.01);       // gap-6 between the other children
  EXPECT_NEAR(set.y1, group.y1, 0.01);             // the fieldset's height counts the dropped gap
  EXPECT_EQ(s.errors, 0u);
}

// ---------------------------------------------------------------------------------------------
// Native Select

const NativeSelectOption kStatus[] = {
    {.value = "", .label = "Select status"}, {.value = "todo", .label = "Todo"},
    {.value = "in-progress", .label = "In Progress"}, {.value = "blocked", .label = "Blocked", .disabled = true},
    {.value = "done", .label = "Done"}, {.value = "cancelled", .label = "Cancelled"},
};
const NativeSelectOption kDepartments[] = {
    {.value = "", .label = "Select department"},
    {.value = "frontend", .label = "Frontend", .group = "Engineering"},
    {.value = "backend", .label = "Backend", .group = "Engineering"},
    {.value = "sales-rep", .label = "Sales Rep", .group = "Sales"},
};

String g_select_value;
u32 g_select_changes = 0;

Node* SelectSample() {
  return div("flex flex-col items-start gap-4 p-4", Label({.for_id = "status"}, "Status"),
                NativeSelect({.options = {kStatus, IW_COUNT(kStatus)}, .id = "status", .on_value_change = [](Str v) {
                                    g_select_value.clear();
                                    g_select_value.append(v);
                                    g_select_changes++;
                                  }}),
                NativeSelect({.options = {kDepartments, IW_COUNT(kDepartments)}, .label = "Department"}),
                NativeSelect({.options = {kStatus, IW_COUNT(kStatus)}, .disabled = true, .label = "Locked"}), Input({.id = "after"}));
}

static Str shown(Element* select) {
  Element* v = select ? select->first : nullptr;
  return v && v->first ? v->first->text : Str();
}

static void send_text(Screen& s, u32 codepoint) {
  platform::Event e;
  e.kind = platform::EventKind::Text;
  e.codepoint = codepoint;
  s.rt.input(e);
  s.act();
}

TEST(ui_fields_native_select_keyboard_closed) {
  Screen s;
  route(s);
  g_select_changes = 0;
  s.mount(SelectSample);
  Element* sel = s.get_by_role(Role::Combobox, "Status");
  REQUIRE(sel);
  EXPECT_EQ(shown(sel), "Select status");
  // The label focuses it without opening it.
  s.click(s.get_by_text("Status"));
  EXPECT(s.doc.focus == sel);
  EXPECT(!s.query_by_role(Role::ListBox));
  // Arrows change the value at once, skipping disabled options and stopping at the ends.
  f32 width = s.box(sel).w();
#if IW_OS_MACOS
  s.key(Key::Down);
  REQUIRE(s.query_by_role(Role::ListBox));
  EXPECT_EQ(shown(sel), "Select status");
  s.key(Key::Escape);
#endif
  // Horizontal arrows commit closed on every host.
  s.key(Key::Right);
  EXPECT_EQ(shown(sel), "Todo");
  EXPECT_EQ(g_select_value.str(), "todo");
  s.key(Key::Right);
  s.key(Key::Right);  // over Blocked (disabled)
  EXPECT_EQ(shown(sel), "Done");
  s.key(Key::End);
  s.key(Key::Right);
  EXPECT_EQ(shown(sel), "Cancelled");
  s.key(Key::Home);
  s.key(Key::Left);
  EXPECT_EQ(shown(sel), "Select status");
  EXPECT_EQ(g_select_changes, 5u);
  EXPECT_NEAR(s.box(sel).w(), width, 0.01);  // as wide as the widest option whatever it shows
  EXPECT(!s.query_by_role(Role::ListBox));
  // Type-ahead: a prefix typed within a second, a repeated letter cycles, then a new search.
  send_text(s, 'd');
  EXPECT_EQ(shown(sel), "Done");
  send_text(s, 'i');  // "di": nothing starts with it
  EXPECT_EQ(shown(sel), "Done");
  s.advance(1100);
  send_text(s, 'I');
  send_text(s, 'n');
  send_text(s, ' ');  // Space continues the search instead of opening the list
  send_text(s, 'p');
  EXPECT_EQ(shown(sel), "In Progress");
  EXPECT(!s.query_by_role(Role::ListBox));
  s.advance(1100);
  send_text(s, 'c');
  EXPECT_EQ(shown(sel), "Cancelled");
  // Steady state: changing the value from the keyboard allocates nothing.
  for (u32 i = 0; i < 3; i++) {
    s.key(Key::Left);
    s.key(Key::Right);
  }
  u64 a0 = heap_alloc_count();
  for (u32 i = 0; i < 10; i++) {
    s.key(Key::Left);
    s.key(Key::Right);
  }
  EXPECT_EQ(heap_alloc_count() - a0, 0u);
  EXPECT_EQ(s.errors, 0u);
}

TEST(ui_fields_native_select_list) {
  Screen s;
  route(s);
  g_select_changes = 0;
  s.mount(SelectSample);
  Element* sel = s.get_by_role(Role::Combobox, "Status");
  REQUIRE(sel);
  s.focus(sel);
  // Alt+Down opens the list on the selected option; the focus stays on the select.
  s.key(Key::Down, platform::ModAlt);
  Element* list = s.get_by_role(Role::ListBox);
  REQUIRE(list);
  EXPECT(find_attr(sel, "aria-expanded")->value == Str("true"));
  EXPECT(s.doc.focus == sel);
  Element* first = s.get_by_role(Role::Option, "Select status");
  REQUIRE(first);
  EXPECT(find_attr(first, "data-highlighted") && find_attr(sel, "aria-activedescendant"));
  EXPECT_EQ(find_attr(sel, "aria-activedescendant")->value, find_attr(first, "id")->value);
  EXPECT(s.box(list).y0 >= s.box(sel).y1 && s.box(list).w() >= s.box(sel).w() - 0.01f);
  // The arrows move the highlight only; Enter chooses and closes.
  s.key(Key::Down);
  s.key(Key::Down);
  s.key(Key::Down);  // over Blocked
  EXPECT(find_attr(s.get_by_role(Role::Option, "Done"), "data-highlighted"));
  EXPECT_EQ(shown(sel), "Select status");
  s.key(Key::Enter);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT_EQ(shown(sel), "Done");
  EXPECT_EQ(g_select_changes, 1u);
  // Escape closes without a change; F4 and Space open.
  s.key(Key::F4);
  REQUIRE(s.query_by_role(Role::ListBox));
  s.key(Key::Up);
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT_EQ(shown(sel), "Done");
  s.key(Key::Space);
  REQUIRE(s.query_by_role(Role::ListBox));
  send_text(s, ' ');  // WM_CHAR for the key that opened the popup is not a search prefix
  // Typing moves the highlight; Tab chooses it and moves on.
  send_text(s, 't');
  EXPECT(find_attr(s.get_by_role(Role::Option, "Todo"), "data-highlighted"));
  s.tab();
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT_EQ(shown(sel), "Todo");
  EXPECT(s.doc.focus != sel);
  // The pointer: a press opens it, a click on an option chooses it and the focus stays.
  s.click(sel);
  REQUIRE(s.query_by_role(Role::ListBox));
  EXPECT(s.doc.focus == sel);
  Element* cancelled = s.get_by_role(Role::Option, "Cancelled");
  s.hover(cancelled);
  EXPECT(find_attr(cancelled, "data-highlighted"));
  s.click(cancelled);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT_EQ(shown(sel), "Cancelled");
  EXPECT(s.doc.focus == sel);
  // Disabled options do nothing; a press outside closes; a press on the select closes.
  s.click(sel);
  Element* blocked = s.get_by_role(Role::Option, "Blocked");
  EXPECT(find_attr(blocked, "aria-disabled"));
  s.click_at(center(s.box(blocked)));
  EXPECT(s.query_by_role(Role::ListBox));
  EXPECT_EQ(shown(sel), "Cancelled");
  s.click(s.get_by_role(Role::Textbox));
  EXPECT(!s.query_by_role(Role::ListBox));
  s.click(sel);
  REQUIRE(s.query_by_role(Role::ListBox));
  s.click(sel);
  EXPECT(!s.query_by_role(Role::ListBox));
  // Groups: a group per run of options sharing a label.
  Element* dept = s.get_by_role(Role::Combobox, "Department");
  s.click(dept);
  Element* eng = s.get_by_role(Role::Group, "Engineering");
  REQUIRE(eng);
  EXPECT_EQ(s.within(eng).query_all_by_role(Role::Option).len, 2u);
  EXPECT(s.get_by_role(Role::Group, "Sales"));
  s.key(Key::Escape);
  // A disabled select uses the muted surface and does not open.
  Element* locked = s.get_by_role(Role::Combobox, "Locked");
  EXPECT(locked->style->background.a == 255 && locked->style->background != dept->style->background);
  EXPECT(locked->style->text.color != dept->style->text.color);
  s.click_at(center(s.box(locked)));
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT_EQ(g_select_changes, 3u);
}

static NativeSelectOption many_choices[1000];
static u32 probe_count;
static u64 probe_revision;
static StateHandle<u32> probe_parent;
static Node* NativeSelectProbe() {
  probe_parent = use_state(0u);
  return div("flex", NativeSelect({.options = {many_choices, probe_count}, .label = "Many", .options_revision = probe_revision}));
}

TEST(ui_fields_native_select_unchanged_b_across_conditional_a) {
  for (auto& o : many_choices) o = {.value = "b"};
  const u32 counts[] = {1, IW_COUNT(many_choices)};
  u64 bytes[2][4]{};
  for (u32 run = 0; run < 2; ++run) {
    Screen s;
    route(s);
    s.mount(+[](const u32& n) {
      probe_parent = use_state(0u);
      u32 step = probe_parent.get();
      static constexpr NativeSelectOption a_rows[] = {{.value = "a"}};
      Node* a = (step == 2 || step == 3)
          ? NativeSelect({.options = {a_rows, 1}, .label = "A", .options_revision = 1}) : nullptr;
      Node* b = NativeSelect({.options = {many_choices, n}, .label = "B", .options_revision = 1});
      return div("", div("", a), div("", b));  // B keeps the same host and child slot.
    }, counts[run]);
    Element* original = s.get_by_role(Role::Combobox, "B");
    REQUIRE(original);
    for (u32 step = 1; step <= 4; ++step) {
      probe_parent.set(step);
      REQUIRE(s.rt.pending());
      for (u32 frame = 0; s.rt.pending() && frame < 100; ++frame) {
        s.rt.frame(s.canvas);
        bytes[run][step - 1] += s.rt.stats.render.node_bytes;
      }
      REQUIRE(!s.rt.pending());
      EXPECT_EQ(s.get_by_role(Role::Combobox, "B"), original);
      EXPECT((s.query_by_role(Role::Combobox, "A") != nullptr) == (step == 2 || step == 3));
    }
    printf("B=%u: stable-off=%llu add-A=%llu stable-on=%llu remove-A=%llu bytes\n",
           counts[run], (unsigned long long)bytes[run][0], (unsigned long long)bytes[run][1],
           (unsigned long long)bytes[run][2], (unsigned long long)bytes[run][3]);
  }
  const i64 extra_rows = (counts[1] - counts[0]) * sizeof(NativeSelectOption);
  for (u32 step = 0; step < 4; ++step) {
    i64 extra = (i64)bytes[1][step] - (i64)bytes[0][step];
    EXPECTF(extra < extra_rows, "step %u: unchanged B added %lld bytes (999 descriptors: %lld)",
            step + 1, (long long)extra, (long long)extra_rows);
  }
}

TEST(ui_fields_native_select_work) {
  probe_revision = 0;
  char labels[1000][16];
  for (u32 i = 0; i < IW_COUNT(labels); i++) {
    int n = snprintf(labels[i], sizeof labels[i], "Row %u", i);
    many_choices[i] = {.value = Str(labels[i], n)};
  }
  constexpr u32 counts[] = {1, 1000};
  for (u32 count : counts) {
    probe_count = count;
    for (u32 run = 0; run < (test::verbose() ? 9u : 1u); run++) {
      Screen s;
      route(s);
      auto measure = [](auto work) { u64 t = time_ns(); work(); return (time_ns() - t) / 1e6; };
      auto parent = [&] { probe_parent.set(probe_parent.get() + 1); s.act(); };
      f64 mount = measure([&] { s.mount(NativeSelectProbe); });
      Element* trigger = s.get_by_role(Role::Combobox);
      REQUIRE(trigger);
      MemoryStats closed = s.ui.memory();
      f64 closed_parent = measure(parent);
      u32 closed_touched = s.rt.stats.render.touched;
      f64 open = measure([&] { s.click(trigger); });
      MemoryStats popup = s.ui.memory();
      f64 open_parent = measure(parent);
      u32 open_touched = s.rt.stats.render.touched;
      f64 close = measure([&] { s.key(Key::Escape); });
      EXPECT(closed.elements <= 10 && closed_touched <= 2);
      EXPECT(popup.elements < 150 && open_touched <= 2);
      if (test::verbose())
        printf("  select-work n=%u closed=%u/%llu open=%u/%u/%llu touched=%u/%u ms=%.4f/%.4f/%.4f/%.4f/%.4f\n",
               count, closed.elements, (unsigned long long)closed.pool_bytes, popup.elements, popup.components,
               (unsigned long long)popup.pool_bytes, closed_touched, open_touched, mount, closed_parent, open, open_parent, close);
      EXPECT_EQ(s.errors, 0u);
    }
  }
  if (test::verbose()) {
    probe_count = 1000;
    probe_revision = 1;
    Screen s;
    route(s);
    s.mount(NativeSelectProbe);
    auto parent = [&] {
      u64 t = time_ns();
      probe_parent.set(probe_parent.get() + 1);
      s.act();
      return (time_ns() - t) / 1e6;
    };
    f64 closed = 1e9, open = 1e9;
    for (u32 i = 0; i < 9; i++) closed = min(closed, parent());
    s.click(s.get_by_role(Role::Combobox));
    for (u32 i = 0; i < 9; i++) open = min(open, parent());
    printf("  versioned 1000-option parent min/9: closed %.4f ms, open %.4f ms\n", closed, open);
    probe_revision = 0;
  }
}

Node* LargeSelectSample() {
  return NativeSelect({.options = {many_choices, IW_COUNT(many_choices)}, .label = "Many"});
}

TEST(ui_fields_native_select_hover_1000) {
  for (auto& o : many_choices) o = {.value = "row", .label = "Row"};
  Screen s;
  route(s);
  s.mount(LargeSelectSample);
  s.click(s.get_by_role(Role::Combobox, "Many"));
  Element* list = s.get_by_role(Role::ListBox);
  REQUIRE(list && list->first && list->first->next);
  Element* rows[] = {list->first, list->first->next};
  for (u32 i = 0; i < 4; i++) s.hover(rows[i % 2]);
  u32 max_touched = 0;
  u64 start = time_ns();
  for (u32 i = 0; i < 24; i++) {
    s.hover(rows[i % 2]);
    max_touched = max(max_touched, s.rt.stats.render.touched);
    EXPECT(find_attr(rows[i % 2], "data-highlighted"));
  }
  printf("  1000-option hover: %.4f ms/frame, max %u reconciled elements\n",
         (f64)(time_ns() - start) / 24e6, max_touched);
  EXPECT(max_touched < 20);
}

TEST(ui_fields_native_select_window_navigation) {
  for (auto& o : many_choices) o = {.value = "row", .group = "Group"};
  many_choices[747] = {.value = "Needle", .group = "Group"};
  many_choices[998] = {.value = "Near", .group = "Group"};
  many_choices[999] = {.value = "End", .group = "Group"};
  Screen s;
  route(s);
  s.mount(LargeSelectSample);
  Element* trigger = s.get_by_role(Role::Combobox);
  s.click(trigger);
  Element* list = s.get_by_role(Role::ListBox);
  REQUIRE(list);
  EXPECT(s.query_all_by_role(Role::Option).len < 50);
  EXPECT(!s.query_by_role(Role::Option, "End"));
  auto active = [&](Str name) {
    Element* opt = s.query_by_role(Role::Option, name);
    if (!opt) return false;
    Rect box = s.box(opt), port = s.box(list);
    return find_attr(opt, "data-highlighted") && find_attr(opt, "id")->value == find_attr(trigger, "aria-activedescendant")->value &&
           box.y0 >= port.y0 && box.y1 <= port.y1;
  };
  s.key(Key::End);
  EXPECT(active("End"));
  s.key(Key::Up);
  EXPECT(active("Near"));
  s.key(Key::Down);
  EXPECT(active("End"));
  send_text(s, 'n');
  EXPECT(active("Needle"));
  s.key(Key::Enter);
  EXPECT_EQ(shown(trigger), "Needle");
  s.key(Key::F4);
  list = s.get_by_role(Role::ListBox);
  REQUIRE(list);
  EXPECT(active("Needle"));
  scroll_to(list, {0, scroll_max(list).y});
  s.act();
  Element* end = s.get_by_role(Role::Option, "End");
  REQUIRE(end);
  EXPECT_EQ(find_attr(end, "aria-posinset")->value, "1000");
  EXPECT_EQ(find_attr(end, "aria-setsize")->value, "1000");
  EXPECT(s.within(s.get_by_role(Role::Group, "Group")).query_by_role(Role::Option, "End"));
  s.click(end);
  EXPECT_EQ(shown(trigger), "End");
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT_EQ(s.errors, 0u);
}

static Node* SelectWidthSample() {
  static constexpr NativeSelectOption short_list[] = {{"i"}, {"ii"}};
  static constexpr NativeSelectOption wide_list[] = {{"i"}, {"WWW WWW WWW"}};
  auto wide = use_state(false);
  return div("flex", NativeSelect({.options = {wide.get() ? wide_list : short_list, 2},
                                         .classes = "dark:font-mono dark:text-2xl"}),
                Button({.on_click = [wide] { wide.set(!wide.get()); }}, "Swap"));
}

TEST(ui_fields_native_select_widest_label) {
  Screen s;
  route(s);
  s.mount(SelectWidthSample);
  Element* trigger = s.get_by_role(Role::Combobox);
  REQUIRE(trigger);
  auto expected_width = [&](Str label) {
    TextLayout layout;
    layout.fonts = s.rt.fonts;
    auto params = text::text_params(*trigger->first->style, s.doc.scale);
    params.white_space = WhiteSpace::NoWrap;
    text::text_layout_set(&layout, label, params);
    const auto& box = trigger->style->layout;
    return text::text_max_content(&layout) + box.border[SideLeft] + box.border[SideRight] +
           box.padding[SideLeft].px + box.padding[SideRight].px;
  };
  f32 narrow = s.box(trigger).w();
  EXPECT_NEAR(narrow, expected_width("ii"), 0.01);
  s.click(s.get_by_role(Role::Button, "Swap"));
  f32 wide = s.box(trigger).w();
  EXPECT_NEAR(wide, expected_width("WWW WWW WWW"), 0.01);
  EXPECT(wide > narrow + 20);
  s.rt.theme.set_mode(ThemeMode::Dark);
  s.act();
  f32 enlarged = s.box(trigger).w();
  EXPECT_NEAR(enlarged, expected_width("WWW WWW WWW"), 0.01);
  EXPECT(enlarged > wide);
  s.rt.theme.set_mode(ThemeMode::Light);
  s.act();
  EXPECT_NEAR(s.box(trigger).w(), wide, 0.01);
  s.click(s.get_by_role(Role::Button, "Swap"));
  EXPECT_NEAR(s.box(trigger).w(), narrow, 0.01);
}

static NativeSelectOption edited_options[2];
static StateHandle<u32> edited_parent;

using NativeSelectEntry = Node* (*)(const NativeSelectProps&);
static_assert(is_same<decltype(&NativeSelect), NativeSelectEntry>);
static_assert(requires(Ui& ui, Document* doc, const NativeSelectProps& p) { ui.mount(doc, NativeSelect, p); });

TEST(ui_fields_native_select_key_replaces_mounted_snapshot) {
  Screen s;
  route(s);
  s.mount(+[]() {
    edited_parent = use_state(10u);
    auto key = edited_parent.get();
    edited_options[0] = {.value = "A", .label = key == 10 ? Str("Old") : Str("New")};
    return NativeSelect({.options = {edited_options, 1}, .options_revision = 1, .key = key});
  });
  auto* trigger = s.get_by_role(Role::Combobox);
  REQUIRE(trigger);
  EXPECT_EQ(shown(trigger), "Old");
  s.click(trigger);
  REQUIRE(s.query_by_role(Role::ListBox));
  edited_parent.set(11);
  s.act();
  EXPECT(!s.query_by_role(Role::ListBox));  // a new mounted instance, not just refreshed options
  EXPECT_EQ(shown(s.get_by_role(Role::Combobox)), "New");
}

TEST(ui_fields_native_select_capture_sites_and_loop_occurrences) {
  NativeSelectProps first{};
  NativeSelectProps second{};
  EXPECT(first.site.line != second.site.line);
  EXPECT_EQ(cstr(first.site.file), cstr(__FILE__));
  Screen s;
  route(s);
  s.mount(+[]() {
    edited_parent = use_state(0u);
    Node* nodes[2]{};
    u32 line = 0;
    for (u32 i = 0; i < 2; ++i) {
      edited_options[0] = {.value = i ? Str("right") : Str("left")};
      NativeSelectProps p{.options = {edited_options, 1}, .label = i ? Str("R") : Str("L"), .options_revision = 1};
      if (i) EXPECT_EQ(p.site.line, line);
      line = p.site.line;
      nodes[i] = NativeSelect(p);
    }
    return div("", nodes[0], nodes[1]);
  });
  edited_parent.set(1);
  s.act();
  EXPECT_EQ(shown(s.get_by_role(Role::Combobox, "L")), "left");
  EXPECT_EQ(shown(s.get_by_role(Role::Combobox, "R")), "right");
}

TEST(ui_fields_native_select_late_key_diagnostic) {
  Screen s;
  route(s);
#if IW_DEBUG
  static u32 warnings;
  warnings = 0;
  auto previous = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "test_ui_fields.cpp:") && strstr(msg, "key arrives after capture; pass it in props")) ++warnings;
  };
#endif
  s.mount(+[]() {
    auto* n = NativeSelect({.key = 10});
    n->key(10);
#if IW_DEBUG
    EXPECT_EQ(warnings, 0u);
#endif
    n->key(11);
    EXPECT_EQ(n->key_value, 11u);
    auto* positional = NativeSelect({});
    EXPECT(!(positional->flags & NodeKeyed));
    positional->key(0);
    EXPECT(positional->flags & NodeKeyed);
    return div("", n, positional);
  });
#if IW_DEBUG
  iw_test_log_observer = previous;
  EXPECT_EQ(warnings, 2u);
#endif
}

TEST(ui_fields_native_select_keyed_loop_reuses_mounted_b) {
  for (auto& o : many_choices) o = {.value = "row"};
  many_choices[0].value = "first";
  many_choices[1].value = "second";
  const u32 counts[] = {2, IW_COUNT(many_choices)};
  u64 bytes[2][2]{};
  for (u32 run = 0; run < 2; ++run) {
    Screen s;
    route(s);
    s.mount(+[](const u32& n) {
      probe_parent = use_state(0u);
      u32 step = probe_parent.get();
      edited_options[0] = {.value = step == 2 ? Str("new A") : Str("A")};
      Node* rows[2];
      u32 used = 0;
      for (u64 key = step == 1 ? 11 : 10; key <= 11; ++key) {
        bool a = key == 10;
        rows[used++] = NativeSelect({.options = {a ? edited_options : many_choices, a ? 1u : n},
                                        .default_value = a ? edited_options[0].value : Str("first"),
                                        .label = a ? Str("A") : Str("B"), .options_revision = 1, .key = key});
      }
      return used == 1 ? div("", rows[0]) : div("", rows[0], rows[1]);
    }, counts[run]);
    auto* b = s.get_by_role(Role::Combobox, "B");
    REQUIRE(b);
    s.click(b);
    s.key(Key::Down);
    s.key(Key::Enter);
    REQUIRE_EQ(shown(b), "second");
    for (u32 step = 1; step <= 2; ++step) {
      probe_parent.set(step);
      REQUIRE(s.rt.pending());
      for (u32 frame = 0; s.rt.pending() && frame < 100; ++frame) {
        s.rt.frame(s.canvas);
        bytes[run][step - 1] += s.rt.stats.render.node_bytes;
      }
      REQUIRE(!s.rt.pending());
      EXPECT_EQ(s.get_by_role(Role::Combobox, "B"), b);
      EXPECT_EQ(shown(b), "second");  // uncontrolled selection survives the move
      String report;
      EXPECTF(s.ui.verify(&report), "%s", report.c_str());
    }
    EXPECT_EQ(shown(s.get_by_role(Role::Combobox, "A")), "new A");
    printf("keyed B=%u: remove-A=%llu restore-A=%llu bytes\n", counts[run],
           (unsigned long long)bytes[run][0], (unsigned long long)bytes[run][1]);
  }
  for (u32 i = 0; i < 2; ++i) EXPECT_EQ(bytes[1][i], bytes[0][i]);
}

static Node* scoped_choice(Str text, Site site = {}) {
  HookScope scope(site);
  edited_options[0] = {.value = "v", .label = text};
  return NativeSelect({.options = {edited_options, 1}, .default_value = "v",
                           .label = "Choice", .options_revision = 1, .key = 11});
}

TEST(ui_fields_native_select_single_key_changes_hook_scope) {
  Screen s;
  route(s);
  s.mount(+[]() {
    probe_parent = use_state(0u);
    bool right = probe_parent.get() != 0;
    Node* left_choice = right ? nullptr : scoped_choice("left");
    Node* right_choice = right ? scoped_choice("right") : nullptr;
    return div("", div("", left_choice)->test_id("L"), div("", right_choice)->test_id("R"));
  });
  auto* left = s.get_by_test_id("L");
  auto* right = s.get_by_test_id("R");
  REQUIRE(left && right);
  EXPECT_EQ(shown(s.within(left).get_by_role(Role::Combobox)), "left");
  EXPECT(!s.within(right).query_by_role(Role::Combobox));
  probe_parent.set(1);
  s.act();
  REQUIRE_EQ(s.get_by_test_id("L"), left);
  REQUIRE_EQ(s.get_by_test_id("R"), right);
  EXPECT(!s.within(left).query_by_role(Role::Combobox));
  EXPECT_EQ(shown(s.within(right).get_by_role(Role::Combobox)), "right");
}

#if IW_DEBUG
ISOLATED_TEST(ui_fields_native_select_duplicate_key_asserts_at_site) {
  Screen s;
  set_panic_hook([](const char* msg) {
    _Exit(strstr(msg, "NativeSelect: duplicate key 11 at ") && strstr(msg, "test_ui_fields.cpp:") ? 0 : 1);
  });
  s.mount(+[]() {
    Node* left = scoped_choice("left");
    Node* right = scoped_choice("right");
    return div("", div("", left), div("", right));
  });
  EXPECT(false);
}
#else
TEST(ui_fields_native_select_duplicate_key_copies_distinct_hosts) {
  Screen s;
  route(s);
  s.mount(+[]() {
    probe_parent = use_state(0u);
    Node* parents[2];
    u32 step = probe_parent.get();
    for (u32 i = 0; i < 2; ++i) {
      Node* child = nullptr;
      if (i || step != 1) {
        Str left_text = step >= 2 ? Str("new left") : Str("left");
        Str right_text = step == 3 ? Str("new right") : Str("right");
        edited_options[0] = {.value = "v", .label = i ? right_text : left_text};
        child = NativeSelect({.options = {edited_options, 1}, .default_value = "v",
                                  .label = "Choice", .options_revision = 1, .key = 11});
      }
      parents[i] = div("", child)->test_id(i ? Str("right host") : Str("left host"));
    }
    return div("", parents[0], parents[1]);
  });
  String report;
  EXPECTF(s.ui.verify(&report), "%s", report.c_str());
  auto* left = s.get_by_test_id("left host");
  auto* right = s.get_by_test_id("right host");
  REQUIRE(left && right);
  auto* survivor = s.within(right).get_by_role(Role::Combobox, "Choice");
  REQUIRE(survivor);
  EXPECT_EQ(shown(survivor), "right");
  EXPECT_EQ(shown(s.within(left).get_by_role(Role::Combobox, "Choice")), "left");
  for (u32 step = 1; step <= 3; ++step) {
    probe_parent.set(step);
    s.act();
    REQUIRE_EQ(s.get_by_test_id("left host"), left);
    REQUIRE_EQ(s.get_by_test_id("right host"), right);
    REQUIRE_EQ(s.within(right).get_by_role(Role::Combobox, "Choice"), survivor);
    EXPECT_EQ(shown(survivor), step == 3 ? Str("new right") : Str("right"));
    auto* l = s.within(left).query_by_role(Role::Combobox, "Choice");
    if (step == 1) EXPECT(!l);
    else EXPECT_EQ(shown(l), "new left");
  }
}
#endif

TEST(ui_fields_native_select_captures_local_rows_and_strings_before_return) {
  for (u64 revision = 0; revision <= 1; ++revision) {
    Screen s;
    route(s);
    g_select_value.clear();
    s.mount(+[](const u64& rev) {
      char value[] = "B", label[] = "Second", group[] = "Group";
      NativeSelectOption rows[] = {{.value = "A"}, {.value = cstr(value), .label = cstr(label), .group = cstr(group)}};
      Node* node = NativeSelect({.options = {rows, 2}, .default_value = "A",
                                     .on_value_change = [](Str v) { g_select_value.append(v); },
                                     .options_revision = rev});
      rows[1].disabled = true;
      value[0] = label[0] = group[0] = 'X';
      return node;
    }, revision);
    Element* trigger = s.get_by_role(Role::Combobox);
    REQUIRE(trigger);
    String report;
    EXPECTF(s.ui.verify(&report), "%s", report.c_str());
    s.click(trigger);
    Element* group = s.get_by_role(Role::Group, "Group");
    REQUIRE(group);
    REQUIRE(s.within(group).get_by_role(Role::Option, "Second"));
    s.key(Key::Down);
    s.key(Key::Enter);
    EXPECT_EQ(g_select_value.str(), "B");
    EXPECT_EQ(shown(trigger), "Second");
  }
}

TEST(ui_fields_native_select_alternating_revisions_release_old_snapshots) {
  Screen s;
  route(s);
  s.mount(+[]() {
    edited_parent = use_state(0u);
    u64 n = edited_parent.get();
    static constexpr NativeSelectOption rows[] = {{.value = "A"}};
    return div("", NativeSelect({.options = {rows, 1}, .options_revision = 1 + n / 2}),
                      NativeSelect({.options = {rows, 1}, .options_revision = 1 + (n + 1) / 2}));
  });
  u32 warm = 0;
  for (u32 n = 1; n <= 80; ++n) {
    edited_parent.set(n);
    s.act();
    if (n == 40) warm = s.ui.memory().regions;
  }

  EXPECT(s.ui.memory().regions <= warm + 2);
}

TEST(ui_fields_native_select_versioned_snapshot_is_reused_until_unmount) {
  for (auto& o : many_choices) o = {.value = "A"};
  Screen s;
  route(s);
  s.mount(+[]() {
    edited_parent = use_state(0u);
    if (edited_parent.get() == 2) return div("");
    return NativeSelect({.options = {many_choices, IW_COUNT(many_choices)}, .options_revision = 1});
  });
  edited_parent.set(1);
  s.act();
  EXPECT(s.rt.stats.render.node_bytes < sizeof(many_choices));  // no second 1000-row copy
  edited_parent.set(2);
  s.act();
  many_choices[0].label = "New mount";
  edited_parent.set(3);
  s.act();
  EXPECT_EQ(shown(s.get_by_role(Role::Combobox)), "New mount");
}

static Node* EditedSelect(const bool& versioned) {
  edited_parent = use_state(1u);
  return div("flex", NativeSelect({.options = {edited_options, 2}, .value = "A",
                                          .options_revision = versioned ? edited_parent.get() : 0}));
}

TEST(ui_fields_native_select_edits_reused_options) {
  const bool modes[] = {false, true};
  for (bool versioned : modes) {
    char chars[] = "iiiii";
    edited_options[0] = {.value = "A", .label = "A"};
    edited_options[1] = {.value = "B", .label = cstr(chars)};
    Screen s;
    route(s);
    s.mount(EditedSelect, versioned);
    auto* trigger = s.get_by_role(Role::Combobox);
    s.click(trigger);
    f32 narrow = s.box(trigger).w();
    swap(edited_options[0], edited_options[1]);
    edited_options[0].group = "Other";
    edited_options[0].disabled = true;
    edited_parent.set(edited_parent.get() + 1);
    s.act();
    EXPECT_EQ(shown(trigger), "A");
    auto* group = s.get_by_role(Role::Group, "Other");
    REQUIRE(group);
    auto* b = s.within(group).get_by_role(Role::Option, "iiiii");
    REQUIRE(b);
    EXPECT(find_attr(b, "aria-disabled"));
    EXPECT_EQ(find_attr(s.get_by_role(Role::Option, "A"), "aria-selected")->value, "true");
    memcpy(chars, "WWWWW", 5);  // neither the option storage nor its string addresses changed
    edited_parent.set(edited_parent.get() + 1);
    s.act();
    EXPECT(s.box(trigger).w() > narrow + 10);
    EXPECT(s.within(group).query_by_role(Role::Option, "WWWWW"));
  }

}

TEST(ui_fields_native_select_revision_controls_refresh) {
  edited_options[0] = {.value = "A"};
  edited_options[1] = {.value = "B"};
  Screen s;
  route(s);
  s.mount(+[]() {
    edited_parent = use_state(1u);
    return NativeSelect({.options = {edited_options, 2}, .label = "Mutable",
                             .options_revision = edited_parent.get() < 4 ? 1u : 2u});
  });
#if IW_DEBUG
  u32 before = components::detail::select_stale_revisions;
#endif
  edited_options[0].label = "Edited";
  edited_parent.set(2);
  s.act();
  EXPECT_EQ(shown(s.get_by_role(Role::Combobox)), "A");
#if IW_DEBUG
  EXPECT_EQ(components::detail::select_stale_revisions, before + 1);
#endif
  edited_options[0].label = "Edited again";
  edited_parent.set(3);
  s.act();
  EXPECT_EQ(shown(s.get_by_role(Role::Combobox)), "A");
  edited_parent.set(4);
  s.act();
  EXPECT_EQ(shown(s.get_by_role(Role::Combobox)), "Edited again");
#if IW_DEBUG
  EXPECT_EQ(components::detail::select_stale_revisions, before + 1);
#endif
  edited_options[0].label = "Later";
  edited_parent.set(5);
  s.act();
  EXPECT_EQ(shown(s.get_by_role(Role::Combobox)), "Edited again");
#if IW_DEBUG
  EXPECT_EQ(components::detail::select_stale_revisions, before + 2);
#endif
}

TEST(ui_fields_native_select_is_one_list_item) {
  Screen s;
  route(s);
  s.mount(+[]() {
    static constexpr NativeSelectOption options[] = {{.value = "A"}};
    return ItemGroup({}, NativeSelect({.options = {options, 1}, .label = "Choice", .options_revision = 1}));
  });
  auto items = s.get_all_by_role(Role::ListItem);
  REQUIRE_EQ(items.len, 1);
  EXPECT(s.within(items[0]).get_by_role(Role::Combobox, "Choice"));
}

TEST(ui_fields_native_select_verify_label_change) {
  bool changed = false;
  Screen s;
  route(s);
  s.mount(+[](bool* const& flag) {
    static constexpr NativeSelectOption options[] = {{.value = "Option"}};
    return NativeSelect({.options = {options, 1}, .value = "Option",
                             .label = *flag ? Str("B") : Str("A"), .options_revision = 1});
  }, &changed);
  String report;
  EXPECTF(s.ui.verify(&report), "%s", report.c_str());
  changed = true;  // external input changed without scheduling a render
  EXPECT(!s.ui.verify());
  EXPECT(s.get_by_role(Role::Combobox, "A"));
}

TEST(ui_fields_native_select_caller_region_refresh) {
  edited_options[0] = {.value = "A"};
  Screen s;
  route(s);
  s.mount(+[]() {
    edited_parent = use_state(0u);
    return NativeSelect({.options = {edited_options, 1}, .label = fmt("Mutable"), .options_revision = 1});
  });
  for (u32 i = 1; i <= 8; ++i) {
    edited_parent.set(i);
    s.act();
  }
  edited_options[0].label = "Edited";
  edited_parent.set(9);
  s.act();
  EXPECT_EQ(shown(s.get_by_role(Role::Combobox)), "A");  // memo aging cannot refresh an unchanged option revision
}

TEST(ui_fields_native_select_popup_revision_groups) {
  edited_options[0] = {.value = "A"};
  Screen s;
  route(s);
  s.mount(+[]() {
    edited_parent = use_state(1u);
    return NativeSelect({.options = {edited_options, 1}, .options_revision = edited_parent.get()});
  });
  edited_options[0].group = "New group";
  s.click(s.get_by_role(Role::Combobox));
  EXPECT(s.get_by_role(Role::Option, "A"));
  EXPECT(!s.query_by_role(Role::Group, "New group"));
  edited_parent.set(2);
  s.act();
  auto* group = s.get_by_role(Role::Group, "New group");
  REQUIRE(group);
  EXPECT(s.within(group).get_by_role(Role::Option, "A"));
}

static Element* open_large_select(Screen& s) {
  route(s);
  s.mount(LargeSelectSample);
  s.click(s.get_by_role(Role::Combobox));
  return s.get_by_role(Role::ListBox);
}

TEST(ui_fields_native_select_scroll_past_wide_header) {
  for (auto& o : many_choices) o = {.value = "A"};
  many_choices[700].group = "A wide group header that is not part of the trigger width";
  Screen s;
  auto* list = open_large_select(s);
  REQUIRE(list);
  f32 narrow = s.box(list).w();
  scroll_to(list, {0, 699 * 32.0f});
  s.act();
  EXPECT(s.box(list).w() > narrow);
  EXPECT_NEAR(list->scroll().y, 699 * 32.0f, 1);
}

TEST(ui_fields_native_select_empty_first_row) {
  for (auto& o : many_choices) o = {.value = "Middle"};
  many_choices[0] = {};
  many_choices[999] = {.value = "End"};
  Screen s;
  auto* list = open_large_select(s);
  REQUIRE(list && list->first && list->first->next);
  EXPECT_NEAR(list->first->rect.h(), list->first->next->rect.h(), 0.01);
  s.key(Key::End);
  auto* end = s.get_by_role(Role::Option, "End");
  REQUIRE(end);
  EXPECT(s.box(end).y0 >= s.box(list).y0 && s.box(end).y1 <= s.box(list).y1);
}

TEST(ui_fields_native_select_scroll_pool_bound) {
  for (auto& o : many_choices) o = {.value = "Option"};
  Screen s;
  auto* list = open_large_select(s);
  REQUIRE(list);
  u64 start = s.ui.memory().pool_bytes, peak = start;
  for (u32 i = 1; i <= 1000; i++) {
    if (!scroll_to(list, {0, i * 32.0f})) break;
    s.act();
    peak = max(peak, s.ui.memory().pool_bytes);
  }
  if (test::verbose()) printf("  scroll tree pool: %llu bytes initial, %llu peak\n", (unsigned long long)start, (unsigned long long)peak);
  EXPECT_NEAR(list->scroll().y, scroll_max(list).y, 0.01);
  EXPECT(peak < 3 * start);
}

TEST(ui_fields_native_select_group_identity) {
  for (auto& o : many_choices) o = {.value = "A", .group = "Engineering"};
  many_choices[510].value = "Shared";
  Screen s;
  auto* list = open_large_select(s);
  REQUIRE(list);
  scroll_to(list, {0, 500 * 32.0f});
  s.act();
  auto* shared = s.get_by_role(Role::Option, "Shared");
  auto* group = s.get_by_role(Role::Group, "Engineering");
  scroll_to(list, {0, 501 * 32.0f});
  s.act();
  EXPECT(s.get_by_role(Role::Group, "Engineering") == group);
  EXPECT(s.get_by_role(Role::Option, "Shared") == shared);
  EXPECT(s.rt.stats.render.created < 8 && s.rt.stats.render.removed < 8);
}

TEST(ui_fields_native_select_pinned_group) {
  for (u32 i = 0; i < IW_COUNT(many_choices); i++)
    many_choices[i] = {.value = "Option", .group = i < 500 ? Str("Engineering") : Str("Sales")};
  many_choices[0].value = "First";
  Screen s;
  auto* list = open_large_select(s);
  REQUIRE(list);
  scroll_to(list, {0, scroll_max(list).y});
  s.act();
  auto* engineering = s.get_by_role(Role::Group, "Engineering");
  REQUIRE(engineering);
  auto* pinned = s.within(engineering).get_by_role(Role::Option, "First");
  REQUIRE(pinned);
  EXPECT_EQ(find_attr(pinned, "id")->value, find_attr(s.get_by_role(Role::Combobox), "aria-activedescendant")->value);
  EXPECT(s.get_by_role(Role::Group, "Sales"));
}

static Node* BlockSelect() {
  static constexpr NativeSelectOption short_and_wide[] = {{"i"}, {"WWW"}};
  return div("flex", NativeSelect({.options = {short_and_wide, 2}, .classes = "block"}));
}

TEST(ui_fields_native_select_block_width) {
  Screen s;
  route(s);
  s.mount(BlockSelect);
  auto* trigger = s.get_by_role(Role::Combobox);
  REQUIRE(trigger);
  f32 width = s.box(trigger).w();
  s.focus(trigger);
  s.key(Key::Right);
  EXPECT_EQ(shown(trigger), "WWW");
  EXPECT_NEAR(width, s.box(trigger).w(), 0.01);
}

static Node* BottomSelect() {
  return div("absolute top-[700px] left-4", NativeSelect({.options = {kStatus, IW_COUNT(kStatus)}}));
}

TEST(ui_fields_native_select_flipped_listbox_attrs) {
  Screen s;
  route(s);
  s.mount(BottomSelect);
  s.click(s.get_by_role(Role::Combobox));
  auto* list = s.get_by_role(Role::ListBox);
  REQUIRE(list && find_attr(list, "data-side") && find_attr(list, "data-align"));
  EXPECT_EQ(find_attr(list, "data-side")->value, "top");
  EXPECT_EQ(find_attr(list, "data-align")->value, "start");
  s.resize({1024, 1100});
  EXPECT_EQ(find_attr(list, "data-side")->value, "bottom");
}

// Controlled: the parent keeps the value; one it does not store does not stay.
Node* ControlledSelect() {
  auto v = use_state_with([] { return String("done"); });
  StateHandle<bool> frozen = use_state(false);
  return div("flex gap-2 p-4",
                NativeSelect({.options = {kStatus, IW_COUNT(kStatus)}, .value = v.get(), .label = "Status",
                                  .on_value_change = [v, frozen](Str x) {
                                    g_select_value.append(x);
                                    if (!frozen.get()) v.set(String(x));
                                  }}),
                Button({.on_click = [frozen] { frozen.set(true); }}, "Freeze"));
}

TEST(ui_fields_native_select_controlled) {
  Screen s;
  route(s);
  s.mount(ControlledSelect);
  Element* sel = s.get_by_role(Role::Combobox, "Status");
  REQUIRE(sel);
  EXPECT_EQ(shown(sel), "Done");
  s.focus(sel);
#if IW_OS_MACOS
  s.key(Key::Down);
  REQUIRE(s.query_by_role(Role::ListBox));
  s.key(Key::Down);
  s.key(Key::Enter);
#else
  s.key(Key::Down);
#endif
  EXPECT_EQ(shown(sel), "Cancelled");
  s.click(s.get_by_role(Role::Button, "Freeze"));
  s.focus(sel);
  g_select_value.clear();
  s.key(Key::Left);
  s.key(Key::Left);
  EXPECT_EQ(shown(sel), "Cancelled");
  EXPECT_EQ(g_select_value.str(), "donedone");
  EXPECT_EQ(s.errors, 0u);
}

// The parent's state String as the value: on_value_change stores a new String and frees the old one,
// which the select's last props viewed.
const NativeSelectOption kTodoDone[] = {{.value = "todo", .label = "Todo"}, {.value = "done", .label = "Done"}};

Node* SelectFromParentState() {
  auto v = use_state_with([] { return String("todo"); });
  return div("p-4", NativeSelect({.options = {kTodoDone, IW_COUNT(kTodoDone)}, .value = v.get(), .label = "Status",
                                         .on_value_change = [v](Str x) { v.set(String(x)); }}));
}

TEST(ui_fields_native_select_value_from_parent_state) {
  Screen s;
  route(s);
  s.mount(SelectFromParentState);
  Element* sel = s.get_by_role(Role::Combobox, "Status");
  REQUIRE(sel);
  EXPECT_EQ(shown(sel), "Todo");
  s.focus(sel);
#if IW_OS_MACOS
  s.key(Key::Down);
  REQUIRE(s.query_by_role(Role::ListBox));
  s.key(Key::Down);
  s.key(Key::Enter);
#else
  s.key(Key::Down);
#endif
  EXPECT_EQ(shown(sel), "Done");
  EXPECT_EQ(s.errors, 0u);
}

Node* ChangingSelect() {
  auto phase = use_state(0u);
  static constexpr NativeSelectOption choices[] = {{"X"}, {"A"}, {"B"}};
  Slice<const NativeSelectOption> opts;
  if (phase.get() == 1) opts = {choices + 1, 2};
  if (phase.get() == 2) opts = {choices, 3};
  if (phase.get() == 3) opts = {choices, 1};
  return div("flex gap-2", NativeSelect({.options = opts}),
                Button({.on_click = [phase] { phase.set(phase.get() + 1); }}, "Update"));
}

TEST(ui_fields_native_select_option_identity) {
  Screen s;
  route(s);
  s.mount(ChangingSelect);
  Element* sel = s.get_by_role(Role::Combobox), *update = s.get_by_role(Role::Button, "Update");
  REQUIRE(sel && update);
  EXPECT(!shown(sel).len());
  s.click(update);
  EXPECT_EQ(shown(sel), "A");
  s.focus(sel);
  s.key(Key::Right);
  EXPECT_EQ(shown(sel), "B");
  s.click(update);
  EXPECT_EQ(shown(sel), "B");
  s.click(update);
  EXPECT_EQ(shown(sel), "X");
}

TEST(ui_fields_native_select_unmount_in_on_change) {
  for (u32 via = 0; via < 2; ++via) {
    struct Probe {
      Screen* s;
      usize seen = 0;
      String value;
    } probe{nullptr};
    Screen s;
    route(s);
    probe.s = &s;
    s.mount(
        +[](Probe* const& p) {
          char v1[] = "first", v2[] = "second";
          NativeSelectOption rows[] = {{.value = cstr(v1), .label = "First"}, {.value = cstr(v2), .label = "Second"}};
          return NativeSelect({.options = {rows, 2}, .default_value = "first", .on_value_change = [p, marker = usize(517)](Str v) {
                                     p->s->ui.unmount();
                                     p->seen = marker;
                                     p->value = String(v);
                                   }});
        },
        &probe);
    Element* trigger = s.get_by_role(Role::Combobox);
    REQUIRE(trigger);
    s.click(trigger);
    REQUIRE(s.query_by_role(Role::ListBox));
    if (via == 0) {
      s.click(s.get_by_role(Role::Option, "Second"));
    } else {
      s.key(Key::Down);
      s.key(Key::Enter);
    }
    EXPECT_EQ(probe.seen, 517u);
    EXPECT_EQ(probe.value.str(), "second");
    EXPECT(!s.query_by_role(Role::ListBox));
    EXPECT(!s.query_by_role(Role::Combobox));
  }
}

// ---------------------------------------------------------------------------------------------
// Input Group

u32 g_group_posts = 0;

Node* InputGroupSample() {
  return div(
      "flex w-96 flex-col gap-4 p-4",
      InputGroup({}, InputGroupInput({.placeholder = "Search..."}),
                 InputGroupAddon({}, icon("", icons::Search))->test_id("search-addon"),
                 InputGroupAddon({.align = InputGroupAlign::InlineEnd}, "12 results")->test_id("results"))
          ->test_id("search"),
      InputGroup({}, InputGroupInput({.placeholder = "0.00", .invalid = true}),
                 InputGroupAddon({}, InputGroupText({}, "$")))
          ->test_id("invalid"),
      InputGroup({}, InputGroupTextarea({.placeholder = "Write a comment..."}),
                 InputGroupAddon({.align = InputGroupAlign::BlockEnd}, InputGroupText({}, "0/280"),
                                 InputGroupButton({.variant = ButtonVariant::Default, .size = InputGroupButtonSize::Sm,
                                                       .classes = "ml-auto", .on_click = [] { g_group_posts++; }},
                                                  "Post"))
                     ->test_id("comment-addon"))
          ->test_id("comment"));
}

static const Shadow* field_shadow(const Element* e, ShadowSource source) {
  const ShadowList* list = e->style->shadows;
  for (u32 i = 0; list && i < list->count; ++i)
    if (list->layers[i].source == source) return &list->layers[i];
  return nullptr;
}

static void expect_field_focus(Element* e, Color ink) {
  Color border = e->style->border_color[0];
  EXPECT_EQ(border.r, ink.r);
  EXPECT_EQ(border.g, ink.g);
  EXPECT_EQ(border.b, ink.b);
  EXPECT(border.a >= 127 && border.a <= 128);
  EXPECT(!field_shadow(e, ShadowFromRing));
}

TEST(ui_fields_state168_text_focus) {
  Screen s;
  s.mount(+[]() {
    return div("text-foreground", Input({.placeholder = "Name"}), Textarea({.placeholder = "Notes"}));
  });
  constexpr Str labels[] = {"Name", "Notes"};
  for (Str label : labels) {
    s.tab();
    Element* field = s.get_by_placeholder(label);
    REQUIRE(field && s.doc.focus == field);
    expect_field_focus(field, field->parent->style->text.color);
  }
}

TEST(ui_fields_state168_group_focus_and_invalid) {
  Screen s;
  s.mount(+[]() {
    return div("text-foreground", InputGroup({}, InputGroupInput({.placeholder = "Name"}),
                    InputGroupAddon({}, "Info")->aria("invalid", "true")),
                  InputGroup({}, InputGroupTextarea({.placeholder = "Notes", .invalid = true})),
                  Textarea({.placeholder = "Reference", .invalid = true}));
  });
  auto* name = s.get_by_placeholder("Name");
  auto* notes = s.get_by_placeholder("Notes");
  auto* reference = s.get_by_placeholder("Reference");
  REQUIRE(name && notes && reference);
  Color invalid = reference->style->border_color[0];
  EXPECT(name->parent->style->border_color[0] != invalid);
  EXPECT_EQ(notes->parent->style->border_color[0], invalid);
  s.tab();
  REQUIRE(s.doc.focus == name);
  expect_field_focus(name->parent, reference->parent->style->text.color);
  EXPECT(!field_shadow(name, ShadowFromRing));
  s.tab();
  REQUIRE(s.doc.focus == notes);
  EXPECT_EQ(notes->parent->style->border_color[0], invalid);
  const Shadow* notes_ring = field_shadow(notes->parent, ShadowFromRing);
  REQUIRE(notes_ring);
  EXPECT_EQ(notes_ring->spread, 1);
  EXPECT_EQ(notes_ring->color, invalid);
  EXPECT(!field_shadow(notes, ShadowFromRing));
  s.tab();
  REQUIRE(s.doc.focus == reference);
  EXPECT_EQ(reference->style->border_color[0], invalid);
  const Shadow* ref_ring = field_shadow(reference, ShadowFromRing);
  REQUIRE(ref_ring);
  EXPECT_EQ(ref_ring->spread, 1);
  EXPECT_EQ(ref_ring->color, invalid);
  s.blur();
  EXPECT(!field_shadow(notes->parent, ShadowFromRing));
  EXPECT(!field_shadow(reference, ShadowFromRing));
  EXPECT_EQ(notes->parent->style->border_color[0], invalid);
}

TEST(ui_fields_invalid_focus_visible_ring) {
  Screen s;
  s.mount(+[]() {
    static constexpr NativeSelectOption opts[] = {{"a", "Alpha"}, {"b", "Beta"}};
    return div(
        "text-foreground flex flex-col gap-2 p-2",
        Input({.placeholder = "BadInput", .invalid = true}),
        Textarea({.placeholder = "BadArea", .invalid = true}),
        Select({.options = {opts, IW_COUNT(opts)}, .invalid = true, .label = "BadSelect", .placeholder = "BadSelect"}),
        NativeSelect({.options = {opts, IW_COUNT(opts)}, .invalid = true, .label = "BadNative"}),
        InputGroup({}, InputGroupInput({.placeholder = "BadGroupInput", .invalid = true})));
  });
  Element* bad_input = s.get_by_placeholder("BadInput");
  Element* bad_area = s.get_by_placeholder("BadArea");
  Element* bad_select = s.get_by_role(Role::Combobox, "BadSelect");
  Element* bad_native = s.get_by_role(Role::Combobox, "BadNative");
  Element* bad_group_input = s.get_by_placeholder("BadGroupInput");
  REQUIRE(bad_input && bad_area && bad_select && bad_native && bad_group_input);
  Color destructive = bad_input->style->border_color[0];
  EXPECT(destructive.a == 255 && destructive.r > destructive.b);

  Element* targets[] = {bad_input, bad_area, bad_select, bad_native, bad_group_input->parent};
  for (Element* el : targets) EXPECT(!field_shadow(el, ShadowFromRing));

  for (u32 i = 0; i < IW_COUNT(targets); ++i) {
    s.tab();
    Element* focused = i == 4 ? bad_group_input : targets[i];
    REQUIRE(s.doc.focus == focused);
    const Shadow* ring = field_shadow(targets[i], ShadowFromRing);
    REQUIRE(ring);
    EXPECT_EQ(ring->spread, 1);
    EXPECT_EQ(ring->color, destructive);
    if (i == 4) EXPECT(!field_shadow(bad_group_input, ShadowFromRing));
  }
  s.blur();
  for (Element* el : targets) EXPECT(!field_shadow(el, ShadowFromRing));
}

TEST(ui_fields_input_group) {
  Screen s;
  route(s);
  g_group_posts = 0;
  s.mount(InputGroupSample);
  Element* group = s.get_by_test_id("search");
  Element* input = s.get_by_placeholder("Search...");
  Element* start = s.get_by_test_id("search-addon");
  Element* end = s.get_by_test_id("results");
  REQUIRE(group && input && start && end);
  // Addons come after the control in the tree and show at their edge (order), the input making
  // room for them (has-[>[data-align=inline-start]]:[&>input]:pl-2).
  EXPECT_NEAR(s.box(group).h(), 32, 0.01);
  EXPECT(s.box(start).x1 <= s.box(input).x0 + 0.01f && s.box(input).x1 <= s.box(end).x0 + 0.01f);
  EXPECT_EQ(input->style->layout.padding[SideLeft].px, 8);
  EXPECT_EQ(find_attr(end, "data-align")->value, "inline-end");
  // The control's focus border is the group's.
  Color idle = group->style->border_color[0];
  EXPECT_EQ(idle.a, 0);
  s.click(start);  // a click on an addon focuses the input
  EXPECT(s.doc.focus == input);
  EXPECT(group->style->border_color[0] != idle && group->style->border_color[0].a > 0);
  s.blur();
  s.pointer_move({0, 0});
  EXPECT_EQ(group->style->border_color[0], idle);
  s.click(end);
  EXPECT(s.doc.focus == input);
  // An invalid control turns the group destructive.
  Element* invalid = s.get_by_test_id("invalid");
  EXPECT(invalid->style->border_color[0] != idle);
  // A block-end addon: a column, the addon under the textarea; its button clicks without focusing.
  Element* comment = s.get_by_test_id("comment");
  Element* area = s.get_by_placeholder("Write a comment...");
  Element* addon = s.get_by_test_id("comment-addon");
  EXPECT(s.box(addon).y0 >= s.box(area).y1 - 0.01f);
  EXPECT_NEAR(s.box(area).w(), s.box(comment).w() - 2, 0.01);
  Element* post = s.get_by_role(Role::Button, "Post");
  EXPECT_EQ(find_attr(post, "type")->value, "button");
  EXPECT_EQ(find_attr(post, "data-size")->value, "sm");
  EXPECT_NEAR(s.box(post).x1, s.box(addon).x1 - 10, 0.01);  // ml-auto, then the addon's px-2.5
  s.blur();
  s.click(post);
  EXPECT_EQ(g_group_posts, 1u);
  EXPECT(s.doc.focus == post);
  // An addon looks for an input only (querySelector("input")): a textarea's addon focuses nothing.
  s.blur();
  s.click(s.get_by_text("0/280"));
  EXPECT(!s.doc.focus);
  EXPECT_EQ(s.errors, 0u);
}

// ---------------------------------------------------------------------------------------------
// Input

Node* InputSample() {
  return div(
      "flex w-96 flex-col gap-4 p-4",
      Field({}, FieldLabel({.for_id = "input-api"}, "API Key"),
            Input({.placeholder = "sk-...", .type = "password", .id = "input-api"})->test_id("api"),
            FieldDescription({}, "Your API key is encrypted and stored securely.")),
      Field({.disabled = true}, FieldLabel({.for_id = "input-disabled"}, "Email"),
            Input({.placeholder = "Email", .type = "email", .id = "input-disabled", .disabled = true})->test_id("disabled"),
            FieldDescription({}, "This field is currently disabled.")),
      Field({.invalid = true}, FieldLabel({.for_id = "input-invalid"}, "Invalid Input"),
            Input({.placeholder = "Error", .id = "input-invalid", .invalid = true})->test_id("invalid"),
            FieldDescription({}, "This field contains validation errors.")),
      Field({}, FieldLabel({.for_id = "input-file"}, "Picture"),
            Input({.type = "file", .id = "input-file"})->test_id("file")),
      Field({.orientation = FieldOrientation::Horizontal}, Input({.placeholder = "Search...", .type = "search", .id = "input-search"}),
            Button({}, "Search")));
}

TEST(ui_fields_input_verify) {
  Screen s;
  route(s);
  s.mount(InputSample);
  Element* api = s.get_by_test_id("api");
  Element* invalid = s.get_by_test_id("invalid");
  Element* disabled = s.get_by_test_id("disabled");
  Element* file = s.get_by_test_id("file");
  REQUIRE(api && invalid && disabled && file);
  EXPECT(find_attr(api, "data-slot") && find_attr(api, "data-slot")->value == Str("input"));
  EXPECT(find_attr(file, "type") && find_attr(file, "type")->value == Str("file"));
  EXPECT(find_attr(invalid, "aria-invalid") && find_attr(invalid, "aria-invalid")->value == Str("true"));
  EXPECT(testing::is_disabled(disabled));
  s.focus(disabled);
  EXPECT(s.doc.focus != disabled);
  // Label activation still focuses a text input and typing edits it.
  s.click(s.get_by_text("API Key"));
  EXPECT(s.doc.focus == api);
  s.type(api, "abcd");
  EXPECT_EQ(testing::value(api), "abcd");
  EXPECT_EQ(s.errors, 0u);
}

// `value` set: the parent owns the text. Typing asks through on_input with the edited text, and the
// field shows the parent's value until the parent stores the edit.
static u32 g_input_asks = 0;
static String g_input_asked;
static StateHandle<String> g_input_kept;

Node* InputFollowsParent() {
  StateHandle<String> kept = use_state_with([] { return String(Str("b")); });
  g_input_kept = kept;
  return div("p-4", Input({.value = str(kept.get().str()), .on_input = [](Event& e) {
                                   g_input_asks++;
                                   g_input_asked = String(e.text);
                                 }})->aria("label", "Kept"));
}

TEST(ui_fields_input_value_follows_the_parent) {
  Screen s;
  route(s);
  g_input_asks = 0;
  s.mount(InputFollowsParent);
  Element* field = s.get_by_role(Role::Textbox, "Kept");
  REQUIRE(field);
  EXPECT_EQ(testing::value(field), "b");
  s.type(field, "c");
  EXPECT_EQ(g_input_asks, 1u);
  EXPECT_EQ(g_input_asked.str(), "bc");
  EXPECT_EQ(testing::value(field), "b");
  // The parent stores the edit: the field shows it.
  g_input_kept.set(String(Str("bc")));
  s.act();
  EXPECT_EQ(testing::value(field), "bc");
}

// A local String as the value: the field is applied after the parent returned and freed it, so the
// call keeps a copy.
Node* InputFromLocal() {
  String v(Str("b"));
  return div("p-4", Input({.value = v, .on_input = [](Event&) {}})->aria("label", "Probe"));
}

TEST(ui_fields_input_value_from_a_local_string) {
  Screen s;
  route(s);
  s.mount(InputFromLocal);
  Element* field = s.get_by_role(Role::Textbox, "Probe");
  REQUIRE(field);
  EXPECT_EQ(testing::value(field), "b");
}

#if IW_DEBUG
// `.value` with no on_input: the field drops every edit. Debug reports it once per call site.
static StateHandle<u32> g_fixed_renders;

TEST(ui_fields_input_value_without_on_input_reports_once) {
  Screen s;
  route(s);
  static u32 reports;
  reports = 0;
  auto previous = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "Input: .value with no on_input drops every edit; use .default_value for a starting value") &&
        strstr(msg, "test_ui_fields.cpp:"))
      ++reports;
  };
  s.mount(+[]() {
    g_fixed_renders = use_state(0u);
    return div("p-4", Input({.placeholder = "name", .value = "fixed"}),
                  txt("", fmt("render %u", g_fixed_renders.get())));
  });
  g_fixed_renders.set(1);
  s.act();
  iw_test_log_observer = previous;
  EXPECT(s.query_by_text("render 1"));
  EXPECT_EQ(reports, 1u);
}
#endif

// ---------------------------------------------------------------------------------------------
// Native file chooser: synthetic paths only. Screen never opens a dialog or a file.

struct FileSampleProps {
  Fn<void(Event&)> change;
};

Node* FileSample(const FileSampleProps& p) {
  return div("flex flex-col gap-2 p-4", Label({.for_id = "picture"}, "Picture"),
                Input({.type = "file", .id = "picture", .on_change = p.change}));
}

TEST(ui_fields_file_chooser_activation_and_result) {
  Screen s;
  route(s);
  u32 calls = 0, changes = 0;
  String path;
  Fn<void(Str)> finish;
  s.rt.text_input.host.choose_file = [&calls, &finish](Fn<void(Str)> done) { calls++; finish = done; };
  s.mount(FileSample, FileSampleProps{[&](Event& e) { changes++; path.clear(); path.append(e.text); }});
  Element* input = s.get_by_label_text("Picture");
  REQUIRE(input);
  s.click(s.get_by_text("Picture"));
  EXPECT(s.doc.focus == input);
  EXPECT(!s.ime_enabled);
  REQUIRE_EQ(calls, 1u);
  finish({});
  EXPECT_EQ(changes, 0u);
  s.key(Key::Enter);
  REQUIRE_EQ(calls, 2u);
#if IW_OS_WINDOWS
  constexpr Str picked = R"(\synthetic\private\portrait.png)";
#else
  constexpr Str picked = "/synthetic/private/portrait.png";
#endif
  finish(picked);
  finish("/synthetic/duplicate.png");  // the consumed completion cannot deliver a second change
  s.act();
  EXPECT_EQ(testing::value(input), "portrait.png");
  EXPECT_EQ(changes, 1u);
  EXPECT_EQ(path.str(), picked);
  s.key(Key::Space);
  REQUIRE_EQ(calls, 3u);
  finish({});
  s.rt.input({.kind = platform::EventKind::Text, .codepoint = 'x'});
  s.act();
  EXPECT_EQ(calls, 3u);
  EXPECT_EQ(testing::value(input), "portrait.png");
  EXPECT(s.doc.focus == input);
  s.blur();
  EXPECT_EQ(changes, 1u);
}

TEST(ui_fields_file_chooser_stale_results) {
  Fn<void(Str)> stale, later;
  u32 changes = 0;
  {
    Screen s;
    route(s);
    FileSampleProps props{[&changes](Event&) { changes++; }};
    s.mount(FileSample, props);
    s.rt.text_input.host.choose_file = [&stale](Fn<void(Str)> done) { stale = done; };
    s.click(s.get_by_label_text("Picture"));
    REQUIRE(stale);
    s.ui.unmount();
    s.mount(FileSample, props);
    Element* replacement = s.get_by_label_text("Picture");
    s.rt.text_input.host.choose_file = [&later](Fn<void(Str)> done) { later = done; };
    s.click(replacement);
    REQUIRE(later);
    stale("/synthetic/stale.txt");
    EXPECT_EQ(testing::value(replacement), "");
    EXPECT_EQ(changes, 0u);
  }
  later("/synthetic/late.txt");
  EXPECT_EQ(changes, 0u);
}

TEST(ui_fields_file_chooser_controlled_display) {
  Screen s;
  route(s);
  s.mount(+[]() {
    auto accepted = use_state(false);
    return Input({.type = "file", .value = accepted.get() ? Str("/synthetic/committed/note.txt") : Str{},
                      .on_change = [accepted](Event& e) {
                        accepted.set(e.text == Str("/synthetic/committed/note.txt"));
                      }})->test_id("file");
  });
  s.rt.text_input.host.choose_file = [](Fn<void(Str)> done) { done("/synthetic/committed/note.txt"); };
  Element* input = s.get_by_test_id("file");
  s.click(input);
  EXPECT_EQ(testing::value(input), "note.txt");
  EXPECT(s.ui.verify());
}

TEST(ui_fields_file_chooser_plain_dom_owns_display) {
  Screen s;
  s.mount(+[]() { return div(""); });
  Element raw;
  raw.tag = Tag::Input;
  Attr attrs[] = {{"type", "file"}};
  raw.set_attrs({attrs, 1});
  append_child(s.doc.root, &raw);
  String delivered;
  Handler handlers[] = {{.type = EventType::Change, .fn = [&delivered](Event& e) { delivered.append(e.text); }}};
  raw.set_handlers({handlers, 1});
  char path[] = "/synthetic/local.txt";
  s.rt.text_input.host.choose_file = [&path](Fn<void(Str)> done) { done(cstr(path)); };
  click(&s.doc, &raw);
  memset(path, 'x', sizeof(path));
  EXPECT_EQ(raw.text, "local.txt");
  EXPECT_EQ(delivered.str(), "/synthetic/local.txt");
  text_input_release(&s.rt.text_input, &raw);
  EXPECT(raw.text.empty());
  remove_child(&raw);
}

TEST(ui_fields_file_chooser_rejects_edit_api) {
  Screen s;
  route(s);
  u32 events = 0;
  s.mount(+[](const FileSampleProps& p) {
    return Input({.type = "file", .on_input = p.change, .on_change = p.change})->test_id("file");
  }, FileSampleProps{[&events](Event&) { events++; }});
  s.rt.text_input.host.choose_file = [](Fn<void(Str)> done) { done("/synthetic/note.txt"); };
  Element* input = s.get_by_test_id("file");
  s.click(input);
  auto before = text_field_state(&s.rt.text_input, input);
  text_field_select(&s.rt.text_input, input, 0, 4);
  auto after = text_field_state(&s.rt.text_input, input);
  EXPECT_EQ(after.selection_start, before.selection_start);
  EXPECT_EQ(after.selection_end, before.selection_end);
  EXPECT(!text_field_insert(&s.rt.text_input, input, "typed"));
  EXPECT_EQ(testing::value(input), "note.txt");
  EXPECT_EQ(events, 1u);
}

TEST(ui_fields_file_chooser_forgets_previous_editor) {
  struct ModeProps {
    StateHandle<bool>* mode;
    Fn<void(Event&)> record;
  };
  Screen s;
  route(s);
  StateHandle<bool> mode;
  u32 events = 0;
  s.mount(+[](const ModeProps& p) {
    *p.mode = use_state(false);
    // A text field (passwords disable the input method, #252), reused as a file field.
    return Input({.type = p.mode->get() ? Str("file") : Str("text"), .default_value = "synthetic seed",
                      .on_input = p.record, .on_change = p.record})->test_id("same");
  }, ModeProps{&mode, [&events](Event&) { events++; }});
  Element* input = s.get_by_test_id("same");
  s.type(input, "x");
  s.rt.input({.kind = platform::EventKind::CompositionStart});
  s.rt.input({.kind = platform::EventKind::CompositionUpdate, .text = "synthetic preedit", .caret = 1});
  REQUIRE(text_field_state(&s.rt.text_input, input).composing);
  u32 before = events;
  mode.set(true);
  s.act();
  EXPECT(s.get_by_test_id("same") == input);
  EXPECT(testing::value(input).empty());
  auto state = text_field_state(&s.rt.text_input, input);
  EXPECT(!state.composing && state.composition.empty() && state.value.empty());
  EXPECT(text_field(&s.rt.text_input, input)->shows == FieldShows::Placeholder);
  s.blur();
  EXPECT_EQ(events, before);
}

// OTP input

String g_otp_value;
u32 g_otp_changes = 0;

Node* OTPInputSample() {
  return div(
      "flex flex-col items-start gap-4 p-4",
      Label({.for_id = "otp"}, "Code"),
      OTPInput({.id = "otp", .max_length = 6, .pattern = OTPInputPattern::Digits, .on_value_change = [](Str v) {
             g_otp_value.clear();
             g_otp_value.append(v);
             g_otp_changes++;
           }},
          OTPInputGroup({.classes = "*:data-[slot=otp-input-slot]:h-12"}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}), OTPInputSlot({.index = 2}))->test_id("first"),
          OTPInputSeparator()->test_id("sep"),
          OTPInputGroup({.classes = "[&>[data-slot^=input-]]:h-12"}, OTPInputSlot({.index = 3}), OTPInputSlot({.index = 4}), OTPInputSlot({.index = 5}))->test_id("second")),
      Button({}, "Continue"));
}

TEST(ui_fields_otp_index_tiles_168) {
  constexpr ThemeMode modes[] = {ThemeMode::Light, ThemeMode::Dark};
  for (auto mode : modes) {
    Screen s({.viewport = {360, 160}, .pixels = true});
    route(s);
    s.rt.theme.set_mode(mode);
    s.mount(+[]() {
      return div("p-4", OTPInput({.max_length = 3},
          OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}),
                        OTPInputSlot({.index = 2, .classes = "bg-red-500 text-white"}))->test_id("tiles")));
    });
    Element* first = s.get_by_test_id("tiles")->first;
    REQUIRE(first && first->next);
    Element* second = first->next;
    auto face = [&](Element* el) {
      Rect r = s.box(el);
      return s.pixel((i32)r.x0 + 5, (i32)r.y0 + 5);
    };
    Color resting = face(first);
    EXPECT(s.box(second).x0 > s.box(first).x1);
    s.tab();
    REQUIRE(s.doc.focus == s.get_by_role(Role::Textbox));
    Color focused = face(first);
    EXPECT(focused != resting && face(second) == resting);
    REQUIRE(first->first && first->first->first);
    EXPECT(first->first->first->style->background != focused);
    send_text(s, '7');
    EXPECT_EQ(testing::text_content(first).str(), "7");
    EXPECT(face(first) == resting && face(second) == focused);
    s.click(first);
    EXPECT(face(first) == focused && face(second) == resting);
    EXPECT_EQ(testing::text_content(first).str(), "7");
    EXPECT(first->first && first->first->style->text.color != focused);
    Element* custom = second->next;
    REQUIRE(custom);
    Color custom_face = face(custom), custom_ink = custom->style->text.color;
    s.key(Key::End);
    send_text(s, '8');
    EXPECT_EQ(find_attr(custom, "data-active")->value, "true");
    EXPECT(face(custom) == custom_face && custom->style->text.color == custom_ink);
    REQUIRE(custom->first && custom->first->first);
    EXPECT(custom->first->first->style->background == custom_ink);
  }
}

TEST(ui_fields_otp_input_slots_pattern_and_paste) {
  Screen s;
  route(s);
  g_otp_value.clear();
  g_otp_changes = 0;
  s.mount(OTPInputSample);
  Array<Element*> boxes = s.query_all_by_role(Role::Textbox);
  EXPECT_EQ(boxes.len, 1u);  // one text input drives all slots
  Element* input = boxes.len ? boxes[0] : nullptr;
  REQUIRE(input);
  // The label focuses the input.
  s.click(s.get_by_text("Code"));
  EXPECT(s.doc.focus == input);
  Element* first = s.get_by_test_id("first")->first;
  Element* fourth = s.get_by_test_id("second")->first;
  REQUIRE(first && fourth);
  EXPECT_EQ(s.box(first).h(), 48);
  EXPECT_EQ(s.box(fourth).h(), 32);
  EXPECT(first->first && first->first->first);  // fake caret, not a second text field
  // Pattern filter: only digits stay.
  for (char digit : Str("12a3")) send_text(s, digit);
  EXPECT_EQ(g_otp_value.str(), "123");
  EXPECT_EQ(testing::text_content(first).str(), "1");
  EXPECT_EQ(testing::text_content(first->next).str(), "2");
  EXPECT_EQ(testing::text_content(first->next->next).str(), "3");
  EXPECT_EQ(find_attr(fourth, "data-active")->value, "true");
  s.key(Key::Left);
  EXPECT_EQ(find_attr(first->next->next, "data-active")->value, "true");
  s.key(Key::Right);
  // Paste fills up to max_length.
  s.clipboard.clear();
  s.clipboard.append("9a87654321");
#if IW_OS_MACOS
  constexpr u8 shortcut = platform::ModSuper;
#else
  constexpr u8 shortcut = platform::ModCtrl;
#endif
  s.key(Key::A, shortcut);
  s.key(Key::V, shortcut);
  EXPECT_EQ(g_otp_value.str(), "987654");
  EXPECT_EQ(testing::text_content(fourth->next->next).str(), "4");
  s.click(first->next);
  s.clipboard.clear();
  s.clipboard.append("x");
  s.key(Key::V, shortcut);
  EXPECT_EQ(input->text, "987654");  // a rejected paste preserves the selection
  s.clipboard.clear();
  s.clipboard.append("1");
  s.key(Key::V, shortcut);
  EXPECT_EQ(input->text, "917654");
  for (int i = 0; i < 4; i++) { s.key(Key::Left); s.key(Key::Right); }
  u64 allocs = heap_alloc_count();
  for (int i = 0; i < 12; i++) { s.key(Key::Left); s.key(Key::Right); }
  EXPECT_EQ(heap_alloc_count() - allocs, 0u);
  s.tab();
  EXPECT_EQ(find_attr(first->next->next, "data-active")->value, "false");
  // A separator is rendered with role separator.
  EXPECT_EQ(s.query_all_by_role(Role::Separator).len, 1u);
  EXPECT(g_otp_changes > 0);
  EXPECT_EQ(s.errors, 0u);
}

// ---------------------------------------------------------------------------------------------
Node* ControlledOTPSample() {
  auto code = use_state(String("é"));
  return div("flex flex-col",
      OTPInput({.value = code.get().str(), .max_length = 2,
                    .on_value_change = [code](Str v) { if (find(v, 'x') < 0) code.set(String(v)); }},
          OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}))->test_id("controlled")),
      OTPInput({.default_value = "12", .disabled = true, .max_length = 2},
          OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}))->test_id("locked")));
}

TEST(ui_fields_otp_input_controlled_unicode_and_disabled) {
  Screen s;
  route(s);
  s.mount(ControlledOTPSample);
  Element* group = s.get_by_test_id("controlled"), *locked = s.get_by_test_id("locked");
  auto boxes = s.query_all_by_role(Role::Textbox);
  REQUIRE(boxes.len == 2 && group && locked);
  s.tab();
  send_text(s, 'x');
  EXPECT_EQ(boxes[0]->text, "é");
  send_text(s, 0x1f511);
  EXPECT_EQ(boxes[0]->text, "é🔑");
  EXPECT_EQ(testing::text_content(group->first->next).str(), "🔑");
  s.click(locked->first);
  EXPECT(s.doc.focus != boxes[1]);
  EXPECT_EQ(testing::text_content(locked).str(), "12");
  EXPECT_EQ(s.errors, 0u);
}

// Message, Bubble, Marker, Trace

Node* ChatSample() {
  return div(
      "w-[520px] p-4",
      MessageGroup({},
          Message({}, MessageAvatar({}, div("size-8 rounded-full bg-muted")), MessageContent({},
                                                                                                           Bubble({.variant = BubbleVariant::Muted},
                                                                                                                  BubbleContent({}, "Can you check this?")))),
          Message({.align = MessageAlign::End},
                  MessageAvatar({}, div("size-8 rounded-full bg-muted")),
                  MessageContent({},
                                 Bubble({.align = BubbleAlign::End}, BubbleContent({}, "Done."), BubbleReactions({}, "👍")->test_id("reactions")),
                                 MessageFooter({}, "Read")))->test_id("message-end")),
      Marker({.variant = MarkerVariant::Separator}, MarkerContent({}, "Today"))->test_id("marker"),
      Trace({}, TraceLine({.status = TraceStatus::Running}, TraceTitle({}, "Thinking"))->test_id("running"),
            TraceCollapsible({}, TraceCollapsibleTrigger({}, TraceLine({}, TraceTitle({}, "Ran node --version"))),
                             TraceCollapsibleContent({}, div("", "v22")->test_id("trace-output")))));
}

TEST(ui_fields_message_bubble_marker_trace) {
  Screen s;
  route(s);
  s.mount(ChatSample);
  Element* end = s.get_by_test_id("message-end");
  Element* marker = s.get_by_test_id("marker");
  Element* running = s.get_by_test_id("running");
  REQUIRE(end && marker && running);
  EXPECT(find_attr(end, "data-align") && find_attr(end, "data-align")->value == Str("end"));
  EXPECT(find_attr(marker, "data-variant") && find_attr(marker, "data-variant")->value == Str("separator"));
  EXPECT(find_attr(running, "data-status") && find_attr(running, "data-status")->value == Str("running"));
  EXPECT(!s.query_by_test_id("trace-output"));
  Element* trigger = s.get_by_role(Role::Button, "Ran node --version");
  REQUIRE(trigger);
  EXPECT_EQ(find_attr(trigger, "aria-expanded")->value, "false");
  s.focus(trigger);
  s.key(Key::Space);
  EXPECT(s.query_by_test_id("trace-output"));
  EXPECT_EQ(find_attr(trigger, "aria-expanded")->value, "true");
  Element* panel = s.get_by_test_id("trace-output")->parent->parent;
  EXPECT_EQ(find_attr(panel, "id")->value, find_attr(trigger, "aria-controls")->value);
  s.key(Key::Enter);
  EXPECT(!s.query_by_test_id("trace-output"));
  EXPECT(find_attr(s.get_by_test_id("reactions"), "data-slot") && find_attr(s.get_by_test_id("reactions"), "data-slot")->value == Str("bubble-reactions"));
  EXPECT_EQ(s.errors, 0u);
}

struct ReviewOTPProps { Str value; u32 length; };
Node* ReviewOTP(const ReviewOTPProps& p) {
  return OTPInput({.default_value = p.value, .max_length = p.length},
      OTPInputGroup({}, repeat(p.length, [&](u32 i) { return OTPInputSlot({.index = i}); }))->test_id("slots"));
}

TEST(ui_fields_otp_overwrite_without_intervening_frames) {
  struct Example { Str initial, first, expected; };
  constexpr Example cases[] = {{"1234", "9", "9834"}, {"1234", "1", "1834"}, {"é12", "9", "982"}};
  for (const Example& e : cases) {
    Screen s;
    route(s);
    s.mount(ReviewOTP, {e.initial, e.initial == Str("é12") ? 3u : 4u});
    s.click(s.get_by_test_id("slots")->first);
    s.rt.input({.kind = platform::EventKind::Text, .text = e.first});
    s.rt.input({.kind = platform::EventKind::Text, .text = "8"});
    s.act();
    EXPECT_EQ(s.get_by_role(Role::Textbox)->text, e.expected);
  }
}

TEST(ui_fields_otp_grapheme_slot_replacement) {
  Screen s;
  route(s);
  s.mount(ReviewOTP, {"e\xCC\x81", 2});
  Element* first = s.get_by_test_id("slots")->first;
  EXPECT_EQ(testing::text_content(first).str(), "e\xCC\x81");
  EXPECT(!testing::text_content(first->next).len());
  s.click(first);
  send_text(s, '9');
  EXPECT_EQ(s.get_by_role(Role::Textbox)->text, "9");
}

TEST(ui_fields_otp_composition_replaces_only_on_commit) {
  Screen s;
  route(s);
  s.mount(ReviewOTP, {"123", 3});
  Element* first = s.get_by_test_id("slots")->first;
  Element* input = s.get_by_role(Role::Textbox);
  s.click(first);
  for (int attempt = 0; attempt < 2; attempt++) {
    s.rt.input({.kind = platform::EventKind::CompositionStart});
    s.rt.input({.kind = platform::EventKind::CompositionUpdate, .text = "9", .caret = 1});
    s.act();
    EXPECT_EQ(input->text, "123");
    EXPECT_EQ(input->text_field()->display.str(), "923");
    s.rt.input({.kind = platform::EventKind::CompositionEnd});
    s.act();
    EXPECT_EQ(input->text, "123");
    EXPECT_EQ(input->text_field()->edit.sel.end(), 1u);
  }
  send_text(s, '9');
  EXPECT_EQ(input->text, "923");
}

TEST(ui_fields_otp_inactive_window_stops_caret) {
  Screen s;
  route(s);
  s.mount(ReviewOTP, {"", 3});
  s.tab();
  Element* first = s.get_by_test_id("slots")->first;
  REQUIRE(first && first->first);
  s.rt.input({.kind = platform::EventKind::FocusOut});
  s.act();
  EXPECT(s.doc.focus == s.get_by_role(Role::Textbox));
  EXPECT(!first->first);
  EXPECT(!s.rt.pending());
  EXPECT_EQ(s.rt.wake_at(), 0u);
  s.rt.input({.kind = platform::EventKind::FocusIn});
  s.act();
  EXPECT(first->first);
}

static u32 review_submits, review_clicks;
Node* TraceForm() {
  return el(Tag::Form, "flex flex-col", Input({.id = "text"}),
      TraceCollapsible({}, TraceCollapsibleTrigger({}, TraceTitle({}, "Details")),
                       TraceCollapsibleContent({}, "Output")),
      Button({.on_click = [] { review_clicks++; }}, "Submit")->attr("type", "submit"))
      ->on_submit([] { review_submits++; });
}
TEST(ui_fields_trace_in_form_does_not_submit) {
  Screen s;
  route(s);
  review_submits = review_clicks = 0;
  s.mount(TraceForm);
  s.focus(s.get_by_role(Role::Button, "Details"));
  s.key(Key::Space);
  EXPECT(s.get_by_text("Output"));
  EXPECT_EQ(review_submits, 0u);
  s.focus(s.get_by_role(Role::Textbox));
  s.key(Key::Enter);
  EXPECT_EQ(review_submits, 1u);
  EXPECT_EQ(review_clicks, 1u);
}

Node* LabelAcrossModal() {
  return div("", el(Tag::Form, "", Button({.on_click = [] { review_clicks++; }}, "Submit")
                  ->attr("id", "background")->attr("type", "submit"))->on_submit([] { review_submits++; }),
      overlay::Modal({}, div("fixed inset-0 bg-background",
                     Label({.for_id = "background"}, "Outside form"), Button({}, "Inside"))->role("dialog")));
}
TEST(ui_fields_label_does_not_activate_inert_control) {
  Screen s;
  route(s);
  review_submits = review_clicks = 0;
  s.mount(LabelAcrossModal);
  REQUIRE(s.doc.modal);
  s.click(s.get_by_text("Outside form"));
  EXPECT_EQ(review_submits, 0u);
  EXPECT_EQ(review_clicks, 0u);
}

static Node* TextareaMargin168() {
  return div("flex flex-col gap-3 bg-background p-3",
                Textarea({.placeholder = "Draft a note"})->aria("label", "Draft"),
                Textarea({.default_value = "Locked", .disabled = true})->aria("label", "Locked"),
                Textarea({.classes = "border-0 bg-[#345678] text-white", .invalid = true})->aria("label", "Custom"));
}

TEST(ui_fields_textarea_margin_168) {
  Color light_face{};
  for (int dark = 0; dark < 2; ++dark) {
    Screen s({.viewport = {320, 256}, .pixels = true});
    route(s);
    s.rt.theme.set_mode(ThemeMode::System);
    s.rt.set_system_theme({.dark = dark != 0});
    s.mount(TextareaMargin168);
    Element* draft = s.get_by_role(Role::Textbox, "Draft");
    Element* locked = s.get_by_role(Role::Textbox, "Locked");
    Element* custom = s.get_by_role(Role::Textbox, "Custom");
    REQUIRE(draft && locked && custom);
    Rect box = s.box(draft);
    i32 x = (i32)box.x0, y = (i32)((box.y0 + box.y1) / 2);
    Color face = s.pixel(x + 12, y), outside = s.pixel(x - 1, y);
    EXPECT(face == outside);
    EXPECT(s.pixel(x, y) == outside);
    Rect lb = s.box(locked);
    EXPECT(s.pixel((i32)lb.x1 - 4, (i32)((lb.y0 + lb.y1) / 2)) != outside);
    if (dark) EXPECT(face != light_face);
    else light_face = face;
    REQUIRE(text_field(&s.rt.text_input, draft));
    EXPECT(text_field(&s.rt.text_input, draft)->shows == FieldShows::Placeholder && testing::value(draft).empty());
    s.tab();
    EXPECT(s.doc.focus == draft && (draft->state & StateFocusVisible));
    EXPECT(s.pixel(x, y) != outside);
    s.type(draft, "one\ntwo");
    s.key(Key::Left, platform::ModShift);
    s.key(Key::Left, platform::ModShift);
    s.key(Key::Backspace);
    EXPECT(testing::value(draft) == "one\nt" && text_field(&s.rt.text_input, draft)->shows == FieldShows::Value);
    s.tab();
    EXPECT(s.doc.focus == custom);
    s.click(locked);
    EXPECT(s.doc.focus != locked && testing::value(locked) == "Locked");
    Rect cb = s.box(custom);
    EXPECT(s.pixel((i32)cb.x0 + 2, (i32)((cb.y0 + cb.y1) / 2)) == rgb(0x345678));
    EXPECT(custom->style->text.color == rgb(0xffffff));
  }
}

TEST(ui_fields_textarea_group_disabled_ink_168) {
  for (int dark = 0; dark < 2; ++dark) {
    Screen s({.viewport = {240, 260}, .pixels = true});
    route(s);
    s.rt.theme.set_mode(ThemeMode::System);
    s.rt.set_system_theme({.dark = dark != 0});
    s.mount(+[]() {
      return div("flex flex-col gap-2 p-2 bg-background",
                    InputGroup({}, InputGroupTextarea({.default_value = "Meeting notes"})),
                    InputGroup({}, InputGroupTextarea({.default_value = "Meeting notes", .disabled = true})),
                    InputGroup({}, InputGroupTextarea({.classes = "disabled:text-foreground disabled:bg-background",
                                                               .default_value = "Meeting notes", .disabled = true})));
    });
    auto fields = s.get_all_by_role(Role::Textbox);
    REQUIRE(fields.len == 3);
    int ink[3]{};
    for (u32 i = 0; i < fields.len; ++i) {
      Rect r = s.box(fields[i]);
      Color paper = s.pixel((i32)r.x1 - 4, (i32)r.y0 + 4);
      // Measure glyphs inside the child, excluding the group's border and any focus ring.
      for (i32 y = (i32)r.y0 + 3; y < (i32)r.y1 - 3; ++y)
        for (i32 x = (i32)r.x0 + 4; x < (i32)r.x1 - 4; ++x) {
          Color c = s.pixel(x, y);
          int dr = (int)c.r - paper.r, dg = (int)c.g - paper.g, db = (int)c.b - paper.b;
          ink[i] = max(ink[i], dr * dr + dg * dg + db * db);
        }
    }
    EXPECT(ink[1] > 0 && ink[1] < ink[0] * 3 / 4);
    EXPECT_EQ(ink[2], ink[0]);
  }
}

TEST(ui_fields_otp_input_unmount_in_on_change) {
  struct Props {
    Screen* screen;
    u32* after;
    bool operator==(const Props&) const = default;
  };
  auto Host = +[](const Props& p) -> Node* {
    StateHandle<bool> show = use_state(true);
    if (!show.get()) return div("", "Gone")->key("gone");
    Screen* sc = p.screen;
    u32* done = p.after;
    return div("p-4", OTPInput({.max_length = 4,
                              .pattern = OTPInputPattern::Digits,
                              .on_value_change =
                                  [sc, done, show](Str v) {
                                    show.set(false);
                                    sc->ui.render();
                                    // Reading v and a captured pointer after synchronous unmount catches both
                                    // dangling TextField::edit.value storage and UAF on hook storage.
                                    g_otp_value.clear();
                                    g_otp_value.append(v);
                                    (*done)++;
                                  }},
                             OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}))))
        ->key("shown");
  };
  {
    Screen s;
    route(s);
    g_otp_value.clear();
    u32 after = 0;
    s.mount(Host, Props{&s, &after});
    Element* input = s.get_by_role(Role::Textbox);
    REQUIRE(input);
    s.focus(input);
    send_text(s, '7');
    EXPECT(!s.query_by_role(Role::Textbox));
    EXPECT(s.query_by_text("Gone"));
    EXPECT_EQ(g_otp_value.str(), "7");
    EXPECT_EQ(after, 1u);
    EXPECT_EQ(s.errors, 0u);
  }

  // Controlled OTPInput updating or clearing its controlled value and re-rendering synchronously
  // inside on_change before reading v must still observe the input string passed to on_change.
  {
    auto ControlledHost = +[](const Props& p) -> Node* {
      StateHandle<String> code = use_state(String("12"));
      Screen* sc = p.screen;
      u32* done = p.after;
      return div("p-4", OTPInput({.value = code.get().str(),
                                     .max_length = 12,
                                     .pattern = OTPInputPattern::Digits,
                                     .on_value_change =
                                         [sc, done, code](Str v) {
                                           // First input grows past edit.value's initial 8-byte buffer (realloc/free);
                                           // second input clears the controlled value.
                                           code.set(*done == 0 ? String("9876543210") : String());
                                           sc->ui.render();
                                           g_otp_value.clear();
                                           g_otp_value.append(v);
                                           (*done)++;
                                         }},
                                    OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}), OTPInputSlot({.index = 2}))));
    };
    Screen s;
    route(s);
    g_otp_value.clear();
    u32 after = 0;
    s.mount(ControlledHost, Props{&s, &after});
    Element* input = s.get_by_role(Role::Textbox);
    REQUIRE(input);
    s.tab();
    send_text(s, '7');
    EXPECT_EQ(g_otp_value.str(), "127");
    EXPECT_EQ(input->text, "9876543210");
    EXPECT_EQ(after, 1u);
    send_text(s, '5');
    EXPECT_EQ(g_otp_value.str(), "98765432105");
    EXPECT_EQ(input->text, "");
    EXPECT_EQ(after, 2u);
    EXPECT_EQ(s.errors, 0u);
  }
}

TEST(ui_fields_otp_input_slot_click_unmount_in_focus_in) {
  struct Props {
    Screen* screen;
    u32* focused;
    bool operator==(const Props&) const = default;
  };
  auto Host = +[](const Props& p) -> Node* {
    StateHandle<bool> show = use_state(true);
    if (!show.get()) return div("", "Gone")->key("gone");
    Screen* sc = p.screen;
    u32* focused = p.focused;
    return div("p-4", OTPInput({.default_value = "12", .max_length = 4, .pattern = OTPInputPattern::Digits},
                             OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}))->test_id("slots")))
        ->on(EventType::FocusIn,
             [sc, focused, show](Event&) {
               (*focused)++;
               show.set(false);
               sc->ui.render();
             })
        ->key("shown");
  };
  Screen s;
  route(s);
  u32 focused = 0;
  s.mount(Host, Props{&s, &focused});
  Element* slot = s.get_by_test_id("slots")->first;
  REQUIRE(slot);
  s.click(slot);
  EXPECT(!s.query_by_role(Role::Textbox));
  EXPECT(s.query_by_text("Gone"));
  EXPECT_EQ(focused, 1u);
  EXPECT_EQ(s.errors, 0u);
}

TEST(ui_fields_input_group_custom_control_has_no_inner_border) {
  Screen s;
  route(s);
  s.mount(+[]() -> Node* {
    return div("w-96 p-4 flex flex-col gap-3",
                  InputGroup({},
                             Textarea({.placeholder = "Custom notes"})->data("slot", "input-group-control")->test_id("ta"),
                             InputGroupAddon({.align = InputGroupAlign::BlockEnd}, InputGroupText({}, "Notes"))),
                  InputGroup({},
                             Input({.placeholder = "Bad custom", .invalid = true})
                                 ->data("slot", "input-group-control")
                                 ->test_id("bad")));
  });
  Element* ta = s.get_by_test_id("ta");
  Element* bad = s.get_by_test_id("bad");
  REQUIRE(ta && bad);
  auto expect_borderless = [&](Element* el) {
    for (u32 i = 0; i < 4; ++i) EXPECT_EQ(el->style->layout.border[i], 0.f);
    EXPECT(!field_shadow(el, ShadowFromRing));
  };
  expect_borderless(ta);
  s.hover(ta);
  expect_borderless(ta);
  s.click(ta);
  expect_borderless(ta);
  expect_borderless(bad);
  s.hover(bad);
  expect_borderless(bad);
  s.click(bad);
  expect_borderless(bad);
  EXPECT_EQ(s.errors, 0u);
}

TEST(ui_fields_vertical_and_responsive_keep_intrinsic_control_widths) {
  struct HostProps { bool wide; };
  for (u32 wi = 0; wi < 2; ++wi) {
    Screen s;
    route(s);
    s.mount(
        +[](const HostProps& p) -> Node* {
          return div(
              p.wide ? Str("w-[600px] p-4") : Str("w-[360px] p-4"),
              FieldGroup({},
                  Field({}, Label({.for_id = "vf-cb"}, "Grid"), Checkbox({.id = "vf-cb"})),
                  Field({}, Label({.for_id = "vf-sw"}, "Snap"), Switch({.id = "vf-sw"})),
                  Field({.orientation = FieldOrientation::Responsive}, Label({.for_id = "rf-cb"}, "Labels"),
                        Checkbox({.id = "rf-cb"})),
                  Field({.orientation = FieldOrientation::Responsive}, Label({.for_id = "rf-sw"}, "Auto"),
                        Switch({.id = "rf-sw"}))));
        },
        HostProps{wi != 0});
    EXPECT_NEAR(s.box(s.get_by_label_text("Grid")).w(), 16.f, 0.5f);
    EXPECT_NEAR(s.box(s.get_by_label_text("Snap")).w(), 36.f, 0.5f);
    EXPECT_NEAR(s.box(s.get_by_label_text("Labels")).w(), 16.f, 0.5f);
    EXPECT_NEAR(s.box(s.get_by_label_text("Auto")).w(), 36.f, 0.5f);
    EXPECT_EQ(s.errors, 0u);
  }
}

}  // namespace iw::ui::test_fields
