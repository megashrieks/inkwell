// The editor app (apps/editor) on a Screen: the window (the document's name, the text's width),
// the plugin sets, the menus (what the plugins provide, what can run now, the keys shown, the focus
// back to the document), the app's keys, the outline's headings, page links and the "[[" and "/"
// suggestions, the word count, find, the link editor, the file (reading, saving its bytes back,
// the dirty mark, asking before leaving unsaved changes, the file changing on disk while it is open,
// a scripted session), the work of a typed character in a 10,002-block document, the debug
// --screenshot routes (screenshot.h) and the bench's scenarios (bench.h).
//
// Included after test_fs.cpp, like test_files.cpp, so that file tests can use its loop and
// temporary folders.
#include "../apps/editor/bench.h"
#include "../apps/editor/editor_app.h"
#include "../apps/editor/screenshot.h"
#include "codec/png.h"
#include "ui/testing.h"

namespace iw::test_editor_app {

using namespace iw::test_fs;
using platform::Key;
using ui::Element;
using ui::testing::Role;
using ui::testing::Screen;

constexpr u8 kMod = model::kMacKeys ? platform::ModSuper : platform::ModCtrl;

static void mount(Screen& s, editor_app::App& app) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
  s.mount(editor_app::EditorApp, editor_app::EditorAppProps{&app});
}

static Element* document_box(Screen& s) { return s.get_by_role(Role::Textbox, "Document"); }
static Element* trigger(Screen& s, Str menu) { return s.query_by_role(Role::MenuItem, menu); }
// The open menu's entry labelled label, or null.
static Element* entry(Screen& s, Str label) {
  Element* el = s.query_by_text(label);
  while (el && ui::testing::role_of(el) != Role::MenuItem) el = el->parent;
  return el;
}
static String title(Screen& s) { return ui::testing::text_content(s.get_by_test_id("editor-title")); }

// The window the app runs in, as a test sees it: the OS titles it got, the closes it was asked
// for, and the file dialog open now, which the test answers.
struct FakeHost {
  Array<String> titles;
  u32 closes = 0;
  u32 dialogs = 0;
  platform::FileDialogKind kind = platform::FileDialogKind::Open;
  String name;  // the Save dialog's suggested file name
  Fn<void(const platform::FileDialogResult&)> done;  // the open dialog's; null: none is open

  // Closes the open dialog, path chosen (empty: cancelled).
  void answer(Str path) {
    IW_CHECK(done);
    const Fn<void(const platform::FileDialogResult&)> d = done;
    done = {};
    platform::FileDialogResult r;
    if (path.len()) r.paths = {&path, 1};
    d(r);
  }
};

static editor_app::Host host_of(FakeHost* h) {
  editor_app::Host host;
  host.set_title = [h](Str t) { h->titles.push(String(t)); };
  host.close = [h] { h->closes++; };
  host.file_dialog = [h](const platform::FileDialogDesc& d, Fn<void(const platform::FileDialogResult&)> done) {
    h->dialogs++;
    h->kind = d.kind;
    h->name.clear();
    h->name.append(d.name);
    h->done = done;
  };
  return host;
}

// The app on a Screen and a fake window, with the file at path read (empty: Untitled): the read
// ends after the first frame, as on a slow volume (editor_app_first_frame_shows_the_file has
// main()'s order). Stopped, its saves finished, before it goes.
struct Fixture {
  FakeHost host;
  editor_app::App app;
  Screen s;
  explicit Fixture(Str path = {}) {
    loop_init();
    app.path.append(path);
    app.host = host_of(&host);
    mount(s, app);
    editor_app::start(&app);
    EXPECT(until([&] { return !app.loading; }));
  }
  ~Fixture() {
    editor_app::stop(&app);
    EXPECT(settle());
  }
  // Runs the loop until done(), then the frames it asked for.
  template<typename F> bool until(F&& done) {
    const bool ok = wait_for(done);
    s.act();
    return ok;
  }
  bool saved() { return until([&] { return !app.saving; }); }
  // Inserts text at pos as code does (typing clicks first, which moves the caret).
  void insert(i32 pos, Str text) {
    model::Transaction tr = app.ed.state()->tr();
    tr.insert_text(text, pos);
    app.ed.dispatch(tr);
    s.act();
  }
  // The document's text, its blocks separated by "|".
  String blocks() {
    const model::StateRef state = app.ed.state();
    return state->doc->text_between(0, state->doc->content_size(), "|", "");
  }
  String status() { return ui::testing::text_content(s.get_by_test_id("editor-status")); }
  bool dirty() { return s.query_by_test_id("editor-dirty") != nullptr; }
  // The position at the end of the first textblock whose text starts with prefix (-1: none).
  i32 end_of(Str prefix) {
    i32 at = -1;
    app.ed.state()->doc->descendants([&](const model::Node* n, i32 pos, const model::Node*, i32) {
      if (at >= 0) return false;
      if (!n->is_textblock()) return true;
      if (starts_with(n->text_content().str(), prefix)) at = pos + 1 + n->content_size();
      return false;
    });
    return at;
  }
  Str os_title() { return host.titles.len ? host.titles.last().str() : Str(); }
};

// Another program writes the file whole: a new file renamed over it, so that a read sees the old
// bytes or the new ones, never a part.
static bool replace_file(const TempDir& dir, Str path, Str data) {
  const Str other = dir.at("other.tmp");
  fs::OsResult r;
  return write_file(other, data) && fs::os_rename(other, path, true, &r);
}

// Saves wait once their temporary is written (iw_test_fs_save_written, on the fs worker) until
// released, so a test sees a save in flight with its temporary beside the file.
static int g_hold_saves, g_saves_held;
static bool saves_wait() {
  __atomic_store_n(&g_saves_held, 1, __ATOMIC_SEQ_CST);
  while (__atomic_load_n(&g_hold_saves, __ATOMIC_SEQ_CST)) yield();
  return false;
}
struct HoldSaves {
  HoldSaves() {
    __atomic_store_n(&g_saves_held, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_hold_saves, 1, __ATOMIC_SEQ_CST);
    iw_test_fs_save_written = saves_wait;
  }
  // Declared after the Fixture, so the save goes on before the Fixture's settle waits for it (a
  // settle here would wait for the Fixture's watch too).
  ~HoldSaves() {
    release();
    iw_test_fs_save_written = nullptr;
  }
  bool held() const { return __atomic_load_n(&g_saves_held, __ATOMIC_SEQ_CST) != 0; }
  void release() { __atomic_store_n(&g_hold_saves, 0, __ATOMIC_SEQ_CST); }
};

// Another program writes the file once a save's temporary is written (save_meddles). The test
// waits for the save before this goes.
struct MeddleSaves {
  explicit MeddleSaves(Str path) {
    g_save_meddle = path;
    iw_test_fs_save_written = save_meddles;
  }
  ~MeddleSaves() { iw_test_fs_save_written = nullptr; }
};

// Saves fail with NoSpace once their temporary is written, as on a volume that fills up.
struct FailSaves {
  FailSaves() { iw_test_fs_save_written = [] { return true; }; }
  ~FailSaves() { iw_test_fs_save_written = nullptr; }
};

// The results fs hands to the UI thread wait in a list while this holds them, and run when the test
// delivers them: a check's read of a.md that ends after Open read b.md.
static fs::FsMutex g_results_lock;
static Array<Fn<void()>> g_results, g_results_run;
static void hold_result(Fn<void()> task) {
  fs::fs_lock(g_results_lock);
  g_results.push(task);
  fs::fs_unlock(g_results_lock);
}
struct HoldResults {
  decltype(fs::g_fs_test_post) post = fs::fs_load(&fs::g_fs_test_post);
  HoldResults() { fs::test_set_post(hold_result); }
  ~HoldResults() {
    stop();
    deliver();
  }
  u32 held() {
    fs::fs_lock(g_results_lock);
    const u32 n = g_results.len;
    fs::fs_unlock(g_results_lock);
    return n;
  }
  // Results from now on go to the UI thread again; the ones held still wait.
  void stop() { fs::test_set_post(post); }
  void deliver() {
    fs::fs_lock(g_results_lock);
    swap(g_results, g_results_run);
    fs::fs_unlock(g_results_lock);
    for (Fn<void()>& t : g_results_run) t();
    g_results_run.clear();
  }
};

// The title bar names the document by its file: "notes.md" for C:\docs\notes.md.
TEST(editor_app_title_names_the_document) {
  {
    editor_app::App app;
#if IW_OS_WINDOWS
    app.path.append("C:\\docs\\notes.md");
#else
    app.path.append("/docs/notes.md");
#endif
    Screen s;
    mount(s, app);
    EXPECT_EQ(title(s).str(), "notes.md");
  }
  editor_app::App app;
  Screen s;
  mount(s, app);
  EXPECT_EQ(title(s).str(), "Untitled");
}

// The document's text: its rows' box, inside the textbox's padding.
static Rect text_box(Screen& s) {
  Element* box = document_box(s);
  return box && box->first ? s.box(box->first) : Rect{};
}

// The document takes the window between the title bar and the status line, and has the focus from
// the start. Its text runs 40 px in from the window's sides, and stops 24 px before the outline's
// 200 px column when the window is at least 900 px wide and the document has a heading. At 1366 px
// that is x 40 to 1326, and 40 to 1102 once "# Notes" makes a heading; with the heading, 40 to 636
// at 900 px, 40 to 859 at 899 px and 40 to 760 at 800 px (no column below 900). Before, the text
// kept to a centered 48rem column: x 331 to 1035 at 1366 px.
TEST(editor_app_full_width) {
  editor_app::App app;
  Screen s({.viewport = {1366, 768}});
  mount(s, app);
  Element* box = document_box(s);
  EXPECT(s.doc.focus == box);
  Rect r = s.box(box);
  EXPECT_EQ(r.x0, 0.0f);
  EXPECT_EQ(r.x1, 1366.0f);
  EXPECT_EQ(r.y0, 40.0f);
  EXPECT_EQ(r.y1, 744.0f);
  EXPECT_EQ(s.box(s.get_by_test_id("editor-status-line")).y1, 768.0f);
  REQUIRE(box->first);
  EXPECT_EQ(text_box(s).x0, 40.0f);
  EXPECT_EQ(text_box(s).x1, 1326.0f);
  s.type(box, "# Notes");
  const model::Node* first = app.ed.state()->doc->child(0);
  REQUIRE_EQ(first->type->name, "heading");
  EXPECT_EQ(first->text_content().str(), "Notes");
  EXPECT_EQ(text_box(s).x0, 40.0f);
  EXPECT_EQ(text_box(s).x1, 1102.0f);
  const struct {
    f32 width, right;
  } widths[] = {{900, 636}, {899, 859}, {800, 760}};
  for (const auto& w : widths) {
    s.resize({w.width, 600});
    EXPECT_EQ(s.box(document_box(s)).x1, w.width);
    EXPECT_EQ(text_box(s).x0, 40.0f);
    EXPECT_EQ(text_box(s).x1, w.right);
  }
  // The last heading made a paragraph again: the column goes, and the text takes its room back.
  s.resize({1366, 768});
  EXPECT_EQ(text_box(s).x1, 1102.0f);
  model::Transaction tr = app.ed.state()->tr();
  tr.set_block_type(0, 1, app.ed.state()->schema()->node_type("paragraph"));
  app.ed.dispatch(tr);
  s.act();
  EXPECT_EQ(text_box(s).x0, 40.0f);
  EXPECT_EQ(text_box(s).x1, 1326.0f);
}

// A key that types cp where the focus is, as Screen::type does without its click first.
static void type_key(Screen& s, Key k, u8 mods, u32 cp) {
  platform::Event e = {.kind = platform::EventKind::KeyDown, .mods = mods, .key = k};
  e.time = s.clock;
  const bool prevented = s.rt.input(e).prevented;
  s.act();
  if (!prevented) {
    e = {.kind = platform::EventKind::Text, .mods = mods, .codepoint = cp};
    e.time = s.clock;
    s.rt.input(e);
    s.act();
  }
  e = {.kind = platform::EventKind::KeyUp, .mods = mods, .key = k};
  e.time = s.clock;
  s.rt.input(e);
  s.act();
}

// A press in a margin beside the text lands in the document, so typing goes on there. Before, a
// press 20 px left of the column took the focus off the document, and M then typed nothing.
TEST(editor_app_press_in_the_margin_types_in_the_document) {
  Fixture f;
  f.s.click_at({20, 300});
  EXPECT(f.s.doc.focus == document_box(f.s));
  type_key(f.s, Key::M, platform::ModShift, 'M');
  EXPECT_EQ(f.blocks().str(), "M");
  f.s.click_at({1004, 700});
  type_key(f.s, Key::N, platform::ModShift, 'N');
  EXPECT_EQ(f.blocks().str(), "MN");
}

// The outline's list against a walk over the whole document: the same headings, with their block
// indices and nodes.
static bool outline_is_the_walk(const model::EditorState& state) {
  const editor_app::Outline* o = editor_app::outline_in(state);
  if (!o) return false;
  const model::Node* doc = state.doc.get();
  u32 k = 0;
  for (i32 i = 0; i < doc->child_count(); ++i) {
    const model::Node* n = doc->child(i);
    if (!editor_app::is_heading(n)) continue;
    if (k == o->headings.len || o->headings[k].block != (u32)i || o->headings[k].node.get() != n) return false;
    ++k;
  }
  return k == o->headings.len;
}

// A 10,000-block document: "## Part 0" to "## Part 49" at block 200 x i, each before 199
// paragraphs ("p 0.1" to "p 0.199").
static String parts_file() {
  String text;
  for (i32 i = 0; i < 50; ++i) {
    text.appendf("## Part %d\n\n", i);
    for (i32 j = 1; j < 200; ++j) text.appendf("p %d.%d\n\n", i, j);
  }
  return text;
}

// The outline follows each transaction from the blocks its steps changed. In a 10,000-block
// document with 50 headings ("## Part 0" to "## Part 49", each before 199 paragraphs), a key in a
// paragraph looks at that paragraph only (1 block scanned, 1 changed) and keeps the list (the same
// object), so the outline's tick stays and its column does not render again; "# " typed at the
// start of a paragraph makes it a heading, the 51st, again 1 block per key. A walk over the
// document per key would scan 10,000 blocks.
TEST(editor_app_outline_scans_the_changed_blocks) {
  ArenaScope scope(scratch());
  TempDir dir("edoutline");
  const Str path = dir.at("long.md");
  REQUIRE(write_file(path, parts_file().str()));
  Fixture f(path);
  REQUIRE_EQ(f.app.ed.state()->doc->child_count(), 10000);
  const editor_app::Outline* before = editor_app::outline_in(*f.app.ed.state());
  REQUIRE(before);
  REQUIRE_EQ(before->headings.len, 50u);
  EXPECT_EQ(before->headings[25].block, 5000u);
  const auto caret = [&](i32 pos) {
    model::Transaction tr = f.app.ed.state()->tr();
    tr.set_selection(model::text_selection(tr.doc.get(), pos));
    f.app.ed.dispatch(tr);
    f.s.act();
  };
  // Each key: blocks scanned (and changed) since the last.
  editor_app::OutlineWork last = f.app.outline_work;
  const auto key = [&](Key k, u8 mods, u32 cp, u64* changed) {
    type_key(f.s, k, mods, cp);
    const u64 scanned = f.app.outline_work.scanned - last.scanned;
    *changed = f.app.outline_work.changed - last.changed;
    last = f.app.outline_work;
    return scanned;
  };
  const i32 end = f.end_of("p 25.1");  // block 5001
  caret(end);
  f.app.ed.scroll_to_block(4995);  // block 5001 in view: the key does not scroll
  f.s.act();
  const u32 tick = f.app.outline_tick.get();
  u64 changed = 0;
  EXPECT_EQ(key(Key::X, 0, 'x', &changed), 1u);
  EXPECT_EQ(changed, 1u);
  EXPECT(editor_app::outline_in(*f.app.ed.state()) == before);
  EXPECT_EQ(f.app.outline_tick.get(), tick);
  caret(end - 6);  // the start of "p 25.1x"
  EXPECT_EQ(key(Key::Num3, platform::ModShift, '#', &changed), 1u);
  EXPECT_EQ(changed, 1u);
  const u64 scanned = key(Key::Space, 0, ' ', &changed);
  EXPECT(scanned <= 2 * changed && changed <= 2);
  const model::Node* made = f.app.ed.state()->doc->child(5001);
  EXPECT_EQ(made->type->name, "heading");
  EXPECT_EQ(made->text_content().str(), "p 25.1x");
  const editor_app::Outline* after = editor_app::outline_in(*f.app.ed.state());
  REQUIRE_EQ(after->headings.len, 51u);
  EXPECT_EQ(after->headings[26].block, 5001u);
  EXPECT(after->headings[26].node.get() == made);
  EXPECT_EQ(after->headings[27].block, 5200u);
  EXPECT(outline_is_the_walk(*f.app.ed.state()));
}

// The outline after any edit is the walk's: 300 transactions of 1 to 3 random steps on a 40-block
// document (typing, a block made a heading or a paragraph, blocks deleted, inserted, split and
// joined), so that one transaction's steps change blocks far apart, side by side or the same ones.
TEST(editor_app_outline_follows_every_change) {
  editor_app::App app;
  model::StateRef state = editor_app::empty_state(&app);
  const model::Schema* schema = state->schema();
  const model::NodeType* paragraph = schema->node_type("paragraph");
  const model::NodeType* heading = schema->node_type("heading");
  REQUIRE(paragraph && heading);
  u64 seed = 7;
  const auto random = [&](u32 n) {  // 0 to n - 1
    seed = seed * 6364136223846793005ull + 1442695040888963407ull;
    return (u32)((seed >> 33) % n);
  };
  const auto block = [&](bool head) {
    const model::NodeRef text = model::text_node(schema, "ab");
    if (!head) return paragraph->create_with(nullptr, text.get());
    const model::AttrsRef level = model::attrs(heading, "level", (i32)(1 + random(3)));
    return heading->create_with(level.get(), text.get());
  };
  Array<model::NodeRef> blocks;
  Array<const model::Node*> nodes;
  for (u32 i = 0; i < 40; ++i) blocks.push(block(i % 5 == 0));
  for (const model::NodeRef& b : blocks) nodes.push(b.get());
  const model::Fragment content = model::Fragment::from_array(nodes.slice());
  const model::NodeRef doc = schema->top_node_type->create(nullptr, &content);
  state = editor_app::new_state(&app, doc.get());
  REQUIRE(outline_is_the_walk(*state));
  for (u32 t = 0; t < 300; ++t) {
    model::Transaction tr = state->tr();
    for (u32 steps = 1 + random(3); steps; --steps) {
      const model::Node* d = tr.doc.get();
      const u32 n = (u32)d->child_count();
      const u32 b = random(n);
      const model::Fragment& children = d->content();
      const i32 at = children.offset_at((i32)b);
      const i32 inside = at + 1 + (i32)random((u32)d->child((i32)b)->content_size() + 1);
      switch (random(7)) {
        case 0: tr.insert_text("x", inside); break;
        case 1: {
          const model::AttrsRef level = model::attrs(heading, "level", (i32)(1 + random(3)));
          tr.set_block_type(at, at + 1, heading, level.get());
          break;
        }
        case 2: tr.set_block_type(at, at + 1, paragraph); break;
        case 3:
          if (n > 3) tr.delete_(at, children.offset_at((i32)min(n, b + 1 + random(2))));
          break;
        case 4: {
          const model::NodeRef node = block(random(2) == 0);
          tr.insert(children.offset_at((i32)random(n + 1)), node.get());
          break;
        }
        case 5: tr.split(inside); break;
        default:
          if (b > 0 && model::can_join(d, at)) tr.join(at);
          break;
      }
    }
    state = state->apply(tr);
    if (!outline_is_the_walk(*state)) {
      test::fail(__FILE__, __LINE__, "transaction %u: the outline is not the walk's", t);
      return;
    }
  }
}

// The text of the entry the outline's column marks (aria-current="location"); empty: none.
static String marked(Screen& s) {
  Element* column = s.query_by_test_id("editor-outline");
  if (!column) return {};
  for (Element* item : s.within(column).query_all_by_role(Role::Button)) {
    const ui::Attr* current = ui::find_attr(item, "aria-current");
    if (current && current->value == Str("location")) return ui::testing::text_content(item);
  }
  return {};
}

// The heading at the view's top by a scan of the headings in order: the last one whose top is at
// or above the view's top edge.
static String top_heading(editor_app::App& app) {
  const editor_app::Outline* o = editor_app::outline_in(*app.ed.state());
  const f64 offset = app.ed.scroll_offset();
  u32 k = 0;
  while (k < o->headings.len && app.ed.block_top(o->headings[k].block) <= offset + 0.5) ++k;
  return k ? o->headings[k - 1].node->text_content() : String();
}

// The column's entry for the heading named text.
static Element* outline_entry(Screen& s, Str text) {
  Element* column = s.get_by_test_id("editor-outline");
  return column ? s.within(column).get_by_role(Role::Button, text) : nullptr;
}

constexpr Str kNested = "# A\n\n### B\n\n## C\n\n### D\n\ntext\n";

// The outline lists the headings in a 200 px column at the window's top right, titled "On this
// page", each under the last heading before it with a lower level, 12 px further in: in a 1366 px
// window the column spans x 1126 to 1326 and "# A", "### B", "## C", "### D" start their text at
// x 1138, 1150, 1150 and 1162. A document without a heading has no outline; "# Notes" typed brings
// it, with Notes marked.
TEST(editor_app_outline_nests_the_headings) {
  {
    editor_app::App app;
    Screen s({.viewport = {1366, 768}});
    mount(s, app);
    EXPECT(!s.query_by_test_id("editor-outline"));
    EXPECT(!s.query_by_role(Role::Button, "On this page"));
    s.type(document_box(s), "# Notes");
    REQUIRE(s.query_by_test_id("editor-outline"));
    EXPECT_EQ(marked(s).str(), "Notes");
  }
  ArenaScope scope(scratch());
  TempDir dir("ednest");
  const Str path = dir.at("nest.md");
  REQUIRE(write_file(path, kNested));
  Fixture f(path);
  f.s.resize({1366, 768});
  Element* column = f.s.get_by_test_id("editor-outline");
  REQUIRE(column);
  EXPECT_EQ(ui::testing::role_of(column), Role::Navigation);
  EXPECT_EQ(ui::testing::accessible_name(column).str(), "On this page");
  const Rect c = f.s.box(column);
  EXPECT_EQ(c.x0, 1126.0f);
  EXPECT_EQ(c.x1, 1326.0f);
  EXPECT(f.s.within(column).query_by_text("On this page"));
  const Array<Element*> items = f.s.within(column).get_all_by_role(Role::Button);
  REQUIRE_EQ(items.len, 4u);
  const Str names[] = {"A", "B", "C", "D"};
  const f32 x[] = {1138, 1150, 1150, 1162};
  for (u32 i = 0; i < 4; ++i) {
    EXPECT_EQ(ui::testing::text_content(items[i]).str(), names[i]);
    REQUIRE(items[i]->first);
    EXPECT_EQ(f.s.box(items[i]->first).x0, x[i]);
  }
  EXPECT_EQ(marked(f.s).str(), "A");
  // The marked entry in the primary color, its text and its 2 px bar (#2563EB in the light theme);
  // the others in the muted text (#71717A).
  EXPECT_EQ(items[0]->style->text.color, rgb(0x2563EB));
  EXPECT_EQ(items[0]->style->border_color[ui::SideLeft], rgb(0x2563EB));
  EXPECT_EQ(items[0]->style->layout.border[ui::SideLeft], 2.0f);
  EXPECT_EQ(items[1]->style->text.color, rgb(0x71717A));
  Element* button = f.s.get_by_role(Role::Button, "On this page");
  REQUIRE(button);
  EXPECT_EQ(button->style->layout.display, ui::Display::None);
}

// Below 900 px the outline is a button at the window's top right (x 768 to 792 at 800 px) that
// opens it in a popover. An entry's click closes the popover and gives the document the focus with
// the caret at the start of the heading: X then types "XC".
TEST(editor_app_outline_popover_below_900_px) {
  ArenaScope scope(scratch());
  TempDir dir("edpopover");
  const Str path = dir.at("nest.md");
  REQUIRE(write_file(path, kNested));
  Fixture f(path);
  f.s.resize({800, 600});
  Element* column = f.s.get_by_test_id("editor-outline");
  REQUIRE(column);
  EXPECT_EQ(column->style->layout.display, ui::Display::None);
  Element* button = f.s.get_by_role(Role::Button, "On this page");
  REQUIRE(button);
  const Rect b = f.s.box(button);
  EXPECT_EQ(b.x0, 768.0f);
  EXPECT_EQ(b.x1, 792.0f);
  EXPECT(!f.s.query_by_role(Role::Dialog));
  f.s.click(button);
  Element* dialog = f.s.get_by_role(Role::Dialog);
  REQUIRE(dialog);
  Element* nav = f.s.within(dialog).get_by_role(Role::Navigation, "On this page");
  REQUIRE(nav);
  const Array<Element*> items = f.s.within(nav).get_all_by_role(Role::Button);
  REQUIRE_EQ(items.len, 4u);
  EXPECT_EQ(ui::testing::text_content(items[2]).str(), "C");
  f.s.click(items[2]);
  EXPECT(!f.s.query_by_role(Role::Dialog));
  EXPECT(f.s.doc.focus == document_box(f.s));
  const model::StateRef state = f.app.ed.state();
  EXPECT_EQ(state->selection.head(), state->doc->content().offset_at(2) + 1);
  type_key(f.s, Key::X, platform::ModShift, 'X');
  EXPECT_EQ(f.blocks().str(), "A|B|XC|D|text");
}

// The outline marks the heading at the view's top: the last one whose top is at or above it, by a
// binary search over the headings' tops (at most 6 read for 50 headings). With "## Part i" at block
// 200 x i: block 2,001 at the top marks Part 10; Part 10 at the top marks it, and a wheel notch up
// from there (100 px, 40 on macOS) marks Part 9; block 8,001 marks Part 40, and the column's list
// scrolls to its entry.
TEST(editor_app_outline_marks_the_heading_at_the_top) {
#if IW_OS_MACOS
  constexpr f32 kNotch = 40.f;  // ui::wheel_delta's step for a coarse notch
#else
  constexpr f32 kNotch = 100.f;
#endif
  ArenaScope scope(scratch());
  TempDir dir("edspy");
  const Str path = dir.at("parts.md");
  REQUIRE(write_file(path, parts_file().str()));
  Fixture f(path);
  f.s.resize({1366, 768});
  const editor::EditorHandle& ed = f.app.ed;
  EXPECT_EQ(marked(f.s).str(), "Part 0");
  ed.scroll_to_block(2001);
  f.s.act();
  EXPECT_EQ(ed.scroll_offset(), ed.block_top(2001));
  EXPECT_EQ(marked(f.s).str(), "Part 10");
  EXPECT_EQ(top_heading(f.app).str(), "Part 10");
  const u64 tops = f.app.outline_work.tops;
  EXPECT_EQ(editor_app::outline_marked(&f.app), 10u);
  EXPECTF(f.app.outline_work.tops - tops <= 6, "%llu tops read", (unsigned long long)(f.app.outline_work.tops - tops));
  ed.scroll_to_block(2000);
  f.s.act();
  EXPECT_EQ(ed.scroll_offset(), ed.block_top(2000));
  EXPECT_EQ(marked(f.s).str(), "Part 10");
  f.s.wheel(document_box(f.s), {0, 1});
  EXPECT_EQ(ed.scroll_offset(), ed.block_top(2000) - kNotch);
  EXPECT_EQ(marked(f.s).str(), "Part 9");
  EXPECT_EQ(top_heading(f.app).str(), "Part 9");
  ed.scroll_to_block(8001);
  f.s.act();
  EXPECT_EQ(marked(f.s).str(), "Part 40");
  EXPECT_EQ(top_heading(f.app).str(), "Part 40");
  Element* entry = outline_entry(f.s, "Part 40");
  REQUIRE(entry);
  const Rect r = f.s.box(entry), list = f.s.box(entry->parent);
  EXPECTF(r.y0 >= list.y0 && r.y1 <= list.y1, "entry y %.1f to %.1f, list y %.1f to %.1f", r.y0, r.y1, list.y0, list.y1);
}

