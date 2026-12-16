// Text input (ui/text_input.h) on the real frame pipeline: the gallery's inputs through the platform
// event path, typing, grapheme deletion, word moves, mouse selection, clipboard, input methods, undo,
// passwords, maxlength, readonly, scrolling, text areas, controlled inputs, forms, and benchmarks.
#include "test.h"
#include "ui/components/components.h"
#include "ui/testing.h"
#include "../apps/gallery/gallery_app.h"

#include <stdio.h>

namespace iw::ui::test_text_input {

using platform::EventKind;
using platform::Key;
using platform::MouseButton;
using testing::Role;
using testing::Screen;

#if IW_OS_MACOS
constexpr u8 kCmd = platform::ModSuper;  // shortcuts
constexpr u8 kWord = platform::ModAlt;   // word moves
#else
constexpr u8 kCmd = platform::ModCtrl;
constexpr u8 kWord = platform::ModCtrl;
#endif

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

static Element* find_id(Element* el, Str id) {
  if (const Attr* a = find_attr(el, "id"); a && a->value == id) return el;
  for (Element* c = el->first; c; c = c->next)
    if (Element* f = find_id(c, id)) return f;
  return nullptr;
}

static V2 center_of(Rect r) { return {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f}; }

// A platform event into the runtime as AppWindow::on_event hands it over, then the frames it asks for.
static EventResult send(Screen& s, platform::Event e) {
  e.time = s.clock;
  EventResult r = s.rt.input(e);
  s.act();
  return r;
}

// Text typed into the focused element as a keyboard delivers it (no click first).
static void typed(Screen& s, Str text) {
  for (usize i = 0; i < text.len();) {
    u32 cp;
    i += utf8_decode(text.ptr + i, text.len() - i, &cp);
    send(s, {.kind = EventKind::Text, .codepoint = cp});
  }
}

static void press(Screen& s, Key k, u8 mods = 0) { s.key(k, mods); }

static TextField* field(Screen& s, Element* el) { return text_field(&s.rt.text_input, el); }
static Str value(Element* el) { return el->text; }
static u32 sel_start(Screen& s, Element* el) { return field(s, el)->edit.sel.start(); }
static u32 sel_end(Screen& s, Element* el) { return field(s, el)->edit.sel.end(); }

// The window point of a caret position (its line's middle), for clicks.
static V2 point_at(Screen& s, Element* el, u32 index) {
  TextField* f = field(s, el);
  TextSelection saved = f->edit.sel;
  text_field_select(&s.rt.text_input, el, index, index);
  Rect c = text_field_caret_rect(&s.rt.text_input, el);
  text_field_select(&s.rt.text_input, el, saved.anchor.index, saved.focus.index);
  s.act();
  return {c.x0, (c.y0 + c.y1) * 0.5f};
}

static void mouse(Screen& s, EventKind k, V2 p, u8 clicks = 1, u8 mods = 0) {
  send(s, {.kind = k, .mods = mods, .button = MouseButton::Left, .clicks = k == EventKind::MouseDown ? clicks : (u8)0, .pos = p});
}

static void click_at(Screen& s, V2 p, u8 clicks = 1, u8 mods = 0) {
  send(s, {.kind = EventKind::MouseMove, .mods = mods, .pos = p});
  mouse(s, EventKind::MouseDown, p, clicks, mods);
  mouse(s, EventKind::MouseUp, p, clicks, mods);
}

static bool has_focus_border(const Element* el) {
  const Style* st = computed_style(el);
  return st->layout.border[0] > 0 && st->border_color[0].a > 0;
}

// ---------------------------------------------------------------------------------------------
// The gallery's inputs on the platform event path (window coordinates in logical px at 1.5x)

Router* g_gallery_router = nullptr;  // over the gallery's routes; outlives the Screen
Node* GalleryPage() { return gallery::Gallery(gallery::GalleryProps{.router = g_gallery_router, .stats = false}); }

TEST(text_input_gallery_inputs_focus_type_and_blink_through_platform_events) {
  Router router(gallery::routes::kTable, {.initial = "/card"});
  g_gallery_router = &router;
  Screen s({.viewport = {1280, 820}, .scale = 1.5f});
  route(s);
  s.mount(GalleryPage);
  s.rt.theme.set_root_classes(gallery::kRootLight);
  s.act();
  Element* page = s.get_by_test_id("page");
  REQUIRE(page);
  V2 mid = center_of(s.box(page));
  const char* const ids[] = {"email", "password", "input-required", "gallery-email", "gallery-invalid"};
  for (const char* id : ids) {
    bool below_fold = cstr(id) == "input-required";
    if (below_fold || cstr(id) == "gallery-email") {
      router.navigate(below_fold ? Str("/input") : Str("/form"));
      s.act();
    }
    Element* input = find_id(s.doc.root, cstr(id));
    REQUIRE(input);
    f32 scroll_before = page->scroll().y;
    if (below_fold) REQUIRE(s.box(input).y0 >= s.box(page).y1);
    // Wheel notches over the page until the input is in view, as a user scrolls to it.
    for (u32 i = 0; i < 60 && s.box(input).y1 > 800; i++)
      send(s, {.kind = EventKind::Wheel, .pos = mid, .wheel = {0, -1}});
    for (u32 i = 0; i < 60 && s.box(input).y0 < 60; i++) send(s, {.kind = EventKind::Wheel, .pos = mid, .wheel = {0, 1}});
    Rect b = s.box(input);
    REQUIRE(b.y0 >= 60 && b.y1 <= 800);
    if (below_fold) REQUIRE(page->scroll().y > scroll_before);
    V2 c = center_of(b);
    EventResult off = send(s, {.kind = EventKind::MouseMove, .pos = {c.x, b.y0 - 30}});
    EXPECTF(off.cursor == platform::Cursor::Arrow, "%s: cursor %d above the input", id, (int)off.cursor);
    EventResult over = send(s, {.kind = EventKind::MouseMove, .pos = c});
    EXPECTF(over.cursor == platform::Cursor::IBeam && s.rt.cursor == platform::Cursor::IBeam, "%s: cursor %d over the input",
            id, (int)over.cursor);
    bool invalid = cstr(id) == Str("gallery-invalid");
    mouse(s, EventKind::MouseDown, c);
    mouse(s, EventKind::MouseUp, c);
    send(s, {.kind = EventKind::MouseMove, .pos = {c.x, b.y0 - 30}});
    EXPECTF(s.doc.focus == input, "%s: not focused by the click", id);
    EXPECTF((input->state & StateFocusVisible) && has_focus_border(input), "%s: no focus border", id);
    EXPECTF(text_field_caret_visible(&s.rt.text_input, input), "%s: no caret", id);
    EXPECTF(s.ime_enabled == (cstr(id) != Str("password")), "%s: input methods %d", id, (int)s.ime_enabled);
    // Typing goes into the input; the caret blinks off and on again.
    typed(s, "ab");
    EXPECTF(value(input) == Str("ab"), "%s: typed '%.*s'", id, (int)input->text.len(), input->text.ptr);
    s.advance(600);
    EXPECTF(!text_field_caret_visible(&s.rt.text_input, input), "%s: the caret did not blink off", id);
    s.advance(600);
    EXPECTF(text_field_caret_visible(&s.rt.text_input, input), "%s: the caret did not blink on", id);
    // The window loses activation and gets it back: the focus border and the caret hide, then show again.
    send(s, {.kind = EventKind::FocusOut});
    EXPECTF(!(input->state & StateFocus) && !(input->state & StateFocusVisible) &&
                (invalid || !has_focus_border(input)),
            "%s: focus border while the window is inactive", id);
    EXPECTF(!text_field_caret_visible(&s.rt.text_input, input), "%s: caret while the window is inactive", id);
    send(s, {.kind = EventKind::FocusIn});
    EXPECTF((input->state & StateFocusVisible) && has_focus_border(input), "%s: no focus border after reactivation",
            id);
    EXPECTF(text_field_caret_visible(&s.rt.text_input, input), "%s: no caret after reactivation", id);
  }
  // The disabled input: pointer-events none (the arrow of what is under it), no focus.
  Element* disabled = find_id(s.doc.root, "gallery-disabled");
  REQUIRE(disabled);
  V2 c = center_of(s.box(disabled));
  EventResult over = send(s, {.kind = EventKind::MouseMove, .pos = c});
  EXPECT(over.cursor == platform::Cursor::Arrow);
  mouse(s, EventKind::MouseDown, c);
  mouse(s, EventKind::MouseUp, c);
  EXPECT(s.doc.focus != disabled);
  EXPECT(!s.ime_enabled);  // no text control has focus: input methods are off
}

// ---------------------------------------------------------------------------------------------
// Fields

static u32 g_inputs = 0, g_changes = 0;
static String g_last_input;

constexpr Str kField = "block h-9 w-64 border px-3 py-1 text-sm";

Node* Fields() {
  auto on_input = [](Event& e) {
    g_inputs++;
    g_last_input.clear();
    g_last_input.append(e.text);
  };
  return div("flex flex-col gap-2 p-4",
                el(Tag::Input, kField)->attr("id", "name")->placeholder("Name")->on_input(on_input)->on_change([] { g_changes++; }),
                el(Tag::Input, kField)->attr("id", "pw")->attr("type", "password"),
                el(Tag::TextArea, "block h-24 w-64 border px-3 py-2 text-sm")->attr("id", "notes"),
                el(Tag::TextArea, "block w-64 border px-3 py-2 text-sm field-sizing-content")->attr("id", "grow"),
                el(Tag::Input, kField)->attr("id", "ro")->read_only()->default_value("read only text"),
                el(Tag::Input, kField)->attr("id", "max")->attr("maxlength", "5"),
                el(Tag::Input, kField)->attr("id", "num")->attr("type", "number")->attr("min", "0")->attr("max", "3"),
                el(Tag::Input, kField)->attr("id", "search")->attr("type", "search"));
}

struct FieldsScreen {
  Screen s;
  FieldsScreen() {
    route(s);
    g_inputs = g_changes = 0;
    g_last_input.clear();
    s.mount(Fields);
  }
  Element* get(Str id) { return find_id(s.doc.root, id); }
};

TEST(text_input_typing_placeholder_input_events_and_caret) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* name = t.get("name");
  REQUIRE(name);
  EXPECT((name->state & StatePlaceholderShown) != 0);
  EXPECT(field(s, name)->shows == FieldShows::Placeholder);
  s.type(name, "Hello");
  EXPECT_EQ(value(name), "Hello");
  EXPECT_EQ(g_inputs, 5u);
  EXPECT_EQ(g_last_input.str(), "Hello");
  EXPECT(!(name->state & StatePlaceholderShown));
  EXPECT(field(s, name)->shows == FieldShows::Value);
  EXPECT_EQ(sel_start(s, name), 5u);
  // The caret sits after the text, inside the content box, and blinks.
  Rect c = text_field_caret_rect(&s.rt.text_input, name);
  Rect box = s.box(name);
  EXPECT(c.x0 > box.x0 + 12 && c.x0 < box.x1 && c.y0 >= box.y0 && c.y1 <= box.y1);
  EXPECT(text_field_caret_visible(&s.rt.text_input, name));
  // Arrows move by cluster; typing inserts at the caret.
  press(s, Key::Left);
  press(s, Key::Left);
  typed(s, "XY");
  EXPECT_EQ(value(name), "HelXYlo");
  // Home and End.
  press(s, Key::Home);
  typed(s, "<");
  press(s, Key::End);
  typed(s, ">");
  EXPECT_EQ(value(name), "<HelXYlo>");
  // Change fires when the value is committed: the focus leaves.
  EXPECT_EQ(g_changes, 0u);
  s.blur();
  EXPECT_EQ(g_changes, 1u);
  EXPECT(!text_field_caret_visible(&s.rt.text_input, name));
}

TEST(text_input_grapheme_deletion) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* name = t.get("name");
  // A family (ZWJ sequence), a flag (regional indicator pair), e with a combining acute, thumbs up
  // with a skin tone. Backspace takes the emoji sequences and the flag whole, and the accent alone
  // before its e, like the platforms (text::backspace_prev).
  Str family = "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7";
  String text;
  text.append("a");
  text.append(family);
  text.append("\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7");  // flag of France
  text.append("e\xCC\x81");
  text.append("\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD");
  s.type(name, text.str());
  EXPECT_EQ(value(name), text.str());
  press(s, Key::Backspace);
  EXPECT_EQ(value(name), sub(text.str(), 0, text.len() - 8));
  press(s, Key::Backspace);
  EXPECT_EQ(value(name), sub(text.str(), 0, text.len() - 10));  // the acute went, the e stays
  press(s, Key::Backspace);
  press(s, Key::Backspace);
  String rest;
  rest.append("a");
  rest.append(family);
  EXPECT_EQ(value(name), rest.str());
  // Devanagari KSSA (KA, VIRAMA, SSA): Backspace takes SSA, then the virama without its KA; Delete
  // takes a whole cluster (KA with its virama).
  Element* notes = t.get("notes");
  s.type(notes, "\xE0\xA4\x95\xE0\xA5\x8D\xE0\xA4\xB7");
  press(s, Key::Backspace);
  EXPECT_EQ(value(notes), "\xE0\xA4\x95\xE0\xA5\x8D");
  press(s, Key::Backspace);
  EXPECT_EQ(value(notes), "\xE0\xA4\x95");
  typed(s, "\xE0\xA5\x8D");
  press(s, Key::Home);
  press(s, Key::Delete);
  EXPECT_EQ(value(notes), "");
  s.type(name, "");
  // Left crosses the family as one cluster; Delete removes it whole.
  press(s, Key::Left);
  EXPECT_EQ(sel_start(s, name), 1u);
  press(s, Key::Delete);
  EXPECT_EQ(value(name), "a");
  // Backspace runs coalesce into one undo step that restores them all.
  press(s, Key::Backspace);
  EXPECT_EQ(value(name), "");
  press(s, Key::Z, kCmd);
  EXPECT_EQ(value(name), "a");
  press(s, Key::Z, kCmd);
  EXPECT_EQ(value(name), rest.str());
}

TEST(text_input_word_moves_and_deletes) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* name = t.get("name");
  s.type(name, "one two, three");
  press(s, Key::Left, kWord);
  EXPECT_EQ(sel_start(s, name), 9u);  // the start of "three"
  press(s, Key::Left, kWord);
  EXPECT_EQ(sel_start(s, name), 7u);  // the comma is a group of its own
  press(s, Key::Left, kWord);
  EXPECT_EQ(sel_start(s, name), 4u);
  press(s, Key::Right, kWord);
#if IW_OS_WINDOWS
  EXPECT_EQ(sel_start(s, name), 7u);  // Windows stops before the next group
#else
  EXPECT_EQ(sel_start(s, name), 7u);  // after "two"
#endif
  // Shift extends by words.
  press(s, Key::Home);
  press(s, Key::Right, kWord | platform::ModShift);
  EXPECT_EQ(sel_start(s, name), 0u);
