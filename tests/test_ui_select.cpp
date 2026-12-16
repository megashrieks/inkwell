#include "test.h"
#include "ui/components/select.h"
#include "ui/testing.h"
#include "text/label_store.h"
#include "../apps/gallery/gallery_app.h"

namespace iw::ui::test_select {
using namespace components;
using platform::Key;
using testing::Screen;
using testing::Role;

static StateHandle<bool> accepted, disabled;
static u32 requests;
static String requested;
struct PageProps { bool controlled, anchored; };
static Node* page(const PageProps& p) {
  accepted = use_state(false);
  disabled = use_state(false);
  NativeSelectOption rows[28]{};
  for (u32 i = 0; i < IW_COUNT(rows); ++i) {
    Str v = fmt("Fruit %02u", i);
    rows[i] = {v, v, i < 10 ? Str("Early") : Str("Late"), i == 23};
  }
  rows[25].label = "Berry";
  rows[27].label = "Blackberry";
  overlay::Controlled<Str> value;
  if (p.controlled) value = accepted.get() ? Str("Fruit 27") : Str("Fruit 22");
  return div("relative h-screen", div("absolute top-[160px] left-[100px]",
      Select({.options = {rows, IW_COUNT(rows)}, .value = value,
                  .default_value = "Fruit 22", .disabled = disabled.get(), .required = true,
                  .name = "fruit", .id = "picker", .label = "Choose fruit", .placeholder = "Choose",
                  .on_value_change = [](Str v) { requests++; requested.clear(); requested.append(v); },
                  .content = {.position = p.anchored ? SelectPosition::Anchored : SelectPosition::ItemAligned}})));
}
static Str attr(Element* e, Str key) {
  const Attr* a = e ? find_attr(e, key) : nullptr;
  return a ? a->value : Str();
}
static Element* slot(Element* e, Str key) {
  if (!e || attr(e, "data-slot") == key) return e;
  for (auto* c = e->first; c; c = c->next) if (auto* found = slot(c, key)) return found;
  return nullptr;
}
static void type(Screen& s, Str str) {
  Event e;
  e.type = EventType::Text; e.target = s.doc.focus; e.text = str;
  s.dispatch(e); s.act();
}
static void setup(Screen& s, PageProps p = {}) {
  requests = 0;
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "Select: %s", m); };
  s.mount(page, p);
}

TEST(ui_select_state168_invalid_trigger) {
  Screen s;
  s.mount(+[]() {
    static constexpr NativeSelectOption rows[] = {{"pear", "Pear"}};
    auto invalid = use_state(false);
    SelectProps p{.options = {rows, 1}, .default_value = "pear", .invalid = invalid.get(), .label = "Fruit"};
    return div("", Select(p), NativeSelect({.options = {rows, 1}, .invalid = true, .label = "Reference"}),
                  el(Tag::Button, "", "Validate")->on_click([invalid] { invalid.set(!invalid.get()); }));
  });
  auto* trigger = s.get_by_role(Role::Combobox, "Fruit");
  auto* reference = s.get_by_role(Role::Combobox, "Reference");
  auto* validate = s.get_by_role(Role::Button, "Validate");
  REQUIRE(trigger && reference && validate);
  Color idle = trigger->style->border_color[0];
  s.click(validate);
  EXPECT_EQ(attr(trigger, "aria-invalid"), "true");
  EXPECT_EQ(trigger->style->border_color[0], reference->style->border_color[SideBottom]);
  s.tab();
  REQUIRE(s.doc.focus == trigger);
  EXPECT_EQ(trigger->style->border_color[0], reference->style->border_color[SideBottom]);
  s.click(validate);
  EXPECT(!find_attr(trigger, "aria-invalid"));
  EXPECT_EQ(trigger->style->border_color[0], idle);
}

TEST(ui_select67_item_alignment_navigation_scroll_and_form) {
  Screen s({.viewport = {640, 380}, .pixels = true});
  setup(s);
  auto* t = s.get_by_role(Role::Combobox, "Choose fruit");
  REQUIRE(t && t->next);
  EXPECT_EQ(attr(t, "aria-haspopup"), "listbox");
  EXPECT_EQ(attr(t->next, "name"), "fruit");
  EXPECT_EQ(testing::value(t->next), "Fruit 22");
  Rect trigger = s.box(t);
  s.focus(t); s.key(Key::Up);
  auto* list = s.get_by_role(Role::ListBox);
  REQUIRE(list);
  auto* view = slot(list, "select-viewport");
  REQUIRE(view);
  EXPECT(view->scroll().y > 0);
  auto* selected = s.get_by_role(Role::Option, "Fruit 22");
  EXPECT(s.doc.focus == selected);
  EXPECT_EQ(attr(selected, "aria-selected"), "true");
  Rect item = s.box(selected);
  EXPECT_NEAR(item.y0 + item.y1, trigger.y0 + trigger.y1, 2.f);
  EXPECT(s.get_by_role(Role::Group, "Late"));
  auto* up = slot(list, "select-scroll-up-button");
  REQUIRE(up);
  f32 previous = view->scroll().y;
  s.click(up);
  EXPECT(view->scroll().y < previous);
  previous = view->scroll().y;
  s.hover(up); s.advance(160);
  EXPECT(view->scroll().y < previous);
  s.focus(selected); s.key(Key::Down);
  EXPECT(s.doc.focus == s.get_by_role(Role::Option, "Fruit 24"));
  EXPECT_EQ(requests, 0u);
  type(s, "b");
  EXPECT(s.doc.focus == s.get_by_role(Role::Option, "Berry"));
  type(s, "b");
  EXPECT(s.doc.focus == s.get_by_role(Role::Option, "Blackberry"));
  s.key(Key::Enter);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT(s.doc.focus == t);
  EXPECT_EQ(requests, 1u);
  EXPECT_EQ(requested.str(), "Fruit 27");
  EXPECT_EQ(testing::value(t->next), "Fruit 27");
  EXPECT_EQ(testing::text_content(t).str(), "Blackberry");
}