// An entry's click brings its heading to the view's top, puts the caret at its start and gives the
// document the focus: Part 10 (block 2,000) at scroll_offset() == block_top(2000), the caret at
// the heading's first position, and X types "XPart 10".
TEST(editor_app_outline_click_goes_to_the_heading) {
  ArenaScope scope(scratch());
  TempDir dir("edclick");
  const Str path = dir.at("parts.md");
  REQUIRE(write_file(path, parts_file().str()));
  Fixture f(path);
  f.s.resize({1366, 768});
  const editor::EditorHandle& ed = f.app.ed;
  Element* entry = outline_entry(f.s, "Part 10");
  REQUIRE(entry);
  f.s.click(entry);
  EXPECT_EQ(ed.scroll_offset(), ed.block_top(2000));
  EXPECT(f.s.doc.focus == document_box(f.s));
  const model::StateRef state = ed.state();
  EXPECT_EQ(state->selection.head(), state->doc->content().offset_at(2000) + 1);
  EXPECT_EQ(marked(f.s).str(), "Part 10");
  type_key(f.s, Key::X, platform::ModShift, 'X');
  EXPECT_EQ(ed.state()->doc->child(2000)->text_content().str(), "XPart 10");
  EXPECT_EQ(marked(f.s).str(), "XPart 10");
}

// A heading near the end cannot come to the view's top: with "# End" at block 9,990 of 10,000 its
// entry's click stops the view at scroll_max(), below End's top, where the last heading at or
// above the top is "# Middle" (block 5,000). The outline marks End there all the same, and still
// after X typed in it; a wheel notch up marks Middle. "# Start" (block 0) marks at offset 0: the
// textbox's top padding is around the scrolled list, not in it, so block_top(0) is 0 too.
TEST(editor_app_outline_marks_a_heading_the_view_cannot_bring_to_the_top) {
  ArenaScope scope(scratch());
  TempDir dir("edend");
  const Str path = dir.at("end.md");
  String text;
  for (i32 i = 0; i < 10000; ++i) {
    if (i == 0) text.append("# Start\n\n");
    else if (i == 5000) text.append("# Middle\n\n");
    else if (i == 9990) text.append("# End\n\n");
    else text.appendf("p %d\n\n", i);
  }
  REQUIRE(write_file(path, text.str()));
  Fixture f(path);
  f.s.resize({1366, 768});
  const editor::EditorHandle& ed = f.app.ed;
  EXPECT_EQ(marked(f.s).str(), "Start");
  f.s.click(outline_entry(f.s, "End"));
  EXPECT_EQ(ed.scroll_offset(), ed.scroll_max());
  EXPECT(ed.scroll_max() < ed.block_top(9990));
  EXPECT_EQ(top_heading(f.app).str(), "Middle");
  EXPECT_EQ(marked(f.s).str(), "End");
  type_key(f.s, Key::X, platform::ModShift, 'X');
  EXPECT_EQ(ed.state()->doc->child(9990)->text_content().str(), "XEnd");
  EXPECT_EQ(marked(f.s).str(), "XEnd");
  f.s.wheel(document_box(f.s), {0, 1});
  EXPECT(ed.scroll_offset() < ed.scroll_max());
  EXPECT_EQ(marked(f.s).str(), "Middle");
  f.s.click(outline_entry(f.s, "Start"));
  EXPECT_EQ(ed.scroll_offset(), 0.0);
  EXPECT_EQ(ed.block_top(0), 0.0);
  EXPECT_EQ(marked(f.s).str(), "Start");
  EXPECT_EQ(ed.state()->selection.head(), 1);
}

// A heading within half a pixel below the view's top counts as at the top: with headings whose tops
// are 0 and 100.5, offset 100.0 marks the second and offset 99.9 the first.
TEST(editor_app_outline_marks_a_heading_half_a_pixel_below) {
  Array<editor_app::Heading> headings;
  headings.push(editor_app::Heading{.block = 0});
  headings.push(editor_app::Heading{.block = 1});
  const f64 tops[] = {0.0, 100.5};
  const auto top = [&](u32 block) { return tops[block]; };
  EXPECT_EQ(editor_app::active_heading(headings, 100.0, top), 1u);
  EXPECT_EQ(editor_app::active_heading(headings, 99.9, top), 0u);
}

// The menus list what the plugins provide: Insert > Table inserts a table with all of them; without
// them there is no Insert menu and no Format > Bold, but headings stay (the blocks plugin's).
TEST(editor_app_menus_follow_the_plugins) {
  {
    editor_app::App app;
    Screen s;
    mount(s, app);
    s.click(trigger(s, "Insert"));
    Element* table = entry(s, "Table");
    REQUIRE(table);
    s.click(table);
    const model::StateRef state = app.ed.state();
    bool inserted = false;
    for (i32 i = 0; i < state->doc->child_count(); ++i) inserted |= state->doc->child(i)->type->name == Str("table");
    EXPECT(inserted);
  }
  editor_app::App app;
  app.plugins = editor_app::PluginSet::None;
  Screen s;
  mount(s, app);
  EXPECT(trigger(s, "File") && trigger(s, "Edit") && trigger(s, "Format"));
  EXPECT(!trigger(s, "Insert"));
  s.click(trigger(s, "Format"));
  EXPECT(entry(s, "Heading 1"));
  EXPECT(!entry(s, "Bold"));
  EXPECT(!entry(s, "Bulleted list"));
}

// Mod-Shift-x strikes through (the app's keymap). Mod-Shift-s is Save As: the file keys run before
// the marks plugin's strike on the same keys, so it opens the Save dialog and strikes nothing.
TEST(editor_app_strike_keys) {
  Fixture f;
  f.s.type(document_box(f.s), "abc");
  f.s.key(Key::A, kMod);
  const model::MarkType* strike = f.app.ed.state()->schema()->mark_type("strike");
  REQUIRE(strike);
  auto struck = [&] { return f.app.ed.state()->doc->range_has_mark(1, 4, strike); };
  EXPECT(!struck());
  f.s.key(Key::X, kMod | platform::ModShift);
  EXPECT(struck());
  f.s.key(Key::X, kMod | platform::ModShift);
  EXPECT(!struck());
  f.s.key(Key::S, kMod | platform::ModShift);
  EXPECT(!struck());
  REQUIRE(f.host.done);
  EXPECT(f.host.kind == platform::FileDialogKind::Save);
  f.host.answer({});
}

static String shortcut(Str binding, bool mac) {
  String out;
  editor_app::shortcut_text(binding, out, mac);
  return out;
}

// A menu entry shows the keys that run it, as the platform names them.
TEST(editor_app_menu_shows_the_keys) {
  EXPECT_EQ(shortcut("Mod-Shift-x", false).str(), "Ctrl+Shift+X");
  EXPECT_EQ(shortcut("Mod-Shift-x", true).str(), "Cmd+Shift+X");
  EXPECT_EQ(shortcut("Mod-Alt-0", true).str(), "Cmd+Option+0");
  EXPECT_EQ(shortcut("Mod-,", false).str(), "Ctrl+,");
  EXPECT_EQ(shortcut("Mod--", false).str(), "Ctrl+-");
  editor_app::App app;
  Screen s;
  mount(s, app);
  s.click(trigger(s, "Format"));
  EXPECT_EQ(ui::testing::text_content(entry(s, "Strikethrough")).str(),
            model::kMacKeys ? Str("StrikethroughCmd+Shift+X") : Str("StrikethroughCtrl+Shift+X"));
}

// Format > Bold bolds the selection and gives the focus back to the document: the next keys edit it.
TEST(editor_app_menu_entry_returns_focus) {
  editor_app::App app;
  Screen s;
  mount(s, app);
  Element* box = document_box(s);
  s.type(box, "abc");
  s.key(Key::A, kMod);
  s.click(trigger(s, "Format"));
  REQUIRE(s.query_by_role(Role::Menu));
  s.click(entry(s, "Bold"));
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(s.doc.focus == box);
  const model::MarkType* strong = app.ed.state()->schema()->mark_type("strong");
  EXPECT(app.ed.state()->doc->range_has_mark(1, 4, strong));
  s.key(Key::B, kMod);
  EXPECT(!app.ed.state()->doc->range_has_mark(1, 4, strong));
}

// F10 enters the menu bar and Escape leaves it for the document; Escape in an open menu closes it
// (back to its trigger), and the next one leaves the bar.
TEST(editor_app_escape_leaves_the_menubar) {
  editor_app::App app;
  Screen s;
  mount(s, app);
  Element* box = document_box(s);
  REQUIRE(s.doc.focus == box);
  s.key(Key::F10);
  EXPECT(s.doc.focus == trigger(s, "File"));
  s.key(Key::Escape);
  EXPECT(s.doc.focus == box);
  Element* format = trigger(s, "Format");
  s.click(format);
  REQUIRE(s.query_by_role(Role::Menu));
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::Menu));
  EXPECT(s.doc.focus == format);
  s.key(Key::Escape);
  EXPECT(s.doc.focus == box);
}

// An entry whose command cannot run now is disabled: Undo before any edit.
TEST(editor_app_menu_disables_what_cannot_run) {
  editor_app::App app;
  Screen s;
  mount(s, app);
  s.click(trigger(s, "Edit"));
  EXPECT(ui::testing::is_disabled(entry(s, "Undo")));
  EXPECT(ui::testing::is_disabled(entry(s, "Redo")));
  EXPECT(!ui::testing::is_disabled(entry(s, "Select all")));
  s.key(Key::Escape);
  s.type(document_box(s), "a");
  s.click(trigger(s, "Edit"));
  Element* undo = entry(s, "Undo");
  REQUIRE(undo);
  EXPECT(!ui::testing::is_disabled(undo));
  s.click(undo);
  EXPECT_EQ(app.ed.state()->doc->text_content().str(), "");
}

// ---------------------------------------------------------------------------------------------
// Page links and the suggestions

// A page link is written [[Title]] and reads back as the same link: "[[Quarterly planning notes]]"
// for a link to "Quarterly planning notes"; "[[Notes]] and [[Plan]]" reads as two links around
// " and ". Text that would read as a link gets a backslash: the text "[[x]]" is written \[[x]] and
// reads back as that text. A title with a | is no link: "[[a|b]]" reads as text.
TEST(editor_app_page_link_markdown) {
  const model::PluginRef plugins[] = {model::blocks_plugin(), editor_app::page_link_plugin()};
  const model::StateRef state = model::state_create({.plugins = {plugins, IW_COUNT(plugins)}});
  REQUIRE(state);
  const model::Schema* schema = state->schema();
  const model::NodeType* link = schema->node_type("page_link");
  REQUIRE(link);
  const auto doc_of = [&](const model::Node* child) {
    const model::NodeRef p = schema->node_type("paragraph")->create_with(nullptr, child);
    return schema->top_node_type->create_with(nullptr, p.get());
  };
  const auto write = [&](const model::Node* doc) { return format::serialize(*state, &format::kMarkdownFormat, doc).data; };
  const auto read = [&](Str md) { return format::deserialize(*state, &format::kMarkdownFormat, md).doc; };
  const model::AttrInit a[] = {{"title", model::Value::string("Quarterly planning notes")}};
  const model::AttrsRef attrs = link->compute_attrs({a, 1});
  const model::NodeRef chip = link->create(attrs.get());
  const model::NodeRef linked = doc_of(chip.get());
  const String md = write(linked.get());
  EXPECT_EQ(md.str(), "[[Quarterly planning notes]]");
  const model::NodeRef back = read(md.str());
  REQUIRE(back);
  EXPECT(back->eq(linked.get()));

  const model::NodeRef two = read("[[Notes]] and [[Plan]]");
  REQUIRE(two);
  const model::Node* para = two->child(0);
  REQUIRE_EQ(para->child_count(), 3);
  EXPECT_EQ(para->child(0)->attr("title").str(), "Notes");
  EXPECT_EQ(para->child(1)->text_content().str(), " and ");
  EXPECT_EQ(para->child(2)->attr("title").str(), "Plan");

  const model::NodeRef text = model::text_node(schema, "[[x]]");
  const model::NodeRef plain = doc_of(text.get());
  const String escaped = write(plain.get());
  EXPECT_EQ(escaped.str(), "\\[[x]]");
  const model::NodeRef again = read(escaped.str());
  REQUIRE(again);
  EXPECT(again->eq(plain.get()));

  const model::NodeRef piped = read("[[a|b]]");
  REQUIRE(piped);
  EXPECT_EQ(piped->child(0)->child_count(), 1);
  EXPECT_EQ(piped->child(0)->text_content().str(), "[[a|b]]");
}

// "[[" starts a page suggestion, whose query may hold spaces: typing "See [[Quarterly pla" opens it
// over "[[Quarterly pla" (positions 5 to 20), and insert_page_link puts a link to "Quarterly
// planning notes" there, the caret after it (6), the suggestion closed. "/" starts the Insert
// suggestion at a textblock's start only: "/ta" opens it with the query "ta", "a /ta" does not.
TEST(editor_app_page_link_suggestion) {
  const model::PluginRef plugins[] = {model::blocks_plugin(), editor_app::page_link_plugin(), editor_app::slash_plugin()};
  model::StateRef state = model::state_create({.plugins = {plugins, IW_COUNT(plugins)}});
  REQUIRE(state);
  const model::StateRef empty = state;
  const auto type = [&](Str text) {
    model::Transaction tr = state->tr();
    tr.insert_text(text);
    state = state->apply(tr);
  };
  const auto open = [&](const model::Plugin* p) -> const model::SuggestState* {
    const model::SuggestState* s = model::suggest_state(*state, p);
    return s && s->open() ? s : nullptr;
  };
  type("See [[Quarterly pla");
  const model::SuggestState* s = open(editor_app::page_link_suggest(*state));
  REQUIRE(s);
  EXPECT_EQ(s->from, 5);
  EXPECT_EQ(s->to, 20);
  EXPECT_EQ(s->query.str(), "Quarterly pla");
  EXPECT(!open(editor_app::slash_suggest(*state)));
  const model::StateRef before = state;
  const model::DispatchFn dispatch = [&](model::Transaction& tr) { state = state->apply(tr); };
  REQUIRE(editor_app::insert_page_link(*before, &dispatch, "Quarterly planning notes", s->from, s->to));
  const model::Node* para = state->doc->child(0);
  REQUIRE_EQ(para->child_count(), 2);
  EXPECT_EQ(para->child(0)->text_content().str(), "See ");
  EXPECT_EQ(para->child(1)->attr("title").str(), "Quarterly planning notes");
  EXPECT_EQ(state->selection.from(), 6);
  EXPECT(!open(editor_app::page_link_suggest(*state)));

  state = empty;
  type("/ta");
  const model::SuggestState* slash = open(editor_app::slash_suggest(*state));
  REQUIRE(slash);
  EXPECT_EQ(slash->from, 1);
  EXPECT_EQ(slash->query.str(), "ta");
  EXPECT(!open(editor_app::page_link_suggest(*state)));
  state = empty;
  type("a /ta");
  EXPECT(!open(editor_app::slash_suggest(*state)));
}

// A document with the plugins the menus read, typed one character per change 100 ms apart, so the
// history groups the typing into one undo event, as in the window.
struct MenuDoc {
  model::StateRef state;
  u64 time = 1000;
  model::DispatchFn dispatch;

  explicit MenuDoc(bool all = true) {
    static const model::MentionTrigger kTriggers[] = {{.trigger = "@", .kind = "user", .allow_spaces = true}};
    Array<model::PluginRef> plugins;
    plugins.push(model::blocks_plugin());
    plugins.push(model::history_plugin());
    if (all) {
      plugins.push(model::lists_plugin());
      plugins.push(model::quote_divider_plugin());
      plugins.push(model::code_block_plugin());
      plugins.push(model::toggle_callout_plugin());
      plugins.push(model::tables_plugin());
      plugins.push(model::mention_plugin({.triggers = {kTriggers, IW_COUNT(kTriggers)}}));
    }
    plugins.push(editor_app::page_link_plugin());
    plugins.push(editor_app::slash_plugin());
    state = model::state_create({.plugins = plugins.slice()});
    MenuDoc* self = this;
    dispatch = [self](model::Transaction& tr) {
      tr.set_time(self->time += 100);
      self->state = self->state->apply(tr);
    };
  }
  void type(Str text) {
    for (usize i = 0; i < text.len(); i++) {
      model::Transaction tr = state->tr();
      tr.insert_text(sub(text, i, 1));
      dispatch(tr);
    }
  }
  // The open menu's items, their labels joined with |.
  String items(Slice<const String> pages = {}) {
    Array<editor_app::MenuItem> out;
    editor_app::menu_items(*state, editor_app::open_menu(*state), pages, out);
    String s;
    for (usize i = 0; i < out.len; i++) {
      if (i) s.append('|');
      s.append(out[i].label);
    }
    return s;
  }
  // Chooses the open menu's item labelled label.
  bool choose(Str label, Slice<const String> pages = {}) {
    const model::StateRef keep = state;
    const editor_app::MenuMatch match = editor_app::open_menu(*keep);
    Array<editor_app::MenuItem> out;
    editor_app::menu_items(*keep, match, pages, out);
    for (const editor_app::MenuItem& item : out)
      if (item.label == label) return editor_app::menu_choose_item(*keep, &dispatch, nullptr, match, item, pages);
    return false;
  }
};

// A query matches the start of a word, in any ASCII case: "da", "WH" and "dana w" match "Dana
// Whitfield", "ana" does not. "@Da" lists Dana Whitfield and Dario Costa; "[[Qu" lists "Quarterly
// planning notes" and "Quick start", not "Roadmap"; "/ta" lists Table and Task list; "/hr" finds
// Divider by an alias. "/" in a paragraph lists all but Paragraph (it is one), and without the
// plugins that register the other commands only the headings. In "@Dana [[Qu" both "@" and "[["
// match and the Pages menu shows, as "[[" starts last. 60 pages list 50.
TEST(editor_app_menu_items) {
  EXPECT(editor_app::menu_matches("Dana Whitfield", "da"));
  EXPECT(editor_app::menu_matches("Dana Whitfield", "WH"));
  EXPECT(editor_app::menu_matches("Dana Whitfield", "dana w"));
  EXPECT(editor_app::menu_matches("2026-q4-plan", "q4"));
  EXPECT(!editor_app::menu_matches("Dana Whitfield", "ana"));
  EXPECT(editor_app::menu_matches("Dana Whitfield", ""));

  const String pages[] = {String(Str("Quarterly planning notes")), String(Str("Quick start")), String(Str("Roadmap"))};
  const Slice<const String> three{pages, IW_COUNT(pages)};
  {
    MenuDoc d;
    d.type("@Da");
    const editor_app::MenuMatch m = editor_app::open_menu(*d.state);
    EXPECT(m.kind == editor_app::MenuKind::People);
    EXPECT_EQ(m.from, 1);
    EXPECT_EQ(m.query, "Da");
    EXPECT_EQ(d.items().str(), "Dana Whitfield|Dario Costa");
  }
  {
    MenuDoc d;
    d.type("[[Qu");
    EXPECT(editor_app::open_menu(*d.state).kind == editor_app::MenuKind::Pages);
    EXPECT_EQ(d.items(three).str(), "Quarterly planning notes|Quick start");
    d.type(" ");
    EXPECT_EQ(d.items(three).str(), "");
  }
  {
    MenuDoc d;
    d.type("/ta");
    EXPECT(editor_app::open_menu(*d.state).kind == editor_app::MenuKind::Insert);
    EXPECT_EQ(d.items().str(), "Table|Task list");
  }
  {
    MenuDoc d;
    d.type("/hr");
    EXPECT_EQ(d.items().str(), "Divider");
  }
  {
    MenuDoc d;
    d.type("/");
    EXPECT_EQ(d.items().str(), "Table|Divider|Toggle|Callout|Heading 1|Heading 2|Heading 3|Bulleted list|Numbered list|Task "
                               "list|Quote|Code block");
  }
  {
    MenuDoc d(false);
    d.type("/");
    EXPECT_EQ(d.items().str(), "Heading 1|Heading 2|Heading 3");
  }
  {
    MenuDoc d;
    d.type("@Dana [[Qu");
    const editor_app::MenuMatch m = editor_app::open_menu(*d.state);
    EXPECT(m.kind == editor_app::MenuKind::Pages);
    EXPECT_EQ(m.from, 7);
    EXPECT_EQ(d.items(three).str(), "Quarterly planning notes|Quick start");
  }
  {
    Array<String> many;
    for (u32 i = 1; i <= 60; i++) {
      String t;
      t.appendf("Page %u", i);
      many.push(move(t));
    }
    MenuDoc d;
    d.type("[[");
    Array<editor_app::MenuItem> out;
    editor_app::menu_items(*d.state, editor_app::open_menu(*d.state), many.slice(), out);
    EXPECT_EQ(out.len, (usize)editor_app::kMenuMax);
  }
}

// Choosing replaces the trigger and query, as its own undo event: "/ta" then Table leaves a table
// and no "/ta", one undo event more than the typing (2, not 1), and one undo brings "/ta" back.
// "@Da" then Dana Whitfield leaves a mention and a space, the caret after them (3). "[[Qu" then
// Quick start leaves a link to "Quick start", the caret after it (2).
TEST(editor_app_menu_choose) {
  const String pages[] = {String(Str("Quarterly planning notes")), String(Str("Quick start"))};
  const Slice<const String> two{pages, IW_COUNT(pages)};
  {
    MenuDoc d;
    d.type("/ta");
    EXPECT_EQ(model::undo_depth(*d.state), 1u);
    REQUIRE(d.choose("Table"));
    EXPECT_EQ(d.state->doc->child(0)->type->name, "table");
    EXPECT(find(d.state->doc->text_content().str(), "/ta") < 0);
    EXPECT_EQ(model::undo_depth(*d.state), 2u);
    REQUIRE(model::run_command(model::undo(), *d.state, &d.dispatch));
    EXPECT_EQ(d.state->doc->child_count(), 1);
    EXPECT_EQ(d.state->doc->text_content().str(), "/ta");
  }
  {
    MenuDoc d;
    d.type("@Da");
    REQUIRE(d.choose("Dana Whitfield"));
    const model::Node* para = d.state->doc->child(0);
    REQUIRE_EQ(para->child_count(), 2);
    EXPECT_EQ(para->child(0)->attr("label").str(), "Dana Whitfield");
    EXPECT_EQ(para->child(0)->attr("id").str(), "dana");
    EXPECT_EQ(para->child(1)->text_content().str(), " ");
    EXPECT_EQ(d.state->selection.from(), 3);
    EXPECT_EQ(model::undo_depth(*d.state), 2u);
  }
  {
    MenuDoc d;
    d.type("[[Qu");
    REQUIRE(d.choose("Quick start", two));
    const model::Node* para = d.state->doc->child(0);
    REQUIRE_EQ(para->child_count(), 1);
    EXPECT_EQ(para->child(0)->attr("title").str(), "Quick start");
    EXPECT_EQ(d.state->selection.from(), 2);
    EXPECT_EQ(model::undo_depth(*d.state), 2u);
  }
}

// Types text where the focus is, a key per character (type_key).
static void type_text(Screen& s, Str text) {
  for (usize i = 0; i < text.len(); ++i) type_key(s, Key::Unknown, 0, (u8)text[i]);
}

// The shown menu's items joined with |, the marked one in brackets ("[Table]|Task list"); empty
// when no menu shows.
static String menu_rows(Screen& s) {
  String out;
  const Element* list = s.query_by_test_id("editor-menu");
  for (const Element* row = list ? list->first : nullptr; row; row = row->next) {
    if (out.len()) out.append('|');
    const ui::Attr* marked = ui::find_attr(row, "aria-selected");
    const bool on = marked && marked->value == Str("true");
    if (on) out.append('[');
    out.append(ui::testing::text_content(row).str());
    if (on) out.append(']');
  }
  return out;
}

// The window's menus take their keys before the text: after "@Da" the menu shows Dana Whitfield
// and Dario Costa, Down marks Dario Costa and Enter makes his mention. Escape hides the menu of
// "@Gr", and Enter then splits the paragraph as with no menu.
TEST(editor_app_menu_keys) {
  Fixture f;
  type_text(f.s, "@Da");
  EXPECT_EQ(menu_rows(f.s).str(), "[Dana Whitfield]|Dario Costa");
  f.s.key(Key::Down);
  EXPECT_EQ(menu_rows(f.s).str(), "Dana Whitfield|[Dario Costa]");
  f.s.key(Key::Enter);
  EXPECT_EQ(menu_rows(f.s).str(), "");
  const model::Node* para = f.app.ed.state()->doc->child(0);
  REQUIRE_EQ(para->child_count(), 2);
  EXPECT_EQ(para->child(0)->attr("label").str(), "Dario Costa");
  type_text(f.s, "@Gr");
  EXPECT_EQ(menu_rows(f.s).str(), "[Grace Kim]");
  f.s.key(Key::Escape);
  EXPECT_EQ(menu_rows(f.s).str(), "");
  f.s.key(Key::Enter);
  EXPECT_EQ(f.app.ed.state()->doc->child_count(), 2);
}

// "/" lists the blocks; after Down marks Divider, "t" marks Table, the first of "/t". "/ta" lists
// Table and Task list; Down and Up move the mark, Enter makes the table in place of "/ta" as one
// undo step, and Mod-z brings "/ta" back.
TEST(editor_app_menu_slash) {
  Fixture f;
  type_text(f.s, "/");
  f.s.key(Key::Down);
  EXPECT(starts_with(menu_rows(f.s).str(), "Table|[Divider]|Toggle|"));
  type_text(f.s, "t");
  EXPECT_EQ(menu_rows(f.s).str(), "[Table]|Toggle|Heading 1|Task list");
  type_text(f.s, "a");
  EXPECT_EQ(menu_rows(f.s).str(), "[Table]|Task list");
  f.s.key(Key::Down);
  EXPECT_EQ(menu_rows(f.s).str(), "Table|[Task list]");
  f.s.key(Key::Up);
  EXPECT_EQ(menu_rows(f.s).str(), "[Table]|Task list");
  const u32 depth = model::undo_depth(*f.app.ed.state());
  f.s.key(Key::Enter);
  EXPECT_EQ(f.app.ed.state()->doc->child(0)->type->name, "table");
  EXPECT_EQ(model::undo_depth(*f.app.ed.state()), depth + 1);
  EXPECT_EQ(menu_rows(f.s).str(), "");
  f.s.key(Key::Z, kMod);
  EXPECT_EQ(f.blocks().str(), "/ta");
}