#if IW_OS_WINDOWS
  EXPECT_EQ(sel_end(s, name), 4u);
#else
  EXPECT_EQ(sel_end(s, name), 3u);
#endif
  // Word deletes: backward from the end takes "three".
  press(s, Key::End);
  press(s, Key::Backspace, kWord);
  EXPECT_EQ(value(name), "one two, ");
  press(s, Key::Backspace, kWord);
  EXPECT_EQ(value(name), "one two");
  press(s, Key::Home);
  press(s, Key::Delete, kWord);
#if IW_OS_WINDOWS
  EXPECT_EQ(value(name), "two");
#else
  EXPECT_EQ(value(name), " two");
#endif
}

TEST(bidi_review_dispatched_arrows) {
  Screen s;
  route(s);
  s.mount([]() {
    return div("", el(Tag::Input, kField)->attr("id", "rtl")->attr("dir", "rtl"),
                  el(Tag::Input, kField)->attr("id", "mixed"));
  });
  Element* rtl = find_id(s.doc.root, "rtl");
  REQUIRE(rtl);
  s.type(rtl, "\xD7\x90\xD7\x91\xD7\x92");
  text_field_select(&s.rt.text_input, rtl, 0, 0);
  press(s, Key::Left);
  EXPECT_EQ(sel_start(s, rtl), 2u);
  press(s, Key::Left, platform::ModShift);
  EXPECT_EQ(field(s, rtl)->edit.sel.anchor.index, 2u);
  EXPECT_EQ(field(s, rtl)->edit.sel.focus.index, 4u);
  press(s, Key::Right);
  EXPECT_EQ(sel_start(s, rtl), 2u);
  EXPECT_EQ(sel_end(s, rtl), 2u);

  Element* mixed = find_id(s.doc.root, "mixed");
  REQUIRE(mixed);
  s.type(mixed, "abc \xD7\x90\xD7\x91\xD7\x92 def");
  text_field_select(&s.rt.text_input, mixed, 3, 3);
  press(s, Key::Right, platform::ModShift);
  const TextSelection& sel = field(s, mixed)->edit.sel;
  EXPECT_EQ(sel.anchor.index, 3u);
  EXPECT_EQ(sel.focus.index, 4u);
  EXPECT(sel.focus.upstream);
  press(s, Key::Right);
  EXPECT_EQ(sel.focus.index, 4u);
  EXPECT(sel.focus.upstream);
  press(s, Key::Right);
  EXPECT_EQ(sel.focus.index, 8u);
}

TEST(bidi_r2_crlf_arrows) {
  Screen s;
  route(s);
  s.mount([]() { return el(Tag::TextArea, kField)->attr("id", "area")->default_value("a\r\nb"); });
  Element* area = find_id(s.doc.root, "area");
  REQUIRE(area);
  s.focus(area);
  for (u32 shift = 0; shift < 2; ++shift) {
    text_field_select(&s.rt.text_input, area, 1, 1);
    press(s, Key::Right, shift ? platform::ModShift : 0);
    auto& sel = field(s, area)->edit.sel;
    EXPECT_EQ(sel.focus.index, 3u);
    EXPECT_EQ(sel.anchor.index, shift ? 1u : 3u);
    press(s, Key::Left);
    EXPECT_EQ(sel.focus.index, 1u);
  }
}

TEST(text_input_mouse_selection) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* name = t.get("name");
  s.type(name, "alpha beta gamma");
  // A click places the caret at the nearest boundary.
  click_at(s, point_at(s, name, 3));
  EXPECT(sel_start(s, name) == 3 && sel_end(s, name) == 3);
  // Shift+click extends from there.
  click_at(s, point_at(s, name, 8), 1, platform::ModShift);
  EXPECT(sel_start(s, name) == 3 && sel_end(s, name) == 8);
  // A drag selects from the press to the pointer, with the pointer captured.
  V2 a = point_at(s, name, 1), b = point_at(s, name, 12);
  send(s, {.kind = EventKind::MouseMove, .pos = a});
  mouse(s, EventKind::MouseDown, a);
  send(s, {.kind = EventKind::MouseMove, .pos = b});
  EXPECT(sel_start(s, name) == 1 && sel_end(s, name) == 12);
  send(s, {.kind = EventKind::MouseMove, .pos = {b.x, b.y + 200}});  // far below: x still counts
  EXPECT(sel_end(s, name) == 12);
  mouse(s, EventKind::MouseUp, {b.x, b.y + 200});
  EXPECT(!field(s, name)->edit.sel.backward());
  // Double click: the word (on Windows with its trailing space); triple click: everything.
  V2 w = point_at(s, name, 8);
  click_at(s, w, 1);
  click_at(s, w, 2);
  EXPECT_EQ(sel_start(s, name), 6u);
#if IW_OS_WINDOWS
  EXPECT_EQ(sel_end(s, name), 11u);
#else
  EXPECT_EQ(sel_end(s, name), 10u);
#endif
  click_at(s, w, 3);
  EXPECT(sel_start(s, name) == 0 && sel_end(s, name) == 16);
  // A double click drag extends by words.
  V2 g = point_at(s, name, 1);
  send(s, {.kind = EventKind::MouseMove, .pos = w});
  mouse(s, EventKind::MouseDown, w, 2);
  send(s, {.kind = EventKind::MouseMove, .pos = g});
  mouse(s, EventKind::MouseUp, g);
  EXPECT_EQ(sel_start(s, name), 0u);
  EXPECT(sel_end(s, name) >= 10u);
  // Select all, then typing replaces the selection.
  press(s, Key::A, kCmd);
  EXPECT(sel_start(s, name) == 0 && sel_end(s, name) == 16);
  typed(s, "z");
  EXPECT_EQ(value(name), "z");
}

// A finger selecting in a field, then the mouse takes over with a right click: the finger's
// selection drag ends, so the mouse's hover does not extend it.
TEST(text_input_touch_selection_ends_on_mouse_takeover) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* name = t.get("name");
  s.type(name, "alpha beta gamma");
  V2 a = point_at(s, name, 1), b = point_at(s, name, 6);
  s.touch_down(1, a);
  s.touch_move(1, b);
  EXPECT(sel_start(s, name) == 1 && sel_end(s, name) == 6);
  V2 r = point_at(s, name, 8);
  send(s, {.kind = EventKind::MouseMove, .pos = r});
  send(s, {.kind = EventKind::MouseDown, .button = MouseButton::Right, .clicks = 1, .pos = r});
  send(s, {.kind = EventKind::MouseUp, .button = MouseButton::Right, .pos = r});
  u32 from = sel_start(s, name), to = sel_end(s, name);
  send(s, {.kind = EventKind::MouseMove, .pos = point_at(s, name, 14)});
  EXPECT_EQ(sel_start(s, name), from);
  EXPECT_EQ(sel_end(s, name), to);
  s.touch_up(1, b);
  EXPECT_EQ(sel_start(s, name), from);
  EXPECT_EQ(sel_end(s, name), to);
}

TEST(text_input_clipboard_round_trips) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* name = t.get("name");
  s.type(name, "copy me");
  press(s, Key::A, kCmd);
  press(s, Key::C, kCmd);
  EXPECT_EQ(s.clipboard.str(), "copy me");
  press(s, Key::End);
  press(s, Key::V, kCmd);
  EXPECT_EQ(value(name), "copy mecopy me");
  // Cut takes the selection out; undo puts it back.
  press(s, Key::Home);
  press(s, Key::Right, platform::ModShift | kWord);
  press(s, Key::X, kCmd);
  EXPECT(starts_with(s.clipboard.str(), "copy"));
  EXPECT(!starts_with(value(name), "copy"));
  press(s, Key::Z, kCmd);
  EXPECT_EQ(value(name), "copy mecopy me");
  // Pasting into an input drops line breaks; a text area keeps them as line feeds.
  s.clipboard.clear();
  s.clipboard.append("a\r\nb\rc\nd");
  press(s, Key::A, kCmd);
  press(s, Key::V, kCmd);
  EXPECT_EQ(value(name), "abcd");
  Element* notes = t.get("notes");
  s.type(notes, "");
  press(s, Key::V, kCmd);
  EXPECT_EQ(value(notes), "a\nb\nc\nd");
  // Passwords are never copied or cut.
  Element* pw = t.get("pw");
  s.type(pw, "secret");
  s.clipboard.clear();
  press(s, Key::A, kCmd);
  press(s, Key::C, kCmd);
  press(s, Key::X, kCmd);
  EXPECT_EQ(s.clipboard.str(), "");
  EXPECT_EQ(value(pw), "secret");
}

TEST(text_input_input_method_composition) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* name = t.get("name");
  s.type(name, "ab");
  press(s, Key::Left);
  EXPECT(s.ime_enabled);
  Rect caret = text_field_caret_rect(&s.rt.text_input, name);
  EXPECT(s.ime_rect.x0 == caret.x0 && s.ime_rect.y0 == caret.y0);
  // A Japanese conversion: typed kana, then two clauses with the first one the target.
  send(s, {.kind = EventKind::CompositionStart});
  const platform::ImeSegment typing[] = {{0, 6, platform::ImeStyle::Input}};
  send(s, {.kind = EventKind::CompositionUpdate, .text = "\xE3\x81\x8B\xE3\x81\xAA", .caret = 6, .segments = {typing, 1}});
  TextField* f = field(s, name);
  EXPECT(f->ime.active && f->shows == FieldShows::Preedit);
  EXPECT_EQ(value(name), "ab");  // not part of the value yet
  TextFieldState st = text_field_state(&s.rt.text_input, name);
  EXPECT(st.composing && st.composition_at == 1 && st.composition == Str("\xE3\x81\x8B\xE3\x81\xAA"));
  EXPECT(s.ime_rect.x0 > caret.x0);  // the candidate window follows the preedit's caret
  const platform::ImeSegment clauses[] = {{0, 3, platform::ImeStyle::Target}, {3, 6, platform::ImeStyle::Converted}};
  send(s, {.kind = EventKind::CompositionUpdate, .text = "\xE4\xBB\xAE\xE5\x90\x8D", .caret = 3, .segments = {clauses, 2}});
  EXPECT_EQ(f->ime.clauses.len, 2u);
  // Commit: the composition ends, the text arrives as typed text at its place.
  send(s, {.kind = EventKind::CompositionEnd});
  typed(s, "\xE4\xBB\xAE\xE5\x90\x8D");
  EXPECT_EQ(value(name), "a\xE4\xBB\xAE\xE5\x90\x8D" "b");
  EXPECT(!f->ime.active && f->shows == FieldShows::Value);
  EXPECT_EQ(sel_start(s, name), 7u);
  // A cancelled composition leaves the value alone.
  send(s, {.kind = EventKind::CompositionStart});
  send(s, {.kind = EventKind::CompositionUpdate, .text = "x", .caret = 1});
  send(s, {.kind = EventKind::CompositionEnd});
  EXPECT_EQ(value(name), "a\xE4\xBB\xAE\xE5\x90\x8D" "b");
  // A press elsewhere commits a composition in progress and tells the input method to drop its own.
  send(s, {.kind = EventKind::CompositionStart});
  send(s, {.kind = EventKind::CompositionUpdate, .text = "zz", .caret = 2});
  u32 finishes = s.ime_finishes;
  Element* notes = t.get("notes");
  s.click(notes);
  EXPECT_EQ(value(name), "a\xE4\xBB\xAE\xE5\x90\x8Dzz" "b");
  EXPECT_EQ(s.ime_finishes, finishes + 1);
  // Passwords and read-only fields turn input methods off.
  s.click(t.get("pw"));
  EXPECT(!s.ime_enabled);
  s.click(t.get("ro"));
  EXPECT(!s.ime_enabled);
  s.click(name);
  EXPECT(s.ime_enabled);
}

TEST(text_input_first_press_hits_visible_text_before_reveal) {
  Screen s;
  route(s);
  s.mount([]() {
    return div("flex flex-col",
                  el(Tag::Input, "w-12 h-8")->attr("id", "plain")->default_value("abcdefghijklmnopqrstuvwxyz"),
                  el(Tag::Input, "w-12 h-8")->attr("id", "handler")->default_value("abcdefghijklmnopqrstuvwxyz")
                      ->on_pointer_down([u = &current_ui()](Event& e) { u->focus(e.current); }),
                  el(Tag::Input, "w-12 h-8")->attr("id", "prevent")->default_value("abcdefghijklmnopqrstuvwxyz")
                      ->on_pointer_down([u = &current_ui()](Event& e) { u->focus(e.current); e.prevent_default(); }));
  });
  const char* const ids[] = {"plain", "handler"};
  for (auto id : ids) {
    Element* el = find_id(s.doc.root, cstr(id));
    Rect b = element_box(el, &s.doc).border;
    click_at(s, {b.x0 + 1, (b.y0 + b.y1) * 0.5f});
    typed(s, "!");
    EXPECT_EQ(el->text, "!abcdefghijklmnopqrstuvwxyz");
  }
  Element* retained = find_id(s.doc.root, "prevent");
  Rect b = element_box(retained, &s.doc).border;
  u64 frame = s.doc.frame;
  EventResult r = s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1,
                              .pos = {b.x0 + 1, (b.y0 + b.y1) * 0.5f}});
  REQUIRE(r.prevented && s.doc.focus == retained);
  EXPECT_EQ(sel_start(s, retained), 26u);
  EXPECT(s.ime_rect == text_field_caret_rect(&s.rt.text_input, retained));
  EXPECT(s.ime_rect.x0 >= b.x0 && s.ime_rect.x1 <= b.x1 && s.ime_rect.y1 > s.ime_rect.y0);
  EXPECT_EQ(s.doc.frame, frame);
}

TEST(text_input_composition_observer_removes_committed_field) {
  static StateHandle<bool> shown;
  Screen s;
  route(s);
  s.mount([]() {
    shown = use_state(true);
    return div("", el(Tag::Input, kField)->attr("id", "base"),
                  shown.get() ? el(Tag::Input, kField)->attr("id", "old") : nullptr);
  });
  Element* old = find_id(s.rt.doc.root, "old");
  s.click(old);
  send(s, {.kind = EventKind::CompositionStart});
  send(s, {.kind = EventKind::CompositionUpdate, .text = "abc", .caret = 3});
  s.rt.text_input.changed = [&s](Element* el) {
    if (!shown.get()) return;
    EXPECT_EQ(el->text, "abc");
    shown.set(false);
    s.rt.ui.render();
  };
  s.rt.ui.focus(find_id(s.rt.doc.root, "base"));
  EXPECT(!find_id(s.rt.doc.root, "old"));
  s.rt.text_input.changed = {};
}

// ---------------------------------------------------------------------------------------------
// Input methods for custom editable elements (use_ime)