TEST(ui_select67_controlled_anchored_and_disabled) {
  Screen s({.viewport = {720, 780}});
  setup(s, {true, true});
  auto* t = s.get_by_role(Role::Combobox, "Choose fruit");
  s.focus(t); type(s, "b");
  EXPECT_EQ(requested.str(), "Fruit 25");
  EXPECT_EQ(testing::value(t->next), "Fruit 22");
  Rect trigger = s.box(t);
  s.key(Key::Down);
  Element* list = s.get_by_role(Role::ListBox);
  REQUIRE(list);
  EXPECT_NEAR(s.box(list).y0, trigger.y1 + 4, 1.f);
  s.key(Key::End); s.key(Key::Space);
  EXPECT_EQ(requested.str(), "Fruit 27");
  EXPECT_EQ(testing::value(t->next), "Fruit 22");
  accepted.set(true); s.act();
  EXPECT_EQ(testing::value(t->next), "Fruit 27");
  s.click(t);
  EXPECT(s.doc.focus == s.get_by_role(Role::Option, "Blackberry"));
  s.key(Key::Home); s.key(Key::Escape);
  EXPECT_EQ(requests, 2u);
  s.key(Key::Down);
  REQUIRE(s.query_by_role(Role::ListBox));
  disabled.set(true); s.act();
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT(testing::is_disabled(t) && testing::is_disabled(t->next));
  s.click(t);
  EXPECT(!s.query_by_role(Role::ListBox));
  disabled.set(false); s.act();
  EXPECT(!s.query_by_role(Role::ListBox));
}

TEST(ui_select67_closed_idle_navigation_work_and_gallery) {
  Screen s;
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "Select gallery: %s", m); };
  s.mount(gallery::SelectPage);
  auto* t = s.get_by_role(Role::Combobox, "Fruit");
  s.focus(t);
  u64 cycle = 0;
  for (u32 i = 0; i < 3; i++) {
    u64 a = heap_alloc_count();
    s.key(Key::Down); s.key(Key::Escape); s.advance(400);
    cycle = heap_alloc_count() - a;
  }
  auto f = s.doc.frame;
  u64 a = heap_alloc_count();
  s.advance(3000);
  EXPECT_EQ(s.doc.frame, f);
  EXPECT_EQ(heap_alloc_count() - a, 0u);
  EXPECT_EQ(overlay::overlay_stats(&s.doc).anchored_overlays, 0u);
  s.key(Key::Down);
  REQUIRE(s.query_by_role(Role::ListBox));
  auto round = [&] { s.key(Key::Home); s.key(Key::Down); s.key(Key::End); };
  round(); round();
  u64 reserved = s.rt.label_store->pool.reserved, used = s.rt.label_store->pool.in_use;
  a = heap_alloc_count();
  round(); round();
  EXPECT_EQ(heap_alloc_count() - a, 0u);
  EXPECT_EQ(s.rt.stats.render.created, 0u);
  EXPECT_EQ(s.rt.stats.text_shapes, 0u);
  EXPECT_EQ(s.rt.stats.text_lines, 0u);
  EXPECT_EQ(s.rt.label_store->pool.reserved, reserved);
  EXPECT_EQ(s.rt.label_store->pool.in_use, used);
  EXPECT(s.rt.stats.paint.updated < 16);
  EXPECT(!s.rt.stats.paint.full);
  if (test::verbose()) printf("  Select: warm open/close %llu allocations, final focus paint %u updated, %llu damaged px\n",
      (unsigned long long)cycle, s.rt.stats.paint.updated, (unsigned long long)s.rt.stats.paint.damage_px);
}