// The Pages menu lists the markdown files beside the document, other than it, by title: with
// notes.md open in a folder that also holds Quick start.md, Roadmap.markdown, readme.txt and a
// folder Archive.md, "[[" lists Quick start and Roadmap. It lists the folder as "[[" opens, not
// again for "R"; Enter makes the link, which the save writes as [[Roadmap]].
TEST(editor_app_menu_pages) {
  ArenaScope scope(scratch());
  TempDir dir("edpages");
  const Str path = dir.at("notes.md");
  REQUIRE(write_file(path, "Notes\n"));
  REQUIRE(write_file(dir.at("Quick start.md"), "# Quick start\n"));
  REQUIRE(write_file(dir.at("Roadmap.markdown"), "# Roadmap\n"));
  REQUIRE(write_file(dir.at("readme.txt"), "Read me\n"));
  REQUIRE(make_dir(dir.at("Archive.md")));
  Fixture f(path);
  model::Transaction tr = f.app.ed.state()->tr();
  tr.set_selection(model::text_selection(tr.doc.get(), f.end_of("Notes")));
  f.app.ed.dispatch(tr);
  f.s.act();
  type_text(f.s, " [[");
  EXPECT(f.until([&] { return f.app.menu_work.listings == 1 && !f.app.pages_listing; }));
  EXPECT_EQ(menu_rows(f.s).str(), "[Quick start]|Roadmap");
  type_text(f.s, "R");
  EXPECT_EQ(menu_rows(f.s).str(), "[Roadmap]");
  EXPECT_EQ(f.app.menu_work.listings, 1u);
  f.s.key(Key::Enter);
  EXPECT_EQ(menu_rows(f.s).str(), "");
  f.s.key(Key::S, kMod);
  EXPECT(f.saved());
  String text;
  REQUIRE(read_file(path, &text));
  EXPECT_EQ(text.str(), "Notes [[Roadmap]]\n");
}

// While "[[" lists the folder again, the menu shows the pages listed before and Enter chooses from
// them: in notes.md beside Quick start.md and Roadmap.md, a second "[[" then Enter links Quick
// start again. Before, the listing emptied the pages under the rows shown, and Enter split the
// paragraph. A Save As to another folder drops the old folder's pages, and Ctrl+N during a listing
// drops it: Untitled has no pages, and its "[[" shows no rows (before, plan.md's folder's "plan").
TEST(editor_app_menu_pages_while_listing) {
  ArenaScope scope(scratch());
  TempDir dir("edpageslisting"), other("edpagesother");
  const Str path = dir.at("notes.md");
  REQUIRE(write_file(path, "Notes\n"));
  REQUIRE(write_file(dir.at("Quick start.md"), "# Quick start\n"));
  REQUIRE(write_file(dir.at("Roadmap.md"), "# Roadmap\n"));
  Fixture f(path);
  model::Transaction tr = f.app.ed.state()->tr();
  tr.set_selection(model::text_selection(tr.doc.get(), f.end_of("Notes")));
  f.app.ed.dispatch(tr);
  f.s.act();
  type_text(f.s, " [[");
  REQUIRE(f.until([&] { return f.app.menu_work.listings == 1 && !f.app.pages_listing; }));
  f.s.key(Key::Enter);
  EXPECT_EQ(f.blocks().str(), "Notes [[Quick start]]");
  {
    HoldResults hold;  // the second listing ends after the scope
    type_text(f.s, " [[");
    EXPECT_EQ(f.app.menu_work.listings, 2u);
    REQUIRE(f.app.pages_listing);
    EXPECT_EQ(menu_rows(f.s).str(), "[Quick start]|Roadmap");
    f.s.key(Key::Enter);
    EXPECT_EQ(f.blocks().str(), "Notes [[Quick start]] [[Quick start]]");
  }
  f.s.act();
  EXPECT_EQ(f.app.pages.len, 2u);
  f.s.key(Key::S, kMod | platform::ModShift);
  REQUIRE(f.host.done);
  f.host.answer(other.at("plan.md"));
  REQUIRE(f.saved());
  EXPECT_EQ(title(f.s).str(), "plan.md");
  EXPECT_EQ(f.app.pages.len, 0u);
  {
    HoldResults hold;
    type_text(f.s, " [[");
    REQUIRE(f.until([&] { return hold.held() > 0; }));
    f.s.key(Key::N, kMod);
    f.s.click(f.s.get_by_role(Role::Button, "Don't Save"));
    EXPECT_EQ(title(f.s).str(), "Untitled");
    EXPECT(!f.app.pages_listing);
    hold.stop();
    hold.deliver();
    REQUIRE(f.until([&] { return !f.app.pages_listing; }));
  }
  EXPECT_EQ(f.app.pages.len, 0u);
  type_text(f.s, "[[");
  EXPECT_EQ(menu_rows(f.s).str(), "");
}

// A Save As while the Pages menu shows lists the new file's folder: in notes.md beside Quick
// start.md and Roadmap.md, "[[" then Save As plan.md lists notes, Quick start and Roadmap, and "R"
// then Enter links Roadmap. Before, the menu showed no rows until it opened again, and Enter split
// "Notes [[R" in two paragraphs.
TEST(editor_app_menu_pages_after_save_as) {
  ArenaScope scope(scratch());
  TempDir dir("edpagessaveas");
  const Str path = dir.at("notes.md");
  REQUIRE(write_file(path, "Notes\n"));
  REQUIRE(write_file(dir.at("Quick start.md"), "# Quick start\n"));
  REQUIRE(write_file(dir.at("Roadmap.md"), "# Roadmap\n"));
  Fixture f(path);
  model::Transaction tr = f.app.ed.state()->tr();
  tr.set_selection(model::text_selection(tr.doc.get(), f.end_of("Notes")));
  f.app.ed.dispatch(tr);
  f.s.act();
  type_text(f.s, " [[");
  REQUIRE(f.until([&] { return f.app.menu_work.listings == 1 && !f.app.pages_listing; }));
  EXPECT_EQ(menu_rows(f.s).str(), "[Quick start]|Roadmap");
  f.s.key(Key::S, kMod | platform::ModShift);
  REQUIRE(f.host.done);
  f.host.answer(dir.at("plan.md"));
  REQUIRE(f.saved());
  EXPECT_EQ(title(f.s).str(), "plan.md");
  EXPECT_EQ(f.app.menu_work.listings, 2u);
  REQUIRE(f.until([&] { return !f.app.pages_listing; }));
  EXPECT_EQ(menu_rows(f.s).str(), "[notes]|Quick start|Roadmap");
  type_text(f.s, "R");
  EXPECT_EQ(menu_rows(f.s).str(), "[Roadmap]");
  f.s.key(Key::Enter);
  EXPECT_EQ(f.blocks().str(), "Notes [[Roadmap]]");
}

// The menu renders when what it shows changes, not per key. In the 10,000-block document a key in
// a paragraph renders it 0 times; then " @" opens People (1 render), "D" narrows it (1), Down marks
// the next item (1) and Escape hides it (1); "y" after that renders nothing.
TEST(editor_app_menu_renders_when_it_changes) {
  ArenaScope scope(scratch());
  TempDir dir("edmenu");
  const Str path = dir.at("long.md");
  REQUIRE(write_file(path, parts_file().str()));
  Fixture f(path);
  model::Transaction tr = f.app.ed.state()->tr();
  tr.set_selection(model::text_selection(tr.doc.get(), f.end_of("p 0.1")));
  f.app.ed.dispatch(tr);
  f.s.act();
  const u64 before = f.app.menu_work.renders;
  const auto renders = [&] { return f.app.menu_work.renders - before; };
  type_text(f.s, "x");
  EXPECT_EQ(renders(), 0u);
  type_text(f.s, " @");
  EXPECT_EQ(renders(), 1u);
  type_text(f.s, "D");
  EXPECT_EQ(renders(), 2u);
  EXPECT_EQ(menu_rows(f.s).str(), "[Dana Whitfield]|Dario Costa|Ines Duarte");
  f.s.key(Key::Down);
  EXPECT_EQ(renders(), 3u);
  f.s.key(Key::Escape);
  EXPECT_EQ(renders(), 4u);
  type_text(f.s, "y");
  EXPECT_EQ(renders(), 4u);
  EXPECT_EQ(menu_rows(f.s).str(), "");
}

// ---------------------------------------------------------------------------------------------
// Block move

// Alt-Up moves the caret's top-level block above the one before it, as its own undo step, with the
// caret at its place in the block. In "a", "bb", "c" and a list "x", "y": x typed after the first b
// and Alt-Up give "bxb", "a", ..., the caret still after "bx", and Mod-z gives "a", "bxb", ... back
// (the x stays). Alt-Down moves "bxb" below "c", then below the whole list, then no further. Alt-Up
// in "y" moves the list; in "a", the first block, nothing. A selection from "a" into "c" moves the
// three blocks it touches; Edit > Move block up shows Alt+Up and moves them back up. The list
// selected as a node moves up as one block and stays selected.
TEST(editor_app_block_move) {
  ArenaScope scope(scratch());
  TempDir dir("edmove");
  const Str path = dir.at("move.md");
  REQUIRE(write_file(path, "a\n\nbb\n\nc\n\n- x\n- y\n"));
  Fixture f(path);
  REQUIRE_EQ(f.blocks().str(), "a|bb|c|x|y");
  const auto select = [&](i32 anchor, i32 head) {
    model::Transaction tr = f.app.ed.state()->tr();
    tr.set_selection(model::text_selection(tr.doc.get(), anchor, head));
    f.app.ed.dispatch(tr);
    f.s.act();
  };
  const auto head = [&] { return f.app.ed.state()->selection.head(); };
  const auto alt = [&](Key k) { f.s.key(k, platform::ModAlt); };
  select(f.end_of("bb") - 1, f.end_of("bb") - 1);
  type_key(f.s, Key::X, 0, 'x');
  REQUIRE_EQ(f.blocks().str(), "a|bxb|c|x|y");
  alt(Key::Up);
  EXPECT_EQ(f.blocks().str(), "bxb|a|c|x|y");
  EXPECT_EQ(head(), f.end_of("bxb") - 1);
  f.s.key(Key::Z, kMod);
  EXPECT_EQ(f.blocks().str(), "a|bxb|c|x|y");
  alt(Key::Down);
  EXPECT_EQ(f.blocks().str(), "a|c|bxb|x|y");
  EXPECT_EQ(head(), f.end_of("bxb") - 1);
  alt(Key::Down);
  EXPECT_EQ(f.blocks().str(), "a|c|x|y|bxb");
  alt(Key::Down);
  EXPECT_EQ(f.blocks().str(), "a|c|x|y|bxb");
  select(f.end_of("y"), f.end_of("y"));
  alt(Key::Up);
  EXPECT_EQ(f.blocks().str(), "a|x|y|c|bxb");
  EXPECT_EQ(head(), f.end_of("y"));
  select(f.end_of("a"), f.end_of("a"));
  alt(Key::Up);
  EXPECT_EQ(f.blocks().str(), "a|x|y|c|bxb");
  select(f.end_of("a") - 1, f.end_of("c"));
  alt(Key::Down);
  EXPECT_EQ(f.blocks().str(), "bxb|a|x|y|c");
  EXPECT_EQ(f.app.ed.state()->selection.anchor(), f.end_of("a") - 1);
  EXPECT_EQ(head(), f.end_of("c"));
  f.s.click(trigger(f.s, "Edit"));
  Element* up = entry(f.s, "Move block up");
  REQUIRE(up);
  EXPECT_EQ(ui::testing::text_content(up).str(), model::kMacKeys ? Str("Move block upOption+Up") : Str("Move block upAlt+Up"));
  f.s.click(up);
  EXPECT_EQ(f.blocks().str(), "a|x|y|c|bxb");
  model::Transaction tr = f.app.ed.state()->tr();
  tr.set_selection(model::node_selection(tr.doc.get(), f.end_of("a") + 1));  // the list
  f.app.ed.dispatch(tr);
  f.s.act();
  alt(Key::Up);
  EXPECT_EQ(f.blocks().str(), "x|y|a|c|bxb");
  EXPECT(f.app.ed.state()->selection.is_node());
  EXPECT_EQ(f.app.ed.state()->selection.from(), 0);
}

// ---------------------------------------------------------------------------------------------
// Word count

// The words of a document by a walk over all of it: each textblock's text (text_content, which
// holds its inline leaves' text) split at ASCII white space.
static u64 words_by_walk(const model::Node* doc) {
  u64 words = 0;
  doc->descendants([&](const model::Node* n, i32, const model::Node*, i32) {
    if (!n->is_textblock()) return true;
    const String text = n->text_content();
    bool in = false;
    for (usize i = 0; i < text.len(); ++i) {
      const char c = text.str()[i];
      const bool space = c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
      if (!space && !in) ++words;
      in = !space;
    }
    return false;
  });
  return words;
}

static String words_shown(Screen& s) { return ui::testing::text_content(s.get_by_test_id("editor-words")); }

// The status line counts the words of the text: marks do not split a word ("**bo**ld" is 1), a
// hard break does, a mention counts as "@Dana Whitfield" (2) and a page link as "[[Quarterly
// planning notes]]" (3), and a rule holds none: 13 words in all. A new document has "0 words",
// "Hi" typed "1 word", " t" after it "2 words".
TEST(editor_app_words_count_what_the_text_shows) {
  {
    ArenaScope scope(scratch());
    TempDir dir("edwords");
    const Str path = dir.at("words.md");
    REQUIRE(write_file(path, "# Notes\n\n**bo**ld one\\\ntwo\n\n[@Dana Whitfield](mention:dana?kind=user) and [[Quarterly "
                             "planning notes]]\n\n---\n\n- x y\n- > q\n"));
    Fixture f(path);
    REQUIRE_EQ(f.app.ed.state()->doc->child_count(), 5);
    EXPECT_EQ(editor_app::counts_in(*f.app.ed.state())->words, 13u);
    EXPECT_EQ(words_by_walk(f.app.ed.state()->doc.get()), 13u);
    EXPECT_EQ(words_shown(f.s).str(), "13 words");
  }
  Fixture f;
  EXPECT_EQ(words_shown(f.s).str(), "0 words");
  type_key(f.s, Key::H, platform::ModShift, 'H');
  type_key(f.s, Key::I, 0, 'i');
  EXPECT_EQ(words_shown(f.s).str(), "1 word");
  type_key(f.s, Key::Space, 0, ' ');
  type_key(f.s, Key::T, 0, 't');
  EXPECT_EQ(words_shown(f.s).str(), "2 words");
}

// The count follows each transaction from the blocks its steps changed. In a 10,000-block document
// of 20,000 words ("## Part 0" to "## Part 49", each before 199 paragraphs "p 0.1" to "p 0.199"),
// a key in a paragraph reads that paragraph before and after the key (2 textblocks, 1 block
// changed). x typed in a word and a space after it keep the count's object, so the count does not
// render again; y after the space makes 20,001 words, and Backspace 20,000 again.
TEST(editor_app_words_count_the_changed_blocks) {
  ArenaScope scope(scratch());
  TempDir dir("edwordcount");
  const Str path = dir.at("long.md");
  REQUIRE(write_file(path, parts_file().str()));
  Fixture f(path);
  REQUIRE_EQ(f.app.ed.state()->doc->child_count(), 10000);
  EXPECT_EQ(words_shown(f.s).str(), "20,000 words");
  const editor_app::Counts* before = editor_app::counts_in(*f.app.ed.state());
  model::Transaction tr = f.app.ed.state()->tr();
  tr.set_selection(model::text_selection(tr.doc.get(), f.end_of("p 25.1")));
  f.app.ed.dispatch(tr);
  f.s.act();
  editor_app::CountWork last = f.app.count_work;
  u64 changed = 0;
  const auto read = [&] {  // textblocks read since the last call
    const u64 scanned = f.app.count_work.scanned - last.scanned;
    changed = f.app.count_work.changed - last.changed;
    last = f.app.count_work;
    return scanned;
  };
  const u32 tick = f.app.count_tick.get();
  type_key(f.s, Key::X, 0, 'x');
  EXPECT_EQ(read(), 2u);
  EXPECT_EQ(changed, 1u);
  type_key(f.s, Key::Space, 0, ' ');
  EXPECT_EQ(read(), 2u);
  EXPECT(editor_app::counts_in(*f.app.ed.state()) == before);
  EXPECT_EQ(f.app.count_tick.get(), tick);
  type_key(f.s, Key::Y, 0, 'y');
  EXPECT_EQ(read(), 2u);
  EXPECT_EQ(changed, 1u);
  EXPECT_EQ(editor_app::counts_in(*f.app.ed.state())->words, 20001u);
  EXPECT_EQ(words_shown(f.s).str(), "20,001 words");
  f.s.key(Key::Backspace);
  EXPECT_EQ(read(), 2u);
  EXPECT_EQ(words_shown(f.s).str(), "20,000 words");
}

// Blocks that hold blocks read only the children that differ. In a list of 2,000 items ("i 0" to
// "i 1999") before the paragraph "after", x typed in item 1,000 reads its paragraph twice, not the
// 2,000 items; Mod-Shift-7 makes the list a numbered one, new items around the same paragraphs,
// and reads none; Backspace at the start of "after" joins it to the list and reads at most 2
// textblocks a changed block, not the list's 4,000 (out and in).
TEST(editor_app_words_read_the_changed_textblocks) {
  ArenaScope scope(scratch());
  TempDir dir("edwordlist");
  const Str path = dir.at("list.md");
  String text;
  for (i32 i = 0; i < 2000; ++i) text.appendf("- i %d\n", i);
  text.append("\nafter\n");
  REQUIRE(write_file(path, text.str()));
  Fixture f(path);
  REQUIRE_EQ(f.app.ed.state()->doc->child_count(), 2);
  EXPECT_EQ(words_shown(f.s).str(), "4,001 words");
  const auto caret = [&](i32 pos) {
    model::Transaction tr = f.app.ed.state()->tr();
    tr.set_selection(model::text_selection(tr.doc.get(), pos));
    f.app.ed.dispatch(tr);
    f.s.act();
  };
  editor_app::CountWork last = f.app.count_work;
  u64 changed = 0;
  const auto read = [&] {  // textblocks read since the last call
    const u64 scanned = f.app.count_work.scanned - last.scanned;
    changed = f.app.count_work.changed - last.changed;
    last = f.app.count_work;
    return scanned;
  };
  caret(f.end_of("i 1000"));
  read();
  type_key(f.s, Key::X, 0, 'x');
  EXPECT_EQ(read(), 2u);
  EXPECT_EQ(changed, 1u);
  const editor_app::Counts* counts = editor_app::counts_in(*f.app.ed.state());
  f.s.key(Key::Num7, kMod | platform::ModShift);
  REQUIRE_EQ(f.app.ed.state()->doc->child(0)->type->name, "ordered_list");
  EXPECT_EQ(read(), 0u);
  EXPECT_EQ(changed, 1u);
  EXPECT(editor_app::counts_in(*f.app.ed.state()) == counts);
  caret(f.end_of("after") - 5);
  f.s.key(Key::Backspace);
  REQUIRE_EQ(f.app.ed.state()->doc->child_count(), 1);
  const u64 scanned = read();
  EXPECT(scanned <= 2 * changed && changed <= 2);
  EXPECT_EQ(editor_app::counts_in(*f.app.ed.state())->words, words_by_walk(f.app.ed.state()->doc.get()));
}

// 300 transactions of 1 to 3 random steps (text typed or deleted, ranges across blocks deleted,
// textblocks split or made headings, blocks inserted and joined) on a document of paragraphs,
// lists, quotes, mentions and hard breaks, with the app's plugins. check(state, t) runs on the
// document as read (t 0) and after transaction t, and returns false to stop.
template<typename F> static void random_edits(editor_app::App& app, F&& check) {
  model::StateRef state = editor_app::empty_state(&app);
  const model::Schema* schema = state->schema();
  const model::NodeType* paragraph = schema->node_type("paragraph");
  const model::NodeType* heading = schema->node_type("heading");
  String md;
  for (i32 i = 0; i < 6; ++i)
    md.append("a b\n\n- c d\n- e [@Dana Whitfield](mention:dana?kind=user) f\n  - g\n\n> h\\\ni j\n>\n> k\n\n## l m\n\n");
  const model::NodeRef doc = format::deserialize(*state, &format::kMarkdownFormat, md.str()).doc;
  if (!paragraph || !heading || !doc) {
    test::fail(__FILE__, __LINE__, "the document of the random edits");
    return;
  }
  state = editor_app::new_state(&app, doc.get());
  if (!check(*state, 0u)) return;
  u64 seed = 11;
  const auto random = [&](u32 n) {  // 0 to n - 1
    seed = seed * 6364136223846793005ull + 1442695040888963407ull;
    return (u32)((seed >> 33) % n);
  };
  Array<i32> inside;  // the positions in textblocks
  constexpr Str kPieces[] = {"x", " ", "y z", " w "};
  for (u32 t = 1; t <= 300; ++t) {
    model::Transaction tr = state->tr();
    for (u32 steps = 1 + random(3); steps; --steps) {
      const model::Node* d = tr.doc.get();
      inside.clear();
      d->descendants([&](const model::Node* n, i32 pos, const model::Node*, i32) {
        if (!n->is_textblock()) return true;
        for (i32 p = 0; p <= n->content_size(); ++p) inside.push(pos + 1 + p);
        return false;
      });
      if (!inside.len) break;
      const i32 at = inside[random(inside.len)];
      const u32 n = (u32)d->child_count();
      switch (random(7)) {
        case 0:
        case 1: tr.insert_text(kPieces[random((u32)IW_COUNT(kPieces))], at); break;
        case 2: {
          const i32 to = inside[random(inside.len)];
          if (to != at) tr.delete_(min(at, to), max(at, to));
          break;
        }
        case 3: tr.split(at); break;
        case 4: {
          const model::AttrsRef level = model::attrs(heading, "level", 2);
          tr.set_block_type(at, at, heading, level.get());
          break;
        }
        case 5: {
          const model::NodeRef text = model::text_node(schema, "p q");
          const model::NodeRef block = paragraph->create_with(nullptr, text.get());
          tr.insert(d->content().offset_at((i32)random(n + 1)), block.get());
          break;
        }
        default: {
          const i32 b = (i32)(1 + random(max(n, 2u) - 1));
          const i32 pos = d->content().offset_at(min(b, (i32)n - 1));
          if (n > 1 && model::can_join(d, pos)) tr.join(pos);
          break;
        }
      }
    }
    state = state->apply(tr);
    if (!check(*state, t)) return;
  }
}

// The count after any edit is the walk's, over the random edits above.
TEST(editor_app_words_follow_every_change) {
  editor_app::App app;
  random_edits(app, [](const model::EditorState& state, u32 t) {
    const u64 words = editor_app::counts_in(state)->words, walk = words_by_walk(state.doc.get());
    if (words == walk) return true;
    test::fail(__FILE__, __LINE__, "transaction %u: %llu words, the walk %llu", t, (unsigned long long)words,
               (unsigned long long)walk);
    return false;
  });
}

// ---------------------------------------------------------------------------------------------
// Find

static Element* find_field(Screen& s) { return s.query_by_test_id("editor-find-input"); }
static String find_count(Screen& s) { return ui::testing::text_content(s.get_by_test_id("editor-find-count")); }
// The selection: "22-25" for [22, 25).
static String selection_of(editor_app::App& app) {
  const model::Selection& sel = app.ed.state()->selection;
  String out;
  out.appendf("%d-%d", sel.from(), sel.to());
  return out;
}

// The matches of query (lowered) in doc by a walk over all of it: in each textblock's text, ASCII
// letters lowered and a byte 1 for an inline leaf, tried at each byte and after each match.
static u64 matches_by_walk(const model::Node* doc, Str query) {
  u64 n = 0;
  String text;
  doc->descendants([&](const model::Node* block, i32, const model::Node*, i32) {
    if (!block->is_textblock()) return true;
    text.clear();
    block->for_each([&](const model::Node* c, i32, i32) {
      const Str t = c->is_text() ? c->text() : Str("\x01");
      for (usize i = 0; i < t.len(); ++i) text.append(t[i] >= 'A' && t[i] <= 'Z' ? (char)(t[i] + 32) : t[i]);
    });
    for (usize i = 0; i + query.len() <= text.len();) {
      if (sub(text.str(), i, query.len()) == query) {
        ++n;
        i += query.len();
      } else {
        ++i;
      }
    }
    return false;
  });
  return n;
}

// A match is a run of the query's bytes in one textblock, ASCII letters in either case: across a
// mark, not across an inline leaf or a block's end, and not overlapping. In "aaaa **AA**a", `aa`
// matches at 0, 2 and 5 of its text, not at 1 or 6; "x", a mention, "y" holds no `xy` and no `dana`
// (a leaf's text is not searched); "ab" then "cd" no `bc`; the quote "> q aa" one, at 27 in the
// document. From a position the walk selects the first match at or after it, else the first;
// backward, the last one before it, else the last.
TEST(editor_app_find_matches) {
  editor_app::App app;
  const model::StateRef state = editor_app::empty_state(&app);
  const model::NodeRef doc =
      format::deserialize(*state, &format::kMarkdownFormat,
                          "aaaa **AA**a\n\nx[@Dana Whitfield](mention:dana?kind=user)y\n\nab\n\ncd\n\n> q aa\n")
          .doc;
  REQUIRE(doc);
  REQUIRE_EQ(doc->child_count(), 5);
  REQUIRE_EQ(doc->child(1)->child_count(), 3);
  String text;
  editor_app::CountWork work;
  editor_app::FindHit hit;
  const auto walk = [&](Str query, i32 at, bool forward) {
    hit = {};
    return editor_app::find_walk(doc.get(), query, at, forward, text, &hit, &work);
  };
  EXPECT_EQ(walk("aa", 0, true), 4u);
  EXPECT_EQ(hit.number, 1u);
  EXPECT_EQ(hit.from, 1);
  EXPECT_EQ(hit.to, 3);
  EXPECT_EQ(hit.block, 0u);
  walk("aa", 2, true);
  EXPECT_EQ(hit.number, 2u);
  EXPECT_EQ(hit.from, 3);
  walk("aa", 4, true);
  EXPECT_EQ(hit.number, 3u);
  EXPECT_EQ(hit.from, 6);
  walk("aa", 7, true);
  EXPECT_EQ(hit.number, 4u);
  EXPECT_EQ(hit.from, 27);
  EXPECT_EQ(hit.block, 4u);
  EXPECT_EQ(doc->text_between(hit.from, hit.to, "", "").str(), "aa");
  walk("aa", 28, true);
  EXPECT_EQ(hit.number, 1u);
  walk("aa", 6, false);
  EXPECT_EQ(hit.number, 2u);
  walk("aa", 1, false);
  EXPECT_EQ(hit.number, 4u);
  EXPECT_EQ(walk("xy", 0, true), 0u);
  EXPECT_EQ(hit.number, 0u);
  EXPECT_EQ(walk("dana", 0, true), 0u);
  EXPECT_EQ(walk("bc", 0, true), 0u);
}