static String g_ime_log;           // what the callbacks and handlers saw, in order: "what" then its text, "|"
static Ime g_ime;                  // the latest render's
static Composition g_ime_comp;     // the preedit as on_composition_change copied it
static u32 g_ime_caret_calls = 0;  // caret_rect pulls
static f32 g_ime_caret_x = 40;
static bool g_ime_prevent_press = false, g_ime_null_commit = false, g_ime_commit_on_blur = false;
static Screen* g_ime_unmounting = nullptr;  // on_composition_commit unmounts its root
static StateHandle<bool> g_ime_shown, g_ime_disabled, g_ime_host_shown;

static void ime_log(Str what, Str text = {}) {
  g_ime_log.append(what);
  g_ime_log.append(text);
  g_ime_log.append('|');
}

// A focusable div without use_ime, the entry with it (its caret g_ime_caret_x px in, 10 down), and
// a pad that cannot take the focus.
Node* ImeSeamEntry() {
  g_ime_shown = use_state(true);
  g_ime_disabled = use_state(false);
  Ref<Element*> box = use_ref<Element*>(nullptr);
  ImeOptions o{
      .disabled = g_ime_disabled.get(),
      .caret_rect =
          [] {
            g_ime_caret_calls++;
            return Rect{g_ime_caret_x, 10, g_ime_caret_x, 26};
          },
      .on_composition_start = [] { ime_log("start"); },
      .on_composition_change =
          [](const Preedit& p) {
            composition_update(&g_ime_comp, p);
            ime_log("change:", p.text);
          },
      .on_composition_cancel = [] { ime_log("cancel"); },
  };
  if (!g_ime_null_commit) {
    o.on_composition_commit = [](Str t) {
      ime_log("commit:", t);
      if (g_ime_unmounting) g_ime_unmounting->ui.unmount();
    };
  }
  g_ime = use_ime(box, o);
  return div("flex flex-col",
                div("w-64 h-8")->attr("id", "plain")->tab_index(0)->on_focus([] { ime_log("focus"); })
                    ->on_text([](Event& e) { ime_log("plain:", e.text); }),
                g_ime_shown.get() ? div("w-64 h-8")->attr("id", "entry")->ref(box)->tab_index(0)
                                        ->on_blur([] {
                                          if (g_ime_commit_on_blur) g_ime.commit();
                                          ime_log("blur");
                                        })
                                        ->on_key_down([] {
                                          if (g_ime.composing()) ime_log("key");
                                        })
                                        ->on_pointer_down([](Event& e) {
                                          if (g_ime_prevent_press) e.prevent_default();
                                        })
                                        ->on_text([](Event& e) { ime_log("text:", e.text); })
                                  : nullptr,
                div("w-64 h-8")->attr("id", "pad"));
}

// The entry as a child component the host mounts and unmounts.
Node* ImeSeamHost() {
  g_ime_host_shown = use_state(true);
  return div("", g_ime_host_shown.get() ? component(ImeSeamEntry) : nullptr);
}

struct ImeSeamScreen {
  Screen s;
  Element *plain = nullptr, *entry = nullptr, *pad = nullptr;
  explicit ImeSeamScreen(Node* (*view)() = ImeSeamEntry, bool null_commit = false) {
    route(s);
    g_ime_log.clear();
    g_ime = {};
    g_ime_comp.text.clear();
    g_ime_comp.clauses.clear();
    g_ime_caret_calls = 0;
    g_ime_caret_x = 40;
    g_ime_prevent_press = false;
    g_ime_null_commit = null_commit;
    g_ime_commit_on_blur = false;
    g_ime_unmounting = nullptr;
    s.mount(view);
    find();
  }
  void find() {
    plain = find_id(s.doc.root, "plain");
    entry = find_id(s.doc.root, "entry");
    pad = find_id(s.doc.root, "pad");
  }
  // The entry's caret in the window, as the platform hears it (a px wide).
  Rect caret() const {
    Rect b = s.box(entry);
    return {b.x0 + g_ime_caret_x, b.y0 + 10, b.x0 + g_ime_caret_x + 1, b.y0 + 26};
  }
};

static void compose_start(Screen& s) { send(s, {.kind = EventKind::CompositionStart}); }
// A preedit with its caret at the end.
static void compose(Screen& s, Str text, Slice<const platform::ImeSegment> clauses = {}) {
  send(s, {.kind = EventKind::CompositionUpdate, .text = text, .caret = (u32)text.len(), .segments = clauses});
}
static void compose_end(Screen& s, Str committed = {}) { send(s, {.kind = EventKind::CompositionEnd, .text = committed}); }

TEST(text_input_ime_seam_opt_in) {
  ImeSeamScreen t;
  Screen& s = t.s;
  EXPECT(!s.ime_enabled);
  s.click(t.plain);  // focusable, but no use_ime: input methods stay off
  EXPECT(!s.ime_enabled);
  s.click(t.entry);
  EXPECT(s.ime_enabled);
  EXPECT_EQ(s.ime_rect, t.caret());
  EXPECT_EQ(g_ime_log.str(), "focus|");
}

TEST(text_input_ime_seam_event_order) {
  ImeSeamScreen t;
  Screen& s = t.s;
  s.click(t.entry);
  compose_start(s);
  const platform::ImeSegment typing[] = {{0, 6, platform::ImeStyle::Input}};
  compose(s, "\xE3\x81\xAB\xE3\x81\xBB", {typing, 1});  // ni ho, typed
  // Converted to two clauses, the first one the target, the caret after it.
  const platform::ImeSegment clauses[] = {{0, 3, platform::ImeStyle::Target}, {3, 6, platform::ImeStyle::Converted}};
  send(s, {.kind = EventKind::CompositionUpdate, .text = "\xE6\x97\xA5\xE6\x9C\xAC", .caret = 3, .segments = {clauses, 2}});
  EXPECT_EQ(g_ime_comp.text.str(), "\xE6\x97\xA5\xE6\x9C\xAC");
  EXPECT_EQ(g_ime_comp.caret, 3u);
  REQUIRE_EQ(g_ime_comp.clauses.len, 2u);
  EXPECT(g_ime_comp.clauses[0].style == platform::ImeStyle::Target && g_ime_comp.clauses[1].end == 6);
  EXPECT(g_ime.composing());
  press(s, Key::Left);  // a key the input method passes on: KeyDown while composing
  compose_end(s, "\xE6\x97\xA5\xE6\x9C\xAC");  // no empty update first: the seam reports one
  typed(s, "\xE6\x97\xA5\xE6\x9C\xAC");
  EXPECT_EQ(g_ime_log.str(), "start|change:\xE3\x81\xAB\xE3\x81\xBB|change:\xE6\x97\xA5\xE6\x9C\xAC|key|change:|"
                             "commit:\xE6\x97\xA5\xE6\x9C\xAC|");
  EXPECT(!g_ime.composing());
}

TEST(text_input_ime_seam_commit_consumes_text) {
  ImeSeamScreen t;
  Screen& s = t.s;
  TextInput& ti = s.rt.text_input;
  s.click(t.entry);
  compose_start(s);
  compose(s, "\xE6\x97\xA5\xE6\x9C\xAC");
  compose_end(s, "\xE6\x97\xA5\xE6\x9C\xAC");
  EXPECT_EQ(ti.ime_commit.str(), "\xE6\x97\xA5\xE6\x9C\xAC");
  EXPECT(send(s, {.kind = EventKind::Text, .codepoint = 0x65E5}).prevented);
  EXPECT_EQ(ti.ime_commit_at, 3u);
  EXPECT(send(s, {.kind = EventKind::Text, .codepoint = 0x672C}).prevented);
  EXPECT(!ti.ime_commit.len());
  g_ime_log.clear();
  typed(s, "a");
  EXPECT_EQ(g_ime_log.str(), "text:a|");
}

TEST(text_input_ime_seam_mismatch_stops_consuming) {
  ImeSeamScreen t;
  Screen& s = t.s;
  s.click(t.entry);
  compose_start(s);
  compose(s, "\xE6\x97\xA5\xE6\x9C\xAC");
  compose_end(s, "\xE6\x97\xA5\xE6\x9C\xAC");
  g_ime_log.clear();
  typed(s, "x\xE6\x97\xA5\xE6\x9C\xAC");
  EXPECT_EQ(g_ime_log.str(), "text:x|text:\xE6\x97\xA5|text:\xE6\x9C\xAC|");
  EXPECT(!s.rt.text_input.ime_commit.len());
  // Any other event stops it too.
  compose_start(s);
  compose(s, "\xE6\x97\xA5\xE6\x9C\xAC");
  compose_end(s, "\xE6\x97\xA5\xE6\x9C\xAC");
  g_ime_log.clear();
  press(s, Key::Left);
  typed(s, "\xE6\x97\xA5");
  EXPECT_EQ(g_ime_log.str(), "text:\xE6\x97\xA5|");
}

TEST(text_input_ime_seam_cancel) {
  ImeSeamScreen t;
  Screen& s = t.s;
  s.click(t.entry);
  g_ime_log.clear();
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  compose(s, "");
  compose_end(s);
  EXPECT_EQ(g_ime_log.str(), "start|change:\xE3\x81\x8B|change:|cancel|");
  EXPECT(!g_ime.composing());
  g_ime_log.clear();
  compose_start(s);
  compose(s, "");  // nothing shown yet: no change
  compose_end(s);
  EXPECT_EQ(g_ime_log.str(), "start|cancel|");
}

TEST(text_input_ime_seam_commit_and_continue) {
  ImeSeamScreen t;
  Screen& s = t.s;
  s.click(t.entry);
  g_ime_log.clear();
  // The first clause commits and the next one goes on composing (one native message on Windows).
  compose_start(s);
  compose(s, "\xE3\x81\xAB\xE3\x81\xBB");
  compose_end(s, "\xE6\x97\xA5");
  typed(s, "\xE6\x97\xA5");
  compose_start(s);
  compose(s, "\xE3\x81\xBB");
  EXPECT_EQ(g_ime_log.str(), "start|change:\xE3\x81\xAB\xE3\x81\xBB|change:|commit:\xE6\x97\xA5|start|change:\xE3\x81\xBB|");
  EXPECT(g_ime.composing());
}

TEST(text_input_ime_seam_explicit_commit_and_cancel) {
  ImeSeamScreen t;
  Screen& s = t.s;
  s.click(t.entry);
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  g_ime_log.clear();
  u32 finishes = s.ime_finishes;
  g_ime.commit();
  EXPECT_EQ(g_ime_log.str(), "change:|commit:\xE3\x81\x8B|");
  EXPECT_EQ(s.ime_finishes, finishes + 1);
  EXPECT(!g_ime.composing());
  compose_end(s, "\xE3\x81\x8B");  // the platform's own end, late: ignored
  EXPECT_EQ(g_ime_log.str(), "change:|commit:\xE3\x81\x8B|");
  g_ime_log.clear();
  compose_start(s);
  g_ime.commit();  // an empty preedit cancels
  EXPECT_EQ(g_ime_log.str(), "start|cancel|");
  g_ime_log.clear();
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  g_ime.cancel();
  EXPECT_EQ(g_ime_log.str(), "start|change:\xE3\x81\x8B|change:|cancel|");
  EXPECT_EQ(s.ime_finishes, finishes + 3);
  g_ime.cancel();  // not composing: nothing
  EXPECT_EQ(s.ime_finishes, finishes + 3);
}

TEST(text_input_ime_seam_focus_move_commits_after_blur) {
  ImeSeamScreen t;
  Screen& s = t.s;
  s.click(t.entry);
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  g_ime_log.clear();
  u32 finishes = s.ime_finishes;
  s.focus(t.plain);
  EXPECT_EQ(g_ime_log.str(), "blur|change:|commit:\xE3\x81\x8B|focus|");
  EXPECT_EQ(s.ime_finishes, finishes + 1);
  EXPECT(!s.ime_enabled);
  // A Blur handler that needs the commit first ends the composition there; it commits once.
  s.click(t.entry);
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  g_ime_log.clear();
  g_ime_commit_on_blur = true;
  s.focus(t.plain);
  EXPECT_EQ(g_ime_log.str(), "change:|commit:\xE3\x81\x8B|blur|focus|");
  EXPECT(!g_ime.composing());
}

TEST(text_input_ime_seam_press_commits_unless_prevented_inside) {
  ImeSeamScreen t;
  Screen& s = t.s;
  s.click(t.entry);
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  g_ime_log.clear();
  s.click(t.pad);  // outside: the focus leaves, Blur first
  EXPECT_EQ(g_ime_log.str(), "blur|change:|commit:\xE3\x81\x8B|");
  EXPECT(!s.doc.focus);
  s.click(t.entry);
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  g_ime_log.clear();
  u32 finishes = s.ime_finishes;
  s.click(t.entry);  // inside, not prevented
  EXPECT_EQ(g_ime_log.str(), "change:|commit:\xE3\x81\x8B|");
  EXPECT_EQ(s.ime_finishes, finishes + 1);
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  g_ime_log.clear();
  g_ime_prevent_press = true;  // the element ends it itself (ime.commit())
  s.click(t.entry);
  EXPECT_EQ(g_ime_log.str(), "");
  EXPECT(g_ime.composing());
  EXPECT_EQ(s.ime_finishes, finishes + 1);
}

TEST(text_input_ime_seam_removal_cancels_unmount_finishes) {
  {
    ImeSeamScreen t;
    Screen& s = t.s;
    s.click(t.entry);
    compose_start(s);
    compose(s, "\xE3\x81\x8B");
    g_ime_log.clear();
    u32 finishes = s.ime_finishes;
    u64 steps = detail::g_ime_seam_steps;
    g_ime_shown.set(false);  // the element goes, its component stays
    s.act();
    EXPECT(!find_id(s.doc.root, "entry"));
    EXPECT_EQ(g_ime_log.str(), "change:|cancel|");
    EXPECT_EQ(detail::g_ime_seam_steps, steps);  // the seam cancelled was kept, not searched for
    EXPECT_EQ(s.ime_finishes, finishes + 1);
    EXPECT(!g_ime.composing());
    EXPECT(!s.ime_enabled);
    g_ime_shown.set(true);
    s.act();
    t.find();
    s.click(t.entry);
    EXPECT(s.ime_enabled);
    g_ime_log.clear();
    compose_start(s);
    EXPECT_EQ(g_ime_log.str(), "start|");
  }
  ImeSeamScreen t(ImeSeamHost);
  Screen& s = t.s;
  s.click(t.entry);
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  g_ime_log.clear();
  u32 finishes = s.ime_finishes;
  g_ime_host_shown.set(false);  // the component unmounts: no callbacks, the platform drops it
  s.act();
  EXPECT_EQ(s.ime_finishes, finishes + 1);
  EXPECT(!s.rt.text_input.ime_seams);
  EXPECT(!s.ime_enabled);
  compose_end(s, "\xE3\x81\x8B");  // late: nobody hears it
  EXPECT_EQ(g_ime_log.str(), "");
}

