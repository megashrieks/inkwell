// Accessibility tree (ui/a11y.h) through the testing toolkit: the roles, names, states and values of
// inkwell ui components and gallery pages as assistive technologies get them, hidden subtrees, the
// tree's navigation, the events it queues as elements change, actions, and what it costs (nothing
// without a tree, no allocations in steady state with one).
#include "test.h"
#include "../apps/gallery/gallery_app.h"
#include "ui/a11y.h"
#include "ui/components/components.h"
#include "ui/overlay.h"
#include "ui/testing.h"

#include <new>

namespace iw::ui::test_a11y {

using testing::Screen;
using platform::Key;
using namespace components;

static void route(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

// Compares a dump with the expected text; prints both whole when they differ.
static void expect_dump(const char* file, int line, const String& got, Str want) {
  if (got.str() == want) return;
  test::fail(file, line, "accessibility tree differs\n--- got:\n%s--- want:\n%.*s", got.c_str(), (int)want.len(), want.ptr);
}
#define EXPECT_DUMP(got, want) expect_dump(__FILE__, __LINE__, got, want)

// Events as text: "toggle checkbox \"Accept\"; focus button \"Save\"; ".
static String g_events;
static u32 g_repeats;  // events naming the same node and type as an earlier one in the same frame
static void record(AccessTree* t) {
  for (u32 i = 0; i < t->events.len; i++)
    for (u32 j = 0; j < i; j++)
      if (t->events[j].node == t->events[i].node && t->events[j].type == t->events[i].type) g_repeats++;
  for (const AccessEvent& e : t->events) {
    g_events.append(access_event_name(e.type));
    if (e.node && e.node->el) {
      g_events.append(' ');
      Str r = role_name(access_role(e.node->el));
      g_events.append(r.empty() ? Str("generic") : r);
      String n;
      access_name(t->doc, e.node->el, &n);
      if (n.len()) g_events.appendf(" \"%s\"", n.c_str());
    }
    g_events.append("; ");
  }
}

static AccessTree* listen(Screen& s) {
  AccessTree* t = access_enable(&s.doc, &s.rt.text_input);
  t->on_events = [](AccessTree* tree) { record(tree); };
  g_events.clear();
  g_repeats = 0;
  return t;
}

// True when the event log has `what` (substring).
static bool heard(Str what) { return find(g_events.str(), what) >= 0; }

// ---------------------------------------------------------------------------------------------
// Roles, names, states

Node* Basics() {
  return div(
      "flex flex-col gap-2 p-4", el(Tag::H1, "", "Settings"), el(Tag::H3, "", "Profile"), div("", "Plain text"),
      Button({}, "Save"), Button({.size = ButtonSize::Icon}, icon("", icons::Plus))->aria("label", "Add"),
      el(Tag::A, "", "Docs")->attr("href", "/docs"), el(Tag::A, "", "No link"),
      div("grid gap-2", Label({.for_id = "email"}, "Email"), Input({.placeholder = "m@example.com", .id = "email"})),
      Input({.placeholder = "Search"}), Input({.type = "password", .id = "pw"})->aria("label", "Password"),
      el(Tag::Label, "flex gap-2", Checkbox({.checked = true}), "Accept terms"), Switch({.label = "Airplane mode"}),
      el(Tag::Ul, "", el(Tag::Li, "", "One"), el(Tag::Li, "", "Two")), el(Tag::Hr, ""),
      el(Tag::Section, "", el(Tag::H2, "", "Region title")->attr("id", "rt"), el(Tag::P, "", "Body"))
          ->aria("labelledby", "rt"),
      el(Tag::Nav, "", el(Tag::A, "", "Home")->attr("href", "/")->aria("current", "page")), Spinner(),
      Textarea({.default_value = "Line"})->aria("label", "Notes"),
      Button({.disabled = true}, "Disabled"));
}

TEST(ui_a11y_roles_names_and_states) {
  Screen s;
  route(s);
  s.mount(Basics);
  EXPECT_DUMP(access_dump(&s.doc),
              "document\n"
              "  heading \"Settings\" level=1\n"
              "    text \"Settings\"\n"
              "  heading \"Profile\" level=3\n"
              "    text \"Profile\"\n"
              "  text \"Plain text\"\n"
              "  button \"Save\" focusable\n"
              "  button \"Add\" focusable\n"
              "  link \"Docs\" focusable\n"
              "    text \"Docs\"\n"
              "  text \"No link\"\n"
              "  text \"Email\"\n"
              "  textbox \"Email\" focusable\n"
              "  textbox \"Search\" focusable\n"
              "  textbox \"Password\" focusable protected\n"
              "  checkbox \"Accept terms\" focusable checked\n"
              "  text \"Accept terms\"\n"
              "  switch \"Airplane mode\" focusable unchecked\n"
              "  list\n"
              "    listitem\n"
              "      text \"One\"\n"
              "    listitem\n"
              "      text \"Two\"\n"
              "  separator\n"
              "  region \"Region title\"\n"
              "    heading \"Region title\" level=2\n"
              "      text \"Region title\"\n"
              "    paragraph\n"
              "      text \"Body\"\n"
              "  navigation\n"
              "    link \"Home\" focusable current=page\n"
              "      text \"Home\"\n"
              "  status \"Loading\" live=polite\n"
              "  textbox \"Notes\" focusable multiline value=\"Line\"\n"
              "  button \"Disabled\" disabled\n");
  // The testing toolkit's queries see the same roles and names.
  EXPECT(s.get_by_role(Role::Textbox, "Email"));
  EXPECT(s.get_by_role(Role::Checkbox, "Accept terms"));
  EXPECT_EQ(testing::accessible_name(s.get_by_role(Role::Switch)).str(), "Airplane mode");
  EXPECT_EQ(role_of(s.get_by_placeholder("Search")), Role::Textbox);
  // Passwords have no ARIA role (like testing-library); the tree exposes them as protected text boxes.
  Element* pw = s.get_by_label_text("Password");
  REQUIRE(pw);
  EXPECT_EQ(role_of(pw), Role::None);
  EXPECT_EQ(access_role(pw), Role::Textbox);
  // States, values and properties.
  Element* save = s.get_by_role(Role::Button, "Save");
  s.focus(save);
  EXPECT((access_states(&s.doc, save) & (AxFocusable | AxFocused)) == (AxFocusable | AxFocused));
  EXPECT_EQ(access_props(&s.doc, s.get_by_role(Role::Heading, "Profile")).level, 3);
  Element* notes = s.get_by_role(Role::Textbox, "Notes");
  String v;
  access_value(&s.doc, notes, &v);
  EXPECT_EQ(v.str(), "Line");
  access_value(&s.doc, pw, &v);
  EXPECT_EQ(v.len(), 0u);
  s.type(pw, "abc");
  access_value(&s.doc, pw, &v);
  EXPECT_EQ(v.str(), "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2");  // masked
}

// accname: aria-labelledby over aria-label over labels over content, hidden content left out,
// embedded controls give their values, block content gets spaces, descriptions.
Node* Names() {
  return div(
      "flex flex-col",
      el(Tag::Span, "", "First")->attr("id", "l1"), el(Tag::Span, "hidden", "Hidden label")->attr("id", "l2"),
      Button({}, "Content")->aria("labelledby", "l1 l2")->aria("label", "Ignored")->test_id("by"),
      Button({}, "Content")->aria("label", "Label wins")->test_id("label"),
      Button({}, div("", "Two"), div("", "blocks"))->test_id("blocks"),
      Button({}, "Visible", el(Tag::Span, "hidden", " hidden"), el(Tag::Span, "", " part")->aria("hidden", "true"))
          ->test_id("hidden"),
      Button({}, icon("", icons::Trash)->aria("label", "Delete"), " row")->test_id("icon"),
      el(Tag::Label, "", Checkbox({}), "Flash the screen ", Input({.value = "5"}), " times")
          ->test_id("embedded"),
      div("", "Described")->role("group")->aria("label", "G")->aria("describedby", "d1")->test_id("described"),
      el(Tag::P, "", "The description")->attr("id", "d1"),
      el(Tag::Img, "")->attr("alt", "A cat")->attr("title", "Photo")->test_id("img"));
}

TEST(ui_a11y_names_and_descriptions) {
  Screen s;
  route(s);
  s.mount(Names);
  auto name = [&](Str id) {
    String n;
    access_name(&s.doc, s.get_by_test_id(id), &n);
    return n;
  };
  EXPECT_EQ(name("by").str(), "First Hidden label");  // hidden targets of aria-labelledby count
  EXPECT_EQ(name("label").str(), "Label wins");
  EXPECT_EQ(name("blocks").str(), "Two blocks");
  EXPECT_EQ(name("hidden").str(), "Visible");
  EXPECT_EQ(name("icon").str(), "Delete row");
  // A control inside another control's label gives its value (accname's embedded controls); its own
  // name leaves it out.
  Element* embedded = s.get_by_test_id("embedded");
  String n;
  access_name(&s.doc, s.within(embedded).get_by_role(Role::Checkbox), &n);
  EXPECT_EQ(n.str(), "Flash the screen 5 times");
  access_name(&s.doc, s.within(embedded).get_by_role(Role::Textbox), &n);
  EXPECT_EQ(n.str(), "Flash the screen times");
  String d;
  access_description(&s.doc, s.get_by_test_id("described"), &d);
  EXPECT_EQ(d.str(), "The description");
  access_description(&s.doc, s.get_by_test_id("img"), &d);
  EXPECT_EQ(d.str(), "Photo");  // title, as it is not the name
  EXPECT_EQ(name("img").str(), "A cat");
}

// ---------------------------------------------------------------------------------------------
// Hidden subtrees

Node* Hiding() {
  return div("relative", div("", "Shown"), div("", "Aria hidden")->aria("hidden", "true"),
                div("", "Hidden attribute")->attr("hidden", ""), div("", "Inert")->attr("inert", ""),
                div("hidden", "Display none"), div("invisible", "Invisible", div("visible", "Visible child")),
                txt("sr-only", "Screen reader only"), el(Tag::Img, "")->attr("alt", ""),
                el(Tag::Img, "")->attr("alt", "Logo"), icon("", icons::Plus));
}

TEST(ui_a11y_hidden_subtrees) {
  Screen s;
  route(s);
  s.mount(Hiding);
  EXPECT_DUMP(access_dump(&s.doc),
              "document\n"
              "  text \"Shown\"\n"
              "  text \"Visible child\"\n"
              "  text \"Screen reader only\"\n"
              "  img \"Logo\"\n");
  EXPECT(access_hidden(&s.doc, s.get_by_text("Display none")));
  EXPECT(!access_hidden(&s.doc, s.get_by_text("Screen reader only")));
}

// A modal layer below the page's container (inline, not in a portal): the container is inert for
// input but holds the dialog, so the dialog and its controls stay reachable; the rest of the page
// hides.
static u32 g_page_presses;
Node* InlineModal() {
  Ref<Element*> box = use_ref<Element*>(nullptr);
  overlay::use_dismissable_layer(box, {.modal = true});
  return div("relative h-[600px] w-full",
                div("", Button({.on_click = [] { g_page_presses++; }}, "Behind"),
                       div("h-[100px] w-[200px]", Button({}, "Inside"))
                           ->ref(box)
                           ->role("dialog")
                           ->aria("label", "Settings")
                           ->aria("modal", "true"))
                    ->role("region")
                    ->aria("label", "Page")
                    ->on(EventType::Click, [](Event& e) {
                      if (e.target == e.current) g_page_presses++;
                    }));
}

TEST(ui_a11y_modal_below_an_inert_ancestor_stays_reachable) {
  Screen s;
  route(s);
  g_page_presses = 0;
  s.mount(InlineModal);
  REQUIRE(s.doc.modal);
  EXPECT_DUMP(access_dump(&s.doc),
              "document\n"
              "  region \"Page\"\n"
              "    dialog \"Settings\" modal\n"
              "      button \"Inside\" focusable\n");
  Element* page = s.get_by_role(Role::Region, "Page");
  EXPECT(!access_hidden(&s.doc, page));
  EXPECT(access_hidden(&s.doc, s.get_by_role(Role::Button, "Behind")));
  EXPECT(!access_hidden(&s.doc, s.get_by_role(Role::Button, "Inside")));
  // Reachable, but the page behind the dialog still takes no actions.
  EXPECT(!access_activate(&s.doc, page));
  EXPECT(!access_activate(&s.doc, s.get_by_role(Role::Button, "Behind")));
  s.act();
  EXPECT_EQ(g_page_presses, 0u);
  EXPECT(access_activate(&s.doc, s.get_by_role(Role::Button, "Inside")));
}

// ---------------------------------------------------------------------------------------------
// Events

Node* EventsApp() {
  StateHandle<bool> checked = use_state(false), open = use_state(false), alert = use_state(false);
  StateHandle<i32> count = use_state(0), items = use_state(0);
  return div(
      "flex flex-col gap-2",
      el(Tag::Label, "flex gap-2", Checkbox({.checked = checked.get(), .on_checked_change = [checked](bool c) { checked.set(c); }}),
            "Accept"),
      Button({.on_click = [count] { count.set(count.get() + 1); }}, fmt("Clicked %d", count.get())),
      Button({.on_click = [open] { open.set(!open.get()); }}, "Menu")
          ->aria("expanded", open.get() ? Str("true") : Str("false"))
          ->aria("haspopup", "menu"),
      open.get() ? div("", div("", "New")->role("menuitem")->tab_index(-1), div("", "Open")->role("menuitem")->tab_index(-1))
                       ->role("menu")
                 : nullptr,
      div("", fmt("%d items", items.get()))->role("status"), alert.get() ? div("", "Error!")->role("alert") : nullptr,
      Button({.on_click = [items, alert] {
                    items.set(items.get() + 1);
                    alert.set(true);
                  }},
             "Update"),
      Input({.placeholder = "Type"}));
}

TEST(ui_a11y_events) {
  Screen s;
  route(s);
  s.mount(EventsApp);
  AccessTree* t = listen(s);
  s.act();
  EXPECT_EQ(g_events.str(), "");  // enabling reports nothing; nothing changed since
  s.click(s.get_by_role(Role::Checkbox, "Accept"));
  EXPECTF(heard("toggle checkbox \"Accept\"; ") && heard("focus checkbox \"Accept\"; "), "%s", g_events.c_str());
  EXPECT(t->focus && t->focus->el == s.get_by_role(Role::Checkbox, "Accept"));
  g_events.clear();
  s.click(s.get_by_role(Role::Button, "Clicked 0"));
  EXPECTF(heard("focus button \"Clicked 0\"; ") && heard("name button \"Clicked 1\"; "), "%s", g_events.c_str());
  g_events.clear();
  s.click(s.get_by_role(Role::Button, "Menu"));
  EXPECTF(heard("expand button \"Menu\"; ") && heard("menu-opened menu; ") && heard("children document; "), "%s",
          g_events.c_str());
  g_events.clear();
  s.click(s.get_by_role(Role::Button, "Menu"));
  EXPECTF(heard("expand button \"Menu\"; ") && heard("menu-closed; ") && heard("children document; "), "%s", g_events.c_str());
  g_events.clear();
  s.click(s.get_by_role(Role::Button, "Update"));
  EXPECTF(heard("live status; ") && heard("alert alert; "), "%s", g_events.c_str());
  g_events.clear();
  Element* input = s.get_by_placeholder("Type");
  s.type(input, "hi");
  EXPECTF(heard("text-changed textbox \"Type\"; ") && heard("value textbox \"Type\"; ") &&
              heard("text-selection textbox \"Type\"; ") && heard("focus textbox \"Type\"; "),
          "%s", g_events.c_str());
  g_events.clear();
  s.key(Key::Left);
  EXPECT_EQ(g_events.str(), "text-selection textbox \"Type\"; ");
  g_events.clear();
  // Pointer moves, hover and blinking carets are nothing to report, and visit nothing.
  s.hover(s.get_by_role(Role::Button, "Update"));
  s.advance(2000);
  EXPECT_EQ(g_events.str(), "");
  EXPECT_EQ(t->stats.visited, 0u);
}

// Delivery calls out: a client acting from inside on_events, and the frame its act runs, neither
// re-enter on_events nor touch the list it reads; what the act changed goes out after it returns.
static Screen* g_screen;
static u32 g_depth, g_max_depth, g_read;
static bool g_act_inside;
static void act_inside(AccessTree* t) {
  g_depth++;
  g_max_depth = max(g_max_depth, g_depth);
  u32 n = t->events.len;
  const AccessEvent* first = t->events.data;
  record(t);
  if (g_act_inside && heard("name button \"Clicked 1\"; ")) {
    g_act_inside = false;
    g_screen->click(g_screen->get_by_role(Role::Button, "Menu"));  // closes the menu: frames run
  }
  if (t->events.len != n || t->events.data != first) g_read = 1000;  // the list moved under the reader
  g_read++;
  g_depth--;
}

TEST(ui_a11y_events_survive_a_client_acting_inside) {
  Screen s;
  route(s);
  s.mount(EventsApp);
  AccessTree* t = listen(s);
  t->on_events = [](AccessTree* tree) { act_inside(tree); };
  g_screen = &s;
  g_depth = g_max_depth = g_read = 0;
  s.click(s.get_by_role(Role::Button, "Menu"));
  EXPECTF(heard("menu-opened menu; "), "%s", g_events.c_str());
  g_events.clear();
  g_read = 0;
  g_act_inside = true;
  s.click(s.get_by_role(Role::Button, "Clicked 0"));
  EXPECT_EQ(g_max_depth, 1u);
  EXPECT(g_read >= 2 && g_read < 1000);  // this frame's events, then the act's (a later round or frame)
  EXPECTF(heard("name button \"Clicked 1\"; ") && heard("menu-closed; ") && heard("expand button \"Menu\"; "), "%s",
          g_events.c_str());
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT_DUMP(access_dump(&s.doc, s.get_by_role(Role::Button, "Menu")),
              "button \"Menu\" focusable focused collapsed haspopup=menu\n");
}

// A radio's checked state is its selection: checking another one reports a selection change on
// both radios (UI Automation's SelectionItem), not a toggle.
Node* Radios() {
  StateHandle<i32> on = use_state(0);
  auto radio = [&](i32 i, Str label) {
    return div("h-6", label)
        ->role("radio")
        ->aria("checked", on.get() == i ? Str("true") : Str("false"))
        ->tab_index(on.get() == i ? 0 : -1)
        ->on(EventType::Click, [on, i](Event&) { on.set(i); });
  };
  return div("", radio(0, "Red"), radio(1, "Blue"))->role("radiogroup")->aria("label", "Color");
}

TEST(ui_a11y_radio_reports_selection) {
  Screen s;
  route(s);
  s.mount(Radios);
  listen(s);
  s.click(s.get_by_role(Role::Radio, "Blue"));
  EXPECTF(heard("selected radio \"Red\"; ") && heard("selected radio \"Blue\"; ") && !heard("toggle"), "%s",
          g_events.c_str());
}

// ---------------------------------------------------------------------------------------------
// Ids

// The id index (relations look ids up through it) drops an element's key when its id changes or
// goes: a stale key would name the element after it is destroyed.
Node* Renamed() {
  StateHandle<i32> phase = use_state(0);
  i32 p = phase.get();
  return div("flex flex-col",
                p < 2 ? div("", "Named")->attr("id", p == 0 ? Str("a") : Str("b"))->test_id("named") : nullptr,
                div("", "Labelled")->role("group")->aria("labelledby", "a"),
                Button({.on_click = [phase] { phase.set(phase.get() + 1); }}, "Next"));
}

TEST(ui_a11y_id_index_follows_renames) {
  Screen s;
  route(s);
  s.mount(Renamed);
  AccessTree* t = listen(s);
  s.act();
  Element* named = s.get_by_test_id("named");
  u64 a = hash_of(Str("a")), b = hash_of(Str("b"));
  EXPECT(t->ids.find(a) && *t->ids.find(a) == named);
  s.click(s.get_by_role(Role::Button, "Next"));  // "a" becomes "b"
  EXPECT(!t->ids.find(a));
  EXPECT(t->ids.find(b) && *t->ids.find(b) == named);
  EXPECT(!access_by_id(&s.doc, nullptr, "a"));
  s.click(s.get_by_role(Role::Button, "Next"));  // the element goes
  EXPECT(!t->ids.find(a));
  EXPECT(!t->ids.find(b));
  EXPECT(!t->id_keys.find(named));
}

// ---------------------------------------------------------------------------------------------
// Navigation

Node* Nav() {
  return div(
      "", div("", div("", Button({}, "A")), el(Tag::Ul, "", el(Tag::Li, "", "One"), div("", el(Tag::Li, "", "Two")))),
      div("hidden", Button({}, "Hidden")), Button({}, "B"),
      div("", div("", "Owned"))->role("group")->aria("label", "Owner")->aria("owns", "own1"),
      div("", div("", "Elsewhere")->role("note")->attr("id", "own1")));
}

TEST(ui_a11y_navigation) {
  Screen s;
  route(s);
  s.mount(Nav);
  access_enable(&s.doc, &s.rt.text_input);  // aria-owns needs the tree's index
  s.act();
  const Document* d = &s.doc;
  Element* root = s.doc.root;
  Element* a = s.get_by_role(Role::Button, "A");
  Element* b = s.get_by_role(Role::Button, "B");
  Element* list = s.get_by_role(Role::List);
  EXPECT(access_first_child(d, root) == a);
  EXPECT(access_next_sibling(d, a) == list);
  EXPECT(access_prev_sibling(d, list) == a);
  EXPECT(access_parent(d, a) == root);
  Element* two = s.get_by_text("Two");
  EXPECT(access_parent(d, two) == list);
  EXPECT_EQ(access_child_count(d, list), 2u);
  EXPECT(access_last_child(d, list) == two);
  EXPECT(access_next_sibling(d, list) == b);  // the hidden button is skipped
  Element* owner = s.get_by_role(Role::Group, "Owner");
  Element* note = s.get_by_role(Role::Note);
  EXPECT(access_next_sibling(d, b) == owner);
  EXPECT(access_parent(d, note) == owner);  // aria-owns moved it
  EXPECT(access_last_child(d, owner) == note);
  EXPECT(access_next_sibling(d, owner) == nullptr);  // the note is not a child of the root anymore
  EXPECT_EQ(access_child_count(d, owner), 2u);
  // Inside a button: the button.
  EXPECT(access_node_at(d, a->first) == a);
  EXPECT(access_first_child(d, a) == nullptr);
  EXPECT_DUMP(access_dump(d),
              "document\n"
              "  button \"A\" focusable\n"
              "  list\n"
              "    listitem\n"
              "      text \"One\"\n"
              "    listitem\n"
              "      text \"Two\"\n"
              "  button \"B\" focusable\n"
              "  group \"Owner\"\n"
              "    text \"Owned\"\n"
              "    note\n"
              "      text \"Elsewhere\"\n");
}

// aria-owns as one ordered, unique, acyclic list: an id listed twice is one child, every owned
// child is reachable (70, not the first 64), and two elements owning each other do not loop.
Node* Owning() {
  Node** items = alloc<Node*>(70);
  String ids;
  for (u32 i = 0; i < 70; i++) {
    items[i] = div("", fmt("Item %u", i))->role("listitem")->attr("id", fmt("i%u", i));
    ids.appendf("i%u ", i);
  }
  return div("",
                div("")->role("list")->aria("label", "Many")->aria("owns", str(ids.str())),
                div("")->role("group")->aria("label", "Twice")->aria("owns", "t t u"),
                div("", Slice<Node*>(items, 70)),
                div("", "T")->role("note")->attr("id", "t"), div("", "U")->role("note")->attr("id", "u"),
                div("")->role("group")->aria("label", "Ping")->attr("id", "ping")->aria("owns", "pong"),
                div("")->role("group")->aria("label", "Pong")->attr("id", "pong")->aria("owns", "ping"));
}

// The children of el through first/next (at most 100), and that last/prev walks them back.
static u32 children_both_ways(const Document* d, const Element* el, Element** out) {
  u32 n = 0;
  for (Element* c = access_first_child(d, el); c && n < 100; c = access_next_sibling(d, c)) out[n++] = c;
  u32 back = 0;
  for (Element* c = access_last_child(d, el); c && back < 100; c = access_prev_sibling(d, c), back++)
    if (back >= n || out[n - 1 - back] != c) return 1000;
  return back == n ? n : 1000;
}

TEST(ui_a11y_owns_is_one_ordered_list) {
  Screen s;
  route(s);
  s.mount(Owning);
  access_enable(&s.doc, &s.rt.text_input);
  s.act();
  const Document* d = &s.doc;
  Element* kids[100] = {};
  Element* many = s.get_by_role(Role::List, "Many");
  EXPECT_EQ(children_both_ways(d, many, kids), 70u);
  EXPECT(kids[69] && find_attr(kids[69], "id") && find_attr(kids[69], "id")->value == "i69");
  Element* twice = s.get_by_role(Role::Group, "Twice");
  EXPECT_EQ(children_both_ways(d, twice, kids), 2u);
  // Ping owns Pong; Pong's claim on Ping would make a cycle and is dropped.
  Element* ping = s.get_by_role(Role::Group, "Ping");
  Element* pong = s.get_by_role(Role::Group, "Pong");
  EXPECT(access_parent(d, pong) == ping);
  EXPECT(access_parent(d, ping) != pong);
  u32 up = 0;
  for (const Element* p = ping; p && up < 100; p = access_parent(d, p)) up++;
  EXPECT(up < 100);
}

Node* NativeOwnership() {
  auto phase = use_state(0);
  constexpr Str claims[] = {"", "b", "", "a", "b a"};
  Node* group = div("", Button({}, "A")->attr("id", "a"), div("", Button({}, "B")->attr("id", "b")))
                    ->role("group")->aria("label", "Native");
  Str claim = claims[phase.get()];
  if (!claim.empty()) group->aria("owns", claim);
  return div("flex flex-col", group,
                Button({.on_click = [phase] { phase.set((phase.get() + 1) % 5); }}, "Next"));
}

TEST(ui_a11y_owns_native_effective_order) {
  Screen s;
  route(s);
  s.mount(NativeOwnership);
  Element* next = s.get_by_role(Role::Button, "Next");
  Element* group = s.get_by_role(Role::Group, "Native");
  Element* a = s.get_by_role(Role::Button, "A");
  Element* b = s.get_by_role(Role::Button, "B");
  s.focus(next);
  s.act();
  listen(s);
  for (int step = 1; step <= 4; step++) {
    g_events.clear();
    s.click(next);
    Element* kids[100] = {};
    EXPECT_EQ(children_both_ways(&s.doc, group, kids), 2u);
    EXPECT(kids[0] == (step < 3 ? a : b) && kids[1] == (step < 3 ? b : a));
    EXPECT_EQ(g_events.str(), step == 3 ? Str("children group \"Native\"; ") : Str());
  }
}

Node* VisibilityOwnership() {
  auto visible = use_state(false);
  return div("flex flex-col", div(visible.get() ? Str("visible") : Str("invisible"),
                                        div("visible")->role("group")->aria("owns", "b")->test_id("owner"))
                        ->role("button"),
                Button({}, "B")->attr("id", "b"),
                Button({.on_click = [visible] { visible.set(!visible.get()); }}, "Toggle"));
}

TEST(ui_a11y_owns_visible_descendant_of_invisible_button) {
  Screen s;
  route(s);
  s.mount(VisibilityOwnership);
  listen(s);
  Element* owner = s.get_by_test_id("owner");
  Element* b = s.get_by_role(Role::Button, "B");
  Element* toggle = s.get_by_role(Role::Button, "Toggle");
  EXPECT(access_first_child(&s.doc, s.doc.root) == owner);
  EXPECT(access_included(&s.doc, owner));
  EXPECT(access_node_at(&s.doc, owner) == owner);
  EXPECT(access_next_sibling(&s.doc, owner) == toggle);
  EXPECT(access_parent(&s.doc, b) == owner);
  EXPECT(access_first_child(&s.doc, owner) == b && access_last_child(&s.doc, owner) == b);
  s.click(toggle);
  EXPECT(!access_included(&s.doc, owner) && !access_node(s.doc.access, owner));
  EXPECT(access_parent(&s.doc, b) == s.doc.root);
  s.click(toggle);
  EXPECT(access_included(&s.doc, owner) && access_node(s.doc.access, owner));
  EXPECT(access_parent(&s.doc, b) == owner);
}

Node* DeepOwnership() {
  auto edits = use_state(0);
  constexpr u32 count = 128;
  Node** leaves = alloc<Node*>(count);
  String ids;
  for (u32 i = 0; i < count; i++) {
    leaves[i] = el(Tag::Button, "")->attr("id", fmt("b%u", i));
    ids.appendf("b%u ", i);
  }
  Node* wrapped = div("", Slice<Node*>(leaves, count));
  for (u32 i = 0; i < 32; i++) wrapped = div("", wrapped);
  return div("flex flex-col", div("")->role("group")->aria("owns", str(ids.str())), wrapped,
                Button({.on_click = [edits] { edits.set(edits.get() + 1); }}, "Edit"),
                txt("", edits.get() == 1 ? Str("Shown") : edits.get() == 2 ? Str("Edited") : Str(" "))->test_id("leaf"));
}

TEST(ui_a11y_owns_unrelated_edit_skips_ids) {
  Screen s;
  route(s);
  s.mount(DeepOwnership);
  iw_test_owns_ids = 0;
  AccessTree* tree = listen(s);
  EXPECT_EQ(iw_test_owns_ids, 128u);
  Element* group = s.get_by_role(Role::Group);
  EXPECT_EQ(access_child_count(&s.doc, group), 128u);
  Element* leaf = s.get_by_test_id("leaf");
  EXPECT(!access_node(tree, leaf));
  for (int step = 0; step < 3; step++) {
    iw_test_owns_ids = 0;
    s.click(s.get_by_role(Role::Button, "Edit"));
    EXPECT((access_node(tree, leaf) != nullptr) == (step != 2));
    if (step == 1) EXPECT(s.get_by_text("Edited"));
    EXPECT_EQ(iw_test_owns_ids, 0u);
    EXPECT_EQ(access_child_count(&s.doc, group), 128u);
  }
}

Node* ClaimedVisibility() {
  auto visible = use_state(false);
  return div("flex flex-col",
                div("")->role("group")->aria("label", "Owner")->aria("owns", "b"),
                div("", Button({}, "B")->attr("id", "b")->aria("hidden", visible.get() ? Str("false") : Str("true")))
                    ->role("group")->aria("label", "Source"),
                Button({.on_click = [visible] { visible.set(!visible.get()); }}, "Toggle"));
}

TEST(ui_a11y_owns_claimed_visibility_notifies_only_owner) {
  Screen s;
  route(s);
  s.mount(ClaimedVisibility);
  Element* toggle = s.get_by_role(Role::Button, "Toggle");
  s.focus(toggle);
  s.act();
  listen(s);
  Element* owner = s.get_by_role(Role::Group, "Owner");
  Element* source = s.get_by_role(Role::Group, "Source");
  EXPECT_EQ(access_child_count(&s.doc, owner), 0u);
  for (int step = 0; step < 2; step++) {
    g_events.clear();
    s.click(toggle);
    EXPECT_EQ(access_child_count(&s.doc, source), 0u);
    EXPECT_EQ(access_child_count(&s.doc, owner), step == 0 ? 1u : 0u);
    EXPECT_EQ(g_events.str(), "children group \"Owner\"; ");
  }
}

Node* ClaimedWrapperVisibility() {
  auto visible = use_state(true);
  return div("flex flex-col",
                div("")->role("group")->aria("label", "Owner")->aria("owns", "b"),
                div("", div(visible.get() ? Str("visible") : Str("invisible"),
                                  el(Tag::Button, "visible", "C"))->role("group")->attr("id", "b"))
                    ->role("group")->aria("label", "Source"),
                Button({.on_click = [visible] { visible.set(!visible.get()); }}, "Toggle"));
}

TEST(ui_a11y_owns_claimed_wrapper_visible_child) {
  Screen s;
  route(s);
  s.mount(ClaimedWrapperVisibility);
  Element* toggle = s.get_by_role(Role::Button, "Toggle");
  s.focus(toggle);
  s.act();
  listen(s);
  Element* owner = s.get_by_role(Role::Group, "Owner");
  Element* source = s.get_by_role(Role::Group, "Source");
  Element* b = access_first_child(&s.doc, owner);
  Element* c = s.get_by_role(Role::Button, "C");
  EXPECT(b && access_parent(&s.doc, c) == b);
  for (int step = 0; step < 2; step++) {
    g_events.clear();
    s.click(toggle);
    EXPECT(access_first_child(&s.doc, owner) == (step ? b : nullptr));
    EXPECT(access_first_child(&s.doc, source) == (step ? nullptr : c));
    EXPECT(access_parent(&s.doc, c) == (step ? b : source));
    EXPECTF(g_events.str() == "children group \"Source\"; children group \"Owner\"; " ||
                g_events.str() == "children group \"Owner\"; children group \"Source\"; ", "%s", g_events.c_str());
  }
}

Node* ChangingOwnership() {
  auto phase = use_state(0);
  i32 p = phase.get();
  return div("flex flex-col",
                div("", p == 6 ? nullptr : div("")->role("group")->aria("label", "Owner")
                               ->aria("owns", p <= 1 ? Str("a b") : p == 2 ? Str("b a") : Str("b missing b a")))
                    ->aria("hidden", p == 0 || p == 4 ? Str("true") : Str("false")),
                div("", p == 8 ? nullptr : Button({}, "A")->attr("id", "a"), Button({}, "B")->attr("id", "b"))
                    ->role("group")->aria("label", "Source"),
                Button({.on_click = [phase] { phase.set(phase.get() + 1); }}, "Next"));
}

TEST(ui_a11y_owns_reachable_order_and_events) {
  Screen s;
  route(s);
  s.mount(ChangingOwnership);
  listen(s);
  s.act();
  const Document* d = &s.doc;
  Element* a = s.get_by_role(Role::Button, "A");
  Element* b = s.get_by_role(Role::Button, "B");
  Element* source = s.get_by_role(Role::Group, "Source");
  Element* next = s.get_by_role(Role::Button, "Next");
  auto pair = [&](Element* parent, Element* first, Element* last) {
    Element* kids[100] = {};
    EXPECT_EQ(children_both_ways(d, parent, kids), 2u);
    EXPECT(kids[0] == first && kids[1] == last);
    EXPECT(access_parent(d, first) == parent && access_parent(d, last) == parent);
  };
  pair(d->root, source, next);
  pair(source, a, b);
  s.click(next);
  Element* owner = s.get_by_role(Role::Group, "Owner");
  EXPECT(access_first_child(d, d->root) == owner && access_next_sibling(d, owner) == source);
  pair(owner, a, b);
  EXPECT_EQ(access_child_count(d, source), 0u);
  EXPECT(heard("children group \"Source\"; "));
  g_events.clear();
  s.click(next);
  pair(owner, b, a);
  EXPECT_EQ(g_events.str(), "children group \"Owner\"; ");
  g_events.clear();
  s.click(next);  // duplicate and unresolved tokens leave the effective order alone
  pair(owner, b, a);
  EXPECT_EQ(g_events.str(), "");
  s.click(next);
  pair(d->root, source, next);
  pair(source, a, b);
  EXPECT(heard("children group \"Source\"; "));
  s.click(next);  // show the owner again, then unmount it
  g_events.clear();
  s.click(next);
  pair(source, a, b);
  EXPECT(heard("children group \"Source\"; "));
  s.click(next);  // remount the owner, then unmount an owned child at its original location
  owner = s.get_by_role(Role::Group, "Owner");
  g_events.clear();
  s.click(next);
  EXPECT(access_first_child(d, owner) == b && access_last_child(d, owner) == b);
  EXPECT(heard("children group \"Owner\"; "));
}

// ---------------------------------------------------------------------------------------------
// Actions

Node* Actions() {
  StateHandle<i32> count = use_state(0), value = use_state(50);
  StateHandle<String> text = use_state(String());
  i32 v = value.get();
  return div(
      "flex flex-col gap-2", Button({.on_click = [count] { count.set(count.get() + 1); }}, fmt("Count %d", count.get())),
      Input({.placeholder = "Name"})->on_input([text](Event& e) { text.set(String(e.text)); }),
      txt("", text.get().str().len() ? str(text.get().str()) : Str("empty"))->test_id("echo"),
      div("h-2 w-40")
          ->role("slider")
          ->aria("label", "Volume")
          ->aria("valuemin", "0")
          ->aria("valuemax", "100")
          ->aria("valuenow", fmt("%d", v))
          ->tab_index(0)
          ->on_key_down([value](Event& e) {
            i32 x = value.get();
            if (e.key == Key::Right || e.key == Key::Up) x++;
            else if (e.key == Key::Left || e.key == Key::Down) x--;
            else if (e.key == Key::Home) x = 0;
            else if (e.key == Key::End) x = 100;
            value.set(clamp(x, 0, 100));
          }));
}

TEST(ui_a11y_actions) {
  Screen s;
  route(s);
  s.mount(Actions);
  Element* button = s.get_by_role(Role::Button, "Count 0");
  EXPECT(access_activate(&s.doc, button));
  s.act();
  EXPECT(s.get_by_role(Role::Button, "Count 1"));
  Element* input = s.get_by_placeholder("Name");
  EXPECT(access_set_value(&s.doc, &s.rt.text_input, input, "Ada"));
  s.act();
  EXPECT_EQ(input->text, "Ada");
  EXPECT_EQ(s.get_by_test_id("echo")->text, "Ada");  // Input was dispatched
  Element* slider = s.get_by_role(Role::Slider, "Volume");
  EXPECT(access_set_focus(&s.doc, slider));
  EXPECT(s.doc.focus == slider);
  EXPECT(access_set_range(&s.doc, slider, 55, 1));
  s.act();
  EXPECT_EQ(access_props(&s.doc, slider).range.now, 55.0);
  EXPECT(access_set_range(&s.doc, slider, 0, 1));
  s.act();
  EXPECT_EQ(access_props(&s.doc, slider).range.now, 0.0);
  EXPECT(!access_set_range(&s.doc, button, 3, 1));  // no range
}

Node* SteppedSlider() { return Slider({.step = 5, .default_value = 50, .label = "Gain"}); }

TEST(ui_a11y_set_range_follows_the_step) {
  Screen s;
  route(s);
  s.mount(SteppedSlider);
  Element* slider = s.get_by_role(Role::Slider, "Gain");
  AccessProps p = access_props(&s.doc, slider);
  EXPECT_EQ(p.range.step, 5.0);
  EXPECT(access_set_range(&s.doc, slider, 60, p.range.step));
  s.act();
  EXPECT_EQ(access_props(&s.doc, slider).range.now, 60.0);
  EXPECT(access_set_range(&s.doc, slider, 45, p.range.step));
  s.act();
  EXPECT_EQ(access_props(&s.doc, slider).range.now, 45.0);
}

Node* RtlSlider() { return div("w-64", SteppedSlider())->attr("dir", "rtl"); }

// Right-to-left layouts swap Left and Right on a horizontal slider; setting a value still moves it
// the right way.
TEST(ui_a11y_set_range_right_to_left) {
  Screen s;
  route(s);
  s.mount(RtlSlider);
  Element* slider = s.get_by_role(Role::Slider, "Gain");
  EXPECT(access_set_range(&s.doc, slider, 60, 5));
  s.act();
  EXPECT_EQ(access_props(&s.doc, slider).range.now, 60.0);
  EXPECT(access_set_range(&s.doc, slider, 40, 5));
  s.act();
  EXPECT_EQ(access_props(&s.doc, slider).range.now, 40.0);
}

// A controlled slider only moves when its owner renders the proposal: a key per step proposed 55
// twice for 60. The slider takes the value instead: one proposal, exact.
static u32 g_proposals;
static f32 g_proposed;
Node* ControlledSlider() {
  StateHandle<f32> value = use_state(50.f);
  return Slider({.step = 5,
                     .value = value.get(),
                     .label = "Gain",
                     .on_value_change = [value](f32 v) {
                       g_proposals++;
                       g_proposed = v;
                       value.set(v);
                     }});
}

TEST(ui_a11y_set_range_proposes_the_value_once) {
  Screen s;
  route(s);
  s.mount(ControlledSlider);
  Element* slider = s.get_by_role(Role::Slider, "Gain");
  g_proposals = 0;
  EXPECT(access_set_range(&s.doc, slider, 60, 5));
  EXPECT_EQ(g_proposals, 1u);
  EXPECT_EQ(g_proposed, 60.f);
  s.act();
  EXPECT_EQ(access_props(&s.doc, slider).range.now, 60.0);
  g_proposals = 0;
  EXPECT(access_set_range(&s.doc, slider, 95, 5));  // far: still one
  EXPECT_EQ(g_proposals, 1u);
  EXPECT_EQ(g_proposed, 95.f);
  g_proposals = 0;
  EXPECT(!access_set_range(&s.doc, slider, 120, 5));  // past the maximum: refused, nothing proposed
  EXPECT_EQ(g_proposals, 0u);
}

// A control that only has keys: a move farther than kAccessMaxSteps presses is refused, not cut
// short after that many. It is offered SetRange first (a control that takes it moves exactly).
static u32 g_presses, g_range_requests;
Node* WideSlider() {
  return div("h-2 w-40")
      ->role("slider")
      ->aria("label", "Wide")
      ->aria("valuemin", "-1e21")
      ->aria("valuemax", "1e21")
      ->aria("valuenow", "0")
      ->tab_index(0)
      ->on(EventType::SetRange, [](Event&) { g_range_requests++; })
      ->on_key_down([](Event&) { g_presses++; });
}

TEST(ui_a11y_set_range_refuses_too_many_steps) {
  Screen s;
  route(s);
  s.mount(WideSlider);
  Element* slider = s.get_by_role(Role::Slider, "Wide");
  g_range_requests = g_presses = 0;
  // A distance that is not a number of steps: refused before the focus or any event.
  EXPECT(!access_set_range(&s.doc, slider, 1e20, 1e-300));
  EXPECT(s.doc.focus != slider);
  EXPECT_EQ(g_range_requests, 0u);
  // Too many keys: offered exactly, then refused without a key (and without an i64 conversion).
  EXPECT(!access_set_range(&s.doc, slider, 1000.5, 1));
  EXPECT(!access_set_range(&s.doc, slider, -1000.5, 1));
  EXPECT(!access_set_range(&s.doc, slider, 1e20, 1));
  EXPECT(!access_set_range(&s.doc, slider, -1e20, 1));
  EXPECT_EQ(g_range_requests, 4u);
  EXPECT_EQ(g_presses, 0u);
  EXPECT(access_set_range(&s.doc, slider, 20, 1));
  EXPECT_EQ(g_presses, 20u);
  EXPECT(access_set_range(&s.doc, slider, 1000.25, 1));
  EXPECT_EQ(g_presses, 1020u);
  EXPECT(access_set_range(&s.doc, slider, -1000, 1));
  EXPECT_EQ(g_presses, 2020u);
  EXPECT_EQ(g_range_requests, 7u);
  // A limit is one key at any distance.
  EXPECT(access_set_range(&s.doc, slider, 1e21, 1));
  EXPECT_EQ(g_presses, 2021u);
  EXPECT_EQ(g_range_requests, 8u);
}

// A control that takes SetRange moves exactly at any distance in steps.
Node* WideBuiltinSliders() {
  return div("flex flex-col w-64", Slider({.max = 5000, .label = "Wide"}),
                Slider({.max = 360, .step = 0.1f, .label = "Angle"}));
}

TEST(ui_a11y_set_range_exact_beyond_the_step_limit) {
  Screen s;
  route(s);
  s.mount(WideBuiltinSliders);
  Element* wide = s.get_by_role(Role::Slider, "Wide");
  EXPECT(access_set_range(&s.doc, wide, 2500, 1));
  s.act();
  EXPECT_EQ(access_props(&s.doc, wide).range.now, 2500.0);
  Element* angle = s.get_by_role(Role::Slider, "Angle");
  EXPECT(access_set_range(&s.doc, angle, 200, 0.1));
  s.act();
  EXPECT_NEAR(access_props(&s.doc, angle).range.now, 200.0, 1e-3);
}
// A key press that moves the focus away cancels the action: its release does not go to the
// control that took the focus, and no further key is sent.
static Document* g_redirect_doc;
static Element* g_redirect_to;
static u32 g_other_keys;
Node* RedirectingSlider() {
  return div(
      "flex flex-col",
      div("h-2 w-40")
          ->role("slider")
          ->aria("label", "Volume")
          ->aria("valuemin", "0")
          ->aria("valuemax", "100")
          ->aria("valuenow", "50")
          ->tab_index(0)
          ->on_key_down([](Event&) {
            if (g_redirect_to) focus(g_redirect_doc, g_redirect_to, true);
          }),
      div("h-2 w-40")
          ->role("button")
          ->aria("label", "Other")
          ->tab_index(0)
          ->on_key_down([](Event&) { g_other_keys++; })
          ->on_key_up([](Event&) { g_other_keys++; }));
}

TEST(ui_a11y_set_range_stops_at_a_focus_redirect) {
  Screen s;
  route(s);
  s.mount(RedirectingSlider);
  Element* slider = s.get_by_role(Role::Slider, "Volume");
  g_redirect_doc = &s.doc;
  g_redirect_to = s.get_by_role(Role::Button, "Other");
  g_other_keys = 0;
  EXPECT(!access_set_range(&s.doc, slider, 53, 1));  // three steps: the first key moves the focus
  EXPECT(s.doc.focus == g_redirect_to);
  EXPECT_EQ(g_other_keys, 0u);
  EXPECT(!access_set_range(&s.doc, slider, 100, 1));  // End: one key
  EXPECT_EQ(g_other_keys, 0u);
  g_redirect_to = nullptr;
}

// Scrolling into view runs the containers' Scroll handlers: one that removes the page stops the
// walk (the outer container is not scrolled for an element that is gone).
static Screen* g_scroll_screen;
static u32 g_outer_scrolls;
Node* NestedScrollers() {
  return div("h-40 overflow-auto",
                div("h-20 overflow-auto", div("h-96"), div("h-4")->role("button")->aria("label", "Deep")->tab_index(0))
                    ->on(EventType::Scroll,
                         [](Event&) {
                           if (g_scroll_screen && g_scroll_screen->doc.root) g_scroll_screen->ui.unmount();
                         }),
                div("h-96"))
      ->on(EventType::Scroll, [](Event&) { g_outer_scrolls++; });
}

TEST(ui_a11y_scroll_into_view_stops_when_removed) {
  Screen s;
  route(s);
  s.mount(NestedScrollers);
  Element* deep = s.get_by_role(Role::Button, "Deep");
  REQUIRE(deep);
  g_scroll_screen = &s;
  g_outer_scrolls = 0;
  access_scroll_into_view(deep);
  g_scroll_screen = nullptr;
  EXPECT(!s.doc.root);
  EXPECT_EQ(g_outer_scrolls, 0u);
}

// Revealing a text range scrolls the field: a Scroll handler that removes it ends the reveal, which
// reports nothing shown.
Node* RemovableNotes() {
  return div("p-4", Textarea({.classes = "field-sizing-fixed h-24 min-h-0"})
                           ->aria("label", "Notes")
                           ->on(EventType::Scroll, [](Event&) {
                             if (g_scroll_screen && g_scroll_screen->doc.root) g_scroll_screen->ui.unmount();
                           }));
}

TEST(ui_a11y_text_reveal_stops_when_removed) {
  Screen s;
  route(s);
  s.mount(RemovableNotes);
  Element* notes = s.get_by_role(Role::Textbox, "Notes");
  REQUIRE(notes);
  String lines;
  for (u32 i = 1; i <= 40; i++) lines.appendf("line %u\n", i);
  EXPECT(access_set_value(&s.doc, &s.rt.text_input, notes, lines.str()));
  s.act();
  g_scroll_screen = &s;
  EXPECT(text_field_reveal(&s.rt.text_input, notes, 200, 210, true) == TextReveal::Cancelled);
  g_scroll_screen = nullptr;
  EXPECT(!s.doc.root);
}

// A selection callback that removes the field: the selection change stops there.
TEST(ui_a11y_selection_callback_may_remove_the_field) {
  Screen s;
  route(s);
  s.mount(RemovableNotes);
  Element* notes = s.get_by_role(Role::Textbox, "Notes");
  REQUIRE(notes);
  EXPECT(access_set_value(&s.doc, &s.rt.text_input, notes, "Hello world"));
  s.act();
  TextField* f = text_field(&s.rt.text_input, notes);
  REQUIRE(f);
  Screen* sp = &s;
  f->on_selection_change = [sp] { sp->ui.unmount(); };
  text_field_select(&s.rt.text_input, notes, 0, 5);
  EXPECT(!s.doc.root);
}

// The field goes while its element stays (a Scroll handler releases it): the reveal reports it
// cancelled and scrolls nothing more (the outer container stays where it was).
static Element* g_release_el;
Node* ReleasedNotes() {
  return div("h-40 overflow-auto", div("h-96"),
                Textarea({.classes = "field-sizing-fixed h-24 min-h-0"})
                    ->aria("label", "Notes")
                    ->on(EventType::Scroll,
                         [](Event&) {
                           if (g_scroll_screen && g_release_el) text_input_release(&g_scroll_screen->rt.text_input, g_release_el);
                         }),
                div("h-96"))
      ->on(EventType::Scroll, [](Event&) { g_outer_scrolls++; });
}

TEST(ui_a11y_text_reveal_stops_when_the_field_goes) {
  Screen s;
  route(s);
  s.mount(ReleasedNotes);
  Element* notes = s.get_by_role(Role::Textbox, "Notes");
  REQUIRE(notes);
  String lines;
  for (u32 i = 1; i <= 40; i++) lines.appendf("line %u\n", i);
  EXPECT(access_set_value(&s.doc, &s.rt.text_input, notes, lines.str()));
  s.act();
  g_scroll_screen = &s;
  g_release_el = notes;
  g_outer_scrolls = 0;
  EXPECT(text_field_reveal(&s.rt.text_input, notes, 200, 210, true) == TextReveal::Cancelled);
  g_scroll_screen = nullptr;
  g_release_el = nullptr;
  EXPECT(s.doc.root && !notes->text_field());
  EXPECT_EQ(g_outer_scrolls, 0u);
}

// A selection callback that releases the field, its element staying: the selection change stops
// there (no new field, no change reported for the old one).
TEST(ui_a11y_selection_callback_may_release_the_field) {
  Screen s;
  route(s);
  s.mount(RemovableNotes);
  Element* notes = s.get_by_role(Role::Textbox, "Notes");
  REQUIRE(notes);
  EXPECT(access_set_value(&s.doc, &s.rt.text_input, notes, "Hello world"));
  s.act();
  TextField* f = text_field(&s.rt.text_input, notes);
  REQUIRE(f);
  TextInput* ti = &s.rt.text_input;
  f->on_selection_change = [ti, notes] { text_input_release(ti, notes); };
  u32 changes = 0;
  Fn<void(Element*)> inner = ti->changed;
  ti->changed = [&changes, &inner](Element* el) {
    changes++;
    if (inner) inner(el);
  };
  text_field_select(ti, notes, 0, 5);
  ti->changed = inner;
  EXPECT(!notes->text_field());
  EXPECT_EQ(changes, 0u);
}

// A press whose selection callback releases the field: the press stops there (no caret for the
// old field, no drag of the element; the element gets a new field later, as focused fields do).
TEST(ui_a11y_press_stops_when_the_selection_callback_releases_the_field) {
  Screen s;
  route(s);
  s.mount(RemovableNotes);
  Element* notes = s.get_by_role(Role::Textbox, "Notes");
  REQUIRE(notes);
  EXPECT(access_set_value(&s.doc, &s.rt.text_input, notes, "Hello world"));
  s.focus(notes);
  TextInput* ti = &s.rt.text_input;
  text_field_select(ti, notes, 0, 0);
  TextField* f = text_field(ti, notes);
  REQUIRE(f);
  u32 released = 0;
  f->on_selection_change = [ti, notes, &released] {
    released++;
    text_input_release(ti, notes);
  };
  Rect r = s.box(notes);
  s.pointer_down({r.x1 - 4, r.y1 - 4});
  EXPECT_EQ(released, 1u);
  EXPECT(ti->drag != notes);
  ti->drag = nullptr;
  s.pointer_up({r.x1 - 4, r.y1 - 4});
}

// A selection callback that destroys the whole runtime (heap-owned: here in a buffer it then
// overwrites): nothing writes to the dead runtime after it.
alignas(Screen) static u8 g_dead_screen[sizeof(Screen)];
TEST(ui_a11y_selection_callback_may_destroy_the_runtime) {
  Screen* sp = new (g_dead_screen) Screen;
  route(*sp);
  sp->mount(RemovableNotes);
  Element* notes = sp->get_by_role(Role::Textbox, "Notes");
  TextInput* ti = &sp->rt.text_input;
  TextField* f = notes ? text_field(ti, notes) : nullptr;
  if (!f) {
    sp->~Screen();
    REQUIRE(f);
  }
  EXPECT(access_set_value(&sp->doc, ti, notes, "Hello world"));
  sp->act();
  f->on_selection_change = [sp] {
    Screen* p = sp;  // the callback goes with the runtime
    p->~Screen();
    memset((void*)p, 0xDD, sizeof(Screen));
  };
  text_field_select(ti, notes, 0, 5);
  u32 written = 0;
  for (u8 b : g_dead_screen) written += b != 0xDD;
  EXPECT_EQ(written, 0u);
}

// The runtime in g_dead_screen with Notes focused and holding 40 lines, the caret at the start
// (null: no field).
static TextField* dying_notes(Screen* sp, Element** notes) {
  route(*sp);
  sp->mount(RemovableNotes);
  *notes = sp->get_by_role(Role::Textbox, "Notes");
  TextInput* ti = &sp->rt.text_input;
  String lines;
  for (u32 i = 1; i <= 40; i++) lines.appendf("line %u\n", i);
  if (!*notes || !access_set_value(&sp->doc, ti, *notes, lines.str())) return nullptr;
  sp->focus(*notes);
  text_field_select(ti, *notes, 0, 0);
  sp->act();
  return text_field(ti, *notes);
}
static void destroy_screen(Screen* p) {
  p->~Screen();
  memset((void*)p, 0xDD, sizeof(Screen));
}
static u32 dead_screen_writes() {
  u32 written = 0;
  for (u8 b : g_dead_screen) written += b != 0xDD;
  return written;
}

// The same through the event path: the press's selection callback destroys the runtime, and the
// event returns without writing to it.
TEST(ui_a11y_press_may_destroy_the_runtime) {
  Screen* sp = new (g_dead_screen) Screen;
  Element* notes = nullptr;
  TextField* f = dying_notes(sp, &notes);
  if (!f) {
    sp->~Screen();
    REQUIRE(f);
  }
  TextInput* ti = &sp->rt.text_input;
  Rect r = sp->box(notes);
  f->on_selection_change = [sp] { destroy_screen(sp); };
  platform::Event e{};
  e.kind = platform::EventKind::MouseDown;
  e.button = platform::MouseButton::Left;
  e.clicks = 1;
  e.pos = {r.x1 - 4, r.y1 - 4};
  EventResult res{};
  res.target = notes;
  text_input_event(ti, e, res);
  EXPECT_EQ(dead_screen_writes(), 0u);
}

// A drag held past the field's edge: the autoscroll's selection callback destroys the runtime, and
// the frame returns without writing to it.
TEST(ui_a11y_autoscroll_may_destroy_the_runtime) {
  Screen* sp = new (g_dead_screen) Screen;
  Element* notes = nullptr;
  TextField* f = dying_notes(sp, &notes);
  if (!f) {
    sp->~Screen();
    REQUIRE(f);
  }
  TextInput* ti = &sp->rt.text_input;
  Rect r = sp->box(notes);
  sp->pointer_down({r.x0 + 8, r.y0 + 8});
  sp->pointer_move({r.x0 + 8, r.y1 + 40});
  if (!ti->scroll_at || ti->drag != notes) {
    sp->~Screen();
    REQUIRE(ti->scroll_at);
  }
  f->on_selection_change = [sp] { destroy_screen(sp); };
  sp->clock += 1'000'000'000;
  text_input_frame(ti);
  EXPECT_EQ(dead_screen_writes(), 0u);
}

// Through Runtime::input and Runtime::frame themselves (what a window calls): the runtime goes in
// a handler, and neither touches it after.
static Screen* g_dying_screen;
static Node* ClosingButton() {
  return Button({.on_click = [] { destroy_screen(g_dying_screen); }}, "Close");
}
static platform::Event mouse_event(platform::EventKind kind, V2 pos) {
  platform::Event e{};
  e.kind = kind;
  e.button = platform::MouseButton::Left;
  e.clicks = 1;
  e.pos = pos;
  return e;
}

TEST(ui_a11y_click_may_destroy_the_runtime_in_input) {
  Screen* sp = g_dying_screen = new (g_dead_screen) Screen;
  route(*sp);
  sp->mount(ClosingButton);
  Element* button = sp->get_by_role(Role::Button, "Close");
  if (!button) {
    sp->~Screen();
    REQUIRE(button);
  }
  Rect r = sp->box(button);
  V2 at = {(r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2};
  sp->rt.input(mouse_event(platform::EventKind::MouseDown, at));
  sp->rt.input(mouse_event(platform::EventKind::MouseUp, at));
  EXPECT_EQ(dead_screen_writes(), 0u);
}

TEST(ui_a11y_press_may_destroy_the_runtime_in_input) {
  Screen* sp = new (g_dead_screen) Screen;
  Element* notes = nullptr;
  TextField* f = dying_notes(sp, &notes);
  if (!f) {
    sp->~Screen();
    REQUIRE(f);
  }
  Rect r = sp->box(notes);
  f->on_selection_change = [sp] { destroy_screen(sp); };
  sp->rt.input(mouse_event(platform::EventKind::MouseDown, {r.x0 + 12, r.y1 - 12}));
  EXPECT_EQ(dead_screen_writes(), 0u);
}

TEST(ui_a11y_autoscroll_may_destroy_the_runtime_in_frame) {
  Screen* sp = new (g_dead_screen) Screen;
  Element* notes = nullptr;
  TextField* f = dying_notes(sp, &notes);
  if (!f) {
    sp->~Screen();
    REQUIRE(f);
  }
  TextInput* ti = &sp->rt.text_input;
  Rect r = sp->box(notes);
  sp->pointer_down({r.x0 + 8, r.y0 + 8});
  sp->pointer_move({r.x0 + 8, r.y1 + 40});
  if (!ti->scroll_at || ti->drag != notes) {
    sp->~Screen();
    REQUIRE(ti->scroll_at);
  }
  f->on_selection_change = [sp] { destroy_screen(sp); };
  sp->clock += 1'000'000'000;
  sp->rt.frame(nullptr);
  EXPECT_EQ(dead_screen_writes(), 0u);
}

// A press whose `changed` observer releases the field (the selection callback did nothing): the
// press stops there, it does not go on with the freed field (no caret, no drag).
TEST(ui_a11y_press_stops_when_the_observer_releases_the_field) {
  Screen s;
  route(s);
  s.mount(RemovableNotes);
  Element* notes = s.get_by_role(Role::Textbox, "Notes");
  REQUIRE(notes);
  EXPECT(access_set_value(&s.doc, &s.rt.text_input, notes, "Hello world"));
  s.focus(notes);
  TextInput* ti = &s.rt.text_input;
  text_field_select(ti, notes, 0, 0);
  s.act();
  REQUIRE(text_field(ti, notes));
  u32 released = 0;
  Fn<void(Element*)> inner = ti->changed;
  ti->changed = [&released, &inner, ti, notes](Element* el) {
    if (inner) inner(el);
    if (el == notes && notes->text_field() && !released++) text_input_release(ti, notes);
  };
  Rect r = s.box(notes);
  s.pointer_down({r.x1 - 4, r.y1 - 4});
  ti->changed = inner;
  EXPECT_EQ(released, 1u);
  EXPECT(ti->drag != notes);
  ti->drag = nullptr;
  s.pointer_up({r.x1 - 4, r.y1 - 4});
}

// A drag held below a text area scrolls it; the Scroll handler releases the field: the drag ends
// there, the autoscroll does not extend the freed field's selection.
Node* ScrollReleasedNotes() {
  return div("p-4", Textarea({.classes = "field-sizing-fixed h-24 min-h-0"})
                           ->aria("label", "Notes")
                           ->on(EventType::Scroll, [](Event&) {
                             if (g_scroll_screen && g_release_el) text_input_release(&g_scroll_screen->rt.text_input, g_release_el);
                           }));
}

TEST(ui_a11y_autoscroll_stops_when_scrolling_releases_the_field) {
  Screen s;
  route(s);
  s.mount(ScrollReleasedNotes);
  Element* notes = s.get_by_role(Role::Textbox, "Notes");
  REQUIRE(notes);
  String lines;
  for (u32 i = 1; i <= 40; i++) lines.appendf("line %u\n", i);
  EXPECT(access_set_value(&s.doc, &s.rt.text_input, notes, lines.str()));
  s.focus(notes);
  TextInput* ti = &s.rt.text_input;
  text_field_select(ti, notes, 0, 0);
  s.act();
  Rect r = s.box(notes);
  s.pointer_down({r.x0 + 8, r.y0 + 8});
  s.pointer_move({r.x0 + 8, r.y1 + 40});
  REQUIRE(ti->drag == notes && ti->scroll_at);
  g_scroll_screen = &s;
  g_release_el = notes;
  s.advance(200);
  g_scroll_screen = nullptr;
  g_release_el = nullptr;
  EXPECT(ti->drag != notes);
  EXPECT_EQ(ti->scroll_at, 0u);
  s.pointer_up({r.x0 + 8, r.y1 + 40});
}

// Setting the value selects it all first; a selection callback that releases the field (its
// element staying) cancels the set: nothing is appended to a field made again.
TEST(ui_a11y_set_value_fails_when_selecting_releases_the_field) {
  Screen s;
  route(s);
  s.mount(RemovableNotes);
  Element* notes = s.get_by_role(Role::Textbox, "Notes");
  REQUIRE(notes);
  TextInput* ti = &s.rt.text_input;
  EXPECT(access_set_value(&s.doc, ti, notes, "Hello world"));
  s.act();
  TextField* f = text_field(ti, notes);
  REQUIRE(f);
  f->on_selection_change = [ti, notes] { text_input_release(ti, notes); };
  EXPECT(!access_set_value(&s.doc, ti, notes, "Bye"));
  s.act();
  TextField* now = text_field(ti, notes);
  REQUIRE(now);
  Str v(now->edit.value.buf.data, now->edit.value.len());
  EXPECT(v.len() < 3 || !(sub(v, v.len() - 3, 3) == Str("Bye")));  // not appended
}

Node* ProgressBesideSlider() {
  return div("flex flex-col", Progress({.value = 30}), SteppedSlider());
}

// A progress bar is read-only: writing it changes nothing, not even the focused slider the range
// keys would reach.
TEST(ui_a11y_set_range_refuses_a_progress_bar) {
  Screen s;
  route(s);
  s.mount(ProgressBesideSlider);
  Element* bar = s.get_by_role(Role::ProgressBar);
  Element* slider = s.get_by_role(Role::Slider, "Gain");
  EXPECT(access_set_focus(&s.doc, slider));
  EXPECT(!access_set_range(&s.doc, bar, 60, 1));
  EXPECT(!access_set_range(&s.doc, bar, 100, 1));  // the maximum: End
  s.act();
  EXPECT_EQ(access_props(&s.doc, slider).range.now, 50.0);
  EXPECT_EQ(access_props(&s.doc, bar).range.now, 30.0);
  EXPECT(s.doc.focus == slider);
}

// ---------------------------------------------------------------------------------------------
// Cost

static bool any_access_bits(const Element* el) {
  if ((el->dirty & (DirtyAccess | DirtyAccessBelow | DirtyAccessKids)) || el->access) return true;
  for (const Element* c = el->first; c; c = c->next)
    if (any_access_bits(c)) return true;
  return false;
}

TEST(ui_a11y_costs_nothing_without_a_tree) {
  Screen s;
  route(s);
  s.mount(EventsApp);
  s.click(s.get_by_role(Role::Button, "Menu"));
  s.type(s.get_by_placeholder("Type"), "x");
  EXPECT(!s.doc.access);
  EXPECT(!any_access_bits(s.doc.root));
  EXPECT_EQ(s.rt.stats.access_ms, 0.0);
  // Enabled, then disabled: nothing stays behind.
  access_enable(&s.doc, &s.rt.text_input);
  s.click(s.get_by_role(Role::Button, "Menu"));
  access_disable(&s.doc);
  EXPECT(!any_access_bits(s.doc.root));
  EXPECT(!s.rt.pending());
}

static u32 count_of(Str what) {
  u32 n = 0;
  for (isize at = find(g_events.str(), what); at >= 0; at = find(g_events.str(), what, (usize)at + 1)) n++;
  return n;
}

// While nobody listens (AccessTree::listening), frames do no accessibility work at all: changes
// only leave dirty bits. A client's question catches the tree up without events; once someone
// listens again, only the changes made since are reported.
TEST(ui_a11y_nobody_listening_does_no_work) {
  Screen s;
  route(s);
  s.mount(EventsApp);
  AccessTree* t = listen(s);
  bool on = true;
  t->listening = [&on] { return on ? AccessHears::All : AccessHears::Nothing; };
  s.act();
  s.click(s.get_by_role(Role::Checkbox, "Accept"));
  EXPECTF(heard("toggle checkbox \"Accept\"; "), "%s", g_events.c_str());

  on = false;  // the client left
  g_events.clear();
  u64 work = t->stats.work, skipped = t->stats.skipped;
  for (i32 i = 0; i < 5; i++) {
    String clicked;
    clicked.appendf("Clicked %d", i);
    s.click(s.get_by_role(Role::Button, "Menu"));
    s.click(s.get_by_role(Role::Button, clicked.str()));
    s.type(s.get_by_placeholder("Type"), "ab");
  }
  s.advance(1000);
  EXPECT_EQ(t->stats.work, work);
  EXPECT_EQ(g_events.str(), "");
  EXPECT(t->stats.skipped > skipped + 10);
  EXPECT(t->asleep);

  // A client asks: the nodes are current (the menu is open), and nothing is reported.
  access_sync(&s.doc);
  EXPECT(!t->asleep);
  EXPECT(t->stats.work > work);
  EXPECT_EQ(t->stats.syncs, 1ull);
  EXPECT(access_node(t, s.get_by_role(Role::Menu)));
  EXPECT(t->focus && t->focus->el == s.get_by_placeholder("Type"));
  EXPECT_EQ(g_events.str(), "");

  // Asleep again, then someone listens without asking first: the first frame catches up quietly.
  s.click(s.get_by_role(Role::Checkbox, "Accept"));
  EXPECT_EQ(g_events.str(), "");
  on = true;
  s.click(s.get_by_role(Role::Button, "Clicked 5"));
  EXPECTF(heard("name button \"Clicked 6\"; ") && !heard("toggle") && !heard("menu"), "%s", g_events.c_str());
}

// A sleeping tree costs rendering nothing: the marks it keeps while asleep stay off the elements,
// so after 1,000 rows changed asleep, one row's change examines the dirty-list entries it would
// without a tree (not the 1,000 left behind), and waking still brings the nodes up to date.
static u32 g_row_ids[1000];
static StateHandle<i32> g_rows_all, g_rows_one;

Node* RowsApp() {
  g_rows_all = use_state(0);
  g_rows_one = use_state(0);
  Str cls = (g_rows_all.get() & 1) ? Str("p-1") : Str("p-2");
  i32 one = g_rows_one.get();
  return div("flex flex-col", map(Slice<const u32>{g_row_ids, 1000}, [&](const u32& id) {
    Node* row = div(cls, id ? fmt("Row %u", id) : fmt("First %d", one))->key(id);
    return id ? row : row->role("button");
  }));
}

static u64 examined_after_sleeping(bool tree) {
  for (u32 i = 0; i < 1000; i++) g_row_ids[i] = i;
  Screen s;
  route(s);
  s.mount(RowsApp);
  AccessTree* t = nullptr;
  bool on = false;
  if (tree) {
    t = listen(s);
    t->listening = [&on] { return on ? AccessHears::All : AccessHears::Nothing; };
  }
  s.act();
  g_rows_all.set(1);
  s.act();
  g_rows_all.set(2);
  s.act();
  u64 before = dom_detail::dirty_examined;
  g_rows_one.set(1);
  s.act();
  u64 n = dom_detail::dirty_examined - before;
  if (t) {
    EXPECT(t->asleep);
    EXPECT(!(s.doc.root->dirty & (DirtyAccess | DirtyAccessBelow | DirtyAccessKids)));
    // A client asks: the kept marks bring the button's name up to date ("First 1"), so going back
    // to "First 0" is news.
    access_sync(&s.doc);
    EXPECT(!t->asleep);
    EXPECT_EQ(t->dormant.len, 0u);
    on = true;
    g_events.clear();
    g_rows_one.set(0);
    s.act();
    EXPECTF(heard("name button \"First 0\"; "), "%s", g_events.c_str());
  }
  return n;
}

TEST(ui_a11y_sleeping_tree_costs_rendering_nothing) {
  u64 without = examined_after_sleeping(false);
  u64 with = examined_after_sleeping(true);
  EXPECTF(with == without, "examined %llu entries with a sleeping tree, %llu without", (unsigned long long)with,
          (unsigned long long)without);
  EXPECTF(without < 20, "%llu", (unsigned long long)without);
}

// One event per node and type in a frame, and a subtree that appears is one Children event on its
// parent (its own nodes' changes are not news: clients read them as they are).
TEST(ui_a11y_events_coalesce) {
  Screen s;
  route(s);
  s.mount(EventsApp);
  listen(s);
  s.act();
  s.click(s.get_by_role(Role::Button, "Menu"));
  EXPECTF(heard("menu-opened menu; "), "%s", g_events.c_str());
  EXPECTF(count_of("children") == 1, "%s", g_events.c_str());
  g_events.clear();
  s.click(s.get_by_role(Role::Button, "Update"));
  s.type(s.get_by_placeholder("Type"), "abc");
  s.click(s.get_by_role(Role::Checkbox, "Accept"));
  EXPECTF(g_repeats == 0, "%u repeats: %s", g_repeats, g_events.c_str());
}

TEST(ui_a11y_disable_unmount_and_destroy_runtime_no_uaf) {
  // Unmount and re-enter access_disable inside release_platform during access_disable while other
  // live nodes, dirty root bits, and dormant marks exist.
  {
    Screen s;
    route(s);
    s.mount(Basics);
    AccessTree* t = access_enable(&s.doc, &s.rt.text_input);
    Element* save = s.get_by_role(Role::Button, "Save");
    Element* add = s.get_by_role(Role::Button, "Add");
    REQUIRE(save && add);
    AccessNode* n_root = access_node_make(t, s.doc.root);
    AccessNode* n_save = access_node_make(t, save);
    AccessNode* n_add = access_node_make(t, add);
    REQUIRE(n_root && n_save && n_add);
    n_root->platform = (void*)1;
    n_save->platform = (void*)2;
    n_add->platform = (void*)3;
    access_mark_dormant(t, add, DirtyAccess);
    mark_dirty(add, DirtyAccess);
    struct Ctx {
      Screen* s;
      u32 released = 0;
      bool unmounted = false;
    } ctx{&s};
    t->release_platform = [&ctx](AccessNode*) {
      ctx.released++;
      if (!ctx.unmounted) {
        ctx.unmounted = true;
        access_disable(&ctx.s->doc);  // reentrant disable must be a no-op
        ctx.s->ui.unmount();
      }
    };
    access_disable(&s.doc);
    EXPECT(ctx.unmounted);
    EXPECT_EQ(ctx.released, 3u);
    EXPECT(!s.doc.root);
    EXPECT(!s.doc.access);
  }
  // Destroy Runtime inside release_platform during access_disable.
  {
    Runtime* rt = heap_new<Runtime>();
    rt->resize({400, 300}, 1);
    rt->mount(Basics);
    rt->frame(nullptr);
    AccessTree* t = access_enable(&rt->doc, &rt->text_input);
    Element* root = rt->doc.root;
    Element* first_btn = nullptr;
    Element* second_btn = nullptr;
    for (Element* e = root; e;) {
      if (access_role(e) == Role::Button) {
        if (!first_btn) first_btn = e;
        else if (!second_btn) second_btn = e;
      }
      if (e->first) e = e->first;
      else {
        while (e && !e->next) e = e->parent;
        if (e) e = e->next;
      }
    }
    REQUIRE(root && first_btn && second_btn);
    AccessNode* n0 = access_node_make(t, root);
    AccessNode* n1 = access_node_make(t, first_btn);
    AccessNode* n2 = access_node_make(t, second_btn);
    REQUIRE(n0 && n1 && n2);
    n0->platform = (void*)1;
    n1->platform = (void*)2;
    n2->platform = (void*)3;
    access_mark_dormant(t, second_btn, DirtyAccess);
    mark_dirty(second_btn, DirtyAccess);
    struct Ctx {
      Runtime** rt;
      u32 released = 0;
    } ctx{&rt};
    t->release_platform = [&ctx](AccessNode*) {
      ctx.released++;
      if (*ctx.rt) {
        Runtime* dying = *ctx.rt;
        *ctx.rt = nullptr;
        heap_delete(dying);
      }
    };
    access_disable(&rt->doc);
    EXPECT(!rt);
    EXPECT_EQ(ctx.released, 3u);
  }
}

static StateHandle<bool> g_hide_dead_batch;
static Node* HideDeadBatchApp() {
  StateHandle<bool> hide = use_state(false);
  g_hide_dead_batch = hide;
  return div("", hide.get() ? nullptr : el(Tag::Button, "", "Gone0"),
                hide.get() ? nullptr : el(Tag::Button, "", "Gone1"), hide.get() ? nullptr : el(Tag::Button, "", "Gone2"),
                el(Tag::Button, "", "Keep"));
}

TEST(ui_a11y_free_dead_reentrant_disable_destroys_bridge_no_uaf) {
  Screen s;
  route(s);
  s.mount(HideDeadBatchApp);
  AccessTree* t = access_enable(&s.doc, &s.rt.text_input);
  Element* g0 = s.get_by_role(Role::Button, "Gone0");
  Element* g1 = s.get_by_role(Role::Button, "Gone1");
  Element* g2 = s.get_by_role(Role::Button, "Gone2");
  Element* keep = s.get_by_role(Role::Button, "Keep");
  REQUIRE(g0 && g1 && g2 && keep);
  struct FakeBridge {
    Document* doc = nullptr;
    u32* released_out = nullptr;
    bool armed = true;
    u32 live_handles = 0;
  };
  u32 released = 0;
  FakeBridge* bridge = heap_new<FakeBridge>();
  bridge->doc = &s.doc;
  bridge->released_out = &released;
  AccessNode* nodes[] = {access_node_make(t, g0), access_node_make(t, g1), access_node_make(t, g2), access_node_make(t, keep)};
  for (AccessNode* n : nodes) {
    REQUIRE(n);
    n->platform = bridge;
    bridge->live_handles++;
  }
  t->release_platform = [](AccessNode* n) {
    auto* b = (FakeBridge*)n->platform;
    if (!b) return;
    n->platform = nullptr;
    b->live_handles--;
    (*b->released_out)++;
    if (b->armed) {
      b->armed = false;
      access_disable(b->doc);
      // Every remaining dead and live handle must have been released before access_disable returned.
      EXPECT_EQ(b->live_handles, 0u);
      heap_delete(b);
    }
  };
  g_hide_dead_batch.set(true);
  s.rt.frame(nullptr);
  EXPECT_EQ(released, 4u);
  EXPECT(!s.doc.access);
}

}  // namespace iw::ui::test_a11y