// Ctrl+F opens the bar with the focus in its field. In "the cat and the hat", "The **th**e end",
// "other" with the caret at the start of the second paragraph (22), "THE" typed there selects the
// first match from the caret, [22, 25): "3 of 5". Enter selects the next one, across the mark
// ([26, 29), "4 of 5"), then the one in "other" ([36, 39)), then goes round to the first ([1, 4));
// Shift-Enter goes back round to the last. Escape closes the bar, gives the focus back to the
// document and takes the query out of the state. Ctrl+F opens the bar again with "THE", found again
// from the selection ("5 of 5") and selected in the field: c typed replaces it, "1 of 1" on the c
// of "cat".
TEST(editor_app_find_bar) {
  ArenaScope scope(scratch());
  TempDir dir("edfind");
  const Str path = dir.at("find.md");
  REQUIRE(write_file(path, "the cat and the hat\n\nThe **th**e end\n\nother\n"));
  Fixture f(path);
  model::Transaction tr = f.app.ed.state()->tr();
  tr.set_selection(model::text_selection(tr.doc.get(), 22));
  f.app.ed.dispatch(tr);
  f.s.act();
  EXPECT(!f.s.query_by_test_id("editor-find"));
  f.s.key(Key::F, kMod);
  Element* field = find_field(f.s);
  REQUIRE(field);
  EXPECT(f.s.doc.focus == field);
  type_text(f.s, "THE");
  EXPECT_EQ(find_count(f.s).str(), "3 of 5");
  EXPECT_EQ(selection_of(f.app).str(), "22-25");
  f.s.key(Key::Enter);
  EXPECT_EQ(find_count(f.s).str(), "4 of 5");
  EXPECT_EQ(selection_of(f.app).str(), "26-29");
  f.s.key(Key::Enter);
  EXPECT_EQ(find_count(f.s).str(), "5 of 5");
  EXPECT_EQ(selection_of(f.app).str(), "36-39");
  f.s.key(Key::Enter);
  EXPECT_EQ(find_count(f.s).str(), "1 of 5");
  EXPECT_EQ(selection_of(f.app).str(), "1-4");
  f.s.key(Key::Enter, platform::ModShift);
  EXPECT_EQ(find_count(f.s).str(), "5 of 5");
  EXPECT_EQ(selection_of(f.app).str(), "36-39");
  f.s.key(Key::Escape);
  EXPECT(!f.s.query_by_test_id("editor-find"));
  EXPECT(f.s.doc.focus == document_box(f.s));
  EXPECT(!editor_app::finds_in(*f.app.ed.state())->query.len());
  f.s.key(Key::F, kMod);
  field = find_field(f.s);
  REQUIRE(field);
  EXPECT(f.s.doc.focus == field);
  EXPECT(field->text == Str("THE"));
  EXPECT_EQ(find_count(f.s).str(), "5 of 5");
  type_text(f.s, "c");
  EXPECT(field->text == Str("c"));
  EXPECT_EQ(find_count(f.s).str(), "1 of 1");
  EXPECT_EQ(selection_of(f.app).str(), "5-6");
}

// The number of matches follows each transaction from the blocks its steps changed, like the word
// count. In the 10,000-block document of parts ("## Part 0" to "## Part 49", each before 199
// paragraphs), "part" typed in the bar with the caret in "p 25.1" walks the document once per key
// (4 walks) and selects "Part 26", the first match after the caret, scrolled into view: "27 of 50".
// With the caret back in "p 25.1" the bar shows "50 matches", and a key typed there reads that
// paragraph before and after (2 textblocks, 1 block changed), walks nothing and renders no bar;
// " part" makes 51 matches. Closed, the bar costs nothing: z then reads no textblock.
TEST(editor_app_find_reads_the_changed_blocks) {
  ArenaScope scope(scratch());
  TempDir dir("edfindparts");
  const Str path = dir.at("long.md");
  REQUIRE(write_file(path, parts_file().str()));
  Fixture f(path);
  REQUIRE_EQ(f.app.ed.state()->doc->child_count(), 10000);
  const auto caret = [&](i32 pos) {
    model::Transaction tr = f.app.ed.state()->tr();
    tr.set_selection(model::text_selection(tr.doc.get(), pos));
    f.app.ed.dispatch(tr);
    f.s.act();
  };
  caret(f.end_of("p 25.1"));
  f.s.key(Key::F, kMod);
  REQUIRE(find_field(f.s));
  type_text(f.s, "part");
  EXPECT_EQ(f.app.find_walks, 4u);
  EXPECT_EQ(find_count(f.s).str(), "27 of 50");
  const f64 at = f.app.ed.scroll_offset();
  const Rect view = f.s.box(document_box(f.s));
  EXPECTF(f.app.ed.block_top(5200) >= at && f.app.ed.block_top(5201) <= at + (view.y1 - view.y0),
          "block 5,200 from %.1f to %.1f, the view from %.1f, %.1f high", f.app.ed.block_top(5200), f.app.ed.block_top(5201), at,
          view.y1 - view.y0);
  f.s.focus(document_box(f.s));
  caret(f.end_of("p 25.1"));
  EXPECT_EQ(find_count(f.s).str(), "50 matches");
  editor_app::CountWork last = f.app.find_work;
  u64 changed = 0;
  const auto read = [&] {  // textblocks read since the last call
    const u64 scanned = f.app.find_work.scanned - last.scanned;
    changed = f.app.find_work.changed - last.changed;
    last = f.app.find_work;
    return scanned;
  };
  const u32 tick = f.app.find_tick.get();
  type_text(f.s, "x");
  EXPECT_EQ(read(), 2u);
  EXPECT_EQ(changed, 1u);
  EXPECT_EQ(f.app.find_tick.get(), tick);
  type_text(f.s, " part");
  EXPECT_EQ(read(), 10u);
  EXPECT_EQ(changed, 5u);
  EXPECT_EQ(find_count(f.s).str(), "51 matches");
  EXPECT_EQ(f.app.find_walks, 4u);
  f.s.click(f.s.get_by_test_id("editor-find-close"));
  EXPECT(!f.s.query_by_test_id("editor-find"));
  read();
  type_text(f.s, "z");
  EXPECT_EQ(read(), 0u);
  EXPECT(starts_with(f.app.ed.state()->doc->child(5001)->text_content().str(), "p 25.1x partz"));
}

// A read-only document finds too: "ok\n\n\xFF ok\n" opens read-only, and "ok" typed in the bar
// selects [1, 3): "1 of 2"; Enter selects the second, after the replacement character, [9, 11).
TEST(editor_app_find_in_a_read_only_document) {
  ArenaScope scope(scratch());
  TempDir dir("edfindro");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "ok\n\n\xFF ok\n"));
  Fixture f(path);
  REQUIRE(f.app.read_only.len());
  f.s.key(Key::F, kMod);
  REQUIRE(find_field(f.s));
  type_text(f.s, "ok");
  EXPECT_EQ(find_count(f.s).str(), "1 of 2");
  EXPECT_EQ(selection_of(f.app).str(), "1-3");
  f.s.key(Key::Enter);
  EXPECT_EQ(find_count(f.s).str(), "2 of 2");
  EXPECT_EQ(selection_of(f.app).str(), "9-11");
}

// The number of matches after any edit is the walk's, for " " and "y z" over the random edits
// above with the bar open.
TEST(editor_app_find_follows_every_change) {
  constexpr Str kQueries[] = {" ", "y z"};
  for (const Str query : kQueries) {
    editor_app::App app;
    app.find_open = true;
    editor_app::find_query_of(query, app.find_needle);
    random_edits(app, [query](const model::EditorState& state, u32 t) {
      const u64 n = editor_app::finds_in(state)->matches, walk = matches_by_walk(state.doc.get(), query);
      if (n == walk) return true;
      test::fail(__FILE__, __LINE__, "\"%.*s\", transaction %u: %llu matches, the walk %llu", (int)query.len(), query.ptr, t,
                 (unsigned long long)n, (unsigned long long)walk);
      return false;
    });
  }
}

// ---------------------------------------------------------------------------------------------
// The link editor

static Element* link_field(Screen& s) { return s.query_by_test_id("editor-link-input"); }
static String markdown_of(editor_app::App& app) { return format::serialize(*app.ed.state(), &format::kMarkdownFormat).data; }
// Selects [from, to) of the document; false when it is shorter (after an earlier failure).
static bool select_range(Fixture& f, i32 from, i32 to) {
  model::Transaction tr = f.app.ed.state()->tr();
  if (from < 0 || to > tr.doc->content_size()) return false;
  tr.set_selection(model::text_selection(tr.doc.get(), from, to));
  f.app.ed.dispatch(tr);
  f.s.act();
  return true;
}

// Ctrl+K on "docs", selected in "see the docs here", opens the link field, empty and focused.
// "example.com" typed and Enter link "docs" to https://example.com in one undo step: "see the
// [docs](https://example.com) here". The bar closes and the document has the focus again, "docs"
// still selected. Ctrl+K with the caret in the link opens the field with the href in it, selected:
// "docs.example.org" typed over it and Enter link the whole link there. Ctrl+K, a key and Escape
// change nothing, and a key typed in the document then renders no bar.
TEST(editor_app_link_editor) {
  Fixture f;
  f.insert(1, "see the docs here");
  REQUIRE(select_range(f, 9, 13));
  EXPECT(!f.s.query_by_test_id("editor-link"));
  const u32 depth = model::undo_depth(*f.app.ed.state());
  f.s.key(Key::K, kMod);
  Element* field = link_field(f.s);
  REQUIRE(field);
  EXPECT(f.s.doc.focus == field);
  EXPECT(field->text == Str(""));
  EXPECT(!f.s.query_by_test_id("editor-link-remove"));
  type_text(f.s, "example.com");
  f.s.key(Key::Enter);
  EXPECT_EQ(markdown_of(f.app).str(), "see the [docs](https://example.com) here");
  EXPECT_EQ(model::undo_depth(*f.app.ed.state()), depth + 1);
  EXPECT(!link_field(f.s));
  EXPECT(f.s.doc.focus == document_box(f.s));
  EXPECT_EQ(selection_of(f.app).str(), "9-13");
  REQUIRE(select_range(f, 11, 11));
  f.s.key(Key::K, kMod);
  field = link_field(f.s);
  REQUIRE(field);
  EXPECT(f.s.doc.focus == field);
  EXPECT(field->text == Str("https://example.com"));
  EXPECT(f.s.query_by_test_id("editor-link-remove"));
  type_text(f.s, "docs.example.org");
  EXPECT(field->text == Str("docs.example.org"));
  f.s.key(Key::Enter);
  EXPECT_EQ(markdown_of(f.app).str(), "see the [docs](https://docs.example.org) here");
  f.s.key(Key::K, kMod);
  REQUIRE(link_field(f.s));
  type_text(f.s, "x.org");
  f.s.key(Key::Escape);
  EXPECT(!link_field(f.s));
  EXPECT(f.s.doc.focus == document_box(f.s));
  EXPECT_EQ(markdown_of(f.app).str(), "see the [docs](https://docs.example.org) here");
  const u32 tick = f.app.link_tick.get();
  type_text(f.s, "s");
  EXPECT_EQ(f.app.link_tick.get(), tick);
}

// At a caret outside a link the field's text goes in linked: Ctrl+K at the end of "Read ", then
// "example.com" and Enter, give "Read [example.com](https://example.com)", the caret after it. An
// href the links plugin refuses changes nothing and keeps the bar open, the field marked invalid
// until its text changes: "javascript:alert(1)". The bar's remove button takes the whole link off:
// "Read example.com".
TEST(editor_app_link_at_a_caret) {
  Fixture f;
  f.insert(1, "Read ");
  REQUIRE(select_range(f, 6, 6));
  f.s.key(Key::K, kMod);
  Element* field = link_field(f.s);
  REQUIRE(field);
  EXPECT(f.s.doc.focus == field);
  type_text(f.s, "example.com");
  f.s.key(Key::Enter);
  EXPECT_EQ(markdown_of(f.app).str(), "Read [example.com](https://example.com)");
  EXPECT_EQ(selection_of(f.app).str(), "17-17");
  REQUIRE(select_range(f, 8, 8));
  f.s.key(Key::K, kMod);
  field = link_field(f.s);
  REQUIRE(field);
  type_text(f.s, "javascript:alert(1)");
  f.s.key(Key::Enter);
  REQUIRE(link_field(f.s) == field);
  const ui::Attr* invalid = ui::find_attr(field, "aria-invalid");
  EXPECT(invalid && invalid->value == Str("true"));
  EXPECT_EQ(markdown_of(f.app).str(), "Read [example.com](https://example.com)");
  type_text(f.s, "x");
  EXPECT(!ui::find_attr(field, "aria-invalid"));
  f.s.click(f.s.get_by_test_id("editor-link-remove"));
  EXPECT(!link_field(f.s));
  EXPECT_EQ(markdown_of(f.app).str(), "Read example.com");
}

// A block move, a menu choice and a link are each one undo step, also with typing right after them
// (at the same time stamp, within the history's 500 ms): Mod-z undoes the typing, a second Mod-z
// the change. Alt-Up in "bx" of "a", "bx", "c", then y: Mod-z gives "bx", "a", "c" (before, "a",
// "bx", "c"). "hi @Da", Enter on Dana Whitfield, then x: Mod-z keeps the mention (before, "hi @Da");
// the same with a click on Dario Costa. Ctrl+K at the end of "Read ", "example.com", Enter, then
// " more": Mod-z keeps the link.
TEST(editor_app_typing_after_a_change_is_its_own_step) {
  ArenaScope scope(scratch());
  TempDir dir("edsteps");
  const Str path = dir.at("steps.md");
  REQUIRE(write_file(path, "a\n\nbx\n\nc\n"));
  {
    Fixture f(path);
    REQUIRE(select_range(f, f.end_of("bx"), f.end_of("bx")));
    f.s.key(Key::Up, platform::ModAlt);
    type_key(f.s, Key::Y, 0, 'y');
    REQUIRE_EQ(f.blocks().str(), "bxy|a|c");
    f.s.key(Key::Z, kMod);
    EXPECT_EQ(f.blocks().str(), "bx|a|c");
    f.s.key(Key::Z, kMod);
    EXPECT_EQ(f.blocks().str(), "a|bx|c");
  }
  {
    Fixture f;
    type_text(f.s, "hi @Da");
    f.s.key(Key::Enter);
    const String chosen = markdown_of(f.app);
    EXPECT(starts_with(chosen.str(), "hi [@Dana Whitfield](mention:dana?kind=user)"));
    type_text(f.s, "x");
    f.s.key(Key::Z, kMod);
    EXPECT_EQ(markdown_of(f.app).str(), chosen.str());
    f.s.key(Key::Z, kMod);
    EXPECT_EQ(markdown_of(f.app).str(), "hi @Da");
    f.s.click(f.s.get_by_role(Role::Option, "Dario Costa"));
    const String clicked = markdown_of(f.app);
    EXPECT(starts_with(clicked.str(), "hi [@Dario Costa](mention:dario?kind=user)"));
    type_text(f.s, "x");
    f.s.key(Key::Z, kMod);
    EXPECT_EQ(markdown_of(f.app).str(), clicked.str());
  }
  {
    Fixture f;
    f.insert(1, "Read ");
    REQUIRE(select_range(f, 6, 6));
    f.s.key(Key::K, kMod);
    REQUIRE(link_field(f.s));
    type_text(f.s, "example.com");
    f.s.key(Key::Enter);
    type_text(f.s, " more");
    REQUIRE_EQ(markdown_of(f.app).str(), "Read [example.com](https://example.com) more");
    f.s.key(Key::Z, kMod);
    EXPECT_EQ(markdown_of(f.app).str(), "Read [example.com](https://example.com)");
    f.s.key(Key::Z, kMod);
    EXPECT_EQ(f.blocks().str(), "Read ");
  }
}

// Insert > Link... with "docs" selected opens the link field with the focus, which it keeps after
// the menu's closing animation (the animations run here, as in the window): "example.com" typed
// and Enter then link "docs".
TEST(editor_app_link_from_the_menu) {
  editor_app::App app;
  Screen s(ui::testing::ScreenOptions{.animate = true});
  mount(s, app);
  model::Transaction tr = app.ed.state()->tr();
  tr.insert_text("see the docs here", 1);
  tr.set_selection(model::text_selection(tr.doc.get(), 9, 13));
  app.ed.dispatch(tr);
  s.act();
  s.click(trigger(s, "Insert"));
  s.advance(500);
  Element* item = entry(s, "Link...");
  REQUIRE(item);
  s.click(item);
  s.advance(500);
  EXPECT(!entry(s, "Link..."));
  Element* field = link_field(s);
  REQUIRE(field);
  EXPECT(s.doc.focus == field);
  type_text(s, "example.com");
  s.key(Key::Enter);
  EXPECT_EQ(markdown_of(app).str(), "see the [docs](https://example.com) here");
}
// ---------------------------------------------------------------------------------------------
// The file

// editor notes.md reads the file, and Ctrl+S writes the document back with the file's bytes: the
// byte order mark, CRLF line ends, the final line end, and the blocks the edit left alone as they
// were ("snake_case" stays, where the markdown writer gives "snake\_case").
TEST(editor_app_save_keeps_the_bytes) {
  ArenaScope scope(scratch());
  TempDir dir("edbytes");
  const Str path = dir.at("notes.md");
  REQUIRE(write_file(path, "\xEF\xBB\xBF# Title\r\n\r\nsnake_case\r\n"));
  Fixture f(path);
  EXPECT_EQ(f.blocks().str(), "Title|snake_case");
  EXPECT_EQ(title(f.s).str(), "notes.md");
  EXPECT_EQ(f.os_title(), "notes.md - Editor");
  EXPECT_EQ(f.status().str(), "Saved");
  EXPECT(f.s.query_by_text("CRLF") && f.s.query_by_text("UTF-8 BOM"));
  f.insert(1, "x");
  f.s.key(Key::S, kMod);
  EXPECT_EQ(f.status().str(), "Saving");
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(path).str(), "\xEF\xBB\xBF# xTitle\r\n\r\nsnake_case\r\n");
  EXPECT_EQ(f.status().str(), "Saved");
  EXPECT(!f.dirty());
  EXPECT_EQ(temporaries(dir.str()), 0);
}

// An edit marks the document unsaved: a dot after its name, "*" in the OS title, "Unsaved" in the
// status line. Undoing it clears the mark.
TEST(editor_app_dirty_mark) {
  Fixture f;
  EXPECT(!f.dirty());
  EXPECT_EQ(f.os_title(), "Untitled - Editor");
  EXPECT_EQ(f.status().str(), "");
  f.s.type(document_box(f.s), "Hi");
  EXPECT(f.dirty());
  EXPECT_EQ(f.os_title(), "Untitled * - Editor");
  EXPECT_EQ(f.status().str(), "Unsaved");
  f.s.key(Key::Z, kMod);
  EXPECT_EQ(f.blocks().str(), "");
  EXPECT(!f.dirty());
  EXPECT_EQ(f.os_title(), "Untitled - Editor");
  EXPECT_EQ(f.status().str(), "");
}

// With the history at its cap an edit can leave the undo depth where the save left it (121 events
// are cut to 100), so the document is compared too: the edit still shows.
TEST(editor_app_dirty_at_the_history_cap) {
  ArenaScope scope(scratch());
  TempDir dir("edcap");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "one\n"));
  Fixture f(path);
  const auto letter = [&] {  // one undo event
    model::Transaction tr = f.app.ed.state()->tr();
    tr.insert_text("a", 1);
    model::close_history(tr);
    f.app.ed.dispatch(tr);
  };
  for (u32 i = 0; i < 121; ++i) letter();
  REQUIRE_EQ(model::undo_depth(*f.app.ed.state()), 100);
  f.s.key(Key::S, kMod);
  REQUIRE(f.saved());
  EXPECT(!f.dirty());
  for (u32 i = 0; i < 21; ++i) letter();
  REQUIRE_EQ(model::undo_depth(*f.app.ed.state()), 100);
  f.s.act();
  EXPECT(f.dirty());
  EXPECT_EQ(f.status().str(), "Unsaved");
}

// A path that does not exist yet opens an empty document, and the first save makes the file,
// ending its last line.
TEST(editor_app_missing_file_is_made_on_save) {
  ArenaScope scope(scratch());
  TempDir dir("edmissing");
  const Str path = dir.at("new.md");
  Fixture f(path);
  EXPECT(!f.s.query_by_test_id("editor-banner"));
  EXPECT_EQ(title(f.s).str(), "new.md");
  f.insert(1, "Hi");
  f.s.key(Key::S, kMod);
  REQUIRE(f.saved());
  EXPECT_EQ(f.host.dialogs, 0);
  EXPECT_EQ(text_of(path).str(), "Hi\n");
  EXPECT_EQ(f.status().str(), "Saved");
}

// Untitled: Ctrl+S asks where (the Save dialog, "Untitled.md"); cancelled, nothing is written. The
// file picked names the window, and it ends its last line.
TEST(editor_app_save_as_names_the_document) {
  ArenaScope scope(scratch());
  TempDir dir("edsaveas");
  Fixture f;
  f.insert(1, "Hello");
  f.s.key(Key::S, kMod);
  REQUIRE(f.host.done);
  EXPECT(f.host.kind == platform::FileDialogKind::Save);
  EXPECT_EQ(f.host.name.str(), "Untitled.md");
  f.host.answer({});
  f.s.act();
  EXPECT(!f.app.saving && f.dirty());
  f.s.key(Key::S, kMod | platform::ModShift);
  REQUIRE(f.host.done);
  f.host.answer(dir.at("hello.md"));
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(dir.at("hello.md")).str(), "Hello\n");
  EXPECT_EQ(title(f.s).str(), "hello.md");
  EXPECT_EQ(f.os_title(), "hello.md - Editor");
  EXPECT(!f.dirty());
  EXPECT_EQ(f.host.dialogs, 2);
}

// Ctrl+S while Save As writes the file waits for that write, then saves to the file it named:
// Untitled "Hello" saved as a.md, then " world" and Ctrl+S during the write, gives a.md
// "Hello world\n" and one dialog. Before, that Ctrl+S opened a second Save dialog, and both writes
// shared one set of pending fields: a.md's write ending after b.md's failed marked the document
// saved as b.md, and " world" was lost.
TEST(editor_app_save_during_save_as) {
  ArenaScope scope(scratch());
  TempDir dir("edsaveas2");
  const Str a = dir.at("a.md");
  Fixture f;
  HoldSaves hold;
  f.insert(1, "Hello");
  f.s.key(Key::S, kMod);
  REQUIRE(f.host.done);
  f.host.answer(a);
  REQUIRE(wait_for([&] { return hold.held(); }));
  f.s.act();
  f.insert(6, " world");
  f.s.key(Key::S, kMod);
  EXPECT_EQ(f.host.dialogs, 1);
  EXPECT(!f.host.done);
  EXPECT(f.app.queued);
  hold.release();
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(a).str(), "Hello world\n");
  EXPECT_EQ(title(f.s).str(), "a.md");
  EXPECT(!f.dirty());
  EXPECT_EQ(f.host.dialogs, 1);
}

// A file that is not UTF-8 opens read-only, and the banner says where: a save could not give its
// bytes back. Typing and the menus' edits do nothing, and Ctrl+S asks for another file, which gets
// the text as shown (U+FFFD for the byte).
TEST(editor_app_invalid_utf8_is_read_only) {
  ArenaScope scope(scratch());
  TempDir dir("edutf8");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "ok\n\n\xFF\n"));
  Fixture f(path);
  EXPECT(f.s.query_by_text("Not valid UTF-8 at byte 4: read only"));
  EXPECT_EQ(f.blocks().str(), "ok|\xEF\xBF\xBD");
  f.s.type(document_box(f.s), "z");
  EXPECT_EQ(f.blocks().str(), "ok|\xEF\xBF\xBD");
  f.s.click(trigger(f.s, "Format"));
  REQUIRE(entry(f.s, "Bold"));
  EXPECT(ui::testing::is_disabled(entry(f.s, "Bold")));
  f.s.key(Key::Escape);
  f.s.key(Key::S, kMod);
  REQUIRE(f.host.done);
  EXPECT(f.host.kind == platform::FileDialogKind::Save);
  EXPECT_EQ(f.host.name.str(), "a.md");
  f.host.answer(dir.at("b.md"));
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(dir.at("b.md")).str(), "ok\n\n\xEF\xBF\xBD\n");
  EXPECT_EQ(text_of(path).str(), "ok\n\n\xFF\n");
  EXPECT_EQ(title(f.s).str(), "b.md");
  EXPECT(!f.s.query_by_test_id("editor-readonly"));
}

// One Save dialog at a time, also for a save that does not come from a key: a read-only file (not
// UTF-8) that is deleted shows the Deleted banner, Ctrl+S opens the Save dialog, and the banner's
// Save while it is open opens no second one. The file picked gets the text as shown.
TEST(editor_app_one_save_dialog_at_a_time) {
  ArenaScope scope(scratch());
  TempDir dir("edonedialog");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "ok\n\n\xFF\n"));
  Fixture f(path);
  REQUIRE(watch_ready(f.app.watch));
  fs::OsResult r;
  REQUIRE(fs::os_remove(path, stat_of(path), &r));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::Deleted; }));
  f.s.key(Key::S, kMod);
  REQUIRE(f.host.done);
  f.s.click(f.s.get_by_test_id("editor-save-again"));
  EXPECT_EQ(f.host.dialogs, 1);
  f.host.answer(dir.at("b.md"));
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(dir.at("b.md")).str(), "ok\n\n\xEF\xBF\xBD\n");
  EXPECT_EQ(f.host.dialogs, 1);
}

// No save starts while a file dialog is open, also for a file the app may write: a.md deleted,
// Ctrl+Shift+S opens the Save dialog, and the Deleted banner's Save writes nothing; c.md, picked,
// gets the text and names the window, and a.md stays deleted. Before, that Save wrote a.md beside
// the Save As, and the write that ended last named the window.
TEST(editor_app_no_save_while_a_dialog_is_open) {
  ArenaScope scope(scratch());
  TempDir dir("edsavedialog");
  const Str a = dir.at("a.md"), c = dir.at("c.md");
  REQUIRE(write_file(a, "one\n"));
  Fixture f(a);
  REQUIRE(watch_ready(f.app.watch));
  fs::OsResult r;
  REQUIRE(fs::os_remove(a, stat_of(a), &r));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::Deleted; }));
  f.s.key(Key::S, kMod | platform::ModShift);
  REQUIRE(f.host.done);
  f.s.click(f.s.get_by_test_id("editor-save-again"));
  EXPECT_EQ(f.app.saving, 0u);
  f.host.answer(c);
  REQUIRE(f.saved());
  EXPECT_EQ(title(f.s).str(), "c.md");
  EXPECT_EQ(text_of(c).str(), "one\n");
  EXPECT(!exists(a));
}

// Closing with unsaved changes asks first: Cancel keeps the window and the changes, Don't Save
// closes it and leaves the file as it was.
TEST(editor_app_asks_before_closing) {
  ArenaScope scope(scratch());
  TempDir dir("edclose");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "one\n"));
  Fixture f(path);
  f.insert(1, "x");
  EXPECT(!editor_app::request_close(&f.app));
  f.s.act();
  REQUIRE(f.s.query_by_role(Role::AlertDialog));
  EXPECT(f.s.query_by_text("Save changes to a.md?"));
  f.s.click(f.s.get_by_role(Role::Button, "Cancel"));
  EXPECT(!f.s.query_by_role(Role::AlertDialog));
  EXPECT(f.dirty());
  EXPECT_EQ(f.host.closes, 0);
  EXPECT(!editor_app::request_close(&f.app));
  f.s.act();
  f.s.click(f.s.get_by_role(Role::Button, "Don't Save"));
  EXPECT_EQ(f.host.closes, 1);
  EXPECT(editor_app::request_close(&f.app));
  EXPECT_EQ(text_of(path).str(), "one\n");
}