static NativeSelectOption mutable_options[2];
static StateHandle<u32> edit;
TEST(ui_select67_revision_misuse_and_placeholder_typeahead) {
  mutable_options[0] = {"a", "Apple"};
  mutable_options[1] = {"b", "Apricot"};
  Screen s;
  s.mount(+[]() {
    edit = use_state(1u);
    return Select({.options = {mutable_options, 2}, .placeholder = "Pick fruit",
                       .options_revision = edit.get() >= 3 ? 2u : 1u});
  });
  auto* t = s.get_by_role(Role::Combobox);
  s.focus(t); type(s, "a");
  EXPECT_EQ(testing::text_content(t).str(), "Apple");
#if IW_DEBUG
  u32 warnings = components::detail::select_stale_revisions;
#endif
  mutable_options[0].label = "Changed apple";
  edit.set(2); s.act();
  EXPECT_EQ(testing::text_content(t).str(), "Apple");
#if IW_DEBUG
  EXPECT_EQ(components::detail::select_stale_revisions, warnings + 1);
#endif
  edit.set(3); s.act();
  EXPECT_EQ(testing::text_content(t).str(), "Changed apple");
}
static constexpr NativeSelectOption review_rows[] = {{"apple", "éclair"}, {"mango", "étude"}};
static Screen* nested_screen;
static Node* review_page() {
  return div("absolute left-[80px] top-[120px]",
      Select({.options = {review_rows, 2}, .placeholder = "Choose", .on_value_change = [](Str) { requests++; }}));
}
static V2 middle(Screen& s, Element* el) {
  Rect b = s.box(el);
  return {(b.x0 + b.x1) * .5f, (b.y0 + b.y1) * .5f};
}

TEST(ui_select67_review_stationary_and_drag) {
  Screen s;
  requests = 0;
  s.mount(review_page);
  Element* t = s.get_by_role(Role::Combobox);
  V2 down = middle(s, t);
  s.pointer_down(down); s.advance(200);
  REQUIRE(s.query_by_role(Role::ListBox));
  s.pointer_up(down);
  EXPECT(s.query_by_role(Role::ListBox));
  EXPECT_EQ(requests, 0u);
  s.key(Key::Escape);
  s.pointer_down(down);
  auto* second = s.get_by_role(Role::Option, "étude");
  REQUIRE(second);
  V2 to = middle(s, second);
  s.pointer_move(to); s.pointer_up(to);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT_EQ(requests, 1u);
  EXPECT_EQ(testing::text_content(t).str(), "étude");
}

TEST(ui_select67_review_utf8) {
  Screen s;
  requests = 0;
  s.mount(review_page);
  auto* t = s.get_by_role(Role::Combobox);
  s.focus(t); type(s, "é"); type(s, "é");
  EXPECT_EQ(testing::text_content(t).str(), "étude");
  s.key(Key::Down);
  type(s, "é");
  EXPECT(s.doc.focus == s.get_by_role(Role::Option, "éclair"));
  type(s, "é");
  EXPECT(s.doc.focus == s.get_by_role(Role::Option, "étude"));
  EXPECT_EQ(requests, 2u);
}

static StateHandle<String> model_value;
static Node* controlled_model() {
  model_value = use_state_with([] { return String("mango"); });
  return Select({.options = {review_rows, 2}, .value = model_value.get().str(),
                     .name = "fruit", .on_value_change = [](Str v) { model_value.set(String(v)); }});
}
TEST(ui_select67_review_mutable_value) {
  Screen s;
  s.mount(controlled_model);
  auto* t = s.get_by_role(Role::Combobox);
  model_value.update([](String& v) { memcpy(v.buf.data, "apple", 5); }); s.act();
  EXPECT_EQ(testing::text_content(t).str(), "éclair");
  EXPECT_EQ(testing::value(t->next), "apple");
}
TEST(ui_select67_review_replaced_value) {
  Screen s;
  s.mount(controlled_model);
  auto* t = s.get_by_role(Role::Combobox);
  s.focus(t); type(s, "é");
  EXPECT_EQ(testing::text_content(t).str(), "éclair");
  EXPECT_EQ(testing::value(t->next), "apple");
}

TEST(ui_select67_review_capture_cancel) {
  Screen s;
  nested_screen = &s;
  requests = 0;
  s.mount(+[]() {
    auto present = use_state(true);
    auto* picker = present.get() ? Select({.options = {review_rows, 2}, .placeholder = "Choose"}) : nullptr;
    return div("", div("", picker)->on(EventType::PointerCancel, [present](Event&) {
      present.set(false); nested_screen->act();
    }), el(Tag::Button, "", "Other")->on_click([] { requests++; }));
  });
  V2 down = middle(s, s.get_by_role(Role::Combobox));
  s.pointer_down(down); s.pointer_up(down);
  EXPECT(!s.query_by_role(Role::Combobox));
  EXPECT(!s.query_by_role(Role::ListBox));
  s.click(s.get_by_role(Role::Button, "Other"));
  EXPECT_EQ(requests, 1u);
}