TEST(text_input_ime_seam_disabled_turns_input_methods_off) {
  ImeSeamScreen t;
  Screen& s = t.s;
  s.click(t.entry);
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  g_ime_log.clear();
  u32 finishes = s.ime_finishes;
  g_ime_disabled.set(true);
  s.act();
  EXPECT_EQ(g_ime_log.str(), "change:|cancel|");
  EXPECT_EQ(s.ime_finishes, finishes + 1);
  EXPECT(!s.ime_enabled);
  EXPECT(s.doc.focus == t.entry);  // the focus stays
  g_ime_log.clear();
  compose_start(s);  // what a platform sends anyway goes nowhere
  compose(s, "\xE3\x81\x8B");
  compose_end(s, "\xE3\x81\x8B");
  typed(s, "a");
  EXPECT_EQ(g_ime_log.str(), "text:a|");
  g_ime_disabled.set(false);
  s.act();
  EXPECT(s.ime_enabled);
  EXPECT_EQ(s.ime_rect, t.caret());
  compose_start(s);
  EXPECT_EQ(g_ime_log.str(), "text:a|start|");
}

// The entry in a scroller, its caret 8 px in and 4 down.
static u32 g_ime_renders = 0;
Node* ImeSeamScrolled() {
  g_ime_renders++;
  Ref<Element*> box = use_ref<Element*>(nullptr);
  use_ime(box, {.caret_rect = [] { return Rect{8, 4, 8, 20}; }, .on_composition_change = [](const Preedit&) {}});
  return div("flex justify-center p-4",
                div("h-40 w-72 overflow-auto", div("h-24"),
                       div("h-8 w-64")->attr("id", "entry")->ref(box)->tab_index(0), div("h-96")));
}

TEST(text_input_ime_seam_caret_follows_scroll_without_render) {
  Screen s({.viewport = {800, 600}});
  route(s);
  g_ime_renders = 0;
  s.mount(ImeSeamScrolled);
  Element* entry = find_id(s.doc.root, "entry");
  REQUIRE(entry);
  s.click(entry);
  auto caret = [&s, entry] {
    Rect b = s.box(entry);
    return Rect{b.x0 + 8, b.y0 + 4, b.x0 + 9, b.y0 + 20};
  };
  Rect before = caret();
  EXPECT_EQ(s.ime_rect, before);
  u32 renders = g_ime_renders;
  s.wheel(entry, {0, -1});  // a notch down
  Rect scrolled = caret();
  EXPECT(scrolled.y0 < before.y0);
  EXPECT_EQ(s.ime_rect, scrolled);
  EXPECT_EQ(g_ime_renders, renders);
  s.resize({600, 600});  // the scroller centres in a narrower window
  Rect moved = caret();
  EXPECT(moved.x0 < scrolled.x0);
  EXPECT_EQ(s.ime_rect, moved);
}

TEST(text_input_ime_seam_publishes_only_changes) {
  ImeSeamScreen t;
  Screen& s = t.s;
  s.click(t.entry);
  u32 calls = s.ime_rect_calls, pulls = g_ime_caret_calls;
  s.rt.repaint();
  s.act();
  EXPECT(g_ime_caret_calls > pulls);  // pulled each frame
  EXPECT_EQ(s.ime_rect_calls, calls);  // the platform hears only changes
  g_ime_caret_x = 50;
  s.rt.repaint();
  s.act();
  EXPECT_EQ(s.ime_rect_calls, calls + 1);
  EXPECT_EQ(s.ime_rect, t.caret());
  s.rt.repaint();
  s.act();
  EXPECT_EQ(s.ime_rect_calls, calls + 1);
}

// A focusable div without use_ime, alone in its document.
Node* ImeSeamless() {
  return div("flex flex-col", div("w-64 h-8")->attr("id", "plain")->tab_index(0)->on_text([](Event& e) {
    ime_log("plain:", e.text);
  }));
}

TEST(text_input_ime_seam_no_opt_in_costs_nothing) {
  static_assert(sizeof(Element) == 280, "use_ime adds no Element field");
  {
    ImeSeamScreen t(ImeSeamless);
    Screen& s = t.s;
    s.click(t.plain);
    EXPECT(!s.rt.text_input.ime_seams);
    EXPECT(!s.ime_enabled);
    compose_start(s);
    compose(s, "\xE3\x81\x8B");
    compose_end(s, "\xE3\x81\x8B");
    typed(s, "a");
    EXPECT_EQ(g_ime_log.str(), "plain:a|");
    EXPECT_EQ(s.ime_rect_calls, 0u);
  }
  // A use_ime elsewhere in the document: nothing pulled or called for the plain div.
  ImeSeamScreen t;
  Screen& s = t.s;
  s.click(t.plain);
  EXPECT(!s.ime_enabled);
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  compose_end(s, "\xE3\x81\x8B");
  typed(s, "a");
  s.rt.repaint();
  s.act();
  EXPECT_EQ(g_ime_log.str(), "focus|plain:a|");
  EXPECT_EQ(g_ime_caret_calls, 0u);
  EXPECT_EQ(s.ime_rect_calls, 0u);
}

TEST(text_input_ime_seam_null_commit_reaches_on_text) {
  ImeSeamScreen t(ImeSeamEntry, true);
  Screen& s = t.s;
  s.click(t.entry);
  g_ime_log.clear();
  compose_start(s);
  compose(s, "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93");
  compose_end(s, "\xE6\x97\xA5\xE6\x9C\xAC");
  typed(s, "\xE6\x97\xA5\xE6\x9C\xAC");
  EXPECT_EQ(g_ime_log.str(), "start|change:\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93|change:|text:\xE6\x97\xA5|text:\xE6\x9C\xAC|");
  EXPECT(!s.rt.text_input.ime_commit.len());
  // ime.commit() sends the preedit as the Text events the platform would.
  g_ime_log.clear();
  u32 finishes = s.ime_finishes;
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  g_ime.commit();
  EXPECT_EQ(g_ime_log.str(), "start|change:\xE3\x81\x8B|change:|text:\xE3\x81\x8B|");
  EXPECT_EQ(s.ime_finishes, finishes + 1);
}

TEST(text_input_ime_seam_commit_callback_unmounts) {
  ImeSeamScreen t;
  Screen& s = t.s;
  s.click(t.entry);
  g_ime_log.clear();
  g_ime_unmounting = &s;
  compose_start(s);
  compose(s, "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93");
  compose_end(s, "\xE6\x97\xA5\xE6\x9C\xAC");
  g_ime_unmounting = nullptr;
  EXPECT(!s.doc.root);
  EXPECT(!s.rt.text_input.ime_seams);
  EXPECT(send(s, {.kind = EventKind::Text, .codepoint = 0x65E5}).prevented);
  EXPECT(send(s, {.kind = EventKind::Text, .codepoint = 0x672C}).prevented);
  EXPECT(!s.rt.text_input.ime_commit.len());
  EXPECT_EQ(g_ime_log.str(), "start|change:\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93|change:|commit:\xE6\x97\xA5\xE6\x9C\xAC|");
}

static StateHandle<u32> g_ime_tick;  // renders the component again

TEST(text_input_ime_seam_misuse_not_focusable) {
  u32 misuses = detail::g_ime_misuses;
  Screen s;
  route(s);
  s.mount([]() {
    g_ime_tick = use_state(0u);
    Ref<Element*> box = use_ref<Element*>(nullptr);
    use_ime(box, {.on_composition_change = [](const Preedit&) {}});
    return div("p-4", div("w-64 h-8")->attr("id", "entry")->ref(box));  // no ->tab_index(0)
  });
  EXPECT_EQ(detail::g_ime_misuses, misuses + 1);
  s.click(find_id(s.doc.root, "entry"));
  EXPECT(!s.doc.focus);
  EXPECT(!s.ime_enabled);
  g_ime_tick.set(1);
  s.act();
  EXPECT_EQ(detail::g_ime_misuses, misuses + 1);  // checked when the ref binds, not each render
}

// A second use_ime on the entry (the first keeps it), one on an Input (it composes on its own), one
// with no on_composition_change, and one on a ref set by hand to a div whose node binds another.
Node* ImeSeamMisused() {
  Ref<Element*> box = use_ref<Element*>(nullptr), field = use_ref<Element*>(nullptr), bare = use_ref<Element*>(nullptr),
                probe = use_ref<Element*>(nullptr), hand = use_ref<Element*>(nullptr);
  auto shown = [](const Preedit&) {};
  use_layout_effect([probe, hand] { hand.set(probe.get()); });  // before the use_ime links
  use_ime(box, {.on_composition_start = [] { ime_log("first"); }, .on_composition_change = shown});
  use_ime(box, {.on_composition_start = [] { ime_log("second"); }, .on_composition_change = shown});
  use_ime(field, {.on_composition_start = [] { ime_log("field"); }, .on_composition_change = shown});
  use_ime(bare, {});
  use_ime(hand, {.on_composition_start = [] { ime_log("hand"); }, .on_composition_change = shown});
  return div("flex flex-col", div("w-64 h-8")->attr("id", "entry")->ref(box)->tab_index(0),
                el(Tag::Input, kField)->attr("id", "field")->ref(field),
                div("w-64 h-8")->attr("id", "bare")->ref(bare)->tab_index(0),
                div("w-64 h-8")->attr("id", "probed")->ref(probe)->tab_index(0));
}

TEST(text_input_ime_seam_misuses) {
  u32 misuses = detail::g_ime_misuses;
  ImeSeamScreen t(ImeSeamMisused);
  Screen& s = t.s;
  EXPECT_EQ(detail::g_ime_misuses, misuses + 3);
  s.click(t.entry);  // its second use_ime is found with the first
  EXPECT_EQ(detail::g_ime_misuses, misuses + 4);
  EXPECT(s.ime_enabled);
  compose_start(s);
  EXPECT_EQ(g_ime_log.str(), "first|");
  Element* field = find_id(s.doc.root, "field");
  s.click(field);
  compose_start(s);
  compose(s, "\xE3\x81\x8B");
  EXPECT(text_field_state(&s.rt.text_input, field).composing);
  EXPECT_EQ(g_ime_log.str(), "first|");
  s.click(find_id(s.doc.root, "probed"));  // the ref set by hand binds nothing
  EXPECT(!s.ime_enabled);
  s.click(t.entry);
  EXPECT_EQ(detail::g_ime_misuses, misuses + 4);
}

// A Japanese input method's whole run on an entry that keeps its preedit outside the tree (no
// render per event): the kana typed for "nihongo", Space converts, Enter commits.
static Composition g_quiet_comp;
static String g_quiet_text;
Node* ImeSeamQuiet() {
  Ref<Element*> box = use_ref<Element*>(nullptr);
  use_ime(box,
          {.caret_rect = [] { return Rect{(f32)g_quiet_comp.caret, 4, (f32)g_quiet_comp.caret, 20}; },
           .on_composition_change = [](const Preedit& p) { composition_update(&g_quiet_comp, p); },
           .on_composition_commit = [](Str t) { g_quiet_text.append(t); }});
  return div("p-4", div("w-64 h-8")->attr("id", "entry")->ref(box)->tab_index(0));
}

TEST(text_input_ime_seam_composition_allocates_nothing) {
  Screen s;
  route(s);
  s.mount(ImeSeamQuiet);
  s.click(find_id(s.doc.root, "entry"));
  REQUIRE(s.ime_enabled);
  static const Str kTyped[] = {"\xEF\xBD\x8E", "\xE3\x81\xAB", "\xE3\x81\xAB\xEF\xBD\x88", "\xE3\x81\xAB\xE3\x81\xBB",
                               "\xE3\x81\xAB\xE3\x81\xBB\xEF\xBD\x8E", "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93\xEF\xBD\x87",
                               "\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93\xE3\x81\x94"};
  static const u32 kCommitted[] = {0x65E5, 0x672C, 0x8A9E};
  constexpr Str kKanji = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E";
  const platform::ImeSegment target[] = {{0, 9, platform::ImeStyle::Target}};
  auto step = [&s](const platform::Event& e) {
    s.rt.input(e);
    s.rt.frame(nullptr);
  };
  u64 allocs = 0;
  for (u32 run = 0; run < 2; run++) {  // the first grows the buffers
    g_quiet_text.clear();
    u64 a0 = heap_alloc_count();
    step({.kind = EventKind::CompositionStart, .time = s.clock});
    for (Str typed_kana : kTyped) {
      platform::ImeSegment typing{0, (u32)typed_kana.len(), platform::ImeStyle::Input};
      step({.kind = EventKind::CompositionUpdate, .time = s.clock, .text = typed_kana, .caret = (u32)typed_kana.len(),
            .segments = {&typing, 1}});
    }
    step({.kind = EventKind::CompositionUpdate, .time = s.clock, .text = kKanji, .caret = 9, .segments = {target, 1}});
    step({.kind = EventKind::CompositionEnd, .time = s.clock, .text = kKanji});
    for (u32 cp : kCommitted) step({.kind = EventKind::Text, .codepoint = cp, .time = s.clock});
    if (run) allocs = heap_alloc_count() - a0;
  }
  EXPECT_EQ(g_quiet_text.str(), kKanji);
  EXPECT(!s.rt.text_input.ime_commit.len());
  EXPECT_EQ(s.ime_rect.x0, s.box(find_id(s.doc.root, "entry")).x0);  // the caret pulled after the commit
  EXPECT_EQ(allocs, 0u);
}

// A grid of cell editors, each with use_ime, under a focusable div without a ref and one whose ref
// no use_ime takes. detail::g_ime_seam_steps counts the seam list nodes visited: while the focus
// stays, events, frames and committed text visit none, however many seams there are; a focus change
// walks the list once at most; mounting and unmounting never walk it.
constexpr u32 kImeCells = 200;
static StateHandle<u32> g_ime_cells;
static u32 g_ime_cell_commits = 0;

Node* ImeSeamCell() {
  Ref<Element*> box = use_ref<Element*>(nullptr);
  use_ime(box, {.on_composition_change = [](const Preedit&) {}, .on_composition_commit = [](Str) { g_ime_cell_commits++; }});
  return div("w-4 h-4")->ref(box)->tab_index(0);
}

Node* ImeSeamGrid() {
  g_ime_cells = use_state(kImeCells);
  Ref<Element*> measured = use_ref<Element*>(nullptr);
  return div("flex flex-col", div("w-64 h-8")->attr("id", "plain")->tab_index(0),
                div("w-64 h-8")->attr("id", "measured")->ref(measured)->tab_index(0),
                div("flex flex-wrap w-64", repeat(g_ime_cells.get(), [](u32 i) { return component(ImeSeamCell)->key(i); }))
                    ->attr("id", "cells"));
}

// The seam list nodes visited since the last take (printed with -v).
struct ImeSteps {
  u64 mark = detail::g_ime_seam_steps;
  unsigned long long take(const char* what = nullptr) {
    unsigned long long n = detail::g_ime_seam_steps - mark;
    mark = detail::g_ime_seam_steps;
    if (what && test::verbose()) printf("  %s: %llu seam list steps\n", what, n);
    return n;
  }
};