// Ctrl+O over unsaved changes asks first: Save writes the file, then the Open dialog picks the next
// one, which the window reads. Ctrl+N and Don't Save drop the changes for an empty Untitled.
TEST(editor_app_save_then_open) {
  ArenaScope scope(scratch());
  TempDir dir("edopen");
  const Str a = dir.at("a.md"), b = dir.at("b.md");
  REQUIRE(write_file(a, "one\n") && write_file(b, "two\n"));
  Fixture f(a);
  f.insert(1, "x");
  f.s.key(Key::O, kMod);
  REQUIRE(f.s.query_by_role(Role::AlertDialog));
  EXPECT(!f.host.done);
  f.s.click(f.s.get_by_role(Role::Button, "Save"));
  REQUIRE(f.until([&] { return (bool)f.host.done; }));
  EXPECT(f.host.kind == platform::FileDialogKind::Open);
  EXPECT_EQ(text_of(a).str(), "xone\n");
  f.host.answer(b);
  REQUIRE(f.until([&] { return !f.app.loading; }));
  EXPECT_EQ(title(f.s).str(), "b.md");
  EXPECT_EQ(f.blocks().str(), "two");
  EXPECT(!f.dirty());
  f.insert(1, "y");
  f.s.key(Key::N, kMod);
  f.s.click(f.s.get_by_role(Role::Button, "Don't Save"));
  EXPECT_EQ(title(f.s).str(), "Untitled");
  EXPECT_EQ(f.blocks().str(), "");
  EXPECT(!f.dirty());
  EXPECT_EQ(text_of(b).str(), "two\n");
}

// Ctrl+O gives the window the new file's name once the file is read. Until then the window keeps
// the old document and its name, read-only; closing does not ask again (Don't Save answered) and a
// save writes nothing. Example: Untitled "draft", Ctrl+O, Don't Save, b.md ("keep me\n") with its
// read still running: the title says Untitled, closing may go on, and b.md keeps "keep me\n".
// Before, the window took b.md's name at once: closing asked "Save changes to b.md?", and a save
// then (that dialog's Save, the Deleted banner's) wrote "draft\n" over b.md.
TEST(editor_app_open_names_the_window_once_read) {
  ArenaScope scope(scratch());
  TempDir dir("edopenread");
  const Str b = dir.at("b.md");
  REQUIRE(write_file(b, "keep me\n"));
  Fixture f;
  f.insert(1, "draft");
  f.s.key(Key::O, kMod);
  f.s.click(f.s.get_by_role(Role::Button, "Don't Save"));
  REQUIRE(f.host.done);
  f.host.answer(b);
  f.s.act();  // only the loop delivers the read, so it is still running
  REQUIRE(f.app.loading);
  EXPECT_EQ(title(f.s).str(), "Untitled");
  EXPECT(editor_app::request_close(&f.app));
  f.s.act();
  EXPECT(!f.s.query_by_role(Role::AlertDialog));
  editor_app::save(&f.app);
  EXPECT_EQ(f.app.saving, 0u);
  REQUIRE(f.until([&] { return !f.app.loading && !f.app.saving; }));
  EXPECT_EQ(title(f.s).str(), "b.md");
  EXPECT_EQ(f.blocks().str(), "keep me");
  EXPECT_EQ(text_of(b).str(), "keep me\n");
  EXPECT(!f.dirty());
}

// A check of the file before Open or New is dropped: its read of a.md ending after Open read b.md
// ("two\n") leaves "two", and one of b.md ending after Ctrl+N leaves an empty Untitled with no
// file.
TEST(editor_app_drops_the_check_of_the_file_before) {
  ArenaScope scope(scratch());
  TempDir dir("edstalecheck");
  const Str a = dir.at("a.md"), b = dir.at("b.md");
  REQUIRE(write_file(a, "one\n") && write_file(b, "two\n"));
  Fixture f(a);
  REQUIRE(watch_ready(f.app.watch));
  {
    HoldResults hold;
    editor_app::check(&f.app);
    REQUIRE(wait_for([&] { return hold.held() == 1; }));
    hold.stop();
    f.s.key(Key::O, kMod);
    REQUIRE(f.host.done);
    f.host.answer(b);
    REQUIRE(f.until([&] { return !f.app.loading; }));
    EXPECT_EQ(f.blocks().str(), "two");
    hold.deliver();
    f.s.act();
  }
  EXPECT_EQ(title(f.s).str(), "b.md");
  EXPECT_EQ(f.blocks().str(), "two");
  EXPECT(!f.dirty());
  REQUIRE(watch_ready(f.app.watch));
  {
    HoldResults hold;
    editor_app::check(&f.app);
    REQUIRE(wait_for([&] { return hold.held() == 1; }));
    hold.stop();
    f.s.key(Key::N, kMod);
    EXPECT_EQ(title(f.s).str(), "Untitled");
    hold.deliver();
    f.s.act();
  }
  EXPECT_EQ(f.blocks().str(), "");
  EXPECT(!f.app.on_disk);
  EXPECT(!f.dirty());
}

// Save As drops the check of the file before too: a.md's read ("one\n") ending after Save As wrote
// c.md ("onex\n") leaves "onex" with no banner, and Ctrl+S then writes c.md. Before, that read
// replaced the document with "one", marked saved, under the name c.md.
TEST(editor_app_save_as_drops_the_check_of_the_file_before) {
  ArenaScope scope(scratch());
  TempDir dir("edsaveascheck");
  const Str a = dir.at("a.md"), c = dir.at("c.md");
  REQUIRE(write_file(a, "one\n"));
  Fixture f(a);
  REQUIRE(watch_ready(f.app.watch));
  {
    HoldResults hold;
    editor_app::check(&f.app);
    REQUIRE(wait_for([&] { return hold.held() == 1; }));
    hold.stop();
    f.insert(f.end_of("one"), "x");
    f.s.key(Key::S, kMod | platform::ModShift);
    REQUIRE(f.host.done);
    f.host.answer(c);
    REQUIRE(f.saved());
    EXPECT_EQ(title(f.s).str(), "c.md");
    hold.deliver();
    f.s.act();
    EXPECT_EQ(f.blocks().str(), "onex");
    EXPECT(f.app.banner == editor_app::Banner::None);
  }
  REQUIRE(f.until([&] { return !f.app.checking && !f.app.recheck; }));
  EXPECT_EQ(f.blocks().str(), "onex");
  f.insert(1, "y");
  f.s.key(Key::S, kMod);
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(c).str(), "yonex\n");
  EXPECT_EQ(text_of(a).str(), "one\n");
  EXPECT(!f.dirty());
}

// Save As drops a Reload whose read has not ended: another program writes a.md ("theirs\n") over
// "onex", Reload on the banner, then Save As c.md before that read ends leaves "onex" with no
// banner, and Ctrl+S then writes c.md. Before, the read replaced the document with "theirs".
TEST(editor_app_save_as_drops_the_reload_of_the_file_before) {
  ArenaScope scope(scratch());
  TempDir dir("edsaveasreload");
  const Str a = dir.at("a.md"), c = dir.at("c.md");
  REQUIRE(write_file(a, "one\n"));
  Fixture f(a);
  REQUIRE(watch_ready(f.app.watch));
  f.insert(f.end_of("one"), "x");
  REQUIRE(replace_file(dir, a, "theirs\n"));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::Changed && !f.app.checking && !f.app.recheck; }));
  {
    HoldResults hold;
    f.s.click(f.s.get_by_test_id("editor-reload"));
    REQUIRE(wait_for([&] { return hold.held() == 1; }));
    hold.stop();
    f.s.key(Key::S, kMod | platform::ModShift);
    REQUIRE(f.host.done);
    f.host.answer(c);
    REQUIRE(f.saved());
    EXPECT_EQ(title(f.s).str(), "c.md");
    hold.deliver();
    f.s.act();
    EXPECT_EQ(f.blocks().str(), "onex");
    EXPECT(f.app.banner == editor_app::Banner::None);
  }
  REQUIRE(f.until([&] { return !f.app.checking && !f.app.recheck; }));
  EXPECT_EQ(f.blocks().str(), "onex");
  f.insert(1, "y");
  f.s.key(Key::S, kMod);
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(c).str(), "yonex\n");
  EXPECT_EQ(text_of(a).str(), "theirs\n");
  EXPECT(!f.dirty());
}

// Another program writes the file while the document has no unsaved changes: the document takes
// the new text in place, one step that Ctrl+Z undoes (which leaves it unsaved).
TEST(editor_app_reloads_a_clean_document) {
  ArenaScope scope(scratch());
  TempDir dir("edreload");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "one\n"));
  Fixture f(path);
  REQUIRE(watch_ready(f.app.watch));
  REQUIRE(replace_file(dir, path, "two, longer\n"));
  REQUIRE(f.until([&] { return f.blocks().str() == Str("two, longer"); }));
  EXPECT(!f.s.query_by_test_id("editor-banner"));
  EXPECT(!f.dirty());
  EXPECT_EQ(f.status().str(), "Saved");
  f.s.key(Key::Z, kMod);
  EXPECT_EQ(f.blocks().str(), "one");
  EXPECT(f.dirty());
}

// Another program writes the file over unsaved changes: a banner offers Keep mine (the next save
// writes over theirs) or Reload (their text replaces the document).
TEST(editor_app_changed_on_disk) {
  ArenaScope scope(scratch());
  TempDir dir("edchanged");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "one\n"));
  Fixture f(path);
  REQUIRE(watch_ready(f.app.watch));
  f.insert(1, "x");
  REQUIRE(replace_file(dir, path, "theirs\n"));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::Changed; }));
  EXPECT(f.s.query_by_text("a.md changed on disk"));
  EXPECT_EQ(f.blocks().str(), "xone");
  f.s.click(f.s.get_by_test_id("editor-keep-mine"));
  EXPECT(!f.s.query_by_test_id("editor-banner"));
  editor_app::save(&f.app);
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(path).str(), "xone\n");
  f.insert(1, "y");
  REQUIRE(replace_file(dir, path, "theirs again\n"));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::Changed; }));
  f.s.click(f.s.get_by_test_id("editor-reload"));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::None && !f.app.checking; }));
  EXPECT_EQ(f.blocks().str(), "theirs again");
  EXPECT(!f.dirty());
}

// Reload asks for one read only: Keep mine before that read ends, and the next change on disk
// shows the banner again instead of replacing "yxone" with "theirs 2".
TEST(editor_app_keep_mine_ends_the_reload) {
  ArenaScope scope(scratch());
  TempDir dir("edkeepreload");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "one\n"));
  Fixture f(path);
  REQUIRE(watch_ready(f.app.watch));
  f.insert(1, "x");
  REQUIRE(replace_file(dir, path, "theirs\n"));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::Changed; }));
  f.s.click(f.s.get_by_test_id("editor-reload"));
  REQUIRE(f.app.checking);  // its read is delivered by the next wait
  f.s.click(f.s.get_by_test_id("editor-keep-mine"));
  REQUIRE(f.until([&] { return !f.app.checking && !f.app.recheck; }));
  EXPECT_EQ(f.blocks().str(), "xone");
  f.insert(1, "y");
  REQUIRE(replace_file(dir, path, "theirs 2\n"));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::Changed || f.blocks().str() == Str("theirs 2"); }));
  EXPECT(f.app.banner == editor_app::Banner::Changed);
  EXPECT_EQ(f.blocks().str(), "yxone");
  EXPECT(f.dirty());
}

// A banner's button gives the focus back to the document, as the dialogs do. Before, the focus
// went with the banner: Ctrl+S after Keep mine saved nothing and q typed nothing.
TEST(editor_app_banner_buttons_return_focus) {
  ArenaScope scope(scratch());
  TempDir dir("edbannerfocus");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "one\n"));
  Fixture f(path);
  REQUIRE(watch_ready(f.app.watch));
  f.insert(1, "x");
  REQUIRE(replace_file(dir, path, "theirs\n"));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::Changed; }));
  f.s.click(f.s.get_by_test_id("editor-keep-mine"));
  EXPECT(f.s.doc.focus == document_box(f.s));
  f.s.key(Key::S, kMod);
  EXPECT(f.app.saving);
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(path).str(), "xone\n");
  type_key(f.s, Key::Q, 0, 'q');
  EXPECT_EQ(f.blocks().str(), "xqone");

  REQUIRE(replace_file(dir, path, "theirs 2\n"));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::Changed; }));
  f.s.click(f.s.get_by_test_id("editor-reload"));
  EXPECT(f.s.doc.focus == document_box(f.s));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::None && !f.app.checking; }));
  EXPECT_EQ(f.blocks().str(), "theirs 2");

  fs::OsResult r;
  REQUIRE(fs::os_remove(path, stat_of(path), &r));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::Deleted; }));
  f.s.click(f.s.get_by_test_id("editor-save-again"));
  EXPECT(f.s.doc.focus == document_box(f.s));
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(path).str(), "theirs 2\n");
}

// The file is deleted while open: a banner says so, and its Save writes the document there again.
TEST(editor_app_deleted_on_disk) {
  ArenaScope scope(scratch());
  TempDir dir("eddeleted");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "one\n"));
  Fixture f(path);
  REQUIRE(watch_ready(f.app.watch));
  fs::OsResult r;
  REQUIRE(fs::os_remove(path, stat_of(path), &r));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::Deleted; }));
  EXPECT(f.s.query_by_text("a.md was deleted"));
  f.s.click(f.s.get_by_test_id("editor-save-again"));
  REQUIRE(f.saved());
  EXPECT(!f.s.query_by_test_id("editor-banner"));
  EXPECT_EQ(text_of(path).str(), "one\n");
  EXPECT_EQ(f.status().str(), "Saved");
}

// Another program writes the file during the save: nothing is replaced, the status line says why,
// and the banner offers their text, which Reload takes.
TEST(editor_app_save_finds_the_file_changed) {
  ArenaScope scope(scratch());
  TempDir dir("edstale");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "one\n"));
  Fixture f(path);
  f.insert(1, "x");
  {
    MeddleSaves meddle(path);
    editor_app::save(&f.app);
    REQUIRE(f.saved());
  }
  EXPECT_EQ(f.status().str(), "Not saved: a.md changed on disk");
  EXPECT_EQ(text_of(path).str(), "theirs, during the save");
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::Changed; }));
  f.s.click(f.s.get_by_test_id("editor-reload"));
  REQUIRE(f.until([&] { return f.app.banner == editor_app::Banner::None && !f.app.checking; }));
  EXPECT_EQ(f.blocks().str(), "theirs, during the save");
  EXPECT_EQ(f.status().str(), "Saved");
}

// A file this process may not write: the save fails before anything is replaced, and says why.
TEST(editor_app_save_access_denied) {
  ArenaScope scope(scratch());
  TempDir dir("eddenied");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "locked\n"));
  Fixture f(path);
  f.insert(1, "x");
  set_readonly(path);
  editor_app::save(&f.app);
  const bool ran = f.saved();
  set_writable(path);
  REQUIRE(ran);
  EXPECT_EQ(f.status().str(), "Save failed: access denied");
  EXPECT_EQ(text_of(path).str(), "locked\n");
  EXPECT(f.dirty());
  EXPECT_EQ(temporaries(dir.str()), 0);
}

// Closing during a save waits for it: the window closes once the file is written, and no temporary
// is left beside it (the app quits only after every save's on_done).
TEST(editor_app_close_waits_for_the_save) {
  ArenaScope scope(scratch());
  TempDir dir("edquit");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "one\n"));
  Fixture f(path);
  HoldSaves hold;
  f.insert(1, "x");
  f.s.key(Key::S, kMod);
  REQUIRE(wait_for([&] { return hold.held(); }));
  EXPECT_EQ(temporaries(dir.str()), 1);
  EXPECT(!editor_app::request_close(&f.app));
  f.s.act();
  EXPECT(!f.s.query_by_role(Role::AlertDialog));
  EXPECT_EQ(f.host.closes, 0);
  hold.release();
  REQUIRE(f.until([&] { return f.host.closes == 1; }));
  EXPECT_EQ(temporaries(dir.str()), 0);
  EXPECT_EQ(text_of(path).str(), "xone\n");
}

// The app's own save is not a change on disk: no banner and no reload, so the history stays and
// Ctrl+Z undoes the edit made before the save.
TEST(editor_app_own_save_is_not_a_change) {
  ArenaScope scope(scratch());
  TempDir dir("edown");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "one\n"));
  Fixture f(path);
  REQUIRE(watch_ready(f.app.watch));
  f.insert(1, "x");
  f.s.key(Key::S, kMod);
  REQUIRE(f.saved());
  editor_app::check(&f.app);  // as the watch does for the save's rename
  REQUIRE(f.until([&] { return !f.app.checking; }));
  EXPECT(f.app.banner == editor_app::Banner::None);
  EXPECT_EQ(f.blocks().str(), "xone");
  f.s.key(Key::Z, kMod);
  EXPECT_EQ(f.blocks().str(), "one");
  EXPECT(f.dirty());
}

// The watch's event for the file as the app saved it (the same id, size and modified time) starts
// no check, so the app does not read the whole file again after each save: after Ctrl+S, a
// Modified change for the saved entry leaves check_gen as it was, and one with another size starts
// a check.
TEST(editor_app_own_save_event_starts_no_check) {
  ArenaScope scope(scratch());
  TempDir dir("edownevent");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "one\n"));
  Fixture f(path);
  f.insert(1, "x");
  f.s.key(Key::S, kMod);
  REQUIRE(f.saved());
  REQUIRE(f.until([&] { return !f.app.checking; }));
  fs::Change change{.kind = fs::ChangeKind::Modified, .entry = f.app.disk};
  change.entry.name_ptr = "a.md";
  change.entry.name_len = 4;
  const u64 gen = f.app.check_gen;
  editor_app::changes(&f.app, {&change, 1});
  EXPECT_EQ(f.app.check_gen, gen);
  EXPECT(!f.app.checking);
  change.entry.size += 1;
  editor_app::changes(&f.app, {&change, 1});
  EXPECT_EQ(f.app.check_gen, gen + 1);
  REQUIRE(f.until([&] { return !f.app.checking; }));
  EXPECT(f.app.banner == editor_app::Banner::None);
}

// ---------------------------------------------------------------------------------------------
// The markdown round trip

// The bytes of tests/data/editor/name (the tests run from the repository's root).
static String fixture_bytes(Str name) {
  String path, out;
  path.append("tests/data/editor/");
  path.append(name);
  if (!read_file(path.str(), &out)) test::fail(__FILE__, __LINE__, "cannot read %s", path.c_str());
  return out;
}

// Each fixture saves back byte for byte: canonical.md (the markdown writer's form), normalized.md
// (forms the writer changes, "Title\n=====" for "# Title"), normalized.out.md (normalized.md in the
// writer's form), comments.md, crlf_bom.md and front_matter.md. A new document with normalized.md's
// content saves as normalized.out.md, and invalid_utf8.md opens read-only.
TEST(editor_app_round_trip_fixtures) {
  ArenaScope scope(scratch());
  TempDir dir("edfixtures");
  const Str names[] = {"canonical.md", "normalized.md", "normalized.out.md", "comments.md", "crlf_bom.md", "front_matter.md"};
  for (const Str name : names) {
    const String bytes = fixture_bytes(name);
    const Str path = dir.at(name);
    REQUIRE(write_file(path, bytes.str()));
    Fixture f(path);
    EXPECT_EQ(f.app.read_only.str(), "");
    f.s.key(Key::S, kMod);
    REQUIRE(f.saved());
    EXPECT(!f.app.drop_open);
    EXPECT_EQ(text_of(path).str(), bytes.str());
  }
  {
    Fixture f;
    format::MdSource source;
    const String md = fixture_bytes("normalized.md");
    const format::Decoded d = format::markdown_decode_source(f.app.ed.state()->config.get(), md.str(), &source);
    REQUIRE(d.doc);
    model::Transaction tr = f.app.ed.state()->tr();
    tr.replace_with(0, tr.doc->content_size(), d.doc->content());
    REQUIRE(f.app.ed.dispatch(tr));
    f.s.key(Key::S, kMod);
    REQUIRE(f.host.done);
    f.host.answer(dir.at("new.md"));
    REQUIRE(f.saved());
    EXPECT_EQ(text_of(dir.at("new.md")).str(), fixture_bytes("normalized.out.md").str());
  }
  const Str path = dir.at("invalid_utf8.md");
  REQUIRE(write_file(path, fixture_bytes("invalid_utf8.md").str()));
  Fixture f(path);
  EXPECT(f.s.query_by_test_id("editor-readonly"));
}

// A session of keys on tests/data/editor/session.md ("# Notes\n\nFirst line.\n"). At the end of
// "First line.": " Hello ", Ctrl+B, "bold", Ctrl+B, " @Da" (the menu lists 2 people), Enter (Dana
// Whitfield's mention and a space) and "thanks". Left 7 times reaches the mention's end, once more
// its start, and Right its end again. Backspace there takes the whole mention out and Ctrl+Z puts it
// back; the dot marks each step unsaved. Ctrl+S writes "# Notes\n\nFirst line. Hello **bold**
// [@Dana Whitfield](mention:dana?kind=user) thanks\n", which Ctrl+O opens as the same document,
// saved, and which saves again to the same bytes.
TEST(editor_app_scripted_session) {
  ArenaScope scope(scratch());
  TempDir dir("edsession");
  const Str path = dir.at("session.md");
  REQUIRE(write_file(path, fixture_bytes("session.md").str()));
  const Str saved = "# Notes\n\nFirst line. Hello **bold** [@Dana Whitfield](mention:dana?kind=user) thanks\n";
  Fixture f(path);
  EXPECT_EQ(f.blocks().str(), "Notes|First line.");
  EXPECT(!f.dirty());
  REQUIRE_EQ(f.end_of("First line."), 19);
  REQUIRE(select_range(f, 19, 19));
  type_text(f.s, " Hello ");
  EXPECT(f.dirty());
  f.s.key(Key::B, kMod);
  type_text(f.s, "bold");
  f.s.key(Key::B, kMod);
  type_text(f.s, " @Da");
  EXPECT_EQ(menu_rows(f.s).str(), "[Dana Whitfield]|Dario Costa");
  f.s.key(Key::Enter);
  type_text(f.s, "thanks");
  const model::Node* mention = f.app.ed.state()->doc->node_at(31);
  REQUIRE(mention);
  EXPECT_EQ(mention->type->name, "mention");
  EXPECT_EQ(mention->attr("id").str(), "dana");
  EXPECT_EQ(mention->attr("label").str(), "Dana Whitfield");
  EXPECT_EQ(mention->attr("kind").str(), "user");
  EXPECT_EQ(selection_of(f.app).str(), "39-39");
  for (int i = 0; i < 7; ++i) f.s.key(Key::Left);
  EXPECT_EQ(selection_of(f.app).str(), "32-32");
  f.s.key(Key::Left);
  EXPECT_EQ(selection_of(f.app).str(), "31-31");
  f.s.key(Key::Right);
  EXPECT_EQ(selection_of(f.app).str(), "32-32");
  EXPECT(f.dirty());
  f.s.key(Key::Backspace);
  EXPECT_EQ(markdown_of(f.app).str(), "# Notes\n\nFirst line. Hello **bold**  thanks");
  EXPECT_EQ(selection_of(f.app).str(), "31-31");
  EXPECT(f.dirty());
  f.s.key(Key::Z, kMod);
  EXPECT_EQ(markdown_of(f.app).str(), "# Notes\n\nFirst line. Hello **bold** [@Dana Whitfield](mention:dana?kind=user) thanks");
  EXPECT(f.dirty());
  const model::NodeRef before = f.app.ed.state()->doc;
  f.s.key(Key::S, kMod);
  REQUIRE(f.saved());
  EXPECT(!f.dirty());
  EXPECT_EQ(text_of(path).str(), saved);
  f.s.key(Key::O, kMod);
  REQUIRE(f.host.done);
  f.host.answer(path);
  REQUIRE(f.until([&] { return !f.app.loading; }));
  EXPECT(f.app.ed.state()->doc.get() != before.get());
  EXPECT(f.app.ed.state()->doc->eq(before.get()));
  EXPECT(!f.dirty());
  f.s.key(Key::S, kMod);
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(path).str(), saved);
}

// A front matter is kept as read and is not in the document; the status line says the file has
// one. Before, "---\ntitle: Notes\ntags: [a, b]\n---" read as a rule and a heading. Text typed into
// a file that holds only a front matter goes after it on a line of its own, with the file's line
// ends. "---" and a blank line is a rule.
TEST(editor_app_front_matter) {
  ArenaScope scope(scratch());
  TempDir dir("edfront");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, fixture_bytes("front_matter.md").str()));
  {
    Fixture f(path);
    EXPECT_EQ(f.blocks().str(), "Notes|Body.");
    EXPECT(f.s.query_by_text("Front matter"));
    f.insert(f.end_of("Body."), "x");
    f.s.key(Key::S, kMod);
    REQUIRE(f.saved());
    EXPECT_EQ(text_of(path).str(), "---\ntitle: Notes\ntags: [a, b]\n---\n\n# Notes\n\nBody.x\n");
  }
  REQUIRE(write_file(path, "---\r\na: 1\r\n---"));
  {
    Fixture f(path);
    EXPECT_EQ(f.blocks().str(), "");
    EXPECT(f.s.query_by_text("Front matter"));
    f.insert(1, "x");
    f.s.key(Key::S, kMod);
    REQUIRE(f.saved());
    EXPECT_EQ(text_of(path).str(), "---\r\na: 1\r\n---\r\nx\r\n");
    f.insert(2, "y");
    f.s.key(Key::S, kMod);
    REQUIRE(f.saved());
    EXPECT_EQ(text_of(path).str(), "---\r\na: 1\r\n---\r\nxy\r\n");
  }
  REQUIRE(write_file(path, "---\n\nText\n"));
  Fixture f(path);
  EXPECT(!f.s.query_by_text("Front matter"));
  EXPECT_EQ(f.app.ed.state()->doc->child_count(), 2);
}

// A file with no front matter whose first block is a rule is saved with "***" for that rule when
// "---" would read back as the start of a front matter (a line that is not blank after it, and a
// "---" line later). Example: "Intro\n\n---\nfoo\n\n---\n\nbody\n" with Intro deleted saves as
// "***\nfoo\n\n---\n\nbody\n", which reads back with no front matter and its 4 blocks.
TEST(editor_app_leading_rule_is_not_front_matter) {
  ArenaScope scope(scratch());
  TempDir dir("edrule");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "Intro\n\n---\nfoo\n\n---\n\nbody\n"));
  Fixture f(path);
  model::Transaction tr = f.app.ed.state()->tr();
  REQUIRE(tr.delete_(0, f.end_of("Intro") + 1));
  f.app.ed.dispatch(tr);
  f.s.key(Key::S, kMod);
  REQUIRE(f.saved());
  const String bytes = text_of(path);
  EXPECT_EQ(bytes.str(), "***\nfoo\n\n---\n\nbody\n");
  const Slice<const u8> data = {(const u8*)bytes.str().ptr, bytes.len()};
  String front;
  format::MdSource source;
  const format::Decoded d = editor_app::decode_file(*f.app.ed.state(), data, editor_app::scan_bytes(data), front, source);
  REQUIRE(d.doc);
  EXPECT_EQ(front.str(), "");
  EXPECT_EQ(d.doc->text_between(0, d.doc->content_size(), "|", "---").str(), "---|foo|---|body");
}