// The pairing control: a PointerCancel listener that only relabels the closed Select and renders
// keeps the press's activation, which opens the listbox exactly once.
TEST(ui_select314_relabel_keeps_activation) {
  Screen s;
  nested_screen = &s;
  requests = 0;
  s.mount(+[]() {
    auto count = use_state(0u);
    Str apple = count.get() ? fmt("Apple (%u)", count.get()) : Str("Apple");
    NativeSelectOption rows[2] = {{"apple", apple}, {"mango", "Mango"}};
    return div("absolute left-[80px] top-[120px]",
        Select({.options = {rows, 2}, .default_value = "apple", .name = "fruit", .label = "Fruit"}))
        ->on(EventType::PointerCancel, [count](Event&) {
          requests++;
          count.set(count.get() + 1); nested_screen->act();
        });
  });
  Element* t = s.get_by_role(Role::Combobox, "Fruit");
  V2 down = middle(s, t);
  s.pointer_down(down);
  EXPECT_EQ(requests, 1u);
  EXPECT_EQ(testing::text_content(t).str(), "Apple (1)");
  REQUIRE(s.query_by_role(Role::ListBox));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 1u);
  EXPECT(s.doc.focus == s.get_by_role(Role::Option, "Apple (1)"));
  s.pointer_up(down);
  EXPECT(s.query_by_role(Role::ListBox));
  EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 1u);
  EXPECT_EQ(testing::value(t->next), "apple");
  // Press, relabel, drag to an item and release: the relabelled press still selects.
  s.key(Key::Escape);
  s.pointer_down(down);
  EXPECT_EQ(requests, 2u);
  REQUIRE(s.query_by_role(Role::ListBox));
  V2 to = middle(s, s.get_by_role(Role::Option, "Mango"));
  s.pointer_move(to); s.pointer_up(to);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT_EQ(testing::text_content(t).str(), "Mango");
}

// Select A runs pending_hook once from its PointerCancel (sent when its trigger press releases
// capture), pending_down_hook once from a capture PointerDown listener and pending_enter_hook once
// from PointerEnter; Select B sits beside it. Buttons C and D count their events; C runs
// pending_enter_hook too, pending_cancel_hook from PointerCancel and pending_up_hook from PointerUp.
static StateHandle<u32> pending_label, pending_pick;
static StateHandle<bool> pending_disabled, pending_inert, pending_swap, pending_off, pending_modal;
static void (*pending_hook)(Screen&);
static void (*pending_down_hook)(Screen&);
static void (*pending_enter_hook)(Screen&);
static void (*pending_cancel_hook)(Screen&);
static void (*pending_up_hook)(Screen&);
static u32 c_downs, c_cancels, c_clicks, d_clicks, root_clicks;
static void run_once(void (**hook)(Screen&)) {
  if (auto* h = *hook) {
    *hook = nullptr;
    h(*nested_screen);
  }
}
static Node* pending_page() {
  pending_label = use_state(0u);
  pending_pick = use_state(0u);
  pending_disabled = use_state(false);
  pending_inert = use_state(false);
  pending_swap = use_state(false);
  pending_off = use_state(false);
  pending_modal = use_state(false);
  Str apple = pending_label.get() ? fmt("Apple (%u)", pending_label.get()) : Str("Apple");
  NativeSelectOption first = {"apple", apple}, second = {"mango", "Mango"};
  NativeSelectOption rows[2] = {pending_swap.get() ? second : first, pending_swap.get() ? first : second};
  Node* a = div("absolute left-[80px] top-[120px]",
                   Select({.options = {rows, 2}, .value = pending_pick.get() ? Str("mango") : Str("apple"),
                               .disabled = pending_disabled.get(), .label = "A"}))
                ->on(EventType::PointerCancel, [](Event&) { run_once(&pending_hook); })
                ->on(EventType::PointerDown, [](Event&) { run_once(&pending_down_hook); }, true)
                ->on(EventType::PointerEnter, [](Event&) { run_once(&pending_enter_hook); });
  if (pending_inert.get()) a->attr("inert", "");
  if (pending_off.get()) a->attr("disabled", "");
  Node* c = el(Tag::Button, "absolute left-[80px] top-[300px] w-[100px] h-[40px]", "C")
                ->on(EventType::PointerEnter, [](Event&) { run_once(&pending_enter_hook); })
                ->on(EventType::PointerDown, [](Event&) { c_downs++; })
                ->on(EventType::PointerCancel, [](Event&) { c_cancels++; run_once(&pending_cancel_hook); })
                ->on(EventType::PointerUp, [](Event&) { run_once(&pending_up_hook); })
                ->on(EventType::Click, [](Event&) { c_clicks++; });
  Node* d = el(Tag::Button, "absolute left-[400px] top-[300px] w-[100px] h-[40px]", "D")
                ->on(EventType::Click, [](Event&) { d_clicks++; });
  return div("", a,
      div("absolute left-[400px] top-[120px]", Select({.options = {review_rows, 2}, .label = "B", .placeholder = "Choose"})),
      c, d, pending_modal.get() ? overlay::Modal({}, div("p-4", "Busy")) : nullptr)
      ->on(EventType::Click, [](Event& e) { root_clicks += e.target == e.current; });
}
static Element* pending_setup(Screen& s, void (*hook)(Screen&)) {
  nested_screen = &s;
  s.mount(pending_page);
  pending_hook = hook;
  pending_down_hook = pending_enter_hook = pending_cancel_hook = pending_up_hook = nullptr;
  c_downs = c_cancels = c_clicks = d_clicks = root_clicks = 0;
  return s.get_by_role(Role::Combobox, "A");
}
static void press_without_move(Screen& s, V2 at) {
  s.rt.input({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = at});
  s.act();
}