// A pointer move over el, then a frame.
static void ime_idle(Screen& s, Element* el) {
  s.pointer_move(center_of(s.box(el)));
  s.rt.repaint();
  s.act();
}

TEST(text_input_ime_seam_steps_focus_elsewhere) {
  Screen s;
  route(s);
  s.mount(ImeSeamGrid);
  Element* cell = find_id(s.doc.root, "cells")->last;
  s.click(find_id(s.doc.root, "plain"));
  ImeSteps steps;
  ime_idle(s, cell);
  unsigned long long n = steps.take("a pointer move and a frame, the focus on a div without a ref");
  EXPECTF(n <= 2, "%llu steps for a pointer move and a frame", n);
  // A ref that no use_ime takes: the focus change walks the list once, then nothing does.
  s.click(find_id(s.doc.root, "measured"));
  n = steps.take("the focus change to a div whose ref no use_ime takes");
  EXPECTF(n <= kImeCells, "%llu steps for the focus change", n);
  EXPECT(!s.ime_enabled);
  ime_idle(s, cell);
  n = steps.take("a pointer move and a frame, the focus on that div");
  EXPECTF(n <= 2, "%llu steps for a pointer move and a frame", n);
}

TEST(text_input_ime_seam_steps_focus_on_seam) {
  Screen s;
  route(s);
  s.mount(ImeSeamGrid);
  Element* cell = find_id(s.doc.root, "cells")->last;  // its seam linked last
  ImeSteps steps;
  s.click(cell);
  unsigned long long n = steps.take("the focus change to the last cell");
  EXPECTF(n <= kImeCells, "%llu steps for the focus change", n);
  REQUIRE(s.ime_enabled);
  g_ime_cell_commits = 0;
  ime_idle(s, cell);
  compose_start(s);
  compose(s, "\xE3\x81\xAB\xE3\x81\xBB");
  compose_end(s, "\xE6\x97\xA5\xE6\x9C\xAC");
  typed(s, "\xE6\x97\xA5\xE6\x9C\xAC");  // the commit's Text events, consumed
  n = steps.take("a pointer move, a frame and a composition on it");
  EXPECTF(n <= 2, "%llu steps for a pointer move, a frame and a composition", n);
  EXPECT_EQ(g_ime_cell_commits, 1u);
}

TEST(text_input_ime_seam_steps_mount) {
  Screen s;
  route(s);
  ImeSteps steps;
  s.mount(ImeSeamGrid);
  unsigned long long n = steps.take("the mount of 200 cells");
  EXPECTF(n <= kImeCells, "%llu steps to mount %u seams", n, kImeCells);
  // The last half unmounts, then mounts again, after the first half.
  g_ime_cells.set(kImeCells / 2);
  s.act();
  g_ime_cells.set(kImeCells);
  s.act();
  n = steps.take("the unmount and mount of the last 100");
  EXPECTF(n <= kImeCells, "%llu steps to unmount and mount %u seams", n, kImeCells / 2);
  g_ime_cell_commits = 0;
  s.click(find_id(s.doc.root, "cells")->last);
  REQUIRE(s.ime_enabled);
  compose_start(s);
  compose_end(s, "\xE6\x97\xA5");
  EXPECT_EQ(g_ime_cell_commits, 1u);
  steps.take();
  s.ui.unmount();
  s.act();
  n = steps.take("the unmount of all 200");
  EXPECTF(n <= kImeCells, "%llu steps to unmount %u seams", n, kImeCells);
  EXPECT(!s.rt.text_input.ime_seams);
}

// Two focusable divs, a third with its own use_ime, and a child component whose use_ime takes the
// ref of the first or the second: it mounts, moves and unmounts while a div keeps the focus.
struct ImeSeamAttachProps {
  Ref<Element*> first, second;
};
static StateHandle<bool> g_ime_attached, g_ime_on_second;
Node* ImeSeamAttach(const ImeSeamAttachProps& p) {
  g_ime_on_second = use_state(false);
  use_ime(g_ime_on_second.get() ? p.second : p.first, {.on_composition_change = [](const Preedit&) {}});
  return div("");
}
Node* ImeSeamAttachHost() {
  g_ime_attached = use_state(false);
  Ref<Element*> first = use_ref<Element*>(nullptr), second = use_ref<Element*>(nullptr),
                other = use_ref<Element*>(nullptr);
  use_ime(other, {.on_composition_change = [](const Preedit&) {}});
  return div("flex flex-col", div("w-64 h-8")->attr("id", "first")->ref(first)->tab_index(0),
                div("w-64 h-8")->attr("id", "second")->ref(second)->tab_index(0), div("w-64 h-8")->ref(other)->tab_index(0),
                g_ime_attached.get() ? component(ImeSeamAttach, ImeSeamAttachProps{first, second}) : nullptr);
}

TEST(text_input_ime_seam_lookup_follows_mounts_and_ref_changes) {
  Screen s;
  route(s);
  s.mount(ImeSeamAttachHost);
  Element* first = find_id(s.doc.root, "first");
  s.click(first);
  EXPECT(!s.ime_enabled);
  g_ime_attached.set(true);  // its use_ime mounts while the div has the focus
  s.act();
  EXPECT(s.ime_enabled);
  g_ime_on_second.set(true);  // its ref moves to the other div
  s.act();
  EXPECT(!s.ime_enabled);
  g_ime_on_second.set(false);  // and back
  s.act();
  EXPECT(s.ime_enabled);
  s.click(find_id(s.doc.root, "second"));
  EXPECT(!s.ime_enabled);
  g_ime_on_second.set(true);
  s.act();
  EXPECT(s.ime_enabled);
  g_ime_attached.set(false);  // it unmounts
  s.act();
  EXPECT(!s.ime_enabled);
}

TEST(text_input_undo_coalescing_and_redo) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* name = t.get("name");
  s.type(name, "hello");
  typed(s, " world");
  // One run of typing is one undo step; moving the caret starts another.
  press(s, Key::Left);
  typed(s, "!");
  EXPECT_EQ(value(name), "hello worl!d");
  press(s, Key::Z, kCmd);
  EXPECT_EQ(value(name), "hello world");
  EXPECT_EQ(sel_start(s, name), 10u);  // the caret where it was before the undone edit
  press(s, Key::Z, kCmd);
  EXPECT_EQ(value(name), "");
  EXPECT((name->state & StatePlaceholderShown) != 0);
  // Redo: Cmd+Shift+Z everywhere, Ctrl+Y off macOS.
  press(s, Key::Z, kCmd | platform::ModShift);
  EXPECT_EQ(value(name), "hello world");
#if !IW_OS_MACOS
  press(s, Key::Y, platform::ModCtrl);
#else
  press(s, Key::Z, kCmd | platform::ModShift);
#endif
  EXPECT_EQ(value(name), "hello worl!d");
  // A new edit clears redo (typing goes where undo put the caret).
  press(s, Key::Z, kCmd);
  typed(s, "?");
  press(s, Key::Z, kCmd | platform::ModShift);
  EXPECT_EQ(value(name), "hello worl?d");
}

TEST(text_input_password_masking) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* pw = t.get("pw");
  s.type(pw, "p\xC3\xA4ss");  // a two-byte character
  TextField* f = field(s, pw);
  EXPECT(f->shows == FieldShows::Masked);
  EXPECT_EQ(f->display.str(), "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2");  // four bullets
  EXPECT_EQ(value(pw), "p\xC3\xA4ss");
  // The caret moves by cluster; word moves cross the whole value.
  press(s, Key::Left);
  press(s, Key::Left);
  EXPECT_EQ(sel_start(s, pw), 3u);
  press(s, Key::Left, kWord);
  EXPECT_EQ(sel_start(s, pw), 0u);
  // Clicking a bullet maps to its character.
  click_at(s, point_at(s, pw, 4));
  EXPECT_EQ(sel_start(s, pw), 4u);
  // A double click selects everything.
  click_at(s, point_at(s, pw, 1), 2);
  EXPECT(sel_start(s, pw) == 0 && sel_end(s, pw) == 5);
}

TEST(text_input_maxlength_readonly_number_and_search) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* max = t.get("max");
  s.type(max, "abcdefgh");
  EXPECT_EQ(value(max), "abcde");
  // A paste is cut to what fits (whole clusters, UTF-16 units).
  press(s, Key::Backspace);
  press(s, Key::Backspace);
  s.clipboard.clear();
  s.clipboard.append("\xF0\x9F\x98\x80xyz");  // an emoji takes two units
  press(s, Key::V, kCmd);
  EXPECT_EQ(value(max), "abc\xF0\x9F\x98\x80");
  // Read-only: selecting and copying work, editing does not.
  Element* ro = t.get("ro");
  s.type(ro, "x");
  EXPECT_EQ(value(ro), "read only text");
  press(s, Key::Backspace);
  press(s, Key::A, kCmd);
  press(s, Key::C, kCmd);
  press(s, Key::X, kCmd);
  EXPECT_EQ(s.clipboard.str(), "read only text");
  EXPECT_EQ(value(ro), "read only text");
  // Number inputs take number characters only; Up and Down step within min and max.
  Element* num = t.get("num");
  s.type(num, "1a2");
  EXPECT_EQ(value(num), "12");
  press(s, Key::A, kCmd);
  typed(s, "1");
  press(s, Key::Up);
  EXPECT_EQ(value(num), "2");
  press(s, Key::Up);
  press(s, Key::Up);
  EXPECT_EQ(value(num), "3");  // max
  press(s, Key::Down);
  EXPECT_EQ(value(num), "2");
  // Escape clears a search input.
  Element* search = t.get("search");
  s.type(search, "query");
  press(s, Key::Escape);
  EXPECT_EQ(value(search), "");
}

TEST(text_input_horizontal_scroll_keeps_the_caret_in_view) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* name = t.get("name");
  s.type(name, "The quick brown fox jumps over the lazy dog, then naps all afternoon");
  TextField* f = field(s, name);
  EXPECT(f->scroll_x > 0);
  Rect box = s.box(name);
  Rect c = text_field_caret_rect(&s.rt.text_input, name);
  EXPECT(c.x1 <= box.x1 - 12 + 0.01f && c.x0 > box.x0);  // in the content box (px-3)
  press(s, Key::Home);
  EXPECT_EQ(f->scroll_x, 0);
  c = text_field_caret_rect(&s.rt.text_input, name);
  EXPECT_NEAR(c.x0, box.x0 + 1 + 12, 0.01);  // border and padding
  // Dragging past the right edge scrolls while the pointer stays there.
  V2 p = point_at(s, name, 2);
  send(s, {.kind = EventKind::MouseMove, .pos = p});
  mouse(s, EventKind::MouseDown, p);
  send(s, {.kind = EventKind::MouseMove, .pos = {box.x1 + 40, p.y}});
  f32 before = f->scroll_x;
  s.advance(200);
  EXPECT(f->scroll_x > before);
  EXPECT(sel_end(s, name) > 20);
  mouse(s, EventKind::MouseUp, {box.x1 + 40, p.y});
}

// ---------------------------------------------------------------------------------------------
// Right to left and mixed text (Hebrew letters are two bytes: alef D7 90, bet D7 91, gimel D7 92)

Node* RtlFields() {
  return div("flex flex-col gap-2 p-4",
                el(Tag::Input, kField)->attr("id", "rtl")->attr("dir", "rtl"),
                el(Tag::Input, kField)->attr("id", "mixed"),
                el(Tag::TextArea, "block h-24 w-64 border px-3 py-2 text-sm")->attr("id", "rtl-area")->attr("dir", "rtl"));
}

static f32 caret_at(Screen& s, Element* el) { return text_field_caret_rect(&s.rt.text_input, el).x0; }

TEST(text_input_right_to_left) {
  Screen s;
  route(s);
  s.mount(RtlFields);
  Element* rtl = find_id(s.doc.root, "rtl");
  REQUIRE(rtl);
  // An empty rtl input has its caret at the right of its content box (px-3, border 1).
  s.focus(rtl);
  Rect box = s.box(rtl);
  EXPECT_NEAR(caret_at(s, rtl), box.x1 - 13, 0.5);
  // Typing grows the text leftwards: the caret at the end is left of the start.
  s.type(rtl, "\xD7\x90\xD7\x91\xD7\x92");
  EXPECT_EQ(value(rtl), "\xD7\x90\xD7\x91\xD7\x92");
  f32 end_x = caret_at(s, rtl);
  press(s, Key::Home);
  EXPECT_EQ(sel_start(s, rtl), 0u);
  EXPECT(caret_at(s, rtl) > end_x + 10);
  // Left moves forward through right to left text, Right backward.
  press(s, Key::Left);
  EXPECT_EQ(sel_start(s, rtl), 2u);
  press(s, Key::Left);
  EXPECT_EQ(sel_start(s, rtl), 4u);
  press(s, Key::Right);
  EXPECT_EQ(sel_start(s, rtl), 2u);
  press(s, Key::End);
  EXPECT_EQ(sel_start(s, rtl), 6u);
  EXPECT_NEAR(caret_at(s, rtl), end_x, 0.01);
  // A selection collapses to the side of the arrow: Left goes to its left end, the logical end.
  text_field_select(&s.rt.text_input, rtl, 0, 6);
  s.act();
  press(s, Key::Left);
  EXPECT(sel_start(s, rtl) == 6u && sel_end(s, rtl) == 6u);
  // Backspace takes the code point before the caret.
  press(s, Key::Backspace);
  EXPECT_EQ(value(rtl), "\xD7\x90\xD7\x91");
  // Long text overflows on the left: the input scrolls right (negative scroll) to show the caret
  // at the end, and back to 0 at the start.
  String longer;
  for (u32 i = 0; i < 30; i++) longer.append("\xD7\x90\xD7\x91\xD7\x92 ");
  s.type(rtl, longer.str());
  TextField* f = field(s, rtl);
  EXPECT(f->scroll_x < 0);
  Rect c = text_field_caret_rect(&s.rt.text_input, rtl);
  EXPECT(c.x0 >= box.x0 + 12 && c.x1 <= box.x1);
  press(s, Key::Home);
  EXPECT_EQ(f->scroll_x, 0);
  EXPECT_NEAR(caret_at(s, rtl), box.x1 - 13, 0.5);
}

