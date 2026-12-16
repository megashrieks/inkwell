// The playground app (apps/playground) on the testing toolkit: the shell and every section render
// (components with their stories and gallery pages, primitives, the class editor), live props
// change what they preview, the tools work (the inspector picks and follows its element, the
// event log records the page's events and not its own, damage flashes erase themselves, the HUD
// shows frames without asking for any), the theme and DPI switches apply, and the app goes idle.
#include "test.h"
#include "codec/png.h"
#include "ui/testing.h"
#include "ui/runtime_frame_batch.h"

#include "platform/fs.h"
#if IW_OS_WINDOWS
extern "C" __declspec(dllimport) void __stdcall Sleep(unsigned long);
#else
#include <unistd.h>
#endif

#include "../apps/playground/app.h"
#include "../apps/playground/screenshot.h"
#include "../apps/playground/smoke.h"

namespace iw::test_playground {

using namespace iw::ui;
using namespace iw::ui::testing;
using playground::Tools;

ui::Router* g_router = nullptr;
Tools* g_tools = nullptr;
Node* PlaygroundRoot() { return playground::Playground(playground::PlaygroundProps{g_router, g_tools}); }

// The playground mounted on a screen. The tools and the router outlive the screen (declared first).
struct Fixture {
  Tools tools;
  ui::Router router;
  Screen s;
  // fail_on_unknown_classes = false for tests that type unknown classes on purpose (the class editor).
  explicit Fixture(Str path = "/", V2 viewport = {1440, 900}, bool fail_on_unknown_classes = true)
      : router(playground::routes::kTable, {.initial = path}),
        s(ScreenOptions{.viewport = viewport, .fail_on_unknown_classes = fail_on_unknown_classes}) {
    s.on_error = [](const char* m) { iw::test::fail(__FILE__, __LINE__, "%s", m); };
    // The fake clock starts at the real one: scroll_to (what the screen's clicks scroll with) shows
    // the overlay scrollbars until time_ns() + 600 ms, a wake-up advance() can then reach.
    s.clock = time_ns();
    playground::tools_attach(&tools, &s.rt);
    g_router = &router;
    g_tools = &tools;
    s.rt.theme.set_mode(ThemeMode::Light);
    s.mount(PlaygroundRoot);
  }
  void go(Str path) {
    router.navigate(path);
    s.act();
  }
  // Idle once the scrollbars of programmatic scrolls faded: nothing pending, no wake-up.
  bool idle() {
    u64 real = time_ns();
    s.advance(1000 + (real > s.clock ? (f64)(real - s.clock) * 1e-6 : 0));
    bool ok = !s.rt.pending() && s.rt.wake_at() == 0;
    if (!ok) {
      u64 due = 0;
      bool timer = s.ui.next_timer(&due);
      printf("  busy: render %d effects %d root dirty %d text %d timer %d (in %.1f ms) paint wake %llu anim wake %llu wake %llu now %llu\n",
             (int)s.ui.needs_render(), (int)s.ui.has_effects(), s.doc.root ? (int)s.doc.root->dirty : -1,
             (int)text_input_pending(&s.rt.text_input), (int)timer, timer ? (f64)(i64)(due - s.rt.now()) * 1e-6 : 0.0,
             (unsigned long long)s.rt.stats.paint.wake_at, (unsigned long long)s.rt.anim_wake_at(), (unsigned long long)s.rt.wake_at(),
             (unsigned long long)s.rt.now());
    }
    return ok;
  }
  Element* nav() { return s.get_by_role(Role::Navigation, "Sections"); }
};

bool has_class(const Element* el, Str token) {
  Str c = el ? el->classes.str() : Str();
  for (usize i = 0; i < c.len();) {
    usize j = i;
    while (j < c.len() && c[j] != ' ') j++;
    if (Str(c.ptr + i, j - i) == token) return true;
    i = j + 1;
  }
  return false;
}

String text_of(const Element* el) { return el ? text_content(el) : String(); }

// Elements of the subtree with this data-testid.
u32 count_test_id(const Element* el, Str id) {
  u32 n = 0;
  if (const Attr* a = find_attr(el, "data-testid"); a && a->value == id) n++;
  for (const Element* c = el->first; c; c = c->next) n += count_test_id(c, id);
  return n;
}

// The link with this name whose href ends with the path: a component page and a primitive page can
// share a title (the gallery's Typography and the primitives' Typography).
Element* link_to(const Queries& q, Str name, Str path) {
  for (Element* el : q.get_all_by_role(Role::Link, name))
    if (const Attr* href = find_attr(el, "href"); href && ends_with(href->value, path)) return el;
  return nullptr;
}

// The sidebar lists every component page of the gallery, every primitive and the class editor;
// the overview renders and the app goes idle.
TEST(playground_shell_lists_every_section) {
  Fixture f;
  Queries nav = f.s.within(f.nav());
  u32 components = 0;
  for (const gallery::NavItem& it : gallery::kNavItems) {
    if (it.route->index) continue;
    Element* link = link_to(nav, it.route->title, it.route->path);
    REQUIRE(link);
    EXPECT(starts_with(find_attr(link, "href")->value, "/components/"));
    components++;
  }
  EXPECT(components >= 14);
  for (const playground::SectionLink& sl : playground::kPrimitives) EXPECT(link_to(nav, sl.title, sl.to));
  EXPECT(nav.get_by_role(Role::Link, "Class editor"));
  EXPECT(f.s.get_by_role(Role::Heading, "inkwell playground"));
  EXPECT(f.idle());
  // A sidebar link goes to its page.
  f.s.click(link_to(nav, "Typography", "/primitives/typography"));
  EXPECT_EQ(f.router.location().path, "/primitives/typography");
  EXPECT(f.s.get_by_role(Role::Heading, "Typography and text"));
}

// Every component page shows its gallery page, under its story when it has one.
TEST(playground_component_pages_show_story_and_gallery_examples) {
  Fixture f;
  for (const gallery::NavItem& it : gallery::kNavItems) {
    if (it.route->index) continue;
    String path;
    path.appendf("/components/%.*s", (int)it.route->path.len(), it.route->path.ptr);
    f.go(path.str());
    Element* pg = f.s.query_by_test_id("component-page");
    EXPECTF(pg, "%s: no component page", path.c_str());
    if (!pg) continue;
    EXPECTF(f.s.within(pg).query_all_by_role(Role::Heading, it.route->title).len > 0, "%s: no title", path.c_str());
    bool story = playground::find_story(it.route->path) != nullptr;
    EXPECTF((count_test_id(pg, "story-preview") > 0) == story, "%s: story %d", path.c_str(), (int)story);
    EXPECTF(pg->child_count == 2 && pg->last->child_count > 0, "%s: no gallery page", path.c_str());
  }
  // The playground's own component pages: the story alone.
  for (const playground::ExtraComponent& c : playground::kExtraComponents) {
    String path;
    path.appendf("/components/%.*s", (int)c.path.len(), c.path.ptr);
    f.go(path.str());
    Element* pg = f.s.query_by_test_id("component-page");
    EXPECTF(pg && count_test_id(pg, "story-preview") == 1, "%s: no story", path.c_str());
    EXPECTF(f.s.query_by_role(Role::Heading, c.title), "%s: no title", path.c_str());
  }
  f.go("/components/nothing-here");
  EXPECT(f.s.get_by_role(Role::Heading, "Nothing here"));
}

// fs::list's results, posted to a queue of our own (not the platform loop) the test drains.
Mutex g_posts_lock;
Array<Fn<void()>> g_posts;
void queue_post(Fn<void()> task) {
  MutexLock hold(g_posts_lock);
  g_posts.push(task);
}

void pause_ms() {
#if IW_OS_WINDOWS
  Sleep(1);
#else
  usleep(1000);
#endif
}

bool drain_posts() {
  Array<Fn<void()>> run;
  {
    MutexLock hold(g_posts_lock);
    swap(run, g_posts);
  }
  for (Fn<void()>& task : run) task();
  return run.len > 0;
}

// Saves and restores fs::g_fs_test_post across the test (including early REQUIRE return) and
// settles any active listing before giving the dispatch hook back to earlier headless fs tests.
struct PrivateFsPost {
  IwTestFsPost saved = iw_test_fs_get_post();
  fs::Listing* listing = nullptr;
  PrivateFsPost() { fs::test_set_post(queue_post); }
  ~PrivateFsPost() {
    if (listing) fs::list_close(listing);
    u64 end = time_ns() + test::kWatchdogNs;
    while (!fs::idle() && time_ns() < end) {
      if (!drain_posts() && !fs::idle()) pause_ms();
    }
    fs::test_set_post(saved);
    MutexLock hold(g_posts_lock);
    g_posts.clear();
  }
};

// Every header of src/ui/components (listed: the tests run in the repository's root) is shown by a
// component page (or is internal), and every such page has a story: a component added to the
// library without one fails here.
TEST(playground_every_component_header_has_a_story) {
  Array<String> names;
  bool done = false;
  fs::ListResult result;
  {
    PrivateFsPost post;
    post.listing = fs::list({.path = "src/ui/components",
                             .details = false,
                             .on_batch =
                                 [&](fs::Listing*, Slice<const fs::Entry> batch) {
                                   for (const fs::Entry& e : batch) names.push(String(e.name()));
                                 },
                             .on_done =
                                 [&](fs::Listing*, const fs::ListResult& r) {
                                   result = r;
                                   done = true;
                                 }});
    u64 end = time_ns() + test::kWatchdogNs;
    while (!done && time_ns() < end) {
      if (!drain_posts() && !done) pause_ms();
    }
  }
  REQUIRE(done && result.error == fs::Error::None);
  u32 headers = 0;
  for (const String& n : names) {
    Str name = n.str();
    if (!ends_with(name, ".h")) continue;
    headers++;
    Str base = sub(name, 0, name.len() - 2);
    bool covered = false;
    for (const playground::HeaderPage& h : playground::kHeaderPages) covered |= h.header == base;
    for (Str internal : playground::kInternalHeaders) covered |= internal == base;
    EXPECTF(covered, "src/ui/components/%.*s has no page in kHeaderPages", (int)name.len(), name.ptr);
  }
  EXPECT(headers >= 50);
  for (const playground::HeaderPage& h : playground::kHeaderPages) {
    EXPECTF(playground::find_story(h.page), "%.*s.h: page %.*s has no story", (int)h.header.len(), h.header.ptr, (int)h.page.len(), h.page.ptr);
    EXPECTF(playground::find_component(h.page) || playground::find_extra_component(h.page), "%.*s: no component page", (int)h.page.len(),
            h.page.ptr);
  }
}

// Every component page renders headlessly to a PNG (the CPU canvas, as --screenshot does) without
// errors: no unknown classes, no failed checks.
TEST(playground_every_component_page_renders_a_screenshot) {
  playground::shots::Options o;
  o.capture.width = 1024;
  o.capture.height = 720;
  u32 pages = 0;
  playground::shots::each_page([&](Str path) {
    if (!starts_with(path, "/components/")) return;
    ArenaScope scope(scratch());
    Slice<const u8> png;
    String err;
    bool ok = playground::shots::render(path, o, scratch(), png, err);
    EXPECTF(ok && png.len > 8 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G', "%.*s: %s", (int)path.len(), path.ptr, err.c_str());
    pages++;
  });
  EXPECT(pages >= playground::kExtraComponents.len + 60);
  // The playground's options: a tool, an inspected element, typed classes; a missing page fails.
  ArenaScope scope(scratch());
  playground::shots::Options tools;
  String err;
  const char* args[] = {"--tool", "hud", "--inspect", "story-button", "--size", "800x600"};
  REQUIRE(playground::shots::parse(tools, {args, IW_COUNT(args)}, err));
  EXPECT(tools.tool == "hud" && tools.inspect == "story-button" && tools.capture.width == 800);
  Slice<const u8> png;
  EXPECTF(playground::shots::render("/components/button", tools, scratch(), png, err), "%s", err.c_str());
  playground::shots::Options typed;
  typed.classes = "bg-primry p-4";
  err.clear();
  EXPECTF(playground::shots::render("/classes", typed, scratch(), png, err), "%s", err.c_str());
  err.clear();
  EXPECT(!playground::shots::render("/components/nothing-here", typed, scratch(), png, err) && err.len());
}

// --inspect opens the inspector on the element, also beside the HUD. The event log and the
// inspector share the dock, so --tool events with --inspect is refused.
TEST(playground_screenshot_inspect_opens_the_inspector_beside_the_hud) {
  playground::shots::Options o;
  String err;
  const char* args[] = {"--tool", "hud", "--inspect", "story-button"};
  REQUIRE(playground::shots::parse(o, {args, IW_COUNT(args)}, err));
  {
    Tools tools;
    ui::Router router(playground::routes::kTable, {.initial = "/components/button"});
    Screen s(ScreenOptions{.viewport = {1280, 900}});
    s.on_error = [](const char* m) { iw::test::fail(__FILE__, __LINE__, "%s", m); };
    REQUIRE(playground::shots::prepare(s, tools, router, "/components/button", o, err));
    EXPECT(tools.hud && tools.dock && !tools.dock_events);
    EXPECT(s.query_by_test_id("inspector-tree"));
    Element* selected = s.query_by_test_id("inspector-selected");
    EXPECT(selected && text_of(selected).str() == "button[data-testid=story-button]");
  }
  playground::shots::Options both;
  const char* events[] = {"--tool", "events", "--inspect", "story-button"};
  EXPECT(!playground::shots::parse(both, {events, IW_COUNT(events)}, err) && err.len());
}

// The shared --theme and --mode reach the playground's capture (#393): Inkwell dark's background
// #09090B covers most of the page, and Paper & Leaf dark's page (#162421) has none of it.
TEST(playground_screenshot_takes_the_theme_and_mode) {
  const char* inkwell[] = {"--mode", "dark", "--size", "480x320"};
  const char* paper[] = {"--theme", "paper-leaf", "--mode", "dark", "--size", "480x320"};
  const Slice<const char* const> runs[] = {{inkwell, IW_COUNT(inkwell)}, {paper, IW_COUNT(paper)}};
  u32 share[2] = {};
  for (u32 r = 0; r < 2; r++) {
    playground::shots::Options o;
    String err;
    REQUIRE(playground::shots::parse(o, runs[r], err));
    ArenaScope scope(scratch());
    Slice<const u8> png;
    REQUIRE(playground::shots::render("/components/button", o, scratch(), png, err));
    codec::Image image;
    REQUIRE_EQ(codec::png_decode(png, &image), codec::PngError::None);
    u32 n = 0;
    for (u32 i = 0; i < image.rgba.len; i += 4)
      n += image.rgba[i] == 0x09 && image.rgba[i + 1] == 0x09 && image.rgba[i + 2] == 0x0B;
    share[r] = n * 100 / (image.rgba.len / 4);
  }
  EXPECTF(share[0] >= 50 && share[1] == 0, "#09090B covers %u%% of Inkwell dark and %u%% of Paper & Leaf dark", share[0],
          share[1]);
}

TEST(playground_screenshot_timing_is_opt_in) {
  const bool modes[] = {false, true};
  for (bool timing : modes) {
    playground::shots::Options o;
    o.timing = timing;
    if (!timing) o.tool = "hud";
    String err;
    Tools tools;
    ui::Router router(playground::routes::kTable, {.initial = "/classes"});
    Screen s;
    REQUIRE(playground::shots::prepare(s, tools, router, "/classes", o, err));
    String panel = text_of(s.get_by_test_id("hud"));
    EXPECT(s.rt.stats.timed == timing);
    EXPECT((find(panel.str(), "Stage times not sampled") < 0) == timing);
    EXPECT((find(panel.str(), "  layout ") >= 0) == timing);
  }
}

// The dialog story: its open switch opens the dialog, its close button switch adds the X.
TEST(playground_dialog_story_props_open_the_dialog) {
  Fixture f("/components/dialog");
  EXPECT(!f.s.query_by_role(Role::Dialog, "Edit profile"));
  f.s.click(f.s.within(f.s.get_by_test_id("story-controls")).get_by_label_text("open"));
  Element* dialog = f.s.query_by_role(Role::Dialog, "Edit profile");
  REQUIRE(dialog);
  EXPECT(f.s.within(dialog).query_by_role(Role::Button, "Close"));
  f.s.click(f.s.within(dialog).get_by_role(Role::Button, "Save changes"));
  EXPECT(!f.s.query_by_role(Role::Dialog, "Edit profile"));
  EXPECT(f.s.query_by_text("Dialog({.open = false, .on_open_change = ...}, DialogTrigger({}, button), "
                           "DialogContent({.show_close_button = true}, header, body, DialogFooter({}, ...)))"));
}

// The code a story shows with a set value passes the change callback too: copied as shown, the value
// takes changes (debug reports a set value that no change reaches).
TEST(playground_controlled_stories_show_the_change_callback) {
  Fixture f("/components/tabs");
  EXPECT(f.s.query_by_text("Tabs({.value = \"account\", .on_value_change = ...}, TabsList(", Match::Substring));
  f.go("/components/trace");
  EXPECT(f.s.query_by_text("TraceCollapsible({.open = true, .on_open_change = ...}, ...))", Match::Substring));
  f.go("/components/sidebar");
  EXPECT(f.s.query_by_text("SidebarProvider({.open = true, .on_open_change = ...}, Sidebar(", Match::Substring));
}

// The button story: the controls change the preview's variant, size, label and disabled state, and
// the code shown with it.
TEST(playground_button_story_props_change_the_preview) {
  Fixture f("/components/button");
  Element* button = f.s.get_by_test_id("story-button");
  REQUIRE(button);
  EXPECT(has_class(button, "bg-primary"));
  f.s.click(f.s.within(f.s.get_by_role(Role::RadioGroup, "variant")).get_by_role(Role::Radio, "destructive"));
  f.s.click(f.s.within(f.s.get_by_role(Role::RadioGroup, "size")).get_by_role(Role::Radio, "sm"));
  button = f.s.get_by_test_id("story-button");
  const Attr* variant = find_attr(button, "data-variant");
  EXPECT(variant && variant->value == "destructive");
  EXPECT_EQ(button->rect.h(), 28);
  EXPECT(!has_class(button, "bg-primary"));
  Element* label = f.s.get_by_label_text("label");
  f.s.click(label);
  f.s.key(platform::Key::A, platform::ModCtrl);
  f.s.key(platform::Key::Backspace);
  f.s.type(label, "Delete");
  EXPECT_EQ(text_of(f.s.get_by_test_id("story-button")).str(), "Delete");
  f.s.click(f.s.get_by_test_id("story-button"));
  EXPECT(f.s.query_by_text("clicked 1 times"));
  f.s.click(f.s.get_by_role(Role::Switch, "disabled"));
  EXPECT(find_attr(f.s.get_by_test_id("story-button"), "disabled"));
  EXPECT(f.s.query_by_text("ButtonVariant::Destructive", Match::Substring));
  EXPECT(f.s.query_by_text("ButtonSize::Sm", Match::Substring));
  EXPECT(f.s.query_by_text(".disabled = true", Match::Substring));
}

// The overlays story: the popover opens, and changing its side moves it (data-side).
TEST(playground_popover_story_places_live) {
  Fixture f("/primitives/overlays");
  f.s.click(f.s.get_by_test_id("story-popover-trigger"));
  Element* pop = f.s.get_by_test_id("story-popover");
  REQUIRE(pop);
  const Attr* side = find_attr(pop, "data-side");
  EXPECT(side && side->value == "bottom");
  Rect t = f.s.box(f.s.get_by_test_id("story-popover-trigger"));
  EXPECT(f.s.box(pop).y0 >= t.y1);
  // Pressing a control is outside the popover: it closes (the reference), then the side changes.
  f.s.click(f.s.get_by_role(Role::Switch, "avoid collisions"));  // the side asked, whatever the room
  f.s.click(f.s.within(f.s.get_by_role(Role::RadioGroup, "side")).get_by_role(Role::Radio, "top"));
  f.s.advance(500);
  EXPECT(!f.s.query_by_test_id("story-popover"));
  f.s.click(f.s.get_by_test_id("story-popover-trigger"));
  pop = f.s.get_by_test_id("story-popover");
  REQUIRE(pop);
  side = find_attr(pop, "data-side");
  EXPECT(side && side->value == "top");
  EXPECT(f.s.box(pop).y1 <= t.y0);
}

// The class editor: typed classes style the element at once; unknown ones are listed; presets load.
TEST(playground_class_editor_compiles_what_is_typed) {
  Fixture f("/classes", {1440, 900}, false);
  Element* area = f.s.get_by_label_text("Element classes");
  REQUIRE(area);
  f.s.click(area);
  f.s.key(platform::Key::A, platform::ModCtrl);
  f.s.key(platform::Key::Backspace);
  f.s.type(area, "bg-red-500 p-4 rounded-full not-a-class");
  Element* target = f.s.get_by_test_id("class-target");
  REQUIRE(target && target->style);
  Color red;
  EXPECT(theme_palette("red-500", &red));
  EXPECT(target->style->background == red);
  EXPECT_EQ(target->style->layout.padding[0].px, 16.0f);
  EXPECT(target->style->radius[0] > 1000);
  EXPECT(f.s.within(f.s.get_by_test_id("class-unknown")).query_by_text("not-a-class"));
  EXPECT_EQ(text_of(f.s.get_by_test_id("class-utilities")).str(), "3 utilities");
  // The computed style table follows the element (the end of the frame compares).
  String hex;
  hex.appendf("#%02x%02x%02x", red.r, red.g, red.b);
  EXPECT(f.s.within(f.s.get_by_test_id("class-style")).query_by_text(hex.str()));
  // The parent's classes too.
  Element* parent = f.s.get_by_label_text("Parent classes");
  f.s.click(parent);
  f.s.key(platform::Key::A, platform::ModCtrl);
  f.s.key(platform::Key::Backspace);
  f.s.type(parent, "flex justify-end");
  Rect pb = f.s.box(f.s.get_by_test_id("class-parent")), tb = f.s.box(f.s.get_by_test_id("class-target"));
  EXPECT(fabsf(pb.x1 - tb.x1) < 0.5f);
  // A preset replaces both.
  f.s.click(f.s.get_by_role(Role::Button, "Transform"));
  target = f.s.get_by_test_id("class-target");
  EXPECT(target->style->has_transform && target->style->transform.rotate == 12);
  EXPECT(!f.s.query_by_test_id("class-unknown"));
  // Copy puts the classes on the (screen's private) clipboard.
  f.s.click(f.s.get_by_role(Role::Button, "Copy classes"));
  EXPECT(starts_with(f.s.clipboard.str(), "size-24 rotate-12"));
  bool seen = false;
  for (const UnknownClass& u : f.s.unknown_classes()) seen |= u.token == "not-a-class";
  EXPECT(seen);
}

TEST(playground_class_editor_caps_unknown_badges) {
  Fixture f("/classes", {1440, 900}, false);
  Element* area = f.s.get_by_label_text("Element classes");
  f.s.click(area);
  f.s.key(platform::Key::A, platform::ModCtrl);
  for (u32 i = 1; i <= 20; ++i) f.s.clipboard.appendf(" unknown-test-%u", i);
  f.s.key(platform::Key::V, platform::ModCtrl);
  Element* diag = f.s.get_by_test_id("class-unknown");
  REQUIRE(diag);
  EXPECT_EQ(diag->child_count, 17u);  // total label plus 16 initialized badges
  EXPECT(f.s.within(diag).query_by_text("20 unknown:"));
  EXPECT(f.s.within(diag).query_by_text("unknown-test-16"));
  EXPECT(!f.s.within(diag).query_by_text("unknown-test-17"));
  EXPECT(f.s.unknown_classes().len >= 20u);
}

// A typo gets the class compiler's nearest class, and the suggestion puts it in place.
TEST(playground_class_editor_suggests_and_applies_the_nearest_class) {
  Fixture f("/classes", {1440, 900}, false);
  Element* area = f.s.get_by_label_text("Element classes");
  f.s.click(area);
  f.s.key(platform::Key::A, platform::ModCtrl);
  f.s.key(platform::Key::Backspace);
  f.s.type(area, "flex  itemscenter hover:bg-primry zzzzzzzz");
  Element* unknown = f.s.get_by_test_id("class-unknown");
  Queries diag = f.s.within(unknown);
  EXPECT(diag.query_by_text("3 unknown:"));
  EXPECT_EQ(count_test_id(unknown, "class-suggestion"), 2u);  // nothing is near zzzzzzzz
  f.s.click(diag.get_by_role(Role::Button, "did you mean items-center?"));
  Element* target = f.s.get_by_test_id("class-target");
  EXPECT_EQ(target->classes, "flex  items-center hover:bg-primry zzzzzzzz");  // the spacing as typed
  EXPECT_EQ(value(f.s.get_by_label_text("Element classes")), "flex  items-center hover:bg-primry zzzzzzzz");
  EXPECT(target->style->layout.align_items == Align::Center);
  f.s.click(f.s.get_by_role(Role::Button, "did you mean hover:bg-primary?"));
  EXPECT_EQ(f.s.get_by_test_id("class-target")->classes, "flex  items-center hover:bg-primary zzzzzzzz");
  unknown = f.s.get_by_test_id("class-unknown");
  EXPECT(f.s.within(unknown).query_by_text("1 unknown:") && count_test_id(unknown, "class-suggestion") == 0);
}

// Suggestions are looked up once per class string: the frames of a width transition render the
// editor again (its computed style follows the element) without scanning the utilities again.
TEST(playground_class_editor_suggests_once_per_class_string) {
  Fixture f("/classes", {1440, 900}, false);
  Element* area = f.s.get_by_label_text("Element classes");
  f.s.click(area);
  f.s.key(platform::Key::A, platform::ModCtrl);
  f.s.key(platform::Key::Backspace);
  f.s.type(area, "transition-all duration-1000 hover:w-96 bg-primry text-forground felx");
  REQUIRE(f.s.within(f.s.get_by_test_id("class-unknown")).query_by_text("3 unknown:"));
  u32 lookups = playground::g_class_suggestion_lookups;
  Rect before = f.s.box(f.s.get_by_test_id("class-target"));
  f.s.hover(f.s.get_by_test_id("class-target"));
  for (u32 i = 0; i < 10; i++) f.s.advance(50);
  Rect during = f.s.box(f.s.get_by_test_id("class-target"));
  EXPECT(fabsf((during.x1 - during.x0) - (before.x1 - before.x0)) > 1.0f);  // the width is moving
  EXPECT_EQ(playground::g_class_suggestion_lookups, lookups);
}

TEST(playground_password_keeps_typing_and_paste_out_of_tools) {
  Fixture f("/components/form");
  f.s.click(f.s.within(f.s.get_by_role(Role::RadioGroup, "type")).get_by_role(Role::Radio, "password"));
  f.s.click(f.s.get_by_test_id("tool-events"));
  Element* field = f.s.get_by_label_text("Field");
  REQUIRE(field);
  f.s.type(field, "Q");
  f.s.clipboard = String("fixture-42");
  f.s.key(platform::Key::V, platform::ModCtrl);
  f.s.blur();  // commit the value, dispatching Change
  EXPECT_EQ(field->text, "Qfixture-42");
  EXPECT_EQ(text_of(f.s.get_by_test_id("story-input-value")).str(), "Value hidden");
  bool saw_field = false;
  for (u32 i = 0; i < f.tools.log_count; ++i) {
    const auto& le = f.tools.log[playground::tools_log_index(&f.tools, i)];
    if (cstr(le.what) != "input#story-input") continue;
    saw_field = true;
    EXPECT(le.key == platform::Key::Unknown && le.text[0] == 0);
    EXPECT(le.type != EventType::KeyDown && le.type != EventType::KeyUp && le.type != EventType::Text &&
           le.type != EventType::Input && le.type != EventType::Change);
  }
  EXPECT(saw_field);
}

TEST(playground_inspector_right_pick_allows_next_left_click) {
  Fixture f;
  f.s.click(f.s.get_by_test_id("tool-inspector"));
  f.s.click(f.s.get_by_test_id("inspector-pick"));
  Element* link = f.s.get_by_text("Flex, grid, positioning, overflow, sticky.");
  f.s.press(link, platform::MouseButton::Right);
  EXPECT(!f.tools.picking && f.tools.selected);
  EXPECT_EQ(f.router.location().path, "/");
  f.s.click(link);
  EXPECT_EQ(f.router.location().path, "/primitives/layout");
}

TEST(playground_dpi_reset_is_reachable_at_960_logical_pixels) {
  Fixture f;
  f.s.click(f.s.get_by_test_id("scale-3"));
  f.s.resize({960, 600}, 1.5f);  // a 1440 x 900 device-pixel window at the override
  Element* reset = f.s.get_by_role(Role::Button, "Auto DPI");
  REQUIRE(reset && !f.s.box(reset).empty());
  f.s.click(reset);
  EXPECT_EQ(f.tools.scale, 0.0f);
  EXPECT_EQ(f.s.doc.scale, 1.0f);
}

TEST(playground_smoke_stops_on_pump_exit_and_omits_untimed_stages) {
  u32 pumps = 0, frames = 0;
  bool done = playground::smoke_loop(~u64(0), [&] { return ++pumps < 2; }, [&] {
    ++frames;
    return playground::SmokeStep::More;
  });
  EXPECT(!done);
  EXPECT_EQ(frames, 1u);
  FrameStats stats;
  String report;
  playground::smoke_append_stages(report, stats);
  EXPECT_EQ(report.len(), 0u);
  stats.timed = true;
  stats.paint_ms = 3.25;
  playground::smoke_append_stages(report, stats);
  EXPECT(find(report.str(), Str("paint 3.25")) >= 0);
}

TEST(playground_inspector_row_budget_keeps_all_256_leaves) {
  Element root, leaves[256];
  for (Element& leaf : leaves) append_child(&root, &leaf);
  Tools tools;
  tools.expanded.push(&root);
  playground::TreeRow rows[playground::kTreeRowMax];
  REQUIRE_EQ(playground::tree_rows(&tools, &root, rows, IW_COUNT(rows)), 257u);
  EXPECT(rows[0].el == &root && rows[0].depth == 0);
  for (u32 i = 0; i < IW_COUNT(leaves); ++i) REQUIRE(rows[i + 1].el == &leaves[i] && rows[i + 1].depth == 1);
}

TEST(playground_inspector_row_budget_truncates_after_document_prefix) {
  Element root, siblings[512], grandchild;
  for (Element& child : siblings) append_child(&root, &child);
  append_child(&siblings[0], &grandchild);
  Tools tools;
  tools.expanded.push(&root);
  tools.expanded.push(&siblings[0]);
  playground::TreeRow rows[playground::kTreeRowMax];
  u32 n = playground::tree_rows(&tools, &root, rows, IW_COUNT(rows));
  REQUIRE(n >= 3);
  EXPECT(rows[1].el == &siblings[0] && rows[2].el == &grandchild && rows[2].depth == 2);
  REQUIRE_EQ(n, 400u);
  for (u32 i = 3; i < n; ++i) REQUIRE(rows[i].el == &siblings[i - 2] && rows[i].depth == 1);
}

// Picking: the box model follows the pointer, a press selects without reaching the page (a link
// does not navigate), the tree and the style show the element; navigating away drops it.
TEST(playground_inspector_picks_and_follows) {
  Fixture f;
  f.s.click(f.s.get_by_test_id("tool-inspector"));
  REQUIRE(f.s.query_by_test_id("dock"));
  f.s.click(f.s.get_by_test_id("inspector-pick"));
  EXPECT(f.tools.picking);
  Element* card = f.s.get_by_text("Flex, grid, positioning, overflow, sticky.");  // a card's description
  REQUIRE(card);
  f.s.hover(card);
  Element* overlay = f.s.query_by_test_id("inspector-overlay");
  REQUIRE(overlay);
  EXPECT(f.tools.hovered == card);
  // The content strip covers the hovered element's content box.
  playground::BoxModel bm = playground::box_model(f.tools.hovered, &f.s.doc);
  Element* content = overlay->first;
  while (content && content->next && content->next->next) content = content->next;  // the strip before the label
  REQUIRE(content);
  Rect cb = f.s.box(content);
  EXPECT(fabsf(cb.x0 - bm.content.x0) < 0.5f && fabsf(cb.y1 - bm.content.y1) < 0.5f);
  f.s.click(card);
  EXPECT_EQ(f.router.location().path, "/");  // the press was the inspector's
  EXPECT(!f.tools.picking);
  REQUIRE(f.tools.selected);
  Element* selected = f.tools.selected;
  EXPECT(f.s.query_by_test_id("inspector-selected"));
  EXPECT(f.s.within(f.s.get_by_test_id("inspector-details")).query_by_text("display"));
  // Its row is in the tree (the tree opened down to it), marked selected.
  Element* tree = f.s.get_by_test_id("inspector-tree");
  u32 marked = 0;
  for (Element* row = tree->first; row; row = row->next)
    if (const Attr* a = find_attr(row, "data-selected"); a && a->value == "true") marked++;
  EXPECT_EQ(marked, 1u);
  // The tools are not in the tree, and the app is idle with the inspector open.
  EXPECT(!f.s.within(tree).query_by_text("aside[data-testid=dock]"));
  EXPECT(f.idle());
  // Escape stops picking.
  f.s.click(f.s.get_by_test_id("inspector-pick"));
  f.s.key(platform::Key::Escape);
  EXPECT(!f.tools.picking);
  // Ctrl+Shift+C picks too (and again stops).
  f.s.key(platform::Key::C, platform::ModCtrl | platform::ModShift);
  EXPECT(f.tools.picking);
  f.s.key(platform::Key::C, platform::ModCtrl | platform::ModShift);
  EXPECT(!f.tools.picking);
  // Leaving the page destroys the selected element: the panel lets go of it.
  EXPECT(selected == f.tools.selected);
  f.go("/primitives/effects");
  EXPECT(!f.tools.selected);
  EXPECT(f.s.query_by_text("Pick an element on the page (the pointer button) or select a row of the tree."));
  EXPECT(!f.s.query_by_test_id("inspector-overlay"));
  // A row selects its element: the first one is the document's root.
  f.s.click(f.s.get_by_test_id("inspector-tree")->first);
  EXPECT(f.tools.selected == f.s.doc.root);
  EXPECT(f.s.query_by_test_id("inspector-overlay"));
}

// Hovering a tree row shows its element's box model on the page; leaving the row goes back to the
// selected element.
TEST(playground_inspector_tree_row_hover_highlights_its_element) {
  Fixture f("/components/button");
  f.s.click(f.s.get_by_test_id("tool-inspector"));
  f.s.click(f.s.get_by_test_id("inspector-pick"));
  Element* button = f.s.get_by_test_id("story-button");
  f.s.click(button);
  REQUIRE(f.tools.selected == button);
  Element* tree = f.s.get_by_test_id("inspector-tree");
  Element* row = nullptr;  // the row above the selected one: another element
  for (Element* r = tree->first; r; r = r->next)
    if (const Attr* a = find_attr(r, "data-selected"); a && a->value == "true") break;
    else row = r;
  REQUIRE(row);
  f.s.hover(row);
  REQUIRE(f.tools.previewed && f.tools.previewed != button);
  playground::BoxModel bm = playground::box_model(f.tools.previewed, &f.s.doc);
  EXPECT(f.tools.shown == bm);
  EXPECT(f.s.query_by_test_id("inspector-overlay"));
  f.s.unhover();
  EXPECT(!f.tools.previewed);
  EXPECT(f.tools.shown == playground::box_model(button, &f.s.doc));
  EXPECT(f.tools.selected == button);
}

// The event log records what the page dispatches, not the tools' own events.
TEST(playground_event_log_records_page_events) {
  Fixture f("/components/button");
  f.s.click(f.s.get_by_test_id("tool-events"));
  REQUIRE(f.s.query_by_test_id("events-list"));
  f.s.click(f.s.get_by_test_id("events-clear"));
  EXPECT_EQ(f.tools.log_count, 0u);
  f.s.click(f.s.get_by_test_id("story-button"));
  u32 clicks = 0;
  for (u32 i = 0; i < f.tools.log_count; i++) {
    const playground::LoggedEvent& le = f.tools.log[playground::tools_log_index(&f.tools, i)];
    if (le.type == EventType::Click) {
      clicks++;
      EXPECT_EQ(cstr(le.what), "button[data-testid=story-button]");
    }
  }
  EXPECT_EQ(clicks, 1u);
  EXPECT(f.s.within(f.s.get_by_test_id("events-list")).query_by_text("Click"));
  // Moves are not logged unless asked.
  u32 n = f.tools.log_count;
  f.s.pointer_move({700, 300});
  f.s.pointer_move({710, 305});
  for (u32 i = n; i < f.tools.log_count; i++) {
    EventType type = f.tools.log[playground::tools_log_index(&f.tools, i)].type;
    EXPECT(type != EventType::PointerMove && type != EventType::PointerEnter && type != EventType::PointerLeave);
  }
  // Enters and leaves when asked.
  f.s.click(f.s.get_by_role(Role::Switch, "enter/leave"));
  n = f.tools.log_count;
  f.s.hover(f.s.get_by_test_id("story-button"));
  bool entered = false;
  for (u32 i = n; i < f.tools.log_count; i++) {
    const playground::LoggedEvent& le = f.tools.log[playground::tools_log_index(&f.tools, i)];
    entered |= le.type == EventType::PointerEnter && cstr(le.what) == "button[data-testid=story-button]";
  }
  EXPECT(entered);
  // The log's own buttons are not logged (moving to them is: the page's elements are left).
  f.s.click(f.s.get_by_test_id("events-pause"));
  EXPECT(f.tools.log_paused);
  n = f.tools.log_count;
  for (u32 i = 0; i < n; i++) EXPECT(find(cstr(f.tools.log[playground::tools_log_index(&f.tools, i)].what), Str("events-")) < 0);
  f.s.click(f.s.get_by_test_id("story-button"));
  EXPECT_EQ(f.tools.log_count, n);  // paused
  // Closing the dock stops listening.
  f.s.click(f.s.get_by_test_id("tool-events"));
  EXPECT(!f.s.query_by_test_id("dock"));
  for (u32 l : f.tools.log_listeners) EXPECT_EQ(l, 0u);
}

TEST(playground_frame_notification_survives_owner_teardown) {
  Runtime* rt = heap_new<Runtime>();
  runtime_detail::FrameRequestBatch outer(*rt);
  u32 calls = 0;
  rt->on_frame_end = [rt, &calls] {
    heap_delete(rt);
    ++calls;  // the callback's captures outlive its registration
  };
  EXPECT(!outer.notify_frame_hook(rt->on_frame_end));
  EXPECT_EQ(calls, 1u);
  EXPECT(!outer.owner);
}

TEST(playground_nested_frame_preserves_overlay_pixels) {
  Screen s({.viewport = {32, 32}, .pixels = true});
  s.mount(+[]() { return div("size-8 bg-black"); });
  u32 paints = 0, ends = 0;
  u64 before = s.doc.frame;
  s.rt.on_paint = [&s, &paints](gpu::DrawList* dl) {
    dl->rect({0, 0, 8, 8}, rgb(0x719AC2));
    if (++paints == 1) s.rt.frame(s.canvas);
  };
  s.rt.on_frame_end = [&ends] { ++ends; };
  s.rt.repaint();
  s.act();
  EXPECT(s.pixel(2, 2) == rgb(0x719AC2));
  EXPECT_EQ(s.doc.frame, before + 1);
  EXPECT_EQ(paints, 1u);
  EXPECT_EQ(ends, 1u);
  EXPECT(!s.rt.pending());
}

TEST(playground_closed_host_skips_frame_tail) {
  AppWindow app;
  gpu::Surface surface;
  surface.backend = gpu::create_cpu_backend(nullptr);
  surface.backend->resize({32, 32});
  app.surface = &surface;
  app.rt.resize({32, 32}, 1);
  app.rt.mount(+[]() { return div("size-8 bg-black"); });
  app.rt.on_frame_end = [&app] { app.close(); };
  app.on_frame(nullptr);
  EXPECT_EQ(app.rt.stats.frame, 1u);
  EXPECT_EQ(app.last_frame_at, 0u);  // the host did not resume pacing after close
  app.rt.detach_backend(surface.backend);
  app.surface = nullptr;
  heap_delete(surface.backend);
}

TEST(playground_frame_hooks_observe_only_existing_work) {
  Screen s({.viewport = {32, 32}, .pixels = true});
  s.mount(+[]() { return div("size-8 bg-black"); });
  u32 painted = 0, ended = 0;
  u64 frame = s.doc.frame;
  s.rt.on_paint = [&painted](gpu::DrawList* dl) {
    ++painted;
    dl->rect({0, 0, 8, 8}, rgb(0xFF00FF));
  };
  s.rt.on_frame_end = [&s, &ended] {
    ++ended;
    EXPECT_EQ(s.rt.stats.frame, s.doc.frame);
    EXPECT(s.pixel(2, 2) == rgb(0xFF00FF));
  };
  s.advance(2000);
  EXPECT_EQ(s.doc.frame, frame);
  s.rt.repaint();
  s.act();
  EXPECT_EQ(painted, 1u);
  EXPECT_EQ(ended, 1u);
  s.rt.frame(s.canvas);  // no damage: observe the frame but do not paint an overlay
  EXPECT_EQ(painted, 1u);
  EXPECT_EQ(ended, 2u);

  s.rt.on_paint = [&s](gpu::DrawList*) { s.rt.detach_backend(s.canvas); };
  s.rt.repaint();
  s.rt.frame(s.canvas);
  EXPECT_EQ(ended, 2u);  // detaching before submission abandoned this frame
}

// Damage flashes show where a frame painted, erase themselves, and leave the app idle.
TEST(playground_damage_flashes_erase_and_go_idle) {
  Fixture f("/components/button");
  f.s.click(f.s.get_by_test_id("tool-damage"));
  EXPECT(f.tools.damage);
  u32 flashed = f.tools.flashed;
  f.s.click(f.s.get_by_test_id("story-button"));
  EXPECT(f.tools.flashed > flashed);
  EXPECT(f.tools.flash_count > 0);
  EXPECT(f.s.rt.wake_at() != 0);  // the erasing timer
  flashed = f.tools.flashed;
  f.s.advance(1000);
  EXPECT_EQ(f.tools.flash_count, 0u);
  EXPECT_EQ(f.tools.flashed, flashed);  // erasing flashed nothing new
  EXPECT(f.idle());
  u64 frame = f.s.doc.frame;
  f.s.advance(2000);
  EXPECT_EQ(f.s.doc.frame, frame);
  // Turning them off with flashes showing erases them.
  f.s.click(f.s.get_by_test_id("story-button"));
  EXPECT(f.tools.flash_count > 0);
  f.s.click(f.s.get_by_test_id("tool-damage"));
  EXPECT_EQ(f.tools.flash_count, 0u);
  f.s.advance(1000);
  EXPECT(f.idle());
}

TEST(playground_text_buf_handles_empty_null_str) {
  char buf[16];
  playground::TextBuf tb(buf, sizeof(buf));
  tb.put(Str{});
  tb.put("ok");
  tb.put_clipped(Str{}, 8);
  EXPECT_EQ(cstr(buf), "ok");
  // The event log passes Event::text (default-constructed Str{} when empty) to TextBuf::put.
  Screen s;
  Tools tools;
  tools.rt = &s.rt;
  Element input;
  input.tag = Tag::Input;
  Event ev;
  ev.type = EventType::Change;
  ev.target = &input;
  playground::tools_log_event(&tools, ev);
  EXPECT_EQ(tools.log_count, 1u);
  EXPECT_EQ(cstr(tools.log[0].text), "");
}

TEST(playground_damage_flash_eviction_does_not_self_feed) {
  Tools tools;
  Screen s(ScreenOptions{.viewport = {1000, 1000}});
  s.on_error = [](const char* m) { iw::test::fail(__FILE__, __LINE__, "%s", m); };
  playground::tools_attach(&tools, &s.rt);
  s.mount(+[]() { return div("size-full bg-background"); });
  playground::tools_set_damage(&tools, true);
  constexpr u32 kRects = playground::kFlashMax + 6;
  for (u32 i = 0; i < kRects; ++i) {
    f32 x = 20.0f + (f32)(i % 10) * 60.0f;
    f32 y = 20.0f + (f32)(i / 10) * 60.0f;
    paint_damage(&s.doc, {x, y, x + 8.0f, y + 8.0f});
    s.clock += 1'000'000;
    s.rt.frame(s.canvas);
  }
  u32 drain_frames = 0;
  while (s.rt.pending() && drain_frames < 16) {
    s.clock += 1'000'000;
    s.rt.frame(s.canvas);
    ++drain_frames;
  }
  EXPECT(!s.rt.pending());
  EXPECT_EQ(drain_frames, 1u);
  EXPECT_EQ(tools.flashed, kRects);
  EXPECT_EQ(tools.flash_count, playground::kFlashMax);
  s.advance(1000);
  EXPECT_EQ(tools.flash_count, 0u);
  EXPECT_EQ(tools.flashed, kRects);
  EXPECT(!s.rt.pending());
  EXPECT_EQ(s.rt.wake_at(), 0ull);
}

TEST(playground_hud_platform_memory_samples) {
  using Fields = platform::detail::PrivateMemoryFields;
  auto row = [](Fields fields, u64 resident_mib, u64 other_mib) {
    Tools t;
    t.sample.snap.memory_fields = fields;
    t.sample.snap.private_resident = resident_mib << 20;
    t.sample.snap.private_bytes = other_mib << 20;
    Screen s;
    s.mount(playground::PerfHud, playground::ToolProps{&t});
    return text_of(s.get_by_test_id("hud-memory"));
  };
  EXPECT_EQ(row(Fields::footprint(), 64, 64).str(), "physical footprint 64.0 MiB");
  EXPECT_EQ(row(Fields::proc(true, true), 8, 11).str(), "RssAnon 8.0 MiB  RssAnon + VmSwap 11.0 MiB");
  EXPECT_EQ(row(Fields::proc(true, false), 8, 8).str(), "RssAnon 8.0 MiB");
  EXPECT_EQ(row(Fields::proc(false, true), 0, 0).str(), "VmSwap 0.0 MiB");
  EXPECT_EQ(row(Fields::windows(false), 0, 12).str(), "commit 12.0 MiB");
  EXPECT_EQ(row(Fields::windows(true), 0, 12).str(), "private resident 0.0 MiB  commit 12.0 MiB");
  EXPECT_EQ(row({}, 0, 0).str(), "Process memory not sampled");
}

TEST(playground_hud_does_not_report_unmeasured_stages_or_process_memory) {
  Tools t;
  Screen s;
  s.mount(playground::PerfHud, playground::ToolProps{&t});
  String panel = text_of(s.get_by_test_id("hud"));
  EXPECT(find(panel.str(), "Stage times not sampled") >= 0);
  EXPECT(find(panel.str(), "Process memory not sampled") >= 0);
}

// The HUD shows the previous frame's numbers and never asks for a frame itself.
TEST(playground_hud_shows_frames_without_asking_for_any) {
  Fixture f;
  EXPECT(!f.s.rt.options.stage_times);
  f.s.click(f.s.get_by_test_id("tool-hud"));
  Element* hud = f.s.get_by_test_id("hud");
  REQUIRE(hud);
  String shown;
  shown.appendf("frame %llu", (unsigned long long)f.tools.sample.snap.frame.frame);
  EXPECT(f.tools.sample.snap.frame.frame > 0 && f.s.within(hud).query_by_text(shown.str()));
  EXPECT(f.tools.frame_count > 0);
  EXPECT(f.s.rt.stats.timed);
  f.router.navigate("/components/button");
  f.s.rt.frame(f.s.canvas);
  FrameStats work = f.s.rt.stats;
  REQUIRE(work.text_shapes > 0);
  f.s.rt.frame(f.s.canvas);
  String work_row, alloc_row;
  work_row.appendf("shapes %u  line builds %u  glyph lookups %u", work.text_shapes, work.text_lines, work.glyph_lookups);
  alloc_row.appendf("passes %u  allocations %llu", work.passes, (unsigned long long)work.allocs);
  String panel = text_of(f.s.get_by_test_id("hud"));
  EXPECT(find(panel.str(), work_row.str()) >= 0);
  EXPECT(find(panel.str(), alloc_row.str()) >= 0);
  EXPECT(f.idle());
  u64 frame = f.s.doc.frame;
  u32 requested = f.s.frames_requested;
  f.s.advance(2000);
  EXPECT_EQ(f.s.doc.frame, frame);
  EXPECT_EQ(f.s.frames_requested, requested);
  // A frame something else causes updates it.
  f.s.hover(f.s.get_by_test_id("theme-dark"));
  String expect;
  expect.appendf("frame %llu", (unsigned long long)(f.s.doc.frame - 1));
  EXPECT(f.s.within(f.s.get_by_test_id("hud")).query_by_text(expect.str()));
  f.s.click(f.s.get_by_test_id("tool-hud"));
  EXPECT(!f.s.query_by_test_id("hud"));
  EXPECT(!f.tools.hud_graph);
  EXPECT(!f.s.rt.stats.timed);
  REQUIRE(f.idle());
  frame = f.s.doc.frame;
  requested = f.s.frames_requested;
  f.s.advance(2000);
  EXPECT_EQ(f.s.doc.frame, frame);
  EXPECT_EQ(f.s.frames_requested, requested);
}

// The theme, its accent and the DPI scale switch apply to the whole UI.
TEST(playground_theme_accent_and_scale_switches) {
  Fixture f("/components/button");
  f.s.click(f.s.get_by_test_id("theme-dark"));
  EXPECT(has_class(f.s.doc.root, "dark"));
  f.s.click(f.s.get_by_test_id("theme-light"));
  EXPECT(!has_class(f.s.doc.root, "dark"));
  f.s.click(f.s.get_by_test_id("accent-1"));
  Color blue;
  EXPECT(theme_palette("blue-600", &blue));
  EXPECT(f.s.get_by_test_id("story-button")->style->background == blue);
  f.s.click(f.s.get_by_test_id("accent-0"));
  EXPECT(!(f.s.get_by_test_id("story-button")->style->background == blue));
  f.s.click(f.s.get_by_test_id("scale-3"));
  EXPECT_EQ(f.s.doc.scale, 1.5f);
  EXPECT_EQ(f.tools.scale, 1.5f);
  f.s.click(f.s.get_by_test_id("scale-0"));
  EXPECT_EQ(f.s.doc.scale, 1.0f);
}

// Each primitives page renders what it demonstrates; the static ones go idle.
TEST(playground_primitive_pages_render) {
  Fixture f("/primitives/layout");
  EXPECT(f.s.get_by_test_id("flex-stage")->child_count == 3);
  f.s.click(f.s.get_by_role(Role::Button, "More items"));
  EXPECT(f.s.get_by_test_id("flex-stage")->child_count == 4);
  f.s.click(f.s.within(f.s.get_by_role(Role::RadioGroup, "direction")).get_by_role(Role::Radio, "flex-col"));
  EXPECT(f.s.get_by_test_id("flex-stage")->style->layout.flex_direction == FlexDirection::Column);
  EXPECT(f.s.get_by_test_id("sticky-demo"));
  EXPECT(f.idle());

  f.go("/primitives/typography");
  Element* wrap = f.s.get_by_test_id("wrap-text");
  f.s.click(f.s.within(f.s.get_by_role(Role::RadioGroup, "mode")).get_by_role(Role::Radio, "truncate"));
  EXPECT(wrap->style->text_overflow == TextOverflow::Ellipsis);
  EXPECT(f.idle());

  f.go("/primitives/colors");
  Color red;
  EXPECT(theme_palette("red-500", &red));
  Element* token = f.s.get_by_test_id("token-primary");
  EXPECT(token && token->style->background.a == 255);
  EXPECT(f.idle());

  f.go("/primitives/icons");
  EXPECT_EQ(f.s.get_by_test_id("icon-grid")->child_count, ui::kIconCount);
  f.s.type(f.s.get_by_label_text("Search"), "chevron");
  u32 shown = f.s.get_by_test_id("icon-grid")->child_count;
  EXPECT(shown > 2 && shown < 20);
  f.s.click(f.s.get_by_test_id("icon-grid")->first);
  EXPECT(starts_with(text_of(f.s.get_by_test_id("icon-selected")).str(), "chevron"));

  f.go("/primitives/effects");
  EXPECT(f.s.get_by_text("shadow-lg"));
  EXPECT(f.idle());

  f.go("/primitives/transforms");
  f.s.click(f.s.get_by_role(Role::Button, "More rotate"));
  f.s.advance(500);
  Element* box = f.s.get_by_test_id("transform-box");
  EXPECT(computed_style(box)->has_transform && computed_style(box)->transform.rotate == 15);

  f.go("/primitives/motion");
  f.s.click(f.s.get_by_test_id("transition-toggle"));
  EXPECT(computed_style(f.s.get_by_test_id("transition-box"))->has_transform);
  f.s.click(f.s.get_by_test_id("presence-toggle"));
  f.s.advance(1000);
  EXPECT(!f.s.query_by_test_id("presence-panel"));

  f.go("/primitives/text-input");
  f.s.click(f.s.get_by_test_id("text-select-all"));
  EXPECT(f.s.within(f.s.get_by_test_id("text-input-status")).query_by_text("selection 0..14", Match::Substring));
  f.s.click(f.s.get_by_test_id("text-insert"));
  EXPECT(f.s.within(f.s.get_by_test_id("text-input-status")).query_by_text("4 bytes", Match::Substring));
  EXPECT_EQ(text_of(f.s.get_by_test_id("text-edits")).str(), "1 edits");
}

}  // namespace iw::test_playground