TEST(ui_select314_disabled_render_cancels_press) {
  Screen s;
  Element* a = pending_setup(s, [](Screen& n) {
    pending_disabled.set(true); n.act();
    pending_disabled.set(false); n.act();
  });
  V2 at = middle(s, a);
  s.pointer_down(at);
  EXPECT(!pending_hook);
  EXPECT(!s.query_by_role(Role::ListBox));
  s.pointer_up(at);
  s.pointer_down(at);  // a fresh press opens it
  EXPECT(s.query_by_role(Role::Option, "Apple"));
}

TEST(ui_select314_superseded_press_stays_closed) {
  {
    Screen s;
    Element* a = pending_setup(s, [](Screen& n) {
      pending_label.set(1); n.act();
      n.pointer_up(middle(n, n.get_by_role(Role::Combobox, "A")));
      n.pointer_down(middle(n, n.get_by_role(Role::Combobox, "B")));
    });
    s.pointer_down(middle(s, a));
    EXPECT(!pending_hook);
    EXPECT(s.query_by_role(Role::Option, "étude"));
    EXPECT(!s.query_by_role(Role::Option, "Apple (1)"));
    EXPECT_EQ(overlay::overlay_stats(&s.doc).layers, 1u);
    // B's press is the one under way: dragged to its option, the release selects it.
    V2 to = middle(s, s.get_by_role(Role::Option, "étude"));
    s.pointer_move(to);
    s.pointer_up(to);
    EXPECT(!s.query_by_role(Role::ListBox));
    EXPECT_EQ(testing::text_content(s.get_by_role(Role::Combobox, "B")).str(), "étude");
  }
  {
    Screen s;
    Element* a = pending_setup(s, [](Screen& n) {
      pending_label.set(1); n.act();
      n.rt.input({.kind = platform::EventKind::FocusOut});
      n.act();
    });
    s.pointer_down(middle(s, a));
    EXPECT(!pending_hook);
    EXPECT(!s.query_by_role(Role::ListBox));
  }
}

TEST(ui_select314_inert_wrapper_cancels_press) {
  Screen s;
  Element* a = pending_setup(s, [](Screen& n) {
    pending_label.set(1); pending_inert.set(true); n.act();
  });
  s.pointer_down(middle(s, a));
  EXPECT(!pending_hook);
  EXPECT(!(a->state & StateDisabled));
  EXPECT(!s.query_by_role(Role::ListBox));
}

TEST(ui_select314_mouse_cancel_drops_press) {
  Screen s;
  Element* a = pending_setup(s, [](Screen& n) {
    pending_label.set(1); n.act();
    n.rt.input({.kind = platform::EventKind::MouseCancel});
    n.act();
  });
  V2 at = middle(s, a);
  s.pointer_down(at);
  EXPECT(!pending_hook);
  EXPECT(!s.query_by_role(Role::ListBox));
  s.pointer_up(at);
  s.pointer_down(at);  // a fresh press opens it
  EXPECT(s.query_by_role(Role::Option, "Apple (1)"));
}

TEST(ui_select314_escape_cancels_press) {
  // Escape cancels the press wherever the focus is (a press on the trigger does not focus it).
  for (u32 on_b = 0; on_b < 2; on_b++) {
    Screen s;
    Element* a = pending_setup(s, [](Screen& n) { n.key(Key::Escape); });
    s.focus(on_b ? s.get_by_role(Role::Combobox, "B") : a);
    s.pointer_down(middle(s, a));
    EXPECT(!pending_hook);
    EXPECT(!s.query_by_role(Role::ListBox));
  }
}

TEST(ui_select314_new_value_cancels_press) {
  Screen s;
  Element* a = pending_setup(s, [](Screen& n) { pending_pick.set(1); n.act(); });
  s.pointer_down(middle(s, a));
  EXPECT(!pending_hook);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT_EQ(testing::text_content(a).str(), "Mango");
}

TEST(ui_select314_value_not_row_decides_press) {
  {
    // The new value takes the old value's row: still a new value.
    Screen s;
    Element* a = pending_setup(s, [](Screen& n) { pending_swap.set(true); pending_pick.set(1); n.act(); });
    s.pointer_down(middle(s, a));
    EXPECT(!pending_hook);
    EXPECT(!s.query_by_role(Role::ListBox));
    EXPECT_EQ(testing::text_content(a).str(), "Mango");
  }
  {
    // The same value on another row: the press still opens it.
    Screen s;
    Element* a = pending_setup(s, [](Screen& n) { pending_swap.set(true); n.act(); });
    s.pointer_down(middle(s, a));
    EXPECT(!pending_hook);
    EXPECT(s.query_by_role(Role::Option, "Apple"));
  }
}

TEST(ui_select314_capture_cancel_drops_press) {
  Screen s;
  Element* a = pending_setup(s, nullptr);
  pending_down_hook = [](Screen& n) {
    n.rt.input({.kind = platform::EventKind::MouseCancel});
    n.act();
  };
  V2 at = middle(s, a);
  s.pointer_down(at);
  EXPECT(!pending_down_hook);
  EXPECT(!s.query_by_role(Role::ListBox));
  s.pointer_up(at);
  s.pointer_down(at);  // a fresh press opens it
  EXPECT(s.query_by_role(Role::Option, "Apple"));
}