TEST(text_input_mixed_text_moves_visually) {
  Screen s;
  route(s);
  s.mount(RtlFields);
  Element* mixed = find_id(s.doc.root, "mixed");
  REQUIRE(mixed);
  // "abc " 0-3, alef bet gimel 4-9, " def" 10-13: Right from the start goes over a b c and the
  // space, then through the Hebrew word from its left end (gimel) to its right end (alef), then on.
  s.type(mixed, "abc \xD7\x90\xD7\x91\xD7\x92 def");
  press(s, Key::Home);
  const u32 expect[] = {1, 2, 3, 4, 8, 6, 4, 11, 12, 13, 14};
  f32 x = caret_at(s, mixed);
  for (u32 want : expect) {
    press(s, Key::Right);
    EXPECT_EQ(sel_start(s, mixed), want);
    f32 nx = caret_at(s, mixed);
    EXPECTF(nx > x, "the caret at %u did not move right", want);
    x = nx;
  }
  // The same stops back to the start with Left.
  for (u32 i = 0; i < 11; i++) press(s, Key::Left);
  EXPECT_EQ(sel_start(s, mixed), 0u);
  // A click on the right part of alef (the right end of the Hebrew word) puts the caret before it.
  text_field_select(&s.rt.text_input, mixed, 10, 10);
  s.act();
  f32 right_end = caret_at(s, mixed);  // before " def": the right end of the Hebrew word
  click_at(s, {right_end - 1, center_of(s.box(mixed)).y});
  EXPECT_EQ(sel_start(s, mixed), 4u);
  // Shift+Right from there extends over the space after the word, on the right of alef.
  press(s, Key::Right, platform::ModShift);
  EXPECT_EQ(field(s, mixed)->edit.sel.focus.index, 11u);
}

// A right to left password lays its bullets out right to left, so word and line moves follow that
// layout like a right to left field: the whole value is one word, Left goes toward the logical end
// (on the left) and Right toward the start.
Node* RtlPassword() {
  return div("p-4", el(Tag::Input, kField)->attr("id", "pw")->attr("type", "password")->attr("dir", "rtl"));
}

TEST(text_input_rtl_password_moves_follow_the_layout) {
  Screen s;
  route(s);
  s.mount(RtlPassword);
  Element* pw = find_id(s.doc.root, "pw");
  REQUIRE(pw);
  s.type(pw, "secret");
  TextField* f = field(s, pw);
  REQUIRE(f->shows == FieldShows::Masked);
  EXPECT_EQ(sel_start(s, pw), 6u);
  f32 end_x = caret_at(s, pw);
  press(s, Key::Home);
  EXPECT_EQ(sel_start(s, pw), 0u);
  EXPECT(caret_at(s, pw) > end_x + 10);  // the start is on the right
  press(s, Key::End);
  EXPECT_EQ(sel_start(s, pw), 6u);
  // Word left at the left edge stays, word right goes to the start, word left back to the end.
  press(s, Key::Left, kWord);
  EXPECT(sel_start(s, pw) == 6u && sel_end(s, pw) == 6u);
  press(s, Key::Right, kWord);
  EXPECT(sel_start(s, pw) == 0u && sel_end(s, pw) == 0u);
  press(s, Key::Left, kWord);
  EXPECT(sel_start(s, pw) == 6u && sel_end(s, pw) == 6u);
  // Shift: word left from the end selects nothing, word right selects all six.
  press(s, Key::Left, kWord | platform::ModShift);
  EXPECT(sel_start(s, pw) == 6u && sel_end(s, pw) == 6u);
  press(s, Key::Right, kWord | platform::ModShift);
  EXPECT(f->edit.sel.anchor.index == 6u && f->edit.sel.focus.index == 0u);
  // Word left collapses the selection to its left end, the logical end.
  press(s, Key::Left, kWord);
  EXPECT(sel_start(s, pw) == 6u && sel_end(s, pw) == 6u);
  press(s, Key::Home, platform::ModShift);
  EXPECT(f->edit.sel.anchor.index == 6u && f->edit.sel.focus.index == 0u);
  press(s, Key::End, platform::ModShift);
  EXPECT(sel_start(s, pw) == 6u && sel_end(s, pw) == 6u);
#if IW_OS_MACOS
  // Cmd+Right goes to the right edge (the start), Cmd+Left to the left edge (the end).
  press(s, Key::Right, platform::ModSuper);
  EXPECT_EQ(sel_start(s, pw), 0u);
  press(s, Key::Left, platform::ModSuper);
  EXPECT_EQ(sel_start(s, pw), 6u);
  press(s, Key::Right, platform::ModSuper | platform::ModShift);
  EXPECT(f->edit.sel.anchor.index == 6u && f->edit.sel.focus.index == 0u);
#endif
}
// Arabic: Backspace takes one code point (the vowel mark, then its letter), Delete the whole cluster;
// in a left to right field with Arabic at the end, Home and End go to the logical ends.
TEST(text_input_arabic_backspace_by_code_point_and_home_end) {
  Screen s;
  route(s);
  s.mount(RtlFields);
  Element* rtl = find_id(s.doc.root, "rtl");
  Element* mixed = find_id(s.doc.root, "mixed");
  REQUIRE(rtl && mixed);
  // beh fatha (one cluster) teh.
  s.type(rtl, "\xD8\xA8\xD9\x8E\xD8\xAA");
  press(s, Key::Backspace);
  EXPECT_EQ(value(rtl), "\xD8\xA8\xD9\x8E");
  press(s, Key::Backspace);  // the fatha alone
  EXPECT_EQ(value(rtl), "\xD8\xA8");
  s.type(rtl, "\xD9\x8E");
  press(s, Key::Home);
  press(s, Key::Delete);  // the whole cluster
  EXPECT_EQ(value(rtl), "");
  s.type(mixed, "ab \xD8\xA8\xD9\x8A\xD8\xAA");
  u32 len = (u32)value(mixed).len();
  press(s, Key::Home);
  EXPECT_EQ(sel_start(s, mixed), 0u);
  f32 home_x = caret_at(s, mixed);
  press(s, Key::End);
  EXPECT_EQ(sel_start(s, mixed), len);
  // The logical end (after teh, the left end of the Arabic word) is right of "ab ".
  EXPECT(caret_at(s, mixed) > home_x);
  press(s, Key::Home, platform::ModShift);
  EXPECT_EQ(field(s, mixed)->edit.sel.focus.index, 0u);
  EXPECT_EQ(field(s, mixed)->edit.sel.anchor.index, len);
}

// Revealing a range (UI Automation ScrollIntoView) in an overflowing right to left input keeps the
// scroll inside [-room, 0]: the end of the text, on the left, stays in view.
TEST(text_input_rtl_reveal_keeps_the_scroll_range) {
  Screen s;
  route(s);
  s.mount(RtlFields);
  Element* rtl = find_id(s.doc.root, "rtl");
  REQUIRE(rtl);
  String text;
  for (u32 i = 0; i < 40; i++) text.append("\xD7\x90");
  s.type(rtl, text.str());
  u32 len = (u32)value(rtl).len();
  press(s, Key::End);
  TextField* f = field(s, rtl);
  f32 end_scroll = f->scroll_x;
  REQUIRE(end_scroll < 0);
  Rect box = s.box(rtl);
  static const bool kTop[] = {false, true};
  for (bool top : kTop) {
    // The last two letters (two bytes each).
    EXPECT(text_field_reveal(&s.rt.text_input, rtl, len - 4, len, top) == TextReveal::Shown);
    s.act();
    // Within a caret width of End's scroll (the range's end mode counts the caret width).
    EXPECTF(f->scroll_x >= end_scroll - 1.5f && f->scroll_x <= end_scroll + 0.5f, "align_to_top %d: scroll %g, was %g", top,
            (double)f->scroll_x, (double)end_scroll);
    Rect c = text_field_caret_rect(&s.rt.text_input, rtl);
    EXPECT(c.x0 >= box.x0 && c.x1 <= box.x1);
  }
}

TEST(text_input_rtl_textarea_selection) {
  Screen s;
  route(s);
  s.mount(RtlFields);
  Element* area = find_id(s.doc.root, "rtl-area");
  REQUIRE(area);
  s.type(area, "\xD7\x90\xD7\x91\n\xD7\x92");
  // Select all: the line feed after the first paragraph is highlighted on its left (its end).
  press(s, Key::A, kCmd);
  TextField* f = field(s, area);
  Array<Rect> rects;
  text::text_block_selection(&f->block, 0, (u32)value(area).len(), -1e30f, 1e30f, &rects);
  REQUIRE_EQ(rects.len, 2u);
  Rect first = rects[0];
  Rect alef = text::text_block_caret(&f->block, {0, false});
  EXPECT_NEAR(first.x1, alef.x0, 0.01);
  Rect end1 = text::text_block_caret(&f->block, {4, false});
  EXPECT(first.x0 < end1.x0 - 1);
  // Left at the end of the first paragraph (its left end) goes to the start of the next one.
  text_field_select(&s.rt.text_input, area, 4, 4);
  s.act();
  press(s, Key::Left);
  EXPECT_EQ(sel_start(s, area), 5u);
  press(s, Key::Right);
  EXPECT_EQ(sel_start(s, area), 4u);
}

TEST(text_input_textarea_wraps_unbroken_input_by_default) {
  Screen s;
  route(s);
  s.mount(+[]() {
    return div("", el(Tag::TextArea, "w-[120px] h-16")->test_id("plain"),
                  el(Tag::TextArea, "w-[120px] h-16 wrap-normal")->test_id("normal"));
  });
  constexpr Str word = "WWWWWWWWWWWWWWWW" "WWWWWWWWWWWWWWWW" "WWWWWWWWWWWWWWWW" "WWWWWWWWWWWWWWWW";
  Element* plain = s.get_by_test_id("plain");
  Element* normal = s.get_by_test_id("normal");
  REQUIRE(plain && normal);
  s.type(plain, word);
  REQUIRE_EQ(sel_end(s, plain), word.len());
  Rect box = s.box(plain), caret = text_field_caret_rect(&s.rt.text_input, plain);
  EXPECT_EQ(box.w(), 120);
  EXPECT(text::text_block_lines(&field(s, plain)->block, 0)->lines.len > 1);
  EXPECTF(caret.x0 >= box.x0 && caret.x1 <= box.x1, "caret [%g, %g] outside [%g, %g]",
          caret.x0, caret.x1, box.x0, box.x1);

  s.type(normal, word);
  REQUIRE_EQ(sel_end(s, normal), word.len());
  EXPECT_EQ(text::text_block_lines(&field(s, normal)->block, 0)->lines.len, 1u);
  EXPECT(text_field_caret_rect(&s.rt.text_input, normal).x0 > s.box(normal).x1);
}

TEST(text_input_textarea_caret_fits_a_fractionally_overfull_line) {
  Screen s;
  route(s);
  s.mount(+[]() { return el(Tag::TextArea, "w-full h-24")->test_id("editor"); });
  Element* el = s.get_by_test_id("editor");
  REQUIRE(el);
  constexpr Str value = "first\nWWWWWWWW";
  s.type(el, value);
  REQUIRE_EQ(sel_end(s, el), value.len());
  auto& block = field(s, el)->block;
  REQUIRE_EQ(block.paras.len, 2u);
  auto* last = text::text_block_lines(&block, 1);
  REQUIRE_EQ(last->lines.len, 1u);
  f32 advance = last->lines[0].width;
  s.resize({advance - 1.0f / 256, 200});
  Rect box = s.box(el);
  REQUIRE(box.w() < advance && advance - box.w() < 1.0f / 128);
  REQUIRE_EQ(text::text_block_lines(&block, 1)->lines.len, 1u);
  Rect caret = text_field_caret_rect(&s.rt.text_input, el);
  EXPECT(caret.w() > 0 && caret.h() > 0);
  EXPECTF(caret.x0 >= box.x0 && caret.x1 <= box.x1, "caret [%g, %g] outside [%g, %g]",
          caret.x0, caret.x1, box.x0, box.x1);
  EXPECT(caret.y0 >= box.y0 && caret.y1 <= box.y1);
}

TEST(text_input_textarea_wraps_scrolls_and_grows) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* notes = t.get("notes");
  Element* grow = t.get("grow");
  REQUIRE(notes && grow);
  f32 h0 = notes->rect.h(), g0 = grow->rect.h();
  // Enter breaks lines; text wraps at the content width.
  s.type(notes, "first\nsecond");
  EXPECT_EQ(value(notes), "first\nsecond");
  EXPECT_EQ(field(s, notes)->block.paras.len, 2u);
  // Up keeps the column; Down at the last line goes to the end.
  press(s, Key::Up);
  EXPECT(sel_start(s, notes) <= 5);
  press(s, Key::Down);
  press(s, Key::Down);
  EXPECT_EQ(sel_start(s, notes), 12u);
  // Many lines: the fixed text area scrolls (its scroll size covers the text) and keeps the caret
  // in view; the field-sizing one grows instead.
  for (u32 i = 0; i < 12; i++) typed(s, "\nline");
  for (u32 i = 0; i < 12; i++) {
    press(s, Key::Enter);
    typed(s, "line");
  }
  EXPECT_EQ(notes->rect.h(), h0);
  EXPECT(notes->scroll_size().y > h0);
  EXPECT(notes->scroll().y > 0);
  Rect c = text_field_caret_rect(&s.rt.text_input, notes);
  Rect box = s.box(notes);
  EXPECT(c.y1 <= box.y1 && c.y0 >= box.y0);
  // Ctrl+Home scrolls back to the top.
  press(s, kWord == platform::ModCtrl ? Key::Home : Key::Up, kWord == platform::ModCtrl ? platform::ModCtrl : platform::ModSuper);
  EXPECT_EQ(sel_start(s, notes), 0u);
  EXPECT_EQ(notes->scroll().y, 0);
  s.type(grow, "a\nb\nc\nd");
  EXPECT(grow->rect.h() > g0 + 40);
  f32 g1 = grow->rect.h();
  press(s, Key::Backspace);
  press(s, Key::Backspace);
  EXPECT(grow->rect.h() < g1);
  // Long lines wrap: more lines, same width.
  s.type(grow, " and a long line of words that wraps around the text area several times over");
  EXPECT(grow->rect.h() > g1);
  EXPECT_EQ(grow->rect.w(), 256);
}

// A controlled input that takes digits only: rejected edits are put back with the caret where it was.
Node* DigitsOnly() {
  auto value = use_state(String());
  return el(Tag::Input, kField)->aria("label", "Code")->value(value.get().str())->on_input([value](Event& e) {
    for (char c : e.text)
      if (c < '0' || c > '9') return;
    value.set(String(e.text));
  });
}

TEST(text_input_controlled_input_reverts_rejected_edits) {
  Screen s;
  route(s);
  s.mount(DigitsOnly);
  Element* code = s.get_by_role(Role::Textbox, "Code");
  REQUIRE(code);
  s.type(code, "12");
  press(s, Key::Left);
  typed(s, "x");
  EXPECT_EQ(value(code), "12");
  EXPECT_EQ(sel_start(s, code), 1u);  // the caret stays where the rejected edit happened
  typed(s, "5");
  EXPECT_EQ(value(code), "152");
  // Undo history survived the rejection: one step takes back the 5, the next the typed run.
  press(s, Key::Z, kCmd);
  EXPECT_EQ(value(code), "12");
  press(s, Key::Z, kCmd);
  EXPECT_EQ(value(code), "");
}

