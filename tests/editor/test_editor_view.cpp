#include "editor/editor_highlight.h"
#include "editor/editor_view.h"
#include "format/markdown_format.h"
#include "model/history.h"
#include "model/plugins/basics.h"
#include "model/plugins/code.h"
#include "model/plugins/links.h"
#include "model/plugins/lists.h"
#include "model/plugins/quote.h"
#include "model/plugins/tables.h"
#include "../test.h"
#include "ui/testing.h"
#include "../../apps/screenshot.h"

namespace iw::ui::style_test {
f64 contrast_ratio(Color text, Color surface);
}  // namespace iw::ui::style_test

namespace iw::editor::test_editor_view {

constexpr u8 kMod = model::kMacKeys ? platform::ModSuper : platform::ModCtrl;

static void fail_on_errors(ui::testing::Screen& screen) {
  screen.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

// ---- The header's example

static model::StateRef notes_state() {
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::marks_plugin(),
                                model::mention_plugin(), model::markdown_shortcuts_plugin()};
  return model::state_create({.plugins = {plugins, IW_COUNT(plugins)}});
}
static ui::Node* notes() {
  editor::EditorHandle ed = editor::use_editor(notes_state);
  return ui::div("flex flex-col gap-2 p-4",
                ui::el(ui::Tag::Button, "", "Undo")->on_click([ed] { ed.run(model::undo()); }),
                editor::editor_view(ed, {.classes = "h-64 w-full"}));
}

TEST(editor_view_header_example_types_and_undoes) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  screen.mount(notes);
  screen.type(screen.get_by_role(ui::Role::Textbox, "Editor"), "Hi");
  EXPECT(screen.query_by_text("Hi"));
  screen.click(screen.get_by_role(ui::Role::Button, "Undo"));
  EXPECT(!screen.query_by_text("Hi"));
}

// ---- Documents and pages

// A state of plugins over the top-level blocks make() builds with their schema.
static model::StateRef state_of(Slice<const model::PluginRef> plugins, void (*make)(const model::Schema*, Array<model::NodeRef>&)) {
  const model::StateRef base = model::state_create({.plugins = plugins});
  const model::Schema* schema = base->schema();
  Array<model::NodeRef> blocks;
  make(schema, blocks);
  Array<const model::Node*> nodes;
  for (const model::NodeRef& b : blocks) nodes.push(b.get());
  const model::NodeRef doc = schema->top_node_type->create_checked(nullptr, model::Fragment::from_array(nodes.slice()));
  return model::state_create({.schema = schema, .doc = doc.get(), .plugins = plugins});
}

// A state of the notes plugins.
static model::StateRef document_state(void (*make)(const model::Schema*, Array<model::NodeRef>&)) {
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::marks_plugin(),
                                model::mention_plugin(), model::markdown_shortcuts_plugin()};
  return state_of({plugins, IW_COUNT(plugins)}, make);
}

// A state of the notes plugins and lists.
static model::StateRef list_state(void (*make)(const model::Schema*, Array<model::NodeRef>&)) {
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::marks_plugin(),
                                model::mention_plugin(), model::markdown_shortcuts_plugin(), model::lists_plugin()};
  return state_of({plugins, IW_COUNT(plugins)}, make);
}

static model::NodeRef textblock(const model::NodeType* type, const model::Attrs* attrs, const Array<model::NodeRef>& parts) {
  Array<const model::Node*> nodes;
  for (const model::NodeRef& p : parts) nodes.push(p.get());
  return type->create_checked(attrs, model::Fragment::from_array(nodes.slice()));
}

static model::NodeRef marked(const model::Schema* schema, Str text, Str mark) {
  const model::MarkRef m = schema->mark_type(mark)->create();
  const model::Mark* marks[] = {m.get()};
  const model::MarkSetRef set = model::mark_set_from({marks, IW_COUNT(marks)});
  return model::text_node(schema, text, set.get());
}

static model::NodeRef mention(const model::Schema* schema, Str id, Str label) {
  const model::NodeType* type = schema->node_type("mention");
  return type->create(model::attrs(type, "id", id, "label", label).get());
}

// "Paragraph 1" to "Paragraph n".
static void numbered_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks, u32 n) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  String text;
  for (u32 i = 1; i <= n; ++i) {
    text.clear();
    text.appendf("Paragraph %u", i);
    blocks.push(paragraph->create_with(nullptr, model::text_node(schema, text.str()).get()));
  }
}
// "Paragraph 1" to "Paragraph 10002".
static void large_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) { numbered_blocks(schema, blocks, 10002); }
static model::StateRef large_state() { return document_state(large_blocks); }

// "Ask @Dana about it": positions 0 to 16 as a document's first block, the chip between 5 and 6.
static model::NodeRef ask_paragraph(const model::Schema* schema) {
  Array<model::NodeRef> parts;
  parts.push(model::text_node(schema, "Ask "));
  parts.push(mention(schema, "u1", "Dana"));
  parts.push(model::text_node(schema, " about it"));
  return textblock(schema->node_type("paragraph"), nullptr, parts);
}

// "Ask @Dana about it", an empty paragraph and "h\xC3\xA9llo " with two 3-byte characters:
// positions 0 to 33, the chip between 5 and 6.
static void mixed_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  blocks.push(ask_paragraph(schema));
  blocks.push(paragraph->create());
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "h\xC3\xA9llo \xE6\x97\xA5\xE6\x9C\xAC").get()));
}
static model::StateRef mixed_state() { return document_state(mixed_blocks); }

// One bullet list of n items, "Item 1" to "Item n".
static void list_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks, u32 n) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  const model::NodeType* item = schema->node_type("list_item");
  Array<model::NodeRef> items;
  Array<const model::Node*> nodes;
  String text;
  for (u32 i = 1; i <= n; ++i) {
    text.clear();
    text.appendf("Item %u", i);
    const model::NodeRef p = paragraph->create_with(nullptr, model::text_node(schema, text.str()).get());
    nodes.push(items.push(item->create_with(nullptr, p.get())).get());
  }
  blocks.push(schema->node_type("bullet_list")->create_checked(nullptr, model::Fragment::from_array(nodes.slice())));
}
static void long_list_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) { list_blocks(schema, blocks, 2000); }
static void short_list_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) { list_blocks(schema, blocks, 3); }
static model::StateRef long_list_state() { return list_state(long_list_blocks); }
static model::StateRef short_list_state() { return list_state(short_list_blocks); }

// Where item `index`'s text starts in a document of one list.
static i32 item_text(const model::EditorState* state, i32 index) {
  return 1 + state->doc->child(0)->content().offset_at(index) + 2;
}

static model::StateRef (*page_init)() = notes_state;
static EditorHandle page_editor;
static ui::Node* editor_page() {
  page_editor = use_editor(page_init);
  return editor_view(page_editor, {.classes = "h-[480px] w-[640px]"});
}

// Top-level blocks' text joined by "|".
static String doc_text(const model::EditorState* state) {
  String s;
  state->doc->for_each([&](const model::Node* block, i32, i32 index) {
    if (index) s.append('|');
    block->append_text_content(s);
  });
  return s;
}

static String point_text(const EditorPoint& p) {
  String s;
  s.appendf("%u.%u.%u.%u", p.block, p.textblock, p.segment, p.byte);
  return s;
}

// The UI work of the frames that bring the screen up to date, summed over them.
struct FrameWork {
  u64 frames = 0, rendered = 0, skipped = 0, touched = 0, allocs = 0, layout_runs = 0, damage_px = 0;
};
static FrameWork settle(ui::testing::Screen& screen) {
  FrameWork w;
  for (u32 i = 0; i < 100 && screen.rt.pending(); ++i) {
    screen.rt.frame(screen.canvas);
    const ui::FrameStats& st = screen.rt.stats;
    ++w.frames;
    w.rendered += st.render.rendered;
    w.skipped += st.render.skipped;
    w.touched += st.render.touched;
    w.allocs += st.allocs;
    w.layout_runs += st.layout.runs;
    w.damage_px += st.paint.damage_px;
  }
  screen.act();
  return w;
}

// The fields a run sets besides its color, in this order: " bold" (text::kRunBolder) or " weight
// 700", " italic", " oblique", " mono", " sub" or " super", " underline" and " strike".
static String fields_of(const text::ColorRun& r) {
  String s;
  if (r.weight == text::kRunBolder) s.append(" bold");
  else if (r.weight) s.appendf(" weight %u", (u32)r.weight);
  if (r.italic) s.append(" italic");
  if (r.oblique) s.append(" oblique");
  if (r.family != text::RunFamily::Element) s.append(r.family == text::RunFamily::Mono ? Str(" mono") : Str(" family"));
  if (r.position != text::RunPosition::Baseline) s.append(r.position == text::RunPosition::Sub ? Str(" sub") : Str(" super"));
  if (r.underline) s.append(" underline");
  if (r.strike) s.append(" strike");
  return s;
}

// The runs a text element paints: each run's bytes, " ink 0" (palette slot 0; 99 for a color not
// in the palette), then its fields (fields_of). "4..8 ink 0 underline" is a link over bytes [4, 8);
// "none": no runs.
static String runs_of(const ui::Element* el) {
  String s;
  ui::TextRuns* runs = el ? el->text_runs() : nullptr;
  if (!runs || !runs->len) s.append("none");
  const detail::EditorPalette& palette = detail::editor_palette();
  for (u32 i = 0; runs && i < runs->len; ++i) {
    const text::ColorRun& r = runs->data()[i];
    s.appendf("%s%u..%u", i ? ", " : "", r.from, r.to);
    if (r.light.a || r.dark.a) {
      u32 slot = 99;
      for (u32 k = 0; k < IW_COUNT(palette.light) && slot == 99; ++k)
        if (palette.light[k] == r.light && palette.dark[k] == r.dark) slot = k;
      s.appendf(" ink %u", slot);
    }
    s.append(fields_of(r).str());
  }
  return s;
}

// Renders of rows that were mounted already (an untouched row has none).
static u64 rerenders(const EditorStats& s) { return s.rows_rendered - s.rows_mounted; }

// Types lowercase letters and spaces where the caret is (KeyDown, Text and KeyUp each, as
// Screen::type sends), focusing el first: Screen::type clicks el's center, which moves the caret.
static void type_at_caret(ui::testing::Screen& screen, ui::Element* el, Str text) {
  using platform::EventKind;
  if (screen.doc.focus != el) screen.focus(el);
  for (char ch : text) {
    const platform::Key key = ch == ' ' ? platform::Key::Space : (platform::Key)((u32)platform::Key::A + (u32)(ch - 'a'));
    platform::Event e = {.kind = EventKind::KeyDown, .key = key};
    e.time = screen.clock;
    const bool prevented = screen.rt.input(e).prevented;
    screen.act();
    if (!prevented) {
      e = {.kind = EventKind::Text, .codepoint = (u32)ch};
      e.time = screen.clock;
      screen.rt.input(e);
      screen.act();
    }
    e = {.kind = EventKind::KeyUp, .key = key};
    e.time = screen.clock;
    screen.rt.input(e);
    screen.act();
  }
}

// ---- Acceptance

TEST(editor_view_typed_word_is_one_undo_step) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = notes_state;
  screen.mount(editor_page);
  const u64 before = page_editor.stats().transactions;
  screen.type(screen.get_by_role(ui::Role::Textbox, "Editor"), "hello");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "hello");
  EXPECT(screen.query_by_text("hello"));
  EXPECT_EQ(page_editor.stats().transactions - before, 5);
  EXPECT_EQ(model::undo_depth(*page_editor.state().get()), 1);

  screen.key(platform::Key::Z, kMod);
  const model::StateRef after = page_editor.state();
  EXPECT_EQ(after->doc->child_count(), 1);
  EXPECT_EQ(after->doc->content_size(), 2);  // one empty paragraph
  EXPECT_EQ(model::undo_depth(*after.get()), 0);
  EXPECT(!screen.query_by_text("hello"));
}

static u32 high_calls, low_calls;
static bool count_high(const model::Command&, const model::EditorState&, const model::DispatchFn*, model::ViewLike*) {
  ++high_calls;
  return true;
}
static bool count_low(const model::Plugin*, model::ViewLike&, const model::KeyEvent&) {
  ++low_calls;
  return false;
}
static model::StateRef mod_k_state() {
  static const model::KeyBinding links[] = {{"Mod-k", model::Command{.run = count_high}}};
  model::PluginRef plugins[] = {
      model::blocks_plugin(), model::history_plugin(),
      model::keymap_plugin({links, IW_COUNT(links)}, {.name = "links", .priority = 200}),
      model::plugin_create({.name = "low", .priority = 50, .props = {.handle_key_down = count_low}})};
  return model::state_create({.plugins = {plugins, IW_COUNT(plugins)}});
}

TEST(editor_view_mod_k_plugin_swallows_the_key) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  high_calls = low_calls = 0;
  page_init = mod_k_state;
  screen.mount(editor_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  const model::StateRef before = page_editor.state();

  // Handled: prevented (the runtime sends no text for it) and stopped.
  ui::Event e{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::K, .mods = kMod};
  screen.dispatch(e);
  screen.act();
  EXPECT(e.prevented);
  EXPECT(e.stopped);
  EXPECT_EQ(high_calls, 1);
  EXPECT_EQ(low_calls, 0);

  screen.focus(box);
  screen.key(platform::Key::K, kMod);
  EXPECT_EQ(high_calls, 2);
  EXPECT_EQ(low_calls, 0);
  EXPECT(page_editor.state().get() == before.get());

  // A plain k reaches the lower priority and is typed.
  screen.type(box, "k");
  EXPECT_EQ(high_calls, 2);
  EXPECT_EQ(low_calls, 1);
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "k");
}

TEST(editor_view_typing_in_a_large_document_renders_one_row) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = large_state;
  screen.mount(editor_page);
  REQUIRE_EQ(page_editor.state()->doc->child_count(), 10002);
  EXPECT(screen.query_by_text("Paragraph 1"));
  EXPECT(!screen.query_by_text("Paragraph 10002"));
  const EditorStats mount = page_editor.stats();
  EXPECTF(mount.rows_rendered > 0 && mount.rows_rendered < 100, "%llu rows on mount", (unsigned long long)mount.rows_rendered);

  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  type_at_caret(screen, box, "ab");  // warm-up
  const EditorStats warm = page_editor.stats();
  const u64 heap = heap_alloc_count();
  type_at_caret(screen, box, "c");
  const u64 heap_delta = heap_alloc_count() - heap;
  const EditorStats typed = page_editor.stats();
  EXPECT(screen.query_by_text("abcParagraph 1"));
  EXPECT_EQ(typed.transactions - warm.transactions, 1);
  EXPECT_EQ(typed.rows_rendered - warm.rows_rendered, 1);
  EXPECT_EQ(typed.rows_mounted - warm.rows_mounted, 0);
  EXPECT_EQ(typed.blocks_rendered - warm.blocks_rendered, 1);
  EXPECT_EQ(typed.view_allocs - warm.view_allocs, 0);
  const u64 model_allocs = typed.model_allocs - warm.model_allocs;
  if (test::verbose())
    log_info("10,002 blocks: %llu rows on mount; a typed character: 1 row, %llu view, %llu model and %llu other "
             "allocations (the frame: %llu)",
             (unsigned long long)mount.rows_rendered, (unsigned long long)(typed.view_allocs - warm.view_allocs),
             (unsigned long long)model_allocs, (unsigned long long)(heap_delta - model_allocs),
             (unsigned long long)screen.rt.stats.allocs);

  // A split re-renders the changed block and mounts the new one; the rows below shift untouched.
  // Rows also mount as they enter the list's window (new rows are estimated taller than 24 px).
  screen.key(platform::Key::Enter);
  EXPECT_EQ(page_editor.state()->doc->child_count(), 10003);
  EXPECT(screen.query_by_text("abc"));
  const EditorStats split = page_editor.stats();
  EXPECT_EQ(rerenders(split) - rerenders(typed), 1);
  EXPECTF(split.rows_mounted - typed.rows_mounted >= 1 && split.rows_mounted - typed.rows_mounted <= 2, "%llu mounted",
          (unsigned long long)(split.rows_mounted - typed.rows_mounted));
  screen.key(platform::Key::Backspace);
  EXPECT_EQ(page_editor.state()->doc->child_count(), 10002);
  EXPECT(screen.query_by_text("abcParagraph 1"));
  const EditorStats joined = page_editor.stats();
  EXPECT_EQ(rerenders(joined) - rerenders(split), 1);
  EXPECTF(joined.rows_mounted - split.rows_mounted <= 2, "%llu mounted", (unsigned long long)(joined.rows_mounted - split.rows_mounted));
}

TEST(editor_view_maps_positions_to_points_and_back) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = mixed_state;
  screen.mount(editor_page);
  const model::StateRef state = page_editor.state();
  REQUIRE_EQ(state->doc->content_size(), 33);
  EXPECT(screen.query_by_text("@Dana"));

  // The chip's edges are the end of the text before it and the start of the text after it.
  EditorPoint pt;
  EXPECT(page_editor.point_at(5, &pt));
  EXPECT_EQ(point_text(pt).str(), "0.0.0.4");
  EXPECT(page_editor.point_at(6, &pt));
  EXPECT_EQ(point_text(pt).str(), "0.0.1.0");
  EXPECT(page_editor.point_at(17, &pt));  // the empty paragraph
  EXPECT_EQ(point_text(pt).str(), "1.0.0.0");
  EXPECT(page_editor.point_at(32, &pt));
  EXPECT_EQ(point_text(pt).str(), "2.0.0.13");
  const i32 between[] = {0, 16, 18, 33};
  for (i32 p : between) EXPECTF(!page_editor.point_at(p, &pt), "position %d is between blocks", p);

  const u32 misuses = editor_misuse_count();
  u32 points = 0;
  String snapped;
  for (i32 p = 0; p <= 33; ++p) {
    if (!page_editor.point_at(p, &pt)) continue;
    ++points;
    i32 back = -1;
    EXPECTF(page_editor.pos_at(pt, &back), "pos_at(point_at(%d))", p);
    if (back == p) continue;
    // Inside a character: the point is its start, or its end with a forward bias.
    snapped.appendf("%s%d", snapped.len() ? "," : "", p);
    EXPECTF(model::inside_char(model::resolve(state->doc.get(), p)), "%d maps back to %d", p, back);
    EditorPoint ahead;
    i32 forward = -1;
    EXPECT(page_editor.point_at(p, &ahead, 1));
    EXPECT(page_editor.pos_at(ahead, &forward));
    EXPECTF(back < p && forward > p, "%d snaps to %d and %d", p, back, forward);
  }
  EXPECT_EQ(points, 30);
  EXPECT_EQ(snapped.str(), "21,27,28,30,31");
  EXPECT_EQ(editor_misuse_count(), misuses);

  i32 pos = -1;
  EXPECT(page_editor.pos_at({0, 0, 0, 4}, &pos));
  EXPECT_EQ(pos, 5);
  EXPECT(page_editor.pos_at({0, 0, 1, 0}, &pos));
  EXPECT_EQ(pos, 6);
  EXPECT(page_editor.pos_at({1, 0, 0, 0}, &pos));
  EXPECT_EQ(pos, 17);
  EXPECT(page_editor.pos_at({2, 0, 0, 7}, &pos));  // the first 3-byte character
  EXPECT_EQ(pos, 26);
}

TEST(editor_view_maps_a_large_document_without_walking_it) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = large_state;
  screen.mount(editor_page);
  const model::Node* doc = page_editor.state()->doc.get();
  const i32 last = doc->content().offset_at(10001) + 1;  // the start of "Paragraph 10002"
  const u64 visits = page_editor.stats().map_visits;
  EditorPoint pt;
  i32 pos = -1;
  EXPECT(page_editor.point_at(last + 3, &pt));
  EXPECT_EQ(point_text(pt).str(), "10001.0.0.3");
  EXPECT(page_editor.pos_at(pt, &pos));
  EXPECT_EQ(pos, last + 3);
  // One block's nodes per call, not the 10,002 blocks.
  const u64 visited = page_editor.stats().map_visits - visits;
  EXPECTF(visited <= 6, "%llu nodes visited", (unsigned long long)visited);
  if (test::verbose())
    log_info("10,002 blocks: point_at and pos_at in the last block visited %llu nodes", (unsigned long long)visited);
}

// A list is one row. Typing in its last item builds the list, the item and the paragraph; the
// other 1,999 items' components compare their props and skip (#382 review: they all rebuilt).
TEST(editor_view_typing_in_a_long_list_builds_three_blocks) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = long_list_state;
  screen.mount(editor_page);
  REQUIRE_EQ(page_editor.state()->doc->child(0)->child_count(), 2000);
  EXPECT(screen.query_by_text("Item 2000"));
  model::Transaction tr = page_editor.state()->tr();
  const i32 end = item_text(page_editor.state().get(), 1999) + 9;  // after "Item 2000"
  tr.set_selection(model::text_selection(page_editor.state()->doc.get(), end));
  EXPECT(page_editor.dispatch(tr));
  screen.act();

  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  type_at_caret(screen, box, "ab");  // warm-up
  const EditorStats warm = page_editor.stats();
  ui::Event e{.type = ui::EventType::Text, .target = box, .text = "c"};
  screen.dispatch(e);
  const FrameWork work = settle(screen);
  const EditorStats typed = page_editor.stats();
  EXPECT(screen.query_by_text("Item 2000abc"));
  EXPECT_EQ(typed.transactions - warm.transactions, 1);
  EXPECT_EQ(typed.rows_rendered - warm.rows_rendered, 1);
  EXPECT_EQ(typed.rows_mounted - warm.rows_mounted, 0);
  EXPECT_EQ(typed.blocks_rendered - warm.blocks_rendered, 3);
  EXPECT_EQ(typed.view_allocs - warm.view_allocs, 0);
  // The elements of the list, the item and the paragraph, not the 2,000 items' 6,000.
  EXPECTF(work.touched <= 10, "%llu elements reconciled", (unsigned long long)work.touched);
  if (test::verbose())
    log_info("2,000 items: a typed character: 1 row, %llu blocks built, %llu components rendered, %llu skipped, %llu "
             "elements reconciled, %llu view and %llu model allocations (%llu frames: %llu)",
             (unsigned long long)(typed.blocks_rendered - warm.blocks_rendered), (unsigned long long)work.rendered,
             (unsigned long long)work.skipped, (unsigned long long)work.touched,
             (unsigned long long)(typed.view_allocs - warm.view_allocs),
             (unsigned long long)(typed.model_allocs - warm.model_allocs), (unsigned long long)work.frames,
             (unsigned long long)work.allocs);
}

TEST(editor_view_maps_a_long_list_without_walking_it) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = long_list_state;
  screen.mount(editor_page);
  const i32 text = item_text(page_editor.state().get(), 1999);  // where "Item 2000" starts
  const u64 visits = page_editor.stats().map_visits;
  EditorPoint pt;
  i32 pos = -1;
  EXPECT(page_editor.point_at(text + 3, &pt));
  String want;
  want.appendf("0.%d.0.3", text - 1);  // the paragraph's content starts text - 1 into the list's
  EXPECT_EQ(point_text(pt).str(), want.str());
  EXPECT(page_editor.pos_at(pt, &pos));
  EXPECT_EQ(pos, text + 3);
  // The flat bound plus one node a call for each level down (the item, its paragraph), not the
  // 2,000 items.
  const u64 visited = page_editor.stats().map_visits - visits;
  EXPECTF(visited <= 6 + 2 * 2, "%llu nodes visited", (unsigned long long)visited);
  if (test::verbose())
    log_info("2,000 items: point_at and pos_at in item 2,000 visited %llu nodes", (unsigned long long)visited);

  // Positions in the first items' text map and come back; the ones between blocks do not map.
  u32 points = 0;
  for (i32 p = 0; p < item_text(page_editor.state().get(), 3); ++p) {
    if (!page_editor.point_at(p, &pt)) continue;
    ++points;
    i32 back = -1;
    EXPECTF(page_editor.pos_at(pt, &back) && back == p, "%d maps back to %d", p, back);
  }
  EXPECT_EQ(points, 3 * 7);  // "Item 1" to "Item 3": 7 positions each

  // The item's content starts there, but its paragraph one position later.
  const u32 misuses = editor_misuse_count();
  EXPECT(!page_editor.pos_at({0, (u32)(text - 2), 0, 0}, &pos));
  EXPECT_EQ(editor_misuse_count(), misuses + 1);
  EXPECTF(find(editor_last_misuse(), "where no textblock of block 0 starts") >= 0, "%s", editor_last_misuse().ptr);
}

// Every non-empty textblock under n shows as one element; all gets their text.
static void expect_textblocks_shown(ui::testing::Screen& screen, const model::Node* n, String& all, const char* step) {
  if (!n->is_textblock()) {
    n->for_each([&](const model::Node* child, i32, i32) { expect_textblocks_shown(screen, child, all, step); });
    return;
  }
  n->append_text_content(all);
  if (!n->child_count()) return;
  const String text = n->text_content();
  EXPECTF(screen.query_by_text(text.str()), "%s: \"%s\" is not shown", step, text.c_str());
}

// The view shows the document: each textblock as one element, and no other text.
static void expect_view_matches(ui::testing::Screen& screen, ui::Element* box, const char* step) {
  String all;
  expect_textblocks_shown(screen, page_editor.state()->doc.get(), all, step);
  const String shown = ui::testing::text_content(box);
  EXPECTF(shown.str() == all.str(), "%s: the view shows \"%s\", the document has \"%s\"", step, shown.c_str(), all.c_str());
}

// The rows rendered (mounts included), rows mounted and blocks built since `was`, which moves on.
static void expect_work(EditorStats& was, const char* step, u64 rows, u64 mounted, u64 blocks) {
  const EditorStats now = page_editor.stats();
  const u64 r = now.rows_rendered - was.rows_rendered, m = now.rows_mounted - was.rows_mounted;
  const u64 b = now.blocks_rendered - was.blocks_rendered;
  EXPECTF(r == rows && m == mounted && b == blocks,
          "%s: %llu rows rendered, %llu mounted, %llu blocks built; want %llu, %llu, %llu", step, (unsigned long long)r,
          (unsigned long long)m, (unsigned long long)b, (unsigned long long)rows, (unsigned long long)mounted,
          (unsigned long long)blocks);
  was = now;
}

static i32 list_items() { return page_editor.state()->doc->child(0)->child_count(); }

// Splitting and joining items and leaving the list keep the view equal to the document after
// every key. Only the list and the items a key replaced build; the other items skip.
TEST(editor_view_list_split_and_join_follow_the_document) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = short_list_state;
  screen.mount(editor_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  expect_view_matches(screen, box, "mount");
  model::Transaction tr = page_editor.state()->tr();
  tr.set_selection(model::text_selection(page_editor.state()->doc.get(), item_text(page_editor.state().get(), 1) + 2));
  EXPECT(page_editor.dispatch(tr));  // "It|em 2"
  screen.act();
  screen.focus(box);
  EditorStats was = page_editor.stats();

  // Enter splits item 2: the list and the 2 new items with their paragraphs build.
  screen.key(platform::Key::Enter);
  expect_view_matches(screen, box, "Enter in item 2");
  EXPECT_EQ(list_items(), 4);
  EXPECT(screen.query_by_text("It") && screen.query_by_text("em 2") && !screen.query_by_text("Item 2"));
  expect_work(was, "Enter in item 2", 1, 0, 5);

  // Backspace joins them: the list and the joined item with its paragraph build.
  screen.key(platform::Key::Backspace);
  expect_view_matches(screen, box, "Backspace");
  EXPECT_EQ(list_items(), 3);
  EXPECT(screen.query_by_text("Item 2") && !screen.query_by_text("It"));
  expect_work(was, "Backspace", 1, 0, 3);

  // Enter at the end of "Item 3" adds an empty item; Enter in it makes it a paragraph after the
  // list, a new row.
  tr = page_editor.state()->tr();
  tr.set_selection(model::text_selection(page_editor.state()->doc.get(), item_text(page_editor.state().get(), 2) + 6));
  EXPECT(page_editor.dispatch(tr));
  screen.act();
  was = page_editor.stats();
  screen.key(platform::Key::Enter);
  expect_view_matches(screen, box, "Enter at the end of item 3");
  EXPECT_EQ(list_items(), 4);
  // 5: item 3 is a new node, but it keeps its paragraph node, whose component skips, then renders
  // once more to drop the caret it drew (the caret went into the new item).
  expect_work(was, "Enter at the end of item 3", 1, 0, 5);
  screen.key(platform::Key::Enter);
  expect_view_matches(screen, box, "Enter in the empty item");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "Item 1Item 2Item 3|");
  EXPECT_EQ(list_items(), 3);
  expect_work(was, "Enter in the empty item", 2, 1, 2);  // the list's row, and the paragraph's row mounts

  // Typing goes into the paragraph; Backspace twice empties it and moves it back into the list.
  screen.type(box, "z");
  expect_view_matches(screen, box, "type z");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "Item 1Item 2Item 3|z");
  expect_work(was, "type z", 1, 0, 1);
  screen.key(platform::Key::Backspace);
  expect_view_matches(screen, box, "Backspace z");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "Item 1Item 2Item 3|");
  expect_work(was, "Backspace z", 1, 0, 1);
  screen.key(platform::Key::Backspace);
  expect_view_matches(screen, box, "Backspace into the list");
  EXPECT_EQ(page_editor.state()->doc->child_count(), 1);
  EXPECT_EQ(list_items(), 4);
  expect_work(was, "Backspace into the list", 1, 0, 3);

  // Whatever undo restores, the view shows it.
  screen.key(platform::Key::Z, kMod);
  expect_view_matches(screen, box, "undo");
}

// ---- Mark runs: a mark sets its text's run fields; only a link and a highlight take a color (#396)

// The notes plugins and links.
static model::StateRef marks_state(void (*make)(const model::Schema*, Array<model::NodeRef>&)) {
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::marks_plugin(),
                                model::mention_plugin(), model::markdown_shortcuts_plugin(), model::links_plugin()};
  return state_of({plugins, IW_COUNT(plugins)}, make);
}

static model::MarkRef mark_of(const model::Schema* schema, Str name) {
  const model::MarkType* type = schema->mark_type(name);
  return name == "link" ? type->create(model::attrs(type, "href", "x").get()) : type->create();
}

// A text and up to 4 marks; a link goes to "x".
struct Part {
  Str text, first, second, third, fourth;
};

static model::NodeRef styled(const model::Schema* schema, const Part& p) {
  const Str names[] = {p.first, p.second, p.third, p.fourth};
  model::MarkRef refs[IW_COUNT(names)];
  const model::Mark* marks[IW_COUNT(names)];
  u32 n = 0;
  for (Str name : names) {
    if (!name.len()) continue;
    refs[n] = mark_of(schema, name);
    marks[n] = refs[n].get();
    ++n;
  }
  const model::MarkSetRef set = model::mark_set_from({marks, n});
  return model::text_node(schema, p.text, set.get());
}

// One paragraph of parts: a plain text for a part without marks.
static void push_paragraph(const model::Schema* schema, Array<model::NodeRef>& blocks, Slice<const Part> parts) {
  Array<model::NodeRef> nodes;
  for (const Part& p : parts) nodes.push(p.first.len() ? styled(schema, p) : model::text_node(schema, p.text));
  blocks.push(textblock(schema->node_type("paragraph"), nullptr, nodes));
}

// "a **b** c"
static void bold_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Part parts[] = {{"a "}, {"b", "strong"}, {" c"}};
  push_paragraph(schema, blocks, {parts, IW_COUNT(parts)});
}
// "x `code` y"
static void code_span_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Part parts[] = {{"x "}, {"code", "code"}, {" y"}};
  push_paragraph(schema, blocks, {parts, IW_COUNT(parts)});
}
// "S E C U K B P": strong, em, code, underline, strike, subscript and superscript.
static void each_mark_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Part parts[] = {{"S", "strong"}, {" "}, {"E", "em"},        {" "}, {"C", "code"},       {" "}, {"U", "underline"}, {" "},
                        {"K", "strike"}, {" "}, {"B", "subscript"}, {" "}, {"P", "superscript"}};
  push_paragraph(schema, blocks, {parts, IW_COUNT(parts)});
}
// "see [docs](x) now"
static void link_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Part parts[] = {{"see "}, {"docs", "link"}, {" now"}};
  push_paragraph(schema, blocks, {parts, IW_COUNT(parts)});
}
// "f g h i j" with "g h i" highlighted and h strong inside it.
static void highlight_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Part parts[] = {{"f "}, {"g ", "highlight"}, {"h", "highlight", "strong"}, {" i", "highlight"}, {" j"}};
  push_paragraph(schema, blocks, {parts, IW_COUNT(parts)});
}
// "prexyz end": "pre" a link; x a link, highlighted, strong and em; y highlighted, strong and em;
// z strong and em.
static void highlighted_link_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Part parts[] = {{"pre", "link"},
                        {"x", "link", "highlight", "strong", "em"},
                        {"y", "highlight", "strong", "em"},
                        {"z", "strong", "em"},
                        {" end"}};
  push_paragraph(schema, blocks, {parts, IW_COUNT(parts)});
}
// "AB CD EF GH IJ": in each pair the letters differ in one field: A is highlighted and strong, B
// strong; C strong and em, D strong; E strong and underlined, F strong; G strong and struck, H
// strong; I subscript, J superscript.
static void pairs_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Part parts[] = {
      {"A", "highlight", "strong"}, {"B", "strong"},     {" "}, {"C", "strong", "em"},     {"D", "strong"}, {" "},
      {"E", "strong", "underline"}, {"F", "strong"},     {" "}, {"G", "strong", "strike"}, {"H", "strong"}, {" "},
      {"I", "subscript"},           {"J", "superscript"}};
  push_paragraph(schema, blocks, {parts, IW_COUNT(parts)});
}
// "one", "two" and "three": positions 1, 6 and 11.
static void toggle_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Str texts[] = {"one", "two", "three"};
  for (Str s : texts) {
    const Part parts[] = {{s}};
    push_paragraph(schema, blocks, {parts, 1});
  }
}
static model::StateRef bold_state() { return marks_state(bold_blocks); }
static model::StateRef code_span_state() { return marks_state(code_span_blocks); }
static model::StateRef each_mark_state() { return marks_state(each_mark_blocks); }
static model::StateRef link_blocks_state() { return marks_state(link_blocks); }
static model::StateRef highlight_state() { return marks_state(highlight_blocks); }
static model::StateRef highlighted_link_state() { return marks_state(highlighted_link_blocks); }
static model::StateRef pairs_state() { return marks_state(pairs_blocks); }
static model::StateRef toggle_state() { return marks_state(toggle_blocks); }

// Mounts page_init's document; the spans shaped in a run's font while it did (text::TextWork).
static u64 mount_font_spans(ui::testing::Screen& screen, model::StateRef (*init)()) {
  fail_on_errors(screen);
  page_init = init;
  const u64 spans = text::text_work().font_spans;
  screen.mount(editor_page);
  return text::text_work().font_spans - spans;
}

// In "a **b** c", b is one weight step bolder in the text's color (it was regular weight in the
// strong mark's blue); its one font span shapes on mount.
TEST(editor_view_strong_draws_bold_in_the_text_color) {
  ui::testing::Screen screen;
  EXPECT_EQ(mount_font_spans(screen, bold_state), 1);
  EXPECT_EQ(runs_of(screen.get_by_text("a b c")).str(), "2..3 bold");
}

// In "x `code` y", code takes the theme's mono face and the text's color.
TEST(editor_view_code_draws_mono_in_the_text_color) {
  ui::testing::Screen screen;
  EXPECT_EQ(mount_font_spans(screen, code_span_state), 1);
  EXPECT_EQ(runs_of(screen.get_by_text("x code y")).str(), "2..6 mono");
}

// Each other mark sets a field and keeps the text's color: 4 font spans (strong, code, sub and
// superscript); em, underline and strike only paint.
TEST(editor_view_marks_set_fields_not_colors) {
  ui::testing::Screen screen;
  EXPECT_EQ(mount_font_spans(screen, each_mark_state), 4);
  EXPECT_EQ(runs_of(screen.get_by_text("S E C U K B P")).str(),
            "0..1 bold, 2..3 oblique, 4..5 mono, 6..7 underline, 8..9 strike, 10..11 sub, 12..13 super");
}

// A link keeps the link color (the theme's primary-text) and draws an underline; no font changes.
TEST(editor_view_link_keeps_its_color_and_underline) {
  ui::testing::Screen screen;
  EXPECT_EQ(mount_font_spans(screen, link_blocks_state), 0);
  ui::Element* el = screen.get_by_text("see docs now");
  EXPECT_EQ(runs_of(el).str(), "4..8 ink 0 underline");
  const text::ColorRun& run = el->text_runs()->data()[0];
  EXPECT_EQ(run.light, rgb(0x2563EB));
  EXPECT_EQ(run.dark, rgb(0x3B82F6));
}

// A highlight's color joins the runs of the marks it covers: the runs stay one per stretch of one
// look, nonoverlapping, and h is bold in the highlight's color.
TEST(editor_view_highlight_merges_into_the_mark_runs) {
  ui::testing::Screen screen;
  EXPECT_EQ(mount_font_spans(screen, highlight_state), 1);
  EXPECT_EQ(runs_of(screen.get_by_text("f g h i j")).str(), "2..4 ink 1, 4..5 ink 1 bold, 5..7 ink 1");
}

// A highlighted link keeps the link's color: x, a link under a highlight, draws in the link color
// with strong's and em's fields, y in the highlight's.
TEST(editor_view_highlighted_link_keeps_the_link_color) {
  ui::testing::Screen screen;
  mount_font_spans(screen, highlighted_link_state);
  ui::Element* el = screen.get_by_text("prexyz end");
  EXPECT_EQ(runs_of(el).str(),
            "0..3 ink 0 underline, 3..4 ink 0 bold oblique underline, 4..5 ink 1 bold oblique, 5..6 bold oblique");
  REQUIRE(el->text_runs() && el->text_runs()->len == 4);
  const text::ColorRun& x = el->text_runs()->data()[1];
  EXPECT_EQ(x.light, rgb(0x2563EB));
  EXPECT_EQ(x.dark, rgb(0x3B82F6));
}

// Neighbors join into one run only when every field matches: in each pair of "AB CD EF GH IJ" the
// letters differ in the color, the slant, the underline, the strike or the position, so each
// letter is a run of its own. (A different weight alone: "f g h i j" above.)
TEST(editor_view_runs_join_only_when_they_look_the_same) {
  ui::testing::Screen screen;
  mount_font_spans(screen, pairs_state);
  EXPECT_EQ(runs_of(screen.get_by_text("AB CD EF GH IJ")).str(),
            "0..1 ink 1 bold, 1..2 bold, 3..4 bold oblique, 4..5 bold, 6..7 bold underline, 7..8 bold, 9..10 bold strike, "
            "10..11 bold, 12..13 sub, 13..14 super");
}

// Adding strong, then em, then removing strong over "two" (a transaction each, the caret staying in
// "one") renders that block's row alone. strong changes the font, so the text shapes again with one
// bold span; em only paints, so nothing shapes.
TEST(editor_view_toggling_a_mark_renders_one_block) {
  ui::testing::Screen screen;
  mount_font_spans(screen, toggle_state);
  const model::Schema* schema = page_editor.state()->schema();
  struct Step {
    const char* mark;
    bool add;
    u64 shapes, font_spans;
    Str runs;
  };
  const Step steps[] = {
      {"strong", true, 1, 1, "0..3 bold"}, {"em", true, 0, 0, "0..3 bold oblique"}, {"strong", false, 1, 0, "0..3 oblique"}};
  for (const Step& s : steps) {
    const EditorStats was = page_editor.stats();
    const text::TextWork work = text::text_work();
    const model::MarkType* type = schema->mark_type(cstr(s.mark));
    model::Transaction tr = page_editor.state()->tr();
    EXPECT(s.add ? tr.add_mark(6, 9, type->create().get()) : tr.remove_mark(6, 9, type));
    EXPECT(page_editor.dispatch(tr));
    screen.act();
    const EditorStats now = page_editor.stats();
    const text::TextWork after = text::text_work();
    EXPECTF(now.rows_rendered - was.rows_rendered == 1, "%s: %llu rows", s.mark,
            (unsigned long long)(now.rows_rendered - was.rows_rendered));
    EXPECT_EQ(now.rows_mounted - was.rows_mounted, 0);
    EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 1);
    EXPECTF(after.shapes - work.shapes == s.shapes, "%s: %llu shapes", s.mark, (unsigned long long)(after.shapes - work.shapes));
    EXPECTF(after.font_spans - work.font_spans == s.font_spans, "%s: %llu font spans", s.mark,
            (unsigned long long)(after.font_spans - work.font_spans));
    EXPECT_EQ(runs_of(screen.get_by_text("two")).str(), s.runs);
  }
  EXPECT_EQ(runs_of(screen.get_by_text("one")).str(), "none");
  EXPECT_EQ(runs_of(screen.get_by_text("three")).str(), "none");
}

// ---- Theme rows: a link, a highlight and a composition take their colors from the document's
// palette rows (Theme::set_row), and a theme change draws them again (#396)

// "see docs and this now": docs a link over bytes 4 to 8, this highlighted over 13 to 17; the
// text ends at position 22.
static void theme_marks_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Part parts[] = {{"see "}, {"docs", "link"}, {" and "}, {"this", "highlight"}, {" now"}};
  push_paragraph(schema, blocks, {parts, IW_COUNT(parts)});
}
static model::StateRef theme_marks_state() { return marks_state(theme_marks_blocks); }

// "Paragraph 1" to "Paragraph 200"; every tenth from the second ends in a link: "Paragraph 2 docs",
// "Paragraph 12 docs" and on.
static void theme_page_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  String text;
  for (u32 i = 1; i <= 200; ++i) {
    text.clear();
    text.appendf(i % 10 == 2 ? "Paragraph %u " : "Paragraph %u", i);
    const Part parts[] = {{text.str()}, {"docs", "link"}};
    push_paragraph(schema, blocks, {parts, i % 10 == 2 ? 2u : 1u});
  }
}
static model::StateRef theme_page_state() { return marks_state(theme_page_blocks); }

// A bullet list of one item, "see docs" with docs a link.
static void nested_link_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  Array<model::NodeRef> paragraph;
  const Part parts[] = {{"see "}, {"docs", "link"}};
  push_paragraph(schema, paragraph, {parts, IW_COUNT(parts)});
  const model::NodeRef item = schema->node_type("list_item")->create_with(nullptr, paragraph[0].get());
  blocks.push(schema->node_type("bullet_list")->create_with(nullptr, item.get()));
}
static model::StateRef nested_link_state() {
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::marks_plugin(), model::mention_plugin(),
                                model::markdown_shortcuts_plugin(), model::links_plugin(), model::lists_plugin()};
  return state_of({plugins, IW_COUNT(plugins)}, nested_link_blocks);
}

// The light and dark colors of the runs that set one, in order: "176557/93D9BF" is a run in
// Inkwell's link colors; "" when no run sets a color.
static String palette_colors(const ui::Element* el) {
  String s;
  ui::TextRuns* runs = el ? el->text_runs() : nullptr;
  for (u32 i = 0; runs && i < runs->len; ++i) {
    const text::ColorRun& r = runs->data()[i];
    if (!r.light.a && !r.dark.a) continue;
    s.appendf("%s%02X%02X%02X/%02X%02X%02X", s.len() ? ", " : "", r.light.r, r.light.g, r.light.b, r.dark.r, r.dark.g,
              r.dark.b);
  }
  return s;
}

// The text elements under el, and how many of them draw a run in a color of its own.
static void count_texts(const ui::Element* el, u32* texts, u32* colored) {
  for (const ui::Element* c = el->first; c; c = c->next) {
    if (c->tag != ui::Tag::Text) {
      count_texts(c, texts, colored);
      continue;
    }
    ++*texts;
    if (palette_colors(c).len()) ++*colored;
  }
}

// Under Paper & Leaf the link draws its primary-text, #176557 light and #93D9BF dark, the
// highlight its chart-5 and a composition its ring (before #396 all three kept Inkwell's colors,
// the link 2563EB/3B82F6). The change renders the one block that draws them again; nothing mounts
// or shapes.
TEST(editor_view_theme_row_colors_the_marks) {
  ui::testing::Screen screen;
  mount_font_spans(screen, theme_marks_state);
  EXPECT(page_editor.set_preedit(22, 22, "XY"));
  screen.act();
  EXPECT_EQ(runs_of(screen.get_by_text("see docs and this nowXY")).str(), "4..8 ink 0 underline, 13..17 ink 1, 21..23 ink 2");
  EXPECT_EQ(palette_colors(screen.get_by_text("see docs and this nowXY")).str(), "2563EB/3B82F6, F4A462/E23670, 3B82F6/1D4ED8");
  const EditorStats was = page_editor.stats();
  const text::TextWork work = text::text_work();
  screen.rt.theme.set_row(*ui::theme_find("paper-leaf"));
  settle(screen);
  const EditorStats now = page_editor.stats();
  const String paper = palette_colors(screen.get_by_text("see docs and this nowXY"));
  EXPECTF(paper.str() == "176557/93D9BF, 984E62/F1A8B3, 8E5315/F0B879", "under Paper & Leaf: %s", paper.c_str());
  EXPECT_EQ(runs_of(screen.get_by_text("see docs and this nowXY")).str(), "4..8 ink 0 underline, 13..17 ink 1, 21..23 ink 2");
  EXPECTF(now.blocks_rendered - was.blocks_rendered == 1, "%llu blocks rendered",
          (unsigned long long)(now.blocks_rendered - was.blocks_rendered));
  EXPECT_EQ(now.rows_mounted - was.rows_mounted, 0);
  EXPECT_EQ(text::text_work().shapes - work.shapes, 0);
}

// On 200 paragraphs, a theme change renders the mounted blocks that draw a color (the links of
// paragraphs 2, 12, 22 and on) and no other; a mode change renders none (the runs hold both
// colors). Without its link, paragraph 2 stays out of the next theme change.
TEST(editor_view_theme_change_renders_the_blocks_that_draw_a_color) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = theme_page_state;
  screen.mount(editor_page);
  REQUIRE_EQ(page_editor.state()->doc->child_count(), 200);
  u32 texts = 0, colored = 0;
  count_texts(screen.get_by_role(ui::Role::Textbox, "Editor"), &texts, &colored);
  EXPECTF(colored >= 2 && colored * 5 < texts, "%u of %u texts draw a color", colored, texts);

  const EditorStats was = page_editor.stats();
  const text::TextWork work = text::text_work();
  screen.rt.theme.set_row(*ui::theme_find("paper-leaf"));
  const FrameWork paper = settle(screen);
  const EditorStats now = page_editor.stats();
  EXPECTF(now.blocks_rendered - was.blocks_rendered == colored, "%llu blocks rendered, %u draw a color",
          (unsigned long long)(now.blocks_rendered - was.blocks_rendered), colored);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, colored);
  EXPECT_EQ(now.rows_mounted - was.rows_mounted, 0);
  EXPECT_EQ(text::text_work().shapes - work.shapes, 0);
  const String second = palette_colors(screen.get_by_text("Paragraph 2 docs"));
  EXPECTF(second.str() == "176557/93D9BF", "paragraph 2 under Paper & Leaf: %s", second.c_str());
  EXPECT_EQ(palette_colors(screen.get_by_text("Paragraph 12 docs")).str(), "176557/93D9BF");

  screen.rt.theme.set_mode(ui::ThemeMode::Dark);
  const FrameWork dark = settle(screen);
  const EditorStats darkened = page_editor.stats();
  EXPECT_EQ(darkened.blocks_rendered - now.blocks_rendered, 0);

  const model::EditorState* st = page_editor.state().get();
  const i32 from = st->doc->content().offset_at(1) + 1, to = from + st->doc->child(1)->content_size();
  model::Transaction tr = page_editor.state()->tr();
  EXPECT(tr.remove_mark(from, to, st->schema()->mark_type("link")));
  EXPECT(page_editor.dispatch(tr));
  screen.act();
  EXPECT_EQ(palette_colors(screen.get_by_text("Paragraph 2 docs")).str(), "");
  const EditorStats unlinked = page_editor.stats();
  screen.rt.theme.set_row(ui::themes()[0]);
  settle(screen);
  EXPECTF(page_editor.stats().blocks_rendered - unlinked.blocks_rendered == colored - 1, "%llu blocks rendered, %u draw a color",
          (unsigned long long)(page_editor.stats().blocks_rendered - unlinked.blocks_rendered), colored - 1);
  EXPECT_EQ(palette_colors(screen.get_by_text("Paragraph 12 docs")).str(), "2563EB/3B82F6");
  if (test::verbose())
    log_info("200 paragraphs, %u texts mounted, %u draw a color: Paper & Leaf renders %llu blocks (%llu components, %llu frames), "
             "Dark %llu blocks (%llu components)",
             texts, colored, (unsigned long long)(now.blocks_rendered - was.blocks_rendered), (unsigned long long)paper.rendered,
             (unsigned long long)paper.frames, (unsigned long long)(darkened.blocks_rendered - now.blocks_rendered),
             (unsigned long long)dark.rendered);
}

// A link in a list item follows the theme too: the item's own component renders again, not the
// list's row.
TEST(editor_view_theme_row_reaches_nested_blocks) {
  ui::testing::Screen screen;
  mount_font_spans(screen, nested_link_state);
  EXPECT_EQ(palette_colors(screen.get_by_text("see docs")).str(), "2563EB/3B82F6");
  const EditorStats was = page_editor.stats();
  screen.rt.theme.set_row(*ui::theme_find("paper-leaf"));
  settle(screen);
  const EditorStats now = page_editor.stats();
  const String paper = palette_colors(screen.get_by_text("see docs"));
  EXPECTF(paper.str() == "176557/93D9BF", "under Paper & Leaf: %s", paper.c_str());
  EXPECTF(now.blocks_rendered - was.blocks_rendered == 1, "%llu blocks rendered",
          (unsigned long long)(now.blocks_rendered - was.blocks_rendered));
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
}

// IW_EDITOR_SHOTS=<folder> writes marks-light.png and marks-dark.png there: "a **bold** b *italic*
// c `code` d [link](x)".
static void runs_shot_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Part parts[] = {{"a "},  {"bold", "strong"}, {" b "}, {"italic", "em"},
                        {" c "}, {"code", "code"},   {" d "}, {"link", "link"}};
  push_paragraph(schema, blocks, {parts, IW_COUNT(parts)});
}
static model::StateRef runs_shot_state() { return marks_state(runs_shot_blocks); }
static ui::Node* runs_shot_page() {
  const EditorHandle ed = use_editor(runs_shot_state);
  return ui::div("h-full w-full bg-background p-4 text-foreground", editor_view(ed, {.classes = "h-full w-full"}));
}

TEST(editor_view_capture_mark_runs) {
  const char* dir = getenv("IW_EDITOR_SHOTS");
  if (!dir || !*dir) return;
  const ui::ThemeMode modes[] = {ui::ThemeMode::Light, ui::ThemeMode::Dark};
  for (ui::ThemeMode mode : modes) {
    ui::capture::Options o;
    o.width = 400;
    o.height = 64;
    o.scale = 2;
    o.mode = mode;
    const Str name = mode == ui::ThemeMode::Light ? Str("marks-light") : Str("marks-dark");
    String file, err;
    file.appendf("%s/%.*s.png", dir, (int)name.len(), name.ptr);
    const int rc = ui::capture::capture_and_save("editor", name, file.str(), o, err, ui::capture::write_png,
                                                 [](ui::testing::Screen& s) { s.mount(runs_shot_page); });
    EXPECTF(rc == 0, "%s: %s", file.c_str(), err.c_str());
  }
}

// ---- Typing paths

TEST(editor_view_runs_input_rules_before_inserting) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = notes_state;
  screen.mount(editor_page);
  screen.type(screen.get_by_role(ui::Role::Textbox, "Editor"), "Use `a`");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "Use a");
  EXPECT_EQ(runs_of(screen.get_by_text("Use a")).str(), "4..5 mono");  // the code mark's face
}

TEST(editor_view_space_types_a_space_without_scrolling) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = large_state;
  screen.mount(editor_page);
  type_at_caret(screen, screen.get_by_role(ui::Role::Textbox, "Editor"), "a b");
  EXPECT(screen.query_by_text("a bParagraph 1"));
  EXPECT(page_editor.core.ptr()->layout.scroll_offset() == 0);
}

static ui::Node* read_only_page() {
  page_editor = use_editor(page_init);
  return editor_view(page_editor, {.classes = "h-[200px] w-[400px]", .editable = false});
}

TEST(editor_view_read_only_types_nothing) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = mixed_state;
  screen.mount(read_only_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  const model::StateRef before = page_editor.state();
  screen.type(box, "x");
  // The click before the typing puts the caret below the last line, at its end.
  EXPECT(page_editor.state()->doc.get() == before->doc.get());
  EXPECT_EQ(page_editor.state()->selection.head(), 32);
  EXPECT(ui::find_attr(box, "aria-readonly") && ui::find_attr(box, "aria-readonly")->value == Str("true"));
}

// The base keymap is not edit_only (its arrows must work read-only), so its editing keys reach
// the view: they and any plugin's document changes are dropped, the selection keys apply.
TEST(editor_view_read_only_keys_do_not_edit) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = mixed_state;
  screen.mount(read_only_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  model::Transaction tr = page_editor.state()->tr();
  tr.set_selection(model::text_selection(page_editor.state()->doc.get(), 3));  // "As|k @Dana about it"
  EXPECT(page_editor.dispatch(tr));  // code still applies
  const model::StateRef before = page_editor.state();
  const u64 refused = page_editor.stats().refused;
  screen.focus(box);
  constexpr u8 kWordMod = model::kMacKeys ? platform::ModAlt : platform::ModCtrl;
  struct Press {
    platform::Key key;
    u8 mods;
    const char* name;
  };
  const Press edits[] = {{platform::Key::Delete, 0, "Delete"},
                         {platform::Key::Enter, 0, "Enter"},
                         {platform::Key::Backspace, 0, "Backspace"},
                         {platform::Key::Backspace, kWordMod, "word Backspace"},
                         {platform::Key::Delete, kWordMod, "word Delete"}};
  for (const Press& p : edits) {
    screen.key(p.key, p.mods);
    EXPECTF(page_editor.state().get() == before.get(), "%s: %s", p.name, doc_text(page_editor.state().get()).c_str());
  }
  EXPECT_EQ(page_editor.stats().refused - refused, 5);

  screen.key(platform::Key::Right);
  EXPECT_EQ(page_editor.state()->selection.head(), 4);
  screen.key(platform::Key::Left, platform::ModShift);
  EXPECT_EQ(page_editor.state()->selection.anchor(), 4);
  EXPECT_EQ(page_editor.state()->selection.head(), 3);
  EXPECT(page_editor.state()->doc.get() == before->doc.get());
  EXPECT_EQ(page_editor.stats().refused - refused, 5);
}

static bool insert_y(const model::Command&, const model::EditorState& state, const model::DispatchFn* dispatch,
                     model::ViewLike*) {
  if (dispatch) {
    model::Transaction tr = state.tr();
    tr.insert_text("Y", 1);
    (*dispatch)(tr);
  }
  return true;
}

// Read-only stops keys and typing, not code: the handle's dispatch and run still edit.
TEST(editor_view_read_only_code_still_edits) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = mixed_state;
  screen.mount(read_only_page);
  const u64 refused = page_editor.stats().refused;
  model::Transaction tr = page_editor.state()->tr();
  tr.insert_text("X", 1);
  EXPECT(page_editor.dispatch(tr));
  EXPECT(page_editor.run(model::Command{.run = insert_y}));
  screen.act();
  EXPECT_EQ(page_editor.state()->doc->child(0)->text_content().str(), "YXAsk @Dana about it");
  EXPECT(screen.query_by_text("YXAsk"));
  EXPECT_EQ(page_editor.stats().refused - refused, 0);

  // Keys still do not edit.
  const model::StateRef edited = page_editor.state();
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  screen.key(platform::Key::Delete);
  EXPECT(page_editor.state().get() == edited.get());
  EXPECT_EQ(page_editor.stats().refused - refused, 1);
}

// ---- Composition seam

TEST(editor_view_shows_a_preedit_as_a_decoration) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = mixed_state;
  screen.mount(editor_page);
  const model::StateRef before = page_editor.state();
  const u64 rows = page_editor.stats().rows_rendered;
  EXPECT(page_editor.set_preedit(3, 3, "ni"));
  screen.act();
  ui::Element* segment = screen.get_by_text("Asnik");
  EXPECT_EQ(ui::testing::text_content(segment).str(), "Asnik ");
  EXPECT_EQ(runs_of(segment).str(), "2..4 ink 2");
  EXPECT(page_editor.state().get() == before.get());
  EXPECT_EQ(page_editor.stats().rows_rendered - rows, 1);

  // It moves with an edit before it.
  model::Transaction tr = page_editor.state()->tr();
  tr.insert_text("X", 1);
  EXPECT(page_editor.dispatch(tr));
  screen.act();
  EXPECT(screen.query_by_text("XAsnik"));

  // A preedit over the chip hides it; its segments stay.
  EXPECT(page_editor.set_preedit(6, 7, "Bo"));
  screen.act();
  EXPECT(screen.query_by_text("XAsk Bo"));
  EXPECT(screen.query_by_text("about it"));
  EXPECT(!screen.query_by_text("@Dana"));
  EditorPoint pt;
  EXPECT(page_editor.point_at(8, &pt));
  EXPECT_EQ(point_text(pt).str(), "0.0.1.1");

  page_editor.clear_preedit();
  screen.act();
  EXPECT(screen.query_by_text("XAsk"));
  EXPECT(screen.query_by_text("@Dana"));
}

// A preedit in a list item builds the list, that item and its paragraph; the other items skip.
TEST(editor_view_shows_a_preedit_in_a_nested_block) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = short_list_state;
  screen.mount(editor_page);
  const model::StateRef before = page_editor.state();
  const i32 second = item_text(before.get(), 1);  // where "Item 2" starts
  u64 built = page_editor.stats().blocks_rendered;
  EXPECT(page_editor.set_preedit(second + 2, second + 2, "ni"));
  screen.act();
  EXPECT(screen.query_by_text("Itniem 2"));
  EXPECT_EQ(runs_of(screen.get_by_text("Itniem 2")).str(), "2..4 ink 2");
  EXPECT_EQ(page_editor.stats().blocks_rendered - built, 3);
  EXPECT(screen.query_by_text("Item 1"));
  EXPECT(screen.query_by_text("Item 3"));

  built = page_editor.stats().blocks_rendered;
  EXPECT(page_editor.set_preedit(second + 2, second + 2, "nih"));
  screen.act();
  EXPECT(screen.query_by_text("Itnihem 2"));
  EXPECT_EQ(page_editor.stats().blocks_rendered - built, 3);

  built = page_editor.stats().blocks_rendered;
  page_editor.clear_preedit();
  screen.act();
  EXPECT(screen.query_by_text("Item 2"));
  EXPECT(!screen.query_by_text("Itnihem 2"));
  EXPECT_EQ(page_editor.stats().blocks_rendered - built, 3);
  EXPECT(page_editor.state().get() == before.get());
}

// ---- Registry and placer

static detail::EditorCore* page_core() { return page_editor.core.ptr(); }

// The slot registered under key, or kEditorNoSlot.
static u32 slot_of(u64 key) {
  const u32* s = page_core()->slot_of_key.find(key);
  return s ? *s : detail::kEditorNoSlot;
}

static u32 live_slots() {
  u32 n = 0;
  for (const detail::EditorBlockSlot& s : page_core()->slots) n += s.live ? 1 : 0;
  return n;
}

// The one owner holding a caret mark, or kEditorNoSlot.
static u32 caret_owner() {
  const detail::EditorCore* c = page_core();
  if (c->marked.len != 1) return detail::kEditorNoSlot;
  const detail::EditorBlockSlot& b = c->slots[c->marked[0]];
  const bool caret = b.mark_count == 1 && c->marks[b.mark_first].kind == detail::EditorMarkKind::caret;
  return caret ? c->marked[0] : detail::kEditorNoSlot;
}

// Every mounted owner has a slot that its key leads to: the list's row, each item under it and
// each item's paragraph under the item, bound to its element. Removing an item frees its owners'.
TEST(editor_registry_tracks_mounted_owners) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = short_list_state;
  screen.mount(editor_page);
  const detail::EditorCore* c = page_core();
  const model::Node* list = page_editor.state()->doc->child(0);
  REQUIRE_EQ(c->row_slots.len, 1);
  const u32 row = slot_of(c->keys[0]);
  REQUIRE(row != detail::kEditorNoSlot);
  EXPECT_EQ(c->row_slots[0], row);
  EXPECT_EQ(c->slots[row].parent, detail::kEditorNoSlot);
  EXPECT_EQ(c->slots[row].index, 0);
  EXPECT(c->slots[row].shown.node.get() == list);
  REQUIRE_EQ(c->slots[row].shown.keys.len, 3);
  for (u32 i = 0; i < 3; ++i) {
    const u32 item = slot_of(c->slots[row].shown.keys[i]);
    REQUIRE(item != detail::kEditorNoSlot);
    EXPECT_EQ(c->slots[item].parent, row);
    EXPECT(c->slots[item].shown.node.get() == list->child((i32)i));
    REQUIRE_EQ(c->slots[item].shown.keys.len, 1);
    const u32 paragraph = slot_of(c->slots[item].shown.keys[0]);
    REQUIRE(paragraph != detail::kEditorNoSlot);
    EXPECT_EQ(c->slots[paragraph].parent, item);
    EXPECT(c->slots[paragraph].shown.node.get() == list->child((i32)i)->child(0));
    String want;
    want.appendf("Item %u", i + 1);
    const ui::Element* el = c->slots[paragraph].element.get();
    EXPECTF(el && ui::testing::text_content(el).str() == want.str(), "item %u's paragraph is not bound to its element", i + 1);
  }
  EXPECT_EQ(c->slot_of_key.len, 7);
  EXPECT_EQ(live_slots(), 7);

  // Deleting item 2 frees its slot and its paragraph's; the list's row keeps its own.
  const u64 mounted = page_editor.stats().rows_mounted;
  model::Transaction tr = page_editor.state()->tr();
  const i32 start = 1 + list->content().offset_at(1);
  EXPECT(tr.delete_(start, start + list->child(1)->node_size()));
  EXPECT(page_editor.dispatch(tr));
  screen.act();
  EXPECT(!screen.query_by_text("Item 2"));
  EXPECT_EQ(page_editor.state()->doc->child(0)->child_count(), 2);
  EXPECT_EQ(c->slot_of_key.len, 5);
  EXPECT_EQ(live_slots(), 5);
  EXPECT_EQ(c->free_slots.len, 2);
  EXPECT_EQ(slot_of(c->keys[0]), row);
  EXPECT_EQ(page_editor.stats().rows_mounted - mounted, 0);
}

// Rows scrolling out free their slots and rows scrolling in take them again: after a warm-up the
// registry does not grow and the view does not allocate.
TEST(editor_registry_reuses_slots_when_rows_scroll) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = large_state;
  screen.mount(editor_page);
  detail::EditorCore* c = page_core();
  const auto scroll = [&](f64 y) {
    c->layout.scroll_to_offset(y);
    screen.act();
  };
  scroll(20000);
  scroll(0);  // warm-up
  const u32 slots_cap = c->slots.cap, free_cap = c->free_slots.cap, rows_cap = c->row_slots.cap;
  const u32 map_cap = c->slot_of_key.cap;
  const EditorStats warm = page_editor.stats();
  scroll(20000);
  EXPECT(!screen.query_by_text("Paragraph 1"));
  scroll(10000);  // rows never mounted before, none holding the caret
  scroll(20000);
  EXPECT_EQ(page_editor.stats().view_allocs - warm.view_allocs, 0);
  scroll(0);
  EXPECT(screen.query_by_text("Paragraph 1"));
  const EditorStats back = page_editor.stats();
  EXPECTF(back.rows_mounted - warm.rows_mounted > c->row_slots.len, "%llu rows mounted",
          (unsigned long long)(back.rows_mounted - warm.rows_mounted));
  // 1: the caret's row comes back with a new text element, and placing the caret builds that
  // label's line array once (text_layout reserves it; paint keeps a one-line label without one).
  // The registry and the drawn marks reuse their buffers.
  EXPECT_EQ(back.view_allocs - warm.view_allocs, 1);
  EXPECT_EQ(c->slots.cap, slots_cap);
  EXPECT_EQ(c->free_slots.cap, free_cap);
  EXPECT_EQ(c->row_slots.cap, rows_cap);
  EXPECT_EQ(c->slot_of_key.cap, map_cap);
  // Only the mounted rows hold slots, each showing its block.
  EXPECT_EQ(c->slot_of_key.len, c->row_slots.len);
  EXPECT_EQ(live_slots(), c->row_slots.len);
  EXPECT_EQ(c->slots.len - c->free_slots.len, c->row_slots.len);
  const model::Node* doc = page_editor.state()->doc.get();
  for (u32 s : c->row_slots) {
    const detail::EditorBlockSlot& b = c->slots[s];
    EXPECTF(b.index < c->keys.len && c->keys[b.index] == b.key && b.shown.node.get() == doc->child((i32)b.index),
            "slot %u does not show block %u", s, b.index);
  }
}

// The placer runs once per state change, after layout, and puts a caret mark in the mounted owner
// of the head. A range hides the caret; frames without a state change place nothing.
TEST(editor_placer_places_once_per_state_change) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = mixed_state;
  screen.mount(editor_page);
  const detail::EditorCore* c = page_core();
  EXPECT_EQ(page_editor.state()->selection.head(), 1);
  EXPECT_EQ(caret_owner(), slot_of(c->keys[0]));

  // Into the third paragraph, after "h": one run; 2 rows render, the first to drop its caret and
  // the third to draw one.
  u64 runs = c->placer_runs;
  EditorStats was = page_editor.stats();
  model::Transaction tr = page_editor.state()->tr();
  tr.set_selection(model::text_selection(page_editor.state()->doc.get(), 20));
  EXPECT(page_editor.dispatch(tr));
  screen.act();
  EXPECT_EQ(c->placer_runs - runs, 1);
  EXPECT_EQ(page_editor.stats().caret_placements - was.caret_placements, 1);
  EXPECT_EQ(page_editor.stats().rows_rendered - was.rows_rendered, 2);
  EXPECT_EQ(caret_owner(), slot_of(c->keys[2]));
  EXPECT_EQ(c->slots[slot_of(c->keys[0])].mark_count, 0);

  runs = c->placer_runs;
  for (u32 i = 0; i < 3; ++i) screen.rt.frame(screen.canvas);
  EXPECT_EQ(c->placer_runs, runs);

  // A key and a typed character: one run each.
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  was = page_editor.stats();
  screen.key(platform::Key::Right);
  EXPECT_EQ(page_editor.state()->selection.head(), 22);  // past the 2-byte character
  EXPECT_EQ(c->placer_runs - runs, 1);
  EXPECT_EQ(page_editor.stats().caret_placements - was.caret_placements, 1);
  type_at_caret(screen, box, "x");
  EXPECT_EQ(c->placer_runs - runs, 2);
  EXPECT_EQ(page_editor.stats().caret_placements - was.caret_placements, 2);
  EXPECT_EQ(caret_owner(), slot_of(c->keys[2]));

  // A range: its head's owner is found, but no caret shows; the range paints one rect in the first
  // paragraph instead.
  tr = page_editor.state()->tr();
  tr.set_selection(model::text_selection(page_editor.state()->doc.get(), 2, 4));
  EXPECT(page_editor.dispatch(tr));
  screen.act();
  EXPECT_EQ(c->placer_runs - runs, 3);
  EXPECT_EQ(page_editor.stats().caret_placements - was.caret_placements, 3);
  REQUIRE_EQ(c->marked.len, 1);
  EXPECT_EQ(c->marked[0], slot_of(c->keys[0]));
  const detail::EditorBlockSlot& first = c->slots[c->marked[0]];
  EXPECT_EQ(first.mark_count, 1);
  EXPECT(c->marks[first.mark_first].kind == detail::EditorMarkKind::partial);
  EXPECT_EQ(c->slots[slot_of(c->keys[2])].mark_count, 0);
}

// A head whose row is not mounted places nothing until the row mounts; the mount places it. In a
// list the placer looks at one node per level, not at the 2,000 items.
TEST(editor_placer_follows_mounts_and_nesting) {
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = large_state;
    screen.mount(editor_page);
    const detail::EditorCore* c = page_core();
    const model::Node* doc = page_editor.state()->doc.get();
    const i32 last = doc->content().offset_at(10001) + 1;  // where "Paragraph 10002" starts
    const u64 runs = c->placer_runs;
    const EditorStats was = page_editor.stats();
    model::Transaction tr = page_editor.state()->tr();
    tr.set_selection(model::text_selection(doc, last + 2));  // no scroll_into_view: the row stays out
    EXPECT(page_editor.dispatch(tr));
    screen.act();
    EXPECT(!screen.query_by_text("Paragraph 10002"));
    EXPECT_EQ(c->placer_runs - runs, 1);
    EXPECT_EQ(page_editor.stats().caret_placements - was.caret_placements, 0);
    EXPECT_EQ(c->marked.len, 0);

    c->layout.scroll_to_index(10001);
    screen.act();
    EXPECT(screen.query_by_text("Paragraph 10002"));
    EXPECT(c->placer_runs - runs >= 2);
    EXPECT(page_editor.stats().caret_placements - was.caret_placements >= 1);
    REQUIRE(slot_of(c->keys[10001]) != detail::kEditorNoSlot);
    EXPECT_EQ(caret_owner(), slot_of(c->keys[10001]));
  }
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = long_list_state;
    screen.mount(editor_page);
    const detail::EditorCore* c = page_core();
    const u64 runs = c->placer_runs, visits = c->place_visits;
    model::Transaction tr = page_editor.state()->tr();
    tr.set_selection(model::text_selection(page_editor.state()->doc.get(), item_text(page_editor.state().get(), 1999) + 4));
    EXPECT(page_editor.dispatch(tr));
    screen.act();
    EXPECT_EQ(c->placer_runs - runs, 1);
    // A node per level down to the paragraph, then its text for the caret's rect.
    EXPECTF(c->place_visits - visits == 4, "%llu nodes visited", (unsigned long long)(c->place_visits - visits));
    const u32 owner = caret_owner();
    REQUIRE(owner != detail::kEditorNoSlot);
    EXPECT(c->slots[owner].shown.node.get() == page_editor.state()->doc->child(0)->child(1999)->child(0));
  }
}

// ---- Caret

static EditorViewProps caret_props;
static ui::Node* caret_page() {
  page_editor = use_editor(page_init);
  return editor_view(page_editor, caret_props);
}

// Phases of 500 ms that stop after 5,250 ms: 10 blinks, the same on every OS (the platform's
// defaults differ).
static EditorViewProps caret_options(f32 width = 1) {
  return {.classes = "h-[480px] w-[640px]", .caret_blink_ms = 500, .caret_blink_stop_ms = 5250, .caret_width = width};
}

// An empty paragraph, then six spaces: a caret in the spaces has no glyph ink around it and stays
// off the view's edges (positions 3 to 9).
static void spaces_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  blocks.push(paragraph->create());
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "      ").get()));
}
static model::StateRef spaces_state() { return document_state(spaces_blocks); }

static void ask_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) { blocks.push(ask_paragraph(schema)); }
static model::StateRef ask_state() { return document_state(ask_blocks); }

// The caret's color: bg-foreground in the light theme.
static const Color caret_ink = rgb(0x09090B);

// Puts a cursor at head through a transaction; the caller runs the frames.
static void move_caret(i32 head) {
  model::Transaction tr = page_editor.state()->tr();
  tr.set_selection(model::text_selection(page_editor.state()->doc.get(), head));
  EXPECT(page_editor.dispatch(tr));
}

// The selection's colors in the light theme: selection while the view has the focus, muted
// without it.
static const Color sel_ink = rgb(0xBED0F6), sel_blurred = rgb(0xF4F4F5);

// Selects from anchor to head through a transaction; the caller runs the frames.
static void select_range(i32 anchor, i32 head) {
  model::Transaction tr = page_editor.state()->tr();
  tr.set_selection(model::text_selection(page_editor.state()->doc.get(), anchor, head));
  EXPECT(page_editor.dispatch(tr));
}

// A window coordinate in whole px.
static i32 whole(f32 v) { return (i32)floorf(v + 0.5f); }

// The head's caret mark as its owner drew it, or null.
static const detail::EditorMark* drawn_caret() {
  const detail::EditorCore* c = page_core();
  if (c->head_slot == detail::kEditorNoSlot) return nullptr;
  const detail::EditorBlockSlot& b = c->slots[c->head_slot];
  return b.drawn.len && b.drawn[0].kind == detail::EditorMarkKind::caret ? &b.drawn[0] : nullptr;
}

// The element of the textblock showing the head.
static ui::Element* head_owner() {
  const detail::EditorCore* c = page_core();
  return c->head_slot == detail::kEditorNoSlot ? nullptr : c->slots[c->head_slot].element.get();
}

// Child n of a textblock's element of the given kind: its text segments, or its chips.
static ui::Element* child_of(ui::Element* el, u32 n, bool text) {
  for (ui::Element* k = el ? el->first : nullptr; k; k = k->next)
    if ((k->tag == ui::Tag::Text) == text && n-- == 0) return k;
  return nullptr;
}

// The caret's x is the layout's: the segment's place plus text_caret_rect's x, in whole px, and it
// is one line box tall. coords_at_pos gives the same rect at the head and the chip's right edge
// after the chip.
TEST(editor_caret_rect_from_layout) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = mixed_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  move_caret(7);  // " |about it"
  screen.act();
  EditorPoint pt;
  REQUIRE(page_editor.point_at(7, &pt));
  EXPECT_EQ(point_text(pt).str(), "0.0.1.1");
  ui::Element* owner = head_owner();
  ui::Element* seg = child_of(owner, 1, true);
  ui::Element* chip = child_of(owner, 0, false);
  REQUIRE(seg && chip);
  const text::TextLayout* t = screen.rt.text_of(seg);
  REQUIRE(t);
  const Rect view = screen.box(screen.get_by_role(ui::Role::Textbox, "Editor"));
  const f32 x = screen.box(seg).x0 - view.x0 + text::text_caret_rect(t, {1, false}).x0;
  const Rect caret = page_editor.caret_box();
  EXPECT_EQ(caret.x0, floorf(x + 0.5f));
  EXPECT_EQ(caret.x1 - caret.x0, 1.0f);
  EXPECT_EQ(caret.y0, floorf(screen.box(seg).y0 - view.y0 + 0.5f));  // the segment's one line
  EXPECT_EQ(caret.y1 - caret.y0, t->line_height);
  EXPECT_EQ(t->line_height, 24.0f);
  EXPECT(screen.box(chip).x1 - view.x0 <= caret.x0);
  EXPECT_EQ(page_editor.coords_at_pos(7), caret);
  EXPECT_EQ(page_editor.coords_at_pos(6).x0, floorf(screen.box(chip).x1 - view.x0 + 0.5f));
  EXPECT_EQ(page_editor.coords_at_pos(16), Rect{});  // between blocks
}

// "Launch notes" as a heading (positions 1 to 13), then "Ask about the launch plan" with "launch
// plan" strong (15 to 40, the strong run from 29).
static void advances_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* heading = schema->node_type("heading");
  Array<model::NodeRef> parts;
  parts.push(model::text_node(schema, "Launch notes"));
  blocks.push(textblock(heading, model::attrs(heading, "level", 1).get(), parts));
  parts.clear();
  parts.push(model::text_node(schema, "Ask about the "));
  parts.push(marked(schema, "launch plan", "strong"));
  blocks.push(textblock(schema->node_type("paragraph"), nullptr, parts));
}
static model::StateRef advances_state() { return document_state(advances_blocks); }

// The caret follows each segment's advances: in the heading's larger semibold text and across the
// strong run, it stands at the segment's place plus text_caret_rect's x in whole window px, one
// line box of that text tall (32 px in the heading, 24 in the paragraph). Once strong renders as a
// bold run, the stops in it move with the layout and this test holds as it is.
TEST(editor_caret_follows_advances) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = advances_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  const Rect view = screen.box(screen.get_by_role(ui::Role::Textbox, "Editor"));
  struct Stop {
    i32 pos;
    u32 byte;
    f32 line;
  };
  // "|Launch", "Launch| notes", "notes|", "|Ask", "lau|nch plan", "plan|"
  const Stop stops[] = {{1, 0, 32}, {7, 6, 32}, {13, 12, 32}, {15, 0, 24}, {32, 17, 24}, {40, 25, 24}};
  for (const Stop& s : stops) {
    move_caret(s.pos);
    screen.act();
    ui::Element* seg = child_of(head_owner(), 0, true);
    REQUIRE(seg);
    const text::TextLayout* t = screen.rt.text_of(seg);
    REQUIRE(t);
    const Rect box = screen.box(seg), caret = page_editor.caret_box();
    const f32 x = box.x0 + text::text_caret_rect(t, {s.byte, false}).x0;
    EXPECTF(caret.x0 == floorf(x + 0.5f) - view.x0, "at %d: caret x %g, layout x %g", s.pos, caret.x0, x - view.x0);
    EXPECT_EQ(caret.y0, floorf(box.y0 + 0.5f) - view.y0);
    EXPECT_EQ(t->line_height, s.line);
    EXPECT_EQ(caret.y1 - caret.y0, s.line);
  }
}

// Enter at P's end: the caret stands at the new empty paragraph's left edge, one line box tall.
TEST(editor_caret_empty_paragraph) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = mixed_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(15);
  screen.act();
  screen.key(platform::Key::Enter);
  REQUIRE_EQ(page_editor.state()->selection.head(), 17);
  REQUIRE_EQ(page_editor.state()->doc->child(1)->content_size(), 0);
  ui::Element* owner = head_owner();
  ui::Element* text = child_of(owner, 0, true);
  REQUIRE(owner && text);
  const Rect row = screen.box(owner), line = screen.box(text), view = screen.box(box);
  const Rect caret = page_editor.caret_box();
  EXPECT_EQ(caret.x0, row.x0 - view.x0);
  EXPECT_EQ(caret.y0, floorf(line.y0 + 0.5f) - view.y0);  // the empty line's top, in whole window px
  EXPECT_EQ(caret.y1 - caret.y0, 24.0f);
  EXPECT(row.y0 - view.y0 >= 24);  // below P
  const detail::EditorMark* m = drawn_caret();
  EXPECT(m && m->bound && !m->hidden);
}

// "One" and a hard break: the caret after the break stands at x 0 on the second line. The click
// that types focuses the editor, not the list it scrolls with, so the caret shows.
TEST(editor_caret_after_hard_break) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = notes_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.type(box, "One");
  EXPECT(screen.doc.focus == box);
  screen.key(platform::Key::Enter, platform::ModShift);
  REQUIRE_EQ(page_editor.state()->selection.head(), 5);
  REQUIRE_EQ(page_editor.state()->doc->child(0)->child_count(), 2);  // "One" and the break
  ui::Element* owner = head_owner();
  ui::Element* text = child_of(owner, 0, true);
  REQUIRE(owner && text);
  const Rect row = screen.box(owner), lines = screen.box(text), view = screen.box(box);
  const Rect caret = page_editor.caret_box();
  EXPECT_EQ(lines.y1 - lines.y0, 48.0f);  // two lines
  EXPECT_EQ(caret.x0, row.x0 - view.x0);
  EXPECT_EQ(caret.y0, floorf(lines.y0 + 24 + 0.5f) - view.y0);  // the second line's top
  EXPECT_EQ(caret.y1 - caret.y0, 24.0f);
  const detail::EditorMark* m = drawn_caret();
  EXPECT(m && m->bound && !m->hidden);
}

// Blur hides the caret by moving its fill out of its box: no caret pixel in the next frame and no
// render. Focus shows it again.
TEST(editor_caret_hidden_on_blur) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = spaces_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(6);  // after the third space
  screen.act();
  const Rect view = screen.box(box), caret = page_editor.caret_box();
  REQUIRE(!caret.empty());
  const i32 x = (i32)(view.x0 + caret.x0), y = (i32)(view.y0 + (caret.y0 + caret.y1) * 0.5f);
  const Color paper = screen.pixel(600, y);
  EXPECT_EQ(screen.pixel(x, y), caret_ink);
  const EditorStats was = page_editor.stats();
  screen.blur();
  EXPECT_EQ(screen.pixel(x, y), paper);
  EXPECT(drawn_caret() && drawn_caret()->hidden);
  EXPECT_EQ(page_editor.caret_box(), caret);  // where it would show
  screen.focus(box);
  EXPECT_EQ(screen.pixel(x, y), caret_ink);
  const EditorStats back = page_editor.stats();
  EXPECT_EQ(back.mark_translates - was.mark_translates, 2);  // the fill out, then in
  EXPECT_EQ(back.mark_renders - was.mark_renders, 0);
  EXPECT_EQ(back.rows_rendered - was.rows_rendered, 0);
  EXPECT_EQ(back.caret_placements - was.caret_placements, 0);
}

// A blink moves the caret's fill in or out of its box: per phase one translate and a repaint of the
// caret's 3 x 26 px (a 1 x 24 px caret and a px of antialiasing around it), without a render,
// layout or allocation. The caret stops blinking at the stop time, shown. Moves at one instant
// keep the armed timer: only the first move after the stop arms it.
TEST(editor_caret_blink_paint_only) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = large_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  const i32 p2 = page_editor.state()->doc->content().offset_at(1) + 1;  // "Paragraph 2"
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(p2 + 4);  // "Para|graph 2", off the view's edges
  screen.act();
  // The first repaint of the paragraph's text under a partial damage builds its positioned glyph
  // cache (the text painter's, once per text element): a blur and a focus repaint it here, at the
  // same instant, so the phases below keep the move's start.
  screen.blur();
  screen.focus(box);
  detail::EditorCore* c = page_core();
  REQUIRE(c->blink_armed);
  const EditorStats was = page_editor.stats();
  for (u32 i = 1; i <= 10; ++i) {
    const u64 frame = screen.doc.frame;
    screen.advance(500);
    const ui::FrameStats& st = screen.rt.stats;
    EXPECTF(screen.doc.frame - frame == 1 && st.render.rendered == 0 && st.layout.runs == 0 && st.allocs == 0 &&
                st.paint.damage_px == 78,
            "phase %u: %llu frames, %u renders, %llu layout runs, %llu allocations, %llu px", i,
            (unsigned long long)(screen.doc.frame - frame), st.render.rendered, (unsigned long long)st.layout.runs,
            (unsigned long long)st.allocs, (unsigned long long)st.paint.damage_px);
    const detail::EditorMark* m = drawn_caret();
    EXPECTF(m && m->hidden == (i % 2 == 1), "phase %u", i);
  }
  const EditorStats blinked = page_editor.stats();
  EXPECT_EQ(blinked.caret_blinks - was.caret_blinks, 10);
  EXPECT_EQ(blinked.mark_translates - was.mark_translates, 10);
  EXPECT_EQ(blinked.mark_renders - was.mark_renders, 0);
  EXPECT_EQ(blinked.rows_rendered - was.rows_rendered, 0);
  EXPECT_EQ(blinked.view_allocs - was.view_allocs, 0);

  // 5,250 ms: the timer runs once more, changes nothing and stays unarmed.
  screen.advance(250);
  EXPECT(!c->blink_armed);
  screen.advance(5000);
  EXPECT_EQ(page_editor.stats().caret_blinks, blinked.caret_blinks);
  EXPECT(drawn_caret() && !drawn_caret()->hidden);

  // 100 moves at one instant: the first arms the timer again, the others keep it; nothing allocates.
  move_caret(p2 + 5);
  settle(screen);
  REQUIRE(c->blink_armed);
  const ui::TimerId armed = c->blink_timer;
  const EditorStats moved = page_editor.stats();
  u64 frame_allocs = 0;
  for (u32 i = 0; i < 100; ++i) {
    move_caret(p2 + 4 + (i32)(i & 1));
    frame_allocs += settle(screen).allocs;
  }
  const EditorStats after = page_editor.stats();
  EXPECT(c->blink_timer.index == armed.index && c->blink_timer.gen == armed.gen);
  EXPECT_EQ(after.caret_placements - moved.caret_placements, 100);
  EXPECT_EQ(after.mark_translates - moved.mark_translates, 200);
  EXPECT_EQ(after.rows_rendered - moved.rows_rendered, 0);
  EXPECT_EQ(after.view_allocs - moved.view_allocs, 0);
  EXPECT_EQ(frame_allocs, 0);
}

// Moves cost what the design's table says. Inside a paragraph: the caret's two elements translate
// (no row, block or mark renders), repainting the old and the new 3 x 26 px. A line up at the same
// x: one 3 x 50 px band. Into the next paragraph: 2 rows. Between list items: 0 rows, 2 blocks.
// After a warm-up of the same moves (a paragraph's first repaint builds its text's positioned glyph
// cache), neither the view nor the frames allocate.
TEST(editor_caret_move_two_rows_zero_allocs) {
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = large_state;
    caret_props = caret_options();
    screen.mount(caret_page);
    // "Paragraph 2", a hard break and "Paragraph 2" again: two lines with the same stops.
    const i32 p2 = page_editor.state()->doc->content().offset_at(1) + 1;
    model::Transaction tr = page_editor.state()->tr();
    EXPECT(tr.insert(p2 + 11, page_editor.state()->schema()->node_type("hard_break")->create().get()));
    tr.insert_text("Paragraph 2", p2 + 12);
    EXPECT(page_editor.dispatch(tr));
    screen.act();
    const i32 p3 = page_editor.state()->doc->content().offset_at(2) + 1;  // "Paragraph 3"
    ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
    screen.focus(box);
    for (u32 round = 0; round < 2; ++round) {
      const bool check = round == 1;  // the first round warms up
      move_caret(p2 + 16);  // line 2: "Para|graph 2"
      settle(screen);
      EditorStats was = page_editor.stats();
      ui::Event right{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::Right};
      screen.dispatch(right);
      FrameWork w = settle(screen);
      EditorStats now = page_editor.stats();
      EXPECT_EQ(page_editor.state()->selection.head(), p2 + 17);
      if (check) {
        EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
        EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 0);
        EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
        EXPECT_EQ(now.mark_translates - was.mark_translates, 2);
        EXPECT_EQ(now.caret_placements - was.caret_placements, 1);
        EXPECT_EQ(w.rendered, 1);  // the placer, which has no children
        EXPECT_EQ(w.layout_runs, 0);
        EXPECT_EQ(w.damage_px, 156);
        EXPECT_EQ(now.view_allocs - was.view_allocs, 0);
        EXPECT_EQ(w.allocs, 0);
      }
      was = now;
      move_caret(p2 + 5);  // a line up: "Parag|raph 2", the same x
      w = settle(screen);
      now = page_editor.stats();
      if (check) {
        EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
        EXPECT_EQ(now.mark_translates - was.mark_translates, 2);
        EXPECT_EQ(w.damage_px, 150);
        EXPECT_EQ(now.view_allocs - was.view_allocs, 0);
        EXPECT_EQ(w.allocs, 0);
      }
      was = now;
      move_caret(p3 + 5);  // into the next paragraph
      w = settle(screen);
      now = page_editor.stats();
      EXPECT(drawn_caret() && !drawn_caret()->hidden);
      if (check) {
        EXPECT_EQ(now.rows_rendered - was.rows_rendered, 2);  // one drops its caret, one draws it
        EXPECT_EQ(now.mark_renders - was.mark_renders, 1);
        EXPECT_EQ(now.view_allocs - was.view_allocs, 0);
        EXPECT_EQ(w.allocs, 0);
      }
    }
  }
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = short_list_state;
    caret_props = caret_options();
    screen.mount(caret_page);
    screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
    const i32 item1 = item_text(page_editor.state().get(), 0), item2 = item_text(page_editor.state().get(), 1);
    for (u32 round = 0; round < 2; ++round) {
      move_caret(item1 + 2);
      settle(screen);
      const EditorStats was = page_editor.stats();
      move_caret(item2 + 2);
      const FrameWork w = settle(screen);
      const EditorStats now = page_editor.stats();
      EXPECT(drawn_caret() && !drawn_caret()->hidden);
      if (round == 1) {
        EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
        EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 2);  // the two items' paragraphs
        EXPECT_EQ(now.view_allocs - was.view_allocs, 0);
        EXPECT_EQ(w.allocs, 0);
      }
    }
  }
}

// The caret's clip pair paints exactly its rect: a 3 px caret after the third of six spaces colors
// its center column, not the columns 3 px to either side. One space right moves it by translates
// (no row or mark renders): the old column clears and the new one colors. A blink-off frame shows
// no caret pixel. A selection rect's clip pair paints exactly its rect too.
TEST(editor_clip_pair_paints_exact_rect) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = spaces_state;
  caret_props = caret_options(3);
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(6);
  screen.act();
  const Rect view = screen.box(box), caret = page_editor.caret_box();
  REQUIRE_EQ(caret.x1 - caret.x0, 3.0f);
  const i32 x = (i32)(view.x0 + caret.x0) + 1, y = (i32)(view.y0 + (caret.y0 + caret.y1) * 0.5f);
  const Color paper = screen.pixel(600, y);
  EXPECT(paper != caret_ink);
  EXPECT_EQ(screen.pixel(x, y), caret_ink);
  EXPECT_EQ(screen.pixel(x - 3, y), paper);
  EXPECT_EQ(screen.pixel(x + 3, y), paper);

  const EditorStats was = page_editor.stats();
  move_caret(7);
  const FrameWork w = settle(screen);
  const EditorStats now = page_editor.stats();
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  EXPECT_EQ(now.mark_translates - was.mark_translates, 2);
  EXPECT_EQ(w.rendered, 1);  // the placer
  const i32 x2 = (i32)(view.x0 + page_editor.caret_box().x0) + 1;
  EXPECT(x2 - x >= 3);  // a space is wider than the caret
  EXPECT_EQ(screen.pixel(x, y), paper);
  EXPECT_EQ(screen.pixel(x2, y), caret_ink);

  screen.advance(500);  // the blink's first off phase
  EXPECT(drawn_caret() && drawn_caret()->hidden);
  EXPECT_EQ(screen.pixel(x2, y), paper);

  // A range over the third and fourth spaces (5 to 7) paints one rect: the px 1 px inside its
  // corners take the selection's color, the px 2 px outside its edges keep the paper.
  select_range(5, 7);
  settle(screen);
  const detail::EditorCore* c = page_core();
  REQUIRE(c->head_slot != detail::kEditorNoSlot);
  const detail::EditorBlockSlot& b = c->slots[c->head_slot];
  REQUIRE_EQ(b.drawn.len, 1);
  const detail::EditorMark& m = b.drawn[0];
  REQUIRE(m.kind == detail::EditorMarkKind::partial);
  const Rect ob = screen.box(b.element.get());
  const i32 x0 = whole(ob.x0 + m.x0), x1 = whole(ob.x0 + m.x1), y0 = whole(ob.y0 + m.y0), y1 = whole(ob.y0 + m.y1);
  const i32 xm = (x0 + x1) / 2, ym = (y0 + y1) / 2;
  EXPECT(x1 - x0 >= 6 && y1 - y0 == 24);  // two spaces, one line
  EXPECT_EQ(screen.pixel(x0 + 1, y0 + 1), sel_ink);
  EXPECT_EQ(screen.pixel(x1 - 2, y0 + 1), sel_ink);
  EXPECT_EQ(screen.pixel(x0 + 1, y1 - 2), sel_ink);
  EXPECT_EQ(screen.pixel(x1 - 2, y1 - 2), sel_ink);
  EXPECT_EQ(screen.pixel(x0 - 2, ym), paper);
  EXPECT_EQ(screen.pixel(x1 + 1, ym), paper);
  EXPECT_EQ(screen.pixel(xm, y0 - 2), paper);
  EXPECT_EQ(screen.pixel(xm, y1 + 1), paper);
}

// ---- Moves

// "e" with a combining acute accent (3 bytes), then the family emoji (three people and two joiners,
// 18 bytes): the paragraph's stops are 1, 4 and 22.
static void grapheme_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Str text = "e\xCC\x81\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7";
  blocks.push(schema->node_type("paragraph")->create_with(nullptr, model::text_node(schema, text).get()));
}
static model::StateRef grapheme_state() { return document_state(grapheme_blocks); }

// Where the layout puts a caret before byte `byte` of the head's text segment `segment` (the first
// by default): the view's box, whole px.
static f32 layout_caret_x(ui::testing::Screen& screen, u32 byte, u32 segment = 0) {
  ui::Element* seg = child_of(head_owner(), segment, true);
  const text::TextLayout* t = seg ? screen.rt.text_of(seg) : nullptr;
  if (!t) return -1;
  const Rect view = screen.box(screen.get_by_role(ui::Role::Textbox, "Editor"));
  return floorf(screen.box(seg).x0 - view.x0 + text::text_caret_rect(t, {byte, false}).x0 + 0.5f);
}

// Right and Left step over a grapheme cluster in one move: "e" with its accent, then the whole
// family. The caret stands at the cluster's edge in the layout.
TEST(editor_right_one_grapheme) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = grapheme_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  move_caret(1);
  screen.act();
  const platform::Key keys[] = {platform::Key::Right, platform::Key::Right, platform::Key::Left, platform::Key::Left};
  const i32 stops[] = {4, 22, 4, 1};
  for (u32 i = 0; i < IW_COUNT(keys); ++i) {
    screen.key(keys[i]);
    const i32 head = page_editor.state()->selection.head();
    const f32 x = layout_caret_x(screen, (u32)(head - 1)), at = page_editor.caret_box().x0;
    EXPECTF(head == stops[i], "key %u: head %d, not %d", i, head, stops[i]);
    EXPECTF(at == x, "key %u: the caret at %g, the layout's edge at %g", i, at, x);
  }
}

// Right steps over the chip in one move. Before it the caret stands at the chip's left edge (the
// space before the chip keeps its width, it does not hang), after it at its right edge.
TEST(editor_right_skips_chip) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = ask_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(5);  // "Ask |@Dana"
  screen.act();
  ui::Element* chip = child_of(head_owner(), 0, false);
  REQUIRE(chip);
  const Rect view = screen.box(box), cb = screen.box(chip);
  EXPECT_EQ(page_editor.coords_at_pos(5).x0, floorf(cb.x0 - view.x0 + 0.5f));
  EXPECT_EQ(page_editor.coords_at_pos(6).x0, floorf(cb.x1 - view.x0 + 0.5f));
  EXPECT_EQ(page_editor.caret_box(), page_editor.coords_at_pos(5));
  screen.key(platform::Key::Right);
  EXPECT_EQ(page_editor.state()->selection.head(), 6);
  EXPECT_EQ(page_editor.caret_box(), page_editor.coords_at_pos(6));
  screen.key(platform::Key::Left);
  EXPECT_EQ(page_editor.state()->selection.head(), 5);
  EXPECT_EQ(page_editor.caret_box(), page_editor.coords_at_pos(5));
}

// The keymap a test plugin runs keys through (null: none).
static const model::Keymap* word_keymap;
static bool word_keys(const model::Plugin*, model::ViewLike& view, const model::KeyEvent& e) {
  return word_keymap && model::keymap_handle(*word_keymap, view, e);
}
static model::StateRef word_state() {
  model::PluginRef plugins[] = {
      model::blocks_plugin({.base_keymap = false}), model::history_plugin(), model::mention_plugin(),
      model::plugin_create({.name = "words", .priority = 200, .props = {.handle_key_down = word_keys}})};
  return state_of({plugins, IW_COUNT(plugins)}, ask_blocks);
}

// Word moves from 1 in P, on every OS: the pc keymap's Ctrl+Right and the macOS keymap's
// Option+Right stop where the platform's style says (Windows: before the next word, 5, 7, 13;
// others: after the word, 4, 6, 12), and a keymap naming the style gets it. The chip is a word of
// its own. The caret draws at each stop.
TEST(editor_word_moves_per_platform) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = word_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  model::Keymap pc, mac, styles;
  REQUIRE(pc.build(model::pc_base_keymap(), nullptr, false));
  REQUIRE(mac.build(model::mac_base_keymap(), nullptr, true));
  static const model::KeyBinding style_keys[] = {
      {"Ctrl-ArrowRight", model::arrow(1, model::StepUnit::Word, false, model::WordStyle::Start)},
      {"Alt-ArrowRight", model::arrow(1, model::StepUnit::Word, false, model::WordStyle::End)}};
  REQUIRE(styles.build({style_keys, IW_COUNT(style_keys)}, nullptr, false));
  static const i32 start_stops[] = {5, 7, 13}, end_stops[] = {4, 6, 12};
  const i32* platform_stops = model::kDefaultWordStyle == model::WordStyle::Start ? start_stops : end_stops;
  struct Case {
    const char* name;
    const model::Keymap* keymap;
    u8 mods;
    const i32* stops;
  };
  const Case cases[] = {{"pc", &pc, platform::ModCtrl, platform_stops},
                        {"mac", &mac, platform::ModAlt, platform_stops},
                        {"start", &styles, platform::ModCtrl, start_stops},
                        {"end", &styles, platform::ModAlt, end_stops}};
  for (const Case& k : cases) {
    word_keymap = k.keymap;
    move_caret(1);
    screen.act();
    for (u32 i = 0; i < 3; ++i) {
      screen.key(platform::Key::Right, k.mods);
      const i32 head = page_editor.state()->selection.head();
      EXPECTF(head == k.stops[i], "%s keymap, move %u: head %d, not %d", k.name, i + 1, head, k.stops[i]);
      EXPECTF(page_editor.caret_box() == page_editor.coords_at_pos(head), "%s keymap, move %u", k.name, i + 1);
    }
  }
  word_keymap = nullptr;
}

// P wrapped after the chip (" about it" moves whole to line 2). End from 2 goes to 6 at the end of
// line 1, after the chip, reading P's 3 items ("Ask ", the chip, " about it"); Home from 10 goes to
// 6 at the start of line 2. The head keeps the side End gave it, so Home from there goes to 1; an
// arrow forgets it.
TEST(editor_home_end_visual_line) {
  // The view leaves 4 px after the chip on line 1: measured in a wide one.
  static String classes;
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = ask_state;
    caret_props = caret_options();
    screen.mount(caret_page);
    screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
    move_caret(2);
    screen.act();
    ui::Element* owner = head_owner();
    ui::Element* chip = child_of(owner, 0, false);
    REQUIRE(owner && chip);
    const Rect view = screen.box(screen.get_by_role(ui::Role::Textbox, "Editor"));
    const f32 width = screen.box(chip).x1 - view.x0 + (view.x1 - screen.box(owner).x1) + 4;
    classes.clear();
    classes.appendf("h-[480px] w-[%dpx]", (int)ceilf(width));
  }
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = ask_state;
  caret_props = caret_options();
  caret_props.classes = classes.str();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(2);
  screen.act();
  ui::Element* owner = head_owner();
  ui::Element* chip = child_of(owner, 0, false);
  ui::Element* tail = child_of(owner, 1, true);
  REQUIRE(owner && chip && tail);
  const Rect view = screen.box(box), cb = screen.box(chip);
  const Rect line1 = page_editor.coords_at_pos(2), line2 = page_editor.coords_at_pos(6);
  REQUIRE(screen.box(tail).y0 >= cb.y1 - 1 && screen.rt.text_of(tail)->lines.len == 1);
  REQUIRE(line2.y0 > line1.y0);

  const u64 scans = page_editor.stats().line_scans;
  screen.key(platform::Key::End);
  EXPECT_EQ(page_editor.state()->selection.head(), 6);
  const Rect end = page_editor.caret_box();
  EXPECT_EQ(end.x0, floorf(cb.x1 - view.x0 + 0.5f));
  EXPECT_EQ(end.y0, floorf(cb.y0 - view.y0 + 0.5f));
  EXPECT(end.y0 < line2.y0);
  EXPECT_EQ(page_editor.stats().line_scans - scans, 3);

  screen.key(platform::Key::Right);
  screen.key(platform::Key::Left);
  EXPECT_EQ(page_editor.state()->selection.head(), 6);
  EXPECT_EQ(page_editor.caret_box(), line2);
  screen.key(platform::Key::End);
  EXPECT_EQ(page_editor.state()->selection.head(), 15);

  move_caret(10);
  screen.act();
  screen.key(platform::Key::Home);
  EXPECT_EQ(page_editor.state()->selection.head(), 6);
  EXPECT_EQ(page_editor.caret_box(), line2);

  move_caret(2);
  screen.act();
  screen.key(platform::Key::End);
  screen.key(platform::Key::Home);
  EXPECT_EQ(page_editor.state()->selection.head(), 1);
}

// A wraps to several lines, B is empty and C long.
static void goal_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  const char* nato = "Alfa Bravo Charlie Delta Echo Foxtrot Golf Hotel India Juliett Kilo Lima Mike November Oscar Papa "
                     "Quebec Romeo Sierra Tango Uniform Victor Whiskey Xray Yankee Zulu";
  String a;
  a.appendf("%s %s", nato, nato);
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, a.str()).get()));
  blocks.push(paragraph->create());
  const Str c = "one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen "
                "seventeen eighteen nineteen twenty";
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, c).get()));
}
static model::StateRef goal_state() { return document_state(goal_blocks); }

// The position in [from, to] whose caret shows on the line at y nearest to x (the view's box), and
// its distance; -1 when none shows on that line.
static i32 nearest_stop(i32 from, i32 to, f32 x, f32 y, f32* dist) {
  i32 best = -1;
  for (i32 p = from; p <= to; ++p) {
    const Rect r = page_editor.coords_at_pos(p);
    if (r.empty() || r.y0 != y) continue;
    const f32 d = fabsf(r.x0 - x);
    if (best < 0 || d < *dist) {
      best = p;
      *dist = d;
    }
  }
  return best;
}

// Down from x 300 on A's first line goes line by line to the stop nearest that x, reading two of
// A's lines each time (the one it leaves and the one it enters); then to the empty B at its left
// edge, and on to C's first line near x 300 again. Up comes back the same way, and Shift+Down
// extends from where it starts.
TEST(editor_updown_goal_x) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = goal_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  const model::StateRef first = page_editor.state();
  const model::Node* d = first->doc.get();
  const i32 a_end = 1 + d->child(0)->content_size();
  const i32 b = d->content().offset_at(1) + 1;
  const i32 c_start = d->content().offset_at(2) + 1, c_end = c_start + d->child(2)->content_size();
  const f32 top = page_editor.coords_at_pos(1).y0;
  i32 start = -1;
  for (i32 p = 1; p <= a_end && start < 0; ++p) {
    const Rect r = page_editor.coords_at_pos(p);
    if (r.y0 == top && r.x0 >= 300) start = p;
  }
  REQUIRE(start > 0);
  move_caret(start);
  screen.act();
  const f32 goal = page_editor.caret_box().x0;
  ui::Element* a_text = child_of(head_owner(), 0, true);
  REQUIRE(a_text && screen.rt.text_of(a_text));
  const u32 a_lines = screen.rt.text_of(a_text)->lines.len;
  REQUIRE(a_lines >= 3);

  i32 a_last = start;
  for (u32 line = 1; line < a_lines; ++line) {
    const u64 scans = page_editor.stats().line_scans;
    screen.key(platform::Key::Down);
    const Rect caret = page_editor.caret_box();
    const f32 y = top + 24.0f * (f32)line;
    f32 dist = 0;
    const i32 near = nearest_stop(1, a_end, goal, y, &dist);
    const u64 read = page_editor.stats().line_scans - scans;
    EXPECTF(caret.y0 == y && near > 0 && fabsf(caret.x0 - goal) <= dist + 1,
            "line %u: the caret at (%g, %g), a stop %g px from %g", line, caret.x0, caret.y0, dist, goal);
    EXPECTF(read == 2, "line %u: %llu items read", line, (unsigned long long)read);
    a_last = page_editor.state()->selection.head();
  }

  screen.key(platform::Key::Down);
  EXPECT_EQ(page_editor.state()->selection.head(), b);
  EXPECT_EQ(page_editor.caret_box().x0, screen.box(head_owner()).x0 - screen.box(box).x0);
  screen.key(platform::Key::Down);
  const i32 c_head = page_editor.state()->selection.head();
  const f32 c_top = page_editor.coords_at_pos(c_start).y0;
  f32 dist = 0;
  REQUIRE(nearest_stop(c_start, c_end, goal, c_top, &dist) > 0 && dist < 12);
  EXPECT(c_head > c_start && c_head <= c_end);
  EXPECT_EQ(page_editor.caret_box().y0, c_top);
  EXPECT(fabsf(page_editor.caret_box().x0 - goal) <= dist + 1);

  screen.key(platform::Key::Up);
  EXPECT_EQ(page_editor.state()->selection.head(), b);
  screen.key(platform::Key::Up);
  EXPECT_EQ(page_editor.state()->selection.head(), a_last);
  screen.key(platform::Key::Down, platform::ModShift);
  screen.key(platform::Key::Down, platform::ModShift);
  const model::StateRef s = page_editor.state();
  EXPECT_EQ(s->selection.anchor(), a_last);
  EXPECT_EQ(s->selection.head(), c_head);
}

static model::StateRef page_keys_state() {
  static const model::KeyBinding keys[] = {{"PageDown", model::Command{.run = count_high}}};
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(),
                                model::keymap_plugin({keys, IW_COUNT(keys)}, {.name = "pages", .priority = 200})};
  return state_of({plugins, IW_COUNT(plugins)}, large_blocks);
}

// PageDown scrolls the list by the viewport less a line, and the caret lands where it stood on
// screen: the same x (after "Para" again) and y within half a row, in one transaction that reads the
// landing paragraph's one line. Shift+PageDown extends from the anchor. A plugin binding PageDown
// takes the key.
TEST(editor_page_down) {
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = large_state;
    caret_props = caret_options();
    screen.mount(caret_page);
    screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
    const i32 p3 = page_editor.state()->doc->content().offset_at(2) + 1;  // "Paragraph 3"
    move_caret(p3 + 4);  // "Para|graph 3"
    screen.act();
    const ui::VirtualListHandle list = page_core()->layout;
    const f64 step = max<f64>(24, list.viewport_height() - 24);
    const Rect was = page_editor.caret_box();
    const EditorStats before = page_editor.stats();
    screen.key(platform::Key::PageDown);
    const model::StateRef s = page_editor.state();
    const i32 head = s->selection.head();
    const model::IndexOffset at = s->doc->content().find_index(head);
    EXPECT(at.index > 2);
    EXPECT_EQ(head, at.offset + 1 + 4);
    EXPECT_EQ(list.scroll_offset(), step);
    const Rect now = page_editor.caret_box();
    const f32 moved = fabsf((now.y0 + now.y1) - (was.y0 + was.y1)) * 0.5f;
    EXPECT_EQ(now.x0, was.x0);
    EXPECTF(moved <= list.row_height((u32)at.index) * 0.5f + 1, "the caret moved %g px on screen", moved);
    const EditorStats after = page_editor.stats();
    EXPECT_EQ(after.transactions - before.transactions, 1);
    EXPECT_EQ(after.line_scans - before.line_scans, 1);

    screen.key(platform::Key::PageDown, platform::ModShift);
    const model::StateRef s2 = page_editor.state();
    const model::IndexOffset at2 = s2->doc->content().find_index(s2->selection.head());
    EXPECT_EQ(s2->selection.anchor(), head);
    EXPECT(at2.index > at.index);
    EXPECT_EQ(s2->selection.head(), at2.offset + 1 + 4);
    EXPECT_EQ(list.scroll_offset(), 2 * step);
  }
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = page_keys_state;
    caret_props = caret_options();
    screen.mount(caret_page);
    screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
    const i32 p3 = page_editor.state()->doc->content().offset_at(2) + 1;
    move_caret(p3 + 4);
    screen.act();
    high_calls = 0;
    screen.key(platform::Key::PageDown);
    EXPECT_EQ(high_calls, 1);
    EXPECT_EQ(page_core()->layout.scroll_offset(), 0.0);
    EXPECT_EQ(page_editor.state()->selection.head(), p3 + 4);
  }
}

// Ctrl+End (Cmd+Down on macOS) mounts the last of 10,002 blocks and draws the caret at its end, in
// the view. Shift with Ctrl+Home selects back to the first position.
TEST(editor_doc_start_end) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = large_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(5);
  screen.act();
  const platform::Key end = model::kMacKeys ? platform::Key::Down : platform::Key::End;
  const platform::Key home = model::kMacKeys ? platform::Key::Up : platform::Key::Home;
  screen.key(end, kMod);
  const i32 last = page_editor.state()->doc->content_size() - 1;
  EXPECT_EQ(page_editor.state()->selection.head(), last);
  EXPECT(screen.query_by_text("Paragraph 10002"));
  const detail::EditorMark* m = drawn_caret();
  EXPECT(m && m->bound && !m->hidden);
  const Rect view = screen.box(box), caret = page_editor.caret_box();
  EXPECT(!caret.empty() && caret.y0 >= 0 && caret.y1 <= view.y1 - view.y0);
  EXPECT_EQ(caret, page_editor.coords_at_pos(last));
  screen.key(home, (u8)(kMod | platform::ModShift));
  const model::StateRef s = page_editor.state();
  EXPECT_EQ(s->selection.anchor(), last);
  EXPECT_EQ(s->selection.head(), 1);
  EXPECT(screen.query_by_text("Paragraph 1"));
}

// "WWW" over 24 "i": the stop under a caret in the first paragraph is far from its column in the
// second (W is wide, i narrow).
static const char kIs[] = "iiiiiiiiiiiiiiiiiiiiiiii";
static_assert(sizeof(kIs) == 25);
static void wait_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "WWW").get()));
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, kIs).get()));
}
static u32 downs_seen;
static bool see_down(const model::Plugin*, model::ViewLike&, const model::KeyEvent& e) {
  if (e.key == platform::Key::Down) ++downs_seen;
  return false;
}
static model::StateRef wait_state() {
  static const model::KeyBinding keys[] = {{"F5", model::move_vertically(1)}, {"q", model::Command{.run = count_high}}};
  model::PluginRef plugins[] = {
      model::blocks_plugin(),
      model::history_plugin(),
      model::marks_plugin(),
      model::mention_plugin(),
      model::plugin_create({.name = "see_down", .priority = 200, .props = {.handle_key_down = see_down}}),
      model::keymap_plugin({keys, IW_COUNT(keys)}, {.name = "keys", .priority = 150})};
  return state_of({plugins, IW_COUNT(plugins)}, wait_blocks);
}

// The text of top-level block `index`.
static String block_text(i32 index) {
  String s;
  page_editor.state()->doc->child(index)->append_text_content(s);
  return s;
}

// "x" then Down before a frame: Down waits for the layout showing "x", then goes through the
// plugins (one sees it) to the stop under the caret, not the column vertical_step keeps. Keys and
// text behind a waiting key wait too and replay in order: Z types its "z" where Down went, and Q,
// a plugin's key, drops its "q" as a handled key's. A plugin key reaching vertical_move before the
// layout shows an edit gets vertical_step's answer and waits for nothing.
TEST(editor_key_after_edit_waits_for_layout) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = wait_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  downs_seen = high_calls = 0;

  move_caret(4);  // "WWW|"
  settle(screen);
  EditorStats was = page_editor.stats();
  ui::Event x{.type = ui::EventType::Text, .target = box, .text = "x"};
  screen.dispatch(x);
  ui::Event down{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::Down};
  screen.dispatch(down);
  EXPECT(down.prevented && down.stopped);
  EXPECT_EQ(downs_seen, 0);
  EXPECT_EQ(page_editor.state()->selection.head(), 5);
  settle(screen);
  EXPECT_EQ(page_editor.stats().replayed_input - was.replayed_input, 1);
  EXPECT_EQ(downs_seen, 1);
  i32 p2 = page_editor.state()->doc->content().offset_at(1) + 1;
  f32 dist = 0;
  const f32 x5 = page_editor.coords_at_pos(5).x0;
  const i32 under = nearest_stop(p2, p2 + 24, x5, page_editor.coords_at_pos(p2).y0, &dist);
  REQUIRE(under > 0 && under != p2 + 4);  // vertical_step keeps column 4
  const i32 head = page_editor.state()->selection.head();
  EXPECT(head >= p2 && fabsf(page_editor.coords_at_pos(head).x0 - x5) <= dist + 1);

  move_caret(5);  // "WWWx|"
  settle(screen);
  was = page_editor.stats();
  ui::Event y{.type = ui::EventType::Text, .target = box, .text = "y"};
  ui::Event down2{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::Down};
  ui::Event zk{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::Z};
  ui::Event z{.type = ui::EventType::Text, .target = box, .text = "z"};
  ui::Event qk{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::Q};
  ui::Event q{.type = ui::EventType::Text, .target = box, .text = "q"};
  ui::Event* events[] = {&y, &down2, &zk, &z, &qk, &q};
  for (ui::Event* e : events) screen.dispatch(*e);
  EXPECT(!zk.prevented && zk.stopped);  // its text comes
  String typed;
  typed.appendf("WWWxy|%s", kIs);
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), typed.str());
  settle(screen);
  EXPECT_EQ(page_editor.stats().replayed_input - was.replayed_input, 4);  // Down, Z, "z" and Q
  EXPECT_EQ(downs_seen, 2);
  EXPECT_EQ(high_calls, 1);
  p2 = page_editor.state()->doc->content().offset_at(1) + 1;
  const String tail = block_text(1);
  const i32 at = page_editor.state()->selection.head() - p2;
  EXPECT(find(tail.str(), "q") < 0 && find(block_text(0).str(), "q") < 0);
  EXPECTF(at >= 1 && at <= (i32)tail.len() && tail.str()[(u32)(at - 1)] == 'z', "\"%s\", head at %d", tail.c_str(), at);

  const i32 end = page_editor.state()->doc->child(0)->content_size() + 1;  // "WWWxy|"
  move_caret(end);
  settle(screen);
  was = page_editor.stats();
  ui::Event w{.type = ui::EventType::Text, .target = box, .text = "w"};
  screen.dispatch(w);
  const i32 expected = model::vertical_step(page_editor.state()->selection, 1, false).head();
  ui::Event f5{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::F5};
  screen.dispatch(f5);
  EXPECT(f5.prevented);
  EXPECT_EQ(page_editor.state()->selection.head(), expected);
  settle(screen);
  EXPECT_EQ(page_editor.stats().replayed_input - was.replayed_input, 0);
  p2 = page_editor.state()->doc->content().offset_at(1) + 1;
  const i32 size = page_editor.state()->doc->child(1)->content_size();
  dist = 0;
  const i32 laid = nearest_stop(p2, p2 + size, page_editor.coords_at_pos(end + 1).x0, page_editor.coords_at_pos(p2).y0, &dist);
  EXPECT(laid > 0 && laid != expected);  // the layout's answer differs
}

// File > New while "y" waits behind Down: the input waiting for the old document's layout goes
// with it, and nothing replays into the new one. A state over the same document keeps it.
TEST(editor_set_state_drops_waiting_input) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = wait_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  const auto x_down_y = [&] {
    ui::Event x{.type = ui::EventType::Text, .target = box, .text = "x"};
    ui::Event down{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::Down};
    ui::Event y{.type = ui::EventType::Text, .target = box, .text = "y"};
    ui::Event* events[] = {&x, &down, &y};
    for (ui::Event* e : events) screen.dispatch(*e);
    EXPECT(down.prevented && y.prevented);
  };

  move_caret(4);  // "WWW|"
  settle(screen);
  EditorStats was = page_editor.stats();
  x_down_y();
  page_editor.set_state(notes_state());
  settle(screen);
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "");
  EXPECT_EQ(page_editor.stats().replayed_input - was.replayed_input, 0);

  page_editor.set_state(wait_state());
  settle(screen);
  move_caret(4);
  settle(screen);
  was = page_editor.stats();
  x_down_y();
  const model::StateRef s = page_editor.state();
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::marks_plugin(), model::mention_plugin()};
  page_editor.set_state(model::state_create(
      {.schema = s->schema(), .doc = s->doc.get(), .selection = &s->selection, .plugins = {plugins, IW_COUNT(plugins)}}));
  settle(screen);
  EXPECT_EQ(page_editor.stats().replayed_input - was.replayed_input, 2);  // Down and "y"
  EXPECT_EQ(block_text(0).str(), "WWWx");
  EXPECT(find(block_text(1).str(), "y") >= 0);
}

// The page's File > New: Ctrl+N, bubbling from the view, opens a new note.
static ui::Node* new_note_page() {
  page_editor = use_editor(page_init);
  return ui::div("", editor_view(page_editor, caret_props))->on(ui::EventType::KeyDown, [](ui::Event& e) {
    if (e.key == platform::Key::N && e.mods == platform::ModCtrl) page_editor.set_state(notes_state());
  });
}

// File > New while Ctrl+N waits behind Down: the page's handler opens the new note when Ctrl+N
// replays, and A and "a", typed after Ctrl+N, go to the new note.
TEST(editor_set_state_from_a_replayed_key_keeps_the_input_after_it) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = wait_state;
  caret_props = caret_options();
  screen.mount(new_note_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(4);  // "WWW|"
  settle(screen);
  ui::Event x{.type = ui::EventType::Text, .target = box, .text = "x"};
  ui::Event down{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::Down};
  ui::Event n{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::N, .mods = platform::ModCtrl};
  ui::Event ak{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::A};
  ui::Event a{.type = ui::EventType::Text, .target = box, .text = "a"};
  ui::Event* events[] = {&x, &down, &n, &ak, &a};
  for (ui::Event* e : events) screen.dispatch(*e);
  EXPECT(n.prevented && a.prevented);  // they wait
  settle(screen);
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "a");
}

// ---- Keys the view leaves when they replay

// Ctrl+S as each of the page's listeners heard it: the section around the view in its capture and
// bubbling passes, the document's listeners in theirs. The section's bubbling handlers also count
// the heap's allocations at each F6 and each release of Space, and One counts its clicks.
enum { kSectionCapture, kSectionBubble, kDocCapture, kDocBubble };
static u32 saves[4];
static u64 f6_heap[4];
static u32 f6_seen;
static u64 release_heap[4];
static u32 releases_seen;
static u32 one_clicks;
static bool is_save(const ui::Event& e) { return e.key == platform::Key::S && e.mods == platform::ModCtrl; }
static void section_heard(const ui::Event& e, bool capture) {
  saves[capture ? kSectionCapture : kSectionBubble] += is_save(e);
  if (!capture && e.key == platform::Key::F6 && f6_seen < IW_COUNT(f6_heap)) f6_heap[f6_seen++] = heap_alloc_count();
}
static ui::Node* replay_page() {
  page_editor = use_editor(page_init);
  ui::Node* section = ui::div("", editor_view(page_editor, caret_props));
  section->on(ui::EventType::KeyDown, [](ui::Event& e) { section_heard(e, true); }, true);
  section->on(ui::EventType::KeyDown, [](ui::Event& e) { section_heard(e, false); });
  section->on(ui::EventType::KeyUp, [](ui::Event& e) {
    if (e.key == platform::Key::Space && releases_seen < IW_COUNT(release_heap)) release_heap[releases_seen++] = heap_alloc_count();
  });
  ui::Node* one = ui::el(ui::Tag::Button, "", "One")->on(ui::EventType::Click, [](ui::Event&) { ++one_clicks; });
  return ui::div("", section, one, ui::el(ui::Tag::Button, "", "Two"));
}
static void listen_for_saves(ui::testing::Screen& screen) {
  ui::add_document_listener(&screen.doc, ui::EventType::KeyDown, [](ui::Event& e) { saves[kDocCapture] += is_save(e); }, true);
  ui::add_document_listener(&screen.doc, ui::EventType::KeyDown, [](ui::Event& e) { saves[kDocBubble] += is_save(e); });
}

// Input as the platform sends it, without the frames that would lay an edit out before the next.
static void send_key(ui::testing::Screen& screen, platform::Key key, u8 mods = 0) {
  platform::Event e = {.kind = platform::EventKind::KeyDown, .mods = mods, .key = key};
  e.time = screen.clock;
  screen.rt.input(e);
}
static void send_text(ui::testing::Screen& screen, char ch) {
  platform::Event e = {.kind = platform::EventKind::Text, .codepoint = (u32)ch};
  e.time = screen.clock;
  screen.rt.input(e);
}
static void send_key_up(ui::testing::Screen& screen, platform::Key key, u8 mods = 0) {
  platform::Event e = {.kind = platform::EventKind::KeyUp, .mods = mods, .key = key};
  e.time = screen.clock;
  screen.rt.input(e);
}

// "x" before a frame, then Down waits for the layout, and Ctrl+S and Tab wait behind it. The view
// leaves both when they replay, and each of the page's listeners hears each key once: the capture
// ones when it came, the bubbling ones when it replays. The page saves once, and Tab moves the
// focus to the first button. Keys the view leaves replay without allocating: four F6.
TEST(editor_replayed_key_reaches_the_page_once) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = wait_state;
  caret_props = caret_options();
  screen.mount(replay_page);
  listen_for_saves(screen);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(4);  // "WWW|"
  settle(screen);
  for (u32& n : saves) n = 0;

  send_text(screen, 'x');
  send_key(screen, platform::Key::Down);
  send_key(screen, platform::Key::S, platform::ModCtrl);
  send_key(screen, platform::Key::Tab);
  EXPECT_EQ(saves[kSectionCapture], 1);
  EXPECT_EQ(saves[kDocCapture], 1);
  EXPECT_EQ(saves[kSectionBubble] + saves[kDocBubble], 0);
  EXPECT(screen.doc.focus == box);
  settle(screen);
  for (u32 i = 0; i < 4; ++i) EXPECTF(saves[i] == 1, "listener %u heard Ctrl+S %u times", i, saves[i]);
  EXPECT(screen.doc.focus == screen.get_by_role(ui::Role::Button, "One"));
  EXPECT_EQ(block_text(0).str(), "WWWx");
  EXPECT(page_editor.state()->selection.head() > page_editor.state()->doc->content().offset_at(1));  // Down went first

  screen.focus(box);
  move_caret(4);
  settle(screen);
  f6_seen = 0;
  send_text(screen, 'w');
  send_key(screen, platform::Key::Down);
  for (u32 i = 0; i < 4; ++i) send_key(screen, platform::Key::F6);
  EXPECT_EQ(f6_seen, 0);
  settle(screen);
  REQUIRE(f6_seen == 4);
  EXPECT_EQ(f6_heap[3] - f6_heap[0], 0);
}

// Keys behind a replayed Tab replay into the view, where they came, although the focus moved on:
// "y", Down, Tab and "x" before a frame type "x" in the second paragraph with the focus on the
// first button. Down, Tab and Tab end on the second button: the second Tab's default moves the
// focus on from where the first put it.
TEST(editor_keys_after_a_replayed_tab_stay_in_the_view) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = wait_state;
  caret_props = caret_options();
  screen.mount(replay_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  ui::Element* one = screen.get_by_role(ui::Role::Button, "One");
  ui::Element* two = screen.get_by_role(ui::Role::Button, "Two");
  screen.focus(box);
  move_caret(4);  // "WWW|"
  settle(screen);

  send_text(screen, 'y');
  send_key(screen, platform::Key::Down);
  send_key(screen, platform::Key::Tab);
  send_key(screen, platform::Key::X);
  send_text(screen, 'x');
  settle(screen);
  EXPECT(screen.doc.focus == one);
  EXPECT_EQ(block_text(0).str(), "WWWy");
  EXPECT(find(block_text(1).str(), "x") >= 0);

  screen.focus(box);
  move_caret(4);
  settle(screen);
  send_text(screen, 'z');
  send_key(screen, platform::Key::Down);
  send_key(screen, platform::Key::Tab);
  send_key(screen, platform::Key::Tab);
  settle(screen);
  EXPECT(screen.doc.focus == two);
}

// The page's bubbling listeners as they hear Space: "down Space, up Space".
static void hear_space(String* log, const ui::Event& e) {
  if (e.key != platform::Key::Space) return;
  if (log->len()) log->append(", ");
  if (e.type == ui::EventType::KeyDown) log->append("down Space");
  else log->append("up Space");
}

// A key's release waits behind its press. Read-only, PageDown, Tab, Space down, " " and Space up
// before a frame: the replayed Tab moves the focus to One, the replayed Space presses One, and the
// release, held until then, clicks it once and leaves it released. The page hears the press, then
// the release, as it would live.
TEST(editor_space_release_waits_behind_its_press) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = wait_state;
  caret_props = caret_options();
  caret_props.editable = false;
  screen.mount(replay_page);
  String heard;
  String* log = &heard;
  ui::add_document_listener(&screen.doc, ui::EventType::KeyDown, [log](ui::Event& e) { hear_space(log, e); });
  ui::add_document_listener(&screen.doc, ui::EventType::KeyUp, [log](ui::Event& e) { hear_space(log, e); });
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  ui::Element* one = screen.get_by_role(ui::Role::Button, "One");
  screen.focus(box);
  settle(screen);
  one_clicks = 0;

  send_key(screen, platform::Key::PageDown);
  send_key(screen, platform::Key::Tab);
  send_key(screen, platform::Key::Space);
  send_text(screen, ' ');
  send_key_up(screen, platform::Key::Space);
  EXPECT_EQ(heard.str(), "");  // both wait
  settle(screen);
  EXPECT(screen.doc.focus == one);
  EXPECT_EQ(one_clicks, 1);
  EXPECT(screen.doc.active != one);
  EXPECT_EQ(heard.str(), "down Space, up Space");
}

// Editable, Ctrl+Space types nothing and the view leaves it: "x", Down, Tab, Ctrl+Space down and
// up before a frame click One once and leave it released. Four Ctrl+Space presses and releases
// waiting behind Down replay without allocating.
TEST(editor_ctrl_space_release_waits_behind_its_press) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = wait_state;
  caret_props = caret_options();
  screen.mount(replay_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  ui::Element* one = screen.get_by_role(ui::Role::Button, "One");
  screen.focus(box);
  move_caret(4);  // "WWW|"
  settle(screen);
  one_clicks = 0;

  send_text(screen, 'x');
  send_key(screen, platform::Key::Down);
  send_key(screen, platform::Key::Tab);
  send_key(screen, platform::Key::Space, platform::ModCtrl);
  send_key_up(screen, platform::Key::Space, platform::ModCtrl);
  settle(screen);
  EXPECT(screen.doc.focus == one);
  EXPECT_EQ(one_clicks, 1);
  EXPECT(screen.doc.active != one);

  screen.focus(box);
  move_caret(4);
  settle(screen);
  releases_seen = 0;
  send_text(screen, 'w');
  send_key(screen, platform::Key::Down);
  for (u32 i = 0; i < 4; ++i) {
    send_key(screen, platform::Key::Space, platform::ModCtrl);
    send_key_up(screen, platform::Key::Space, platform::ModCtrl);
  }
  EXPECT_EQ(releases_seen, 0);
  settle(screen);
  REQUIRE(releases_seen == 4);
  EXPECT_EQ(release_heap[3] - release_heap[0], 0);
  EXPECT(screen.doc.focus == box);
}

// ---- Flags

// The ring's color: ring in the light theme.
static const Color ring_ink = rgb(0x3B82F6);

// Selects the node at pos through a transaction; the caller runs the frames.
static void select_node(i32 pos) {
  model::Transaction tr = page_editor.state()->tr();
  tr.set_selection(model::node_selection(page_editor.state()->doc.get(), pos));
  EXPECT(page_editor.dispatch(tr));
}

static u32 child_count(const ui::Element* el) {
  u32 n = 0;
  for (const ui::Element* k = el ? el->first : nullptr; k; k = k->next) ++n;
  return n;
}

// The chip as a node selection: its owner renders again with a ring inside the chip (the list's
// clip never cuts it) and no caret, the frame on the chip's rect; caret_box says where the caret
// would show at the head. A caret puts the caret back and takes the ring off.
TEST(editor_chip_node_selection_frame) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = ask_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(1);
  settle(screen);
  const detail::EditorCore* c = page_core();
  const u32 slot = c->head_slot;
  REQUIRE(slot != detail::kEditorNoSlot);
  ui::Element* owner = c->slots[slot].element.get();
  ui::Element* chip = child_of(owner, 0, false);
  REQUIRE(owner && chip);
  const Rect cb = screen.box(chip);
  const i32 x = (i32)ceilf(cb.x1) - 2, y = (i32)((cb.y0 + cb.y1) * 0.5f);  // inside its right edge
  const Color fill = screen.pixel(x, y);
  EXPECT(fill != ring_ink);
  EXPECT(find(chip->classes, "ring-ring") < 0);

  const EditorStats was = page_editor.stats();
  select_node(5);
  settle(screen);
  const EditorStats now = page_editor.stats();
  REQUIRE(page_editor.state()->selection.is_node());
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 1);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  EXPECT(c->slots[slot].element.get() == owner && child_of(owner, 0, false) == chip);
  EXPECT(find(chip->classes, "ring-2 ring-inset ring-ring") >= 0);
  EXPECT_EQ(child_count(owner), 3);  // "Ask ", the chip and " about it": no caret
  EXPECT(!drawn_caret());
  const detail::EditorBlockSlot& b = c->slots[slot];
  REQUIRE_EQ(b.drawn.len, 1);
  const detail::EditorMark& frame = b.drawn[0];
  EXPECT(frame.kind == detail::EditorMarkKind::frame);
  EXPECT(frame.x0 == chip->rect.x0 && frame.y0 == chip->rect.y0 && frame.x1 == chip->rect.x1 && frame.y1 == chip->rect.y1);
  EXPECT_EQ(screen.pixel(x, y), ring_ink);
  EXPECT_EQ(page_editor.caret_box(), page_editor.coords_at_pos(6));

  move_caret(1);
  settle(screen);
  EXPECT(find(chip->classes, "ring-ring") < 0);
  EXPECT(drawn_caret() && drawn_caret()->bound && !drawn_caret()->hidden);
  EXPECT_EQ(screen.pixel(x, y), fill);
}

// "Above", a horizontal rule and "Below": positions 0 to 15, the rule between 7 and 8.
static void rule_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "Above").get()));
  blocks.push(schema->node_type("horizontal_rule")->create());
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "Below").get()));
}
static model::StateRef rule_state() {
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::horizontal_rule_plugin()};
  return state_of({plugins, IW_COUNT(plugins)}, rule_blocks);
}

// Down from "Above" selects the rule, a block atom: the two owners render again, "Above" without
// its caret and the rule with a ring over its whole block, inside the block's box. No caret shows
// (the head is between blocks: caret_box is empty). Down again leaves it for "Below", where the
// caret shows, and the ring goes.
TEST(editor_block_atom_frame) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = rule_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(3);
  settle(screen);
  const detail::EditorCore* c = page_core();
  const u32 above = slot_of(c->keys[0]), rule = slot_of(c->keys[1]);
  REQUIRE(above != detail::kEditorNoSlot && rule != detail::kEditorNoSlot);
  ui::Element* row = c->slots[rule].element.get();
  REQUIRE(row);
  const Rect rb = screen.box(row);
  const i32 x = (i32)floorf(rb.x0) + 1, y = (i32)((rb.y0 + rb.y1) * 0.5f);  // inside its left edge
  const Color plain = screen.pixel(x, y);
  EXPECT(plain != ring_ink);
  EXPECT_EQ(child_count(row), 1);  // the rule's chip

  const EditorStats was = page_editor.stats();
  screen.key(platform::Key::Down);
  settle(screen);
  const EditorStats now = page_editor.stats();
  const model::StateRef s = page_editor.state();
  REQUIRE(s->selection.is_node());
  EXPECT_EQ(s->selection.from(), 7);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 2);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  EXPECT(c->slots[rule].element.get() == row);
  REQUIRE_EQ(child_count(row), 2);
  EXPECT(find(row->last->classes, "absolute inset-0") >= 0 && find(row->last->classes, "ring-2 ring-inset ring-ring") >= 0);
  const detail::EditorBlockSlot& b = c->slots[rule];
  REQUIRE_EQ(b.drawn.len, 1);
  const detail::EditorMark& frame = b.drawn[0];
  EXPECT(frame.kind == detail::EditorMarkKind::frame);
  EXPECT(frame.x0 == 0 && frame.y0 == 0 && frame.x1 == row->rect.x1 - row->rect.x0 && frame.y1 == row->rect.y1 - row->rect.y0);
  EXPECT_EQ(c->slots[above].drawn.len, 0);
  EXPECT(!drawn_caret());
  EXPECT(page_editor.caret_box().empty());
  EXPECT_EQ(screen.pixel(x, y), ring_ink);

  screen.key(platform::Key::Down);
  settle(screen);
  EXPECT(page_editor.state()->selection.is_text());
  EXPECT_EQ(page_editor.state()->selection.head(), 9);
  EXPECT_EQ(child_count(row), 1);
  EXPECT_EQ(c->slots[rule].drawn.len, 0);
  EXPECT(drawn_caret() && drawn_caret()->bound && !drawn_caret()->hidden);
  EXPECT_EQ(screen.pixel(x, y), plain);
}

// A 2 x 2 table, then "After": the table between 0 and 22 (its first cell's text at 4).
static void table_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  blocks.push(model::create_table(schema, 2, 2, false));
  blocks.push(schema->node_type("paragraph")->create_with(nullptr, model::text_node(schema, "After").get()));
}
static model::StateRef table_state() {
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::tables_plugin()};
  return state_of({plugins, IW_COUNT(plugins)}, table_blocks);
}

// Up from the table's first cell leaves the table at the top of the document, where no text goes
// before it: a gap cursor at 0. It shows as a 20 x 2 bar at the table's top left, drawn by the
// table's owner as a caret is, and blinks as the caret. Right goes back into the cell and the bar
// goes.
TEST(editor_gap_cursor_bar) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = table_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(4);
  settle(screen);
  const detail::EditorCore* c = page_core();
  const u32 table = slot_of(c->keys[0]);
  REQUIRE(table != detail::kEditorNoSlot);
  const Rect view = screen.box(box), tb = screen.box(c->slots[table].element.get());
  const i32 x = (i32)floorf(tb.x0 + 0.5f), y = (i32)floorf(tb.y0 + 0.5f);  // where the bar goes
  const Color under = screen.pixel(x + 10, y + 1), below = screen.pixel(x + 10, y + 2);
  EXPECT(under != caret_ink);

  const EditorStats was = page_editor.stats();
  screen.key(platform::Key::Up);
  settle(screen);
  const EditorStats now = page_editor.stats();
  REQUIRE(page_editor.state()->selection.is_gap());
  EXPECT_EQ(page_editor.state()->selection.head(), 0);
  EXPECT_EQ(now.caret_placements - was.caret_placements, 1);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 1);  // the table's; the cell's paragraph is nested
  EXPECT_EQ(now.mark_renders - was.mark_renders, 1);
  EXPECT_EQ(c->head_slot, table);
  EXPECT(drawn_caret() && drawn_caret()->bound && !drawn_caret()->hidden);
  const Rect bar = page_editor.caret_box();
  EXPECT_EQ(bar.x0, x - view.x0);
  EXPECT_EQ(bar.y0, y - view.y0);
  EXPECT_EQ(bar.x1 - bar.x0, 20.0f);
  EXPECT_EQ(bar.y1 - bar.y0, 2.0f);
  EXPECT_EQ(screen.pixel(x + 10, y + 1), caret_ink);
  EXPECT_EQ(screen.pixel(x + 10, y + 2), below);  // 2 px tall

  screen.advance(500);  // the blink's first off phase
  EXPECT(drawn_caret() && drawn_caret()->hidden);
  EXPECT_EQ(page_editor.stats().caret_blinks - now.caret_blinks, 1);
  EXPECT_EQ(screen.pixel(x + 10, y + 1), under);

  screen.key(platform::Key::Right);
  settle(screen);
  EXPECT(page_editor.state()->selection.is_text());
  EXPECT_EQ(page_editor.state()->selection.head(), 4);
  EXPECT_EQ(c->slots[table].drawn.len, 0);
  EXPECT(c->head_slot != table && drawn_caret() && drawn_caret()->bound);
  EXPECT_EQ(screen.pixel(x + 10, y + 1), under);
}

// "Please ask @Dana Whitfield" (the chip between 12 and 13), then a paragraph of one chip wider
// than the view below.
static void nowrap_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  Array<model::NodeRef> parts;
  parts.push(model::text_node(schema, "Please ask "));
  parts.push(mention(schema, "u2", "Dana Whitfield"));
  blocks.push(textblock(paragraph, nullptr, parts));
  const model::NodeRef wide = mention(schema, "u3", "Dana Whitfield of the Northern Regional Planning Office");
  blocks.push(paragraph->create_with(nullptr, wide.get()));
}
static model::StateRef nowrap_state() { return document_state(nowrap_blocks); }

// A chip whose type does not wrap (a mention: an atom) keeps its label on one line. In a view 4 px
// too narrow for "Please ask @Dana Whitfield" it moves whole to line 2: the stop before it (12)
// draws at its left edge there, or upstream at the end of line 1 (End goes there), and the stop
// after it (13) at its right edge. A chip wider than the view takes one line, as wide as the view,
// its label cut with an ellipsis.
TEST(editor_nowrap_chip_moves_whole) {
  static String classes;
  f32 line_h = 0;  // a line of a paragraph with a chip: half a px taller than one of text alone
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = nowrap_state;
    caret_props = caret_options();
    screen.mount(caret_page);
    screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
    move_caret(2);
    screen.act();
    ui::Element* owner = head_owner();
    ui::Element* chip = child_of(owner, 0, false);
    REQUIRE(owner && chip);
    const Rect view = screen.box(screen.get_by_role(ui::Role::Textbox, "Editor")), ob = screen.box(owner);
    line_h = ob.y1 - ob.y0;
    REQUIRE(line_h < 25);  // one line in the wide view
    const f32 width = screen.box(chip).x1 - view.x0 + (view.x1 - ob.x1) - 4;
    classes.clear();
    classes.appendf("h-[480px] w-[%dpx]", (int)floorf(width));
  }
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = nowrap_state;
  caret_props = caret_options();
  caret_props.classes = classes.str();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(3);
  screen.act();
  ui::Element* owner = head_owner();
  ui::Element* chip = child_of(owner, 0, false);
  REQUIRE(owner && chip);
  EXPECT(find(chip->classes, "whitespace-nowrap") >= 0);
  const Rect view = screen.box(box), ob = screen.box(owner), cb = screen.box(chip);
  const Rect line1 = page_editor.coords_at_pos(3), before = page_editor.coords_at_pos(12);
  const Rect after = page_editor.coords_at_pos(13);
  EXPECT_EQ(ob.y1 - ob.y0, 2 * line_h);  // a line of text, then the chip's
  EXPECT_EQ(cb.y0 - ob.y0, line_h);
  EXPECT_EQ(cb.x0, ob.x0);  // line 2's start
  EXPECT_EQ(before.x0, floorf(cb.x0 - view.x0 + 0.5f));
  EXPECT_EQ(before.y0, floorf(cb.y0 - view.y0 + 0.5f));
  EXPECT(before.y0 > line1.y0);
  EXPECT_EQ(after.x0, floorf(cb.x1 - view.x0 + 0.5f));
  EXPECT_EQ(after.y0, before.y0);

  screen.key(platform::Key::End);
  EXPECT_EQ(page_editor.state()->selection.head(), 12);
  const Rect end = page_editor.caret_box();
  EXPECT_EQ(end.y0, line1.y0);
  EXPECT(end.x0 > page_editor.coords_at_pos(11).x0);  // after the space
  screen.key(platform::Key::Right);
  EXPECT_EQ(page_editor.state()->selection.head(), 13);
  EXPECT_EQ(page_editor.caret_box(), after);

  const detail::EditorCore* c = page_core();
  ui::Element* wide = c->slots[slot_of(c->keys[1])].element.get();
  ui::Element* wide_chip = child_of(wide, 0, false);
  ui::Element* label = wide_chip ? child_of(wide_chip, 0, true) : nullptr;
  REQUIRE(wide && wide_chip && label && label->text_layout);
  EXPECT(find(wide_chip->classes, "whitespace-nowrap") >= 0);
  const Rect wb = screen.box(wide), wcb = screen.box(wide_chip);
  EXPECT_EQ(wb.y1 - wb.y0, line_h);  // the chip and the empty text around it share one line
  EXPECT(wcb.x0 == wb.x0 && wcb.x1 <= wb.x1);
  const text::TextLayout* t = label->text_layout;
  EXPECT(t->lines.len == 1 && t->lines[0].ellipsis_at != 0xFFFFFFFF);
  EXPECT(screen.box(label).x1 <= wcb.x1);
}

// Backspace after the chip deletes the whole chip in one step (an atom: the caret never stands
// inside it), and the caret draws where the chip began.
TEST(editor_backspace_deletes_chip) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = ask_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  move_caret(6);
  settle(screen);
  screen.key(platform::Key::Backspace);
  settle(screen);
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "Ask  about it");
  EXPECT_EQ(page_editor.state()->selection.head(), 5);
  EXPECT_EQ(child_count(head_owner()), 2);  // the text and the caret
  EXPECT_EQ(page_editor.caret_box(), page_editor.coords_at_pos(5));
  EXPECT(drawn_caret() && drawn_caret()->bound && !drawn_caret()->hidden);
}

// "One", then "abc" in a block whose type is not editable: positions 0 to 10, "abc" from 6.
static void locked_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  blocks.push(schema->node_type("paragraph")->create_with(nullptr, model::text_node(schema, "One").get()));
  blocks.push(schema->node_type("locked")->create_with(nullptr, model::text_node(schema, "abc").get()));
}
static model::StateRef locked_state() {
  static const model::NodeSpec nodes[] = {{.name = "locked", .content = "inline*", .group = "block", .editable = false}};
  model::PluginSpec spec{.name = "locked"};
  spec.schema.nodes = {nodes, IW_COUNT(nodes)};
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::plugin_create(spec)};
  return state_of({plugins, IW_COUNT(plugins)}, locked_blocks);
}

// Typing or deleting in a block whose type is not editable keeps the same state; the caret shows
// in it, and arrows and Shift+arrows move and select in it (its text can be copied).
TEST(editor_uneditable_refuses_typing) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = locked_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(7);  // "a|bc"
  settle(screen);
  EXPECT(drawn_caret() && drawn_caret()->bound && !drawn_caret()->hidden);
  const model::StateRef before = page_editor.state();
  ui::Event x{.type = ui::EventType::Text, .target = box, .text = "x"};
  screen.dispatch(x);
  settle(screen);
  EXPECT(page_editor.state().get() == before.get());
  screen.key(platform::Key::Right);
  EXPECT_EQ(page_editor.state()->selection.head(), 8);
  screen.key(platform::Key::Right, platform::ModShift);
  const model::StateRef s = page_editor.state();
  EXPECT_EQ(s->selection.anchor(), 8);
  EXPECT_EQ(s->selection.head(), 9);
  screen.key(platform::Key::Backspace);
  EXPECT(page_editor.state().get() == s.get());
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "One|abc");
}

// ---- Selection

// "Paragraph 1" to "Paragraph 2000".
static void rows_2000_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  numbered_blocks(schema, blocks, 2000);
}
static model::StateRef rows_2000_state() { return document_state(rows_2000_blocks); }

// A key with Shift on the view, then the frames that bring the screen up to date.
static FrameWork shift_key(ui::testing::Screen& screen, ui::Element* box, platform::Key key) {
  ui::Event e{.type = ui::EventType::KeyDown, .target = box, .key = key, .mods = platform::ModShift};
  screen.dispatch(e);
  return settle(screen);
}

// The px in the middle of a drawn mark's rect, 1 px below its top (above the text's ink).
static Color mark_top(ui::testing::Screen& screen, const detail::EditorBlockSlot& b, u32 i) {
  const Rect ob = screen.box(b.element.get());
  const detail::EditorMark& m = b.drawn[i];
  return screen.pixel((i32)floorf(ob.x0 + (m.x0 + m.x1) * 0.5f), whole(ob.y0 + m.y0) + 1);
}

// In a document of 2,000 rows the first Shift+Right in "Paragraph 2" turns its caret into one rect,
// from the caret's x at the anchor to its x at the head, one line box tall, in the selection's
// color: the row renders once and mounts one mark component. Each of 10 more on the line moves the
// rect, its two elements translating: no row or mark renders and, after a warm-up of the same keys,
// neither the view nor the frames allocate.
TEST(editor_selection_one_row_of_2000) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = rows_2000_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  REQUIRE_EQ(page_editor.state()->doc->child_count(), 2000);
  const i32 p2 = page_editor.state()->doc->content().offset_at(1) + 1;  // "Paragraph 2"
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  const detail::EditorCore* c = page_core();
  const u32 slot = slot_of(c->keys[1]);
  REQUIRE(slot != detail::kEditorNoSlot);
  for (u32 round = 0; round < 2; ++round) {
    const bool check = round == 1;  // the first round warms up
    move_caret(p2);
    settle(screen);
    REQUIRE(drawn_caret() && c->head_slot == slot);
    EditorStats was = page_editor.stats();
    FrameWork w = shift_key(screen, box, platform::Key::Right);
    EditorStats now = page_editor.stats();
    REQUIRE_EQ(page_editor.state()->selection.head(), p2 + 1);
    REQUIRE_EQ(c->slots[slot].drawn.len, 1);
    const detail::EditorMark* m = &c->slots[slot].drawn[0];
    EXPECT(m->kind == detail::EditorMarkKind::partial && m->bound && !m->hidden);
    EXPECT(!drawn_caret());
    if (check) {
      EXPECT_EQ(now.rows_rendered - was.rows_rendered, 1);
      EXPECT_EQ(now.mark_renders - was.mark_renders, 1);
      EXPECT_EQ(now.sel_relayouts - was.sel_relayouts, 0);
      EXPECT_EQ(mark_top(screen, c->slots[slot], 0), sel_ink);
    }
    for (i32 head = p2 + 2; head <= p2 + 11; ++head) {
      was = now;
      w = shift_key(screen, box, platform::Key::Right);
      now = page_editor.stats();
      EXPECT_EQ(page_editor.state()->selection.head(), head);
      if (check) {
        EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
        EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 0);
        EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
        EXPECT_EQ(now.mark_translates - was.mark_translates, 2);
        EXPECT_EQ(now.view_allocs - was.view_allocs, 0);
        EXPECTF(w.allocs == 0, "Shift+Right to %d: %llu allocations", head, (unsigned long long)w.allocs);
      }
    }
    REQUIRE_EQ(c->slots[slot].drawn.len, 1);
    m = &c->slots[slot].drawn[0];
    const Rect view = screen.box(box), ob = screen.box(c->slots[slot].element.get());
    const Rect from = page_editor.coords_at_pos(p2), to = page_editor.coords_at_pos(p2 + 11);
    const f32 dx = ob.x0 - view.x0, dy = ob.y0 - view.y0;
    EXPECT_EQ(m->x0, from.x0 - dx);
    EXPECT_EQ(m->x1, to.x0 - dx);
    EXPECT_EQ(m->y0, from.y0 - dy);
    EXPECT_EQ(m->y1, from.y1 - dy);
    EXPECT_EQ(mark_top(screen, c->slots[slot], 0), sel_ink);
  }
}

// Shift+Down from "Para|graph 10" to "Para|graph 11": the two rows render, each mounting a rect. The
// first reaches its box's right edge and bottom, the second starts at its box's left edge and top
// (rows 24.5 px tall, the line 0.5 px below the box's top: the rows meet at y 245, and a rect from
// the line's top would leave the px row 245 unpainted). Shift+Right moves the second rect alone, and
// the px rows on either side of the boundary show no gap where both rects reach. Shift+Down again
// covers the second row whole and starts a rect in the third, whose top is at a half px (269.5):
// the px rows on either side of it show no gap either.
TEST(editor_selection_gap_fill) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = rows_2000_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  const model::Fragment& top = page_editor.state()->doc->content();
  const i32 p10 = top.offset_at(9) + 1, p11 = top.offset_at(10) + 1, p12 = top.offset_at(11) + 1;
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(p10 + 4);
  settle(screen);
  const detail::EditorCore* c = page_core();
  const u32 s10 = slot_of(c->keys[9]), s11 = slot_of(c->keys[10]), s12 = slot_of(c->keys[11]);
  REQUIRE(s10 != detail::kEditorNoSlot && s11 != detail::kEditorNoSlot && s12 != detail::kEditorNoSlot);
  EditorStats was = page_editor.stats();
  shift_key(screen, box, platform::Key::Down);
  EditorStats now = page_editor.stats();
  REQUIRE_EQ(page_editor.state()->selection.anchor(), p10 + 4);
  REQUIRE_EQ(page_editor.state()->selection.head(), p11 + 4);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 2);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 2);
  EXPECT_EQ(now.sel_relayouts - was.sel_relayouts, 0);
  const detail::EditorBlockSlot& b10 = c->slots[s10];
  const detail::EditorBlockSlot& b11 = c->slots[s11];
  const detail::EditorBlockSlot& b12 = c->slots[s12];
  REQUIRE(b10.drawn.len == 1 && b11.drawn.len == 1);
  EXPECT(b10.drawn[0].kind == detail::EditorMarkKind::partial && b11.drawn[0].kind == detail::EditorMarkKind::partial);
  const Rect view = screen.box(box), o10 = screen.box(b10.element.get()), o11 = screen.box(b11.element.get());
  REQUIRE_EQ(o10.y1, o11.y0);
  REQUIRE_EQ(o11.y0, floorf(o11.y0));
  const detail::EditorMark& m10 = b10.drawn[0];
  const detail::EditorMark& m11 = b11.drawn[0];
  EXPECT_EQ(m10.x0, page_editor.coords_at_pos(p10 + 4).x0 - (o10.x0 - view.x0));
  EXPECT_EQ(m10.x1, o10.x1 - o10.x0);
  EXPECT_EQ(m10.y1, o10.y1 - o10.y0);
  EXPECT_EQ(m11.x0, 0.0f);
  EXPECT_EQ(m11.y0, 0.0f);
  EXPECT_EQ(m11.x1, page_editor.coords_at_pos(p11 + 4).x0 - (o11.x0 - view.x0));

  was = now;
  shift_key(screen, box, platform::Key::Right);
  now = page_editor.stats();
  EXPECT_EQ(page_editor.state()->selection.head(), p11 + 5);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  EXPECT_EQ(now.mark_translates - was.mark_translates, 2);
  EXPECT_EQ(m11.x1, page_editor.coords_at_pos(p11 + 5).x0 - (o11.x0 - view.x0));
  // A column both rects reach ("Para|g|raph"), on either side of the boundary.
  const i32 x = whole(o10.x0 + m10.x0) + 2, edge = whole(o11.y0);
  REQUIRE(x < whole(o11.x0 + m11.x1));
  EXPECT_EQ(screen.pixel(x, edge - 1), sel_ink);
  EXPECT_EQ(screen.pixel(x, edge), sel_ink);

  was = now;
  shift_key(screen, box, platform::Key::Down);
  now = page_editor.stats();
  REQUIRE_EQ(page_editor.state()->selection.head(), p12 + 5);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 2);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 1);
  EXPECT_EQ(now.sel_relayouts - was.sel_relayouts, 0);
  REQUIRE(b11.drawn.len == 1 && b12.drawn.len == 1);
  EXPECT(b11.drawn[0].kind == detail::EditorMarkKind::full && b12.drawn[0].kind == detail::EditorMarkKind::partial);
  const Rect o12 = screen.box(b12.element.get());
  REQUIRE_EQ(o11.y1, o12.y0);
  REQUIRE_EQ(o12.y0 - floorf(o12.y0), 0.5f);
  const detail::EditorMark& m12 = b12.drawn[0];
  EXPECT_EQ(m12.x0, 0.0f);
  EXPECT_EQ(whole(o12.y0 + m12.y0), whole(o12.y0));
  EXPECT_EQ(m12.x1, page_editor.coords_at_pos(p12 + 5).x0 - (o12.x0 - view.x0));
  const i32 edge2 = whole(o12.y0);
  REQUIRE(x < whole(o12.x0 + m12.x1));
  EXPECT_EQ(screen.pixel(x, edge2 - 1), sel_ink);
  EXPECT_EQ(screen.pixel(x, edge2), sel_ink);
}

// "A|sk @Dana a|bout it" (2 to 8) covers the chip: the paragraph shows one rect, and the chip the
// selection's color with a ring (a covered mark: no component). Blurred, the chip mutes as the rect
// does, without a render. Shrinking the range keeps the chip covered, without a render, until the
// range leaves it: then the paragraph renders once and the chip is plain again. Select all covers
// the paragraph whole: an overlay, the chip's classes plain and its colors from the paragraph's
// variables, which mute without the focus too.
TEST(editor_selection_covers_chip) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = ask_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(1);
  settle(screen);
  const detail::EditorCore* c = page_core();
  const u32 slot = c->head_slot;
  REQUIRE(slot != detail::kEditorNoSlot);
  ui::Element* owner = c->slots[slot].element.get();
  ui::Element* chip = child_of(owner, 0, false);
  REQUIRE(owner && chip);
  const Rect cb = screen.box(chip);
  const i32 x = whole((cb.x0 + cb.x1) * 0.5f), y = (i32)floorf(cb.y0) + 1;  // above the label's ink
  EXPECT(find(chip->classes, "bg-(--iw-chip)") >= 0);
  EXPECT_EQ(screen.pixel(x, y), rgb(0xF4F4F5));  // accent (distinct from selection in Inkwell)

  EditorStats was = page_editor.stats();
  select_range(2, 8);
  settle(screen);
  EditorStats now = page_editor.stats();
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 1);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 1);
  const detail::EditorBlockSlot& b = c->slots[slot];
  REQUIRE_EQ(b.drawn.len, 2);
  EXPECT(b.drawn[0].kind == detail::EditorMarkKind::partial);
  EXPECT(b.drawn[1].kind == detail::EditorMarkKind::covered && b.drawn[1].at == 4 && b.drawn[1].end == 4);
  EXPECT(child_of(owner, 0, false) == chip);
  EXPECT(find(chip->classes, "bg-(--iw-sel)") >= 0 && find(chip->classes, "ring-1 ring-selection-foreground") >= 0);
  EXPECT_EQ(screen.pixel(x, y), sel_ink);

  was = now;
  screen.blur();
  EXPECT_EQ(screen.pixel(x, y), sel_blurred);
  EXPECT_EQ(mark_top(screen, b, 0), sel_blurred);
  EXPECT_EQ(page_editor.stats().rows_rendered - was.rows_rendered, 0);
  screen.focus(box);
  EXPECT_EQ(screen.pixel(x, y), sel_ink);

  for (i32 head = 7; head >= 6; --head) {  // " |about", then right after the chip
    was = page_editor.stats();
    shift_key(screen, box, platform::Key::Left);
    REQUIRE_EQ(page_editor.state()->selection.head(), head);
    EXPECT_EQ(page_editor.stats().rows_rendered - was.rows_rendered, 0);
    EXPECT(b.drawn.len == 2 && b.drawn[1].kind == detail::EditorMarkKind::covered);
  }
  was = page_editor.stats();
  shift_key(screen, box, platform::Key::Left);
  REQUIRE_EQ(page_editor.state()->selection.head(), 5);
  EXPECT_EQ(page_editor.stats().rows_rendered - was.rows_rendered, 1);
  REQUIRE_EQ(b.drawn.len, 1);
  EXPECT(find(chip->classes, "bg-(--iw-chip)") >= 0 && find(chip->classes, "ring-selection-foreground") < 0);

  screen.key(platform::Key::A, kMod);
  settle(screen);
  REQUIRE(page_editor.state()->selection.is_all());
  REQUIRE_EQ(b.drawn.len, 1);
  EXPECT(b.drawn[0].kind == detail::EditorMarkKind::full);
  EXPECT(child_of(owner, 0, false) == chip && find(chip->classes, "bg-(--iw-chip)") >= 0);
  const Rect ob = screen.box(owner);
  const i32 ox = whole(ob.x1) - 10, oy = whole((ob.y0 + ob.y1) * 0.5f);  // right of the text
  EXPECT_EQ(screen.pixel(ox, oy), sel_ink);
  EXPECT_EQ(screen.pixel(x, y), sel_ink);
  screen.blur();
  EXPECT_EQ(screen.pixel(ox, oy), sel_blurred);
  EXPECT_EQ(screen.pixel(x, y), sel_blurred);
}

// The selection's color follows the focus through the root's --iw-sel: a rect over the second to
// fifth spaces (4 to 8) shows the theme's selection while the view has the focus, and muted
// without it. Blur and focus render nothing (no root, row or mark component) and move no mark.
TEST(editor_selection_inactive_color) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = spaces_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  select_range(4, 8);
  settle(screen);
  const detail::EditorCore* c = page_core();
  const u32 slot = slot_of(c->keys[1]);
  REQUIRE(slot != detail::kEditorNoSlot);
  const detail::EditorBlockSlot& b = c->slots[slot];
  REQUIRE_EQ(b.drawn.len, 1);
  EXPECT(b.drawn[0].kind == detail::EditorMarkKind::partial && b.drawn[0].bound);
  const Rect ob = screen.box(b.element.get());
  const detail::EditorMark& m = b.drawn[0];
  const i32 x = (i32)floorf(ob.x0 + (m.x0 + m.x1) * 0.5f), y = (i32)floorf(ob.y0 + (m.y0 + m.y1) * 0.5f);
  EXPECT_EQ(screen.pixel(x, y), sel_ink);

  const EditorStats was = page_editor.stats();
  ui::blur(&screen.doc);
  const FrameWork blurred = settle(screen);
  EXPECT(!c->focused);
  EXPECT_EQ(screen.pixel(x, y), sel_blurred);
  ui::focus(&screen.doc, box, false);
  const FrameWork focused = settle(screen);
  EXPECT(c->focused);
  EXPECT_EQ(screen.pixel(x, y), sel_ink);
  const EditorStats now = page_editor.stats();
  EXPECT_EQ(blurred.rendered, 0);
  EXPECT_EQ(focused.rendered, 0);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
  EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 0);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  EXPECT_EQ(now.mark_translates - was.mark_translates, 0);
}

// Select all in a document of 2,000 rows: each mounted row renders once with an overlay (a full
// mark: no component, no rect), and the placer looks at those rows alone. A row scrolling in mounts
// without the overlay (a fresh row has no range marks to keep, and only a cursor, a gap cursor or a
// node selection is predicted ahead of the placer) and the placer draws it in the same frame: a
// second render of the row.
TEST(editor_select_all_covers_mounted_rows) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = rows_2000_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  settle(screen);
  detail::EditorCore* c = page_core();
  const u32 mounted = c->row_slots.len;
  const ui::IndexRange rows = c->layout.rendered();
  REQUIRE_EQ(rows.end - rows.start, mounted);
  REQUIRE(mounted >= 20 && mounted < 100);
  const auto all_full = [&] {
    for (u32 s : c->row_slots) {
      const detail::EditorBlockSlot& b = c->slots[s];
      if (b.drawn.len != 1 || b.drawn[0].kind != detail::EditorMarkKind::full) return false;
    }
    return true;
  };
  const EditorStats was = page_editor.stats();
  const u64 visits = c->place_visits;
  screen.key(platform::Key::A, kMod);
  settle(screen);
  const EditorStats now = page_editor.stats();
  REQUIRE(page_editor.state()->selection.is_all());
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, mounted);
  EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, mounted);
  EXPECT_EQ(now.rows_mounted - was.rows_mounted, 0);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  EXPECT_EQ(now.sel_relayouts - was.sel_relayouts, 0);
  EXPECT_EQ(c->place_visits - visits, mounted);
  EXPECT_EQ(c->marked.len, mounted);
  EXPECT(all_full());
  const ui::Element* third = c->slots[slot_of(c->keys[2])].element.get();
  const Rect tb = screen.box(third);
  EXPECT_EQ(screen.pixel(whole(tb.x1) - 10, whole((tb.y0 + tb.y1) * 0.5f)), sel_ink);

  c->layout.scroll_to_offset(2400);  // 100 rows down
  settle(screen);
  const EditorStats scrolled = page_editor.stats();
  const u64 fresh = scrolled.rows_mounted - now.rows_mounted;
  EXPECT(!screen.query_by_text("Paragraph 3"));
  REQUIRE(fresh >= 20);
  EXPECT(all_full());
  EXPECT_EQ(scrolled.rows_rendered - now.rows_rendered, 2 * fresh);
  EXPECT_EQ(scrolled.sel_relayouts - now.sel_relayouts, fresh);
  EXPECT_EQ(scrolled.mark_renders - now.mark_renders, 0);
}

// "one two three" (positions 1 to 14): "two" from 5 to 8.
static void one_two_three_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  blocks.push(schema->node_type("paragraph")->create_with(nullptr, model::text_node(schema, "one two three").get()));
}
static model::StateRef one_two_three_state() { return document_state(one_two_three_blocks); }

// "one |two| three" selected, then bold over it: the row's node changes under a range that still
// reaches it. The row renders once, keeping its rect and the rect's component, which the placer
// moves over the new text: no second render in the frame, no mark render. Typing "x" over the
// range renders the row once too, its rect giving way to a caret.
TEST(editor_selection_mark_over_a_range_renders_the_row_once) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = one_two_three_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  select_range(5, 8);
  settle(screen);
  const detail::EditorCore* c = page_core();
  const u32 slot = slot_of(c->keys[0]);
  REQUIRE(slot != detail::kEditorNoSlot);
  const detail::EditorBlockSlot& b = c->slots[slot];
  REQUIRE(b.drawn.len == 1 && b.drawn[0].kind == detail::EditorMarkKind::partial);
  EditorStats was = page_editor.stats();
  EXPECT(page_editor.run(model::toggle_mark("strong")));
  settle(screen);
  EditorStats now = page_editor.stats();
  REQUIRE_EQ(page_editor.state()->doc->child(0)->child_count(), 3);  // "one ", "two" in bold, " three"
  REQUIRE(page_editor.state()->selection.from() == 5 && page_editor.state()->selection.to() == 8);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 1);
  EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 1);
  EXPECT_EQ(now.sel_relayouts - was.sel_relayouts, 0);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  REQUIRE_EQ(b.drawn.len, 1);
  EXPECT(b.drawn[0].kind == detail::EditorMarkKind::partial && b.drawn[0].bound && !b.drawn[0].hidden);
  const f32 dx = screen.box(b.element.get()).x0 - screen.box(box).x0;
  EXPECT_EQ(b.drawn[0].x0, page_editor.coords_at_pos(5).x0 - dx);
  EXPECT_EQ(b.drawn[0].x1, page_editor.coords_at_pos(8).x0 - dx);
  EXPECT_EQ(mark_top(screen, b, 0), sel_ink);

  was = now;
  ui::Event x{.type = ui::EventType::Text, .target = box, .text = "x"};
  screen.dispatch(x);
  settle(screen);
  now = page_editor.stats();
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "one x three");
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 1);
  EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 1);
  EXPECT_EQ(now.sel_relayouts - was.sel_relayouts, 0);
  REQUIRE_EQ(b.drawn.len, 1);
  EXPECT(b.drawn[0].kind == detail::EditorMarkKind::caret && b.drawn[0].bound);
}

// The same in a list of three items. "I|te|m 2" selected, then bold: the list, the item and its
// paragraph render once each (their nodes changed), the paragraph keeping its rect. "It|em 1" to
// "It|em 3" selected, then italic: the list, the three items and their paragraphs render once each,
// the first and last paragraphs keeping their rects and the second item its overlay.
TEST(editor_selection_mark_over_a_range_in_a_list_renders_once) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = short_list_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  const i32 t1 = item_text(page_editor.state().get(), 0), t2 = item_text(page_editor.state().get(), 1),
            t3 = item_text(page_editor.state().get(), 2);
  select_range(t2 + 1, t2 + 3);
  settle(screen);
  const detail::EditorCore* c = page_core();
  REQUIRE_EQ(c->marked.len, 1);
  const u32 p2 = c->marked[0];
  const detail::EditorBlockSlot& b2 = c->slots[p2];
  REQUIRE(b2.parent != detail::kEditorNoSlot && b2.drawn.len == 1 && b2.drawn[0].kind == detail::EditorMarkKind::partial);
  EditorStats was = page_editor.stats();
  EXPECT(page_editor.run(model::toggle_mark("strong")));
  settle(screen);
  EditorStats now = page_editor.stats();
  REQUIRE(page_editor.state()->selection.from() == t2 + 1 && page_editor.state()->selection.to() == t2 + 3);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 1);
  EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 3);
  EXPECT_EQ(now.sel_relayouts - was.sel_relayouts, 0);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  REQUIRE_EQ(b2.drawn.len, 1);
  EXPECT(b2.drawn[0].kind == detail::EditorMarkKind::partial && b2.drawn[0].bound && !b2.drawn[0].hidden);
  EXPECT_EQ(mark_top(screen, b2, 0), sel_ink);

  select_range(t1 + 2, t3 + 2);
  settle(screen);
  REQUIRE_EQ(c->marked.len, 3);
  was = page_editor.stats();
  EXPECT(page_editor.run(model::toggle_mark("em")));
  settle(screen);
  now = page_editor.stats();
  REQUIRE(page_editor.state()->selection.from() == t1 + 2 && page_editor.state()->selection.to() == t3 + 2);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 1);
  EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 7);
  EXPECT_EQ(now.sel_relayouts - was.sel_relayouts, 0);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  u32 partial = 0, full = 0;
  for (u32 s : c->marked) {
    const detail::EditorBlockSlot& b = c->slots[s];
    REQUIRE_EQ(b.drawn.len, 1);
    partial += b.drawn[0].kind == detail::EditorMarkKind::partial && b.drawn[0].bound ? 1 : 0;
    const bool item = b.parent != detail::kEditorNoSlot && c->slots[b.parent].parent == detail::kEditorNoSlot;
    full += b.drawn[0].kind == detail::EditorMarkKind::full && item ? 1 : 0;
  }
  EXPECT_EQ(partial, 2);
  EXPECT_EQ(full, 1);
}

// "Alpha beta ... lambda" (positions 1 to 64), then "Second" (66 to 72).
static void wide_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  const Str text = "Alpha beta gamma delta epsilon zeta eta theta iota kappa lambda";
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, text).get()));
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "Second").get()));
}
static model::StateRef wide_state() { return document_state(wide_blocks); }

// A range from "Al|pha" to "Sec|ond" in a view 800 px wide, the first paragraph on one line: a rect
// in each paragraph. Narrowed to 400 px, the first paragraph wraps onto 2 lines and its rect onto 2
// rects: that row renders once, mounting a second mark component; the second paragraph's rect keeps
// its count and moves (2 translates, no render). Widened again with the caret in "lamb|da", the
// caret goes back up to line 1 by translates alone.
TEST(editor_selection_width_change) {
  ui::testing::Screen screen({.viewport = {800, 768}});
  fail_on_errors(screen);
  page_init = wide_state;
  caret_props = caret_options();
  caret_props.classes = "h-[480px] w-full";
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  select_range(3, 69);
  settle(screen);
  const detail::EditorCore* c = page_core();
  const u32 s0 = slot_of(c->keys[0]), s1 = slot_of(c->keys[1]);
  REQUIRE(s0 != detail::kEditorNoSlot && s1 != detail::kEditorNoSlot);
  ui::Element* e0 = c->slots[s0].element.get();
  ui::Element* e1 = c->slots[s1].element.get();
  REQUIRE(e0 && e1);
  REQUIRE_EQ(screen.box(box).x1 - screen.box(box).x0, 800.0f);
  const f32 line = e1->rect.y1 - e1->rect.y0;  // "Second": one line
  REQUIRE_EQ(e0->rect.y1 - e0->rect.y0, line);
  REQUIRE(c->slots[s0].drawn.len == 1 && c->slots[s1].drawn.len == 1);
  const detail::EditorMark first = c->slots[s0].drawn[0], second = c->slots[s1].drawn[0];
  EXPECT(first.x1 == first.w && first.y1 == first.h && first.h == line);

  EditorStats was = page_editor.stats();
  screen.resize({400, 768});
  settle(screen);
  EditorStats now = page_editor.stats();
  const f32 w = e0->rect.x1 - e0->rect.x0, h = e0->rect.y1 - e0->rect.y0;
  REQUIRE(w <= 400);
  REQUIRE(h > 1.5f * line && h < 2.5f * line);  // two lines
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 1);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 1);
  EXPECT_EQ(now.mark_translates - was.mark_translates, 6);  // the moved rects 2 each, the new one bound
  const detail::EditorBlockSlot& b0 = c->slots[s0];
  REQUIRE_EQ(b0.drawn.len, 2);
  const detail::EditorMark &l1 = b0.drawn[0], &l2 = b0.drawn[1];
  EXPECT(l1.x0 == first.x0 && l1.y0 == first.y0 && l1.x1 == w && l1.y1 > l1.y0 + 0.5f * line);
  EXPECT(l2.x0 == 0 && l2.y0 == l1.y1 && l2.x1 == w && l2.y1 == h);
  EXPECT(l1.w == w && l1.h == h && l2.w == w && l2.h == h && l2.bound);
  REQUIRE_EQ(c->slots[s1].drawn.len, 1);
  const detail::EditorMark& moved = c->slots[s1].drawn[0];
  EXPECT(moved.x0 == 0 && moved.x1 == second.x1);
  EXPECT(moved.w == e1->rect.x1 - e1->rect.x0 && moved.w < second.w);

  move_caret(62);
  settle(screen);
  REQUIRE(drawn_caret());
  EXPECT(drawn_caret()->y0 > 0.5f * line);  // line 2
  was = page_editor.stats();
  screen.resize({800, 768});
  settle(screen);
  now = page_editor.stats();
  REQUIRE_EQ(e0->rect.y1 - e0->rect.y0, line);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  EXPECT_EQ(now.mark_translates - was.mark_translates, 2);
  REQUIRE(drawn_caret());
  EXPECT(drawn_caret()->y0 < 0.5f * line);  // line 1
  EXPECT_EQ(page_editor.caret_box(), page_editor.coords_at_pos(62));
}

// Shift+Right at the end of the first cell's (empty) paragraph selects the cell (the tables
// plugin's CellSelection), and again the cell beside it. Each selected cell shows an overlay (a
// full mark): the cell renders again (and its paragraph, dropping the caret), and no row or mark
// component renders. The table, its rows and the other cells hold no mark.
TEST(editor_shift_right_cell_selection) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = table_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(4);
  settle(screen);
  const detail::EditorCore* c = page_core();
  const u32 table = slot_of(c->keys[0]);
  REQUIRE(table != detail::kEditorNoSlot && c->slots[table].shown.keys.len == 2);
  const u32 row1 = slot_of(c->slots[table].shown.keys[0]), row2 = slot_of(c->slots[table].shown.keys[1]);
  REQUIRE(row1 != detail::kEditorNoSlot && row2 != detail::kEditorNoSlot);
  REQUIRE(c->slots[row1].shown.keys.len == 2 && c->slots[row2].shown.keys.len == 2);
  const u32 cells[] = {slot_of(c->slots[row1].shown.keys[0]), slot_of(c->slots[row1].shown.keys[1]),
                       slot_of(c->slots[row2].shown.keys[0]), slot_of(c->slots[row2].shown.keys[1])};
  for (u32 cell : cells) REQUIRE(cell != detail::kEditorNoSlot);
  const auto probe = [&](u32 cell) {  // in the cell's indentation
    const Rect r = screen.box(c->slots[cell].element.get());
    return screen.pixel(whole(r.x0) + 2, whole((r.y0 + r.y1) * 0.5f));
  };
  const Color plain = probe(cells[0]);
  EXPECT(plain != sel_ink);

  EditorStats was = page_editor.stats();
  shift_key(screen, box, platform::Key::Right);
  EditorStats now = page_editor.stats();
  model::StateRef s = page_editor.state();
  REQUIRE(model::is_cell_selection(s->selection));
  EXPECT(s->selection.anchor() == 2 && s->selection.head() == 2);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
  EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 2);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  REQUIRE_EQ(c->slots[cells[0]].drawn.len, 1);
  EXPECT(c->slots[cells[0]].drawn[0].kind == detail::EditorMarkKind::full);
  const u32 unmarked[] = {table, row1, row2, cells[1], cells[2], cells[3]};
  for (u32 other : unmarked) EXPECT_EQ(c->slots[other].drawn.len, 0);
  EXPECT(!drawn_caret());
  EXPECT_EQ(probe(cells[0]), sel_ink);
  EXPECT_EQ(probe(cells[1]), plain);

  was = now;
  shift_key(screen, box, platform::Key::Right);
  now = page_editor.stats();
  s = page_editor.state();
  REQUIRE(model::is_cell_selection(s->selection));
  EXPECT(s->selection.anchor() == 2 && s->selection.head() == 6);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
  EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 1);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  for (u32 i = 0; i < 2; ++i) {
    REQUIRE_EQ(c->slots[cells[i]].drawn.len, 1);
    EXPECT(c->slots[cells[i]].drawn[0].kind == detail::EditorMarkKind::full);
  }
  const u32 still[] = {table, row1, row2, cells[2], cells[3]};
  for (u32 other : still) EXPECT_EQ(c->slots[other].drawn.len, 0);
  EXPECT_EQ(probe(cells[0]), sel_ink);
  EXPECT_EQ(probe(cells[1]), sel_ink);
  EXPECT_EQ(probe(cells[2]), plain);
}

// A multi selection (cursors at 1, 4 and 8, the last the main part, and the range 5 to 7) paints
// every part: the main cursor's caret, which blinks, a caret at each other cursor, which does not,
// and the range's rect. Without the focus no caret shows and the rect mutes; blur and focus render
// nothing.
TEST(editor_multi_selection_paints_every_part) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = spaces_state;
  caret_props = caret_options(3);
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(8);
  settle(screen);
  const model::Node* doc = page_editor.state()->doc.get();
  const model::Selection parts[] = {model::text_selection(doc, 1), model::text_selection(doc, 4),
                                    model::text_selection(doc, 5, 7), model::text_selection(doc, 8)};
  EditorStats was = page_editor.stats();
  model::Transaction tr = page_editor.state()->tr();
  tr.set_selection(model::multi_selection({parts, IW_COUNT(parts)}));
  EXPECT(page_editor.dispatch(tr));
  settle(screen);
  EditorStats now = page_editor.stats();
  const model::StateRef s = page_editor.state();
  REQUIRE(s->selection.is_multi() && s->selection.part_count() == 4);
  EXPECT_EQ(s->selection.main().head(), 8);
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 2);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 3);
  const detail::EditorCore* c = page_core();
  const detail::EditorBlockSlot& b0 = c->slots[slot_of(c->keys[0])];
  const detail::EditorBlockSlot& b1 = c->slots[slot_of(c->keys[1])];
  REQUIRE(b0.drawn.len == 1 && b1.drawn.len == 3);
  EXPECT(b0.drawn[0].kind == detail::EditorMarkKind::caret && b0.drawn[0].extra);
  EXPECT(b1.drawn[0].kind == detail::EditorMarkKind::caret && !b1.drawn[0].extra);
  EXPECT(b1.drawn[1].kind == detail::EditorMarkKind::caret && b1.drawn[1].extra);
  EXPECT(b1.drawn[2].kind == detail::EditorMarkKind::partial);
  const Rect view = screen.box(box);
  const auto at = [&](i32 pos) {  // the center column of pos's 3 px caret
    const Rect r = page_editor.coords_at_pos(pos);
    return screen.pixel((i32)(view.x0 + r.x0) + 1, (i32)(view.y0 + (r.y0 + r.y1) * 0.5f));
  };
  const auto shown = [&](bool head, bool others) {
    return b1.drawn[0].hidden != head && b1.drawn[1].hidden != others && b0.drawn[0].hidden != others;
  };
  EXPECT(shown(true, true));
  EXPECT_EQ(at(8), caret_ink);
  EXPECT_EQ(at(4), caret_ink);
  EXPECT_EQ(at(1), caret_ink);
  EXPECT_EQ(mark_top(screen, b1, 2), sel_ink);

  screen.advance(500);  // the main caret's first off phase
  EXPECT(shown(false, true));
  EXPECT(at(8) != caret_ink);
  EXPECT_EQ(at(4), caret_ink);

  was = page_editor.stats();
  screen.blur();
  EXPECT(shown(false, false));
  EXPECT(at(4) != caret_ink && at(1) != caret_ink);
  EXPECT_EQ(mark_top(screen, b1, 2), sel_blurred);
  screen.focus(box);
  EXPECT(shown(true, true));
  EXPECT_EQ(at(8), caret_ink);
  EXPECT_EQ(at(1), caret_ink);
  now = page_editor.stats();
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
}

// ---- Mouse

// A primary press at window point p, the pointer moving there first: the clicks-th press in a row
// (2: a double click), with mods. mouse_up lifts the button there.
static void mouse_down(ui::testing::Screen& screen, V2 p, u8 clicks = 1, u8 mods = 0) {
  screen.pointer_move(p);
  platform::Event e = {
      .kind = platform::EventKind::MouseDown, .mods = mods, .button = platform::MouseButton::Left, .clicks = clicks, .pos = p};
  e.time = screen.clock;
  screen.rt.input(e);
  screen.act();
}
static void mouse_up(ui::testing::Screen& screen, V2 p) {
  platform::Event e = {.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = p};
  e.time = screen.clock;
  screen.rt.input(e);
  screen.act();
}
static void mouse_click(ui::testing::Screen& screen, V2 p, u8 clicks = 1, u8 mods = 0) {
  mouse_down(screen, p, clicks, mods);
  mouse_up(screen, p);
}

// The window point dx px right of where a caret at pos shows, halfway down its line.
static V2 point_of(ui::testing::Screen& screen, i32 pos, f32 dx = 0) {
  const Rect view = screen.box(screen.get_by_role(ui::Role::Textbox, "Editor"));
  const Rect r = page_editor.coords_at_pos(pos);
  return {view.x0 + r.x0 + dx, view.y0 + (r.y0 + r.y1) * 0.5f};
}

// The center of an element's box in the window.
static V2 center_of(ui::testing::Screen& screen, const ui::Element* el) {
  const Rect r = screen.box(el);
  return {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f};
}

static bool selected(i32 anchor, i32 head) {
  const model::Selection& s = page_editor.state()->selection;
  return s.anchor() == anchor && s.head() == head;
}

// A press right of a line's end, below the last row or in a list's indentation puts the caret at
// the stop nearest the pointer on the nearest line: P's end (15), the last line's stop under the
// pointer (22, after "h\xC3\xA9"), an item's start. pos_at_point says the same without a press. In a
// list of 2,000 items a press looks at 13 boxes: the row, 11 items (a binary search over their
// tops) and the item's paragraph.
TEST(editor_click_padding_snaps) {
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = mixed_state;
    screen.mount(editor_page);
    ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
    const Rect view = screen.box(box);
    EXPECT_EQ(page_editor.pos_at_point({400, 12}), 15);
    mouse_click(screen, {view.x0 + 400, view.y0 + 12});
    EXPECT(screen.doc.focus == box);
    EXPECT(selected(15, 15));

    const f32 x22 = page_editor.coords_at_pos(22).x0;
    EXPECT_EQ(page_editor.pos_at_point({x22 + 1, 400}), 22);
    mouse_click(screen, {view.x0 + x22 + 1, view.y0 + 400});
    EXPECT(selected(22, 22));
  }
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = long_list_state;
    screen.mount(editor_page);
    const Rect view = screen.box(screen.get_by_role(ui::Role::Textbox, "Editor"));
    const i32 start = item_text(page_editor.state().get(), 1);  // "Item 2"
    const Rect r = page_editor.coords_at_pos(start);
    REQUIRE(r.x0 > 4);  // the list's indentation
    const u64 visits = page_editor.stats().hit_visits;
    mouse_click(screen, {view.x0 + 2, view.y0 + (r.y0 + r.y1) * 0.5f});
    EXPECT(selected(start, start));
    const u64 visited = page_editor.stats().hit_visits - visits;
    EXPECTF(visited == 13, "%llu boxes", (unsigned long long)visited);
    if (test::verbose()) log_info("2,000 items: a press looked at %llu boxes", (unsigned long long)visited);
  }
}

// A press on the chip selects it as a node: the ring on the chip, no caret. A press on a horizontal
// rule, a block atom, selects the rule (7); a drag from "Above" onto it covers it, the head at the
// start of "Below" (3 to 9).
TEST(editor_click_chip_node_selection) {
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = mixed_state;
    screen.mount(editor_page);
    const detail::EditorCore* c = page_core();
    ui::Element* owner = c->slots[slot_of(c->keys[0])].element.get();
    ui::Element* chip = child_of(owner, 0, false);
    REQUIRE(chip);
    mouse_click(screen, center_of(screen, chip));
    REQUIRE(page_editor.state()->selection.is_node());
    EXPECT_EQ(page_editor.state()->selection.from(), 5);
    EXPECT(find(chip->classes, "ring-2 ring-inset ring-ring") >= 0);
    EXPECT_EQ(child_count(owner), 3);  // "Ask ", the chip and " about it": no caret
    EXPECT(!drawn_caret());
  }
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = rule_state;
    screen.mount(editor_page);
    const detail::EditorCore* c = page_core();
    ui::Element* rule = c->slots[slot_of(c->keys[1])].element.get();
    REQUIRE(rule);
    mouse_click(screen, center_of(screen, rule));
    REQUIRE(page_editor.state()->selection.is_node());
    EXPECT_EQ(page_editor.state()->selection.from(), 7);
    EXPECT(find(rule->last->classes, "ring-2 ring-inset ring-ring") >= 0);

    mouse_down(screen, point_of(screen, 3));  // "Ab|ove"
    screen.pointer_move(center_of(screen, rule));
    EXPECT(page_editor.state()->selection.is_text());
    EXPECT(selected(3, 9));
    mouse_up(screen, center_of(screen, rule));
  }
}

// A double click selects the word under the pointer ("about", 7 to 12) or the chip (5 to 6), a
// triple click the textblock (1 to 15). A drag after a double click extends by words and keeps the
// pressed word: on to "it" gives 7 to 15, back over it to "Ask" 12 to 1.
TEST(editor_double_triple_click) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = mixed_state;
  screen.mount(editor_page);
  const V2 about = point_of(screen, 9);  // "ab|out"
  mouse_click(screen, about);
  EXPECT(selected(9, 9));
  mouse_click(screen, about, 2);
  EXPECT(selected(7, 12));
  mouse_click(screen, about, 3);
  EXPECT(selected(1, 15));

  const detail::EditorCore* c = page_core();
  const V2 chip = center_of(screen, child_of(c->slots[slot_of(c->keys[0])].element.get(), 0, false));
  mouse_click(screen, chip);
  EXPECT(page_editor.state()->selection.is_node());
  mouse_click(screen, chip, 2);
  EXPECT(page_editor.state()->selection.is_text());
  EXPECT(selected(5, 6));

  mouse_down(screen, about, 2);
  EXPECT(selected(7, 12));
  screen.pointer_move(point_of(screen, 14));  // "i|t"
  EXPECT(selected(7, 15));
  screen.pointer_move(point_of(screen, 2));  // "A|sk"
  EXPECT(selected(12, 1));
  mouse_up(screen, point_of(screen, 2));
  EXPECT(selected(12, 1));
}

// Shift+click extends the selection from its anchor: a caret in "about" (9), then Shift+click after
// "h\xC3\xA9" in the third paragraph gives 9 to 22, and in "Ask" 9 to 2. From the chip's node
// selection it extends from the chip, covering it: 5 to 22.
TEST(editor_shift_click_extends) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = mixed_state;
  screen.mount(editor_page);
  mouse_click(screen, point_of(screen, 9));
  mouse_click(screen, point_of(screen, 22), 1, platform::ModShift);
  EXPECT(selected(9, 22));
  mouse_click(screen, point_of(screen, 2), 1, platform::ModShift);
  EXPECT(selected(9, 2));

  const detail::EditorCore* c = page_core();
  mouse_click(screen, center_of(screen, child_of(c->slots[slot_of(c->keys[0])].element.get(), 0, false)));
  EXPECT(page_editor.state()->selection.is_node());
  mouse_click(screen, point_of(screen, 22), 1, platform::ModShift);
  EXPECT(selected(5, 22));
}

// A drag 40 px below the view scrolls the list 20 px a 16 ms tick (half the distance: under two
// lines) and the head follows to the bottom row's stop under the pointer; the pressed row scrolling
// out of the list's window does not end the drag. The release stops the timer.
TEST(editor_drag_autoscroll) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = rows_2000_state;
  screen.mount(editor_page);
  const Rect view = screen.box(screen.get_by_role(ui::Role::Textbox, "Editor"));
  const detail::EditorCore* c = page_core();
  const i32 p2 = page_editor.state()->doc->content().offset_at(1) + 1;  // "Paragraph 2"
  const V2 from = point_of(screen, p2 + 4);                              // "Para|graph 2"
  mouse_down(screen, from);
  EXPECT(selected(p2 + 4, p2 + 4));
  const V2 below = {from.x, view.y1 + 40};
  screen.pointer_move(below);
  EXPECT(c->drag.active && c->drag.armed);
  // The point clamps into the view: the bottom row's stop under the pointer.
  const V2 bottom = {from.x - view.x0, view.y1 - view.y0 - 0.5f};
  EXPECT_EQ(page_editor.state()->selection.head(), page_editor.pos_at_point(bottom));
  const f64 start = c->layout.scroll_offset();
  screen.advance(16);
  EXPECT_EQ(c->layout.scroll_offset() - start, 20.0);
  EXPECT_EQ(page_editor.state()->selection.anchor(), p2 + 4);
  EXPECT_EQ(page_editor.state()->selection.head(), page_editor.pos_at_point(bottom));
  screen.advance(16 * 49);
  EXPECT_EQ(c->layout.scroll_offset() - start, 1000.0);
  EXPECT(!c->layout.row_element(1));  // the pressed row
  EXPECT(c->drag.active && c->drag.armed);
  const i32 head = page_editor.state()->selection.head();
  EXPECT_EQ(head, page_editor.pos_at_point(bottom));
  EXPECT_EQ(page_editor.state()->selection.anchor(), p2 + 4);
  EXPECT(head > page_editor.state()->doc->content().offset_at(40));

  mouse_up(screen, below);
  EXPECT(!c->drag.active && !c->drag.armed);
  const f64 released = c->layout.scroll_offset();
  screen.advance(100);
  EXPECT_EQ(c->layout.scroll_offset(), released);
  EXPECT_EQ(page_editor.state()->selection.head(), head);
}

// A press right after Enter, before a frame, waits for the layout showing the split and replays
// after it: it lands in "WWW", now the second paragraph, where the old layout showed the i's.
// pos_at_point says -1 meanwhile.
TEST(editor_press_after_edit_waits_for_layout) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = wait_state;
  screen.mount(editor_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  const i32 p2 = page_editor.state()->doc->content().offset_at(1) + 1;  // the i's
  const V2 p = point_of(screen, p2 + 8);                                 // after 8 i's
  const V2 in_view = {p.x - screen.box(box).x0, p.y - screen.box(box).y0};
  EXPECT_EQ(page_editor.pos_at_point(in_view), p2 + 8);
  screen.pointer_move(p);
  const EditorStats was = page_editor.stats();
  ui::Event enter{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::Enter};
  screen.dispatch(enter);
  platform::Event down = {.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = p};
  down.time = screen.clock;
  screen.rt.input(down);
  EXPECT(selected(3, 3));  // the split's caret, at the start of "WWW"
  EXPECT_EQ(page_editor.pos_at_point(in_view), -1);
  settle(screen);
  EXPECT_EQ(page_editor.stats().replayed_input - was.replayed_input, 1);
  const i32 head = page_editor.state()->selection.head();
  EXPECTF(head > 3 && head <= 6, "head %d", head);  // in "WWW" (3 to 6)
  EXPECT_EQ(head, page_editor.pos_at_point(in_view));
  mouse_up(screen, p);
  EXPECT(selected(head, head));
}

// ---- Hooks

// "Ask @Dana about it" (0 to 16, the chip between 5 and 6), "Second" (16 to 24, its text from 17)
// and a horizontal rule (24).
static void hook_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  blocks.push(ask_paragraph(schema));
  blocks.push(schema->node_type("paragraph")->create_with(nullptr, model::text_node(schema, "Second").get()));
  blocks.push(schema->node_type("horizontal_rule")->create());
}

// bg-destructive and bg-chart-4 in the light theme.
static const Color destructive_ink = rgb(0xEF4444), chart_ink = rgb(0xE8C468);

// A look: the caret in destructive after position 10, a range in chart-4 in a block holding
// "about" and a selected mention's ring in destructive. A second look, of lower priority, rings
// every selected node in chart-4: the first's empty answer for other nodes passes to it.
static Str caret_after_10(const model::EditorState& s) { return s.selection.head() > 10 ? Str("bg-destructive") : Str(); }
static Str about_range(const model::EditorState&, const model::Node* block) {
  bool about = false;
  block->for_each(
      [&](const model::Node* child, i32, i32) { about = about || (child->is_text() && find(child->text(), "about") >= 0); });
  return about ? Str("bg-chart-4") : Str();
}
static Str mention_frame(const model::EditorState&, const model::Node* node) {
  return node->type->name == "mention" ? Str("ring-2 ring-inset ring-destructive") : Str();
}
static Str any_frame(const model::EditorState&, const model::Node*) { return "ring-2 ring-inset ring-chart-4"; }
static model::StateRef look_state() {
  static const EditorMarksLook look = {
      .caret_classes = caret_after_10, .selection_classes = about_range, .frame_classes = mention_frame};
  static const EditorMarksLook rings = {.frame_classes = any_frame};
  static const model::PluginExtension look_hooks[] = {{&kEditorMarksKey, &look}};
  static const model::PluginExtension ring_hooks[] = {{&kEditorMarksKey, &rings}};
  model::PluginRef plugins[] = {model::blocks_plugin(),
                                model::history_plugin(),
                                model::marks_plugin(),
                                model::mention_plugin(),
                                model::horizontal_rule_plugin(),
                                model::plugin_create({.name = "rings", .extensions = {ring_hooks, 1}}),
                                model::plugin_create({.name = "look", .priority = 200, .extensions = {look_hooks, 1}})};
  return state_of({plugins, IW_COUNT(plugins)}, hook_blocks);
}

// A plugin's classes replace the defaults of the marks it answers for, and a mark keeps its
// component while its answer stays: the caret turns destructive from 10 to 11 (its textblock and
// the caret render again) and moves from 11 to 12 by translates alone. A range from "A|sk" to
// "Se|cond" (2 to 19) is chart-4 in "Ask @Dana about it", on its chip too (which keeps its ring),
// and the selection's color in "Second"; Shift+Right then renders nothing. Select all colors the
// first block's overlay chart-4, through its chip. The selected mention's ring is destructive, the
// rule's chart-4 from the second look.
TEST(editor_selection_hook_paint) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = look_state;
  caret_props = caret_options(3);
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(10);
  settle(screen);
  const Rect view = screen.box(box);
  const auto caret_px = [&] {  // the center column of the 3 px caret, halfway down
    const Rect r = page_editor.caret_box();
    return screen.pixel((i32)(view.x0 + r.x0) + 1, (i32)(view.y0 + (r.y0 + r.y1) * 0.5f));
  };
  REQUIRE(drawn_caret());
  EXPECT_EQ(drawn_caret()->look, 0u);
  EXPECT_EQ(caret_px(), caret_ink);

  EditorStats was = page_editor.stats();
  move_caret(11);
  settle(screen);
  EditorStats now = page_editor.stats();
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 1);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 1);
  REQUIRE(drawn_caret());
  EXPECT(drawn_caret()->look != 0);
  EXPECT_EQ(caret_px(), destructive_ink);
  was = now;
  move_caret(12);
  settle(screen);
  now = page_editor.stats();
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  EXPECT_EQ(now.mark_translates - was.mark_translates, 2);
  EXPECT_EQ(caret_px(), destructive_ink);

  const detail::EditorCore* c = page_core();
  const detail::EditorBlockSlot& b1 = c->slots[slot_of(c->keys[0])];
  const detail::EditorBlockSlot& b2 = c->slots[slot_of(c->keys[1])];
  ui::Element* chip = child_of(b1.element.get(), 0, false);
  REQUIRE(chip);
  const Rect cb = screen.box(chip);
  const i32 x = whole((cb.x0 + cb.x1) * 0.5f), y = (i32)floorf(cb.y0) + 1;  // above the label's ink
  select_range(2, 19);
  settle(screen);
  REQUIRE(b1.drawn.len == 2 && b2.drawn.len == 1);
  EXPECT(b1.drawn[0].kind == detail::EditorMarkKind::partial && b1.drawn[0].look);
  EXPECT(b1.drawn[1].kind == detail::EditorMarkKind::covered && b1.drawn[1].look);
  EXPECT(b2.drawn[0].kind == detail::EditorMarkKind::partial && !b2.drawn[0].look);
  const Rect ob = screen.box(b1.element.get());
  const detail::EditorMark& m = b1.drawn[0];
  EXPECT_EQ(screen.pixel(whole(ob.x0 + m.x1) - 2, whole(ob.y0 + m.y0) + 1), chart_ink);  // inside its right end
  EXPECT(find(chip->classes, "bg-chart-4") >= 0 && find(chip->classes, "bg-(--iw-sel)") < 0);
  EXPECT(find(chip->classes, "ring-1 ring-selection-foreground") >= 0);
  EXPECT_EQ(screen.pixel(x, y), chart_ink);
  EXPECT_EQ(mark_top(screen, b2, 0), sel_ink);
  was = page_editor.stats();
  shift_key(screen, box, platform::Key::Right);
  REQUIRE(selected(2, 20));
  now = page_editor.stats();
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);

  screen.key(platform::Key::A, kMod);
  settle(screen);
  REQUIRE(page_editor.state()->selection.is_all());
  REQUIRE(b1.drawn.len == 1 && b2.drawn.len == 1);
  EXPECT(b1.drawn[0].kind == detail::EditorMarkKind::full && b1.drawn[0].look && !b2.drawn[0].look);
  EXPECT(find(chip->classes, "bg-(--iw-chip)") >= 0);
  const auto right_px = [&](const detail::EditorBlockSlot& b) {  // right of the text, halfway down
    const Rect r = screen.box(b.element.get());
    return screen.pixel(whole(r.x1) - 10, whole((r.y0 + r.y1) * 0.5f));
  };
  EXPECT_EQ(right_px(b1), chart_ink);
  EXPECT_EQ(screen.pixel(x, y), chart_ink);  // the chip lets the overlay show
  EXPECT_EQ(right_px(b2), sel_ink);

  select_node(5);
  settle(screen);
  EXPECT(find(chip->classes, "ring-2 ring-inset ring-destructive") >= 0 && find(chip->classes, "ring-ring") < 0);
  EXPECT_EQ(screen.pixel((i32)ceilf(cb.x1) - 2, whole((cb.y0 + cb.y1) * 0.5f)), destructive_ink);  // inside its right edge
  select_node(24);
  settle(screen);
  ui::Element* rule = c->slots[slot_of(c->keys[2])].element.get();
  REQUIRE(rule && rule->last);
  EXPECT(find(rule->last->classes, "ring-2 ring-inset ring-chart-4") >= 0);
  const Rect rb = screen.box(rule);
  EXPECT_EQ(screen.pixel((i32)floorf(rb.x0) + 1, whole((rb.y0 + rb.y1) * 0.5f)), chart_ink);  // inside its left edge
}

// Pointer hooks: the first records the presses it gets and takes them while `take` is set, after
// inserting "x" at 1 while `edit` is; the second, edit-only and of lower priority, counts them.
struct HookLog {
  bool take = false, edit = false;
  u32 first = 0, second = 0;
  EditorPress press;
};
static HookLog hooked;
static bool first_down(model::ViewLike* view, const EditorPress& press) {
  ++hooked.first;
  hooked.press = press;
  if (hooked.edit) {
    model::Transaction tr = view->state->tr();
    tr.insert_text("x", 1);
    view->dispatch(view, tr);
  }
  return hooked.take;
}
static bool second_down(model::ViewLike*, const EditorPress&) {
  ++hooked.second;
  return false;
}
static model::StateRef pointer_state() {
  static const EditorPointer first = {.pointer_down = first_down};
  static const EditorPointer second = {.pointer_down = second_down};
  static const model::PluginExtension first_hooks[] = {{&kEditorPointerKey, &first}};
  static const model::PluginExtension second_hooks[] = {{&kEditorPointerKey, &second}};
  model::PluginRef plugins[] = {model::blocks_plugin(),
                                model::history_plugin(),
                                model::marks_plugin(),
                                model::mention_plugin(),
                                model::horizontal_rule_plugin(),
                                model::plugin_create({.name = "second", .edit_only = true, .extensions = {second_hooks, 1}}),
                                model::plugin_create({.name = "first", .priority = 200, .extensions = {first_hooks, 1}})};
  return state_of({plugins, IW_COUNT(plugins)}, hook_blocks);
}

// Presses reach the plugins' pointer_down hooks first, in priority order. A double click with Shift
// on the chip that the first takes moves no caret, starts no drag and does not reach the second; it
// says the stop, the chip (the mention at 5), the point in the chip's box, the clicks, the button
// and the mods. Not taken, a press on the chip selects it, one on "ab|out" puts the caret there (no
// chip: the paragraph is the node) and one on the rule selects it; a right press reaches the hooks
// alone. A press waiting for the layout after Enter reaches them when it replays. Read-only, the
// first hook's edit is dropped, the edit-only hook left out and the press puts the caret.
TEST(editor_pointer_hook_first) {
  hooked = {};
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = pointer_state;
    screen.mount(editor_page);
    ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
    screen.focus(box);
    move_caret(1);
    settle(screen);
    const detail::EditorCore* c = page_core();
    ui::Element* owner = c->slots[slot_of(c->keys[0])].element.get();
    ui::Element* chip = child_of(owner, 0, false);
    REQUIRE(chip);
    const Rect cb = screen.box(chip), ob = screen.box(owner);
    const V2 on_chip = center_of(screen, chip);
    hooked.take = true;
    const EditorStats was = page_editor.stats();
    mouse_down(screen, on_chip, 2, platform::ModShift);
    EXPECT(hooked.first == 1 && hooked.second == 0);
    EXPECT(selected(1, 1));
    EXPECT(!c->drag.active);
    mouse_up(screen, on_chip);
    settle(screen);
    EXPECT_EQ(page_editor.stats().rows_rendered - was.rows_rendered, 0);
    const EditorPress& p = hooked.press;
    EXPECTF(p.pos == 5 || p.pos == 6, "pos %d", p.pos);
    EXPECT_EQ(p.node_pos, 5);
    EXPECT(p.node == page_editor.state()->doc->child(0)->child(1));
    EXPECT(fabsf(p.local.x - (on_chip.x - cb.x0)) < 0.01f && fabsf(p.local.y - (on_chip.y - cb.y0)) < 0.01f);
    EXPECT(p.clicks == 2 && p.button == platform::MouseButton::Left && p.mods == platform::ModShift);

    hooked.take = false;
    mouse_click(screen, on_chip);
    EXPECT(hooked.first == 2 && hooked.second == 1);
    REQUIRE(page_editor.state()->selection.is_node());
    EXPECT_EQ(page_editor.state()->selection.from(), 5);
    const V2 on_about = point_of(screen, 9);  // "ab|out"
    mouse_click(screen, on_about);
    EXPECT(selected(9, 9));
    EXPECT(p.pos == 9 && p.node_pos == -1 && p.node == page_editor.state()->doc->child(0));
    EXPECT(fabsf(p.local.x - (on_about.x - ob.x0)) < 0.01f && fabsf(p.local.y - (on_about.y - ob.y0)) < 0.01f);
    ui::Element* rule = c->slots[slot_of(c->keys[2])].element.get();
    REQUIRE(rule);
    mouse_click(screen, center_of(screen, rule));
    EXPECT(p.node_pos == 24 && p.node == page_editor.state()->doc->child(2));
    REQUIRE(page_editor.state()->selection.is_node());
    EXPECT_EQ(page_editor.state()->selection.from(), 24);
    const u32 first = hooked.first, second = hooked.second;
    const V2 at3 = point_of(screen, 3);  // "As|k"
    screen.pointer_down(at3, platform::MouseButton::Right);
    EXPECT(hooked.first == first + 1 && hooked.second == second + 1);
    EXPECT(p.button == platform::MouseButton::Right && p.pos == 3);
    EXPECT(page_editor.state()->selection.is_node() && page_editor.state()->selection.from() == 24);
    EXPECT(!c->drag.active);
    screen.pointer_up(at3, platform::MouseButton::Right);

    hooked.take = true;
    move_caret(12);  // "about|"
    settle(screen);
    screen.pointer_move(at3);
    ui::Event enter{.type = ui::EventType::KeyDown, .target = box, .key = platform::Key::Enter};
    screen.dispatch(enter);
    const i32 split = page_editor.state()->selection.head();
    const u32 waiting = hooked.first;
    platform::Event down = {
        .kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = at3};
    down.time = screen.clock;
    screen.rt.input(down);
    EXPECT_EQ(hooked.first, waiting);
    settle(screen);
    EXPECT_EQ(hooked.first, waiting + 1);
    EXPECT_EQ(p.pos, 3);
    EXPECT(selected(split, split));
    mouse_up(screen, at3);
  }
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = pointer_state;
    screen.mount(read_only_page);
    hooked.take = false;
    hooked.edit = true;
    const u32 first = hooked.first, second = hooked.second;
    const EditorStats was = page_editor.stats();
    mouse_click(screen, point_of(screen, 3));  // the first hook still inserts "x"
    EXPECT(hooked.first == first + 1 && hooked.second == second);
    EXPECT_EQ(page_editor.stats().refused - was.refused, 1);
    EXPECT_EQ(page_editor.state()->doc->child(0)->child(0)->text(), "Ask ");
    EXPECT(selected(3, 3));
  }
  hooked = {};
}

// Two hooks: the first inserts "x" at 1 and returns false. The press stops there: the second hook
// does not get it, and the view moves no caret (the press's positions are stale) and starts no
// drag. The caret at "about|" (12) maps through the edit to 13.
TEST(editor_pointer_hook_edit_ends_the_press) {
  hooked = {.edit = true};
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = pointer_state;
  screen.mount(editor_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  move_caret(12);
  settle(screen);
  const V2 at3 = point_of(screen, 3);  // "As|k"
  mouse_down(screen, at3);
  EXPECT(hooked.first == 1 && hooked.second == 0);
  EXPECT_EQ(page_editor.state()->doc->child(0)->child(0)->text(), "xAsk ");
  EXPECT(selected(13, 13));
  EXPECT(!page_core()->drag.active);
  mouse_up(screen, at3);
  hooked = {};
}

// A composition draws with the fields of the text it commits as, in the preedit's color in place
// of a link's or a highlight's: the stored marks, else the marks an insert over its range takes.

// "a bold c" with "bold" strong, over positions 3 to 7.
static void bold_word_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Part parts[] = {{"a "}, {"bold", "strong"}, {" c"}};
  push_paragraph(schema, blocks, {parts, IW_COUNT(parts)});
}
// "H2O" with the 2 a subscript, over positions 2 to 3.
static void formula_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Part parts[] = {{"H"}, {"2", "subscript"}, {"O"}};
  push_paragraph(schema, blocks, {parts, IW_COUNT(parts)});
}
static model::StateRef bold_word_state() { return marks_state(bold_word_blocks); }
static model::StateRef formula_state() { return marks_state(formula_blocks); }

// The code block "let x" over positions 1 to 6, in marks_state's plugins and code blocks. A code
// block allows no marks.
static void let_x_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  blocks.push(schema->node_type("code_block")->create_with(nullptr, model::text_node(schema, "let x").get()));
}
static model::StateRef let_x_state() {
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::marks_plugin(), model::mention_plugin(),
                                model::markdown_shortcuts_plugin(), model::links_plugin(), model::code_block_plugin()};
  return state_of({plugins, IW_COUNT(plugins)}, let_x_blocks);
}
// "see [**docs**](x) now": docs is a strong link over positions 5 to 9, and no text is strong alone.
static void strong_link_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const Part parts[] = {{"see "}, {"docs", "link", "strong"}, {" now"}};
  push_paragraph(schema, blocks, {parts, IW_COUNT(parts)});
}
static model::StateRef strong_link_state() { return marks_state(strong_link_blocks); }

// The fields of the run over bytes [from, to) of a text element, its color left out (fields_of):
// "" where no run covers them.
static String fields_over(ui::Element* el, u32 from, u32 to) {
  ui::TextRuns* runs = el ? el->text_runs() : nullptr;
  for (u32 i = 0; runs && i < runs->len; ++i) {
    const text::ColorRun& r = runs->data()[i];
    if (r.from <= from && to <= r.to) return fields_of(r);
  }
  return String();
}

// Commits text over [from, to) the way an input method does: the preedit goes, then a transaction
// inserts the text over the same range.
static void commit_text(ui::testing::Screen& screen, i32 from, i32 to, Str text) {
  page_editor.clear_preedit();
  model::Transaction tr = page_editor.state()->tr();
  tr.insert_text(text, from, to);
  EXPECT(page_editor.dispatch(tr));
  screen.act();
}

// In "a bold c", XY composed after "bo" draws bold, as it does once committed (it drew in the
// regular weight). A change of the composition renders its row and its block once and shapes once.
TEST(editor_view_preedit_in_bold_text_draws_bold) {
  ui::testing::Screen screen;
  mount_font_spans(screen, bold_word_state);
  EXPECT(page_editor.set_preedit(5, 5, "X"));
  screen.act();
  const EditorStats was = page_editor.stats();
  const text::TextWork work = text::text_work();
  const u64 heap = heap_alloc_count();
  EXPECT(page_editor.set_preedit(5, 5, "XY"));
  screen.act();
  const u64 allocs = heap_alloc_count() - heap;
  const EditorStats now = page_editor.stats();
  const u64 shapes = text::text_work().shapes - work.shapes;
  EXPECT_EQ(runs_of(screen.get_by_text("a boXYld c")).str(), "2..4 bold, 4..6 ink 2 bold, 6..8 bold");
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 1);
  EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 1);
  EXPECT_EQ(shapes, 1);
  if (test::verbose())
    log_info("a preedit change: %llu view allocations, %llu in all", (unsigned long long)(now.view_allocs - was.view_allocs),
             (unsigned long long)allocs);
}

// In "x `code` y", XY composed after "co" takes the mono face.
TEST(editor_view_preedit_in_code_draws_mono) {
  ui::testing::Screen screen;
  mount_font_spans(screen, code_span_state);
  EXPECT(page_editor.set_preedit(5, 5, "XY"));
  screen.act();
  EXPECT_EQ(runs_of(screen.get_by_text("x coXYde y")).str(), "2..4 mono, 4..6 ink 2 mono, 6..8 mono");
}

// In "see [docs](x) now", XY composed after "do" keeps the link's underline in the preedit's color.
TEST(editor_view_preedit_in_a_link_draws_its_underline) {
  ui::testing::Screen screen;
  mount_font_spans(screen, link_blocks_state);
  EXPECT(page_editor.set_preedit(7, 7, "XY"));
  screen.act();
  EXPECT_EQ(runs_of(screen.get_by_text("see doXYcs now")).str(),
            "4..6 ink 0 underline, 6..8 ink 2 underline, 8..10 ink 0 underline");
}

// XY composed, then committed over the same range, draws with the same fields both times (its color
// aside): in bold text and in code; at the end of a link, whose marks typing there leaves; after
// Mod-b at an empty caret in plain text (the stored marks); at the end of the subscript 2 in "H2O",
// which typing there extends; over "ld c" in "a bold c" (strong, then plain); in the code block
// "let x" after a transaction stored strong, which a code block does not allow.
TEST(editor_view_preedit_draws_like_the_text_it_commits) {
  enum Store { kNone, kModB, kByTransaction };  // how strong is stored at an empty caret at from first
  struct Case {
    const char* what;
    model::StateRef (*init)();
    i32 from, to;  // XY goes over [from, to)
    Str shown;     // the text with XY in place, composing and committed
    u32 at;        // XY's first byte in it
    Str fields;    // XY's fields both times
    Store store;
  };
  const Case cases[] = {
      {"bold", bold_word_state, 5, 5, "a boXYld c", 4, " bold", kNone},
      {"code", code_span_state, 5, 5, "x coXYde y", 4, " mono", kNone},
      {"end of a link", link_blocks_state, 9, 9, "see docsXY now", 8, "", kNone},
      {"stored strong", toggle_state, 4, 4, "oneXY", 3, " bold", kModB},
      {"end of a subscript", formula_state, 3, 3, "H2XYO", 2, " sub", kNone},
      {"strong and plain", bold_word_state, 5, 9, "a boXY", 4, " bold", kNone},
      {"strong stored in a code block", let_x_state, 3, 3, "leXYt x", 2, "", kByTransaction},
  };
  for (const Case& k : cases) {
    ui::testing::Screen screen;
    mount_font_spans(screen, k.init);
    if (k.store == kModB) {
      model::Transaction tr = page_editor.state()->tr();
      tr.set_selection(model::text_selection(page_editor.state()->doc.get(), k.from));
      EXPECT(page_editor.dispatch(tr));
      screen.act();
      screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
      screen.key(platform::Key::B, kMod);
    } else if (k.store == kByTransaction) {
      const model::MarkRef strong = page_editor.state()->schema()->mark_type("strong")->create();
      model::Transaction tr = page_editor.state()->tr();
      tr.set_selection(model::text_selection(page_editor.state()->doc.get(), k.from));
      tr.add_stored_mark(strong.get());
      EXPECT(page_editor.dispatch(tr));
      screen.act();
    }
    if (k.store != kNone) EXPECTF(page_editor.state()->has_stored_marks, "%s: no stored marks", k.what);
    EXPECT(page_editor.set_preedit(k.from, k.to, "XY"));
    screen.act();
    const String composing = fields_over(screen.get_by_text(k.shown), k.at, k.at + 2);
    commit_text(screen, k.from, k.to, "XY");
    const String committed = fields_over(screen.get_by_text(k.shown), k.at, k.at + 2);
    EXPECTF(composing.str() == committed.str() && committed.str() == k.fields, "%s: \"%s\" composing, \"%s\" committed", k.what,
            composing.c_str(), committed.c_str());
  }
}

// In "a bold c", "ld c" starts at the same x while XY is composed after "bo" and once it is
// committed: the text after a composition stays in place when it commits.
TEST(editor_view_preedit_commit_keeps_the_text_after_it_in_place) {
  ui::testing::Screen screen;
  mount_font_spans(screen, bold_word_state);
  EXPECT(page_editor.set_preedit(5, 5, "XY"));
  screen.act();
  const f32 composing = text::text_caret_rect(screen.rt.text_of(screen.get_by_text("a boXYld c")), {6, false}).x0;
  commit_text(screen, 5, 5, "XY");
  const f32 committed = text::text_caret_rect(screen.rt.text_of(screen.get_by_text("a boXYld c")), {6, false}).x0;
  EXPECTF(composing == committed, "\"ld c\" at x %.2f composing, %.2f committed", composing, committed);
}

// XY composed right after the strong link in "see [**docs**](x) now" takes strong alone (typing
// there leaves the link), a set no text holds. The view keeps it while the composition lasts, so a
// change of the composition allocates nothing in the view (it interned the set at every change).
TEST(editor_view_preedit_change_after_a_link_allocates_nothing) {
  ui::testing::Screen screen;
  mount_font_spans(screen, strong_link_state);
  EXPECT(page_editor.set_preedit(9, 9, "X"));
  screen.act();
  const EditorStats was = page_editor.stats();
  const u64 heap = heap_alloc_count();
  EXPECT(page_editor.set_preedit(9, 9, "XY"));
  screen.act();
  const u64 allocs = heap_alloc_count() - heap;
  const u64 view = page_editor.stats().view_allocs - was.view_allocs;
  EXPECT_EQ(runs_of(screen.get_by_text("see docsXY now")).str(), "4..8 ink 0 bold underline, 8..10 ink 2 bold");
  EXPECT_EQ(view, 0);
  if (test::verbose())
    log_info("a preedit change after a strong link: %llu view allocations, %llu in all", (unsigned long long)view,
             (unsigned long long)allocs);
}

// ---- Misuse

// The count went up by one and the last report names what went wrong and how to fix it.
static bool misused(u32& count, Str what) {
  const bool ok = editor_misuse_count() == count + 1 && find(editor_last_misuse(), what) >= 0 &&
                  find(editor_last_misuse(), "test_editor_view.cpp") >= 0 && find(editor_last_misuse(), "; ") >= 0;
  count = editor_misuse_count();
  return ok;
}

static ui::Node* dead_handle_page() { return editor_view(EditorHandle{}, {.classes = "h-10 w-10"}); }
static model::StateRef no_state() { return model::StateRef(); }

TEST(editor_view_reports_handle_misuse) {
  u32 n = editor_misuse_count();
  const EditorHandle dead;
  EXPECT(!dead.alive());
  EXPECT(!dead.state());
  EXPECTF(misused(n, "editor: state on a handle without an editor"), "%s", editor_last_misuse().ptr);
  model::Transaction tr;
  EXPECT(!dead.dispatch(tr));
  EXPECTF(misused(n, "dispatch on a handle without an editor"), "%s", editor_last_misuse().ptr);
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    screen.mount(dead_handle_page);
    EXPECTF(misused(n, "editor_view got a handle without an editor"), "%s", editor_last_misuse().ptr);
  }
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = no_state;
    screen.mount(editor_page);
    EXPECTF(misused(n, "use_editor's init returned no state"), "%s", editor_last_misuse().ptr);
    screen.type(screen.get_by_role(ui::Role::Textbox, "Editor"), "x");  // ignored
    EXPECT(!page_editor.state());
    page_editor.set_state(model::StateRef());
    EXPECTF(misused(n, "set_state got no state"), "%s", editor_last_misuse().ptr);
    page_editor.set_state(notes_state());
    screen.act();
    screen.type(screen.get_by_role(ui::Role::Textbox, "Editor"), "y");
    EXPECT_EQ(doc_text(page_editor.state().get()).str(), "y");
  }
  EXPECT_EQ(editor_misuse_count(), n);
}

TEST(editor_view_reports_stale_transactions_and_bad_positions) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = mixed_state;
  screen.mount(editor_page);
  u32 n = editor_misuse_count();
  const model::StateRef old = page_editor.state();
  model::Transaction first = old->tr();
  first.insert_text("x", 1);
  EXPECT(page_editor.dispatch(first));
  model::Transaction stale = old->tr();
  stale.insert_text("y", 1);
  EXPECT(!page_editor.dispatch(stale));
  EXPECTF(misused(n, "dispatch got a transaction built from another state"), "%s", editor_last_misuse().ptr);
  EXPECT(page_editor.run(model::undo()));
  EXPECT(page_editor.state()->doc->eq(old->doc.get()));

  EditorPoint pt;
  i32 pos = -1;
  EXPECT(!page_editor.point_at(-1, &pt));
  EXPECTF(misused(n, "point_at got position -1 outside [0, 33]"), "%s", editor_last_misuse().ptr);
  EXPECT(!page_editor.pos_at({9, 0, 0, 0}, &pos));
  EXPECTF(misused(n, "pos_at got block 9 of 3"), "%s", editor_last_misuse().ptr);
  EXPECT(!page_editor.pos_at({0, 3, 0, 0}, &pos));
  EXPECTF(misused(n, "pos_at got textblock 3, where no textblock of block 0 starts"), "%s", editor_last_misuse().ptr);
  EXPECT(!page_editor.pos_at({0, 0, 5, 0}, &pos));
  EXPECTF(misused(n, "pos_at got segment 5 of a textblock with 2"), "%s", editor_last_misuse().ptr);
  EXPECT(!page_editor.pos_at({0, 0, 0, 99}, &pos));
  EXPECTF(misused(n, "pos_at got byte 99 past the end of segment 0 (4 bytes)"), "%s", editor_last_misuse().ptr);
  EXPECT(!page_editor.pos_at({2, 0, 0, 2}, &pos));
  EXPECTF(misused(n, "pos_at got byte 2 inside a character"), "%s", editor_last_misuse().ptr);
  EXPECT(!page_editor.set_preedit(3, 17, "x"));
  EXPECTF(misused(n, "set_preedit [3, 17) ends outside the textblock it starts in"), "%s", editor_last_misuse().ptr);
  EXPECT(!page_editor.set_preedit(21, 21, "x"));
  EXPECTF(misused(n, "set_preedit [21, 21) has an end inside a character"), "%s", editor_last_misuse().ptr);
  EXPECT(!page_editor.set_preedit(16, 16, "x"));
  EXPECTF(misused(n, "set_preedit [16, 16) starts between blocks"), "%s", editor_last_misuse().ptr);
  EXPECT_EQ(pos, -1);
}

TEST(editor_caret_box_without_editor_misuse) {
  u32 n = editor_misuse_count();
  const EditorHandle dead;
  EXPECT_EQ(dead.caret_box(), Rect{});
  EXPECTF(misused(n, "caret_box on a handle without an editor"), "%s", editor_last_misuse().ptr);
  EXPECT_EQ(dead.coords_at_pos(1), Rect{});
  EXPECTF(misused(n, "coords_at_pos on a handle without an editor"), "%s", editor_last_misuse().ptr);
}

// The ends of the document are in it (between blocks: no rect, no report).
TEST(editor_coords_at_pos_out_of_range_misuse) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = ask_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  u32 n = editor_misuse_count();
  EXPECT_EQ(page_editor.coords_at_pos(99), Rect{});
  EXPECTF(misused(n, "coords_at_pos got position 99 outside [0, 16]"), "%s", editor_last_misuse().ptr);
  EXPECT_EQ(page_editor.coords_at_pos(-1), Rect{});
  EXPECTF(misused(n, "coords_at_pos got position -1 outside [0, 16]"), "%s", editor_last_misuse().ptr);
  EXPECT_EQ(page_editor.coords_at_pos(0), Rect{});
  EXPECT_EQ(page_editor.coords_at_pos(16), Rect{});
  EXPECT(!page_editor.coords_at_pos(15).empty());
  EXPECT_EQ(editor_misuse_count(), n);
}

// A point that is not finite is a misuse; one outside the view's box is -1 without a report.
TEST(editor_pos_at_point_non_finite_misuse) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = ask_state;
  screen.mount(editor_page);
  u32 n = editor_misuse_count();
  EXPECT_EQ(page_editor.pos_at_point({__builtin_nanf(""), 12}), -1);
  EXPECTF(misused(n, "pos_at_point got point (nan, 12)"), "%s", editor_last_misuse().ptr);
  EXPECT_EQ(page_editor.pos_at_point({400, __builtin_inff()}), -1);
  EXPECTF(misused(n, "pos_at_point got point (400, inf)"), "%s", editor_last_misuse().ptr);
  EXPECT_EQ(page_editor.pos_at_point({-1, 12}), -1);
  EXPECT_EQ(page_editor.pos_at_point({400, 480}), -1);
  EXPECT_EQ(page_editor.pos_at_point({400, 12}), 15);
  EXPECT_EQ(editor_misuse_count(), n);
  const EditorHandle dead;
  EXPECT_EQ(dead.pos_at_point({400, 12}), -1);
  EXPECTF(misused(n, "pos_at_point on a handle without an editor"), "%s", editor_last_misuse().ptr);
}

// A caret width of 0 or NaN draws 1 px wide.
TEST(editor_caret_width_misuse) {
  u32 n = editor_misuse_count();
  const f32 widths[] = {0, __builtin_nanf("")};
  const Str reports[] = {"editor_view got caret_width 0", "editor_view got caret_width nan"};
  for (u32 i = 0; i < 2; ++i) {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = ask_state;
    caret_props = caret_options(widths[i]);
    screen.mount(caret_page);
    EXPECTF(misused(n, reports[i]), "%s", editor_last_misuse().ptr);
    const Rect caret = page_editor.caret_box();
    EXPECT_EQ(caret.x1 - caret.x0, 1.0f);
    EXPECT_EQ(caret.y1 - caret.y0, 24.0f);
  }
}

static ui::StateHandle<bool> show_first;
static ui::Node* two_views_page() {
  page_editor = use_editor(page_init);
  show_first = ui::use_state(true);
  return ui::div("flex flex-col",
                show_first.get() ? editor_view(page_editor, {.classes = "h-[200px] w-[400px]", .label = "First"}) : nullptr,
                ui::div("", editor_view(page_editor, {.classes = "h-[200px] w-[400px]", .label = "Second"}))->test_id("second"));
}

TEST(editor_view_second_view_waits_for_the_first) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = large_state;
  u32 n = editor_misuse_count();
  screen.mount(two_views_page);
  EXPECTF(misused(n, "an editor already shows in another view"), "%s", editor_last_misuse().ptr);
  EXPECT(screen.within(screen.get_by_role(ui::Role::Textbox, "First")).query_by_text("Paragraph 1"));
  // The waiting view is an empty box, not a textbox.
  EXPECT(!screen.query_by_role(ui::Role::Textbox, "Second"));
  EXPECT(!screen.within(screen.get_by_test_id("second")).query_by_text("Paragraph 1"));

  show_first.set(false);
  screen.act();
  ui::Element* second = screen.get_by_role(ui::Role::Textbox, "Second");
  EXPECT(screen.within(second).query_by_text("Paragraph 1"));
  type_at_caret(screen, second, "x");
  EXPECT(screen.within(second).query_by_text("xParagraph 1"));
  EXPECT_EQ(editor_misuse_count(), n);
}

// A plugin's hook extension without a hook function.
static const EditorMarksLook kNoLook = {};
static const EditorPointer kNoPointer = {};
static model::StateRef hookless_state(Str name, const model::PluginExtension* hook) {
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::mention_plugin(),
                                model::plugin_create({.name = name, .extensions = {hook, 1}})};
  return state_of({plugins, IW_COUNT(plugins)}, ask_blocks);
}
static model::StateRef lookless_state() {
  static const model::PluginExtension hook = {&kEditorMarksKey, &kNoLook};
  return hookless_state("no-look", &hook);
}
static model::StateRef pointerless_state() {
  static const model::PluginExtension hook = {&kEditorPointerKey, &kNoPointer};
  return hookless_state("no-pointer", &hook);
}

// A hook extension without a hook function is reported once, naming its plugin, when the view
// collects the hooks (use_editor, set_state with other plugins), and left out: no look, and a
// press puts the caret. A state of the same plugins reports nothing again.
TEST(editor_marks_look_without_hooks_misuse) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  u32 n = editor_misuse_count();
  page_init = lookless_state;
  screen.mount(editor_page);
  EXPECTF(misused(n, "plugin \"no-look\" lists an EditorMarksLook without hooks"), "%s", editor_last_misuse().ptr);
  const detail::EditorCore* c = page_core();
  EXPECT(!c->looks.len);
  page_editor.set_state(pointerless_state());
  EXPECTF(misused(n, "plugin \"no-pointer\" lists an EditorPointer without pointer_down"), "%s", editor_last_misuse().ptr);
  screen.act();
  EXPECT(!c->pointers.len);
  mouse_click(screen, point_of(screen, 3));
  EXPECT(selected(3, 3));
  model::Transaction tr = page_editor.state()->tr();
  tr.insert_text("x", 1);
  page_editor.set_state(page_editor.state()->apply(tr));
  screen.act();
  EXPECT_EQ(editor_misuse_count(), n);
}

// ---- Input methods

// A platform event into the runtime at the screen's clock (ime_input), then the frames it asks for
// (ime_send).
static void ime_input(ui::testing::Screen& screen, platform::Event e) {
  e.time = screen.clock;
  screen.rt.input(e);
}
static void ime_send(ui::testing::Screen& screen, platform::Event e) {
  ime_input(screen, e);
  screen.act();
}
static void compose_start(ui::testing::Screen& screen) { ime_send(screen, {.kind = platform::EventKind::CompositionStart}); }
// The input method's preedit, its caret `caret` bytes in (-1: at its end).
static void compose(ui::testing::Screen& screen, Str text, i32 caret = -1) {
  ime_send(screen,
           {.kind = platform::EventKind::CompositionUpdate, .text = text, .caret = caret < 0 ? (u32)text.len() : (u32)caret});
}
// The composition ends with `committed` (empty: cancelled), then the Text events carrying it come,
// as the platforms send them.
static void compose_end(ui::testing::Screen& screen, Str committed = {}) {
  ime_send(screen, {.kind = platform::EventKind::CompositionEnd, .text = committed});
  for (usize i = 0; i < committed.len();) {
    u32 cp = 0;
    i += utf8_decode(committed.ptr + i, committed.len() - i, &cp);
    ime_send(screen, {.kind = platform::EventKind::Text, .codepoint = cp});
  }
}

// The candidate window's caret, as the platform heard it, is caret_box in the window.
static bool ime_at_caret(ui::testing::Screen& screen) {
  const Rect view = screen.box(screen.get_by_role(ui::Role::Textbox, "Editor"));
  const Rect caret = page_editor.caret_box();
  return !caret.empty() && screen.ime_rect.x0 == view.x0 + caret.x0 && screen.ime_rect.y0 == view.y0 + caret.y0 &&
         screen.ime_rect.y1 == view.y0 + caret.y1;
}

// The text of segment n of the textblock showing the head.
static String segment_text(u32 n) { return ui::testing::text_content(child_of(head_owner(), n, true)); }

// Composing at the caret: the preedit shows in the ring color where the caret is, the caret and the
// candidate window at the input method's caret in it, and keys leave the selection alone. Each
// change renders the row once and moves the caret without a render (its box and fill, two
// translations): the empty preedit at the start, "k" and "ka" render 3 times and translate 4. "ka"
// after "Ask " shows "Ask ka|", the input method's caret at 1 "Ask k|a". The commit of U+304B (3
// bytes) is one transaction, the caret after it at 8.
TEST(editor_ime_composes_at_the_caret) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = ask_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  EXPECT(!screen.ime_enabled);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  move_caret(5);  // "Ask |@Dana"
  screen.act();
  EXPECT(screen.ime_enabled);
  EXPECT(ime_at_caret(screen));
  const model::StateRef before = page_editor.state();
  const f32 x = screen.ime_rect.x0;
  const EditorStats was = page_editor.stats();

  compose_start(screen);
  compose(screen, "k");
  compose(screen, "ka");
  const EditorStats now = page_editor.stats();
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 3);
  EXPECT_EQ(now.mark_renders - was.mark_renders, 0);
  EXPECT_EQ(now.mark_translates - was.mark_translates, 4);
  EXPECT_EQ(segment_text(0).str(), "Ask ka");
  EXPECT_EQ(runs_of(child_of(head_owner(), 0, true)).str(), "4..6 ink 2");
  EXPECT(page_editor.state().get() == before.get());
  EXPECT(screen.ime_rect.x0 > x);
  EXPECT(ime_at_caret(screen));
  EXPECT_EQ(page_editor.caret_box().x0, layout_caret_x(screen, 6));
  EXPECT(drawn_caret() && !drawn_caret()->hidden);
  compose(screen, "ka", 1);
  EXPECT_EQ(page_editor.caret_box().x0, layout_caret_x(screen, 5));
  EXPECT(ime_at_caret(screen));
  screen.key(platform::Key::Left);  // a key the input method passes on
  EXPECT(page_editor.state().get() == before.get());

  compose_end(screen, "\xE3\x81\x8B");
  EXPECT_EQ(page_editor.stats().transactions - was.transactions, 1);
  EXPECT_EQ(page_editor.state()->doc->child(0)->child(0)->text(), "Ask \xE3\x81\x8B");
  EXPECT_EQ(segment_text(0).str(), "Ask \xE3\x81\x8B");
  EXPECT_EQ(runs_of(child_of(head_owner(), 0, true)).str(), "none");
  EXPECT(!page_core()->preedit.active && !page_core()->view.composing);
  EXPECT(selected(8, 8));
  EXPECT(ime_at_caret(screen));
}

// Composing over a range: the preedit replaces "about" (7 to 12) on screen, with a caret in it and
// no range rects; a cancel brings the range back. A press while composing commits first, then puts
// the caret where it lands: "Ask @Dana y it", the caret at 3.
TEST(editor_ime_composes_over_a_range) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = ask_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  select_range(7, 12);  // " |about| it"
  screen.act();
  EXPECT(!drawn_caret());
  const V2 p = point_of(screen, 3);  // "As|k"

  compose_start(screen);
  compose(screen, "x");
  EXPECT_EQ(segment_text(1).str(), " x it");
  EXPECT_EQ(runs_of(child_of(head_owner(), 1, true)).str(), "1..2 ink 2");
  EXPECT(drawn_caret() && !drawn_caret()->hidden);
  EXPECT_EQ(page_core()->slots[page_core()->head_slot].drawn.len, 1);  // the caret alone
  EXPECT_EQ(page_editor.caret_box().x0, layout_caret_x(screen, 2, 1));
  EXPECT(ime_at_caret(screen));
  compose(screen, "");
  compose_end(screen);
  EXPECT_EQ(segment_text(1).str(), " about it");
  EXPECT(selected(7, 12));
  EXPECT(!drawn_caret());

  compose_start(screen);
  compose(screen, "y");
  mouse_click(screen, p);
  EXPECT_EQ(page_editor.state()->doc->child(0)->text_content().str(), "Ask @Dana y it");
  EXPECT(selected(3, 3));
  EXPECT(!page_core()->preedit.active && !page_core()->view.composing);
}

// Composing over a selected chip: the preedit shows in the chip's place with a caret in it instead
// of the frame, and the commit replaces the chip. "x" over the mention shows "Ask x" and leaves
// "Ask x about it", the caret at 6.
TEST(editor_ime_composes_over_a_selected_chip) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = ask_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  select_node(5);
  screen.act();
  EXPECT(!drawn_caret() && screen.query_by_text("@Dana"));

  compose_start(screen);
  compose(screen, "x");
  EXPECT_EQ(segment_text(0).str(), "Ask x");
  EXPECT_EQ(segment_text(1).str(), " about it");
  EXPECT(!screen.query_by_text("@Dana"));
  EXPECT(drawn_caret() && !drawn_caret()->hidden);
  EXPECT_EQ(page_core()->slots[page_core()->head_slot].drawn.len, 1);  // the caret alone
  EXPECT_EQ(page_editor.caret_box().x0, layout_caret_x(screen, 5));
  EXPECT(ime_at_caret(screen));
  compose_end(screen, "x");
  EXPECT_EQ(page_editor.state()->doc->child(0)->text_content().str(), "Ask x about it");
  EXPECT(selected(6, 6));
}

// "Ask @Dana about it" (0 to 16), then "Second" (16 to 24, its text from 17).
static void ask_second_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  blocks.push(ask_paragraph(schema));
  blocks.push(schema->node_type("paragraph")->create_with(nullptr, model::text_node(schema, "Second").get()));
}
static model::StateRef ask_second_state() { return document_state(ask_second_blocks); }

// Composing over a range across textblocks: the preedit shows at its start and no caret shows, the
// candidate window at the input method's caret. The range's rect in the preedit's block hides (the
// placer does not read a block's lines while a preedit shows in it) and the next block's stays; a
// cancel brings the rect back. The commit replaces the range as typing does. "x" over "Sec|ond"
// back to "ab|out" shows " abxout it", and the commit leaves "Ask @Dana abxond", the caret at 10.
TEST(editor_ime_composes_at_the_start_of_a_range_across_blocks) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = ask_second_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  select_range(20, 9);
  screen.act();
  const detail::EditorCore* c = page_core();
  const detail::EditorBlockSlot& b1 = c->slots[slot_of(c->keys[0])];
  const detail::EditorBlockSlot& b2 = c->slots[slot_of(c->keys[1])];
  REQUIRE(b1.drawn.len == 1 && b2.drawn.len == 1);
  EXPECT(!b1.drawn[0].hidden);
  const detail::EditorMark first = b1.drawn[0], second = b2.drawn[0];

  compose_start(screen);
  compose(screen, "x");
  EXPECT_EQ(segment_text(1).str(), " abxout it");
  EXPECT(screen.query_by_text("Second"));
  EXPECT(!drawn_caret());
  REQUIRE(b1.drawn.len == 1 && b2.drawn.len == 1);
  EXPECT(b1.drawn[0].kind == detail::EditorMarkKind::partial && b1.drawn[0].hidden);
  const detail::EditorMark& m = b2.drawn[0];
  EXPECT(m.kind == detail::EditorMarkKind::partial && m.bound && !m.hidden);
  EXPECT(m.x0 == second.x0 && m.y0 == second.y0 && m.x1 == second.x1 && m.y1 == second.y1);
  EXPECT_EQ(page_editor.caret_box().x0, layout_caret_x(screen, 4, 1));
  EXPECT(ime_at_caret(screen));
  compose(screen, "");
  compose_end(screen);
  REQUIRE(b1.drawn.len == 1);
  EXPECT(!b1.drawn[0].hidden && b1.drawn[0].x0 == first.x0 && b1.drawn[0].x1 == first.x1);

  compose_start(screen);
  compose(screen, "x");
  compose_end(screen, "x");
  EXPECT_EQ(page_editor.state()->doc->child(0)->text_content().str(), "Ask @Dana abxond");
  EXPECT(selected(10, 10));
}

static ui::StateHandle<bool> page_editable;
static ui::Node* editable_page() {
  page_editor = use_editor(page_init);
  page_editable = ui::use_state(false);
  return editor_view(page_editor, {.classes = "h-[200px] w-[400px]", .editable = page_editable.get()});
}

// Input methods are off while the view is read-only: turning it editable turns them on, turning it
// read-only again cancels a composition, which leaves the document as it was.
TEST(editor_ime_off_while_read_only) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = ask_state;
  screen.mount(editable_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  EXPECT(!screen.ime_enabled);
  page_editable.set(true);
  screen.act();
  EXPECT(screen.ime_enabled);
  move_caret(5);
  screen.act();
  const model::StateRef before = page_editor.state();
  compose_start(screen);
  compose(screen, "ka");
  EXPECT_EQ(segment_text(0).str(), "Ask ka");
  page_editable.set(false);
  screen.act();
  EXPECT(!screen.ime_enabled);
  EXPECT(!page_core()->preedit.active && !page_core()->view.composing);
  EXPECT_EQ(segment_text(0).str(), "Ask ");
  EXPECT(page_editor.state().get() == before.get());
}

// A view unmounting while it composes hears no end of it: its cleanup ends the composition, so the
// view taking the editor over shows no preedit and its keys edit ("Ask |@Dana", Backspace).
TEST(editor_ime_view_unmount_ends_composition) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = ask_state;
  u32 n = editor_misuse_count();
  screen.mount(two_views_page);
  EXPECTF(misused(n, "an editor already shows in another view"), "%s", editor_last_misuse().ptr);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "First"));
  move_caret(5);
  screen.act();
  compose_start(screen);
  compose(screen, "ka");
  EXPECT_EQ(segment_text(0).str(), "Ask ka");

  show_first.set(false);
  screen.act();
  EXPECT(!page_core()->preedit.active && !page_core()->view.composing);
  EXPECT_EQ(segment_text(0).str(), "Ask ");
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Second"));
  screen.key(platform::Key::Backspace);
  EXPECT_EQ(page_editor.state()->doc->child(0)->text_content().str(), "Ask@Dana about it");
  EXPECT_EQ(editor_misuse_count(), n);
}

// wait_state, the caret after "WWW", then before a frame: "x", the keys (they wait for the layout
// showing it) and the input method composing "k"; then the frames. The keys came before the
// composition, so they replay as not composing, and the preedit and the candidate window follow
// the selection they leave. Returns the top of the candidate window's caret before.
static f32 compose_behind_waiting_keys(ui::testing::Screen& screen, const platform::Key* keys, u32 n) {
  page_init = wait_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(4);  // "WWW|"
  settle(screen);
  const f32 y = screen.ime_rect.y0;
  const EditorStats was = page_editor.stats();
  ui::Event x{.type = ui::EventType::Text, .target = box, .text = "x"};
  screen.dispatch(x);
  for (u32 i = 0; i < n; ++i) {
    ui::Event key{.type = ui::EventType::KeyDown, .target = box, .key = keys[i]};
    screen.dispatch(key);
    EXPECT(key.prevented);
  }
  ime_input(screen, {.kind = platform::EventKind::CompositionStart});
  ime_input(screen, {.kind = platform::EventKind::CompositionUpdate, .text = "k", .caret = 1});
  EXPECT(page_core()->view.composing);
  screen.act();
  EXPECT_EQ(page_editor.stats().replayed_input - was.replayed_input, n);
  EXPECT(page_core()->view.composing && page_core()->preedit.active);
  EXPECT(ime_at_caret(screen));
  return y;
}

// End and Enter wait behind "x" when the composition starts: the new paragraph shows the preedit,
// and the commit of U+304B goes in there. "WWWx", U+304B, then the i paragraph.
TEST(editor_ime_waiting_enter_replays_before_the_composition) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  const platform::Key keys[] = {platform::Key::End, platform::Key::Enter};
  const f32 y = compose_behind_waiting_keys(screen, keys, IW_COUNT(keys));
  EXPECT_EQ(page_editor.state()->doc->child_count(), 3);
  EXPECT_EQ(segment_text(0).str(), "k");
  EXPECT(screen.ime_rect.y0 > y);
  compose_end(screen, "\xE3\x81\x8B");
  String expected;
  expected.appendf("WWWx|\xE3\x81\x8B|%s", kIs);
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), expected.str());
  EXPECT(!page_core()->preedit.active && !page_core()->view.composing);
}

// Down waits behind "x" when the composition starts: the preedit shows in the i paragraph, where
// Down goes, and the commit goes in there.
TEST(editor_ime_waiting_down_moves_the_composition) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  const platform::Key keys[] = {platform::Key::Down};
  const f32 y = compose_behind_waiting_keys(screen, keys, IW_COUNT(keys));
  const String shown = segment_text(0);
  EXPECTF(shown.len() == 25 && find(shown.str(), "k") >= 0, "\"%s\"", shown.c_str());
  EXPECT(screen.ime_rect.y0 > y);
  compose_end(screen, "\xE3\x81\x8B");
  EXPECT_EQ(block_text(0).str(), "WWWx");
  const String tail = block_text(1);
  EXPECTF(tail.len() == 27 && find(tail.str(), "\xE3\x81\x8B") >= 0, "\"%s\"", tail.c_str());
}

// ---- Schema lifetime: nodes do not keep their schema alive

// File > New: every state_create makes a new schema, and set_state drops the old state at once,
// while the rows hold the old document's nodes until the next frame renders the new one.
TEST(editor_view_set_state_to_a_new_schema) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = short_list_state;
  screen.mount(editor_page);
  EXPECT(screen.query_by_text("Item 2"));
  model::StateRef fresh = notes_state();
  EXPECT(fresh->schema() != page_editor.state()->schema());
  page_editor.set_state(move(fresh));
  screen.act();
  EXPECT(!screen.query_by_text("Item 2"));
  screen.type(screen.get_by_role(ui::Role::Textbox, "Editor"), "x");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "x");
  EXPECT(screen.query_by_text("x"));
}

// The same while XY is composed after the strong link in "see [**docs**](x) now": the view holds the
// composition's marks (strong alone, a set no text holds) and their schema between renders, and lets
// both go when set_state drops the composition. Once a frame renders the new document, the test's
// reference is the old schema's only one, and the old schema goes before the editor does.
TEST(editor_view_set_state_to_a_new_schema_while_composing) {
  ui::testing::Screen screen;
  mount_font_spans(screen, strong_link_state);
  EXPECT(page_editor.set_preedit(9, 9, "XY"));
  screen.act();
  EXPECT(screen.query_by_text("see docsXY now"));
  model::SchemaRef old(page_editor.state()->schema());
  model::StateRef fresh = notes_state();
  EXPECT(fresh->schema() != old.get());
  page_editor.set_state(move(fresh));
  screen.act();
  EXPECT(!screen.query_by_text("see docsXY now"));
  EXPECTF(old->rc == 1, "%u references to the old schema besides the test's", old->rc - 1);
  old = model::SchemaRef();
  screen.type(screen.get_by_role(ui::Role::Textbox, "Editor"), "x");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "x");
  EXPECT(screen.query_by_text("x"));
}

static EditorHandle outer_editor;
static ui::StateHandle<u32> outer_step;  // 0: the editor alone, 1: and its view, 2: the view alone, 3: neither
static model::StateRef (*outer_init)() = short_list_state;
static ui::Node* outer_editor_part() {
  outer_editor = use_editor(outer_init);
  return ui::div("");
}
static ui::Node* outer_page() {
  outer_step = ui::use_state<u32>(0);
  const u32 step = outer_step.get();
  return ui::div("flex flex-col", step < 2 ? ui::component(outer_editor_part) : nullptr,
                step == 1 || step == 2 ? editor_view(outer_editor, {.classes = "h-[200px] w-[400px]"}) : nullptr);
}

// A view rendered outside use_editor's component: that component unmounts first, and the editor's
// state and schema go with it while the view's rows still hold nodes.
TEST(editor_view_outlives_its_editor_component) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  const u32 n = editor_misuse_count();
  outer_init = short_list_state;
  screen.mount(outer_page);
  outer_step.set(1);
  screen.act();
  EXPECT(screen.query_by_text("Item 2"));
  outer_step.set(2);
  screen.act();
  EXPECT(!outer_editor.alive());
  outer_step.set(3);
  screen.act();
  EXPECT(!screen.query_by_role(ui::Role::Textbox, "Editor"));
  EXPECT_EQ(editor_misuse_count(), n);
}

// The editor's component and its view unmount in one commit while a drag autoscrolls (40 px below
// the view: 3 ticks scroll 60 px), the button still down. The editor goes first, and the
// autoscroll's 16 ms interval goes with it: no timer stays.
TEST(editor_unmount_during_autoscroll_leaves_no_timer) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  outer_init = rows_2000_state;
  screen.mount(outer_page);
  outer_step.set(1);
  screen.act();
  const Rect view = screen.box(screen.get_by_role(ui::Role::Textbox, "Editor"));
  const detail::EditorCore* c = outer_editor.core.ptr();
  const V2 from = {view.x0 + 40, view.y0 + 30};
  mouse_down(screen, from);
  screen.pointer_move({from.x, view.y1 + 40});
  EXPECT(c->drag.active && c->drag.armed);
  screen.advance(48);
  EXPECT_EQ(c->layout.scroll_offset(), 60.0);
  outer_step.set(3);
  screen.act();
  EXPECT(!screen.query_by_role(ui::Role::Textbox, "Editor"));
  u64 due = 0;
  EXPECT(!screen.ui.next_timer(&due));
}

// ---- Placeholder

static EditorViewProps ph_props;
static ui::StateHandle<u32> ph_redraw;
static ui::Node* ph_page() {
  page_editor = use_editor(page_init);
  ph_redraw = ui::use_state<u32>(0);
  return editor_view(page_editor, ph_props);
}

// The page renders again with props.
static void ph_show(ui::testing::Screen& screen, const EditorViewProps& props) {
  ph_props = props;
  ph_redraw.update([](u32& v) { ++v; });
  screen.act();
}

static EditorViewProps ph_options(Str text, Str (*block_text)(const model::Node*) = nullptr) {
  EditorViewProps p = caret_options();
  p.placeholder = {.text = text, .block_text = block_text};
  return p;
}

// The element of top-level block i's row, or null.
static ui::Element* row_element(u32 i) {
  const detail::EditorCore* c = page_core();
  const u32 s = i < c->keys.len ? slot_of(c->keys[i]) : detail::kEditorNoSlot;
  return s == detail::kEditorNoSlot ? nullptr : c->slots[s].element.get();
}

static u32 hint_calls = 0;
static Str heading_hint(const model::Node* block) {
  ++hint_calls;
  return block->type->name == "heading" ? Str("Heading") : Str();
}
static Str any_hint(const model::Node*) {
  ++hint_calls;
  return "Type here";
}
static Str long_heading_hint(const model::Node*) { return "A heading for the launch notes of the second quarter"; }

// An empty heading, "Body" and an empty paragraph: positions 1, 3 to 7 and 9.
static void hint_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  const model::NodeType* heading = schema->node_type("heading");
  blocks.push(heading->create(model::attrs(heading, "level", 1).get()));
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "Body").get()));
  blocks.push(paragraph->create());
}
static model::StateRef hint_state() { return document_state(hint_blocks); }

// One empty heading: empty, but not the schema's default block.
static void empty_heading_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* heading = schema->node_type("heading");
  blocks.push(heading->create(model::attrs(heading, "level", 1).get()));
}
static model::StateRef empty_heading_state() { return document_state(empty_heading_blocks); }

// An empty document shows the placeholder in its paragraph's row, hidden from assistive technology.
// Typed text hides it and Backspace brings it back; so do Enter (two blocks) and Backspace, a
// transaction inserting text and one deleting it, and a transaction and a new empty state. A
// preedit hides it too, though the document stays empty.
TEST(editor_placeholder_shows_while_the_document_is_empty) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = notes_state;
  ph_props = ph_options("Start writing");
  screen.mount(ph_page);
  ui::Element* hint = screen.query_by_text("Start writing");
  REQUIRE(hint);
  EXPECT(hint->parent == row_element(0));
  EXPECT(ui::find_attr(hint, "aria-hidden") && ui::find_attr(hint, "aria-hidden")->value == Str("true"));
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  type_at_caret(screen, box, "x");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "x");
  EXPECT(!screen.query_by_text("Start writing"));
  screen.key(platform::Key::Backspace);
  EXPECT(screen.query_by_text("Start writing"));
  screen.key(platform::Key::Enter);
  EXPECT_EQ(page_editor.state()->doc->child_count(), 2);
  EXPECT(!screen.query_by_text("Start writing"));
  screen.key(platform::Key::Backspace);
  EXPECT_EQ(page_editor.state()->doc->child_count(), 1);
  EXPECT(screen.query_by_text("Start writing"));
  for (u32 step = 0; step < 2; ++step) {
    {
      model::Transaction tr = page_editor.state()->tr();
      tr.insert_text("Hi", 1);
      EXPECT(page_editor.dispatch(tr));
    }
    screen.act();
    EXPECT(!screen.query_by_text("Start writing"));
    if (step == 0) {
      model::Transaction tr = page_editor.state()->tr();
      tr.delete_range(1, 3);
      EXPECT(page_editor.dispatch(tr));
    } else {
      page_editor.set_state(notes_state());
    }
    screen.act();
    EXPECTF(screen.query_by_text("Start writing"), "step %u", step);
  }
  EXPECT(page_editor.set_preedit(1, 1, "ni"));
  screen.act();
  EXPECT(screen.query_by_text("ni"));
  EXPECT(!screen.query_by_text("Start writing"));
  page_editor.clear_preedit();
  screen.act();
  EXPECT(screen.query_by_text("Start writing"));
}

// The placeholder shows only while the view is editable, unless only_editable is false. Without
// text or a callback there is none.
TEST(editor_placeholder_only_while_editable) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = notes_state;
  EditorViewProps p = ph_options("Start writing");
  p.editable = false;
  ph_props = p;
  screen.mount(ph_page);
  EXPECT(!screen.query_by_text("Start writing"));
  p.editable = true;
  ph_show(screen, p);
  EXPECT(screen.query_by_text("Start writing"));
  p.editable = false;
  ph_show(screen, p);
  EXPECT(!screen.query_by_text("Start writing"));
  p.placeholder.only_editable = false;
  ph_show(screen, p);
  EXPECT(screen.query_by_text("Start writing"));
  p = caret_options();
  ph_show(screen, p);
  EXPECT(!screen.query_by_text("Start writing"));
  EXPECT(row_element(0) && !child_of(row_element(0), 1, true));
}

// block_text gives other empty textblocks theirs: "Heading" in the empty heading, nothing in the
// empty paragraph, and the text shows in no document but one empty paragraph. The callback runs
// for empty textblocks that render only: typing in "Body" calls it 0 times, emptying the heading
// again once.
TEST(editor_placeholder_block_text) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = hint_state;
  ph_props = ph_options("Start writing", heading_hint);
  screen.mount(ph_page);
  ui::Element* hint = screen.query_by_text("Heading");
  REQUIRE(hint);
  EXPECT(hint->parent == row_element(0));
  EXPECT(!screen.query_by_text("Start writing"));
  EXPECT(row_element(2) && !child_of(row_element(2), 1, true));
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(5);
  screen.act();
  u32 calls = hint_calls;
  type_at_caret(screen, box, "x");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "|Boxdy|");
  EXPECT_EQ(hint_calls - calls, 0);
  move_caret(1);
  screen.act();
  EXPECT(screen.query_by_text("Heading"));
  calls = hint_calls;
  type_at_caret(screen, box, "t");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "t|Boxdy|");
  EXPECT(!screen.query_by_text("Heading"));
  EXPECT_EQ(hint_calls - calls, 0);
  screen.key(platform::Key::Backspace);
  EXPECT(screen.query_by_text("Heading"));
  EXPECT_EQ(hint_calls - calls, 1);
  page_editor.set_state(empty_heading_state());
  screen.act();
  EXPECT(screen.query_by_text("Heading"));
  EXPECT(!screen.query_by_text("Start writing"));
}

// only_current: "Type here" for every empty textblock shows in the heading and the empty
// paragraph; with only_current only in the one holding the caret, in neither while the caret is in
// "Body", and in neither for a range.
TEST(editor_placeholder_only_current) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = hint_state;
  EditorViewProps p = ph_options({}, any_hint);
  ph_props = p;
  screen.mount(ph_page);
  EXPECT_EQ(screen.query_all_by_text("Type here").len, 2);
  p.placeholder.only_current = true;
  ph_show(screen, p);
  Array<ui::Element*> hints = screen.query_all_by_text("Type here");
  EXPECT(hints.len == 1 && hints[0]->parent == row_element(0));
  move_caret(9);
  screen.act();
  hints = screen.query_all_by_text("Type here");
  EXPECT(hints.len == 1 && hints[0]->parent == row_element(2));
  move_caret(5);
  screen.act();
  EXPECT_EQ(screen.query_all_by_text("Type here").len, 0);
  select_range(1, 9);
  screen.act();
  EXPECT_EQ(screen.query_all_by_text("Type here").len, 0);
  move_caret(1);
  screen.act();
  EXPECT_EQ(screen.query_all_by_text("Type here").len, 1);
}

// The placeholder is no content: the markdown of an empty document is "", Right and End leave the
// caret at the paragraph's start where it was drawn, copying gives nothing, the window's text
// selection cannot take it and a drag over it selects nothing.
TEST(editor_placeholder_is_not_content) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = notes_state;
  ph_props = ph_options("Start writing");
  screen.mount(ph_page);
  ui::Element* hint = screen.query_by_text("Start writing");
  REQUIRE(hint);
  EXPECT_EQ(format::serialize(*page_editor.state(), &format::kMarkdownFormat).data.str(), "");
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  const Rect at = page_editor.caret_box();
  screen.key(platform::Key::Right);
  EXPECT(selected(1, 1));
  EXPECT_EQ(page_editor.caret_box(), at);
  screen.key(platform::Key::End);
  EXPECT(selected(1, 1));
  EXPECT_EQ(page_editor.caret_box(), at);
  screen.key(platform::Key::A, kMod);
  screen.key(platform::Key::C, kMod);
  EXPECT_EQ(screen.clipboard.str(), "");
  screen.on_error = [](const char*) {};
  EXPECT(!screen.select_text(hint, 0, 5));
  fail_on_errors(screen);
  screen.drag_at(center_of(screen, hint), {60, 0});
  EXPECT(selected(1, 1));
  EXPECT_EQ(page_editor.caret_box(), at);
  EXPECT_EQ(screen.selected_text().str(), "");
  EXPECT(screen.query_by_text("Start writing"));
}

// The placeholder is one line, cut with an ellipsis in a narrow view, at the block's top left, and
// the block is as tall with it as without: in an empty paragraph and in an empty heading.
TEST(editor_placeholder_one_line_same_height) {
  struct Case {
    model::StateRef (*init)();
    EditorPlaceholder placeholder;
    Str text;
  };
  const Case cases[] = {
      {notes_state,
       {.text = "Start writing the launch notes here, then share them"},
       "Start writing the launch notes here, then share them"},
      {empty_heading_state, {.block_text = long_heading_hint}, "A heading for the launch notes of the second quarter"},
  };
  for (const Case& k : cases) {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = k.init;
    EditorViewProps p = caret_options();
    p.classes = "h-[480px] w-[120px]";
    ph_props = p;
    screen.mount(ph_page);
    REQUIRE(row_element(0));
    const Rect without = screen.box(row_element(0));
    p.placeholder = k.placeholder;
    ph_show(screen, p);
    ui::Element* hint = screen.query_by_text(k.text);
    REQUIRE(hint && hint->text_layout);
    const Rect with = screen.box(row_element(0)), hb = screen.box(hint);
    EXPECT_EQ(with.y1 - with.y0, without.y1 - without.y0);
    EXPECT(hint->text_layout->lines.len == 1 && hint->text_layout->lines[0].ellipsis_at != 0xFFFFFFFF);
    EXPECTF(hb.x0 == with.x0 && hb.y0 == with.y0 && hb.x1 <= with.x1 && hb.y1 <= with.y1,
            "hint %.1f,%.1f,%.1f,%.1f in the block %.1f,%.1f,%.1f,%.1f", hb.x0, hb.y0, hb.x1, hb.y1, with.x0, with.y0, with.x1,
            with.y1);
  }
}

// Hidden, the placeholder costs nothing: with text and a callback set, caret moves between two
// paragraphs ("a|b", "c|d") allocate nothing in the view or the frames after a warm-up, typing
// allocates nothing in the view, and none of them calls the callback (it runs for empty
// textblocks only).
TEST(editor_placeholder_hidden_costs_nothing) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = notes_state;
  ph_props = ph_options("Start writing", heading_hint);
  screen.mount(ph_page);
  REQUIRE(screen.query_by_text("Start writing"));
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  type_at_caret(screen, box, "ab");
  screen.key(platform::Key::Enter);
  type_at_caret(screen, box, "cd");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "ab|cd");
  EXPECT(!screen.query_by_text("Start writing"));
  const u32 calls = hint_calls;
  for (u32 round = 0; round < 2; ++round) {
    const bool check = round == 1;  // the first round warms up
    EditorStats was = page_editor.stats();
    move_caret(2);
    FrameWork w = settle(screen);
    EditorStats now = page_editor.stats();
    if (check) {
      EXPECT_EQ(now.rows_rendered - was.rows_rendered, 2);  // one drops its caret, one draws it
      EXPECT_EQ(now.view_allocs - was.view_allocs, 0);
      EXPECT_EQ(w.allocs, 0);
    }
    was = now;
    move_caret(6);
    w = settle(screen);
    now = page_editor.stats();
    if (check) {
      EXPECT_EQ(now.rows_rendered - was.rows_rendered, 2);
      EXPECT_EQ(now.view_allocs - was.view_allocs, 0);
      EXPECT_EQ(w.allocs, 0);
    }
  }
  type_at_caret(screen, box, "x");  // warms typing into "cd" up
  const EditorStats typed = page_editor.stats();
  type_at_caret(screen, box, "y");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "ab|cxyd");
  EXPECT_EQ(page_editor.stats().view_allocs - typed.view_allocs, 0);
  EXPECT_EQ(hint_calls, calls);
}

// Showing or hiding the placeholder damages one rect, the line it shows on: a transaction inserting
// "x" into the empty document hides it, one deleting the "x" shows it again. The rect is the line's
// box grown by the glyphs' overhang (a text's ink takes a quarter of its 16 px font around its
// lines) and a px of antialiasing.
TEST(editor_placeholder_damage_is_one_line) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = notes_state;
  ph_props = ph_options("Start writing");
  screen.mount(ph_page);
  REQUIRE(screen.query_by_text("Start writing") && row_element(0));
  settle(screen);
  const Rect line = screen.box(row_element(0));
  for (u32 step = 0; step < 2; ++step) {
    {
      model::Transaction tr = page_editor.state()->tr();
      if (step == 0) tr.insert_text("x", 1);
      else tr.delete_range(1, 2);
      EXPECT(page_editor.dispatch(tr));
    }
    Array<RectI> rects;
    for (u32 i = 0; i < 100 && screen.rt.pending(); ++i) {
      screen.rt.frame(screen.canvas);
      if (screen.rt.stats.paint.damage_rects)
        for (const RectI& r : screen.rt.dl.damage) rects.push(r);
    }
    screen.act();
    EXPECTF((screen.query_by_text("Start writing") != nullptr) == (step == 1), "step %u", step);
    EXPECTF(rects.len == 1, "step %u: %u rects", step, rects.len);
    for (const RectI& r : rects)
      EXPECTF(r.x0 <= line.x0 && r.x1 >= line.x1 && r.y0 <= line.y0 && r.y1 >= line.y1 && r.x0 >= line.x0 - 1 &&
                  r.x1 <= line.x1 + 1 && r.y0 >= line.y0 - 6 && r.y1 <= line.y1 + 6,
              "step %u: damage %d,%d,%d,%d, the line %.1f,%.1f,%.1f,%.1f", step, r.x0, r.y0, r.x1, r.y1, line.x0, line.y0,
              line.x1, line.y1);
  }
}

// ---- Code blocks

// The notes plugins and code blocks: a state of make()'s blocks, or of one empty paragraph.
static model::StateRef code_state_of(void (*make)(const model::Schema*, Array<model::NodeRef>&)) {
  model::PluginRef plugins[] = {model::blocks_plugin(),  model::history_plugin(),
                                model::marks_plugin(),   model::mention_plugin(),
                                model::markdown_shortcuts_plugin(), model::code_block_plugin()};
  if (!make) return model::state_create({.plugins = {plugins, IW_COUNT(plugins)}});
  return state_of({plugins, IW_COUNT(plugins)}, make);
}
static model::StateRef code_notes_state() { return code_state_of(nullptr); }

// "Before" (positions 1 to 7), a cpp code block "int x = 1; // one" (9 to 26, "int |x" at 13), an
// empty code block (28) and "After" (30 to 35).
static void code_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  const model::NodeType* code = schema->node_type("code_block");
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "Before").get()));
  blocks.push(code->create_with(model::attrs(code, "language", "cpp").get(), model::text_node(schema, "int x = 1; // one").get()));
  blocks.push(code->create(model::attrs(code, "language", "cpp").get()));
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "After").get()));
}
static model::StateRef code_state() { return code_state_of(code_blocks); }

// bg-code and border-border in the light theme.
static const Color code_ink = rgb(0xFFFFFF), border_ink = rgb(0xE4E4E7);

// Text as the platform sends it, one character at a time, each laid out before the next.
static void send_chars(ui::testing::Screen& screen, Str text) {
  for (char ch : text) {
    send_text(screen, ch);
    screen.act();
  }
}

// The marks the owner of top-level block i drew.
static const Array<detail::EditorMark>& row_drawn(u32 i) {
  const detail::EditorCore* c = page_core();
  return c->slots[slot_of(c->keys[i])].drawn;
}

// "```cpp", Enter and "int x = 1; // one" make a cpp code block that looks like the library's
// CodeBlock (ui/components/code_block.h): a 1 px border-border frame with 4 px corners around
// bg-code, 13 px mono text on 20 px lines, 13 px in from the left edge (the border and 12 px of
// padding) and 17 px from the right one, 1 px down (no vertical padding), so one line is 22 px
// tall. The caret is one line tall at the text's top. The block wraps: 120 "w" on a new line break
// inside the padding into two lines, none wider than the text box, and the block grows by 20 px a
// line. It wraps anywhere, so its min-content width is one "w", one 13 px mono advance (7.15 px on
// one OS's mono face, 7.83 px on another's), under 20 px; with wrap-break-word the lines would
// break the same, but that width would be the 120 "w" (857.70 px at 7.15 px a letter).
TEST(editor_code_block_look) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = code_notes_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  send_chars(screen, "```cpp");
  screen.key(platform::Key::Enter);
  send_chars(screen, "int x = 1; // one");
  settle(screen);
  const model::Node* doc = page_editor.state()->doc.get();
  REQUIRE_EQ(doc->child_count(), 1);
  EXPECT(doc->child(0)->type->name == "code_block");
  EXPECT_EQ(doc->child(0)->attr("language").str(), "cpp");
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "int x = 1; // one");
  ui::Element* owner = row_element(0);
  REQUIRE(owner);
  Rect ob = screen.box(owner);
  const i32 x0 = whole(ob.x0), y0 = whole(ob.y0), x1 = whole(ob.x1), y1 = whole(ob.y1), ym = (y0 + y1) / 2;
  EXPECT_EQ(y1 - y0, 22);
  const Color paper = screen.pixel(x0 + 20, y1 + 20);
  EXPECT(paper != code_ink && paper != border_ink);
  EXPECT_EQ(screen.pixel(x0, ym), border_ink);
  EXPECT_EQ(screen.pixel(x1 - 1, ym), border_ink);
  EXPECT_EQ(screen.pixel(x1 - 20, y0), border_ink);
  EXPECT_EQ(screen.pixel(x1 - 20, y1 - 1), border_ink);
  EXPECT_EQ(screen.pixel(x0 + 6, ym), code_ink);  // the left padding
  EXPECT_EQ(screen.pixel(x1 - 8, ym), code_ink);  // the right padding
  EXPECT_EQ(screen.pixel(x0, y0), paper);         // outside the rounded corners
  EXPECT_EQ(screen.pixel(x1 - 1, y1 - 1), paper);
  ui::Element* seg = child_of(owner, 0, true);
  REQUIRE(seg && seg->style);
  const Rect sb = screen.box(seg);
  EXPECT_EQ(whole(sb.x0) - x0, 13);
  EXPECT_EQ(whole(sb.y0) - y0, 1);
  EXPECT_EQ(x1 - whole(sb.x1), 17);
  EXPECT(seg->style->text.family == ui::FontFamily::Mono);
  EXPECT_EQ(seg->style->text.size, 13.0f);
  EXPECT_EQ(seg->style->text.line_height, 20.0f);
  const detail::EditorMark* caret = drawn_caret();
  REQUIRE(caret);
  EXPECT_EQ(caret->y0, 1.0f);
  EXPECT_EQ(caret->y1 - caret->y0, 20.0f);
  {
    String line("\n");
    for (u32 i = 0; i < 120; ++i) line.append("w");
    model::Transaction tr = page_editor.state()->tr();
    tr.insert_text(line.str(), 1 + doc->child(0)->content_size());
    EXPECT(page_editor.dispatch(tr));
  }
  settle(screen);
  seg = child_of(row_element(0), 0, true);
  text::TextLayout* t = seg ? screen.rt.text_of(seg) : nullptr;
  REQUIRE(t);
  EXPECT(t->lines.len >= 3);
  for (u32 i = 0; i < t->lines.len; ++i)
    EXPECTF(t->lines[i].x + t->lines[i].width <= t->width + 0.01f, "line %u: %.1f + %.1f past %.1f", i, t->lines[i].x,
            t->lines[i].width, t->width);
  ob = screen.box(row_element(0));
  EXPECT_EQ(whole(ob.y1) - whole(ob.y0), 2 + 20 * (i32)t->lines.len);
  EXPECT(seg->style->text.overflow_wrap == ui::OverflowWrap::Anywhere);
  const f32 min_content = text::text_min_content(t);
  EXPECTF(min_content < 20.0f, "the min-content width is %.2f px", min_content);
}

// A code block paints the code surface, as the library's CodeBlock does: #FFFFFF in the light
// theme and #09090B in the dark one, in its border-border frame (#E4E4E7, #27272A). At the middle
// of "int x = 1; // one" and of the empty block, the left and right px are the frame and the px
// 6 px in from the left and 8 px in from the right (the padding) are the code surface, in each
// mode.
TEST(editor_code_block_paints_the_code_surface) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = code_state;
  screen.mount(editor_page);
  REQUIRE(row_element(1) && row_element(2));
  const ui::ThemeMode modes[] = {ui::ThemeMode::Light, ui::ThemeMode::Dark};
  const Color surface[] = {code_ink, rgb(0x09090B)}, frame[] = {border_ink, rgb(0x27272A)};
  for (u32 m = 0; m < 2; ++m) {
    screen.rt.theme.set_mode(modes[m]);
    settle(screen);
    for (u32 i = 1; i < 3; ++i) {
      const Rect ob = screen.box(row_element(i));
      const i32 x0 = whole(ob.x0), x1 = whole(ob.x1), ym = (whole(ob.y0) + whole(ob.y1)) / 2;
      const i32 xs[] = {x0, x0 + 6, x1 - 8, x1 - 1};
      for (u32 k = 0; k < IW_COUNT(xs); ++k) {
        const Color want = k == 0 || k == 3 ? frame[m] : surface[m], p = screen.pixel(xs[k], ym);
        EXPECTF(p == want, "%s, block %u: (%d, %d) is #%02X%02X%02X, not #%02X%02X%02X", m ? "dark" : "light", i, xs[k], ym, p.r,
                p.g, p.b, want.r, want.g, want.b);
      }
    }
  }
}

// Marks stay inside a code block's frame. A range from "int |x" (13) to "Af|ter" (32) paints from
// x's left edge to the padding box's right edge and down to its bottom, the frame's right and bottom
// px keeping the border; one from "Be|fore" (3) to "int |x" paints from the padding box's left edge
// and top to x's left edge; one over the whole block (3 to 32) paints its padding box but its 3 px
// inner corners. A caret in the empty code block shows 13 px in and 1 px down, one 20 px line
// tall, and the empty block is as tall as a block of one line. The blocks sit at half px ("Before"
// is 24.5 px tall): marks land on whole px of the window, so they compare there.
TEST(editor_code_block_marks) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = code_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  REQUIRE(row_element(1) && row_element(2));
  const Rect ob = screen.box(row_element(1));
  const i32 x0 = whole(ob.x0), y0 = whole(ob.y0), x1 = whole(ob.x1), y1 = whole(ob.y1), ym = (y0 + y1) / 2;

  select_range(13, 32);
  settle(screen);
  {
    const Array<detail::EditorMark>& drawn = row_drawn(1);
    REQUIRE(drawn.len == 1 && drawn[0].kind == detail::EditorMarkKind::partial);
    const detail::EditorMark& m = drawn[0];
    EXPECT_EQ(whole(ob.x0 + m.x1), x1 - 1);
    EXPECT_EQ(whole(ob.y0 + m.y0), y0 + 1);
    EXPECT_EQ(whole(ob.y0 + m.y1), y1 - 1);
    const i32 sx = whole(ob.x0 + m.x0);
    EXPECT_EQ(screen.pixel(sx, y1 - 2), sel_ink);  // the rect's first column, under the glyphs
    EXPECT_EQ(screen.pixel(sx - 1, y1 - 2), code_ink);
    EXPECT_EQ(screen.pixel(x1 - 20, y0 + 1), sel_ink);  // the line's top
    EXPECT_EQ(screen.pixel(x1 - 2, ym), sel_ink);
    EXPECT_EQ(screen.pixel(x1 - 1, ym), border_ink);
    EXPECT_EQ(screen.pixel(x1 - 20, y1 - 2), sel_ink);
    EXPECT_EQ(screen.pixel(x1 - 20, y1 - 1), border_ink);
  }

  select_range(3, 13);
  settle(screen);
  {
    const Array<detail::EditorMark>& drawn = row_drawn(1);
    REQUIRE(drawn.len == 1 && drawn[0].kind == detail::EditorMarkKind::partial);
    const detail::EditorMark& m = drawn[0];
    EXPECT_EQ(whole(ob.x0 + m.x0), x0 + 1);
    EXPECT_EQ(whole(ob.y0 + m.y0), y0 + 1);
    EXPECT_EQ(whole(ob.y0 + m.y1), y1 - 1);
    EXPECT_EQ(screen.pixel(x0, ym), border_ink);
    EXPECT_EQ(screen.pixel(x0 + 1, ym), sel_ink);
    EXPECT_EQ(screen.pixel(x0 + 6, y0), border_ink);
    EXPECT_EQ(screen.pixel(x0 + 6, y0 + 1), sel_ink);
    const i32 ex = whole(ob.x0 + m.x1);
    EXPECT_EQ(screen.pixel(ex - 1, y1 - 2), sel_ink);  // the rect's last column
    EXPECT_EQ(screen.pixel(ex, y1 - 2), code_ink);
  }

  select_range(3, 32);
  settle(screen);
  {
    const Array<detail::EditorMark>& drawn = row_drawn(1);
    REQUIRE(drawn.len == 1 && drawn[0].kind == detail::EditorMarkKind::full);
    EXPECT_EQ(screen.pixel(x0, ym), border_ink);
    EXPECT_EQ(screen.pixel(x0 + 1, ym), sel_ink);
    EXPECT_EQ(screen.pixel(x1 - 2, ym), sel_ink);
    EXPECT_EQ(screen.pixel(x1 - 1, ym), border_ink);
    EXPECT(screen.pixel(x0 + 1, y0 + 1) != sel_ink);  // the inner corners clip the overlay
    EXPECT(screen.pixel(x1 - 2, y1 - 2) != sel_ink);
  }

  move_caret(28);
  settle(screen);
  const Rect eb = screen.box(row_element(2));
  EXPECT_EQ(whole(eb.y1) - whole(eb.y0), 22);
  const detail::EditorMark* caret = drawn_caret();
  REQUIRE(caret);
  EXPECT_EQ(whole(eb.x0 + caret->x0), whole(eb.x0) + 13);
  EXPECT_EQ(whole(eb.y0 + caret->y0), whole(eb.y0) + 1);
  EXPECT_EQ(caret->y1 - caret->y0, 20.0f);
  EXPECT_EQ(screen.pixel(whole(eb.x0) + 13, whole(eb.y0) + 11), caret_ink);
}

// A code block "x\ny\nz" (positions 1 to 6), "Middle" (8 to 14), a code block "a\nb\nc" (16 to
// 21) and "After" (23 to 28).
static void code_then_text_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  const model::NodeType* code = schema->node_type("code_block");
  blocks.push(code->create_with(nullptr, model::text_node(schema, "x\ny\nz").get()));
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "Middle").get()));
  blocks.push(code->create_with(nullptr, model::text_node(schema, "a\nb\nc").get()));
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "After").get()));
}
static model::StateRef code_then_text_state() { return code_state_of(code_then_text_blocks); }

// The caret paints inside the box its block paints. Its rect is the line box in whole device px,
// rounded as the painter rounds the block's edges, so it can end past the unsnapped padding box by
// less than a device px without covering a border px. At 100% the second code block runs from y
// 86.5 to 148.5, painted as rows 87 to 148 with its bottom border on row 148; the caret on its last
// line ends 61.5 into it, half a px past its padding box (61), and covers rows 128 to 147, the
// line's 20 px, so row 148 keeps the border's #C1C9BD. "After" starts at 148.5 and its caret covers
// rows 149 to 172. With the view 0.4 px lower at 100%, every row moves and the result holds.
TEST(editor_caret_stays_inside_code_block_and_next_paragraph) {
  struct View {
    f32 scale;
    Str classes;
  };
  const View views[] = {{1, "h-[480px] w-[640px]"},
                        {1, "mt-[0.4px] h-[480px] w-[640px]"},
                        {1.25f, "h-[480px] w-[640px]"},
                        {1.5f, "h-[480px] w-[640px]"}};
  const i32 stops[] = {6, 11, 21, 25};  // the last line of each code block, then the paragraph after it
  for (const View& v : views) {
    const f32 s = v.scale;
    ui::testing::Screen screen({.scale = s, .pixels = true});
    fail_on_errors(screen);
    page_init = code_then_text_state;
    caret_props = caret_options();
    caret_props.classes = v.classes;
    screen.mount(caret_page);
    screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
    for (u32 i = 0; i < IW_COUNT(stops); ++i) {
      move_caret(stops[i]);
      settle(screen);
      const detail::EditorMark* caret = drawn_caret();
      ui::Element* owner = row_element(i);
      REQUIRE(caret && !caret->hidden && head_owner() == owner);
      const i32 code = i & 1 ? 0 : 1;  // the code block's 1 device px border; a paragraph has none
      const Rect box = screen.box(owner);
      const i32 x = whole((box.x0 + caret->x0) * s);
      const i32 y0 = whole((box.y0 + caret->y0) * s), y1 = whole((box.y0 + caret->y1) * s);
      const i32 in0 = whole(box.y0 * s) + code, in1 = whole(box.y1 * s) - code;
      EXPECTF(y0 >= in0 && y1 <= in1, "%g%% %.*s, at %d: the caret on rows %d to %d, its block's inside %d to %d", s * 100,
              (int)v.classes.len(), v.classes.ptr, stops[i], y0, y1, in0, in1);
      EXPECTF(y1 - y0 == whole((code ? 20 : 24) * s), "%g%% %.*s, at %d: the caret is %d rows tall", s * 100,
              (int)v.classes.len(), v.classes.ptr, stops[i], y1 - y0);
      EXPECT(screen.pixel(x, y0) == caret_ink && screen.pixel(x, y1 - 1) == caret_ink);
      const i32 border = whole(screen.box(row_element(i & ~1u)).y1 * s) - 1;
      const Color b = screen.pixel(x, border);
      EXPECTF(b == border_ink, "%g%% %.*s, at %d: the border's (%d, %d) is #%02X%02X%02X", s * 100, (int)v.classes.len(),
              v.classes.ptr, stops[i], x, border, b.r, b.g, b.b);
    }
  }
}

// Whether the center of px (x, y), counted from a corner of a box rounded r px, lies inside the box
// inset by `in` px, its corner rounded r - in px around the same center.
static bool inside_corner(i32 x, i32 y, f32 r, f32 in) {
  const f32 cx = (f32)x + 0.5f, cy = (f32)y + 0.5f;
  if (cx < in || cy < in) return false;
  return cx >= r || cy >= r || hypotf(cx - r, cy - r) < r - in;
}

// The ring of a node-selected code block fills its padding box with the same corners: rounded-sm
// less the 1 px border, 3 px at the default --radius (9 px) and 7 px at --radius 18 px. So at the 4
// corners each px of the ring's band (centers between the border's inner edge and the ring's inner
// edge) has the ring in it: darker than the border in one channel at least. With rounded-sm, the
// block's bg-code showed through between the border and the ring, lighter than the border in all
// three: px (2, 1) and (1, 2) from each corner were #D6D3C8, and at --radius 18 px (5, 1) and
// (1, 5) #D4D1C4.
TEST(editor_code_block_ring_fits_its_corners) {
  for (u32 round = 0; round < 2; ++round) {
    const char* theme = round ? "--radius 18px" : "the default --radius";
    ui::testing::Screen screen({.pixels = true});
    fail_on_errors(screen);
    if (round) screen.rt.theme.set_root_classes("[--radius:18px]");
    page_init = code_state;
    caret_props = caret_options();
    screen.mount(caret_page);
    screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
    select_node(8);
    settle(screen);
    REQUIRE(page_editor.state()->selection.is_node());
    ui::Element* owner = row_element(1);
    REQUIRE(owner && owner->style);
    const f32 r = round ? 10.8f : 6.0f;  // rounded-sm: --radius * 6 / 10
    EXPECTF(fabsf(owner->style->radius[0] - r) < 1e-3f, "%s: the block rounded %g px", theme, owner->style->radius[0]);
    ui::Element* ring = nullptr;
    for (ui::Element* k = owner->first; k; k = k->next)
      if (find(k->classes, "ring-ring") >= 0) ring = k;
    REQUIRE(ring && ring->style);
    for (u32 i = 0; i < 4; ++i)
      EXPECTF(fabsf(ring->style->radius[i] - (r - 1)) < 1e-3f, "%s: corner %u of the ring rounded %g px", theme, i, ring->style->radius[i]);
    const Rect ob = screen.box(owner);
    const i32 x0 = whole(ob.x0), y0 = whole(ob.y0), x1 = whole(ob.x1) - 1, y1 = whole(ob.y1) - 1;
    for (u32 corner = 0; corner < 4; ++corner)
      for (i32 dy = 0; dy < (i32)r + 2; ++dy)
        for (i32 dx = 0; dx < (i32)r + 2; ++dx) {
          if (!inside_corner(dx, dy, r, 1) || inside_corner(dx, dy, r, 3)) continue;
          const i32 x = corner & 1 ? x1 - dx : x0 + dx, y = corner & 2 ? y1 - dy : y0 + dy;
          const Color p = screen.pixel(x, y);
          EXPECTF(p.r < border_ink.r || p.g < border_ink.g || p.b < border_ink.b, "%s: (%d, %d) is #%02X%02X%02X", theme, x, y,
                  p.r, p.g, p.b);
        }
  }
}

static Str code_hint(const model::Node* block) { return block->type->code ? Str("Code") : Str(); }

// An empty code block's placeholder shows where its text would: 13 px in, 1 px down and 17 px from
// the right edge, one 20 px line, and the block stays 22 px tall.
TEST(editor_code_block_placeholder) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = code_state;
  ph_props = ph_options({}, code_hint);
  screen.mount(ph_page);
  ui::Element* hint = screen.query_by_text("Code");
  REQUIRE(hint);
  EXPECT(hint->parent == row_element(2));
  const Rect eb = screen.box(row_element(2)), hb = screen.box(hint);
  EXPECT_EQ(whole(hb.x0) - whole(eb.x0), 13);
  EXPECT_EQ(whole(hb.y0) - whole(eb.y0), 1);
  EXPECT_EQ(whole(eb.x1) - whole(hb.x1), 17);
  EXPECT_EQ(whole(hb.y1) - whole(hb.y0), 20);
  EXPECT_EQ(whole(eb.y1) - whole(eb.y0), 22);
}

// ---- Decorations

static void (*deco_make)(const model::Schema*, Array<model::NodeRef>&) = nullptr;
static model::PluginRef (*deco_plugin)() = nullptr;

// The notes plugins, code blocks, lists and deco_plugin's plugin over deco_make's blocks.
static model::StateRef deco_state() {
  model::PluginRef plugins[] = {model::blocks_plugin(),  model::history_plugin(),
                                model::marks_plugin(),   model::mention_plugin(),
                                model::markdown_shortcuts_plugin(), model::code_block_plugin(),
                                model::lists_plugin(),   deco_plugin()};
  return state_of({plugins, IW_COUNT(plugins)}, deco_make);
}

static model::NodeRef deco_paragraph(const model::Schema* schema, Str text) {
  return schema->node_type("paragraph")->create_with(nullptr, model::text_node(schema, text).get());
}

// The colors the hooks below give: red for "TODO" (the header's example), blue for a word or a
// whole block, purple for a mark.
static const Color todo_light = rgb(0xB91C1C), todo_dark = rgb(0xF87171);
static const Color word_light = rgb(0x1D4ED8), word_dark = rgb(0x93C5FD);
static const Color tint_light = rgb(0x7E22CE), tint_dark = rgb(0xD8B4FE);

// The runs a text element paints: "4..8 B91C1C/F87171" for bytes [4, 8) in a light and a dark
// color outside the palette, "4..6 ink 2" for palette slot 2 as runs_of gives it, no color for a
// run that keeps the element's, then its fields (fields_of): "6..8 oblique" is em over plain text
// and "9..13 1D4ED8/93C5FD mono" a code mark under a blue run; "none" without runs.
static String colors_of(const ui::Element* el) {
  String s;
  ui::TextRuns* runs = el ? el->text_runs() : nullptr;
  if (!runs || !runs->len) s.append("none");
  const detail::EditorPalette& palette = detail::editor_palette();
  for (u32 i = 0; runs && i < runs->len; ++i) {
    const text::ColorRun& r = runs->data()[i];
    s.appendf("%s%u..%u", i ? ", " : "", r.from, r.to);
    if (r.light.a || r.dark.a) {
      u32 slot = 99;
      for (u32 k = 0; k < IW_COUNT(palette.light) && slot == 99; ++k)
        if (palette.light[k] == r.light && palette.dark[k] == r.dark) slot = k;
      if (slot != 99) s.appendf(" ink %u", slot);
      else s.appendf(" %02X%02X%02X/%02X%02X%02X", r.light.r, r.light.g, r.light.b, r.dark.r, r.dark.g, r.dark.b);
    }
    s.append(fields_of(r).str());
  }
  return s;
}

// The colors of text segment n of top-level textblock i.
static String segment_colors(u32 i, u32 n = 0) { return colors_of(child_of(row_element(i), n, true)); }

// The header's example (editor_hooks.h): each "TODO" in red.
static Slice<const text::ColorRun> todo_runs(const EditorDecorate& d) {
  d.out->clear();
  d.block->for_each([&](const model::Node* child, i32 offset, i32) {
    if (!child->is_text()) return;
    const Str t = child->text();
    for (u32 i = 0; i + 4 <= t.len(); ++i)
      if (starts_with(sub(t, i), "TODO"))
        d.out->push({.from = (u32)offset + i, .to = (u32)offset + i + 4, .light = rgb(0xB91C1C), .dark = rgb(0xF87171)});
  });
  return d.out->slice();
}
static const EditorDecorations kTodo = {.runs = todo_runs};
static const model::PluginExtension kTodoHooks[] = {{&kEditorDecorationsKey, &kTodo}};
static model::PluginRef todo_plugin() { return model::plugin_create({.name = "todo", .extensions = {kTodoHooks, 1}}); }

// "fix TODO now" (its content from 1 to 13) and "@Dana TODO" (15 to 21, the chip from 15 to 16).
static void todo_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  blocks.push(deco_paragraph(schema, "fix TODO now"));
  Array<model::NodeRef> parts;
  parts.push(mention(schema, "u1", "Dana"));
  parts.push(model::text_node(schema, " TODO"));
  blocks.push(textblock(schema->node_type("paragraph"), nullptr, parts));
}

// The header's example paints "TODO" in "fix TODO now" red: B91C1C in the light theme, F87171 in
// the dark one. The run holds both colors, so the switch repaints and renders no block. Runs are
// in content offsets: after a chip, "TODO" is at 2 to 6, bytes 1 to 5 of the text after the chip,
// and the empty text before the chip has none. A preedit keeps its own color inside a run, and
// the run's halves around it stay red: "ka" at "TO|DO" gives 4..6, 6..8 (the preedit) and 8..10;
// "x" over "TODO"'s "OD" gives 4..5, 5..6 and 6..7.
TEST(editor_decoration_colors_each_todo) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  deco_plugin = todo_plugin;
  deco_make = todo_blocks;
  page_init = deco_state;
  screen.mount(editor_page);
  EXPECT_EQ(segment_colors(0).str(), "4..8 B91C1C/F87171");
  EXPECT_EQ(segment_colors(1, 0).str(), "none");
  EXPECT_EQ(segment_colors(1, 1).str(), "1..5 B91C1C/F87171");
  auto count = [&](Color c) {
    u32 n = 0;
    for (const auto& q : screen.rt.dl.quads) n += q.color == c ? 1 : 0;
    return n;
  };
  EXPECTF(count(todo_light) >= 8, "%u red glyphs", count(todo_light));
  const EditorStats light = page_editor.stats();
  screen.rt.theme.set_mode(ui::ThemeMode::Dark);
  screen.act();
  EXPECTF(count(todo_dark) >= 8, "%u red glyphs", count(todo_dark));
  EXPECT_EQ(count(todo_light), 0);
  EXPECT_EQ(page_editor.stats().decoration_calls, light.decoration_calls);
  EXPECT_EQ(page_editor.stats().blocks_rendered, light.blocks_rendered);
  screen.rt.theme.set_mode(ui::ThemeMode::Light);
  screen.act();

  EXPECT(page_editor.set_preedit(7, 7, "ka"));
  screen.act();
  EXPECT_EQ(segment_colors(0).str(), "4..6 B91C1C/F87171, 6..8 ink 2, 8..10 B91C1C/F87171");
  EXPECT(page_editor.set_preedit(6, 8, "x"));
  screen.act();
  EXPECT_EQ(segment_colors(0).str(), "4..5 B91C1C/F87171, 5..6 ink 2, 6..7 B91C1C/F87171");
  page_editor.clear_preedit();
  screen.act();
  EXPECT_EQ(segment_colors(0).str(), "4..8 B91C1C/F87171");
}

// Each call as "text<before's text" ("<null" at an owner's first render), joined by "|".
static String deco_log;
static Slice<const text::ColorRun> logged_runs(const EditorDecorate& d) {
  if (deco_log.len()) deco_log.append('|');
  d.block->append_text_content(deco_log);
  deco_log.append('<');
  if (d.before) d.before->append_text_content(deco_log);
  else deco_log.append("null");
  return {};
}
static const EditorDecorations kLogged = {.runs = logged_runs};
static const model::PluginExtension kLoggedHooks[] = {{&kEditorDecorationsKey, &kLogged}};
static model::PluginRef logged_plugin() { return model::plugin_create({.name = "logged", .extensions = {kLoggedHooks, 1}}); }

// "one" (its content from 1 to 4), a code block "int x" (6 to 11) and "two" (13 to 16).
static void logged_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* code = schema->node_type("code_block");
  blocks.push(deco_paragraph(schema, "one"));
  blocks.push(code->create_with(nullptr, model::text_node(schema, "int x").get()));
  blocks.push(deco_paragraph(schema, "two"));
}

// The view asks a runs hook once per textblock it renders: 3 times at the mount, without a block
// before, then once for "y" typed into the code block, with the block it showed before. The
// paragraphs around it do not render, and the hook does not hear about them.
TEST(editor_decoration_asks_once_per_rendered_textblock) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  deco_plugin = logged_plugin;
  deco_make = logged_blocks;
  page_init = deco_state;
  deco_log.clear();
  screen.mount(editor_page);
  const EditorStats mount = page_editor.stats();
  EXPECT_EQ(mount.blocks_rendered, 3);
  EXPECT_EQ(mount.decoration_calls, 3);
  EXPECT_EQ(deco_log.str(), "one<null|int x<null|two<null");
  deco_log.clear();
  model::Transaction tr = page_editor.state()->tr();
  tr.insert_text("y", 11);
  EXPECT(page_editor.dispatch(tr));
  settle(screen);
  const EditorStats typed = page_editor.stats();
  EXPECT_EQ(typed.rows_rendered - mount.rows_rendered, 1);
  EXPECT_EQ(typed.blocks_rendered - mount.blocks_rendered, 1);
  EXPECT_EQ(typed.decoration_calls - mount.decoration_calls, 1);
  EXPECT_EQ(deco_log.str(), "int xy<int x");
}

// A word kept in a plugin's state: "two" at first, "one" after a transaction with meta 1, "two"
// again after one with meta 0. Its matches are blue: runs that read more than their block.
struct WordField : model::RcObject {
  Str word;
};
static const model::PluginKey kWordKey{"word"};
static model::RcRef word_value(Str word) {
  WordField* w = heap_new<WordField>();
  w->destroy = [](const model::RcObject* o) { heap_delete((WordField*)o); };
  w->word = word;
  return model::RcRef::adopt(w);
}
static Str word_of(const model::EditorState& s) {
  const WordField* w = (const WordField*)s.field(&kWordKey);
  return w ? w->word : Str();
}
// Runs over each match of word in d.block's text.
static Slice<const text::ColorRun> match_runs(const EditorDecorate& d, Str word, Color light, Color dark) {
  d.out->clear();
  if (word.empty()) return {};
  d.block->for_each([&](const model::Node* child, i32 offset, i32) {
    if (!child->is_text()) return;
    const Str t = child->text();
    for (u32 i = 0; i + word.len() <= t.len(); ++i)
      if (starts_with(sub(t, i), word))
        d.out->push({.from = (u32)offset + i, .to = (u32)(offset + i + word.len()), .light = light, .dark = dark});
  });
  return d.out->slice();
}
static Slice<const text::ColorRun> word_runs(const EditorDecorate& d) {
  return match_runs(d, word_of(*d.state), word_light, word_dark);
}
// The textblocks holding the old word or the new one, by the position where each one's content
// starts.
static void word_changed(const model::EditorState& before, const model::EditorState& after, Array<i32>* positions, void*) {
  const Str was = word_of(before), now = word_of(after);
  if (was == now) return;
  after.doc->descendants([&](const model::Node* node, i32 pos, const model::Node*, i32) {
    if (!node->is_textblock()) return true;
    const String text = node->text_content();
    if (find(text.str(), was) >= 0 || find(text.str(), now) >= 0) positions->push(pos + 1);
    return false;
  });
}
static const EditorDecorations kWord = {.runs = word_runs, .changed = word_changed};
static const model::PluginExtension kWordHooks[] = {{&kEditorDecorationsKey, &kWord}};
static model::PluginRef word_plugin() {
  model::PluginSpec spec{.name = "word", .key = &kWordKey, .extensions = {kWordHooks, 1}};
  spec.state.init = [](const model::Plugin*, const model::StateInit&, const model::EditorState&) { return word_value("two"); };
  spec.state.apply = [](const model::Plugin*, const model::Transaction& tr, const model::RcObject* v, const model::EditorState&,
                        const model::EditorState&) {
    const i64 m = tr.meta_num(&kWordKey, -1);
    return m < 0 ? model::RcRef(v) : word_value(m ? Str("one") : Str("two"));
  };
  return model::plugin_create(spec);
}

// "one", "two" and "three": their content from 1 to 4, 6 to 9 and 11 to 16.
static void word_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  blocks.push(deco_paragraph(schema, "one"));
  blocks.push(deco_paragraph(schema, "two"));
  blocks.push(deco_paragraph(schema, "three"));
}

static void set_word(i64 meta) {
  model::Transaction tr = page_editor.state()->tr();
  tr.set_meta(&kWordKey, meta);
  EXPECT(page_editor.dispatch(tr));
}

// The word turning from "two" to "one" changes the runs of "one" and "two" but no block: changed
// lists them, and only their owners render again, by a dispatch or by set_state (2 rows, 2 blocks,
// 2 calls each time). "three" never renders again.
TEST(editor_decoration_changed_renders_the_listed_blocks) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  deco_plugin = word_plugin;
  deco_make = word_blocks;
  page_init = deco_state;
  screen.mount(editor_page);
  EXPECT_EQ(segment_colors(0).str(), "none");
  EXPECT_EQ(segment_colors(1).str(), "0..3 1D4ED8/93C5FD");
  EditorStats was = page_editor.stats();
  set_word(1);
  settle(screen);
  EditorStats now = page_editor.stats();
  EXPECT_EQ(segment_colors(0).str(), "0..3 1D4ED8/93C5FD");
  EXPECT_EQ(segment_colors(1).str(), "none");
  EXPECT_EQ(segment_colors(2).str(), "none");
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 2);
  EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 2);
  EXPECT_EQ(now.decoration_calls - was.decoration_calls, 2);

  was = now;
  model::Transaction back = page_editor.state()->tr();
  back.set_meta(&kWordKey, 0);
  page_editor.set_state(page_editor.state()->apply(back));
  settle(screen);
  now = page_editor.stats();
  EXPECT_EQ(segment_colors(0).str(), "none");
  EXPECT_EQ(segment_colors(1).str(), "0..3 1D4ED8/93C5FD");
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 2);
  EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 2);
  EXPECT_EQ(now.decoration_calls - was.decoration_calls, 2);

  // The same word again lists nothing.
  was = now;
  set_word(0);
  settle(screen);
  now = page_editor.stats();
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 0);
  EXPECT_EQ(now.decoration_calls - was.decoration_calls, 0);
}

// A list of two items, "one" (its content from 3 to 6) and "two" (10 to 13).
static void word_list_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* item = schema->node_type("list_item");
  Array<model::NodeRef> items;
  Array<const model::Node*> nodes;
  nodes.push(items.push(item->create_with(nullptr, deco_paragraph(schema, "one").get())).get());
  nodes.push(items.push(item->create_with(nullptr, deco_paragraph(schema, "two").get())).get());
  blocks.push(schema->node_type("bullet_list")->create_checked(nullptr, model::Fragment::from_array(nodes.slice())));
}

// "x" goes into the first item as the word turns to "one": the list renders for the edit, with the
// first item and its paragraph, and the second item's paragraph renders for the word once the list
// shows the new document (it waited for its owner): 1 row, 4 blocks and 2 calls.
TEST(editor_decoration_changed_reaches_an_unchanged_item) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  deco_plugin = word_plugin;
  deco_make = word_list_blocks;
  page_init = deco_state;
  screen.mount(editor_page);
  EXPECT_EQ(colors_of(screen.get_by_text("one")).str(), "none");
  EXPECT_EQ(colors_of(screen.get_by_text("two")).str(), "0..3 1D4ED8/93C5FD");
  const EditorStats was = page_editor.stats();
  model::Transaction tr = page_editor.state()->tr();
  tr.insert_text("x", 3);
  tr.set_meta(&kWordKey, 1);
  EXPECT(page_editor.dispatch(tr));
  settle(screen);
  const EditorStats now = page_editor.stats();
  EXPECT_EQ(colors_of(screen.get_by_text("xone")).str(), "1..4 1D4ED8/93C5FD");
  EXPECT_EQ(colors_of(screen.get_by_text("two")).str(), "none");
  EXPECT_EQ(now.rows_rendered - was.rows_rendered, 1);
  EXPECT_EQ(now.blocks_rendered - was.blocks_rendered, 4);
  EXPECT_EQ(now.decoration_calls - was.decoration_calls, 2);
  EXPECT(!page_core()->deco_waiting.len);
}

static const EditorDecorations kNoDeco = {};
static model::StateRef decoless_state() {
  static const model::PluginExtension hook = {&kEditorDecorationsKey, &kNoDeco};
  return hookless_state("no-deco", &hook);
}

// A runs hook keeping a cache without a drop.
static u32 leaky_word = 0;
static Slice<const text::ColorRun> leaky_runs(const EditorDecorate& d) {
  *d.cache = &leaky_word;
  return {};
}
static const EditorDecorations kLeaky = {.runs = leaky_runs};
static const model::PluginExtension kLeakyHooks[] = {{&kEditorDecorationsKey, &kLeaky}};
static model::PluginRef leaky_plugin() { return model::plugin_create({.name = "leaky", .extensions = {kLeakyHooks, 1}}); }

// Runs [0, 3) then [7, 5), which is empty.
static Slice<const text::ColorRun> bad_runs(const EditorDecorate& d) {
  d.out->clear();
  d.out->push({.from = 0, .to = 3, .light = word_light, .dark = word_dark});
  d.out->push({.from = 7, .to = 5, .light = word_light, .dark = word_dark});
  return d.out->slice();
}
static const EditorDecorations kBad = {.runs = bad_runs};
static const model::PluginExtension kBadHooks[] = {{&kEditorDecorationsKey, &kBad}};
static model::PluginRef bad_plugin() { return model::plugin_create({.name = "bad-runs", .extensions = {kBadHooks, 1}}); }

static void hello_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  blocks.push(deco_paragraph(schema, "hello world!"));
}

// An EditorDecorations without runs or mark_style is reported when the view collects the hooks,
// and left out. A cache without a drop is reported once for 3 paragraphs. Debug builds report
// [7, 5) in "hello world!" and render the block without the hook's runs; release builds skip the
// empty run and keep [0, 3).
TEST(editor_decoration_misuse) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  u32 n = editor_misuse_count();
  page_init = decoless_state;
  screen.mount(editor_page);
  EXPECTF(misused(n, "plugin \"no-deco\" lists an EditorDecorations without runs or mark_style"), "%s",
          editor_last_misuse().ptr);
  EXPECT(!page_core()->decorations.len);
  EXPECT_EQ(page_editor.stats().decoration_calls, 0);

  deco_plugin = leaky_plugin;
  deco_make = word_blocks;
  page_editor.set_state(deco_state());
  settle(screen);
  EXPECTF(misused(n, "plugin \"leaky\" keeps a cache in EditorDecorate::cache without a drop"), "%s",
          editor_last_misuse().ptr);
  EXPECT_EQ(page_editor.stats().decoration_calls, 3);

  deco_plugin = bad_plugin;
  deco_make = hello_blocks;
  page_editor.set_state(deco_state());
  settle(screen);
  if (IW_DEBUG) {
    EXPECTF(misused(n, "plugin \"bad-runs\" gave run 2 [7, 5) in a block of 12 offsets"), "%s", editor_last_misuse().ptr);
    EXPECT_EQ(segment_colors(0).str(), "none");
  } else {
    EXPECT_EQ(editor_misuse_count(), n);
    EXPECT_EQ(segment_colors(0).str(), "0..3 1D4ED8/93C5FD");
  }
}

// A cache per owner on the heap, counted.
static i32 caches_live = 0, caches_dropped = 0;
static Slice<const text::ColorRun> cached_runs(const EditorDecorate& d) {
  if (!*d.cache) {
    *d.cache = heap_new<u32>(0u);
    ++caches_live;
  }
  ++*(u32*)*d.cache;
  return {};
}
static void cached_drop(void* cache) {
  heap_delete((u32*)cache);
  --caches_live;
  ++caches_dropped;
}
static const EditorDecorations kCached = {.runs = cached_runs, .drop = cached_drop};
static const model::PluginExtension kCachedHooks[] = {{&kEditorDecorationsKey, &kCached}};
static model::PluginRef cached_plugin() { return model::plugin_create({.name = "cached", .extensions = {kCachedHooks, 1}}); }

// Each owner's cache goes with it: deleting "two" drops 1 of 3, and a state of plugins without the
// hook drops the rest. A state of the same plugins keeps them.
TEST(editor_decoration_caches_drop_with_their_owners) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  caches_live = caches_dropped = 0;
  deco_plugin = cached_plugin;
  deco_make = word_blocks;
  page_init = deco_state;
  screen.mount(editor_page);
  EXPECT_EQ(caches_live, 3);
  {
    model::Transaction tr = page_editor.state()->tr();
    tr.delete_range(5, 10);
    EXPECT(page_editor.dispatch(tr));
  }
  settle(screen);
  EXPECT_EQ(doc_text(page_editor.state().get()).str(), "one|three");
  EXPECT_EQ(caches_live, 2);
  EXPECT_EQ(caches_dropped, 1);
  {
    model::Transaction typed = page_editor.state()->tr();
    typed.insert_text("x", 1);
    page_editor.set_state(page_editor.state()->apply(typed));
  }
  settle(screen);
  EXPECT_EQ(caches_live, 2);
  EXPECT_EQ(caches_dropped, 1);
  page_editor.set_state(notes_state());
  settle(screen);
  EXPECT_EQ(caches_live, 0);
  EXPECT_EQ(caches_dropped, 3);
}

// The view stops showing the editor (step 0: it unmounts; step 3: it and the editor go in one
// commit): every cache goes each time.
TEST(editor_decoration_caches_drop_with_the_view) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  caches_live = caches_dropped = 0;
  deco_plugin = cached_plugin;
  deco_make = word_blocks;
  outer_init = deco_state;
  screen.mount(outer_page);
  const u32 steps[] = {1, 0, 1, 3};
  const i32 live[] = {3, 0, 3, 0}, dropped[] = {0, 3, 3, 6};
  for (u32 i = 0; i < IW_COUNT(steps); ++i) {
    outer_step.set(steps[i]);
    screen.act();
    EXPECTF(caches_live == live[i] && caches_dropped == dropped[i], "step %u: %d live, %d dropped", steps[i], caches_live,
            caches_dropped);
  }
  outer_init = short_list_state;
}

// Typing before "TODO" allocates nothing in the view once warm (the hook's scratch keeps its
// capacity), and each of the 4 characters asks the hook once.
TEST(editor_decoration_typing_allocates_nothing) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  deco_plugin = todo_plugin;
  deco_make = todo_blocks;
  page_init = deco_state;
  screen.mount(editor_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  type_at_caret(screen, box, "ab");  // warm-up
  const EditorStats warm = page_editor.stats();
  type_at_caret(screen, box, "cdef");
  const EditorStats typed = page_editor.stats();
  EXPECT(screen.query_by_text("abcdeffix TODO now"));
  EXPECT_EQ(segment_colors(0).str(), "10..14 B91C1C/F87171");
  EXPECT_EQ(typed.decoration_calls - warm.decoration_calls, 4);
  EXPECT_EQ(typed.view_allocs - warm.view_allocs, 0);
}

// A tint mark that the view does not style, purple through mark_style, and a blue run over each
// whole block.
static const model::MarkSpec kTintMarks[] = {{.name = "tint"}};
static Slice<const text::ColorRun> block_runs(const EditorDecorate& d) {
  d.out->clear();
  d.out->push({.from = 0, .to = (u32)d.block->content_size(), .light = word_light, .dark = word_dark});
  return d.out->slice();
}
static bool tint_style(const model::Mark* mark, text::ColorRun* run, void*) {
  if (mark->type->name != "tint") return false;
  run->light = tint_light;
  run->dark = tint_dark;
  return true;
}
static const EditorDecorations kTintRuns = {.runs = block_runs, .mark_style = tint_style};
static const EditorDecorations kTintStyle = {.mark_style = tint_style};
static const model::PluginExtension kTintRunsHooks[] = {{&kEditorDecorationsKey, &kTintRuns}};
static const model::PluginExtension kTintStyleHooks[] = {{&kEditorDecorationsKey, &kTintStyle}};
static model::PluginRef tint_runs_plugin() {
  return model::plugin_create({.name = "tint", .schema = {.marks = {kTintMarks, 1}}, .extensions = {kTintRunsHooks, 1}});
}
static model::PluginRef tint_style_plugin() {
  return model::plugin_create({.name = "tint", .schema = {.marks = {kTintMarks, 1}}, .extensions = {kTintStyleHooks, 1}});
}

// "plain em code tint": em over "em" (offsets 6 to 8), code over "code" (9 to 13), tint over
// "tint" (14 to 18).
static void tint_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  Array<model::NodeRef> parts;
  parts.push(model::text_node(schema, "plain "));
  parts.push(marked(schema, "em", "em"));
  parts.push(model::text_node(schema, " "));
  parts.push(marked(schema, "code", "code"));
  parts.push(model::text_node(schema, " "));
  parts.push(marked(schema, "tint", "tint"));
  blocks.push(textblock(schema->node_type("paragraph"), nullptr, parts));
}

// Field by field, the view's own mark style comes first, then mark_style, then the runs. A blue
// run over the whole block colors the plain text, colors "em" and keeps its slant, colors "code"
// and keeps its mono face, and leaves "tint" its purple. mark_style alone colors "tint" and leaves
// the rest as the view styles it without hooks: "em" slanted and "code" mono, in the text's color.
TEST(editor_decoration_composes_with_marks) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  deco_plugin = tint_runs_plugin;
  deco_make = tint_blocks;
  page_init = deco_state;
  screen.mount(editor_page);
  EXPECT_EQ(segment_colors(0).str(),
            "0..6 1D4ED8/93C5FD, 6..8 1D4ED8/93C5FD oblique, 8..9 1D4ED8/93C5FD, 9..13 1D4ED8/93C5FD mono, "
            "13..14 1D4ED8/93C5FD, 14..18 7E22CE/D8B4FE");
  deco_plugin = tint_style_plugin;
  page_editor.set_state(deco_state());
  settle(screen);
  EXPECT_EQ(segment_colors(0).str(), "6..8 oblique, 9..13 mono, 14..18 7E22CE/D8B4FE");
}

// ---- Code block colors (editor_highlight.h)

static CodeHighlightStats hl_stats;
static model::PluginRef hl_plugin() { return code_highlight_plugin(&hl_stats); }

// "int x = 1; // one" four times: in a ```cpp block (positions 0 to 19), a code block without a
// language (19 to 38), a ```cobol block (38 to 57) and a paragraph (57 to 76).
static void hl_color_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* code = schema->node_type("code_block");
  const Str text = "int x = 1; // one";
  blocks.push(code->create_with(model::attrs(code, "language", "cpp").get(), model::text_node(schema, text).get()));
  blocks.push(code->create_with(nullptr, model::text_node(schema, text).get()));
  blocks.push(code->create_with(model::attrs(code, "language", "cobol").get(), model::text_node(schema, text).get()));
  blocks.push(deco_paragraph(schema, text));
}

// A ```cpp block of hl_lines lines, "int v0 = 0;" to "int v199 = 199;" for 200, line 149 ending
// with " // */" when hl_closer is set, then a paragraph.
static u32 hl_lines = 200;
static bool hl_closer = false;
static void hl_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* code = schema->node_type("code_block");
  String text;
  for (u32 i = 0; i < hl_lines; ++i) {
    text.appendf("%sint v%u = %u;", i ? "\n" : "", i, i);
    if (hl_closer && i == 149) text.append(" // */");
  }
  blocks.push(code->create_with(model::attrs(code, "language", "cpp").get(), model::text_node(schema, text.str()).get()));
  blocks.push(deco_paragraph(schema, "After"));
}

// The position where line i of the first block starts: 1 for line 0.
static i32 hl_line(u32 i) {
  String text;
  page_editor.state()->doc->child(0)->append_text_content(text);
  usize at = 0;
  for (u32 l = 0; l < i; ++l) at = (usize)find(text.str(), '\n', at) + 1;
  return 1 + (i32)at;
}

// The runs a code block of text in lang should paint: each line highlighted alone from the state
// the line before ends in, through code_runs, and neighbors of one look merged as the view merges
// them.
static void hl_reference(syntax::Lang lang, Str text, Array<text::ColorRun>* out) {
  out->clear();
  Array<syntax::Span> spans;
  Array<text::ColorRun> line_runs;
  syntax::LineState state;
  for (usize from = 0;;) {
    const isize feed = find(text, '\n', from);
    const usize to = feed < 0 ? text.len() : (usize)feed;
    const Str line = sub(text, from, to - from);
    spans.clear();
    state = syntax::highlight_line(lang, state, line, 0, &spans);
    line_runs.clear();
    syntax::code_runs(line, spans.slice(), (u32)from, false, &line_runs);
    for (text::ColorRun r : line_runs) {
      text::ColorRun a = out->len ? out->last() : r, b = r;
      a.from = a.to = b.from = b.to = 0;
      if (out->len && out->last().to == r.from && !memcmp(&a, &b, sizeof a)) out->last().to = r.to;
      else out->push(r);
    }
    if (feed < 0) break;
    from = to + 1;
  }
}

// One run as colors_of prints it: "8..9 1B5687/9ACFFF", then its fields (fields_of).
static void hl_run_text(String* s, const text::ColorRun& r) {
  s->appendf("%u..%u %02X%02X%02X/%02X%02X%02X", r.from, r.to, r.light.r, r.light.g, r.light.b, r.dark.r, r.dark.g, r.dark.b);
  s->append(fields_of(r).str());
}

// "same" when the text of top-level block i paints the runs hl_reference gives for it in lang,
// else the first difference: "run 3 of 801: 8..10 1B5687/9ACFFF, not 8..9 1B5687/9ACFFF".
static String hl_check(u32 i = 0, syntax::Lang lang = syntax::Lang::Cpp) {
  String text, s;
  page_editor.state()->doc->child((i32)i)->append_text_content(text);
  Array<text::ColorRun> want;
  hl_reference(lang, text.str(), &want);
  const ui::Element* el = child_of(row_element(i), 0, true);
  ui::TextRuns* runs = el ? el->text_runs() : nullptr;
  const u32 have = runs ? runs->len : 0;
  for (u32 k = 0; k < max(have, want.len) && !s.len(); ++k) {
    text::ColorRun a = k < have ? runs->data()[k] : text::ColorRun{}, b = k < want.len ? want[k] : text::ColorRun{};
    if (k < have && k < want.len && !memcmp(&a, &b, sizeof a)) continue;
    s.appendf("run %u of %u: ", k + 1, want.len);
    if (k < have) hl_run_text(&s, a);
    else s.append("none");
    s.append(", not ");
    if (k < want.len) hl_run_text(&s, b);
    else s.append("none");
  }
  if (!s.len()) s.append("same");
  return s;
}

// The work since h and e as "1/1/1 lines, 1 block, 1/1 rendered, same": the lines tokenized,
// highlighted and scanned, the blocks highlighted, the rows and blocks rendered, then hl_check.
static String hl_work(const CodeHighlightStats& h, const EditorStats& e) {
  const EditorStats now = page_editor.stats();
  String s;
  s.appendf("%u/%u/%u lines, %u block, %u/%u rendered, ", (u32)(hl_stats.lines_tokenized - h.lines_tokenized),
            (u32)(hl_stats.lines_highlighted - h.lines_highlighted), (u32)(hl_stats.lines_scanned - h.lines_scanned),
            (u32)(hl_stats.blocks_highlighted - h.blocks_highlighted), (u32)(now.rows_rendered - e.rows_rendered),
            (u32)(now.blocks_rendered - e.blocks_rendered));
  s.append(hl_check().str());
  return s;
}

// Dispatches tr, runs the frames and gives the work (hl_work); hl_insert inserts text at at, and
// hl_delete deletes [from, to).
static String hl_apply(ui::testing::Screen& screen, model::Transaction& tr) {
  const CodeHighlightStats h = hl_stats;
  const EditorStats e = page_editor.stats();
  EXPECT(page_editor.dispatch(tr));
  settle(screen);
  return hl_work(h, e);
}
static String hl_insert(ui::testing::Screen& screen, i32 at, Str text) {
  model::Transaction tr = page_editor.state()->tr();
  tr.insert_text(text, at);
  return hl_apply(screen, tr);
}
static String hl_delete(ui::testing::Screen& screen, i32 from, i32 to) {
  model::Transaction tr = page_editor.state()->tr();
  tr.delete_range(from, to);
  return hl_apply(screen, tr);
}

// The code blocks the plugin keeps a cache for.
static u32 hl_caches() {
  u32 n = 0;
  for (void* cache : page_core()->deco_caches) n += cache != nullptr;
  return n;
}

// The header's example: "int x = 1; // one" in a ```cpp block paints 5 runs of the code palette,
// "int" in the type color, "=" and ";" in the punctuation color, "1" in the constant color and
// "// one" slanted in the comment color. Without a language, in one the lexers do not know
// ("cobol") and in a paragraph it paints none, and only the ```cpp block keeps a cache. Setting
// "python" colors the second block as python, turning the first into a paragraph drops its runs
// and its cache, and a state without the plugin drops the rest.
TEST(editor_code_highlight_colors_code_blocks) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  deco_plugin = hl_plugin;
  deco_make = hl_color_blocks;
  page_init = deco_state;
  screen.mount(editor_page);
  EXPECT_EQ(segment_colors(0).str(),
            "0..3 6F42C1/B392F0, 6..7 24292E/E1E4E8, 8..9 005CC5/79B8FF, 9..10 24292E/E1E4E8, 11..17 6A737D/6A737D");
  EXPECT_EQ(hl_check(0).str(), "same");
  EXPECT_EQ(segment_colors(1).str(), "none");
  EXPECT_EQ(segment_colors(2).str(), "none");
  EXPECT_EQ(segment_colors(3).str(), "none");
  EXPECT_EQ(hl_caches(), 1);
  {
    model::Transaction tr = page_editor.state()->tr();
    EXPECT(tr.set_node_attribute(19, "language", model::Value::string("python")));
    EXPECT(page_editor.dispatch(tr));
  }
  settle(screen);
  EXPECT(segment_colors(1).str() != "none");
  EXPECT_EQ(hl_check(1, syntax::Lang::Python).str(), "same");
  EXPECT_EQ(hl_caches(), 2);
  {
    model::Transaction tr = page_editor.state()->tr();
    EXPECT(tr.set_block_type(1, 18, page_editor.state()->schema()->node_type("paragraph")));
    EXPECT(page_editor.dispatch(tr));
  }
  settle(screen);
  EXPECT_EQ(page_editor.state()->doc->child(0)->type->name, "paragraph");
  EXPECT_EQ(segment_colors(0).str(), "none");
  EXPECT_EQ(hl_check(1, syntax::Lang::Python).str(), "same");
  EXPECT_EQ(hl_caches(), 1);
  page_editor.set_state(notes_state());
  settle(screen);
  EXPECT_EQ(hl_caches(), 0);
}

// The header's table, in a ```cpp block of 200 lines "int v0 = 0;" to "int v199 = 199;" (lines from
// 0): each edit redoes the lines from the one it changed while the state they start in changes,
// and the last line when the state it starts in changed; only the block's row renders, and the
// runs are those of the whole text highlighted again. An edit leaving the text as it was does no
// work.
TEST(editor_code_highlight_follows_edits) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  hl_lines = 200;
  hl_closer = false;
  deco_plugin = hl_plugin;
  deco_make = hl_blocks;
  page_init = deco_state;
  hl_stats = {};
  screen.mount(editor_page);
  EXPECT_EQ(hl_stats.lines_tokenized, 199);
  EXPECT_EQ(hl_stats.lines_highlighted, 200);
  EXPECT_EQ(hl_stats.lines_scanned, 200);
  EXPECT_EQ(hl_stats.blocks_highlighted, 1);
  EXPECT_EQ(hl_check().str(), "same");
  EXPECT_EQ(hl_insert(screen, hl_line(99) + 7, "x").str(), "1/1/1 lines, 1 block, 1/1 rendered, same");
  EXPECT_EQ(hl_insert(screen, hl_line(99), "/").str(), "1/1/1 lines, 1 block, 1/1 rendered, same");
  EXPECT_EQ(hl_insert(screen, hl_line(99) + 1, "*").str(), "100/101/101 lines, 1 block, 1/1 rendered, same");
  EXPECT_EQ(hl_delete(screen, hl_line(99), hl_line(99) + 2).str(), "100/101/101 lines, 1 block, 1/1 rendered, same");
  EXPECT_EQ(hl_insert(screen, hl_line(99) + 5, "\n").str(), "2/2/2 lines, 1 block, 1/1 rendered, same");
  EXPECT_EQ(hl_delete(screen, hl_line(100) - 1, hl_line(100)).str(), "1/1/1 lines, 1 block, 1/1 rendered, same");
  EXPECT_EQ(hl_insert(screen, hl_line(199) + 3, "x").str(), "0/1/1 lines, 1 block, 1/1 rendered, same");
  {
    model::Transaction tr = page_editor.state()->tr();
    tr.insert_text("y", hl_line(10));
    tr.delete_range(hl_line(10), hl_line(10) + 1);
    EXPECT_EQ(hl_apply(screen, tr).str(), "0/0/0 lines, 0 block, 1/1 rendered, same");
  }
  // Line 149 ends with "// */": the comment "/*" opens in line 99 ends there.
  hl_closer = true;
  page_editor.set_state(deco_state());
  settle(screen);
  EXPECT_EQ(hl_check().str(), "same");
  EXPECT_EQ(hl_insert(screen, hl_line(99), "/").str(), "1/1/1 lines, 1 block, 1/1 rendered, same");
  EXPECT_EQ(hl_insert(screen, hl_line(99) + 1, "*").str(), "51/51/51 lines, 1 block, 1/1 rendered, same");
  hl_closer = false;
}

// Once warm, typing "cdef" in line 99 of the 200-line block allocates nothing in the view: each
// character asks the hook once and redoes 1 line.
TEST(editor_code_highlight_typing_allocates_nothing) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  hl_lines = 200;
  hl_closer = false;
  deco_plugin = hl_plugin;
  deco_make = hl_blocks;
  page_init = deco_state;
  screen.mount(editor_page);
  ui::Element* box = screen.get_by_role(ui::Role::Textbox, "Editor");
  screen.focus(box);
  move_caret(hl_line(99) + 7);
  settle(screen);
  type_at_caret(screen, box, "ab");  // warm-up
  const EditorStats warm = page_editor.stats();
  const CodeHighlightStats h = hl_stats;
  type_at_caret(screen, box, "cdef");
  const EditorStats typed = page_editor.stats();
  EXPECT(starts_with(sub(doc_text(page_editor.state().get()).str(), (usize)hl_line(99) - 1), "int v99abcdef = 99;"));
  EXPECT_EQ(typed.decoration_calls - warm.decoration_calls, 4);
  EXPECT_EQ(typed.view_allocs - warm.view_allocs, 0);
  EXPECT_EQ(hl_stats.lines_tokenized - h.lines_tokenized, 4);
  EXPECT_EQ(hl_stats.lines_highlighted - h.lines_highlighted, 4);
  EXPECT_EQ(hl_stats.lines_scanned - h.lines_scanned, 4);
  EXPECT_EQ(hl_check().str(), "same");
}

// A code block type that takes every mark ("marked_code"), with the code block's language
// attribute: the code_block plugin's type takes none (marks ""), and the examples below need marks
// inside code.
static const model::AttrSpec kMarkedCodeAttrs[] = {{.name = "language"}};
static const model::NodeSpec kMarkedCode[] = {{.name = "marked_code",
                                               .content = "text*",
                                               .marks = "_",
                                               .group = "block",
                                               .attrs = {kMarkedCodeAttrs, 1},
                                               .code = true,
                                               .whitespace = model::Whitespace::Pre}};

// A ```cpp block of marked_code: `int s = "hello world";` (content offsets 0 to 22) with "int"
// [0, 3) strong and "world" [15, 20) highlighted, then "int t = 2;" (23 to 33).
static void hl_marked_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* code = schema->node_type("marked_code");
  Array<model::NodeRef> parts;
  parts.push(marked(schema, "int", "strong"));
  parts.push(model::text_node(schema, " s = \"hello "));
  parts.push(marked(schema, "world", "highlight"));
  parts.push(model::text_node(schema, "\";\nint t = 2;"));
  blocks.push(textblock(code, model::attrs(code, "language", "cpp").get(), parts));
}
static model::StateRef hl_marked_state() {
  model::PluginSpec spec{.name = "marked_code"};
  spec.schema.nodes = {kMarkedCode, IW_COUNT(kMarkedCode)};
  model::PluginRef plugins[] = {model::blocks_plugin(), model::history_plugin(), model::marks_plugin(),
                                model::plugin_create(spec), hl_plugin()};
  return state_of({plugins, IW_COUNT(plugins)}, hl_marked_blocks);
}

// Marks and code colors compose field by field, the marks first (396#7656592329, section 4):
// strong over "int" draws bold in the type color, and a highlight over "world" in the string
// "hello world" draws in the highlight color (palette slot 1) where the string color would be.
// Typing "x" in "hello", a text node between two marked ones, redoes line 0 alone (1 line, where
// highlighting the block whole would take 2) and the marks keep composing.
TEST(editor_code_highlight_composes_with_marks) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = hl_marked_state;
  screen.mount(editor_page);
  EXPECT_EQ(segment_colors(0).str(),
            "0..3 6F42C1/B392F0 bold, 6..7 24292E/E1E4E8, 8..15 032F62/9ECBFF, 15..20 ink 1, 20..21 032F62/9ECBFF, "
            "21..22 24292E/E1E4E8, 23..26 6F42C1/B392F0, 29..30 24292E/E1E4E8, 31..32 005CC5/79B8FF, 32..33 24292E/E1E4E8");
  const CodeHighlightStats h = hl_stats;
  {
    model::Transaction tr = page_editor.state()->tr();
    tr.insert_text("x", 13);  // "hel|lo": content offset 12
    EXPECT(page_editor.dispatch(tr));
  }
  settle(screen);
  EXPECT_EQ(hl_stats.lines_tokenized - h.lines_tokenized, 1);
  EXPECT_EQ(hl_stats.lines_highlighted - h.lines_highlighted, 1);
  EXPECT_EQ(hl_stats.lines_scanned - h.lines_scanned, 1);
  EXPECT_EQ(hl_stats.blocks_highlighted - h.blocks_highlighted, 1);
  EXPECT_EQ(segment_colors(0).str(),
            "0..3 6F42C1/B392F0 bold, 6..7 24292E/E1E4E8, 8..16 032F62/9ECBFF, 16..21 ink 1, 21..22 032F62/9ECBFF, "
            "22..23 24292E/E1E4E8, 24..27 6F42C1/B392F0, 30..31 24292E/E1E4E8, 32..33 005CC5/79B8FF, 33..34 24292E/E1E4E8");
}

// One code block of one_code's text.
static Str one_code = "a\n";
static void one_code_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* code = schema->node_type("code_block");
  blocks.push(code->create_with(nullptr, model::text_node(schema, one_code).get()));
}
static model::StateRef one_code_state() { return code_state_of(one_code_blocks); }

// "a" and a hard break in a paragraph: "a" at 1 to 2, the break at 2 to 3.
static void broken_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  Array<model::NodeRef> parts;
  parts.push(model::text_node(schema, "a"));
  parts.push(schema->node_type("hard_break")->create());
  blocks.push(textblock(schema->node_type("paragraph"), nullptr, parts));
}
static model::StateRef broken_state() { return code_state_of(broken_blocks); }

// Mounts the editor over page_init's state, focused with the caret at pos.
static void mount_at(ui::testing::Screen& screen, i32 pos) {
  fail_on_errors(screen);
  caret_props = caret_options();
  screen.mount(caret_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  move_caret(pos);
  settle(screen);
}

// mount_at, then End (with mods).
static void end_from(ui::testing::Screen& screen, i32 pos, u8 mods = 0) {
  mount_at(screen, pos);
  screen.key(platform::Key::End, mods);
}

// Where the layout puts a caret after the first character of top-level block 0's text: its
// owner's box, on whole px of the window as marks are.
static f32 first_char_end_x(ui::testing::Screen& screen) {
  ui::Element* owner = row_element(0);
  ui::Element* seg = owner ? child_of(owner, 0, true) : nullptr;
  const text::TextLayout* t = seg ? screen.rt.text_of(seg) : nullptr;
  if (!t) return -1;
  return (f32)whole(screen.box(seg).x0 + text::text_caret_rect(t, {1, false}).x0) - screen.box(owner).x0;
}

// A code block "a\n" ("a" at 1 to 2, its newline at 2 to 3): End from 1 stops at 2, before the
// newline, as it does before a newline inside the text, so X then types "aX\n" and Backspace
// leaves "\n", and Shift+End selects 1 to 2. Selecting the newline alone paints from the caret
// after "a" to the padding box's right edge, (x, 1) to (639, 21) in the 640 px wide block, as the
// first newline of "a\n\nb" does. x is the text's 13 px inset plus the mono face's advance of "a"
// on whole px, so it is the layout's and not a constant: 20 where 13 px mono letters advance 7.15
// px (13 + 7.15 = 20.15), 21 where they advance 7.83 px (20.83). End stops before the newline of
// "\n" too (X gives "X\n"), and before the second newline of "\n\n" from line 1 (X gives "\nX\n").
TEST(editor_code_block_end_stops_before_the_last_newline) {
  page_init = one_code_state;
  one_code = "a\n";
  {
    ui::testing::Screen screen;
    end_from(screen, 1);
    EXPECT_EQ(page_editor.state()->selection.head(), 2);
    send_chars(screen, "X");
    EXPECT_EQ(doc_text(page_editor.state().get()).str(), "aX\n");
  }
  {
    ui::testing::Screen screen;
    end_from(screen, 1);
    screen.key(platform::Key::Backspace);
    settle(screen);
    EXPECT_EQ(doc_text(page_editor.state().get()).str(), "\n");
  }
  {
    ui::testing::Screen screen({.pixels = true});
    end_from(screen, 1, platform::ModShift);
    EXPECT_EQ(page_editor.state()->selection.anchor(), 1);
    EXPECT_EQ(page_editor.state()->selection.head(), 2);
    select_range(2, 3);
    settle(screen);
    const Array<detail::EditorMark>& drawn = row_drawn(0);
    REQUIRE(drawn.len == 1 && drawn[0].kind == detail::EditorMarkKind::partial);
    const detail::EditorMark& m = drawn[0];
    const Rect ob = screen.box(row_element(0));
    EXPECT_EQ(ob.x1 - ob.x0, 640);
    const f32 x = first_char_end_x(screen);
    EXPECTF(x > 13 && m.x0 == x && m.y0 == 1 && m.x1 == 639 && m.y1 == 21, "(%.1f, %.1f) to (%.1f, %.1f), x %.1f", m.x0, m.y0,
            m.x1, m.y1, x);
    EXPECT_EQ(screen.pixel(whole(ob.x0) + 200, whole(ob.y0) + 11), sel_ink);
  }
  one_code = "a\n\nb";
  {
    ui::testing::Screen screen;
    mount_at(screen, 1);
    select_range(2, 3);
    settle(screen);
    const Array<detail::EditorMark>& drawn = row_drawn(0);
    REQUIRE(drawn.len == 1 && drawn[0].kind == detail::EditorMarkKind::partial);
    const detail::EditorMark& m = drawn[0];
    const f32 x = first_char_end_x(screen);
    EXPECTF(x > 13 && m.x0 == x && m.y0 == 1 && m.x1 == 639 && m.y1 == 21, "(%.1f, %.1f) to (%.1f, %.1f), x %.1f", m.x0, m.y0,
            m.x1, m.y1, x);
  }
  one_code = "\n";
  {
    ui::testing::Screen screen;
    end_from(screen, 1);
    send_chars(screen, "X");
    EXPECT_EQ(doc_text(page_editor.state().get()).str(), "X\n");
  }
  one_code = "\n\n";
  {
    ui::testing::Screen screen;
    end_from(screen, 2);
    send_chars(screen, "X");
    EXPECT_EQ(doc_text(page_editor.state().get()).str(), "\nX\n");
  }
  one_code = "a\n";
}

// A paragraph that ends with a hard break renders it as a newline at the end of its text: End from
// 1 stops at 2, before the break, so X types p("aX", hard_break) and not p("a", hard_break, "X").
TEST(editor_end_stops_before_a_last_hard_break) {
  page_init = broken_state;
  ui::testing::Screen screen;
  end_from(screen, 1);
  EXPECT_EQ(page_editor.state()->selection.head(), 2);
  send_chars(screen, "X");
  const model::Node* p = page_editor.state()->doc->child(0);
  REQUIRE_EQ(p->child_count(), 2);
  EXPECT(p->child(0)->text() == Str("aX"));
  EXPECT(p->child(1)->type->name == "hard_break");
}

// A node of type `name` holding a, then b when given.
static model::NodeRef node_of(const model::Schema* schema, Str name, const model::Node* a, const model::Node* b = nullptr) {
  const model::Node* kids[] = {a, b};
  return schema->node_type(name)->create_checked(nullptr, model::Fragment::from_array({kids, b ? 2u : 1u}));
}

static model::NodeRef code_of(const model::Schema* schema, Str text) {
  return schema->node_type("code_block")->create_with(nullptr, model::text_node(schema, text).get());
}

// The notes plugins, code blocks and the containers that hold them: lists, quotes and tables.
static model::StateRef nested_state_of(void (*make)(const model::Schema*, Array<model::NodeRef>&)) {
  model::PluginRef plugins[] = {model::blocks_plugin(),
                                model::history_plugin(),
                                model::marks_plugin(),
                                model::mention_plugin(),
                                model::markdown_shortcuts_plugin(),
                                model::code_block_plugin(),
                                model::lists_plugin(),
                                model::blockquote_plugin(),
                                model::tables_plugin()};
  return state_of({plugins, IW_COUNT(plugins)}, make);
}

// "Before" (1 to 7), code blocks in a quote ("int q = 1;" at 10 to 20, the quote 8 to 22), in a
// list item after its "p" ("int l = 2;" at 28 to 38, the list 22 to 41) and in a table cell
// ("int c = 3;" at 45 to 55, the table 41 to 59), then "After" (60 to 65).
static void nested_code_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "Before").get()));
  blocks.push(node_of(schema, "blockquote", code_of(schema, "int q = 1;").get()));
  const model::NodeRef p = paragraph->create_with(nullptr, model::text_node(schema, "p").get());
  const model::NodeRef item = node_of(schema, "list_item", p.get(), code_of(schema, "int l = 2;").get());
  blocks.push(node_of(schema, "bullet_list", item.get()));
  const model::NodeRef cell = node_of(schema, "table_cell", code_of(schema, "int c = 3;").get());
  blocks.push(node_of(schema, "table", node_of(schema, "table_row", cell.get()).get()));
  blocks.push(paragraph->create_with(nullptr, model::text_node(schema, "After").get()));
}
static model::StateRef nested_code_state() { return nested_state_of(nested_code_blocks); }

// The mounted code blocks that drew a full mark; the last one found goes to *last.
static u32 full_code_slots(u32* last = nullptr) {
  const detail::EditorCore* c = page_core();
  u32 n = 0;
  for (u32 s = 0; s < c->slots.len; ++s) {
    const detail::EditorBlockSlot& b = c->slots[s];
    if (!b.live || !b.shown.node.get() || !b.shown.node->type->code) continue;
    for (const detail::EditorMark& m : b.drawn) {
      if (m.kind != detail::EditorMarkKind::full) continue;
      ++n;
      if (last) *last = s;
      break;
    }
  }
  return n;
}

// A range covering a quote, a list or a table whole paints one overlay under the container's
// content, and a code block in it paints bg-code over that overlay. So each of those code blocks
// gets a full mark of its own: its padding shows the selection's color and its border stays, for
// a range from "Before" to "After" and again for Ctrl+A.
TEST(editor_code_block_in_a_covered_container_shows_the_selection) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = nested_code_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  const Str texts[] = {"int q = 1;", "int l = 2;", "int c = 3;"};
  for (u32 round = 0; round < 2; ++round) {
    if (round == 0) select_range(1, 65);
    else screen.key(platform::Key::A, kMod);
    settle(screen);
    EXPECT(round == 0 || page_editor.state()->selection.is_all());
    EXPECTF(full_code_slots() == 3, "round %u", round);
    for (u32 i = 0; i < 3; ++i) {
      const ui::Element* text = screen.query_by_text(texts[i]);
      REQUIRE(text && text->parent);
      const Rect b = screen.box(text->parent);
      const i32 x0 = whole(b.x0), x1 = whole(b.x1), ym = (whole(b.y0) + whole(b.y1)) / 2;
      EXPECTF(screen.pixel(x0 + 1, ym) == sel_ink, "round %u, code block %u: the left padding", round, i);
      EXPECTF(screen.pixel(x1 - 2, ym) == sel_ink, "round %u, code block %u: the right padding", round, i);
      EXPECTF(screen.pixel(x0, ym) == border_ink, "round %u, code block %u: the left border", round, i);
      EXPECTF(screen.pixel(x1 - 1, ym) == border_ink, "round %u, code block %u: the right border", round, i);
    }
  }
}

// A list of 2,000 items "Item 1" to "Item 2000"; item 1,000 holds a code block "int k = 0;" after
// its paragraph, and with code_every each item does.
static bool code_every = false;
static void coded_list_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  Array<model::NodeRef> items;
  Array<const model::Node*> nodes;
  String text;
  for (u32 i = 1; i <= 2000; ++i) {
    text.clear();
    text.appendf("Item %u", i);
    const model::NodeRef p = paragraph->create_with(nullptr, model::text_node(schema, text.str()).get());
    const model::NodeRef code = code_every || i == 1000 ? code_of(schema, "int k = 0;") : model::NodeRef();
    nodes.push(items.push(node_of(schema, "list_item", p.get(), code.get())).get());
  }
  blocks.push(schema->node_type("bullet_list")->create_checked(nullptr, model::Fragment::from_array(nodes.slice())));
}
static model::StateRef coded_list_state() { return nested_state_of(coded_list_blocks); }

// Ctrl+A from a caret at the first item's text: the walk's steps it took.
static u64 select_all_steps(ui::testing::Screen& screen) {
  move_caret(item_text(page_editor.state().get(), 0));
  settle(screen);
  const u64 steps = page_editor.stats().opaque_steps;
  screen.key(platform::Key::A, kMod);
  settle(screen);
  EXPECT(page_editor.state()->selection.is_all());
  return page_editor.stats().opaque_steps - steps;
}

// The walk to the code blocks under a covered container steps only through the blocks holding
// some (EditorStats::opaque_steps). Ctrl+A over a list of 2,000 paragraphs takes 0 steps. With a
// code block in item 1,000 it takes 2 (the item, then the block, 2 deep in the list) and marks
// that block; with the block turned into a paragraph, 0 and no mark; turned back, 2 again; with
// the block deleted, 0. Once warm, a Ctrl+A allocates nothing in the view.
TEST(editor_code_block_walk_steps_only_toward_code_blocks) {
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = long_list_state;
    screen.mount(editor_page);
    screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
    EXPECT_EQ(select_all_steps(screen), 0);
  }
  ui::testing::Screen screen;
  fail_on_errors(screen);
  code_every = false;
  page_init = coded_list_state;
  screen.mount(editor_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  const detail::EditorCore* c = page_core();
  const u32 item = slot_of(c->slots[slot_of(c->keys[0])].shown.keys[999]);
  REQUIRE(item != detail::kEditorNoSlot);
  const u32 code = slot_of(c->slots[item].shown.keys[1]);
  u32 marked = detail::kEditorNoSlot;
  EXPECT_EQ(select_all_steps(screen), 2);
  EXPECT_EQ(full_code_slots(&marked), 1);
  EXPECT_EQ(marked, code);
  const u64 allocs = page_editor.stats().view_allocs;
  EXPECT_EQ(select_all_steps(screen), 2);
  EXPECT_EQ(page_editor.stats().view_allocs - allocs, 0);

  // Item 1,000's block: after its paragraph, which opens 1 after the item.
  const auto block_at = [] {
    const model::Node* list = page_editor.state()->doc->child(0);
    return 1 + list->content().offset_at(999) + 1 + list->child(999)->child(0)->node_size();
  };
  const auto retype = [&](Str type) {
    const i32 at = block_at();
    model::Transaction tr = page_editor.state()->tr();
    EXPECT(tr.set_block_type(at + 1, at + 11, page_editor.state()->schema()->node_type(type)));
    EXPECT(page_editor.dispatch(tr));
    settle(screen);
  };
  retype("paragraph");
  EXPECT_EQ(select_all_steps(screen), 0);
  EXPECT_EQ(full_code_slots(), 0);
  retype("code_block");
  EXPECT_EQ(select_all_steps(screen), 2);
  EXPECT_EQ(full_code_slots(), 1);
  {
    const i32 at = block_at();
    model::Transaction tr = page_editor.state()->tr();
    EXPECT(tr.delete_(at, at + 12));
    EXPECT(page_editor.dispatch(tr));
    settle(screen);
  }
  EXPECT_EQ(page_editor.state()->doc->child(0)->child(999)->child_count(), 1);
  EXPECT_EQ(select_all_steps(screen), 0);
  EXPECT_EQ(full_code_slots(), 0);
}

// A quote holding the code blocks "alpha" (2 to 7) and "beta" (9 to 13), the quote 0 to 15.
static void quoted_code_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  blocks.push(node_of(schema, "blockquote", code_of(schema, "alpha").get(), code_of(schema, "beta").get()));
}
static model::StateRef quoted_code_state() { return nested_state_of(quoted_code_blocks); }

// A code block that unmounts leaves its container's list of code blocks (editor_free_slot). In a
// quote holding "alpha" then "beta", the list starts at beta, the last one linked. With beta
// deleted, the list starts at alpha, and selecting all marks alpha alone: its left padding, 1 px
// inside its border, shows the selection's color.
TEST(editor_code_block_unmount_unlinks_from_its_container) {
  ui::testing::Screen screen({.pixels = true});
  fail_on_errors(screen);
  page_init = quoted_code_state;
  caret_props = caret_options();
  screen.mount(caret_page);
  screen.focus(screen.get_by_role(ui::Role::Textbox, "Editor"));
  const detail::EditorCore* c = page_core();
  const u32 quote = slot_of(c->keys[0]);
  REQUIRE(quote != detail::kEditorNoSlot);
  const u32 alpha = slot_of(c->slots[quote].shown.keys[0]), beta = slot_of(c->slots[quote].shown.keys[1]);
  EXPECT_EQ(c->slots[quote].opaque_first, beta);
  {
    model::Transaction tr = page_editor.state()->tr();
    EXPECT(tr.delete_(8, 14));
    EXPECT(page_editor.dispatch(tr));
  }
  settle(screen);
  EXPECT_EQ(page_editor.state()->doc->child(0)->child_count(), 1);
  {
    model::Transaction tr = page_editor.state()->tr();
    tr.set_selection(model::all_selection(page_editor.state()->doc.get()));
    EXPECT(page_editor.dispatch(tr));
  }
  settle(screen);
  EXPECT_EQ(c->slots[quote].opaque_first, alpha);
  u32 marked = detail::kEditorNoSlot;
  EXPECT_EQ(full_code_slots(&marked), 1);
  EXPECT_EQ(marked, alpha);
  const ui::Element* text = screen.query_by_text("alpha");
  REQUIRE(text && text->parent);
  const Rect b = screen.box(text->parent);
  EXPECT_EQ(screen.pixel(whole(b.x0) + 1, (whole(b.y0) + whole(b.y1)) / 2), sel_ink);
}

// In a list whose 2,000 items each hold a code block, a range from the end of item 10's code to
// the start of item 12's text covers item 11 alone whole. The walk takes 1 step (item 11's block,
// 1 deep in the item) and marks that block alone: the 1,999 other code blocks mounted around it
// take no step.
TEST(editor_code_block_walk_skips_code_blocks_elsewhere) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  code_every = true;
  page_init = coded_list_state;
  screen.mount(editor_page);
  code_every = false;
  const detail::EditorCore* c = page_core();
  const model::Node* list = page_editor.state()->doc->child(0);
  const i32 code_end = 1 + list->content().offset_at(9) + list->child(9)->node_size() - 2;
  const u64 steps = page_editor.stats().opaque_steps;
  select_range(code_end, item_text(page_editor.state().get(), 11));
  settle(screen);
  EXPECT_EQ(page_editor.stats().opaque_steps - steps, 1);
  u32 marked = detail::kEditorNoSlot;
  EXPECT_EQ(full_code_slots(&marked), 1);
  const u32 item = slot_of(c->slots[slot_of(c->keys[0])].shown.keys[10]);
  REQUIRE(item != detail::kEditorNoSlot);
  EXPECT_EQ(marked, slot_of(c->slots[item].shown.keys[1]));
}

// ---- The lines a move reads

// One code block of code_count lines "line 0001" to "line <n>", 10 bytes each with its newline:
// line k opens at 10 * k - 9, so "li|ne 0010" is 93.
static u32 code_count = 20;
static void code_lines_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  String text;
  for (u32 k = 1; k <= code_count; ++k) text.appendf(k > 1 ? "\nline %04u" : "line %04u", k);
  blocks.push(code_of(schema, text.str()));
}
static model::StateRef code_lines_state() { return code_state_of(code_lines_blocks); }

// The partial marks top-level block i drew.
static u32 partial_marks(u32 i, const detail::EditorMark** out, u32 cap) {
  u32 n = 0;
  for (const detail::EditorMark& m : row_drawn(i))
    if (m.kind == detail::EditorMarkKind::partial && n < cap) out[n++] = &m;
  return n;
}

// In a code block of 20, 200 or 2,000 lines, from "li|ne 0010" (93): Down reads lines 10 and 11
// and goes to "li|ne 0011" (103), Up reads them again back to 93, Home line 10 alone to 91, End
// to 100 before its newline, and Shift+Right over that newline reads lines 10 and 11 for the
// range's rect (EditorStats::line_scans 2, 2, 1, 1 and 2, where reading the whole block read 20,
// 200 or 2,000 each time). A press on line 10 (pos_at_point) reads 1 line. A range from 93 to 2
// into line n - 5 reads its 2 end lines and paints 3 rects: line 10 from 93's x to the right edge,
// lines 11 to n - 6 edge to edge in one, line n - 5 from the left edge to the same x. Rows and
// marks rendered do not change with n, and once warm the moves allocate nothing in the view.
TEST(editor_code_block_moves_read_their_lines) {
  struct Step {
    platform::Key key;
    u8 mods;
    i32 head;
    u64 scans;
  };
  const Step steps[] = {{platform::Key::Down, 0, 103, 2},
                        {platform::Key::Up, 0, 93, 2},
                        {platform::Key::Home, 0, 91, 1},
                        {platform::Key::End, 0, 100, 1},
                        {platform::Key::Right, platform::ModShift, 101, 2}};
  const u32 counts[] = {20, 200, 2000};
  u64 rows[3][IW_COUNT(steps)], marks[3][IW_COUNT(steps)];
  for (u32 r = 0; r < IW_COUNT(counts); ++r) {
    const u32 n = counts[r];
    code_count = n;
    page_init = code_lines_state;
    ui::testing::Screen screen;
    mount_at(screen, 93);
    for (u32 round = 0; round < 2; ++round) {
      move_caret(93);
      settle(screen);
      for (u32 i = 0; i < IW_COUNT(steps); ++i) {
        const EditorStats was = page_editor.stats();
        screen.key(steps[i].key, steps[i].mods);
        settle(screen);
        const EditorStats now = page_editor.stats();
        const i32 head = page_editor.state()->selection.head();
        const u64 read = now.line_scans - was.line_scans;
        EXPECTF(head == steps[i].head, "%u lines, step %u: head %d", n, i, head);
        EXPECTF(read == steps[i].scans, "%u lines, step %u: %llu lines read", n, i, (unsigned long long)read);
        if (!round) continue;
        EXPECTF(now.view_allocs == was.view_allocs, "%u lines, step %u: %llu allocations", n, i,
                (unsigned long long)(now.view_allocs - was.view_allocs));
        rows[r][i] = now.rows_rendered - was.rows_rendered;
        marks[r][i] = now.mark_renders - was.mark_renders;
      }
    }
    const Rect at = page_editor.coords_at_pos(93);
    u64 scans = page_editor.stats().line_scans;
    EXPECT_EQ(page_editor.pos_at_point({at.x0, (at.y0 + at.y1) * 0.5f}), 93);
    EXPECTF(page_editor.stats().line_scans - scans == 1, "%u lines: %llu lines read for a press", n,
            (unsigned long long)(page_editor.stats().line_scans - scans));

    const i32 last = 10 * (i32)(n - 5) - 9 + 2;
    scans = page_editor.stats().line_scans;
    select_range(93, last);
    settle(screen);
    EXPECTF(page_editor.stats().line_scans - scans == 2, "%u lines: %llu lines read for the range", n,
            (unsigned long long)(page_editor.stats().line_scans - scans));
    const detail::EditorMark* m[4];
    REQUIRE_EQ(partial_marks(0, m, 4), 3);
    const f32 top = 1, x1 = 639;  // the padding box's (inside the 1 px border)
    EXPECTF(m[0]->y0 == top + 9 * 20 && m[0]->y1 == top + 10 * 20 && m[0]->x0 > 13 && m[0]->x1 == x1,
            "%u lines, line 10: (%.1f, %.1f) to (%.1f, %.1f)", n, m[0]->x0, m[0]->y0, m[0]->x1, m[0]->y1);
    EXPECTF(m[1]->x0 == 1 && m[1]->y0 == m[0]->y1 && m[1]->x1 == x1 && m[1]->y1 == top + (f32)(n - 6) * 20,
            "%u lines, the lines between: (%.1f, %.1f) to (%.1f, %.1f)", n, m[1]->x0, m[1]->y0, m[1]->x1, m[1]->y1);
    EXPECTF(m[2]->x0 == 1 && m[2]->y0 == m[1]->y1 && m[2]->x1 == m[0]->x0 && m[2]->y1 == m[2]->y0 + 20,
            "%u lines, line %u: (%.1f, %.1f) to (%.1f, %.1f)", n, n - 5, m[2]->x0, m[2]->y0, m[2]->x1, m[2]->y1);
  }
  for (u32 r = 1; r < IW_COUNT(counts); ++r)
    for (u32 i = 0; i < IW_COUNT(steps); ++i)
      EXPECTF(rows[r][i] == rows[0][i] && marks[r][i] == marks[0][i], "%u lines, step %u: %llu rows, %llu marks", counts[r], i,
              (unsigned long long)rows[r][i], (unsigned long long)marks[r][i]);
  code_count = 20;
}

// One paragraph of 800 words "w0001" to "w0800", more than 50 lines in the view.
static void wrapped_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  String text;
  for (u32 k = 1; k <= 800; ++k) text.appendf(k > 1 ? " w%04u" : "w%04u", k);
  blocks.push(schema->node_type("paragraph")->create_with(nullptr, model::text_node(schema, text.str()).get()));
}
static model::StateRef wrapped_state() { return document_state(wrapped_blocks); }

// The same in a paragraph that wraps, from 2 into line 10: End goes to the line's end at its wrap,
// the start of line 11, and the caret shows there on line 10 (1 line read); Home from there goes
// back to line 10's start (1); Down goes into line 11 and Up back (2 each). A range from 2 into
// line 10 to 2 into line 40 reads its 2 end lines and paints 3 rects: line 10 to the right edge,
// lines 11 to 39 edge to edge in one, line 40 from the left edge (on whole px of the window, so
// within half a px of the layout's).
TEST(editor_wrapped_paragraph_moves_read_their_lines) {
  ui::testing::Screen screen;
  page_init = wrapped_state;
  mount_at(screen, 1);
  ui::Element* owner = head_owner();
  ui::Element* text = owner ? child_of(owner, 0, true) : nullptr;
  const text::TextLayout* t = text ? screen.rt.text_of(text) : nullptr;
  REQUIRE(t && t->lines.len > 50);
  const auto line_start = [&](u32 line) { return 1 + (i32)text::text_line_start(t, line - 1).index; };
  const auto line_top = [&](u32 line) { return text->rect.y0 + t->lines[line - 1].top; };
  const auto close_to = [](f32 a, f32 b) { return fabsf(a - b) <= 0.5f; };
  const i32 at = line_start(10) + 2;
  move_caret(at);
  settle(screen);
  const Rect line10 = page_editor.caret_box();
  const auto read = [&](platform::Key key, u64 want, const char* name) {
    const u64 scans = page_editor.stats().line_scans;
    screen.key(key);
    settle(screen);
    const u64 n = page_editor.stats().line_scans - scans;
    EXPECTF(n == want, "%s: %llu of %u lines read", name, (unsigned long long)n, t->lines.len);
  };
  read(platform::Key::End, 1, "End");
  EXPECT_EQ(page_editor.state()->selection.head(), line_start(11));
  EXPECT_EQ(page_editor.caret_box().y0, line10.y0);
  read(platform::Key::Home, 1, "Home");
  EXPECT_EQ(page_editor.state()->selection.head(), line_start(10));
  move_caret(at);
  settle(screen);
  read(platform::Key::Down, 2, "Down");
  const i32 down = page_editor.state()->selection.head();
  EXPECTF(down > line_start(11) && down < line_start(12), "Down: head %d", down);
  EXPECT(close_to(page_editor.caret_box().y0, line10.y0 + (line_top(11) - line_top(10))));
  read(platform::Key::Up, 2, "Up");
  EXPECT_EQ(page_editor.state()->selection.head(), at);

  const u64 scans = page_editor.stats().line_scans;
  select_range(at, line_start(40) + 2);
  settle(screen);
  EXPECTF(page_editor.stats().line_scans - scans == 2, "the range: %llu lines read",
          (unsigned long long)(page_editor.stats().line_scans - scans));
  const detail::EditorMark* m[4];
  REQUIRE_EQ(partial_marks(0, m, 4), 3);
  const f32 w = screen.box(owner).x1 - screen.box(owner).x0;
  EXPECTF(close_to(m[0]->y0, line_top(10)) && close_to(m[0]->y1, line_top(11)) && m[0]->x0 > 1 && close_to(m[0]->x1, w),
          "line 10: (%.1f, %.1f) to (%.1f, %.1f)", m[0]->x0, m[0]->y0, m[0]->x1, m[0]->y1);
  EXPECTF(close_to(m[1]->x0, 0) && m[1]->y0 == m[0]->y1 && close_to(m[1]->x1, w) && close_to(m[1]->y1, line_top(40)),
          "lines 11 to 39: (%.1f, %.1f) to (%.1f, %.1f)", m[1]->x0, m[1]->y0, m[1]->x1, m[1]->y1);
  EXPECTF(close_to(m[2]->x0, 0) && m[2]->y0 == m[1]->y1 && m[2]->x1 > 1 && close_to(m[2]->y1, line_top(41)),
          "line 40: (%.1f, %.1f) to (%.1f, %.1f)", m[2]->x0, m[2]->y0, m[2]->x1, m[2]->y1);
}

// ---- Scrolling (#396: an outline beside the view reads where the blocks are)

static u32 scrolls;  // on_scroll calls
static ui::Node* scroll_page() {
  page_editor = use_editor(page_init);
  return editor_view(page_editor, {.classes = "h-[480px] w-[640px]", .on_scroll = [] { ++scrolls; }});
}
static ui::Node* editor_only_page() {
  page_editor = use_editor(page_init);
  return ui::div("");
}
static V2 middle(Rect r) { return {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f}; }

// The heap allocations of scroll_to_block(5000) right after mounting 10,002 paragraphs in page.
static u64 scroll_to_block_allocs(ui::Node* (*page)()) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = large_state;
  screen.mount(page);
  const u64 heap = heap_alloc_count();
  page_editor.scroll_to_block(5000);
  const u64 allocs = heap_alloc_count() - heap;
  screen.act();
  EXPECT_EQ(page_editor.scroll_offset(), page_editor.block_top(5000));
  return allocs;
}

// 10,002 paragraphs (the #396 example's 10,000 blocks and 2): scroll_to_block(5000) puts "Paragraph
// 5001" where "Paragraph 1" was and the offset is block_top(5000) after the frame; on_scroll tells
// the jump and the correction after measuring, one a frame. The same call again moves nothing and
// tells nothing. The reads allocate nothing.
TEST(editor_view_scrolls_to_a_block) {
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = large_state;
    scrolls = 0;
    screen.mount(scroll_page);
    const u32 n = editor_misuse_count();
    EXPECT_EQ(page_editor.scroll_offset(), 0.0);
    EXPECT_EQ(page_editor.block_top(0), 0.0);
    EXPECT_EQ(page_editor.block_top(1), 24.5);  // a measured paragraph
    EXPECT_EQ(scrolls, 0u);                     // mounting scrolls nothing
    const f32 first_y = screen.box(screen.get_by_text("Paragraph 1")).y0;

    const u64 heap = heap_alloc_count();
    f64 sum = 0;
    for (u32 i = 0; i <= 10002; i += 7) sum += page_editor.block_top(i) + page_editor.scroll_offset() + page_editor.scroll_max();
    EXPECT_EQ(heap_alloc_count() - heap, 0);
    EXPECT(sum > 0);

    // From the estimates at once: 32 px for each block not measured yet. The frame measures the 10
    // rows above block 5,000 (24.5 px each) and the list aligns the block again: 75 px less, a
    // second on_scroll in the next frame.
    page_editor.scroll_to_block(5000);
    const f64 estimated = page_editor.scroll_offset();
    EXPECT_EQ(estimated, page_editor.block_top(5000));
    screen.act();
    EXPECT_EQ(page_editor.scroll_offset(), page_editor.block_top(5000));
    EXPECTF(estimated - page_editor.scroll_offset() == 75.0, "%.1f from the estimates, %.1f measured", estimated,
            page_editor.scroll_offset());
    EXPECT_NEAR(screen.box(screen.get_by_text("Paragraph 5001")).y0, first_y, 0.5);
    EXPECT_EQ(scrolls, 2u);
    page_editor.scroll_to_block(5000);
    screen.act();
    EXPECT_EQ(scrolls, 2u);
    EXPECT_EQ(editor_misuse_count(), n);
  }
  const u64 with = scroll_to_block_allocs(scroll_page), without = scroll_to_block_allocs(editor_page);
  if (test::verbose())
    log_info("scroll_to_block(5000) in 10,002 blocks: %llu heap allocations with on_scroll, %llu without",
             (unsigned long long)with, (unsigned long long)without);
}

// A block near the end cannot come to the top: the view stops at scroll_max() with the end at its
// bottom. The 10th block from the end of 24.5 px paragraphs shows 235 px down the 480 px view
// (480 - 10 x 24.5).
TEST(editor_view_scroll_to_block_stops_at_the_end) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = large_state;
  scrolls = 0;
  screen.mount(scroll_page);
  page_editor.scroll_to_block(9992);
  screen.act();
  EXPECT_EQ(page_editor.scroll_offset(), page_editor.scroll_max());
  EXPECT_EQ(page_editor.block_top(10002) - page_editor.scroll_offset(), 480.0);
  EXPECT_EQ(page_editor.block_top(9992) - page_editor.scroll_offset(), 235.0);
  // Back to block 0: the content's top, one on_scroll (the rows there are measured).
  const u32 was = scrolls;
  page_editor.scroll_to_block(0);
  screen.act();
  EXPECT_EQ(page_editor.scroll_offset(), 0.0);
  EXPECT_EQ(scrolls - was, 1u);
}

// Wheel notches, three in each frame: on_scroll at most once a frame, none in idle frames after.
TEST(editor_view_on_scroll_once_a_frame) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = large_state;
  scrolls = 0;
  screen.mount(scroll_page);
  const V2 at = middle(screen.box(screen.get_by_role(ui::Role::Textbox, "Editor")));
  u32 frames = 0, most = 0;
  for (u32 i = 0; i < 100 && (i < 8 || screen.rt.pending()); ++i) {
    for (u32 k = 0; i < 8 && k < 3; ++k) screen.rt.input({.kind = platform::EventKind::Wheel, .pos = at, .wheel = {0, -1}});
    const u32 was = scrolls;
    screen.rt.frame(screen.canvas);
    most = max(most, scrolls - was);
    ++frames;
  }
  EXPECT(page_editor.scroll_offset() > 0);
  EXPECTF(scrolls >= 1 && most == 1, "%u calls in %u frames, %u in one", scrolls, frames, most);
  const u32 settled = scrolls;
  for (u32 i = 0; i < 10; ++i) screen.rt.frame(screen.canvas);
  EXPECT_EQ(scrolls, settled);
}

// An editor no view shows yet answers from the estimates (32 px a block) and scrolls nothing,
// without a misuse; a handle without an editor is a misuse that answers 0.
TEST(editor_view_scroll_reads_without_a_view) {
  const u32 misuses = editor_misuse_count();
  {
    ui::testing::Screen screen;
    fail_on_errors(screen);
    page_init = large_state;
    screen.mount(editor_only_page);
    EXPECT_EQ(page_editor.block_top(5), 160.0);
    EXPECT_EQ(page_editor.scroll_offset(), 0.0);
    EXPECT_EQ(page_editor.scroll_max(), 0.0);
    page_editor.scroll_to_block(5);
    screen.act();
    EXPECT_EQ(page_editor.scroll_offset(), 0.0);
    EXPECT_EQ(editor_misuse_count(), misuses);
  }
  u32 n = editor_misuse_count();
  const EditorHandle dead;
  EXPECT_EQ(dead.scroll_offset(), 0.0);
  EXPECTF(misused(n, "scroll_offset on a handle without an editor"), "%s", editor_last_misuse().ptr);
  EXPECT_EQ(dead.scroll_max(), 0.0);
  EXPECTF(misused(n, "scroll_max on a handle without an editor"), "%s", editor_last_misuse().ptr);
  EXPECT_EQ(dead.block_top(0), 0.0);
  EXPECTF(misused(n, "block_top on a handle without an editor"), "%s", editor_last_misuse().ptr);
  dead.scroll_to_block(0);
  EXPECTF(misused(n, "scroll_to_block on a handle without an editor"), "%s", editor_last_misuse().ptr);
}

// Block indexes past the document: block_top answers the end, scroll_to_block does nothing.
TEST(editor_view_reports_bad_block_indexes) {
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = mixed_state;  // 3 blocks
  scrolls = 0;
  screen.mount(scroll_page);
  u32 n = editor_misuse_count();
  const f64 end = page_editor.block_top(3);
  EXPECT(end > page_editor.block_top(2));
  EXPECT_EQ(editor_misuse_count(), n);
  EXPECT_EQ(page_editor.block_top(4), end);
  EXPECTF(misused(n, "block_top got block 4 of 3"), "%s", editor_last_misuse().ptr);
  page_editor.scroll_to_block(3);
  EXPECTF(misused(n, "scroll_to_block got block 3 of 3"), "%s", editor_last_misuse().ptr);
  screen.act();
  EXPECT_EQ(page_editor.scroll_offset(), 0.0);
  EXPECT_EQ(scrolls, 0u);
}

// ---- Pictures (IW_EDITOR_SHOTS=<folder> writes light.png and dark.png there, and the caret, a
// range, a selected chip, an empty document's placeholder, the caret in a code block, a range
// from it and a ```cpp block in its colors as caret-, range-, chip-, placeholder-, code-,
// code-range- and code-colors-light.png and -dark.png)

static void shot_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* paragraph = schema->node_type("paragraph");
  const model::NodeType* heading = schema->node_type("heading");
  Array<model::NodeRef> parts;
  parts.push(model::text_node(schema, "Launch notes"));
  blocks.push(textblock(heading, model::attrs(heading, "level", 2).get(), parts));
  parts.clear();
  parts.push(model::text_node(schema, "Ask "));
  parts.push(mention(schema, "u1", "Dana"));
  parts.push(model::text_node(schema, " about the "));
  parts.push(marked(schema, "launch plan", "strong"));
  parts.push(model::text_node(schema, " before "));
  parts.push(marked(schema, "Friday", "em"));
  parts.push(model::text_node(schema, "."));
  blocks.push(textblock(paragraph, nullptr, parts));
  parts.clear();
  parts.push(model::text_node(schema, "Run "));
  parts.push(marked(schema, "build.bat release", "code"));
  parts.push(model::text_node(schema, ", then mark "));
  parts.push(marked(schema, "open questions", "highlight"));
  parts.push(model::text_node(schema, " and "));
  parts.push(marked(schema, "owners", "underline"));
  parts.push(model::text_node(schema, "."));
  blocks.push(textblock(paragraph, nullptr, parts));
  parts.clear();
  parts.push(marked(schema, "Old deadline", "strike"));
  parts.push(model::text_node(schema, " moved. H"));
  parts.push(marked(schema, "2", "subscript"));
  parts.push(model::text_node(schema, "O and x"));
  parts.push(marked(schema, "2", "superscript"));
  parts.push(model::text_node(schema, " keep their colors in both themes."));
  blocks.push(textblock(paragraph, nullptr, parts));
}
static model::StateRef shot_state() { return document_state(shot_blocks); }

static ui::Node* shot_page() {
  const EditorHandle ed = use_editor(shot_state);
  return ui::div("h-full w-full bg-background p-6 text-foreground", editor_view(ed, {.classes = "h-full w-full"}));
}

TEST(editor_view_link_ink_uses_primary_text_contrast) {
  auto link_state = []() -> model::StateRef {
    model::PluginRef plugins[] = {model::blocks_plugin(), model::marks_plugin(), model::links_plugin()};
    return state_of({plugins, IW_COUNT(plugins)}, [](const model::Schema* schema, Array<model::NodeRef>& blocks) {
      const model::NodeType* paragraph = schema->node_type("paragraph");
      const model::MarkType* link = schema->mark_type("link");
      const model::MarkRef m = link->create(model::attrs(link, "href", "https://example.com").get());
      const model::Mark* marks[] = {m.get()};
      const model::MarkSetRef set = model::mark_set_from({marks, IW_COUNT(marks)});
      Array<model::NodeRef> parts;
      parts.push(model::text_node(schema, "Read "));
      parts.push(model::text_node(schema, "docs", set.get()));
      blocks.push(textblock(paragraph, nullptr, parts));
    });
  };
  ui::testing::Screen screen;
  fail_on_errors(screen);
  page_init = link_state;
  screen.mount(editor_page);
  const ui::Element* row = screen.query_by_text("Read docs");
  REQUIRE(row != nullptr);
  ui::TextRuns* runs = row->text_runs();
  REQUIRE(runs != nullptr && runs->len == 1u);
  EXPECT_EQ(runs->data()[0].from, 5u);
  EXPECT_EQ(runs->data()[0].to, 9u);
  EXPECT_EQ(runs->data()[0].light, rgb(0x2563EB));
  EXPECT_EQ(runs->data()[0].dark, rgb(0x3B82F6));
  EXPECTF(ui::style_test::contrast_ratio(runs->data()[0].light, rgb(0xFAFAFA)) >= 4.5,
          "light link ink contrast %.2f < 4.5", ui::style_test::contrast_ratio(runs->data()[0].light, rgb(0xFAFAFA)));
  EXPECTF(ui::style_test::contrast_ratio(runs->data()[0].dark, rgb(0x09090B)) >= 4.5,
          "dark link ink contrast %.2f < 4.5", ui::style_test::contrast_ratio(runs->data()[0].dark, rgb(0x09090B)));

  // Switching to Paper & Leaf updates the dynamic palette to that theme's primary-text row.
  const ui::ThemeRow* leaf = ui::theme_find("paper-leaf");
  REQUIRE(leaf != nullptr);
  screen.rt.theme.set_row(*leaf);
  screen.act();
  row = screen.query_by_text("Read docs");
  REQUIRE(row != nullptr);
  runs = row->text_runs();
  REQUIRE(runs != nullptr && runs->len == 1u);
  EXPECT_EQ(runs->data()[0].light, rgb(0x176557));
  EXPECTF(ui::style_test::contrast_ratio(runs->data()[0].light, rgb(ui::theme_palette(leaf->light)[0])) >= 4.5,
          "paper-leaf light link ink contrast %.2f < 4.5",
          ui::style_test::contrast_ratio(runs->data()[0].light, rgb(ui::theme_palette(leaf->light)[0])));
  EXPECTF(ui::style_test::contrast_ratio(runs->data()[0].dark, rgb(ui::theme_palette(leaf->dark)[0])) >= 4.5,
          "paper-leaf dark link ink contrast %.2f < 4.5",
          ui::style_test::contrast_ratio(runs->data()[0].dark, rgb(ui::theme_palette(leaf->dark)[0])));
}

// "Ask @Dana about it" and "Second", the caret without a blink so the picture holds it.
static ui::Node* marks_shot_page() {
  page_editor = use_editor(ask_second_state);
  return ui::div("h-full w-full bg-background p-6 text-foreground",
                editor_view(page_editor, {.classes = "h-full w-full", .caret_blink_ms = -1}));
}

// An empty document: its placeholder, and the caret before it.
static ui::Node* placeholder_shot_page() {
  page_editor = use_editor(notes_state);
  const EditorViewProps props = {.classes = "h-full w-full", .caret_blink_ms = -1, .placeholder = {.text = "Start writing"}};
  return ui::div("h-full w-full bg-background p-6 text-foreground", editor_view(page_editor, props));
}

// "Before", the code block "int x = 1; // one", an empty code block and "After" (code_blocks).
static ui::Node* code_shot_page() {
  page_editor = use_editor(code_state);
  return ui::div("h-full w-full bg-background p-6 text-foreground",
                editor_view(page_editor, {.classes = "h-full w-full", .caret_blink_ms = -1}));
}

// A paragraph, then a ```cpp block of 7 lines that code_highlight_plugin colors.
static void colors_shot_blocks(const model::Schema* schema, Array<model::NodeRef>& blocks) {
  const model::NodeType* code = schema->node_type("code_block");
  blocks.push(deco_paragraph(schema, "A code block in the colors of its language:"));
  const Str text = "// Sums the squares up to n.\n"
                   "int sum_squares(int n) {\n"
                   "  const char* label = \"squares\"; /* shown */\n"
                   "  int total = 0;\n"
                   "  for (int i = 1; i <= n; ++i) total += i * i;\n"
                   "  return total;\n"
                   "}";
  blocks.push(code->create_with(model::attrs(code, "language", "cpp").get(), model::text_node(schema, text).get()));
}
static model::StateRef colors_shot_state() {
  model::PluginRef plugins[] = {model::blocks_plugin(),
                                model::history_plugin(),
                                model::marks_plugin(),
                                model::mention_plugin(),
                                model::markdown_shortcuts_plugin(),
                                model::code_block_plugin(),
                                code_highlight_plugin()};
  return state_of({plugins, IW_COUNT(plugins)}, colors_shot_blocks);
}
static ui::Node* colors_shot_page() {
  page_editor = use_editor(colors_shot_state);
  return ui::div("h-full w-full bg-background p-6 text-foreground",
                editor_view(page_editor, {.classes = "h-full w-full", .caret_blink_ms = -1}));
}

// The position of needle in the code block of colors_shot_blocks.
static i32 colors_shot_at(Str needle) {
  const model::Node* doc = page_editor.state()->doc.get();
  String text;
  doc->child(1)->append_text_content(text);
  return doc->child(0)->node_size() + 1 + (i32)find(text.str(), needle);
}

TEST(editor_view_capture_light_and_dark) {
  const char* dir = getenv("IW_EDITOR_SHOTS");
  if (!dir || !*dir) return;
  const ui::ThemeMode modes[] = {ui::ThemeMode::Light, ui::ThemeMode::Dark};
  for (ui::ThemeMode mode : modes) {
    ui::capture::Options o;
    o.width = 640;
    o.height = 240;
    o.mode = mode;
    const Str name = mode == ui::ThemeMode::Light ? Str("light") : Str("dark");
    String file, err;
    file.appendf("%s/%.*s.png", dir, (int)name.len(), name.ptr);
    const int rc = ui::capture::capture_and_save("editor", name, file.str(), o, err, ui::capture::write_png,
                                                 [](ui::testing::Screen& s) { s.mount(shot_page); });
    EXPECTF(rc == 0, "%s: %s", file.c_str(), err.c_str());
  }
  // With the focus: the caret after "about", a range from "ab|out" to "Sec|ond", the chip as a node
  // selection; an empty document's placeholder with the caret before it; the caret at "int |x" in
  // the code block, and a range from there to "Af|ter" over the empty code block; a range over
  // the string "squares" in a ```cpp block in its colors.
  struct Pose {
    Str name;
    ui::Node* (*page)();
    void (*select)();
    u32 height = 160;
  };
  const Pose poses[] = {{"caret", marks_shot_page, [] { move_caret(12); }},
                        {"range", marks_shot_page, [] { select_range(9, 20); }},
                        {"chip", marks_shot_page, [] { select_node(5); }},
                        {"placeholder", placeholder_shot_page, [] {}},
                        {"code", code_shot_page, [] { move_caret(13); }},
                        {"code-range", code_shot_page, [] { select_range(13, 32); }},
                        {"code-colors", colors_shot_page,
                         [] {
                           const i32 at = colors_shot_at("\"squares\"");
                           select_range(at, at + 9);
                         },
                         260}};
  for (const Pose& pose : poses)
    for (ui::ThemeMode mode : modes) {
      ui::capture::Options o;
      o.width = 640;
      o.height = pose.height;
      o.mode = mode;
      String file, err;
      file.appendf("%s/%.*s-%s.png", dir, (int)pose.name.len(), pose.name.ptr, mode == ui::ThemeMode::Light ? "light" : "dark");
      const int rc = ui::capture::capture_and_save("editor", pose.name, file.str(), o, err, ui::capture::write_png,
                                                   [&pose](ui::testing::Screen& s) {
                                                     s.mount(pose.page);
                                                     s.focus(s.get_by_role(ui::Role::Textbox, "Editor"));
                                                     pose.select();
                                                     s.act();
                                                   });
      EXPECTF(rc == 0, "%s: %s", file.c_str(), err.c_str());
    }
}

}  // namespace iw::editor::test_editor_view
