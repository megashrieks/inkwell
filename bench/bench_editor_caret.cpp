// bench_editor_caret: caret and selection moves in the native editor (src/editor) over 2,000
// paragraphs of one line, the view 640 x 480 px (40 rows mounted): the caret one character right in
// "Paragraph 2", then a line up into "Paragraph 1", and Shift+Right extending a selection in
// "Paragraph 2". Each key goes through the runtime's input (the platform's path to the focused
// view), then the frames that bring the screen up to date; headless (the UI's CPU work only). The
// counters are the editor tests' (tests/editor/test_editor_view.cpp): the view's (placer runs and
// EditorStats: rows, blocks and marks rendered, mark translations, lines read, allocations) and the
// frames' (components rendered, layout runs, damage px, allocations). Warm, the view and the frames
// allocate nothing (checked in --smoke runs too); the model allocates each key's new state.
#include "harness.h"
#include "editor/editor_view.h"
#include "model/history.h"
#include "model/plugins/basics.h"
#include "ui/testing.h"

namespace iw::editor::bench_caret {

using namespace iw::bench;

// "Paragraph 1" to "Paragraph 2000" with the notes plugins.
model::StateRef rows_2000() {
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::marks_plugin(), model::mention_plugin(),
                                model::markdown_shortcuts_plugin()};
  const Slice<const model::PluginRef> list = {plugins, IW_COUNT(plugins)};
  const model::StateRef base = model::state_create({.plugins = list});
  const model::Schema* schema = base->schema();
  const model::NodeType* paragraph = schema->node_type("paragraph");
  Array<model::NodeRef> blocks;
  String text;
  for (u32 i = 1; i <= 2000; ++i) {
    text.clear();
    text.appendf("Paragraph %u", i);
    blocks.push(paragraph->create_with(nullptr, model::text_node(schema, text.str()).get()));
  }
  Array<const model::Node*> nodes;
  for (const model::NodeRef& b : blocks) nodes.push(b.get());
  const model::NodeRef doc = schema->top_node_type->create_checked(nullptr, model::Fragment::from_array(nodes.slice()));
  return model::state_create({.schema = schema, .doc = doc.get(), .plugins = list});
}

EditorHandle g_editor;

// The caret blinks in phases of 500 ms that stop after 5,250 ms, the same on every OS (the
// platform's defaults differ); the fake clock stands still, so no blink runs during a case.
ui::Node* page() {
  g_editor = use_editor(rows_2000);
  return editor_view(g_editor, {.classes = "h-[480px] w-[640px]", .caret_blink_ms = 500, .caret_blink_stop_ms = 5250});
}

// The UI work of the frames after the keys, summed over them (the tests' FrameWork).
struct FrameWork {
  u64 frames = 0, components = 0, layout_runs = 0, damage_px = 0, allocs = 0;
};

// The page mounted on a screen, the view focused.
struct EditorPage {
  ui::testing::Screen screen;
  ui::Element* box = nullptr;
  i32 p2 = 0;  // where "Paragraph 2" starts
  bool selected = false;
  EditorStats was;
  u64 placer_runs = 0;
  FrameWork work;
  u64 ui_allocs = 0;  // the view's and the frames' allocations over the timed keys

  EditorPage() {
    screen.mount(page);
    box = screen.get_by_role(ui::Role::Textbox, "Editor");
    screen.focus(box);
    p2 = g_editor.state()->doc->content().offset_at(1) + 1;
  }

  const detail::EditorCore* core() const { return g_editor.core.ptr(); }
  const model::Selection& selection() const { return g_editor.state()->selection; }

  // Selects from anchor to head through a transaction, then runs the frames: where a move starts.
  void select(i32 anchor, i32 head) {
    model::Transaction tr = g_editor.state()->tr();
    tr.set_selection(model::text_selection(g_editor.state()->doc.get(), anchor, head));
    selected = g_editor.dispatch(tr);
    screen.act();
    was = g_editor.stats();
    placer_runs = core()->placer_runs;
    work = {};
  }