// Events a window queued before its next frame (platforms drain their queue first).
static void queued(Screen& s, platform::Event e) {
  e.time = s.clock;
  s.rt.input(e);
}

// A chat box: Enter sends the message and clears the box.
Node* ChatBox() {
  auto msg = use_state(String());
  return el(Tag::Input, kField)
      ->aria("label", "Message")
      ->value(msg.get().str())
      ->on_input([msg](Event& e) { msg.set(String(e.text)); })
      ->on_key_down([msg](Event& e) {
        if (e.key == Key::Enter) msg.set(String());
      });
}

Node* TwoFields() {
  return div("flex flex-col gap-2 p-4", el(Tag::Input, kField)->aria("label", "A"),
                el(Tag::Input, kField)->aria("label", "B"));
}

// Several edits before the render that judges them: only the value from before the last edit is
// that edit's rejection (rolled back with its history); any other value resets the history, which
// never steps past the value.
TEST(text_input_edits_batched_before_a_render_keep_the_history_in_step) {
  {  // Two letters rejected in one batch, then a digit and a letter.
    Screen s;
    route(s);
    s.mount(DigitsOnly);
    Element* code = s.get_by_role(Role::Textbox, "Code");
    s.type(code, "12");
    queued(s, {.kind = EventKind::Text, .codepoint = 'x'});
    queued(s, {.kind = EventKind::Text, .codepoint = 'y'});
    s.act();
    EXPECT_EQ(value(code), "12");
    EXPECT_EQ(sel_start(s, code), 2u);
    EXPECT_EQ(field(s, code)->edit.undo.len, 0u);  // not the value from before the last edit: reset
    press(s, Key::Z, kCmd);
    EXPECT_EQ(value(code), "12");
    queued(s, {.kind = EventKind::Text, .codepoint = '3'});
    queued(s, {.kind = EventKind::Text, .codepoint = 'z'});
    s.act();
    EXPECT_EQ(value(code), "123");  // the letter rolled back, the digit kept with its history
    EXPECT_EQ(sel_start(s, code), 3u);
    REQUIRE(field(s, code)->edit.undo.len);
    EXPECT_EQ(field(s, code)->edit.undo.last().inserted.str(), "3");
    press(s, Key::Z, kCmd);
    EXPECT_EQ(value(code), "12");
  }
  {  // A chat box cleared by Enter pressed in the same batch as the last letter.
    Screen s;
    route(s);
    s.mount(ChatBox);
    Element* box = s.get_by_role(Role::Textbox, "Message");
    s.type(box, "h");
    queued(s, {.kind = EventKind::Text, .codepoint = 'i'});
    queued(s, {.kind = EventKind::KeyDown, .key = Key::Enter});
    queued(s, {.kind = EventKind::KeyUp, .key = Key::Enter});
    s.act();
    EXPECT_EQ(value(box), "");
    EXPECT_EQ(sel_start(s, box), 0u);
    EXPECT_EQ(field(s, box)->edit.undo.len, 0u);
    press(s, Key::Z, kCmd);
    EXPECT_EQ(value(box), "");
    typed(s, "ok");
    EXPECT_EQ(value(box), "ok");
  }
  {  // Two uncontrolled inputs edited in one batch: the second edit unmarks the first field, and a
     // value the app sets on it later is a new value.
    Screen s;
    route(s);
    s.mount(TwoFields);
    Element* a = s.get_by_role(Role::Textbox, "A");
    Element* b = s.get_by_role(Role::Textbox, "B");
    s.type(a, "hello");
    queued(s, {.kind = EventKind::Text, .codepoint = '!'});
    queued(s, {.kind = EventKind::KeyDown, .key = Key::Tab});
    queued(s, {.kind = EventKind::KeyUp, .key = Key::Tab});
    queued(s, {.kind = EventKind::Text, .codepoint = 'x'});
    EXPECT(!field(s, a)->marked && field(s, b)->marked);
    s.act();
    EXPECT(!field(s, b)->marked);
    s.ui.set_element_text(a, "");
    s.act();
    EXPECT_EQ(field(s, a)->edit.undo.len, 0u);
    s.click(a);
    press(s, Key::Z, kCmd);
    EXPECT_EQ(value(a), "");
    EXPECT_EQ(value(b), "x");
  }
}

// A controlled input that transforms what is typed (upper case) gets a new value, not a rejection:
// the caret stays where each edit left it.
Node* Shouting() {
  auto v = use_state(String());
  return el(Tag::Input, kField)->aria("label", "Shout")->value(v.get().str())->on_input([v](Event& e) {
    String up;
    for (char c : e.text) up.append(c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c);
    v.set(move(up));
  });
}

TEST(text_input_controlled_input_transforming_its_value_keeps_the_caret) {
  Screen s;
  route(s);
  s.mount(Shouting);
  Element* el = s.get_by_role(Role::Textbox, "Shout");
  s.type(el, "abc");
  EXPECT_EQ(value(el), "ABC");
  EXPECT_EQ(sel_start(s, el), 3u);
  press(s, Key::Left);
  press(s, Key::Left);
  typed(s, "x");
  EXPECT_EQ(value(el), "AXBC");
  EXPECT_EQ(sel_start(s, el), 2u);
}

// The undo history through random edits, undos, redos, caret moves and rolled back edits with small
// limits (records trimmed, redo cleared): its byte count stays its records', and undoing all of it
// then redoing all of it comes back to the value. A history out of step is dropped, never spliced.
TEST(text_edit_history_stays_in_step_through_random_operations) {
  TextEdit e;
  e.max_records = 6;
  e.max_bytes = 160;
  edit_reset(&e, "");
  Rng rng;
  u32 ops = IW_DEBUG ? 4000 : 12000;
  bool ok = true;
  for (u32 op = 0; op < ops && ok; op++) {
    u32 len = (u32)e.value.len();
    u32 what = rng.below(10);
    char buf[3] = {(char)('a' + rng.below(26)), ' ', (char)('a' + rng.below(26))};
    if (what < 6) {
      bool typing = what < 2;
      u32 from = typing ? e.sel.focus.index : rng.below(len + 1);
      u32 to = typing ? from : min(len, from + rng.below(5));
      Str text(buf, typing ? 1 : rng.below(4));
      EditKind kind = typing ? EditKind::Typing : (EditKind)rng.below(8);
      if (what < 4) {
        edit_replace(&e, from, to, text, kind, text_caret(from + (u32)text.len()));
      } else {  // a rejected edit: rolled back to the value before it
        String before(e.value.str());
        EditMark m = edit_mark(&e);
        edit_replace(&e, from, to, text, kind, text_caret(from + (u32)text.len()));
        edit_rollback(&e, m, before.str());
        if (e.value.str() != before.str()) ok = false;
      }
    } else if (what < 8) {
      edit_undo(&e, nullptr);
    } else if (what < 9) {
      edit_redo(&e, nullptr);
    } else {
      edit_select(&e, text_caret(rng.below(len + 1)));
    }
    usize bytes = 0;
    for (const TextRecord& r : e.undo) bytes += r.removed.len() + r.inserted.len() + sizeof(TextRecord);
    for (const TextRecord& r : e.redo) bytes += r.removed.len() + r.inserted.len() + sizeof(TextRecord);
    EXPECTF(bytes == e.history_bytes, "op %u: history_bytes %zu, its records hold %zu", op, e.history_bytes, bytes);
    ok = ok && bytes == e.history_bytes;
    if (op % 250 == 0) {
      String v(e.value.str());
      u32 undone = 0, redone = 0;
      while (edit_undo(&e, nullptr)) undone++;
      while (redone < undone && edit_redo(&e, nullptr)) redone++;
      EXPECTF(undone == redone && e.value.str() == v.str(), "op %u: undid %u, redid %u", op, undone, redone);
      ok = ok && undone == redone && e.value.str() == v.str();
    }
  }
  EXPECT(ok);
  // A value changed behind the history's back: undo refuses and drops the history.
  edit_reset(&e, "hello");
  edit_replace(&e, 5, 5, " world", EditKind::Typing, text_caret(11));
  e.value.clear();
  e.value.append("hi");
  EXPECT(!edit_undo(&e, nullptr));
  EXPECT_EQ(e.value.str(), "hi");
  EXPECT(!e.undo.len && !e.redo.len && !e.history_bytes);
}

// The candidate window follows the caret when only scrolling or the layout moved it.
Node* ScrolledField() {
  return div("flex justify-center p-4",
                div("h-40 w-72 overflow-auto", div("h-24"), el(Tag::Input, kField)->aria("label", "Deep"),
                       div("h-96")));
}

TEST(text_input_candidate_window_follows_scrolling_and_layout) {
  Screen s({.viewport = {800, 600}});
  route(s);
  s.mount(ScrolledField);
  Element* el = s.get_by_role(Role::Textbox, "Deep");
  s.type(el, "abc");
  Rect c = text_field_caret_rect(&s.rt.text_input, el);
  EXPECT(s.ime_rect.x0 == c.x0 && s.ime_rect.y0 == c.y0);
  send(s, {.kind = EventKind::Wheel, .pos = {c.x0, c.y0}, .wheel = {0, -1}});  // a notch down
  Rect scrolled = text_field_caret_rect(&s.rt.text_input, el);
  EXPECT(scrolled.y0 < c.y0);
  EXPECTF(s.ime_rect.x0 == scrolled.x0 && s.ime_rect.y0 == scrolled.y0, "candidates at %g %g, caret at %g %g",
          s.ime_rect.x0, s.ime_rect.y0, scrolled.x0, scrolled.y0);
  s.resize({600, 600});  // the scroller centres in a narrower window
  Rect moved = text_field_caret_rect(&s.rt.text_input, el);
  EXPECT(moved.x0 < scrolled.x0);
  EXPECTF(s.ime_rect.x0 == moved.x0 && s.ime_rect.y0 == moved.y0, "candidates at %g %g, caret at %g %g", s.ime_rect.x0,
          s.ime_rect.y0, moved.x0, moved.y0);
}

// A value with bytes that are not UTF-8 (from the app): the caret steps over each of them like over a
// character; inserted text comes in as UTF-8 (such bytes become U+FFFD).
Node* RawBytes() {
  return div("p-4", el(Tag::Input, kField)->aria("label", "Raw")->default_value("a\x80" "b\xE2\x82" "c"));
}

TEST(text_input_caret_steps_over_bytes_that_are_not_utf8) {
  Screen s;
  route(s);
  s.mount(RawBytes);
  Element* el = s.get_by_role(Role::Textbox, "Raw");
  s.click(el);
  press(s, Key::Home);
  for (u32 want = 1; want <= 6; want++) {
    press(s, Key::Right);
    EXPECT_EQ(sel_start(s, el), want);
  }
  for (u32 want = 5; want != ~0u; want--) {
    press(s, Key::Left);
    EXPECT_EQ(sel_start(s, el), want);
  }
  EXPECT(text_field_insert(&s.rt.text_input, el, "x\xFF" "y"));
  s.act();
  EXPECT_EQ(value(el), "x\xEF\xBF\xBD" "ya\x80" "b\xE2\x82" "c");
}

// Forms: Enter in an input commits it and submits; the default button is clicked when there is one.
static u32 g_submits = 0, g_clicks = 0;
static Element* g_submitter = nullptr;

Node* LoginForm() {
  return el(Tag::Form, "flex flex-col gap-2 p-4",
               el(Tag::Input, kField)->aria("label", "User"),
               el(Tag::Button, "h-9", "Sign in")->on_click([] { g_clicks++; }))
      ->on_submit([](Event& e) {
        g_submits++;
        g_submitter = e.related;
      });
}

Node* SearchForm() {
  return el(Tag::Form, "p-4", el(Tag::Input, kField)->aria("label", "Query"),
               el(Tag::Button, "h-9", "Reset")->attr("type", "button"))
      ->on_submit([](Event& e) {
        g_submits++;
        g_submitter = e.related;
      });
}

TEST(text_input_enter_submits_the_form) {
  {
    Screen s;
    route(s);
    g_submits = g_clicks = 0;
    s.mount(LoginForm);
    Element* user = s.get_by_role(Role::Textbox, "User");
    s.type(user, "ada");
    press(s, Key::Enter);
    EXPECT_EQ(g_clicks, 1u);
    EXPECT_EQ(g_submits, 1u);
    EXPECT(g_submitter == s.get_by_role(Role::Button, "Sign in"));
    // Clicking the submit button submits too.
    s.click(s.get_by_role(Role::Button, "Sign in"));
    EXPECT_EQ(g_submits, 2u);
  }
  {
    Screen s;
    route(s);
    g_submits = 0;
    s.mount(SearchForm);
    s.type(s.get_by_role(Role::Textbox, "Query"), "q");
    press(s, Key::Enter);  // no submit button: Submit without a submitter
    EXPECT_EQ(g_submits, 1u);
    EXPECT(!g_submitter);
    s.click(s.get_by_role(Role::Button, "Reset"));  // type=button does not submit
    EXPECT_EQ(g_submits, 1u);
  }
}

// A Change handler that unmounts the form ends the Enter: the removed field submits nothing.
static Screen* g_unmounting = nullptr;

Node* UnmountingForm() {
  return el(Tag::Form, "flex flex-col gap-2 p-4",
               el(Tag::Input, kField)->aria("label", "User")->on(EventType::Change, [](Event&) {
                 g_unmounting->ui.unmount();
               }),
               el(Tag::Button, "h-9", "Sign in")->on_click([] { g_clicks++; }))
      ->on_submit([](Event&) { g_submits++; });
}

TEST(text_input_enter_survives_a_change_that_unmounts) {
  Screen s;
  route(s);
  g_submits = g_clicks = 0;
  g_unmounting = &s;
  s.mount(UnmountingForm);
  s.type(s.get_by_role(Role::Textbox, "User"), "ada");
  press(s, Key::Enter);
  g_unmounting = nullptr;
  EXPECT(!s.doc.root);
  EXPECT_EQ(g_clicks, 0u);
  EXPECT_EQ(g_submits, 0u);
}

// Implicit submission (HTML): without a submit button, Enter submits a form with one text field but
// not one with several (a login form waits for its button). Checkboxes are buttons of type button:
// they toggle, they neither submit nor count.
Node* LoginWithoutButton() {
  return el(Tag::Form, "flex flex-col gap-2 p-4", el(Tag::Input, kField)->aria("label", "User"),
               el(Tag::Input, kField)->aria("label", "Pass")->attr("type", "password"))
      ->on_submit([](Event&) { g_submits++; });
}

Node* QueryWithOption() {
  auto exact = use_state(false);
  return el(Tag::Form, "flex flex-col gap-2 p-4", el(Tag::Input, kField)->aria("label", "Query"),
               el(Tag::Input, kField)->attr("type", "hidden"),
               components::Checkbox({.checked = exact.get(),
                                     .label = "Exact",
                                     .on_checked_change = [exact](bool on) { exact.set(on); }}))
      ->on_submit([](Event&) { g_submits++; });
}