TEST(ui_select314_other_button_release_keeps_press) {
  Screen s;
  Element* a = pending_setup(s, [](Screen& n) {
    n.pointer_up(middle(n, n.get_by_role(Role::Combobox, "A")), platform::MouseButton::Middle);
  });
  V2 at = middle(s, a);
  s.pointer_down(at, platform::MouseButton::Middle);
  s.pointer_down(at);
  EXPECT(!pending_hook);
  EXPECT(s.query_by_role(Role::Option, "Apple"));
}

// #358: one press id counter serves every pointer and each pointer has its own activation. A newer
// press of the mouse (another button) still ends the mouse press's activation; a touch contact
// pressing and lifting meanwhile does not.
TEST(ui_select358_newer_mouse_press_supersedes) {
  Screen s;
  Element* a = pending_setup(s, nullptr);
  pending_down_hook = [](Screen& n) {
    n.pointer_down(middle(n, n.get_by_role(Role::Button, "C")), platform::MouseButton::Middle);
  };
  V2 at = middle(s, a);
  s.pointer_down(at);
  EXPECT(!pending_down_hook);
  EXPECT_EQ(c_downs, 1u);
  EXPECT(!s.query_by_role(Role::ListBox));
}

TEST(ui_select358_touch_contact_keeps_the_mouse_press) {
  Screen s;
  Element* a = pending_setup(s, nullptr);
  pending_down_hook = [](Screen& n) {
    V2 c = middle(n, n.get_by_role(Role::Button, "C"));
    n.touch_down(5, c);
    n.touch_up(5, c);
  };
  s.pointer_down(middle(s, a));
  EXPECT(!pending_down_hook);
  EXPECT_EQ(c_downs, 1u);
  EXPECT(s.query_by_role(Role::Option, "Apple"));
}

TEST(ui_select314_keyboard_open_does_not_drag_select) {
  Screen s;
  Element* a = pending_setup(s, [](Screen& n) { n.key(Key::Escape); n.key(Key::Down); });
  s.focus(a);
  s.pointer_down(middle(s, a));
  EXPECT(!pending_hook);
  REQUIRE(s.query_by_role(Role::ListBox));
  // The held pointer did not open it: its release over an option selects nothing.
  V2 to = middle(s, s.get_by_role(Role::Option, "Mango"));
  s.pointer_move(to);
  s.pointer_up(to);
  EXPECT(s.query_by_role(Role::ListBox));
}

TEST(ui_select314_ancestor_disabled_meanwhile_cancels_press) {
  // Disabled, inert, or below a modal layer for one committed render, then live again.
  void (*hooks[])(Screen&) = {
      [](Screen& n) { pending_off.set(true); n.act(); pending_off.set(false); n.act(); },
      [](Screen& n) { pending_inert.set(true); n.act(); pending_inert.set(false); n.act(); },
      [](Screen& n) { pending_modal.set(true); n.act(); pending_modal.set(false); n.act(); },
  };
  for (auto* hook : hooks) {
    Screen s;
    Element* a = pending_setup(s, hook);
    V2 at = middle(s, a);
    s.pointer_down(at);
    EXPECT(!pending_hook);
    EXPECT(!s.query_by_role(Role::ListBox));
    s.pointer_up(at);
    s.pointer_down(at);  // a fresh press opens it
    EXPECT(s.query_by_role(Role::Option, "Apple"));
  }
}

TEST(ui_select314_capture_value_change_cancels_press) {
  // An ancestor's capture PointerDown listener commits a new value before the trigger hears the press.
  Screen s;
  Element* a = pending_setup(s, nullptr);
  pending_down_hook = [](Screen& n) { pending_pick.set(1); n.act(); };
  V2 at = middle(s, a);
  s.pointer_down(at);
  EXPECT(!pending_down_hook);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT_EQ(testing::text_content(a).str(), "Mango");
  s.pointer_up(at);
  s.pointer_down(at);  // a fresh press opens it
  EXPECT(s.query_by_role(Role::ListBox));
}

TEST(ui_select314_stale_press_keeps_new_capture) {
  // The capture listener cancels the press and presses C: the stale trigger handler leaves C's
  // press (its capture) alone.
  Screen s;
  Element* a = pending_setup(s, nullptr);
  pending_down_hook = [](Screen& n) {
    n.rt.input({.kind = platform::EventKind::MouseCancel});
    n.act();
    n.pointer_down(middle(n, n.get_by_role(Role::Button, "C")));
  };
  s.pointer_down(middle(s, a));
  EXPECT(!pending_down_hook);
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT_EQ(c_downs, 1u);
  EXPECT_EQ(c_cancels, 0u);
  s.pointer_up(middle(s, s.get_by_role(Role::Button, "C")));
  EXPECT_EQ(c_clicks, 1u);
}

TEST(ui_select314_hover_disable_cancels_press) {
  // A press with no move before it: the hover handlers it runs disable A's wrapper for one render.
  Screen s;
  Element* a = pending_setup(s, nullptr);
  pending_enter_hook = [](Screen& n) { pending_off.set(true); n.act(); pending_off.set(false); n.act(); };
  V2 at = middle(s, a);
  press_without_move(s, at);
  EXPECT(!pending_enter_hook);
  EXPECT(!s.query_by_role(Role::ListBox));
  s.pointer_up(at);
  s.pointer_down(at);  // a fresh press opens it
  EXPECT(s.query_by_role(Role::ListBox));
}