  // A key pressed and released on the window, each followed by the frames it asks for.
  void key(platform::Key k, u8 mods = 0) {
    send({.kind = platform::EventKind::KeyDown, .mods = mods, .key = k});
    send({.kind = platform::EventKind::KeyUp, .mods = mods, .key = k});
  }
  void send(platform::Event e) {
    e.time = screen.clock;
    (void)screen.rt.input(e);
    for (u32 i = 0; i < 16 && screen.rt.pending(); ++i) {
      screen.rt.frame(screen.canvas);
      const ui::FrameStats& st = screen.rt.stats;
      ++work.frames;
      work.components += st.render.rendered;
      work.layout_runs += st.layout.runs;
      work.damage_px += st.paint.damage_px;
      work.allocs += st.allocs;
    }
  }

  // The keys' work since select().
  void count(Bench& b) {
    const EditorStats now = g_editor.stats();
    ui_allocs += now.view_allocs - was.view_allocs + work.allocs;
    b.count("placer_runs", (f64)(core()->placer_runs - placer_runs));
    b.count("rows_rendered", (f64)(now.rows_rendered - was.rows_rendered));
    b.count("blocks_rendered", (f64)(now.blocks_rendered - was.blocks_rendered));
    b.count("mark_renders", (f64)(now.mark_renders - was.mark_renders));
    b.count("mark_translates", (f64)(now.mark_translates - was.mark_translates));
    b.count("caret_placements", (f64)(now.caret_placements - was.caret_placements));
    b.count("line_scans", (f64)(now.line_scans - was.line_scans));
    b.count("view_allocs", (f64)(now.view_allocs - was.view_allocs));
    b.count("model_allocs", (f64)(now.model_allocs - was.model_allocs));
    b.count("frames", (f64)work.frames);
    b.count("components", (f64)work.components);
    b.count("layout_runs", (f64)work.layout_runs);
    b.count("damage_px", (f64)work.damage_px);
    b.count("frame_allocs", (f64)work.allocs);
  }

  // After the run: the document's size, the rows mounted and the allocation check.
  void finish(Bench& b) const {
    b.metric("blocks", (f64)g_editor.state()->doc->child_count());
    b.metric("rows_mounted", (f64)core()->row_slots.len);
    if (ui_allocs) b.fail("a warm move should not allocate in the view or the frames");
  }
};

}  // namespace iw::editor::bench_caret

using namespace iw;
using namespace iw::bench;
using namespace iw::editor::bench_caret;

// The caret one character right in "Paragraph 2" (its two elements translate, no row renders), then
// a line up into "Paragraph 1" at the same x: the two rows render, one dropping its caret and one
// drawing it. Warm: a paragraph's first repaint builds its text's positioned glyph cache.
BENCH(editor_caret_right_up_2000) {
  EditorPage* s = heap_new<EditorPage>();
  const i32 p2 = s->p2;
  auto reset = [&] { s->select(p2 + 4, p2 + 4); };  // "Para|graph 2"
  auto move = [&] {
    s->key(platform::Key::Right);  // "Parag|raph 2"
    s->key(platform::Key::Up);     // "Parag|raph 1"
  };
  reset();
  move();
  b.run(steps(reset, move, [&] {
    b.require_work(s->selected && s->selection().head() == 1 + 5, "Right then Up should land in Paragraph 1 at the same x");
    s->count(b);
  }));
  s->finish(b);
  heap_delete(s);
}

// Shift+Right extending a selection of one character in "Paragraph 2" to two: the rect's two
// elements translate (no row or mark renders).
BENCH(editor_select_extend_2000) {
  EditorPage* s = heap_new<EditorPage>();
  const i32 p2 = s->p2;
  auto reset = [&] { s->select(p2, p2 + 1); };
  auto extend = [&] { s->key(platform::Key::Right, platform::ModShift); };
  reset();
  extend();
  b.run(steps(reset, extend, [&] {
    const model::Selection& sel = s->selection();
    b.require_work(s->selected && sel.anchor() == p2 && sel.head() == p2 + 2,
                   "Shift+Right should extend the selection by one character");
    s->count(b);
  }));
  s->finish(b);
  heap_delete(s);
}

// Implementation files last (unity build).
#include "ui/testing.cpp"
#include "unity_editor.inc"