TEST(text_input_implicit_submission_needs_a_button_or_a_single_field) {
  {
    Screen s;
    route(s);
    g_submits = 0;
    s.mount(LoginWithoutButton);
    s.type(s.get_by_role(Role::Textbox, "User"), "ada");
    press(s, Key::Enter);
    EXPECT_EQ(g_submits, 0u);
  }
  {
    Screen s;
    route(s);
    g_submits = 0;
    s.mount(QueryWithOption);
    Element* box = s.get_by_role(Role::Checkbox, "Exact");
    REQUIRE(box);
    s.click(box);
    EXPECT_EQ(g_submits, 0u);
    const Attr* checked = find_attr(box, "aria-checked");
    EXPECT(checked && checked->value == Str("true"));
    s.type(s.get_by_role(Role::Textbox, "Query"), "q");
    press(s, Key::Enter);
    EXPECT_EQ(g_submits, 1u);
  }
}

// The gallery's text field sections: the component's Textarea grows with its text from min-h-16; the sign
// up form shows errors after a submit, shows the password on request, and says when it went through.
Node* TextFieldsPage() { return div("flex flex-col gap-8 p-6", component(gallery::TextareaDemo), component(gallery::SignUpForm)); }

TEST(text_input_gallery_textarea_and_validated_form) {
  Screen s({.viewport = {900, 2400}});  // the textarea examples above the form
  route(s);
  s.mount(TextFieldsPage);
  Element* area = find_id(s.doc.root, "gallery-textarea");
  REQUIRE(area);
  EXPECT_EQ(area->rect.h(), 64);  // min-h-16: one line of text-sm and its padding are less
  s.type(area, "one\ntwo\nthree\nfour");
  EXPECT_EQ(area->rect.h(), 4 * 20 + 8 + 2);  // four lines, py-1, the border
  EXPECT_EQ(area->scroll().y, 0);
  Element* name = find_id(s.doc.root, "signup-name");
  Element* email = find_id(s.doc.root, "signup-email");
  Element* pw = find_id(s.doc.root, "signup-password");
  Element* bio = find_id(s.doc.root, "signup-bio");
  REQUIRE(name && email && pw && bio);
  EXPECT(!s.query_by_text("Username must be at least 2 characters."));
  s.type(name, "a");
  s.type(email, "ada@example");
  s.type(pw, "short");
  press(s, Key::Enter);  // Enter in the password field submits the form
  EXPECT(s.query_by_text("Username must be at least 2 characters."));
  EXPECT(s.query_by_text("Enter a valid email address."));
  EXPECT(s.query_by_text("Password must be at least 8 characters."));
  const Attr* invalid = find_attr(email, "aria-invalid");
  EXPECT(invalid && invalid->value == Str("true"));
  // The password shows as bullets until its button shows it (the element and its value stay).
  EXPECT(field(s, pw)->shows == FieldShows::Masked);
  s.click(s.get_by_role(Role::Button, "Show password"));
  EXPECT(find_id(s.doc.root, "signup-password") == pw);
  EXPECT(field(s, pw)->shows == FieldShows::Value);
  EXPECT_EQ(value(pw), "short");
  s.click(s.get_by_role(Role::Button, "Hide password"));
  EXPECT(field(s, pw)->shows == FieldShows::Masked);
  // The bio counts its characters.
  s.type(bio, "Hello");
  EXPECT(s.query_by_text("5/160 characters. The field grows with its text."));
  // Fixed fields: the errors go as they are fixed, a submit goes through.
  s.type(name, "da");
  s.type(email, ".com");
  s.type(pw, "andlong");
  EXPECT(!s.query_by_text("Username must be at least 2 characters."));
  EXPECT(!s.query_by_text("Password must be at least 8 characters."));
  s.click(s.get_by_role(Role::Button, "Create account"));
  EXPECT(s.query_by_text("Account created for ada."));
}

// ---------------------------------------------------------------------------------------------
// Benchmarks (numbers print with -v; release builds give the meaningful ones)

constexpr u32 kBenchRuns = IW_DEBUG ? 1 : 9;

// Paragraphs of words: about 10 bytes per word, a line feed every `per` words.
String bench_text(u32 bytes, u32 per) {
  static const char* const kWords[] = {"the", "quick", "brown", "fox", "jumps", "over", "lazy", "dog", "inkwell",
                                       "renders", "every", "glyph", "with", "care", "while", "typing"};
  String s;
  u32 seed = 7, n = 0;
  while (s.len() < bytes) {
    seed = seed * 1664525u + 1013904223u;
    if (s.len()) s.append(++n % per == 0 ? '\n' : ' ');
    s.append(cstr(kWords[(seed >> 16) % IW_COUNT(kWords)]));
  }
  return s;
}

static String g_bench_value;

Node* BenchArea() {
  return div("p-4", el(Tag::TextArea, "block h-96 w-[600px] border px-3 py-2 text-sm")
                           ->attr("id", "area")
                           ->default_value(g_bench_value.str()));
}

TEST(text_input_bench_keystroke_blink_and_select_all) {
  // A keystroke in a 10k character text area: the UI work of the event and its frame, the damage.
  const u32 kParagraphWords[] = {80, 100000};  // paragraphs of 80 words, then one 10k paragraph
  for (u32 per : kParagraphWords) {
    g_bench_value = bench_text(10000, per);
    Screen s({.viewport = {800, 600}, .pixels = false});
    route(s);
    s.mount(BenchArea);
    Element* area = find_id(s.doc.root, "area");
    REQUIRE(area);
    s.click(area);
    text_field_select(&s.rt.text_input, area, 5000, 5000);
    s.act();
    u32 reps = IW_DEBUG ? 20 : 400;
    f64 best = 1e30, frame = 0;
    u64 damage = 0;
    u32 shapes0 = field(s, area)->block.shapes;
    u64 allocs = 0;
    for (u32 run = 0; run < kBenchRuns; run++) {
      u64 a0 = heap_alloc_count();
      u64 t0 = time_ns();
      for (u32 i = 0; i < reps; i++) {
        platform::Event e = {.kind = EventKind::Text, .codepoint = (u32)(i % 2 ? 'a' : 'b'), .time = s.clock};
        s.rt.input(e);
        s.rt.frame(nullptr);
        damage += s.rt.stats.paint.damage_px;
        frame += s.rt.stats.total_ms;
        platform::Event b = {.kind = EventKind::KeyDown, .key = Key::Backspace, .time = s.clock};
        s.rt.input(b);
        s.rt.frame(nullptr);
      }
      best = min(best, (f64)(time_ns() - t0) * 1e-3 / (reps * 2));
      if (run == kBenchRuns - 1) allocs = heap_alloc_count() - a0;
    }
    u32 shapes = field(s, area)->block.shapes - shapes0;
    EXPECT_EQ(value(area).len(), (usize)g_bench_value.len());
    // Damage is the edited line band (a short paragraph) or what follows it in the view, not the page.
    u64 per_key = damage / (kBenchRuns * reps);
    EXPECT(per_key < 600 * 400);
    if (test::verbose())
      printf("  keystroke in a 10k text area (%s): %.2f us per edit (event + frame, frame %.3f ms), damage %.1f kpx, "
             "%.1f paragraph shapes per edit, %.2f heap allocations per edit\n",
             per < 1000 ? "80-word paragraphs" : "one paragraph", best, frame / (kBenchRuns * reps),
             (f64)per_key * 1e-3, (f64)shapes / (kBenchRuns * reps * 2), (f64)allocs / (reps * 2));
    // Measure only caret blinks, not the earlier selection scroll's scrollbar expiry.
    s.advance(kScrollbarHideNs * 1e-6 + 1);
    f64 blink_ms = 1e30;
    u64 blink_px = 0;
    u64 b0 = heap_alloc_count();
    for (u32 i = 0; i < 8; i++) {
      u64 at = text_input_wake_at(&s.rt.text_input);
      REQUIRE(at > s.clock);
      s.clock = at;
      REQUIRE(s.rt.pending());
      s.rt.frame(nullptr);
      blink_ms = min(blink_ms, s.rt.stats.total_ms);
      blink_px = s.rt.stats.paint.damage_px;
      EXPECT(s.rt.stats.paint.quads < 40);
    }
    u64 blink_allocs = heap_alloc_count() - b0;
    EXPECT(blink_px < 400);  // a caret-sized rect
    EXPECT_EQ(blink_allocs, 0u);
    if (test::verbose())
      printf("  caret blink frame: %.4f ms, damage %llu px, %u quads, %llu heap allocations\n", blink_ms,
             (unsigned long long)blink_px, s.rt.stats.paint.quads, (unsigned long long)blink_allocs);
  }
  // Select all in 100k characters: the event and its frame draw the visible lines only.
  g_bench_value = bench_text(100000, 60);
  Screen s({.viewport = {800, 600}});
  route(s);
  s.mount(BenchArea);
  Element* area = find_id(s.doc.root, "area");
  s.click(area);
  f64 best = 1e30;
  for (u32 run = 0; run < kBenchRuns; run++) {
    text_field_select(&s.rt.text_input, area, 0, 0);
    s.act();
    u64 t0 = time_ns();
    send(s, {.kind = EventKind::KeyDown, .mods = kCmd, .key = Key::A});
    best = min(best, (f64)(time_ns() - t0) * 1e-3);
  }
  EXPECT_EQ(sel_end(s, area), (u32)g_bench_value.len());
  if (test::verbose())
    printf("  select all in 100k characters: %.1f us (event + frame), %u quads\n", best, s.rt.stats.paint.quads);
}

static bool valid_utf8(Str s) {
  usize i = 0;
  while (i < s.len()) {
    u8 b = (u8)s[i];
    if (b < 0x80) {
      i++;
    } else if ((b & 0xE0) == 0xC0) {
      if (i + 1 >= s.len() || ((u8)s[i + 1] & 0xC0) != 0x80) return false;
      u32 cp = ((u32)(b & 0x1F) << 6) | ((u8)s[i + 1] & 0x3F);
      if (cp < 0x80) return false;
      i += 2;
    } else if ((b & 0xF0) == 0xE0) {
      if (i + 2 >= s.len() || ((u8)s[i + 1] & 0xC0) != 0x80 || ((u8)s[i + 2] & 0xC0) != 0x80) return false;
      u32 cp = ((u32)(b & 0x0F) << 12) | ((u32)((u8)s[i + 1] & 0x3F) << 6) | ((u8)s[i + 2] & 0x3F);
      if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
      i += 3;
    } else if ((b & 0xF8) == 0xF0) {
      if (i + 3 >= s.len() || ((u8)s[i + 1] & 0xC0) != 0x80 || ((u8)s[i + 2] & 0xC0) != 0x80 || ((u8)s[i + 3] & 0xC0) != 0x80)
        return false;
      u32 cp = ((u32)(b & 0x07) << 18) | ((u32)((u8)s[i + 1] & 0x3F) << 12) | ((u32)((u8)s[i + 2] & 0x3F) << 6) |
               ((u8)s[i + 3] & 0x3F);
      if (cp < 0x10000 || cp > 0x10FFFF) return false;
      i += 4;
    } else {
      return false;
    }
  }
  return true;
}

TEST(text_input_ime_preedit_clamps_and_snaps_utf8) {
  FieldsScreen t;
  Screen& s = t.s;
  Element* name = t.get("name");
  const Str kJp("\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E");  // 3 CJK chars, 9 bytes
  s.click(name);
  typed(s, kJp);
  EXPECT_EQ(value(name), kJp);

  send(s, {.kind = EventKind::CompositionStart});
  send(s, {.kind = EventKind::CompositionUpdate, .text = "a", .caret = 1});
  TextField* f = field(s, name);
  REQUIRE(f && f->ime.active);

  // Case 1: at and at + replaced land mid-codepoint inside multi-byte UTF-8.
  f->ime.at = 1;
  f->ime.replaced = 1;
  f->built = false;
  text_input_measure(&s.rt.text_input, name, -1);
  EXPECT(valid_utf8(f->display.str()));
  EXPECT_EQ(f->display.str(), Str("a\xE6\x9C\xAC\xE8\xAA\x9E"));
  EXPECT_EQ(f->ime.at, 0u);
  EXPECT_EQ(f->ime.replaced, 3u);

  // Case 2: at + replaced wraps u32 (3 + 0xFFFFFFFFu == 2, mid-codepoint and duplicating tail).
  f->ime.at = 3;
  f->ime.replaced = 0xFFFFFFFFu;
  f->built = false;
  text_input_measure(&s.rt.text_input, name, -1);
  EXPECT(valid_utf8(f->display.str()));
  EXPECT_EQ(f->display.str(), Str("\xE6\x97\xA5"
                                  "a"));
  EXPECT_EQ(f->ime.at, 3u);
  EXPECT_EQ(f->ime.replaced, 6u);

  // Ending composition after clamped rebuild restores the original value cleanly.
  send(s, {.kind = EventKind::CompositionEnd});
  EXPECT_EQ(value(name), kJp);

  // Case 3: 4-byte emoji with mid-codepoint at and replaced == 0 must snap without deleting the emoji.
  const Str kEmoji("\xF0\x9F\x8E\x89"
                   "abc");
  send(s, {.kind = EventKind::KeyDown, .mods = kCmd, .key = Key::A});
  typed(s, kEmoji);
  EXPECT_EQ(value(name), kEmoji);
  send(s, {.kind = EventKind::CompositionStart});
  send(s, {.kind = EventKind::CompositionUpdate, .text = "X", .caret = 1});
  f->ime.at = 2;
  f->ime.replaced = 0;
  f->built = false;
  text_input_measure(&s.rt.text_input, name, -1);
  EXPECT(valid_utf8(f->display.str()));
  EXPECT_EQ(f->display.str(), Str("X\xF0\x9F\x8E\x89"
                                  "abc"));
  EXPECT_EQ(f->ime.at, 0u);
  EXPECT_EQ(f->ime.replaced, 0u);
  send(s, {.kind = EventKind::CompositionEnd});

  // Case 4: ASCII string with u32 wrap (2 + 0xFFFFFFFEu == 0) must not duplicate the value.
  send(s, {.kind = EventKind::KeyDown, .mods = kCmd, .key = Key::A});
  typed(s, "hello");
  send(s, {.kind = EventKind::CompositionStart});
  send(s, {.kind = EventKind::CompositionUpdate, .text = "X", .caret = 1});
  f->ime.at = 2;
  f->ime.replaced = 0xFFFFFFFEu;
  f->built = false;
  text_input_measure(&s.rt.text_input, name, -1);
  EXPECT_EQ(f->display.str(), Str("heX"));
  send(s, {.kind = EventKind::CompositionEnd});
  EXPECT_EQ(value(name), Str("hello"));
}

}  // namespace iw::ui::test_text_input