TEST(ui_select314_hover_cancel_drops_press) {
  // A press cancelled by the hover handlers it runs never reaches its target.
  Screen s;
  pending_setup(s, nullptr);
  pending_enter_hook = [](Screen& n) { n.rt.input({.kind = platform::EventKind::MouseCancel}); n.act(); };
  V2 at = middle(s, s.get_by_role(Role::Button, "C"));
  press_without_move(s, at);
  EXPECT(!pending_enter_hook);
  EXPECT_EQ(c_downs, 0u);
  s.pointer_up(at);
  EXPECT_EQ(c_clicks, 0u);
  s.pointer_down(at);
  s.pointer_up(at);
  EXPECT_EQ(c_downs, 1u);
  EXPECT_EQ(c_clicks, 1u);
}

TEST(ui_select314_cancel_clears_before_notifying) {
  // C's PointerCancel handler presses D: D's press survives the cancel that notified C.
  Screen s;
  pending_setup(s, nullptr);
  pending_cancel_hook = [](Screen& n) { n.pointer_down(middle(n, n.get_by_role(Role::Button, "D"))); };
  s.pointer_down(middle(s, s.get_by_role(Role::Button, "C")));
  s.rt.input({.kind = platform::EventKind::MouseCancel});
  s.act();
  EXPECT(!pending_cancel_hook);
  s.pointer_up(middle(s, s.get_by_role(Role::Button, "D")));
  EXPECT_EQ(d_clicks, 1u);
  EXPECT_EQ(c_clicks, 0u);
}

TEST(ui_select314_press_from_release_owns_state) {
  // C's PointerUp handler presses D: C's release does not click with D's press, and D's press
  // (capture included) is the one its release ends.
  Screen s;
  pending_setup(s, nullptr);
  pending_up_hook = [](Screen& n) { n.pointer_down(middle(n, n.get_by_role(Role::Button, "D"))); };
  V2 c = middle(s, s.get_by_role(Role::Button, "C"));
  s.pointer_down(c);
  s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = c});
  s.act();
  EXPECT(!pending_up_hook);
  EXPECT_EQ(root_clicks, 0u);
  s.pointer_up(middle(s, s.get_by_role(Role::Button, "D")));
  EXPECT_EQ(d_clicks, 1u);
  EXPECT_EQ(root_clicks, 0u);
}

TEST(ui_select67_review_reopen) {
  Screen s({.animate = true});
  nested_screen = &s;
  requests = 0;
  s.mount(+[]() {
    return Select({.options = {review_rows, 2}, .placeholder = "Choose", .on_value_change = [](Str) {
      requests++;
      auto& screen = *nested_screen;
      screen.act();
      if (attr(screen.get_by_role(Role::ListBox), "data-state") == "open") screen.key(Key::Escape);
      screen.key(Key::Down);
    }});
  });
  s.focus(s.get_by_role(Role::Combobox)); s.key(Key::Down); s.advance(300); s.key(Key::End); s.key(Key::Enter);
  EXPECT_EQ(requests, 1u);
  s.advance(300);
  REQUIRE(s.query_by_role(Role::ListBox));
  EXPECT(s.doc.focus == s.get_by_role(Role::Option, "étude"));
}

// A FocusIn listener unmounts the Select and renders while ArrowDown moves the focus: the released
// option must not be scrolled into view, and the remaining screen keeps taking keys.
static StateHandle<bool> shown;
static Node* focus_unmount_page() {
  shown = use_state(true);
  return div("", shown.get() ? Select({.options = {review_rows, 2}, .placeholder = "Choose"}) : nullptr,
                el(Tag::Button, "", "Other")->on_click([] { requests++; }));
}
TEST(ui_select67_review_focus_unmount) {
  Screen s;
  nested_screen = &s;
  requests = 0;
  s.mount(focus_unmount_page);
  s.focus(s.get_by_role(Role::Combobox)); s.key(Key::Down);
  REQUIRE(s.query_by_role(Role::ListBox));
  REQUIRE(s.doc.focus == s.get_by_role(Role::Option, "éclair"));
  u32 listener = add_document_listener(&s.doc, EventType::FocusIn, [](Event&) {
    if (!shown.get()) return;
    shown.set(false);
    nested_screen->act();
  });
  s.key(Key::Down);
  remove_document_listener(&s.doc, listener);
  EXPECT(!s.query_by_role(Role::Combobox));
  EXPECT(!s.query_by_role(Role::ListBox));
  EXPECT(!s.doc.focus);
  s.key(Key::Tab);
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Other"));
  s.key(Key::Enter);
  EXPECT_EQ(requests, 1u);
  shown.set(true); s.act();
  s.focus(s.get_by_role(Role::Combobox)); s.key(Key::Down); s.key(Key::Down);
  EXPECT(s.doc.focus == s.get_by_role(Role::Option, "étude"));
}