// A save that would remove a comment from an edited block, or turn it into text, asks first and
// counts each copy: the list item "- a <!-- c -->\n\n  <!-- c -->" holds two, and with x typed after
// the first its new bytes "- a \<!-- c -->x" hold one, escaped. Nothing is written before Save.
TEST(editor_app_save_asks_before_dropping_html) {
  ArenaScope scope(scratch());
  TempDir dir("eddrop");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "- a <!-- c -->\n\n  <!-- c -->"));
  Fixture f(path);
  EXPECT_EQ(f.blocks().str(), "a <!-- c -->");
  f.insert(f.end_of("a "), "x");
  f.s.key(Key::S, kMod);
  REQUIRE(f.s.query_by_role(Role::AlertDialog));
  EXPECT(f.s.query_by_text("Saving removes 1 HTML comment and turns 1 HTML comment into text"));
  EXPECT(f.s.query_by_text("Edited blocks are saved without <!-- c -->, and with <!-- c --> as text."));
  EXPECT(!f.app.saving);
  f.s.click(f.s.get_by_role(Role::Button, "Save"));
  REQUIRE(f.saved());
  EXPECT(!f.s.query_by_role(Role::AlertDialog));
  EXPECT(f.s.doc.focus == document_box(f.s));
  EXPECT_EQ(text_of(path).str(), "- a \\<!-- c -->x");
  EXPECT(!f.dirty());
}

// A comment between blocks is in no block's bytes, so it does not count for the edited block: in
// "<!-- c -->\n\n- a\n\n  <!-- c -->\n" with x typed after a, the item's comment goes and the prompt
// names it, though the same text stays at the top of the file.
TEST(editor_app_drop_prompt_gap_comment) {
  ArenaScope scope(scratch());
  TempDir dir("eddropgap");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "<!-- c -->\n\n- a\n\n  <!-- c -->\n"));
  Fixture f(path);
  f.insert(f.end_of("a"), "x");
  f.s.key(Key::S, kMod);
  REQUIRE(f.s.query_by_text("Saving removes 1 HTML comment"));
  EXPECT(f.s.query_by_text("Edited blocks are saved without <!-- c -->."));
  f.s.click(f.s.get_by_role(Role::Button, "Save"));
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(path).str(), "<!-- c -->\n\n- ax\n");
}

// The prompt names what goes, by fate: an unknown tag pair is removed ("C <x>d</x>" saves as
// "C dx"), a comment in a paragraph turns into text. A tag the editor reads as a mark is kept
// ("<b>f</b>" saves as "**f**"). Save covers only what the prompt named: a later save that drops
// <y> asks again.
TEST(editor_app_drop_prompt_names_what_goes) {
  ArenaScope scope(scratch());
  TempDir dir("eddropnames");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "A <!-- one --> b\n\nC <x>d</x>\n\nE <b>f</b> <y>g</y>\n"));
  {
    Fixture f(path);
    f.insert(f.end_of("A "), "x");
    f.insert(f.end_of("C "), "x");
    f.s.key(Key::S, kMod);
    REQUIRE(f.s.query_by_text("Saving removes 1 HTML tag and turns 1 HTML comment into text"));
    EXPECT(f.s.query_by_text("Edited blocks are saved without <x>, and with <!-- one --> as text."));
    f.s.click(f.s.get_by_role(Role::Button, "Save"));
    REQUIRE(f.saved());
    EXPECT_EQ(text_of(path).str(), "A \\<!-- one --> bx\n\nC dx\n\nE <b>f</b> <y>g</y>\n");
    f.insert(f.end_of("E "), "x");
    f.s.key(Key::S, kMod);
    REQUIRE(f.s.query_by_text("Saving removes 1 HTML tag"));
    EXPECT(f.s.query_by_text("Edited blocks are saved without <y>."));
    EXPECT_EQ(text_of(path).str(), "A \\<!-- one --> bx\n\nC dx\n\nE <b>f</b> <y>g</y>\n");
    f.s.click(f.s.get_by_role(Role::Button, "Save"));
    REQUIRE(f.saved());
    EXPECT_EQ(text_of(path).str(), "A \\<!-- one --> bx\n\nC dx\n\nE **f** gx\n");
  }
  REQUIRE(write_file(path, "a <b>c</b>\n"));
  Fixture f(path);
  f.insert(1, "x");
  f.s.key(Key::S, kMod);
  EXPECT(!f.s.query_by_role(Role::AlertDialog));
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(path).str(), "xa **c**\n");
}

// A tag the editor reads as a mark or node keeps only the attributes its writer writes back, and
// the prompt names each one a save drops: the link in "See <a href="https://x.dev" rel="me">y</a>"
// saves as "[y](https://x.dev)" without rel="me" (a link's title and target stay), "<b class="k">"
// as "**" without class="k", and a resized image block without height="80".
TEST(editor_app_drop_prompt_names_attributes) {
  ArenaScope scope(scratch());
  TempDir dir("eddropattrs");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "See <a href=\"https://x.dev\" rel=\"me\">y</a>\n\n"
                           "T <a href=\"https://x.dev\" title=\"t\" target=\"_blank\">z</a>\n"));
  {
    Fixture f(path);
    f.insert(f.end_of("See"), "x");
    f.insert(f.end_of("T "), "x");
    f.s.key(Key::S, kMod);
    REQUIRE(f.s.query_by_text("Saving removes 1 HTML attribute"));
    EXPECT(f.s.query_by_text("Edited blocks are saved without rel=\"me\"."));
    f.s.click(f.s.get_by_role(Role::Button, "Save"));
    REQUIRE(f.saved());
    EXPECT_EQ(text_of(path).str(), "See [y](https://x.dev)x\n\nT [z](https://x.dev \"t\"){target=_blank}x\n");
  }
  REQUIRE(write_file(path, "E <b class=\"k\">f</b>\n\n<img src=\"a.png\" height=\"80\">\n"));
  Fixture f(path);
  f.insert(f.end_of("E "), "x");
  model::Transaction tr = f.app.ed.state()->tr();
  REQUIRE(tr.set_node_attribute(f.app.ed.state()->doc->child(0)->node_size(), "width", model::Value(120.0)));
  f.app.ed.dispatch(tr);
  f.s.key(Key::S, kMod);
  REQUIRE(f.s.query_by_text("Saving removes 2 HTML attributes"));
  EXPECT(f.s.query_by_text("Edited blocks are saved without class=\"k\" and height=\"80\"."));
  f.s.click(f.s.get_by_role(Role::Button, "Save"));
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(path).str(), "E **fx**\n\n![](a.png){width=120}\n");
}

// Cancel in the drop prompt writes nothing and keeps the edits, and the next save asks again.
// While the prompt is open the window does not close and Ctrl+N does nothing; closing, Save in the
// unsaved changes dialog and then Cancel in the prompt keeps the window open.
TEST(editor_app_drop_prompt_cancel) {
  ArenaScope scope(scratch());
  TempDir dir("eddropcancel");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "C <x>d</x>\n"));
  Fixture f(path);
  f.insert(f.end_of("C "), "x");
  f.s.key(Key::S, kMod);
  REQUIRE(f.s.query_by_text("Saving removes 1 HTML tag"));
  EXPECT(!editor_app::request_close(&f.app));
  f.s.key(Key::N, kMod);
  EXPECT(f.app.ask == editor_app::Then::None);
  EXPECT_EQ(f.blocks().str(), "C dx");
  f.s.click(f.s.get_by_role(Role::Button, "Cancel"));
  EXPECT(!f.s.query_by_role(Role::AlertDialog));
  EXPECT(f.s.doc.focus == document_box(f.s));
  EXPECT(f.dirty());
  EXPECT(!f.app.saving);
  EXPECT_EQ(text_of(path).str(), "C <x>d</x>\n");
  EXPECT(!editor_app::request_close(&f.app));
  f.s.act();
  f.s.click(f.s.get_by_role(Role::Button, "Save"));
  REQUIRE(f.s.query_by_text("Saving removes 1 HTML tag"));
  f.s.click(f.s.get_by_role(Role::Button, "Cancel"));
  EXPECT(!f.s.query_by_role(Role::AlertDialog));
  EXPECT(f.app.after_save == editor_app::Then::None);
  EXPECT_EQ(f.host.closes, 0);
  EXPECT_EQ(text_of(path).str(), "C <x>d</x>\n");
}

// When the edited blocks cannot be saved in place, the writer writes the whole file, and the app
// asks first: "* a\n\n- b\n" holds two lists, and the first one in the writer's form, "- ax", would
// read back as one list with the second.
TEST(editor_app_rewrite_prompt) {
  ArenaScope scope(scratch());
  TempDir dir("edrewrite");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "* a\n\n- b\n"));
  Fixture f(path);
  f.insert(f.end_of("a"), "x");
  f.s.key(Key::S, kMod);
  REQUIRE(f.s.query_by_text("Saving rewrites a.md in the editor's markdown form"));
  EXPECT(f.s.query_by_text("Every block is written again, not only the edited ones."));
  f.s.click(f.s.get_by_role(Role::Button, "Save"));
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(path).str(), "- ax\n\n* b\n");
  EXPECT(!f.dirty());
}

// The rewrite prompt's Save holds for the rest of the load, even when that save fails, but what a
// save drops asks each time: "* a\n\n- b <x>c</x>\n" with x typed after a asks for both, the save
// fails (the volume fills up), and saving again asks only for <x>, which the whole file loses.
TEST(editor_app_rewrite_prompt_once_per_load) {
  ArenaScope scope(scratch());
  TempDir dir("edrewriteonce");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "* a\n\n- b <x>c</x>\n"));
  Fixture f(path);
  f.insert(f.end_of("a"), "x");
  f.s.key(Key::S, kMod);
  REQUIRE(f.s.query_by_text("Saving rewrites a.md in the editor's markdown form"));
  EXPECT(f.s.query_by_text("Every block is written again, not only the edited ones. It is saved without <x>."));
  {
    FailSaves fail;
    f.s.click(f.s.get_by_role(Role::Button, "Save"));
    REQUIRE(f.saved());
  }
  EXPECT_EQ(f.status().str(), "Save failed: not enough space");
  EXPECT_EQ(text_of(path).str(), "* a\n\n- b <x>c</x>\n");
  f.s.key(Key::S, kMod);
  REQUIRE(f.s.query_by_text("Saving removes 1 HTML tag"));
  EXPECT(f.s.query_by_text("The file is saved without <x>."));
  f.s.click(f.s.get_by_role(Role::Button, "Save"));
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(path).str(), "- ax\n\n* b c\n");
  f.insert(f.end_of("b"), "y");
  f.s.key(Key::S, kMod);
  EXPECT(!f.s.query_by_role(Role::AlertDialog));
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(path).str(), "- ax\n\n* b cy\n");
}

// Text typed into a file that holds only a comment goes after it, and the comment stays: no prompt.
TEST(editor_app_comment_only_file) {
  ArenaScope scope(scratch());
  TempDir dir("edcomment");
  const Str path = dir.at("a.md");
  REQUIRE(write_file(path, "<!-- c -->\n"));
  Fixture f(path);
  f.insert(1, "x");
  f.s.key(Key::S, kMod);
  EXPECT(!f.s.query_by_role(Role::AlertDialog));
  REQUIRE(f.saved());
  EXPECT_EQ(text_of(path).str(), "<!-- c -->\n\nx\n");
}

// A long file with blocks of differing heights (wrapping paragraphs, code, lists): 400 blocks.
static String long_markdown() {
  String text;
  for (i32 i = 0; i < 100; ++i)
    text.appendf("## Part %d\n\nA paragraph long enough to wrap in the column, so that the blocks differ in height and "
                 "the view measures each one as it lays it out: part %d of the document.\n\n```\nfirst %d\nsecond\nthird\n"
                 "```\n\n- one\n- two\n\n",
                 i, i, i);
  return text;
}

// main() mounts the app, starts the read and waits for it before the window's first frame: that
// frame shows the file from its top, ready to edit, and the view stays there.
TEST(editor_app_first_frame_shows_the_file) {
  ArenaScope scope(scratch());
  TempDir dir("edfirst");
  const Str path = dir.at("long.md");
  REQUIRE(write_file(path, long_markdown().str()));
  loop_init();
  FakeHost host;
  editor_app::App app;
  app.path.append(path);
  app.host = host_of(&host);
  {
    Screen s;
    s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
    s.rt.mount(editor_app::EditorApp, editor_app::EditorAppProps{&app});  // no frame yet, as in main()
    editor_app::start(&app);
    // The read ends: the app took it (it is not loading), or dropped it (nothing is in flight).
    REQUIRE(wait_for([&] { return !app.loading || fs::idle(); }));
    s.act();  // the window's first frame
    EXPECT(s.doc.focus == document_box(s));
    EXPECT_EQ(ui::testing::text_content(s.get_by_test_id("editor-status")).str(), "Saved");
    EXPECT(editor_app::editable(&app));
    EXPECT_EQ(app.ed.state()->doc->child_count(), 400);
    EXPECT(s.within(document_box(s)).query_by_text("Part 0"));
    const ui::VirtualListHandle& list = app.ed.core.ptr()->layout;
    EXPECT(list.scroll_offset() == 0);
    for (u32 i = 0; i < 10; ++i) s.rt.frame(nullptr);
    EXPECT(list.scroll_offset() == 0);
    s.advance(2000);  // caret blinks
    EXPECT(list.scroll_offset() == 0);
    EXPECT(s.within(document_box(s)).query_by_text("Part 0"));
    editor_app::stop(&app);
    EXPECT(settle());
  }
}

// A read that ends after the first frame (a slow volume, or one slower than main() waits for):
// once the file is read the document has the focus with no click, so the first key types there.
// The Fixture's first frame comes before the read starts; main()'s, on a read slower than it waits
// for, while the read runs ("Opening", read only).
TEST(editor_app_focus_after_a_slow_read) {
  ArenaScope scope(scratch());
  TempDir dir("edslow");
  const Str path = dir.at("notes.md");
  REQUIRE(write_file(path, "# Notes\n"));
  {
    Fixture f(path);
    EXPECT(f.s.doc.focus == document_box(f.s));
    type_key(f.s, Key::M, platform::ModShift, 'M');
    EXPECT_EQ(f.blocks().str(), "MNotes");
  }
  FakeHost host;
  editor_app::App app;
  app.path.append(path);
  app.host = host_of(&host);
  {
    Screen s;
    s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
    s.rt.mount(editor_app::EditorApp, editor_app::EditorAppProps{&app});
    editor_app::start(&app);
    s.act();  // the first frame: only the loop delivers the read, so it is still running
    EXPECT_EQ(ui::testing::text_content(s.get_by_test_id("editor-status")).str(), "Opening");
    EXPECT(!editor_app::editable(&app));
    REQUIRE(wait_for([&] { return !app.loading; }));
    s.act();
    EXPECT(s.doc.focus == document_box(s));
    type_key(s, Key::M, platform::ModShift, 'M');
    EXPECT_EQ(app.ed.state()->doc->text_content().str(), "MNotes");
    editor_app::stop(&app);
    EXPECT(settle());
  }
}

// ---------------------------------------------------------------------------------------------
// The counters

// The UI work of the frames a typed character runs (its key down, text and key up), summed over
// them: elements reconciled and heap allocations.
struct KeyWork {
  u64 frames = 0, touched = 0, allocs = 0;
};
static KeyWork type_counted(Screen& s, Key k, u32 cp) {
  KeyWork w;
  const auto send = [&](platform::Event e) {
    e.time = s.clock;
    s.rt.input(e);
    for (u32 i = 0; i < 100 && s.rt.pending(); ++i) {
      s.rt.frame(s.canvas);
      ++w.frames;
      w.touched += s.rt.stats.render.touched;
      w.allocs += s.rt.stats.allocs;
    }
    s.act();
  };
  send({.kind = platform::EventKind::KeyDown, .key = k});
  send({.kind = platform::EventKind::Text, .codepoint = cp});
  send({.kind = platform::EventKind::KeyUp, .key = k});
  return w;
}

// The work of one typed character, as the editor view's counters and the app's plugins count it.
struct TypedWork {
  editor::EditorStats before, after;
  KeyWork ui;
  editor_app::CountWork find, words;
  editor_app::OutlineWork outline;
  u64 compares = 0, menu_renders = 0;
};
static TypedWork type_measured(Fixture& f, Key k, u32 cp) {
  TypedWork w;
  editor_app::App& app = f.app;
  w.before = app.ed.stats();
  const editor_app::CountWork find = app.find_work, words = app.count_work;
  const editor_app::OutlineWork outline = app.outline_work;
  const u64 compares = app.dirty_compares, menu_renders = app.menu_work.renders;
  w.ui = type_counted(f.s, k, cp);
  w.after = app.ed.stats();
  w.find = {app.find_work.changed - find.changed, app.find_work.scanned - find.scanned};
  w.words = {app.count_work.changed - words.changed, app.count_work.scanned - words.scanned};
  w.outline = {app.outline_work.changed - outline.changed, app.outline_work.scanned - outline.scanned, 0};
  w.compares = app.dirty_compares - compares;
  w.menu_renders = app.menu_work.renders - menu_renders;
  return w;
}

static void log_typed(Str what, const TypedWork& w) {
  log_info("%.*s: %llu rows, %llu blocks built, %llu view and %llu model allocations, %llu map visits; %llu frames: %llu "
           "elements reconciled, %llu allocations; find read %llu of %llu changed, words %llu of %llu, outline %llu of %llu",
           (int)what.len(), what.ptr, (unsigned long long)(w.after.rows_rendered - w.before.rows_rendered),
           (unsigned long long)(w.after.blocks_rendered - w.before.blocks_rendered),
           (unsigned long long)(w.after.view_allocs - w.before.view_allocs),
           (unsigned long long)(w.after.model_allocs - w.before.model_allocs),
           (unsigned long long)(w.after.map_visits - w.before.map_visits), (unsigned long long)w.ui.frames,
           (unsigned long long)w.ui.touched, (unsigned long long)w.ui.allocs, (unsigned long long)w.find.scanned,
           (unsigned long long)w.find.changed, (unsigned long long)w.words.scanned, (unsigned long long)w.words.changed,
           (unsigned long long)w.outline.scanned, (unsigned long long)w.outline.changed);
}

// A character typed in a 10,002-block document ("## Part 0" to "## Part 49", each before 199
// paragraphs, then "q 1" and "q 2") with every plugin and the find bar open on "part", at the end
// of "p 25.1ab". The view renders 1 row, builds 1 block and allocates 0 times itself. The model
// allocates 31 times at most in a debug build and 17 in a release build, none of them in the app's
// own plugins (without them: 31 and 17 as well) and 7 in the library plugins (with
// PluginSet::None: 24 and 10): 3 for the markdown shortcuts, 1 each for toggle and callout, tables
// and links, and 1 for the quote's rule, which runs in the markdown shortcuts' match window only
// (the quote alone adds 0, and skipping the markdown shortcuts saves 4). The frames reconcile 4
// elements with 4 allocations at most. The app's plugins read the changed paragraph only: find and
// the word count read it out and in (2), the outline 2 per changed block at most; the dot compares
// no documents and the menu does not render.
TEST(editor_app_counters_per_typed_character) {
  ArenaScope scope(scratch());
  TempDir dir("edcounters");
  const Str path = dir.at("long.md");
  String text = parts_file();
  text.append("q 1\n\nq 2\n");
  REQUIRE(write_file(path, text.str()));
  Fixture f(path);
  REQUIRE_EQ(f.app.ed.state()->doc->child_count(), 10002);
  const auto caret = [&](i32 pos) {
    model::Transaction tr = f.app.ed.state()->tr();
    tr.set_selection(model::text_selection(tr.doc.get(), pos));
    f.app.ed.dispatch(tr);
    f.s.act();
  };
  caret(f.end_of("p 25.1"));
  f.app.ed.scroll_to_block(4995);
  f.s.act();
  f.s.key(Key::F, kMod);
  REQUIRE(find_field(f.s));
  type_text(f.s, "part");
  f.s.focus(document_box(f.s));
  caret(f.end_of("p 25.1"));
  EXPECT_EQ(find_count(f.s).str(), "50 matches");
  type_key(f.s, Key::A, 0, 'a');  // warm-up: the first key shows the dot
  type_key(f.s, Key::B, 0, 'b');
  EXPECT(f.dirty());
  const TypedWork w = type_measured(f, Key::C, 'c');
  EXPECT(starts_with(f.app.ed.state()->doc->child(5001)->text_content().str(), "p 25.1abc"));
  EXPECT_EQ(w.after.transactions - w.before.transactions, 1);
  EXPECT_EQ(w.after.rows_rendered - w.before.rows_rendered, 1);
  EXPECT_EQ(w.after.rows_mounted - w.before.rows_mounted, 0);
  EXPECT_EQ(w.after.blocks_rendered - w.before.blocks_rendered, 1);
  EXPECT_EQ(w.after.view_allocs - w.before.view_allocs, 0);
  const u64 model_allocs = w.after.model_allocs - w.before.model_allocs;
#if IW_DEBUG
  EXPECTF(model_allocs <= 31, "%llu model allocations", (unsigned long long)model_allocs);
#else
  EXPECTF(model_allocs <= 17, "%llu model allocations", (unsigned long long)model_allocs);
#endif
  const u64 visits = w.after.map_visits - w.before.map_visits;
  EXPECTF(visits <= 6, "%llu map visits", (unsigned long long)visits);
  EXPECTF(w.ui.touched <= 4, "%llu elements reconciled", (unsigned long long)w.ui.touched);
  EXPECTF(w.ui.allocs <= 4, "%llu frame allocations", (unsigned long long)w.ui.allocs);
  EXPECT_EQ(w.find.changed, 1);
  EXPECT_EQ(w.find.scanned, 2);
  EXPECT_EQ(w.words.changed, 1);
  EXPECT_EQ(w.words.scanned, 2);
  EXPECT_EQ(w.outline.changed, 1);
  EXPECTF(w.outline.scanned <= 2 * w.outline.changed, "%llu blocks scanned", (unsigned long long)w.outline.scanned);
  EXPECT_EQ(w.compares, 0);
  EXPECT_EQ(w.menu_renders, 0);
  if (test::verbose()) log_typed("10,002 blocks, a typed character", w);
}

// A character typed at the end of the last item of a 2,000-item list: the view builds the list, the
// item and the paragraph (3 blocks) in 1 row with 0 map visits, 37 model allocations at most in a
// debug build (the view alone: 33) and 17 in a release build, and the frames reconcile 4 elements
// with 4 allocations at most, not the 2,000 items'. The word count reads the paragraph out and in,
// not the list's 2,000 paragraphs.
TEST(editor_app_counters_in_a_long_list) {
  ArenaScope scope(scratch());
  TempDir dir("edcounters");
  const Str path = dir.at("list.md");
  String text;
  for (i32 i = 1; i <= 2000; ++i) text.appendf("- Item %d\n", i);
  REQUIRE(write_file(path, text.str()));
  Fixture f(path);
  REQUIRE_EQ(f.app.ed.state()->doc->child_count(), 1);
  REQUIRE_EQ(f.app.ed.state()->doc->child(0)->child_count(), 2000);
  {
    model::Transaction tr = f.app.ed.state()->tr();
    tr.set_selection(model::text_selection(tr.doc.get(), f.end_of("Item 2000")));
    f.app.ed.dispatch(tr);
    f.s.act();
  }
  type_key(f.s, Key::A, 0, 'a');
  type_key(f.s, Key::B, 0, 'b');
  const TypedWork w = type_measured(f, Key::C, 'c');
  EXPECT_EQ(f.end_of("Item 2000abc"), f.app.ed.state()->doc->content_size() - 3);
  EXPECT_EQ(w.after.rows_rendered - w.before.rows_rendered, 1);
  EXPECT_EQ(w.after.blocks_rendered - w.before.blocks_rendered, 3);
  EXPECT_EQ(w.after.view_allocs - w.before.view_allocs, 0);
  const u64 model_allocs = w.after.model_allocs - w.before.model_allocs;
#if IW_DEBUG
  EXPECTF(model_allocs <= 37, "%llu model allocations", (unsigned long long)model_allocs);
#else
  EXPECTF(model_allocs <= 17, "%llu model allocations", (unsigned long long)model_allocs);
#endif
  const u64 visits = w.after.map_visits - w.before.map_visits;
  EXPECTF(visits == 0, "%llu map visits", (unsigned long long)visits);
  EXPECTF(w.ui.touched <= 4, "%llu elements reconciled", (unsigned long long)w.ui.touched);
  EXPECTF(w.ui.allocs <= 4, "%llu frame allocations", (unsigned long long)w.ui.allocs);
  EXPECT_EQ(w.words.changed, 1);
  EXPECT_EQ(w.words.scanned, 2);
  EXPECT_EQ(w.compares, 0);
  if (test::verbose()) log_typed("2,000 items, a typed character", w);
}

// ---------------------------------------------------------------------------------------------
// Screenshots (apps/editor/screenshot.h)

// Each --screenshot route, mounted on a Screen of its default size, shows what screenshot.h says
// it shows: "/mention" the 2 people, "/find" "1 of 28", "/outline" Dates marked with the caret at
// its start, "/popover" the outline's 6 headings at 800 px.
TEST(editor_app_screenshot_routes) {
  u32 checked = 0;
  for (const editor_app::shots::Route& r : editor_app::shots::kRoutes) {
    editor_app::shots::Fixture f(r.name);
    Screen s({.viewport = {(f32)r.width, (f32)r.height}});
    s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
    f.mount(s);
    const Str name = r.name;
    const int n = (int)name.len();
    EXPECTF(title(s).str() == Str("Notes.md"), "/%.*s", n, name.ptr);
    const bool thanks = name == "dirty" || name == "close" || name == "changed";
    const bool edited = thanks || name == "mention" || name == "slash";
    EXPECTF((s.query_by_test_id("editor-dirty") != nullptr) == edited, "/%.*s", n, name.ptr);
    i32 from, to;
    if (thanks) EXPECT(editor_app::shots::find_text(f.app.ed.state()->doc.get(), "Send it to the team Thanks", from, to));
    if (name == "") {
      EXPECT_EQ(marked(s).str(), "Release notes");
      EXPECT_EQ(s.within(s.get_by_test_id("editor-outline")).query_all_by_role(Role::Button).len, 6u);
    } else if (name == "mention") {
      EXPECT_EQ(menu_rows(s).str(), "[Dana Whitfield]|Dario Costa");
    } else if (name == "slash") {
      const String rows = menu_rows(s);
      u32 bars = 0;
      for (usize i = 0; i < rows.len(); ++i) bars += rows.str()[i] == '|';
      EXPECTF(starts_with(rows.str(), "[Table]|") && bars == 11, "%s", rows.c_str());
    } else if (name == "link") {
      REQUIRE(link_field(s));
      EXPECT(link_field(s)->text == Str("example.com"));
    } else if (name == "find") {
      const String count = find_count(s);
      EXPECTF(count.str() == Str("1 of 28"), "%s", count.c_str());
    } else if (name == "close") {
      REQUIRE(s.query_by_role(Role::AlertDialog));
      EXPECT(s.query_by_text("Save changes to Notes.md?"));
    } else if (name == "changed") {
      EXPECT(s.query_by_text("Notes.md changed on disk"));
    } else if (name == "readonly") {
      EXPECT(s.query_by_text("Not valid UTF-8 at byte 12: read only"));
    } else if (name == "wrap") {
      EXPECT(!s.query_by_test_id("editor-outline"));
      EXPECT_EQ(f.app.ed.state()->doc->child_count(), 1);
    } else if (name == "outline") {
      EXPECT_EQ(marked(s).str(), "Dates");
      const model::StateRef state = f.app.ed.state();
      REQUIRE(editor_app::shots::find_text(state->doc.get(), "Dates", from, to));
      EXPECT_EQ(state->selection.head(), from);
      // Dates is top-level block 6 (after the heading, a paragraph, Plans, 2 lists and a paragraph),
      // and the text below it is taller than the window, so the click scrolls it to the top.
      EXPECT(f.app.ed.scroll_offset() > 0);
      EXPECT_EQ(f.app.ed.scroll_offset(), f.app.ed.block_top(6));
    } else if (name == "popover") {
      Element* dialog = s.query_by_role(Role::Dialog);
      REQUIRE(dialog);
      Element* nav = s.within(dialog).get_by_role(Role::Navigation, "On this page");
      REQUIRE(nav);
      EXPECT_EQ(s.within(nav).get_all_by_role(Role::Button).len, 6u);
    } else if (name == "palette") {
      Element* dialog = s.query_by_test_id("editor-palette");
      REQUIRE(dialog);
      EXPECT(s.within(dialog).query_by_role(Role::Combobox, "Search commands"));
      EXPECT(s.within(dialog).query_by_text("Change theme"));
    } else if (name == "theme") {
      Element* dialog = s.query_by_test_id("editor-theme-dialog");
      REQUIRE(dialog);
      EXPECT(s.within(dialog).query_by_role(Role::Combobox, "Search themes"));
    }
    ++checked;
  }
  EXPECT_EQ(checked, 14u);
}

