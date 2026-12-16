// model: seeded property tests over the real plugin schema. Every step must keep the document
// valid, invert exactly, map positions consistently and survive JSON; every command and key must
// leave a valid selection (never inside an atom or a grapheme cluster); undo and redo must round
// trip whole editing sessions.
#include "model_plugins.h"
#include "model_corpus.h"

namespace iw::test_model {

using namespace iw::test;

// A position at or before pos that is not inside a UTF-8 sequence (slices are taken at characters).
static i32 char_boundary(const Node* doc, i32 pos) {
  while (pos > 0 && inside_char(resolve(doc, pos))) pos--;
  return pos;
}

// One random edit through the Transform helpers (any of them may refuse and add no step).
static void random_transform_edit(Transform& tr, Rng& r) {
  const Schema* s = tr.doc->type->schema;
  i32 size = tr.doc->content_size();
  // Positions given to the model are on character boundaries (untrusted steps are checked on apply).
  i32 a = char_boundary(tr.doc.get(), (i32)r.below((u32)size + 1));
  i32 b = char_boundary(tr.doc.get(), min(size, a + (i32)r.below(12)));
  ResolvedPos ra = resolve(tr.doc.get(), a);
  switch (r.below(14)) {
    case 0: tr.delete_(a, b); break;
    case 1: {
      NodeRef t = text_node(s, random_text(r));
      i32 at = a;
      if (ra.parent()->inline_content() && ra.parent()->type->valid_content(Fragment::from_node(t.get()))) tr.insert(at, t.get());
      else tr.replace_with(a, b, t.get());
      break;
    }
    case 2: {
      i32 c = char_boundary(tr.doc.get(), (i32)r.below((u32)size + 1));
      i32 d = char_boundary(tr.doc.get(), min(size, c + (i32)r.below(20)));
      tr.replace(a, b, node_slice(tr.doc.get(), c, max(c, d)));
      break;
    }
    case 3: {
      const MarkType* t = s->marks[r.below((u32)s->marks.len)];
      if (t->name == "unknown_mark") break;
      MarkRef m = t->instance ? MarkRef(t->instance) : t->create(attrs(t, "href", "https://x.org").get());
      tr.add_mark(a, b, m.get());
      break;
    }
    case 4: tr.remove_mark(a, b, s->marks[r.below((u32)s->marks.len)]); break;
    case 5: {
      const char* names[] = {"paragraph", "heading", "code_block", "toggle_summary"};
      const NodeType* t = s->node_type(cstr(names[r.below(4)]));
      tr.set_block_type(a, b, t);
      break;
    }
    case 6: {
      const char* names[] = {"blockquote", "bullet_list", "ordered_list", "task_list", "callout"};
      NodeRange range;
      Array<Wrapper> wrappers;
      ResolvedPos rb = resolve(tr.doc.get(), b);
      if (block_range(ra, rb, &range) && find_wrapping(range, s->node_type(cstr(names[r.below(5)])), nullptr, wrappers))
        tr.wrap(range, wrappers.slice());
      break;
    }
    case 7: {
      NodeRange range;
      i32 target;
      ResolvedPos rb = resolve(tr.doc.get(), b);
      if (block_range(ra, rb, &range) && lift_target(range, &target)) tr.lift(range, target);
      break;
    }
    case 8: {
      i32 depth = 1 + (i32)r.below(2);
      if (can_split(tr.doc.get(), a, depth)) tr.split(a, depth);
      break;
    }
    case 9: {
      i32 j;
      if (join_point(tr.doc.get(), a, r.chance(50) ? -1 : 1, &j)) tr.join(j);
      break;
    }
    case 10: {
      // An attribute change on the nearest ancestor that has one.
      for (i32 d = ra.depth; d > 0; d--) {
        const Node* n = ra.node(d);
        if (n->type->name == "heading") {
          tr.set_node_attribute(ra.before(d), "level", Value((i32)(1 + r.below(6))));
          break;
        }
        if (n->type->name == "task_item") {
          tr.set_node_attribute(ra.before(d), "checked", Value(r.chance(50)));
          break;
        }
      }
      break;
    }
    case 11: tr.delete_range(a, b); break;
    case 12: {
      i32 c = char_boundary(tr.doc.get(), (i32)r.below((u32)size + 1));
      i32 d = char_boundary(tr.doc.get(), min(size, c + (i32)r.below(30)));
      tr.replace_range(a, b, node_slice(tr.doc.get(), c, max(c, d)));
      break;
    }
    default: {
      NodeRef hr = s->node_type("horizontal_rule")->create();
      tr.replace_range_with(a, b, hr.get());
      break;
    }
  }
}

// The golden corpus of the step property: for the first 120 rounds, every step's JSON, inverse,
// document and map, and each round's whole mapping, recorded before the steps and transforms were
// rewritten (#176).
// corpus Steps: 120 seeds, 420 steps
static const char kStepsCorpus[] =
    "9b bc 307 9c8 6 53459 eb016 ae4 b420c 36c 3a 61 3f2d1 6e6a ffb4 184 cf9a4c e ae75 6b e43 1 bc521 c 2"
    "f4aac e8b7 2e2 4 9b46 986e03 6e13e 6cf0 c132 3800c 986 3ab6 f6f bd04 43 70e 24 4514 5ff3 430 40bb fc"
    "7 ec67da33f db60 3 f8ab38 0827 05 79d3e7 c8c 02ab bf 1132 048 9d 30 91a22 13 9 a6123661 5d99e db1 47"
    "2 1da ef 7c46 1c741 c23 6c fe 53d55 df0 2 612 b dba1 8a c06b0 c05019 29 a25 a59d3 6fb aa 6d10ad b473"
    " 5f8c8 f0 7a3503 e4435 e5e4 0634f4a c b44 e1be 32e f14287 04947 af41 245 8bb6 13af 8a6263d 80eb 39 9"
    "69 b4c 30 f c5890 d 7 d540 85ff eaa ed8";
static const u64 kStepsCorpusTotal = 0x2b8b056e2cf76446ull;
static const u32 kStepsCorpusRounds = 120;

TEST(model_prop_steps_invert_map_and_serialize) {
  real_schema();
  MODEL_LEAK_CHECK();
  const Schema* s = real_schema();
  Rng r{2024};
  u32 steps = 0, failures = 0;
  u32 rounds = IW_DEBUG ? 120 : 2500;
  Corpus corpus("Steps", kStepsCorpus, kStepsCorpusTotal, __FILE__, __LINE__);
  String data;
  auto failure = [&](const char* what, const Step& step, const Node* before) {
    if (failures++ < 5) {
      String st, d = before->to_string();
      step.append_string(st);
      ::iw::test::fail(__FILE__, __LINE__, "%s\n    step %s\n    doc  %s", what, st.c_str(), d.c_str());
    }
  };
  for (u32 round = 0; round < rounds; round++) {
    bool record = round < kStepsCorpusRounds;
    if (record) corpus.begin_seed();
    NodeRef start = random_doc_for(s, r);
    Transform tr(start.get());
    for (u32 k = 0, n = 1 + r.below(8); k < n; k++) random_transform_edit(tr, r);
    for (u32 i = 0; i < tr.steps.len; i++) {
      const Node* before = tr.docs[i].get();
      const Node* after = i + 1 < tr.docs.len ? tr.docs[i + 1].get() : tr.doc.get();
      const Step& step = tr.steps[i];
      steps++;
      if (record) {
        data.clear();
        corpus_step(data, step, before, after);
        corpus.add(data.str(), [&](String& out) {
          String ds = before->to_string();
          out.appendf("doc  %s\n    step ", ds.c_str());
          step.append_string(out);
        });
      }
      if (after->check()) failure("invalid document after a step", step, before);
      StepResult inv = step.invert(before).apply(after);
      if (!inv.ok() || !inv.doc->eq(before)) {
        String is;
        step.invert(before).append_string(is);
        if (failures < 5) printf("    inverse %s: %s\n", is.c_str(), inv.failed ? inv.failed : "differs");
        failure("inverted step does not restore the document", step, before);
      }
      // Positions outside the changed ranges map there and back exactly; all map monotonically.
      StepMap map = step.get_map(), back = step.invert(before).get_map();
      i32 prev = -1;
      for (i32 pos = 0; pos <= before->content_size(); pos++) {
        i32 m = map.map(pos, 1);
        if (m < prev || m > after->content_size()) failure("mapping is not monotonic or leaves the document", step, before);
        prev = m;
        bool outside = true;
        map.for_each([&](i32 old_start, i32 old_end, i32, i32) { outside = outside && (pos < old_start || pos > old_end); });
        if (outside && back.map(m, 1) != pos) failure("mapping does not round trip", step, before);
      }
      // JSON round trip of the step.
      String js;
      json::Writer w{&js};
      step_to_json(w, step);
      Arena arena{};
      json::Value v;
      Step parsed;
      if (json::parse(js.str(), arena, &v)) parsed = step_from_json(s, v);
      arena_destroy(arena);
      StepResult again = parsed ? parsed.apply(before) : StepResult{};
      if (!again.ok() || !again.doc || !again.doc->eq(after)) failure("step JSON round trip differs", step, before);
    }
    // The whole mapping is the composition of the step maps.
    for (i32 pos = 0; pos <= start->content_size(); pos += 1 + (i32)r.below(3)) {
      i32 seq = pos;
      for (u32 i = 0; i < tr.steps.len; i++) seq = tr.steps[i].get_map().map(seq, 1);
      if (seq != tr.mapping.map(pos, 1)) {
        failures++;
        break;
      }
    }
    // Document JSON round trip.
    String dj = node_json(tr.doc.get());
    NodeRef back = node_from_json_text(s, dj.str());
    if (!back || !back->eq(tr.doc.get())) failures++;
    if (record) {
      data.clear();
      corpus_map(data, tr.mapping, start->content_size());
      corpus.add(data.str(), [&](String& out) {
        String ds = start->to_string();
        out.appendf("the mapping of all %u steps from %s", tr.steps.len, ds.c_str());
      });
      corpus.end_seed();
    }
  }
  corpus.finish();
  EXPECTF(failures == 0, "%u failures in %u steps", failures, steps);
  EXPECTF(steps > rounds, "only %u steps in %u rounds", steps, rounds);
  bench("property: %u random steps over the real schema checked", steps);
}

TEST(model_prop_caret_walks_stay_on_valid_stops) {
  real_schema();
  MODEL_LEAK_CHECK();
  const Schema* s = real_schema();
  Rng r{99};
  u32 moves = 0, failures = 0;
  for (u32 round = 0; round < (IW_DEBUG ? 80u : 1000u); round++) {
    NodeRef d = random_doc_for(s, r);
    for (u32 pass = 0; pass < 4; pass++) {
      i32 dir = pass % 2 ? -1 : 1;
      StepUnit unit = pass < 2 ? StepUnit::Char : StepUnit::Word;
      Selection sel = dir > 0 ? selection_at_start(d.get()) : selection_at_end(d.get());
      i32 limit = d->content_size() * 2 + 8;
      for (i32 i = 0;; i++) {
        if (const char* bad = selection_problem(sel, d.get())) {
          if (failures++ < 5) {
            String ds = d->to_string(), ss;
            sel.append_string(ss);
            ::iw::test::fail(__FILE__, __LINE__, "%s\n    sel %s\n    doc %s", bad, ss.c_str(), ds.c_str());
          }
          break;
        }
        WordStyle style = r.chance(50) ? WordStyle::Start : WordStyle::End;
        Selection next = move_horizontally(sel, dir, unit, false, style);
        if (!next) break;
        if (i > limit) {
          if (failures++ < 5) {
            String ds = d->to_string(), ss, ns;
            sel.append_string(ss);
            next.append_string(ns);
            ::iw::test::fail(__FILE__, __LINE__, "caret walk does not terminate (dir %d unit %d style %d)\n    sel %s -> %s\n    doc %s", dir, (int)unit,
                             (int)style, ss.c_str(), ns.c_str(), ds.c_str());
          }
          break;
        }
        // Extending from the same point covers the same range.
        Selection ext = move_horizontally(sel, dir, unit, true, style);
        if (ext && sel.is_text() && sel.empty() && ext.head() != next.head() && next.is_text() && failures++ < 5) {
          String ds = d->to_string(), ss;
          sel.append_string(ss);
          ::iw::test::fail(__FILE__, __LINE__, "extending moves elsewhere (%d vs %d, dir %d unit %d)\n    sel %s\n    doc %s", ext.head(), next.head(), dir, (int)unit, ss.c_str(), ds.c_str());
        }
        sel = next;
        moves++;
      }
    }
  }
  // A document without any caret stop (empty table rows) keeps its AllSelection: nothing moves.
  NodeRef row1 = s->node_type("table_row")->create(), row2 = s->node_type("table_row")->create();
  const Node* rows[] = {row1.get(), row2.get()};
  Fragment rows_content = Fragment::from_array({rows, 2});
  NodeRef table = s->node_type("table")->create(nullptr, &rows_content);
  NodeRef bare = s->top_node_type->create_with(nullptr, table.get());
  Selection all = selection_at_start(bare.get());
  EXPECT(all.is_all());
  EXPECT(!move_horizontally(all, 1) && !move_horizontally(all, -1) && !move_horizontally(all, 1, StepUnit::Word));
  EXPECTF(failures == 0, "%u failures in %u caret moves", failures, moves);
  bench("property: %u caret moves checked", moves);
}

// Every table is rectangular: changes repair the tables they touch (fix_tables), undo included.
static const char* table_shape_problem(const Node* doc) {
  const char* bad = nullptr;
  doc->descendants([&](const Node* n, i32, const Node*, i32) {
    if (bad) return false;
    if (table_role(n) == TableRole::Table) {
      TableMapRef m = table_map(n);
      if (m->problems.len || !m->width) bad = "a table is not rectangular";
    }
    return !n->is_textblock();
  });
  return bad;
}

static void session_select(TestView& view, const Selection& sel) {
  Transaction tr = view.state->tr();
  tr.set_selection(sel);
  view.dispatch(&view, tr);
}

// A random rectangle of cells of the table the selection is in, as a cell selection.
static Selection random_cell_selection(const EditorState& state, Rng& r) {
  ResolvedPos cell;
  if (!selection_cell(state, &cell)) return Selection();
  TableMapRef map = table_map(cell.node(-1));
  if (!map->cells.len) return Selection();
  i32 start = cell.start(-1);
  const TableCell& a = map->cells[r.below(map->cells.len)];
  const TableCell& b = map->cells[r.below(map->cells.len)];
  const Node* doc = state.doc.get();
  return cell_selection(resolve(doc, start + a.pos), resolve(doc, start + b.pos));
}

struct SessionKey {
  Key key;
  u8 mods;
};

// What the random editing sessions use: the schema, every command a plugin names (tables, lists,
// code, toggles, links, quotes...), the keys they press and the view's dispatch for commands.
struct SessionKit {
  const Schema* s;
  Slice<const Command> named;
  Slice<const SessionKey> keys;
  DispatchFn* to_view = nullptr;
};

static void session_named_commands(const Configuration& config, Array<Command>& out) {
  for (const PluginRef& p : config.plugins)
    for (const NamedCommand& c : p->commands) out.push(c.command);
}

// The kinds of session_action, for messages.
static const char* const kSessionKinds[] = {"a key",        "typing",  "a selection",           "a mark", "a named command",
                                            "a table edit", "a paste", "a mention or an image", "files"};

// A session's first state: a random document. Random tables are rarely rectangular; the tables
// plugin repairs any table a change touches (undo included), so sessions start from repaired ones.
// The repair stays out of the history.
static StateRef session_start(const Schema* s, Slice<const PluginRef> plugins, Rng& r) {
  NodeRef start = random_doc_for(s, r);
  StateRef st0 = state_create({.schema = s, .doc = start.get(), .plugins = plugins});
  Transaction fix;
  if (st0 && fix_tables(*st0, nullptr, &fix)) {
    fix.set_meta(&kMetaAddToHistory, 0);
    st0 = st0->apply(fix);
  }
  return st0;
}

static const Str kSessionTyped[] = {"a", " ",          "# ",      "> ",  "**b**", "- ", "1. ", "...",
                                    "x", "\U0001F44D", "e\u0301", "`c`", "@a",    "#t", "|||", "[ ] "};

// One random action of an editing session: a key, typed text, a selection, a mark, a named command,
// a table edit, a paste, a mention or an image, or files. Returns its kind (kSessionKinds).
static u32 session_action(TestView& view, Rng& r, const SessionKit& kit) {
  const Schema* s = kit.s;
  DispatchFn* to_view = kit.to_view;
  u32 what = r.below(17);
  const Node* d = view.state->doc.get();
  if (what < 5) {
    const SessionKey& k = kit.keys[r.below((u32)kit.keys.len)];
    dispatch_key_down(view, KeyEvent{k.key, k.mods});
    return 0;
  }
  if (what < 8) {
    Str t = kSessionTyped[r.below(IW_COUNT(kSessionTyped))];
    for (usize i = 0; i < t.len();) {
      u32 cp;
      u32 len = utf8_decode(t.ptr + i, t.len() - i, &cp);
      Str ch = sub(t, i, len);
      i += len;
      const Selection& sel = view.state->selection;
      if (!sel.from_pos().parent()->inline_content()) break;
      if (!dispatch_text_input(view, sel.from(), sel.to(), ch)) {
        Transaction tr = view.state->tr();
        tr.insert_text(ch);
        view.dispatch(&view, tr);
      }
    }
    return 1;
  }
  if (what == 8) {
    // A random caret or range somewhere, sometimes a second cursor, sometimes cells.
    Selection a = selection_near(snap_caret(resolve(d, (i32)r.below((u32)d->content_size() + 1))));
    if (r.chance(30)) {
      Selection b = selection_near(snap_caret(resolve(d, (i32)r.below((u32)d->content_size() + 1))));
      Selection two[] = {a, b};
      a = multi_selection({two, 2});
    }
    session_select(view, a);
    if (r.chance(40)) {
      Selection cells = random_cell_selection(*view.state, r);
      if (cells) session_select(view, cells);
    }
    return 2;
  }
  if (what == 9) {
    const MarkType* t = s->mark_type(r.chance(50) ? Str("strong") : Str("em"));
    run_command(toggle_mark(t), *view.state, to_view, &view);
    return 3;
  }
  if (what < 12) {
    run_command(kit.named[r.below((u32)kit.named.len)], *view.state, to_view, &view);
    return 4;
  }
  if (what == 12) {
    // Table edits that take arguments, on cells or the caret's cell.
    if (r.chance(50)) {
      Selection cells = random_cell_selection(*view.state, r);
      if (cells) session_select(view, cells);
    }
    u32 op = r.below(4);
    if (op == 0) {
      // One draw per statement: the order arguments are evaluated in differs between ABIs.
      i32 rows = 1 + (i32)r.below(3);
      i32 cols = 1 + (i32)r.below(3);
      bool header = r.chance(50);
      run_command(insert_table(rows, cols, header), *view.state, to_view, &view);
    } else if (op == 1) {
      set_cell_attr(*view.state, to_view, "background", r.chance(50) ? Value::string("red") : Value());
    } else {
      ResolvedPos cell;
      if (selection_cell(*view.state, &cell)) {
        i32 widths[] = {(i32)r.below(3) * 50, (i32)r.below(3) * 50, 80};
        Transaction tr = view.state->tr();
        set_column_widths(tr, cell.start(-1), {widths, 3});
        view.dispatch(&view, tr);
      }
    }
    return 5;
  }
  if (what < 15) {
    // Pasting a piece of the document (as copying makes it): cells into tables, else over the selection.
    i32 size = d->content_size();
    i32 a = char_boundary(d, (i32)r.below((u32)size + 1));
    i32 b = char_boundary(d, min(size, a + (i32)r.below(40)));
    DocSlice slice = node_slice(d, a, max(a, b));
    Selection cells = r.chance(40) ? random_cell_selection(*view.state, r) : Selection();
    if (cells) slice = cells.content();
    if (cells && r.chance(30)) {
      DocSlice from_text;
      String text = table_text(slice);
      if (table_from_text(text.str(), view.state->selection.from_pos(), &from_text)) slice = move(from_text);
    }
    Transaction tr;
    if (!table_paste(*view.state, slice, &tr)) {
      tr = view.state->tr();
      tr.replace_selection(slice);
      tr.set_meta_ptr(&kMetaUiEvent, "paste");
    }
    view.dispatch(&view, tr);
    return 6;
  }
  if (what == 15) {
    // The open mention suggestion chosen, else an image URL pasted.
    if (!choose_mention(*view.state, to_view, "@", "ada", "Ada")) {
      Transaction tr;
      if (image_on_paste(*view.state, "https://x.org/a.png", nullptr, &tr)) view.dispatch(&view, tr);
    }
    return 7;
  }
  // Files pasted over the selection or dropped somewhere.
  FileInfo files[] = {{"a.png", "image/png", 10, "u1"}, {"b.pdf", "application/pdf", 20, "u2"}};
  Transaction tr;
  i32 pos = r.chance(50) ? -1 : (i32)r.below((u32)d->content_size() + 1);
  if (insert_files(*view.state, {files, 1 + r.below(2)}, pos, "drop", &tr)) view.dispatch(&view, tr);
  return 8;
}

TEST(model_prop_editing_sessions_undo_and_redo) {
  real_schema();
  MODEL_LEAK_CHECK();
  const Schema* s = real_schema();
  Array<PluginRef> plugins;
  real_plugins(plugins, false);
  plugins.push(history_plugin({.depth = 10000}));
  ConfigRef config = configuration_create(plugins.slice(), s);
  REQUIRE(config);
  Array<Command> named;
  session_named_commands(*config, named);
  using platform::ModCtrl;
  using platform::ModShift;
  const SessionKey keys[] = {
      {Key::Backspace, 0},
      {Key::Delete, 0},
      {Key::Enter, 0},
      {Key::Backspace, ModCtrl},
      {Key::Delete, ModCtrl},
      {Key::Left, 0},
      {Key::Right, 0},
      {Key::Up, 0},
      {Key::Down, 0},
      {Key::Left, ModShift},
      {Key::Right, ModCtrl | ModShift},
      {Key::Home, 0},
      {Key::End, ModShift},
      {Key::Enter, ModShift},
      {Key::Tab, 0},
      {Key::A, ModCtrl},
      {Key::Escape, 0},
      {Key::Tab, ModShift},
      {Key::Up, ModShift},
      {Key::Down, ModShift},
      {Key::Right, ModShift},
      {Key::Enter, ModCtrl},
      {Key::RightBracket, ModCtrl},
      {Key::LeftBracket, ModCtrl},
  };
  SessionKit kit{s, named.slice(), {keys, IW_COUNT(keys)}};
  Rng r{31337};
  u32 actions = 0, failures = 0, sessions = IW_DEBUG ? 40 : 1000;
  u32 counts[IW_COUNT(kSessionKinds)] = {};
  for (u32 session = 0; session < sessions; session++) {
    StateRef st0 = session_start(s, plugins.slice(), r);
    REQUIRE(st0);
    NodeRef start = st0->doc;
    TestView view(st0);
    view.now = 1000;
    ViewLike* vp = &view;
    DispatchFn to_view = [vp](Transaction& tr) { vp->dispatch(vp, tr); };
    kit.to_view = &to_view;
    for (u32 step = 0, n = 5 + r.below(30); step < n; step++) {
      view.now += r.chance(30) ? 100 : 2000;  // some changes group into one event
      u32 kind = session_action(view, r, kit);
      counts[kind]++;
      actions++;
      const char* bad = view.state->doc->check();
      if (!bad) bad = selection_problem(view.state->selection, view.state->doc.get());
      if (!bad) bad = table_shape_problem(view.state->doc.get());
      if (bad && failures++ < 5) {
        String ds = view.state->doc->to_string(), ss;
        view.state->selection.append_string(ss);
        ::iw::test::fail(__FILE__, __LINE__, "%s (after %s)\n    sel %s\n    doc %s", bad, kSessionKinds[kind], ss.c_str(),
                         ds.c_str());
      }
    }
    // Undo everything: back to the start. Redo as many events (the session may have undone some
    // itself through the history's named commands): back to the end.
    NodeRef final_doc = view.state->doc;
    u32 undone = 0;
    for (u32 guard = 0; undo_depth(*view.state) && guard < 1000; guard++) {
      if (!undo()(*view.state, &to_view)) break;
      undone++;
      const char* bad = selection_problem(view.state->selection, view.state->doc.get());
      if (!bad) bad = table_shape_problem(view.state->doc.get());
      if (bad && failures++ < 5) ::iw::test::fail(__FILE__, __LINE__, "after undo: %s", bad);
    }
    if (!view.state->doc->eq(start.get()) && failures++ < 5) {
      String a = view.state->doc->to_string(), b = start->to_string();
      ::iw::test::fail(__FILE__, __LINE__, "undo all did not restore the document\n    got  %s\n    want %s", a.c_str(), b.c_str());
    }
    for (u32 i = 0; i < undone; i++)
      if (!redo()(*view.state, &to_view)) break;
    if (!view.state->doc->eq(final_doc.get()) && failures++ < 5) {
      String a = view.state->doc->to_string(), b = final_doc->to_string();
      ::iw::test::fail(__FILE__, __LINE__, "redo all did not restore the document\n    got  %s\n    want %s", a.c_str(), b.c_str());
    }
  }
  EXPECTF(failures == 0, "%u failures in %u actions", failures, actions);
  bench("property: %u editing actions in %u sessions (keys %u, typing %u, selections %u, marks %u, named commands %u, table edits %u, "
        "pastes %u, mentions and images %u, files %u), undo/redo round trips checked",
        actions, sessions, counts[0], counts[1], counts[2], counts[3], counts[4], counts[5], counts[6], counts[7], counts[8]);
}

// ------------------------------------------------------------------------------------------
// The history's golden corpus

// Editing sessions like the ones above with undo, redo and changes from elsewhere (kept out of the
// history) between the actions, then everything undone and redone; after each, the state and the
// undo and redo depths. A quarter of the sessions keep only 4 events, and run long enough that
// their history passes 24 events and drops its oldest ones at least once (a test hook counts the
// drops). Recorded before the history was rewritten (#176).
// corpus History: 40 seeds, 3646 steps
static const char kHistoryCorpus[] =
    "33373e8e8 2888f7777ff6ff 882b444444447ccc44c44c 444646666e3f718e000066333334bb5dd660606669eeedcc7111"
    "31f33086ff3549252555bfee659c33c0888c50933511011232232345ffffffc1fe8289fff98cebb3eeeee945df3336010b00"
    "00c188dd111dddd1ead0012cc3f9717990338355444446f1ffff66df888ee45222033346646df112d444488ddd969ff3f9ff"
    "ff4444222aacdaaaaaa91111adca23f7af4e80d7538e3d3e3d3e8357d08e4fa7f32acda9 bbb3dc1cc99b9bbbba888777226"
    "66627771646177726 ddfcc8c34ee6660e11eee0900e99933ea1fe96cfc69ef1ae3 86007772d499998b49be101e101eb9 e"
    "1eecc3e6855260ff220aadddadaa4aa05000013333aa33d06060b55290777777922244974bbbbb6f8d88323060632adadd77"
    "44474b00098886606655eeaaa55228447777776550c22f8880bb668888685866766222677777760d333dd3d66aaac7c73ee5"
    "43777eee5aa4333aa33811188fdfdddf8a0e14041e0a8fd 00550fffff2f7677f2f0f2f76 ffffff434 99e565aaa55ca99a"
    "2abc42908caa7ac804cb54645bc408ca7 ff88933e3399e9880777958184444444899900665550eece861771299bbbb4611c"
    "ccc22e9d5aa4337225877c7cc7ee77eeefe00cca0288fdd99922aaaa4b34bb186955566a753399999949be444c333c01b757"
    "7a72bb7b990adddd556666629888444b1cccc111111c88869aa91617aaaa7777aa333aaaa33a15aaa544aeeeeee331117b3d"
    "ccaeeeaaeecd3e41b0c8b8c0b14e3dcea eeeeed999999ddddd99999998889ded98 d22222222222222c33399f99eee11828"
    "1e 144b999965cc44404009ff977777777794a0d0a497 633fef38833ee299aaa9955522eef111a1cccaaa333333f99999ff"
    "6eecec66c66f2622d28e777799f111f33fe2e4664eee4444ba3ff3edffff4faaaf344299999b3009777ffffbeeeee88bbe66"
    "6333333cdcddc2344bb2eeffedaaa60978244f0774004055554bffbbbb222b2b78ecc84c26bfa7d01544cf494fc44510d7af"
    "b62c48c 7000013dc9212bbb1111111b5ee77eadcba616abcdae7 77477866b11949aa6a94ece49a6 aaaaaaabbba333aba3"
    "ab 447712999922272222929226626666555577b05a1bb55550085baaaa8fffac000111155249421133299999581ff365003"
    "999552ccc18727b556633777ede98a74776a0aa8811118666666aae76666666cd8822e499cceee755fff66ecc0cc904062ae"
    "6baaabbbb55fb112222ee0d776f3b222bbb8008888f3333355ffab9aa204003330048f84003 467466b67bb93aa323070323"
    "a bbb4e9eeec4d66f666f048b50f0b840f64e141e46f048b0f 03333ee33e3003e09034faaa4777430e303e0347 6555555d"
    "d5dd6fff5cf990001245556033313111dab9912441dd22288666d1d1112cc344848f752e99e995e091eecd66673211122999"
    "9e2955b9fddd3330eeb0bb7ddddd7dd883381fa8aafc5ccc2224ff3447000cccce6667f555be6ebeeffeeccebb00b4b1b4b0"
    " cc9bbe1e7727e 8895511111111a11588544d0eee75e0e57 777a784450555e0700c0e503f6f305e0c 83399990000bbfcc"
    "c99ccccc11000a669e9e4449aaaa966e770e40077ccfffee77f99111111aaaa3a11b11fffbeefaf3ce344d68ee14ecceddda"
    "0a777dd1a111aaaaa11a444cc4ab3cc65555ffa055b6466ee446666c1581114bbdd83eeeee3eeec8aaaa666ec7000ee63ddd"
    "330fcccccccccfc6688800bb552888444a89eee000900e84157ff6ff75148e09 eecddccd7809774441bbbbbfa195a594bda"
    "9819189adb495a dddddd666dddddd00111111555555511d115 9998997221cb222c5ffbbfc2b9588859b2cfb 3555893556"
    "63d66aaad977776dd6cc228882dcc717887111c112c5c227bbbb504ffece5555557763c6677eaaa2d4ddd788888666622e55"
    "555cc9bf3889888bb89f99fafffac025332226f3aae5eeace11666666667fff44666666222c66999b2bddd3366d6f33eaa8e"
    "a3333dddddddbba5a2222333fbde2eee4433d2bf3fad79e25f6e0e8b720f027b8e0e6f52e97daf3fb2d3 ddeee80cccccc44"
    "444444444408ede8044 44465aabb11111cc6c19a1a91c6 8444d44d4d dddd35536bbbb6b6399227777066666844044667f"
    "7c7797cf66996762666662ccc330110e6e7990c20000002252222aff33333233c0c8f8f3338d77dd3ee33bbb6d9333c21221"
    "333bbc44caaab99eeee991bb14b4444ccf72beddddd44441440055afffffee5dbb888bd5f65cfc56f5db8 cc00c2bbb2f441"
    "f4ff2b2cc7cc2b2ff eeee57177c410b0811380bc7d3d7cb083 433966666aa6a333a6a 111111bbb1111171faa554444463"
    "c0ee00333f6ca114c55c4c33786687733441811b51148848841d27dcc66cffc22633608eee00e8e5aa6c7777cf7744445999"
    "1b5555cbbcaaaaaaaa9904ee0203335aa75c722ccd5bddd05e44423266664444b6bbbbba0d338943dd9dcf53ccc5cc6eeeee"
    "8777bbb99bee4bb44400d06311c555da51aa516c1a6a5ad1bb35bcb05f21595659512f50bcb53bb1da5a6";
static const u64 kHistoryCorpusTotal = 0x502125d28789c7a8ull;

// A change from elsewhere, kept out of the history: "R" inserted near the selection (often inside
// the text just typed) or up to 4 characters of one textblock deleted.
static void session_remote_change(TestView& view, Rng& r) {
  const Node* d = view.state->doc.get();
  i32 size = d->content_size();
  Transaction tr = view.state->tr();
  if (r.chance(70)) {
    i32 at = view.state->selection.head();
    if (r.chance(60)) at -= (i32)r.below(3);
    else at = (i32)r.below((u32)size + 1);
    ResolvedPos rp = snap_caret(resolve(d, max(0, min(size, at))));
    if (!rp.parent()->inline_content()) return;
    tr.insert_text("R", rp.pos);
  } else {
    i32 a = char_boundary(d, (i32)r.below((u32)size + 1));
    i32 b = char_boundary(d, min(size, a + 1 + (i32)r.below(4)));
    ResolvedPos ra = resolve(d, a), rb = resolve(d, b);
    if (a == b || !ra.parent()->inline_content() || ra.parent() != rb.parent()) return;
    tr.delete_(a, b);
  }
  tr.set_meta(&kMetaAddToHistory, 0);
  view.dispatch(&view, tr);
}

TEST(model_prop_history_corpus) {
  real_schema();
  MODEL_LEAK_CHECK();
  const Schema* s = real_schema();
  Array<PluginRef> deep, shallow;
  real_plugins(deep, false);
  real_plugins(shallow, false);
  deep.push(history_plugin({.depth = 10000}));
  shallow.push(history_plugin({.depth = 4}));
  ConfigRef config = configuration_create(deep.slice(), s);
  REQUIRE(config);
  Array<Command> named;
  session_named_commands(*config, named);
  // Keys every platform binds the same way.
  using platform::ModShift;
  const SessionKey keys[] = {
      {Key::Backspace, 0},
      {Key::Delete, 0},
      {Key::Enter, 0},
      {Key::Left, 0},
      {Key::Right, 0},
      {Key::Up, 0},
      {Key::Down, 0},
      {Key::Left, ModShift},
      {Key::Right, ModShift},
      {Key::Home, 0},
      {Key::End, ModShift},
      {Key::Enter, ModShift},
      {Key::Tab, 0},
      {Key::Tab, ModShift},
      {Key::A, kModKey},
      {Key::Escape, 0},
      {Key::Up, ModShift},
      {Key::Down, ModShift},
      {Key::Enter, kModKey},
      {Key::B, kModKey},
      {Key::I, kModKey},
      {Key::Num8, kModKey | ModShift},
      {Key::Num7, kModKey | ModShift},
      {Key::Num9, kModKey | ModShift},
      {Key::Z, kModKey},
      {Key::Z, kModKey | ModShift},
  };
  SessionKit kit{s, named.slice(), {keys, IW_COUNT(keys)}};
  Corpus corpus("History", kHistoryCorpus, kHistoryCorpusTotal, __FILE__, __LINE__);
  Rng r{4242};
  String data;
  for (u32 session = 0; session < 40; session++) {
    corpus.begin_seed();
    bool keeps_4 = session % 4 == 3;
    StateRef st0 = session_start(s, (keeps_4 ? shallow : deep).slice(), r);
    REQUIRE(st0);
    TestView view(st0);
    view.now = 1000;
    ViewLike* vp = &view;
    DispatchFn to_view = [vp](Transaction& tr) { vp->dispatch(vp, tr); };
    kit.to_view = &to_view;
    auto record = [&](const char* what) {
      data.clear();
      corpus_state(data, *view.state);
      data.appendf("undo %u redo %u\n", undo_depth(*view.state), redo_depth(*view.state));
      corpus.add(data.str(), [&](String& out) { out.appendf("after %s:\n%s", what, data.c_str()); });
    };
    unsigned trims = iw_test_history_trims;
    for (u32 step = 0, n = keeps_4 ? 200 + r.below(100) : 5 + r.below(30); step < n; step++) {
      view.now += r.chance(30) ? 100 : 2000;
      u32 roll = r.below(10);
      if (roll == 0) {
        undo()(*view.state, &to_view);
        record("undo");
      } else if (roll == 1) {
        redo()(*view.state, &to_view);
        record("redo");
      } else if (roll < 4) {
        session_remote_change(view, r);
        record("a change from elsewhere");
      } else {
        record(kSessionKinds[session_action(view, r, kit)]);
      }
    }
    if (keeps_4) EXPECTF(iw_test_history_trims > trims, "session %u never dropped events from its history", session);
    for (u32 guard = 0; guard < 1000 && undo()(*view.state, &to_view); guard++) record("undoing everything");
    for (u32 guard = 0; guard < 1000 && redo()(*view.state, &to_view); guard++) record("redoing everything");
    corpus.end_seed();
  }
  corpus.finish();
}

}  // namespace iw::test_model