TEST(ui_select_shrinking_options_with_same_revision_does_not_read_oob) {
  static StateHandle<bool> shrunk;
  {
    // Direct select_root check: shrinking options.len in place at the same data address with the
    // same stamp and value must invalidate the memoized index rather than indexing past options.len.
    Screen s;
    s.mount(+[]() {
      shrunk = use_state(false);
      static constexpr NativeSelectOption kRows[3] = {
          {.value = "a", .label = "Alpha"},
          {.value = "b", .label = "Beta"},
          {.value = "c", .label = "Gamma"},
      };
      SelectProps props{.options = {kRows, shrunk.get() ? 1u : 3u},
                        .value = "c",
                        .placeholder = "Pick",
                        .options_revision = 1};
      return component(components::detail::select_root, components::detail::SelectInputs{props, 1});
    });
    Element* trigger = s.get_by_role(Role::Combobox);
    REQUIRE(trigger);
    EXPECT_EQ(testing::text_content(trigger).str(), "Gamma");
    shrunk.set(true);
    s.act();
    trigger = s.get_by_role(Role::Combobox);
    REQUIRE(trigger);
    EXPECT_EQ(testing::text_content(trigger).str(), "Pick");
    s.click(trigger);
    REQUIRE(s.query_by_role(Role::ListBox));
    EXPECT_EQ(s.query_all_by_role(Role::Option).len, 1u);
  }
  {
    // Public Select() check across repeated shrinking/regrowing snapshots under the same revision.
    Screen s;
    s.mount(+[]() {
      shrunk = use_state(false);
      static constexpr NativeSelectOption kRows[4] = {
          {.value = "a", .label = "Alpha"},
          {.value = "b", .label = "Beta"},
          {.value = "c", .label = "Gamma"},
          {.value = "d", .label = "Delta"},
      };
      return Select({.options = {kRows, shrunk.get() ? 3u : 4u},
                         .value = "d",
                         .placeholder = "Pick",
                         .options_revision = 1});
    });
    EXPECT_EQ(testing::text_content(s.get_by_role(Role::Combobox)).str(), "Delta");
    shrunk.set(true);
    s.act();
    EXPECT_EQ(testing::text_content(s.get_by_role(Role::Combobox)).str(), "Pick");
    shrunk.set(false);
    s.act();
    EXPECT_EQ(testing::text_content(s.get_by_role(Role::Combobox)).str(), "Delta");
    shrunk.set(true);
    s.act();
    EXPECT_EQ(testing::text_content(s.get_by_role(Role::Combobox)).str(), "Pick");
  }
}

TEST(ui_select_variants_inline_icon_and_option_icons) {
  static constexpr NativeSelectOption kIconRows[] = {
      {.value = "grid", .label = "Grid", .icon = icons::LayoutGrid},
      {.value = "list", .label = "List", .icon = icons::List},
      {.value = "plain", .label = "Plain"},
  };
  Screen s;
  s.mount(+[]() {
    return div(
        "flex items-center gap-4 p-4",
        Select({.options = {kIconRows, IW_COUNT(kIconRows)},
                    .default_value = "grid",
                    .label = "Inline view",
                    .variant = SelectVariant::Inline}),
        Select({.options = {kIconRows, IW_COUNT(kIconRows)},
                    .label = "Icon view",
                    .variant = SelectVariant::Icon,
                    .trigger_icon = icons::SlidersHorizontal}),
        NativeSelect({.options = {kIconRows, IW_COUNT(kIconRows)},
                          .default_value = "list",
                          .label = "Native icon view"}));
  });

  // Inline trigger is borderless and displays the selected option's icon + label.
  Element* inl = s.get_by_role(Role::Combobox, "Inline view");
  REQUIRE(inl);
  EXPECT_EQ(inl->style->layout.border[SideTop], 0);
  EXPECT_EQ(testing::text_content(inl).str(), "Grid");
  EXPECT(inl->first && inl->first->tag == Tag::Icon);

  // Icon trigger is a square icon-only button using trigger_icon fallback when unselected,
  // then switching to the selected option's icon (and rendering icons in popup rows).
  Element* ico = s.get_by_role(Role::Combobox, "Icon view");
  REQUIRE(ico);
  EXPECT_NEAR(s.box(ico).w(), 32.f, 0.5f);
  EXPECT_NEAR(s.box(ico).h(), 32.f, 0.5f);
  EXPECT_EQ(testing::text_content(ico).str(), "");
  REQUIRE(ico->first && ico->first->tag == Tag::Icon);
  EXPECT_EQ(ico->first->icon, icons::SlidersHorizontal);
  s.click(ico);
  Element* list_opt = s.get_by_role(Role::Option, "List");
  REQUIRE(list_opt);
  s.click(list_opt);
  ico = s.get_by_role(Role::Combobox, "Icon view");
  REQUIRE(ico && ico->first && ico->first->tag == Tag::Icon);
  EXPECT_EQ(ico->first->icon, icons::List);

  // NativeSelect renders the selected option's icon in its trigger too.
  Element* nat = s.get_by_role(Role::Combobox, "Native icon view");
  REQUIRE(nat);
  EXPECT_EQ(testing::text_content(nat).str(), "List");
  EXPECT(nat->first && nat->first->tag == Tag::Icon);
}
}  // namespace iw::ui::test_select