// editor --screenshot ROUTE OUT.png: a PNG of the route's default size (/popover: 800x600), the same
// bytes twice and other bytes for "/" at that size; a file path as the route is a usage error (2),
// and so are a missing OUT.png and a size on the wrong side of 900 px for /popover and /outline; a
// failed write is 1.
TEST(editor_app_screenshot_command) {
  const char* args[] = {"/popover", "shot.png"};
  Slice<const char* const> options{args, IW_COUNT(args)};
  String err;
  Array<u8> bytes;
  auto save = [&bytes](Str, Slice<const u8> png) {
    bytes.clear();
    bytes.append(png.data, (u32)png.len);
    return true;
  };
  REQUIRE_EQ(editor_app::shots::command(options, err, save), 0);
  EXPECTF(!err.len(), "%s", err.c_str());
  codec::Image img;
  REQUIRE_EQ(codec::png_decode(bytes.slice(), &img), codec::PngError::None);
  EXPECT_EQ(img.w, 800);
  EXPECT_EQ(img.h, 600);
  const u64 popover = hash_bytes(bytes.data, bytes.len);
  REQUIRE_EQ(editor_app::shots::command(options, err, save), 0);
  EXPECT_EQ(hash_bytes(bytes.data, bytes.len), popover);
  const char* root[] = {"/", "shot.png", "--size", "800x600"};
  REQUIRE_EQ(editor_app::shots::command({root, IW_COUNT(root)}, err, save), 0);
  EXPECT(hash_bytes(bytes.data, bytes.len) != popover);
  EXPECTF(!err.len(), "%s", err.c_str());
  args[0] = "C:\\docs\\notes.md";
  EXPECT_EQ(editor_app::shots::command(options, err, save), 2);
  EXPECT(find(err.str(), "choose /, /dirty, /mention") >= 0);
  err.clear();
  EXPECT_EQ(editor_app::shots::command({args, 1}, err, save), 2);
  EXPECT(find(err.str(), "usage: editor --screenshot ROUTE OUT.png") >= 0);
  err.clear();
  // From 900 px the outline is a column, so "/popover" has no button to click there, and below
  // 900 px "/outline" has no column.
  const char* wide[] = {"/popover", "shot.png", "--size", "1000x600"};
  EXPECT_EQ(editor_app::shots::command({wide, IW_COUNT(wide)}, err, save), 2);
  EXPECT(find(err.str(), "/popover needs a --size below 900 px wide") >= 0);
  err.clear();
  const char* narrow[] = {"outline", "shot.png", "--size", "800x600"};
  EXPECT_EQ(editor_app::shots::command({narrow, IW_COUNT(narrow)}, err, save), 2);
  EXPECT(find(err.str(), "/outline needs a --size at least 900 px wide") >= 0);
  err.clear();
  args[0] = "popover";
  EXPECT_EQ(editor_app::shots::command(options, err, [](Str, Slice<const u8>) { return false; }), 1);
  EXPECT(find(err.str(), "cannot write 'shot.png'") >= 0);
}

// ---------------------------------------------------------------------------------------------
// The bench (apps/editor/bench.h)

namespace bench = editor_app::bench;

// The bench's window on a Fixture's Screen: every frame takes 1 ms of the fake clock, a wait runs
// the file loop, and memory() gives the scripted readings in order.
struct BenchHost {
  Fixture& f;
  bool backend_changed = false;
  Array<platform::MemoryUsage> script;
  u32 reads = 0;
  u64 now() const { return f.s.clock; }
  void send(const platform::Event& e) { f.s.rt.input(e); }
  void frame() {
    f.s.clock += 1000000;
    f.s.rt.frame(f.s.canvas);
  }
  bool pending() { return f.s.rt.pending(); }
  bool alive() { return true; }
  template<typename F> bool wait(F&& done, f64) { return f.until(done); }
  platform::MemoryUsage memory() { return reads < script.len ? script[reads++] : platform::MemoryUsage{}; }
};

static bool bench_json(const String& o, json::Value* v) {
  return json::parse(o.str(), scratch(), v, nullptr, {.copy_strings = true}) && v->is_object();
}

// A file of n seeded blocks in dir.
static Str bench_file(const TempDir& dir, u32 n) {
  String md;
  bench::seeded_markdown(n, md);
  const Str path = dir.at("seed.md");
  return write_file(path, md.str()) ? path : Str();
}

// The seeded document: 10,000 blocks are 1,360,027 bytes, the same in every run. 200 blocks are
// 200 with the plugins and without them (a list, the code block and the quote are then paragraphs):
// block 1 a heading, block 100 a paragraph. write_seed puts them beside OUT.json, or fails when its
// folder is missing.
TEST(editor_app_bench_seed) {
  ArenaScope scope(scratch());
  String a, b;
  bench::seeded_markdown(bench::kBlocks, a);
  bench::seeded_markdown(bench::kBlocks, b);
  EXPECT_EQ(a.len(), 1360027);
  EXPECT(a.str() == b.str());
  bench::seeded_markdown(200, a);
  const editor_app::PluginSet sets[] = {editor_app::PluginSet::All, editor_app::PluginSet::None};
  for (const editor_app::PluginSet set : sets) {
    editor_app::App app;
    app.plugins = set;
    editor_app::install(&app, {(const u8*)a.str().ptr, a.len()});
    REQUIRE(app.first);
    const model::Node* doc = app.first->doc.get();
    EXPECT(!app.read_only.len());
    EXPECT_EQ(doc->child_count(), 200);
    EXPECT_EQ(doc->child(1)->type->name, "heading");
    EXPECT_EQ(doc->child(100)->type->name, "paragraph");
    EXPECT_EQ(bench::end_of_block(doc, 100), doc->content().offset_at(101) - 1);
    // A list ends in its last item's paragraph: 3 closing tokens before the next block.
    const bool lists = set == editor_app::PluginSet::All;
    EXPECT_EQ(doc->child(6)->type->name, lists ? Str("bullet_list") : Str("paragraph"));
    EXPECT_EQ(bench::end_of_block(doc, 6), doc->content().offset_at(7) - (lists ? 3 : 1));
  }
  TempDir dir("edseed");
  String path;
  REQUIRE(bench::write_seed(dir.at("type.json"), 200, path));
  EXPECT_EQ(path.str(), dir.at("editor-bench-200.md"));
  Array<u8> bytes;
  REQUIRE(file_read(path.str(), &bytes));
  EXPECT(Str((const char*)bytes.data, bytes.len) == a.str());
  EXPECT(!bench::write_seed(join(dir.at("missing"), "type.json"), 200, path));
}

// Reads a bench command line's options as editor.cpp does; file: an argument that is not one.
static bool bench_line(Slice<const char*> args, bench::Options& o, bool* file) {
  *file = false;
  for (usize i = 0; i < args.len; i++) {
    const bench::Arg a = bench::parse_option(args, i, o);
    if (a == bench::Arg::Bad) return false;
    if (a == bench::Arg::Other) *file = true;
  }
  return true;
}

// "--bench out.json --scenario type --blocks 500" is a type run on 500 seeded blocks. "--blocks 0",
// "--blocks 5x", "--blocks 1000001", "--scenario scroll", a second --bench and a missing value are
// wrong; --scenario or --blocks without --bench, --bench without --scenario and --blocks with a
// file are refused once the line is read.
TEST(editor_app_bench_options) {
  bool file = false;
  {
    const char* line[] = {"--bench", "out.json", "--scenario", "type", "--blocks", "500"};
    bench::Options o;
    REQUIRE(bench_line({line, IW_COUNT(line)}, o, &file));
    EXPECT_EQ(o.out.str(), "out.json");
    EXPECT(o.scenario == bench::Scenario::Type);
    EXPECT_EQ(o.blocks, 500);
    EXPECT(!file);
    EXPECT(!bench::check(o, file));
  }
  {
    const char* line[] = {"--bench", "out.json", "--scenario", "memory", "notes.md", "--blocks", "1000000"};
    bench::Options o;
    REQUIRE(bench_line({line, IW_COUNT(line)}, o, &file));
    EXPECT(o.scenario == bench::Scenario::Memory);
    EXPECT_EQ(o.blocks, 1000000);
    EXPECT(file);
    const char* why = bench::check(o, file);
    EXPECT(why && cstr(why) == cstr("--blocks seeds a document: leave out the file"));
  }
  const char* bad[][4] = {{"--blocks", "0"},
                          {"--blocks", "5x"},
                          {"--blocks", "1000001"},
                          {"--scenario", "scroll"},
                          {"--bench", "a.json", "--bench", "b.json"},
                          {"--scenario"}};
  const usize lens[] = {2, 2, 2, 2, 4, 1};
  for (usize i = 0; i < IW_COUNT(bad); i++) {
    bench::Options o;
    EXPECTF(!bench_line({bad[i], lens[i]}, o, &file), "%s %s", bad[i][0], lens[i] > 1 ? bad[i][1] : "");
  }
  struct Refused {
    const char* line[2];
    const char* why;
  };
  Refused refused[] = {{{"--blocks", "500"}, "--blocks needs --bench"},
                       {{"--scenario", "open"}, "--scenario needs --bench"},
                       {{"--bench", "out.json"}, "--bench needs --scenario type, open or memory"}};
  for (Refused& r : refused) {
    bench::Options o;
    REQUIRE(bench_line({r.line, 2}, o, &file));
    const char* why = bench::check(o, file);
    EXPECTF(why && cstr(why) == cstr(r.why), "%s %s: %s", r.line[0], r.line[1], why ? why : "accepted");
  }
  bench::Options none;
  EXPECT(!bench::check(none, true));
}

// The type scenario on 2,000 seeded blocks: the caret at the end of block 1,000, then 300 keys of
// one frame each (1 ms on the Screen's clock, so median, p90 and max are 1) and 300 transactions
// with no dirty compare; then undo back to the file's state, where the dirty check compares the
// documents once and the window is clean, with the file's text.
TEST(editor_app_bench_type) {
  ArenaScope scope(scratch());
  TempDir dir("edbench");
  const Str path = bench_file(dir, 2000);
  REQUIRE(path.len());
  Fixture f(path);
  REQUIRE_EQ(f.app.ed.state()->doc->child_count(), 2000);
  const String before = f.blocks();
  BenchHost h{f};
  bench::Run r;
  r.seeded = true;
  String o;
  EXPECT_EQ(bench::run(h, &f.app, r, o), 0);
  json::Value v;
  REQUIRE(bench_json(o, &v));
  const char* keys[] = {"scenario", "plugins", "gpu", "document", "type", "counters", "history", "undo_to_saved"};
  REQUIRE_EQ(v.object().len, IW_COUNT(keys));
  for (usize i = 0; i < IW_COUNT(keys); i++) EXPECT_EQ(v.object()[i].key, cstr(keys[i]));
  EXPECT_EQ(v.find("scenario").string_or({}), "type");
  EXPECT_EQ(v.find("plugins").string_or({}), "all");
  EXPECT_EQ(v.find("document").find("blocks").number_or(0), 2000);
  EXPECT_EQ(v.find("document").find("bytes").number_or(0), (f64)f.app.opened.bytes);
  EXPECT(v.find("document").find("seeded").bool_or(false));
  const json::Value& type = v.find("type");
  EXPECT_EQ(type.find("block").number_or(0), 1000);
  EXPECT_EQ(type.find("keys").number_or(0), 300);
  EXPECT_EQ(type.find("median_ms").number_or(0), 1);
  EXPECT_EQ(type.find("p90_ms").number_or(0), 1);
  EXPECT_EQ(type.find("max_ms").number_or(0), 1);
  EXPECT_EQ(v.find("counters").find("transactions").number_or(0), 300);
  EXPECT_EQ(v.find("counters").find("dirty_compares").number_or(-1), 0);
  EXPECT(v.find("history").find("items").number_or(0) >= 1);
  const json::Value& undo = v.find("undo_to_saved");
  EXPECT(undo.find("undos").number_or(0) >= 1);
  EXPECT_EQ(undo.find("compares").number_or(0), 1);
  EXPECT(undo.find("clean").bool_or(false));
  EXPECT_EQ(f.blocks().str(), before.str());
  EXPECT(!f.dirty());
}

// The open scenario splits main()'s times and the read's: the process started at 100 ms, main() at
// 130 ms, a 20 ms seed write, the read from 160 to 170 ms, its decode to 185 ms, the state at
// 190 ms and the first frame at 230 ms give 30, 10, 10, 15, 5 and 40 ms, and 110 ms from the
// process to the first frame (the seed write left out). A state made after the first frame is
// "read": that frame did not show the file.
TEST(editor_app_bench_open) {
  ArenaScope scope(scratch());
  TempDir dir("edbench");
  const Str path = bench_file(dir, 200);
  REQUIRE(path.len());
  Fixture f(path);
  const editor_app::OpenTimes& t = f.app.opened;
  EXPECT(t.read && t.read <= t.read_done && t.read_done <= t.decoded && t.decoded <= t.state);
  Array<u8> bytes;
  REQUIRE(file_read(path, &bytes));
  EXPECT_EQ(t.bytes, bytes.len);
  constexpr u64 ms = 1000000;
  f.app.opened = {.read = 160 * ms, .read_done = 170 * ms, .decoded = 185 * ms, .state = 190 * ms, .bytes = t.bytes};
  bench::Run r;
  r.scenario = bench::Scenario::Open;
  r.seeded = true;
  r.startup = {.process = 100 * ms, .main = 130 * ms, .seed = 20 * ms, .shown = 230 * ms};
  BenchHost h{f};
  String o;
  EXPECT_EQ(bench::run(h, &f.app, r, o), 0);
  json::Value v;
  REQUIRE(bench_json(o, &v));
  const json::Value& open = v.find("open_ms");
  EXPECT_EQ(open.find("process_to_main").number_or(0), 30);
  EXPECT_EQ(open.find("main_to_read").number_or(0), 10);
  EXPECT_EQ(open.find("read").number_or(0), 10);
  EXPECT_EQ(open.find("decode").number_or(0), 15);
  EXPECT_EQ(open.find("state").number_or(0), 5);
  EXPECT_EQ(open.find("first_frame").number_or(0), 40);
  EXPECT_EQ(open.find("process_to_first_frame").number_or(0), 110);
  EXPECT_EQ(v.find("seed_ms").number_or(0), 20);
  EXPECT(v.find("rows").number_or(0) > 0);
  EXPECT_EQ(v.find("document").find("blocks").number_or(0), 200);
  f.app.opened.state = 231 * ms;
  EXPECT_EQ(bench::run(h, &f.app, r, o), 1);
  REQUIRE(bench_json(o, &v));
  EXPECT_EQ(v.find("rejected").find("reason").string_or({}), "read");
}

// The memory scenario on an Untitled window: private bytes of 100 MiB empty, 120 MiB once 2,000
// seeded blocks are open and 121 MiB after the 300 keys are "memory_mb" 100, 120 and 121, and
// 10,485.8 bytes per block (20 MiB over 2,000 blocks).
TEST(editor_app_bench_memory) {
  ArenaScope scope(scratch());
  TempDir dir("edbench");
  const Str path = bench_file(dir, 2000);
  REQUIRE(path.len());
  Fixture f;
  BenchHost h{f};
  constexpr u64 mib = 1 << 20;
  const u64 readings[] = {100 * mib, 120 * mib, 121 * mib};
  for (const u64 m : readings) h.script.push(platform::MemoryUsage{.private_bytes = m});
  bench::Run r;
  r.scenario = bench::Scenario::Memory;
  r.seeded = true;
  r.path = path;
  String o;
  EXPECT_EQ(bench::run(h, &f.app, r, o), 0);
  EXPECT_EQ(h.reads, 3);
  json::Value v;
  REQUIRE(bench_json(o, &v));
  EXPECT_EQ(v.find("document").find("blocks").number_or(0), 2000);
  const json::Value& mb = v.find("memory_mb");
  EXPECT_EQ(mb.find("empty").number_or(0), 100);
  EXPECT_EQ(mb.find("open").number_or(0), 120);
  EXPECT_EQ(mb.find("typed").number_or(0), 121);
  EXPECT_EQ(v.find("bytes_per_block").number_or(0), 10485.8);
  EXPECT(v.find("history").find("items").number_or(0) >= 1);
  EXPECT_EQ(f.app.path.str(), path);
  EXPECT(f.dirty());
}

// A run that cannot measure what it reports says why and returns 1: a read-only file (invalid
// UTF-8) is "read-only"; keys that land in the find field are "missing-key" at the first one, with
// its sample; a GPU backend replaced during the run is "backend-changed", whatever else happened.
TEST(editor_app_bench_rejects) {
  ArenaScope scope(scratch());
  TempDir dir("edbench");
  json::Value v;
  String o;
  {
    const Str path = dir.at("bad.md");
    REQUIRE(write_file(path, "ok\n\n\xFF\n"));
    Fixture f(path);
    BenchHost h{f};
    EXPECT_EQ(bench::run(h, &f.app, bench::Run(), o), 1);
    REQUIRE(bench_json(o, &v));
    EXPECT_EQ(v.object()[v.object().len - 1].key, "rejected");
    EXPECT_EQ(v.find("rejected").find("reason").string_or({}), "read-only");
  }
  const Str path = bench_file(dir, 200);
  REQUIRE(path.len());
  Fixture f(path);
  f.s.key(Key::F, kMod);
  REQUIRE(find_field(f.s));
  BenchHost h{f};
  bench::Run r;
  EXPECT_EQ(bench::run(h, &f.app, r, o), 1);
  REQUIRE(bench_json(o, &v));
  const json::Value& missing = v.find("rejected");
  EXPECT_EQ(missing.find("reason").string_or({}), "missing-key");
  EXPECT_EQ(missing.find("count").number_or(0), 1);
  EXPECT_EQ(missing.find("median_ms").number_or(0), 1);
  h.backend_changed = true;
  EXPECT_EQ(bench::run(h, &f.app, r, o), 1);
  REQUIRE(bench_json(o, &v));
  EXPECT_EQ(v.find("rejected").find("reason").string_or({}), "backend-changed");
  EXPECT(!v.find("rejected").has("count"));
}

// ---------------------------------------------------------------------------------------------
// Command palette and Theme switcher (#396)

static Element* palette_dialog(Screen& s) { return s.query_by_test_id("editor-palette"); }
static Element* theme_dialog(Screen& s) { return s.query_by_test_id("editor-theme-dialog"); }

static void preview_theme(Screen& s, Element* dlg, const ui::ThemeRow* row) {
  s.type(s.within(dlg).get_by_role(Role::Combobox, "Search themes"), cstr(row->name));
  for (int i = 0; i < 16 && &s.rt.theme.row() != row; ++i) s.key(Key::Down);
  REQUIRE(&s.rt.theme.row() == row);
}

// Ctrl+Shift+P opens the command palette with File..Insert commands (and their shortcuts) plus
// "Change theme", runs commands after closing with focus returned to the document (or left on the
// bar/dialog the command opened), respects --plugins none and read-only documents, and leaves
// Ctrl+K as the link editor.
TEST(editor_app_command_palette) {
  {
    Fixture f;
    f.s.type(document_box(f.s), "hello");
    f.s.key(Key::A, kMod);
    f.s.key(Key::P, kMod | platform::ModShift);
    Element* pal = palette_dialog(f.s);
    REQUIRE(pal);
    Element* search = f.s.within(pal).query_by_role(Role::Combobox, "Search commands");
    REQUIRE(search);
    EXPECT(f.s.doc.focus == search);
    EXPECT(f.s.within(pal).query_by_text("Change theme"));
    // Bold carries its platform shortcut and runs after closing, returning focus to the document.
    f.s.type(search, "bold");
    EXPECT(f.s.within(pal).query_by_text(model::kMacKeys ? Str("Cmd+B") : Str("Ctrl+B")));
    f.s.key(Key::Enter);
    EXPECT(!palette_dialog(f.s));
    const model::MarkType* strong = f.app.ed.state()->schema()->mark_type("strong");
    REQUIRE(strong);
    EXPECT(f.app.ed.state()->doc->range_has_mark(1, 6, strong));
    EXPECT(f.s.doc.focus == document_box(f.s));
    // Picking Link... (with a caret inside the paragraph) leaves focus in the link field rather
    // than pulling it back to the document.
    f.s.key(Key::Right);
    f.s.key(Key::P, kMod | platform::ModShift);
    pal = palette_dialog(f.s);
    REQUIRE(pal);
    f.s.type(f.s.within(pal).get_by_role(Role::Combobox, "Search commands"), "link");
    f.s.key(Key::Enter);
    EXPECT(!palette_dialog(f.s));
    REQUIRE(link_field(f.s));
    EXPECT(f.s.doc.focus == link_field(f.s));
    f.s.key(Key::Escape);
    EXPECT(!link_field(f.s));
    EXPECT(f.s.doc.focus == document_box(f.s));
    // Escape on the palette closes it and returns focus to the document.
    f.s.key(Key::P, kMod | platform::ModShift);
    REQUIRE(palette_dialog(f.s));
    f.s.key(Key::Escape);
    EXPECT(!palette_dialog(f.s));
    EXPECT(f.s.doc.focus == document_box(f.s));
    // Ctrl+K still opens the link editor, not the command palette.
    f.s.key(Key::K, kMod);
    EXPECT(!palette_dialog(f.s));
    EXPECT(link_field(f.s) != nullptr);
    f.s.key(Key::Escape);
  }
  // --plugins none hides plugin commands (Bold, Table) and keeps core ones + Change theme.
  {
    editor_app::App app;
    app.plugins = editor_app::PluginSet::None;
    Screen s;
    mount(s, app);
    s.key(Key::P, kMod | platform::ModShift);
    Element* pal = palette_dialog(s);
    REQUIRE(pal);
    EXPECT(s.within(pal).query_by_text("Heading 1"));
    EXPECT(s.within(pal).query_by_text("Change theme"));
    EXPECT(!s.within(pal).query_by_text("Bold"));
    EXPECT(!s.within(pal).query_by_text("Table"));
  }
  // A read-only file disables editing commands in the palette while keeping Change theme and Save As...
  {
    ArenaScope scope(scratch());
    TempDir dir("edpalro");
    const Str path = dir.at("bad.md");
    REQUIRE(write_file(path, "Caf\xE9\n"));
    Fixture f(path);
    EXPECT(f.app.read_only.len() > 0);
    f.s.key(Key::P, kMod | platform::ModShift);
    Element* pal = palette_dialog(f.s);
    REQUIRE(pal);
    Element* bold = f.s.within(pal).get_by_role(Role::Option, "Bold", ui::testing::Match::Substring);
    Element* save_as = f.s.within(pal).get_by_role(Role::Option, "Save As...", ui::testing::Match::Substring);
    Element* theme = f.s.within(pal).get_by_role(Role::Option, "Change theme");
    REQUIRE(bold && save_as && theme);
    EXPECT(find_attr(bold, "aria-disabled") && find_attr(bold, "aria-disabled")->value == Str("true"));
    EXPECT(!find_attr(save_as, "aria-disabled") || find_attr(save_as, "aria-disabled")->value != Str("true"));
    EXPECT(!find_attr(theme, "aria-disabled") || find_attr(theme, "aria-disabled")->value != Str("true"));
  }
}

// All three entry points open the Theme dialog with focus in "Search themes", and Escape restores
// focus to the document: the title-bar Theme button (with its "Theme" tooltip), View > Theme...
// (present even with --plugins none and read-only documents), and the palette's "Change theme".
TEST(editor_app_theme_entry_points) {
  Fixture f;
  Element* btn = f.s.query_by_test_id("editor-theme-button");
  REQUIRE(btn);
  EXPECT(f.s.query_by_role(Role::Button, "Theme") == btn);
  // Hover shows the "Theme" tooltip; click closes it and opens the Theme dialog.
  f.s.hover(btn);
  Element* tip = f.s.query_by_role(Role::Tooltip);
  REQUIRE(tip);
  EXPECT(f.s.within(tip).query_by_text("Theme"));
  f.s.click(btn);
  EXPECT(!f.s.query_by_role(Role::Tooltip));
  Element* dlg = theme_dialog(f.s);
  REQUIRE(dlg);
  Element* search = f.s.within(dlg).query_by_role(Role::Combobox, "Search themes");
  REQUIRE(search);
  EXPECT(f.s.doc.focus == search);
  f.s.key(Key::Escape);
  EXPECT(!theme_dialog(f.s));
  EXPECT(f.s.doc.focus == document_box(f.s));

  // View > Theme... opens the Theme dialog and keeps focus in "Search themes" (menubar closing
  // must not steal focus back to the document).
  REQUIRE(trigger(f.s, "View"));
  f.s.click(trigger(f.s, "View"));
  Element* item = entry(f.s, "Theme...");
  REQUIRE(item);
  f.s.click(item);
  dlg = theme_dialog(f.s);
  REQUIRE(dlg);
  search = f.s.within(dlg).query_by_role(Role::Combobox, "Search themes");
  REQUIRE(search);
  EXPECT(f.s.doc.focus == search);
  f.s.key(Key::Escape);
  EXPECT(!theme_dialog(f.s));
  EXPECT(f.s.doc.focus == document_box(f.s));

  // Command palette -> "Change theme" opens the Theme dialog with focus in "Search themes".
  f.s.key(Key::P, kMod | platform::ModShift);
  Element* pal = palette_dialog(f.s);
  REQUIRE(pal);
  f.s.type(f.s.within(pal).get_by_role(Role::Combobox, "Search commands"), "theme");
  f.s.key(Key::Enter);
  EXPECT(!palette_dialog(f.s));
  dlg = theme_dialog(f.s);
  REQUIRE(dlg);
  search = f.s.within(dlg).query_by_role(Role::Combobox, "Search themes");
  REQUIRE(search);
  EXPECT(f.s.doc.focus == search);
  f.s.key(Key::Escape);
  EXPECT(!theme_dialog(f.s));
  EXPECT(f.s.doc.focus == document_box(f.s));

  // View > Theme... is available with --plugins none too.
  editor_app::App minimal;
  minimal.plugins = editor_app::PluginSet::None;
  Screen s;
  mount(s, minimal);
  REQUIRE(trigger(s, "View"));
  s.click(trigger(s, "View"));
  REQUIRE(entry(s, "Theme..."));
}

// Moving through ThemePicker previews without saving; Escape puts the committed theme back;
// Enter commits, applies the new palette to the document window, increments saves once and closes;
// mode pills apply and save immediately while keeping the dialog open; request_close on a dirty
// document dismisses the Theme dialog (restoring any preview) before opening the close prompt.
TEST(editor_app_theme_preview_escape_and_commit) {
  Fixture f;
  f.s.rt.theme.set_mode(ui::ThemeMode::Light);
  f.app.settings.mode = ui::ThemeMode::Light;
  const ui::ThemeRow* inkwell = ui::theme_find("inkwell");
  const ui::ThemeRow* blue = ui::theme_find("blue");
  REQUIRE(inkwell && blue);
  EXPECT(&f.s.rt.theme.row() == inkwell);
  EXPECT_EQ(f.app.settings_saves, 0u);

  f.s.click(f.s.get_by_test_id("editor-theme-button"));
  REQUIRE(theme_dialog(f.s));
  f.s.key(Key::Down);
  EXPECT(&f.s.rt.theme.row() != inkwell);
  EXPECT(f.app.settings.theme == inkwell);
  EXPECT_EQ(f.app.settings_saves, 0u);
  f.s.key(Key::Escape);
  EXPECT(!theme_dialog(f.s));
  EXPECT(&f.s.rt.theme.row() == inkwell);
  EXPECT_EQ(f.app.settings_saves, 0u);
  EXPECT(f.s.doc.focus == document_box(f.s));

  // Commit "blue" with Enter.
  f.s.click(f.s.get_by_test_id("editor-theme-button"));
  Element* dlg = theme_dialog(f.s);
  REQUIRE(dlg);
  preview_theme(f.s, dlg, blue);
  EXPECT(f.app.settings.theme == inkwell);
  EXPECT_EQ(f.app.settings_saves, 0u);
  f.s.key(Key::Enter);
  EXPECT(!theme_dialog(f.s));
  EXPECT(&f.s.rt.theme.row() == blue);
  EXPECT(f.app.settings.theme == blue);
  EXPECT_EQ(f.app.settings_saves, 1u);
  EXPECT(f.s.doc.focus == document_box(f.s));
  EXPECT(computed_style(f.s.get_by_test_id("editor-app"))->background == rgb(ui::theme_palette(blue->light)[0]));

  // Mode toggle saves immediately and keeps the dialog open.
  f.s.click(f.s.get_by_test_id("editor-theme-button"));
  dlg = theme_dialog(f.s);
  REQUIRE(dlg);
  f.s.click(f.s.within(dlg).get_by_role(Role::Radio, "Dark"));
  EXPECT(theme_dialog(f.s) != nullptr);
  EXPECT(f.s.rt.theme.mode() == ui::ThemeMode::Dark);
  EXPECT(f.app.settings.mode == ui::ThemeMode::Dark);
  EXPECT_EQ(f.app.settings_saves, 2u);
  EXPECT(computed_style(f.s.get_by_test_id("editor-app"))->background == rgb(ui::theme_palette(blue->dark)[0]));
  f.s.key(Key::Escape);
  EXPECT(!theme_dialog(f.s));

  // Closing a dirty document while previewing dismisses ThemeDialog (restoring blue) and asks to save.
  f.s.type(document_box(f.s), "unsaved");
  REQUIRE(f.dirty());
  f.s.click(f.s.get_by_test_id("editor-theme-button"));
  REQUIRE(theme_dialog(f.s));
  f.s.key(Key::Down);
  EXPECT(&f.s.rt.theme.row() != blue);
  EXPECT(!editor_app::request_close(&f.app));
  f.s.act();
  EXPECT(!theme_dialog(f.s));
  EXPECT(&f.s.rt.theme.row() == blue);
  EXPECT(f.s.query_by_role(Role::AlertDialog) != nullptr);
}

// Switching to a dark-only or light-only theme resolves to its sole palette while preserving the
// user's saved ThemeMode across switching back to a dual-mode theme.
TEST(editor_app_theme_single_mode_preserves_saved_mode) {
  const ui::ThemeRow* dark_only = nullptr;
  const ui::ThemeRow* light_only = nullptr;
  for (const ui::ThemeRow& r : ui::themes()) {
    if (!dark_only && r.light == ui::kNoPalette && r.dark != ui::kNoPalette) dark_only = &r;
    if (!light_only && r.dark == ui::kNoPalette && r.light != ui::kNoPalette) light_only = &r;
  }
  const ui::ThemeRow* blue = ui::theme_find("blue");
  REQUIRE(dark_only && light_only && blue);

  Fixture f;
  f.s.rt.theme.set_mode(ui::ThemeMode::Light);
  f.app.settings.mode = ui::ThemeMode::Light;

  auto pick_theme = [&](const ui::ThemeRow* row) {
    f.s.click(f.s.get_by_test_id("editor-theme-button"));
    Element* dlg = theme_dialog(f.s);
    REQUIRE(dlg);
    preview_theme(f.s, dlg, row);
    f.s.key(Key::Enter);
    EXPECT(!theme_dialog(f.s));
    EXPECT(&f.s.rt.theme.row() == row);
    EXPECT(f.app.settings.theme == row);
  };

  // Saved Light + dark-only theme -> renders dark, keeps saved Light; back to Blue -> Light.
  pick_theme(dark_only);
  EXPECT(f.s.rt.theme.dark(*dark_only));
  EXPECT(f.s.rt.theme.mode() == ui::ThemeMode::Light);
  EXPECT(f.app.settings.mode == ui::ThemeMode::Light);
  pick_theme(blue);
  EXPECT(!f.s.rt.theme.dark(*blue));
  EXPECT(f.app.settings.mode == ui::ThemeMode::Light);

  // Saved Dark + light-only theme -> renders light, keeps saved Dark; back to Blue -> Dark.
  f.s.click(f.s.get_by_test_id("editor-theme-button"));
  f.s.click(f.s.within(theme_dialog(f.s)).get_by_role(Role::Radio, "Dark"));
  f.s.key(Key::Escape);
  EXPECT(f.app.settings.mode == ui::ThemeMode::Dark);
  pick_theme(light_only);
  EXPECT(!f.s.rt.theme.dark(*light_only));
  EXPECT(f.s.rt.theme.mode() == ui::ThemeMode::Dark);
  EXPECT(f.app.settings.mode == ui::ThemeMode::Dark);
  pick_theme(blue);
  EXPECT(f.s.rt.theme.dark(*blue));
  EXPECT(f.app.settings.mode == ui::ThemeMode::Dark);
}

// Async settings persistence writes <dir>/inkwell-editor/settings.txt (creating the missing folder),
// reloads across a restart, coalesces rapid saves, falls back to Inkwell on unknown theme ids,
// leaves untouched files alone on unchanged runs, and computes first-frame window_background.
TEST(editor_app_theme_settings_persistence_and_window_bg) {
  ArenaScope scope(scratch());
  TempDir dir("edsettings");
  const Str folder = dir.at("inkwell-editor");
  const Str sp = fs::path_join(scratch(), folder, "settings.txt");
  const ui::ThemeRow* inkwell = ui::theme_find("inkwell");
  const ui::ThemeRow* blue = ui::theme_find("blue");
  const ui::ThemeRow* rose = ui::theme_find("rose");
  REQUIRE(inkwell && blue && rose);

  // Missing file loads defaults without writing anything.
  editor_app::Settings loaded;
  EXPECT(!editor_app::settings_load(sp, &loaded));
  EXPECT(loaded.theme == inkwell && loaded.mode == ui::ThemeMode::System);

  {
    Fixture f;
    f.app.settings_path.append(sp);
    f.app.settings_written = editor_app::settings_text(f.app.settings);
    // Unchanged settings_persist writes nothing (models a --theme/--mode override run).
    editor_app::settings_persist(&f.app);
    EXPECT(!f.app.settings_saving);
    EXPECT(!exists(sp));

    // Pick Blue and Dark through the Theme dialog -> creates folder and writes settings.txt.
    f.s.click(f.s.get_by_test_id("editor-theme-button"));
    Element* dlg = theme_dialog(f.s);
    REQUIRE(dlg);
    f.s.click(f.s.within(dlg).get_by_role(Role::Radio, "Dark"));
    preview_theme(f.s, dlg, blue);
    f.s.key(Key::Enter);
    REQUIRE(f.until([&] { return !f.app.settings_saving && fs::idle(); }));

    editor_app::Settings reloaded;
    REQUIRE(editor_app::settings_load(sp, &reloaded));
    EXPECT(reloaded.theme == blue);
    EXPECT(reloaded.mode == ui::ThemeMode::Dark);

    // First-frame window background matches the active resolved palette's background token
    // (including dark-only themes such as Graphite Lime: #191A1B even under saved Light mode).
    Screen s2;
    s2.rt.theme.set_row(*reloaded.theme);
    s2.rt.theme.set_mode(reloaded.mode);
    EXPECT(editor_app::window_background(s2.rt.theme) == rgb(ui::theme_palette(blue->dark)[0]));
    s2.rt.theme.set_mode(ui::ThemeMode::Light);
    EXPECT(editor_app::window_background(s2.rt.theme) == rgb(ui::theme_palette(blue->light)[0]));
    const ui::ThemeRow* lime = ui::theme_find("graphite-lime");
    REQUIRE(lime);
    s2.rt.theme.set_row(*lime);
    EXPECT(editor_app::window_background(s2.rt.theme) == rgb(0x191A1Bu));

    // Rapid back-to-back changes coalesce so the final state wins on disk.
    f.app.settings.theme = inkwell;
    editor_app::settings_persist(&f.app);
    f.app.settings.theme = rose;
    f.app.settings.mode = ui::ThemeMode::Light;
    editor_app::settings_persist(&f.app);
    REQUIRE(f.until([&] { return !f.app.settings_saving && fs::idle(); }));
    REQUIRE(editor_app::settings_load(sp, &reloaded));
    EXPECT(reloaded.theme == rose);
    EXPECT(reloaded.mode == ui::ThemeMode::Light);
  }

  // Unknown theme id falls back to Inkwell while preserving a valid mode; bad mode falls back to System.
  REQUIRE(write_file(sp, "theme=bleu\nmode=light\n"));
  REQUIRE(editor_app::settings_load(sp, &loaded));
  EXPECT(loaded.theme == inkwell);
  EXPECT(loaded.mode == ui::ThemeMode::Light);

  REQUIRE(write_file(sp, "theme=blue\nmode=midnight\n"));
  REQUIRE(editor_app::settings_load(sp, &loaded));
  EXPECT(loaded.theme == blue);
  EXPECT(loaded.mode == ui::ThemeMode::System);
}

// --theme ID and --mode light|dark|system validate ids and modes with hints for mistakes.
TEST(editor_app_theme_cli_flags) {
  const ui::ThemeRow* blue = ui::theme_find("blue");
  REQUIRE(blue);
  {
    const char* argv[] = {"--theme", "blue", "--mode", "dark"};
    const ui::ThemeRow* theme = nullptr;
    ui::ThemeMode mode = ui::ThemeMode::System;
    bool mode_set = false;
    String err;
    usize i = 0;
    EXPECT(editor_app::parse_theme_flag({argv, IW_COUNT(argv)}, i, theme, mode, mode_set, err) == editor_app::ThemeFlag::Ok);
    EXPECT(i == 1 && theme == blue && !err.len());
    ++i;
    EXPECT(editor_app::parse_theme_flag({argv, IW_COUNT(argv)}, i, theme, mode, mode_set, err) == editor_app::ThemeFlag::Ok);
    EXPECT(i == 3 && mode == ui::ThemeMode::Dark && mode_set && !err.len());
  }
  {
    const char* argv[] = {"--theme", "dark"};
    const ui::ThemeRow* theme = nullptr;
    ui::ThemeMode mode = ui::ThemeMode::System;
    bool mode_set = false;
    String err;
    usize i = 0;
    EXPECT(editor_app::parse_theme_flag({argv, IW_COUNT(argv)}, i, theme, mode, mode_set, err) == editor_app::ThemeFlag::Bad);
    EXPECT(find(err.str(), "the mode is --mode dark") >= 0);
  }
  {
    const char* argv[] = {"--theme", "bleu"};
    const ui::ThemeRow* theme = nullptr;
    ui::ThemeMode mode = ui::ThemeMode::System;
    bool mode_set = false;
    String err;
    usize i = 0;
    EXPECT(editor_app::parse_theme_flag({argv, IW_COUNT(argv)}, i, theme, mode, mode_set, err) == editor_app::ThemeFlag::Bad);
    EXPECT(find(err.str(), "unknown theme") >= 0);
  }
  {
    const char* argv[] = {"--mode", "midnight"};
    const ui::ThemeRow* theme = nullptr;
    ui::ThemeMode mode = ui::ThemeMode::System;
    bool mode_set = false;
    String err;
    usize i = 0;
    EXPECT(editor_app::parse_theme_flag({argv, IW_COUNT(argv)}, i, theme, mode, mode_set, err) == editor_app::ThemeFlag::Bad);
    EXPECT(find(err.str(), "unknown mode") >= 0);
  }
  {
    const char* argv[] = {"--theme"};
    const ui::ThemeRow* theme = nullptr;
    ui::ThemeMode mode = ui::ThemeMode::System;
    bool mode_set = false;
    String err;
    usize i = 0;
    EXPECT(editor_app::parse_theme_flag({argv, IW_COUNT(argv)}, i, theme, mode, mode_set, err) == editor_app::ThemeFlag::Bad);
    EXPECT(err.len() > 0);
  }
}

// Helper: count temp files left beside settings.txt (".new" from atomic replace or ".iw-" from fs::save_file).
static u32 settings_temp_files(Str dir) {
  DirList d(dir, false);
  u32 n = 0;
  for (const fs::Entry& e : d.all)
    if (ends_with(e.name(), ".new") || starts_with(e.name(), ".iw-")) ++n;
  return n;
}

// settings_flush_now creates missing nested parent folders and writes atomically without leaving
// temp files behind, including cleaning up its temp file when atomic replace fails.
TEST(editor_app_theme_settings_flush_now_nested_and_atomic) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("edflush");
  const ui::ThemeRow* blue = ui::theme_find("blue");
  REQUIRE(blue);

  // Missing deeply nested parent folders: settings_flush_now creates them and leaves no temp file.
  const Str folder = fs::path_join(scratch(), fs::path_join(scratch(), dir.at("missing"), "nested"), "inkwell-editor");
  const Str sp = fs::path_join(scratch(), folder, "settings.txt");
  {
    editor_app::App app;
    app.settings_path.append(sp);
    app.settings_written = editor_app::settings_text(app.settings);
    app.settings.theme = blue;
    app.settings.mode = ui::ThemeMode::Dark;
    EXPECT(editor_app::settings_flush_now(&app));

    editor_app::Settings loaded;
    REQUIRE(editor_app::settings_load(sp, &loaded));
    EXPECT(loaded.theme == blue);
    EXPECT(loaded.mode == ui::ThemeMode::Dark);
    EXPECT(app.settings_written.str() == editor_app::settings_text(app.settings).str());
    EXPECT_EQ(settings_temp_files(folder), 0u);
  }

  // Replace failure (target path is an existing directory): settings_written stays unchanged and no
  // temp file is left behind.
  const Str blocked = dir.at("blocked");
  const Str blocked_target = fs::path_join(scratch(), blocked, "settings.txt");
  REQUIRE(make_dir(blocked));
  REQUIRE(make_dir(blocked_target));
  {
    editor_app::App app;
    app.settings_path.append(blocked_target);
    const String initial = editor_app::settings_text(app.settings);
    app.settings_written = initial.clone();
    app.settings.theme = blue;
    app.settings.mode = ui::ThemeMode::Dark;
    EXPECT(!editor_app::settings_flush_now(&app));
    EXPECT(app.settings_written.str() == initial.str());
    EXPECT_EQ(settings_temp_files(blocked), 0u);
  }
}

// settings_flush_now serializes against an in-flight async settings save so newer settings win on
// disk even when exit / EndSession flushes without pumping the event loop.
TEST(editor_app_theme_settings_flush_serializes_in_flight) {
  ArenaScope scope(scratch());
  TempDir dir("edflushrace");
  const Str folder = dir.at("inkwell-editor");
  const Str sp = fs::path_join(scratch(), folder, "settings.txt");
  const ui::ThemeRow* blue = ui::theme_find("blue");
  const ui::ThemeRow* rose = ui::theme_find("rose");
  REQUIRE(blue && rose);
  REQUIRE(make_dir(folder));
  REQUIRE(write_file(sp, "theme=inkwell\nmode=system\n"));

  Fixture f;
  f.app.settings_path.append(sp);
  f.app.settings_written = editor_app::settings_text(f.app.settings);
  int entered = 0, hold = 1;
  f.app.settings_before_write = [&] {
    __atomic_store_n(&entered, 1, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&hold, __ATOMIC_SEQ_CST)) yield();
  };
  f.app.settings.theme = blue;
  f.app.settings.mode = ui::ThemeMode::Dark;
  editor_app::settings_persist(&f.app);
  REQUIRE(wait_for([&] { return __atomic_load_n(&entered, __ATOMIC_SEQ_CST) != 0; }));
  f.app.settings.theme = rose;
  f.app.settings.mode = ui::ThemeMode::Light;
  editor_app::settings_persist(&f.app);
  Thread* releaser = thread_start(
      [&] {
        perf::sleep_ms(15);
        __atomic_store_n(&hold, 0, __ATOMIC_SEQ_CST);
      },
      "ed-flush-rel");
  EXPECT(editor_app::settings_flush_now(&f.app));
  EXPECT(!f.app.settings_saving);
  editor_app::stop(&f.app);
  thread_join(releaser);
  // Drain the already-posted settings_save_done so we verify it frees the job without clobbering
  // settings_written or settings.txt.
  platform::pump();
  REQUIRE(f.until([&] { return !f.app.settings_saving && fs::idle(); }));

  editor_app::Settings loaded;
  REQUIRE(editor_app::settings_load(sp, &loaded));
  EXPECT(loaded.theme == rose);
  EXPECT(loaded.mode == ui::ThemeMode::Light);
  EXPECT(f.app.settings_written.str() == editor_app::settings_text(f.app.settings).str());
  EXPECT_EQ(settings_temp_files(folder), 0u);

  // Also verify A -> B (in flight) -> A queues the follow-up write back to A instead of skipping it.
  {
    Fixture f2;
    f2.app.settings.theme = rose;
    f2.app.settings.mode = ui::ThemeMode::Light;
    f2.app.settings_path.append(sp);
    f2.app.settings_written = editor_app::settings_text(f2.app.settings);
    int entered2 = 0, hold2 = 1;
    f2.app.settings_before_write = [&] {
      __atomic_store_n(&entered2, 1, __ATOMIC_SEQ_CST);
      while (__atomic_load_n(&hold2, __ATOMIC_SEQ_CST)) yield();
    };
    f2.app.settings.theme = blue;
    editor_app::settings_persist(&f2.app);
    REQUIRE(wait_for([&] { return __atomic_load_n(&entered2, __ATOMIC_SEQ_CST) != 0; }));
    f2.app.settings.theme = rose;
    editor_app::settings_persist(&f2.app);
    __atomic_store_n(&hold2, 0, __ATOMIC_SEQ_CST);
    REQUIRE(f2.until([&] { return !f2.app.settings_saving && fs::idle(); }));
    REQUIRE(editor_app::settings_load(sp, &loaded));
    EXPECT(loaded.theme == rose);
    EXPECT(loaded.mode == ui::ThemeMode::Light);
  }
}

// settings_persist creates deeply nested missing parent folders and recreates the settings folder
// if it is deleted externally between two saves.
TEST(editor_app_theme_settings_nested_dir_and_external_delete) {
  ArenaScope scope(scratch());
  TempDir dir("edsetnest");
  const Str sub = fs::path_join(scratch(), dir.at("xdg"), "sub");
  const Str folder = fs::path_join(scratch(), sub, "inkwell-editor");
  const Str sp = fs::path_join(scratch(), folder, "settings.txt");
  const ui::ThemeRow* blue = ui::theme_find("blue");
  const ui::ThemeRow* rose = ui::theme_find("rose");
  REQUIRE(blue && rose);

  Fixture f;
  f.app.settings_path.append(sp);
  f.app.settings_written = editor_app::settings_text(f.app.settings);

  // First save creates 3 missing ancestor folders.
  f.app.settings.theme = blue;
  f.app.settings.mode = ui::ThemeMode::Dark;
  editor_app::settings_persist(&f.app);
  REQUIRE(f.until([&] { return !f.app.settings_saving && fs::idle(); }));
  editor_app::Settings loaded;
  REQUIRE(editor_app::settings_load(sp, &loaded));
  EXPECT(loaded.theme == blue);
  EXPECT(loaded.mode == ui::ThemeMode::Dark);
  EXPECT_EQ(settings_temp_files(folder), 0u);

  // Externally deleting the settings folder between saves does not break subsequent saves.
  remove_tree(sub);
  REQUIRE(!exists(folder));
  REQUIRE(!exists(sp));

  f.app.settings.theme = rose;
  f.app.settings.mode = ui::ThemeMode::Light;
  editor_app::settings_persist(&f.app);
  REQUIRE(f.until([&] { return !f.app.settings_saving && fs::idle(); }));
  REQUIRE(editor_app::settings_load(sp, &loaded));
  EXPECT(loaded.theme == rose);
  EXPECT(loaded.mode == ui::ThemeMode::Light);
  EXPECT_EQ(settings_temp_files(folder), 0u);
}

// A clean file that auto-reloads as read-only while the command palette is open cannot be mutated
// by picking an editing command or calling run_entry, while non-editing commands still run.
TEST(editor_app_palette_refuses_edits_after_read_only_reload) {
  ArenaScope scope(scratch());
  TempDir dir("edpalroreload");
  const Str path = dir.at("notes.md");
  REQUIRE(write_file(path, "hello\n"));
  Fixture f(path);
  REQUIRE(!f.app.read_only.len());

  // Open the palette while the file is still editable so Divider is rendered enabled.
  f.s.key(Key::A, kMod);
  f.s.key(Key::P, kMod | platform::ModShift);
  Element* pal = palette_dialog(f.s);
  REQUIRE(pal);
  Element* divider = f.s.within(pal).get_by_role(Role::Option, "Divider", ui::testing::Match::Substring);
  REQUIRE(divider);

  // Externally overwrite with invalid UTF-8 and reload: document becomes read-only while palette is open.
  REQUIRE(write_file(path, "Caf\xE9\n"));
  editor_app::check(&f.app);
  REQUIRE(f.until([&] { return !f.app.checking; }));
  REQUIRE(f.app.read_only.len() > 0);
  const String before = f.blocks();
  const i32 children_before = f.app.ed.state()->doc->child_count();

  // Picking Divider from the stale open palette must not mutate the read-only document.
  f.s.click(divider);
  EXPECT(!palette_dialog(f.s));
  EXPECT(!f.dirty());
  EXPECT_EQ(f.app.ed.state()->doc->child_count(), children_before);
  EXPECT_EQ(f.blocks().str(), before.str());

  // Direct run_entry enforces editable() too, while keeping Select all allowed.
  EXPECT(!editor_app::run_entry(&f.app, editor_app::kFormatMenu[0]));  // Bold
  EXPECT(editor_app::run_entry(&f.app, editor_app::kEditMenu[2]));     // Select all
  EXPECT(!f.dirty());
}

// A queued palette_run is dropped if a modal or unsaved-changes close prompt opens before
// PaletteArea's effect runs.
TEST(editor_app_palette_drops_queued_run_on_modal_or_close) {
  Fixture f;
  f.insert(1, "hello");
  REQUIRE(f.dirty());
  const i32 children_before = f.app.ed.state()->doc->child_count();

  // Queue Divider from the palette, then request_close (opening the unsaved-changes dialog) before act().
  f.s.key(Key::P, kMod | platform::ModShift);
  REQUIRE(palette_dialog(f.s));
  f.app.palette_run = true;
  f.app.palette_picked = &editor_app::kInsertMenu[1];  // Divider
  editor_app::close_palette(&f.app);
  EXPECT(!editor_app::request_close(&f.app));
  f.s.act();

  EXPECT(f.app.ask == editor_app::Then::Close);
  EXPECT(!f.app.palette_run && !f.app.palette_picked);
  EXPECT_EQ(f.app.ed.state()->doc->child_count(), children_before);
  EXPECT_EQ(f.blocks().str(), "hello");

  // Dismiss close prompt, then verify queued Change theme is also dropped when a modal opens.
  editor_app::ask_cancel(&f.app);
  f.s.act();
  f.s.key(Key::P, kMod | platform::ModShift);
  REQUIRE(palette_dialog(f.s));
  f.app.palette_run = true;
  f.app.palette_picked = nullptr;  // Change theme
  editor_app::close_palette(&f.app);
  EXPECT(!editor_app::request_close(&f.app));
  f.s.act();

  EXPECT(f.app.ask == editor_app::Then::Close);
  EXPECT(!f.app.palette_run);
  EXPECT(!f.app.theme_open);
}

// Opening the command palette or Theme dialog over an open LinkBar closes LinkBar so pressing
// Escape returns focus cleanly to the document instead of leaving focus null or LinkBar open.
TEST(editor_app_modals_close_link_bar_and_restore_focus) {
  Fixture f;
  f.insert(1, "hello");
  f.s.click(document_box(f.s));

  // Case 1: LinkBar -> Ctrl+Shift+P (command palette) -> Escape.
  f.s.key(Key::K, kMod);
  REQUIRE(f.s.query_by_test_id("editor-link") != nullptr);
  f.s.key(Key::P, kMod | platform::ModShift);
  REQUIRE(palette_dialog(f.s) != nullptr);
  EXPECT(f.s.query_by_test_id("editor-link") == nullptr);
  f.s.key(Key::Escape);
  EXPECT(palette_dialog(f.s) == nullptr);
  EXPECT(f.s.query_by_test_id("editor-link") == nullptr);
  EXPECT(f.s.doc.focus == document_box(f.s));

  // Case 2: LinkBar -> Theme button (Theme dialog) -> Escape.
  f.s.key(Key::K, kMod);
  REQUIRE(f.s.query_by_test_id("editor-link") != nullptr);
  f.s.click(f.s.get_by_test_id("editor-theme-button"));
  REQUIRE(theme_dialog(f.s) != nullptr);
  EXPECT(f.s.query_by_test_id("editor-link") == nullptr);
  f.s.key(Key::Escape);
  EXPECT(theme_dialog(f.s) == nullptr);
  EXPECT(f.s.query_by_test_id("editor-link") == nullptr);
  EXPECT(f.s.doc.focus == document_box(f.s));
}
}  // namespace iw::test_editor_app
