// Plugin tests (state-level parts of inkwell-ts plugins/*): blocks, marks, blockquote and
// horizontal rule, code blocks, lists.
#include "model_plugins.h"
#include "model_corpus.h"

namespace iw::test_model {

using platform::ModAlt;
using platform::ModShift;

#define EXPECT_EDITOR(ed, expected) EXPECT_DOC((ed).doc(), (expected))

// ------------------------------------------------------------------------------------------
// Blocks and marks

TEST(model_plugin_blocks_keys) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("he<a>llo")));
    EXPECT(ed.key(Key::Num2, kModKey | ModAlt));
    EXPECT_EDITOR(ed, doc(h2("hello")));
    EXPECT(ed.key(Key::Num2, kModKey | ModAlt));
    EXPECT_EDITOR(ed, doc(p("hello")));
    EXPECT(ed.key(Key::Num1, kModKey | ModAlt));
    EXPECT(ed.key(Key::Num0, kModKey | ModAlt));
    EXPECT_EDITOR(ed, doc(p("hello")));
  }
  {
    Editor ed(doc(p("a<a>b")));
    EXPECT(ed.key(Key::Enter, ModShift));
    EXPECT_EDITOR(ed, doc(p("a", br(), "b")));
    EXPECT_HEADS(ed.state, 3);
  }
  {
    // In code, Shift-Enter is a newline.
    Editor ed(doc(pre("a<a>")));
    EXPECT(ed.key(Key::Enter, ModShift));
    EXPECT_EDITOR(ed, doc(pre("a\n")));
  }
  {
    Editor ed(doc(p("<a>hello<b>")));
    EXPECT(ed.key(Key::B, kModKey));
    EXPECT_EDITOR(ed, doc(p(strong("hello"))));
    EXPECT(ed.key(Key::Grave, kModKey));
    EXPECT_EDITOR(ed, doc(p(code("hello"))));
  }
}

// MK2.3: adding an excluded mark emits no no-op AddMark step and records no empty undo event.
TEST(model_plugin_bold_over_inline_code_adds_no_step) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Tagged d = doc(p(code("<a>ab<b>")));
    Array<Step> steps;
    Editor ed(d);
    ed.user = &steps;
    ed.dispatch = [](ViewLike* v, Transaction& tr) {
      for (const Step& s : tr.steps) static_cast<Array<Step>*>(v->user)->push(s);
      tr.time = static_cast<Editor*>(v)->now;
      v->state = v->state->apply(tr);
    };
    EXPECT(ed.key(Key::B, kModKey));
    EXPECT_EQ(steps.len, 0u);
    EXPECT_EDITOR(ed, d);
    EXPECT_EQ(undo_depth(*ed.state), 0u);
  }
  // Mixed span: plain + code + plain emits two AddMark steps skipping the excluded code span.
  {
    Tagged d = doc(p("<a>a", code("b"), "c<b>"));
    Array<Step> steps;
    Editor ed(d);
    ed.user = &steps;
    ed.dispatch = [](ViewLike* v, Transaction& tr) {
      for (const Step& s : tr.steps) static_cast<Array<Step>*>(v->user)->push(s);
      tr.time = static_cast<Editor*>(v)->now;
      v->state = v->state->apply(tr);
    };
    EXPECT(ed.key(Key::B, kModKey));
    REQUIRE_EQ(steps.len, 2u);
    EXPECT(steps[0].d->kind == StepKind::AddMark && steps[0].d->from == 1 && steps[0].d->to == 2);
    EXPECT(steps[1].d->kind == StepKind::AddMark && steps[1].d->from == 3 && steps[1].d->to == 4);
    EXPECT_DOC(ed.doc(), doc(p(strong("a"), code("b"), strong("c"))));
    EXPECT_EQ(undo_depth(*ed.state), 1u);
    EXPECT(ed.run(undo()));
    EXPECT_DOC(ed.doc(), d);
  }
  // toggle_mark with remove_when_present = false ignores code spans where strong is excluded.
  {
    Tagged d = doc(p(strong("<a>a"), code("b<b>")));
    Editor ed(d);
    EXPECT(ed.run(toggle_mark(mt("strong"), nullptr, {.remove_when_present = false})));
    EXPECT_DOC(ed.doc(), doc(p("a", code("b"))));
  }
}

TEST(model_plugin_heading_levels_and_marks_subset) {
  MODEL_LEAK_CHECK();
  const i32 levels[] = {2, 3};
  const Str marks[] = {"em"};
  PluginRef plugins[] = {blocks_plugin({.heading_levels = {levels, 2}}), marks_plugin({.marks = {marks, 1}}), markdown_shortcuts_plugin()};
  String err;
  StateRef s = state_create({.plugins = {plugins, 3}}, &err);
  REQUIRE(s);
  const NodeType* heading = s->schema()->node_type("heading");
  EXPECT_EQ(heading->default_attrs->values()[0].num, 2.0);
  EXPECT(!s->schema()->mark_type("strong") && s->schema()->mark_type("em"));
  TestView view(s);
  for (char c : Str("### x")) {
    Str ch(&c, 1);
    if (!dispatch_text_input(view, view.state->selection.from(), view.state->selection.to(), ch)) {
      Transaction tr = view.state->tr();
      tr.insert_text(ch);
      view.dispatch(&view, tr);
    }
  }
  const Node* first = view.state->doc->first_child();
  EXPECT_EQ(first->type->name, Str("heading"));
  EXPECT_EQ(first->attr("level").num, 3.0);
}

TEST(model_plugin_mentions_and_images) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("hi <a>")));
    AttrInit a[] = {{"id", Value::string("u1")}, {"label", Value::string("Ada")}};
    EXPECT(insert_mention(*ed.state, nullptr, {a, 2}));
    DispatchFn d = [&ed](Transaction& tr) { ed.dispatch(&ed, tr); };
    EXPECT(insert_mention(*ed.state, &d, {a, 2}));
    const Node* m = ed.doc()->first_child()->child(1);
    EXPECT_EQ(m->type->name, Str("mention"));
    EXPECT_EQ(ed.doc()->text_content().str(), Str("hi @Ada "));
    EXPECT_HEADS(ed.state, 6);
    // No double space when one follows.
    Editor ed2(doc(p("<a> x")));
    DispatchFn d2 = [&ed2](Transaction& tr) { ed2.dispatch(&ed2, tr); };
    EXPECT(insert_mention(*ed2.state, &d2, {a, 2}));
    EXPECT_EQ(ed2.doc()->text_content().str(), Str("@Ada x"));
    EXPECT_HEADS(ed2.state, 3);
    // Not in code.
    Editor ed3(doc(pre("<a>")));
    EXPECT(!insert_mention(*ed3.state, nullptr, {a, 2}));
  }
  {
    Editor ed(doc(p("a<a>")));
    AttrInit a[] = {{"src", Value::string("x.png")}, {"alt", Value::string("pic")}};
    DispatchFn d = [&ed](Transaction& tr) { ed.dispatch(&ed, tr); };
    EXPECT(insert_image(*ed.state, &d, {a, 2}));
    EXPECT(ed.sel().is_node() && ed.sel().node()->type->name == Str("image"));
    AttrInit change[] = {{"width", Value(320)}, {"bogus", Value(1)}, {"id", Value::string("img1")}};
    EXPECT(set_image_attrs(*ed.state, &d, {change, 3}));
    EXPECT_EQ(ed.sel().node()->attr("width").num, 320.0);
    Array<i32> found;
    find_attachments(ed.doc(), "img1", found);
    EXPECT_EQ(found.len, 1u);
    EXPECT_EQ(ed.doc()->text_content().str(), Str("apic"));
  }
}

// The open suggestion of a mention trigger: its range and query, or "closed".
static String mention_match(const Editor& ed, Str trigger) {
  String out;
  const SuggestState* s = suggest_state(*ed.state, mention_suggest_plugin(*ed.state, trigger));
  if (!s || !s->open()) out.append("closed");
  else out.appendf("%d-%d:%.*s", s->from, s->to, (int)s->query.len(), s->query.c_str());
  return out;
}

TEST(model_plugin_mention_suggestions) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    // Typing the trigger opens a match; choosing an item replaces it with a mention and a space.
    Editor ed(doc(p("hi <a>")));
    ed.type("@");
    EXPECT_EQ(mention_match(ed, "@").str(), Str("4-5:"));
    ed.type("ad");
    EXPECT_EQ(mention_match(ed, "@").str(), Str("4-7:ad"));
    EXPECT_EQ(mention_match(ed, "#").str(), Str("closed"));
    DispatchFn d = [&ed](Transaction& tr) { ed.dispatch(&ed, tr); };
    ed.now += 1000;  // a separate undo event
    EXPECT(choose_mention(*ed.state, &d, "@", "ada", "Ada Lovelace"));
    const Node* m = ed.doc()->first_child()->child(1);
    REQUIRE(m->type->name == Str("mention"));
    EXPECT_EQ(m->attr("id").str(), Str("ada"));
    EXPECT_EQ(m->attr("kind").str(), Str("user"));
    EXPECT_EQ(m->attr("char").str(), Str("@"));
    EXPECT_EQ(ed.doc()->text_content().str(), Str("hi @Ada Lovelace "));
    EXPECT_HEADS(ed.state, 6);
    EXPECT_EQ(mention_match(ed, "@").str(), Str("closed"));
    EXPECT(!choose_mention(*ed.state, &d, "@", "x", "X"));
    // Undo brings the query back, and the match with it.
    EXPECT_EQ(undo_depth(*ed.state), 2u);
    EXPECT(ed.run(undo()));
    EXPECT_EQ(ed.doc()->text_content().str(), Str("hi @ad"));
    EXPECT_HEADS(ed.state, 7);
    EXPECT_EQ(mention_match(ed, "@").str(), Str("4-7:ad"));
  }
  {
    // Tags have their own trigger and kind.
    Editor ed(doc(p("<a>")));
    ed.type("#ro");
    EXPECT_EQ(mention_match(ed, "#").str(), Str("1-4:ro"));
    DispatchFn d = [&ed](Transaction& tr) { ed.dispatch(&ed, tr); };
    EXPECT(choose_mention(*ed.state, &d, "#", "roadmap", "roadmap"));
    EXPECT_EQ(ed.doc()->first_child()->first_child()->attr("kind").str(), Str("tag"));
  }
  {
    // Where a trigger does not start a match: after a letter or a mention, with a space in the
    // query, in code, with several cursors.
    Editor word(doc(p("mail<a>")));
    word.type("@x");
    EXPECT_EQ(mention_match(word, "@").str(), Str("closed"));
    Editor paren(doc(p("(<a>")));
    paren.type("@x");
    EXPECT_EQ(mention_match(paren, "@").str(), Str("2-4:x"));
    Editor spaced(doc(p("<a>")));
    spaced.type("@ada l");
    EXPECT_EQ(mention_match(spaced, "@").str(), Str("closed"));
    Editor after(doc(p(Tagged{nt("mention")->create(attrs(nt("mention"), "id", "ada").get()), {}}, "<a>")));
    after.type("@x");
    EXPECT_EQ(mention_match(after, "@").str(), Str("closed"));
    Editor in_code(doc(p(code("a<a>"))));
    in_code.type("@x");
    EXPECT_EQ(mention_match(in_code, "@").str(), Str("closed"));
    Editor block(doc(pre("<a>")));
    block.type("@x");
    EXPECT_EQ(mention_match(block, "@").str(), Str("closed"));
    Tagged two = doc(p("@a<a>"), p("@b<b>"));
    Editor multi(two, nullptr);
    multi.select(cursors(two, "a", "b"));
    EXPECT_EQ(mention_match(multi, "@").str(), Str("closed"));
  }
  {
    // Escape dismisses the match until the caret leaves it; closing lasts until the next change.
    Editor ed(doc(p("x <a>")));
    ed.type("@a");
    const Plugin* at = mention_suggest_plugin(*ed.state, "@");
    EXPECT(ed.run(dismiss_suggestion(at)));
    EXPECT_EQ(mention_match(ed, "@").str(), Str("closed"));
    EXPECT(!ed.can(dismiss_suggestion(at)));
    ed.type("b");
    EXPECT_EQ(mention_match(ed, "@").str(), Str("closed"));
    ed.caret(1);
    ed.caret(6);
    EXPECT_EQ(mention_match(ed, "@").str(), Str("3-6:ab"));
    EXPECT(ed.run(close_suggestion(at)));
    EXPECT_EQ(mention_match(ed, "@").str(), Str("closed"));
    ed.type("c");
    EXPECT_EQ(mention_match(ed, "@").str(), Str("3-7:abc"));
  }
  {
    // A trigger that allows spaces (full names), never leading or doubled; the longest query.
    static const MentionTrigger names[] = {{.trigger = "@", .allow_spaces = true, .max_query = 8}};
    PluginRef plugins[] = {blocks_plugin(), mention_plugin({.triggers = {names, 1}})};
    String err;
    StateRef s = state_create({.plugins = {plugins, 2}}, &err);
    REQUIRE(s);
    TestView view(s);
    auto typed = [&](Str text) {
      for (char c : text) {
        Transaction tr = view.state->tr();
        tr.insert_text(Str(&c, 1));
        view.dispatch(&view, tr);
      }
      const SuggestState* st = suggest_state(*view.state, mention_suggest_plugin(*view.state, "@"));
      return st && st->open();
    };
    EXPECT(typed("@Ada Lo"));
    EXPECT(!typed("velace"));  // longer than 8 characters
    Transaction clear = view.state->tr();
    clear.delete_(1, view.state->doc->content_size() - 1);
    view.dispatch(&view, clear);
    EXPECT(!typed("@ Ada"));
    Transaction clear2 = view.state->tr();
    clear2.delete_(1, view.state->doc->content_size() - 1);
    view.dispatch(&view, clear2);
    EXPECT(!typed("@Ada  L"));
  }
}

TEST(model_plugin_image_paste_and_files) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    const Str yes[] = {"https://x.com/a.png", "http://x.com/a.JPEG?size=2", "HTTPS://X.COM/A.SVG#frag", "https://x.com/.png",
                       "data:image/png;base64,iVBORw0KGgo="};
    const Str no[] = {"https://x.com/a.png.html", "https://.png", "https://x.com/a b.png", "ftp://x.com/a.png", "data:image/png;base64,",
                      "data:text/plain;base64,QUJD", "x.com/a.png"};
    for (Str s : yes) EXPECTF(is_image_url(s), "%.*s", (int)s.len(), s.ptr);
    for (Str s : no) EXPECTF(!is_image_url(s), "%.*s", (int)s.len(), s.ptr);
  }
  {
    // A pasted image URL becomes an image; a link whose text is something else does not.
    Editor ed(doc(p("a<a>")));
    Transaction tr;
    Str other = "click here";
    EXPECT(!image_on_paste(*ed.state, "https://x.com/a.png", &other, &tr));
    EXPECT(!image_on_paste(*ed.state, "not a url", nullptr, &tr));
    Str same = " https://x.com/a.png ";
    EXPECT(image_on_paste(*ed.state, "https://x.com/a.png\n", &same, &tr));
    ed.dispatch(&ed, tr);
    EXPECT_EDITOR(ed, doc(p("a"), img("https://x.com/a.png")));
    Editor in_code(doc(pre("<a>")));
    EXPECT(!image_on_paste(*in_code.state, "https://x.com/a.png", nullptr, &tr));
  }
  const FileInfo png{"photo.png", "image/png", 10, "u1"}, pdf{"report.pdf", "application/pdf", 20, "u2"},
      zip{"x.zip", "application/zip", 30, "u3"}, big{"big.PNG", "image/png", 5000, "u4"};
  {
    // Accepted types and sizes.
    static const Str accept[] = {"image/*", " .PDF "};
    PluginRef plugins[] = {blocks_plugin(), images_plugin({.accept = {accept, 2}, .max_size = 1000})};
    StateRef s = state_create({.plugins = {plugins, 2}});
    REQUIRE(s);
    EXPECT(classify_file(*s, png) == FileUse::Image);
    EXPECT(classify_file(*s, pdf) == FileUse::Attachment);
    EXPECT(classify_file(*s, zip) == FileUse::RejectedType);
    EXPECT(classify_file(*s, big) == FileUse::RejectedSize);
    PluginRef images_only[] = {blocks_plugin(), images_plugin({.attachments = false})};
    StateRef s2 = state_create({.plugins = {images_only, 2}});
    EXPECT(classify_file(*s2, pdf) == FileUse::RejectedType && classify_file(*s2, big) == FileUse::Image);
  }
  {
    // Placeholders over the selection: images get their alt from the file name; a fresh paragraph
    // after them takes the caret when they end the document.
    Editor ed(doc(p("x<a>")));
    FileInfo files[] = {png, pdf};
    Transaction tr;
    EXPECT(insert_files(*ed.state, {files, 2}, -1, "paste", &tr));
    ed.dispatch(&ed, tr);
    const Node* d = ed.doc();
    REQUIRE(d->child_count() == 4);
    EXPECT(d->child(1)->type->name == Str("image") && d->child(1)->attr("alt").str() == Str("photo") && d->child(1)->attr("id").str() == Str("u1"));
    EXPECT(d->child(2)->type->name == Str("attachment") && d->child(2)->attr("name").str() == Str("report.pdf"));
    EXPECT_EQ(d->child(2)->attr("size").num, 20.0);
    EXPECT(d->child(3)->is_textblock() && ed.sel().is_text() && ed.sel().head() == d->content_size() - 1);
    // Dropped at a position: moved to a block boundary, and a single file ends up selected.
    Editor drop(doc(p("ab"), p("cd")));
    EXPECT(insert_files(*drop.state, {&png, 1}, 3, "drop", &tr));
    drop.dispatch(&drop, tr);
    EXPECT(drop.doc()->child(1)->type->name == Str("image"));
    EXPECT(drop.sel().is_node() && drop.sel().from() == 4);
    // Nothing accepted, nothing inserted.
    FileInfo none[] = {{"x", "", 1, "u9"}};
    PluginRef images_only[] = {blocks_plugin(), images_plugin({.attachments = false})};
    StateRef s = state_create({.plugins = {images_only, 2}});
    EXPECT(!insert_files(*s, {none, 1}, -1, "paste", &tr));
  }
}

// ------------------------------------------------------------------------------------------
// Blockquote and horizontal rule

TEST(model_plugin_blockquote) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("a<a>")));
    EXPECT(ed.key(Key::B, kModKey | ModShift));
    EXPECT_EDITOR(ed, doc(blockquote(p("a"))));
    EXPECT(ed.key(Key::B, kModKey | ModShift));
    EXPECT_EDITOR(ed, doc(p("a")));
  }
  {
    // Adjacent quotes join.
    Editor ed(doc(blockquote(p("a")), p("b<a>")));
    EXPECT(ed.run(toggle_blockquote()));
    EXPECT_EDITOR(ed, doc(blockquote(p("a"), p("b"))));
  }
  {
    Editor ed(doc(p("<a>")));
    ed.type("> x");
    EXPECT_EDITOR(ed, doc(blockquote(p("x"))));
  }
}

TEST(model_plugin_horizontal_rule) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  struct Case {
    Tagged before, after;
    i32 head;
  };
  Case cases[] = {
      {doc(p("<a>abc")), doc(hr(), p("abc")), 2},
      {doc(p("abc<a>")), doc(p("abc"), hr(), p()), 7},
      {doc(p("abc<a>"), p("def")), doc(p("abc"), hr(), p("def")), 7},
      {doc(p("ab<a>cd")), doc(p("ab"), hr(), p("cd")), 6},
      {doc(p("a<a>bc<b>d")), doc(p("a"), hr(), p("d")), 5},
  };
  for (Case& c : cases) {
    Editor ed(c.before);
    EXPECT(ed.run(insert_horizontal_rule()));
    EXPECT_EDITOR(ed, c.after);
    EXPECT_HEADS(ed.state, c.head);
  }
  {
    // A selected block is replaced.
    Tagged d = doc(p("x"), img());
    Selection s = node_selection(d.get(), 3);
    Editor ed(d, &s);
    EXPECT(ed.run(insert_horizontal_rule()));
    EXPECT_EDITOR(ed, doc(p("x"), hr()));
  }

  // Markdown: "---", "*** " and "___ " at the start of a paragraph.
  const char* inputs[] = {"---", "*** ", "___ "};
  for (const char* in : inputs) {
    Editor ed(doc(p("<a>")));
    ed.type(cstr(in));
    EXPECT_EDITOR(ed, doc(hr(), p()));
    EXPECT_HEADS(ed.state, 2);
  }
  {
    Editor ed(doc(p("x<a>")));
    ed.type("---");
    EXPECT_EDITOR(ed, doc(p("x---")));
  }
}

// ------------------------------------------------------------------------------------------
// Code blocks

TEST(model_plugin_code_languages) {
  EXPECT_EQ(normalize_language("JS").str(), Str("javascript"));
  EXPECT_EQ(normalize_language(" Py ").str(), Str("python"));
  EXPECT_EQ(normalize_language("").str(), Str("plain"));
  EXPECT_EQ(normalize_language("txt").str(), Str("plain"));
  EXPECT_EQ(normalize_language("Rust").str(), Str("rust"));
  EXPECT(language_attr("plaintext").is_null());
  EXPECT(language_attr("").is_null());
  // tsx keeps its own id: it lexes with tags (syntax::Lang::Tsx), ts does not. jsx lexes like js.
  EXPECT_EQ(language_attr("TSX").str(), Str("tsx"));
  EXPECT_EQ(language_attr("ts").str(), Str("typescript"));
  EXPECT_EQ(language_attr("jsx").str(), Str("javascript"));
}

TEST(model_plugin_code_fences) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("<a>")));
    ed.type("```js ");
    EXPECT_EDITOR(ed, doc(pre_lang("javascript")));
    EXPECT_HEADS(ed.state, 1);
  }
  {
    Editor ed(doc(p("```py<a>")));
    EXPECT(ed.key(Key::Enter));
    EXPECT_EDITOR(ed, doc(pre_lang("python")));
    EXPECT_HEADS(ed.state, 1);
  }
  {
    Editor ed(doc(p("```<a>")));
    EXPECT(ed.key(Key::Enter));
    EXPECT_EDITOR(ed, doc(pre()));
  }
  {
    Editor ed(doc(p("```tsx<a>")));
    EXPECT(ed.key(Key::Enter));
    EXPECT_EDITOR(ed, doc(pre_lang("tsx")));
  }
  {
    // Not a fence: a paragraph with more text splits normally.
    Editor ed(doc(p("``` x<a>")));
    EXPECT(ed.key(Key::Enter));
    EXPECT_EDITOR(ed, doc(p("``` x"), p()));
  }
}

TEST(model_plugin_code_editing_keys) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  struct Case {
    Tagged before;
    Key key;
    u8 mods;
    Tagged after;
    i32 head;
  };
  Case cases[] = {
      // Enter keeps the indentation, adds a level after an opening bracket.
      {doc(pre("  if (x) {<a>")), Key::Enter, 0, doc(pre("  if (x) {\n    ")), 16},
      {doc(pre("  a<a>")), Key::Enter, 0, doc(pre("  a\n  ")), 7},
      // The closing bracket after the caret goes to its own line.
      {doc(pre("f(<a>)")), Key::Enter, 0, doc(pre("f(\n  \n)")), 6},
      {doc(pre_lang("python", "def f():<a>")), Key::Enter, 0, doc(pre_lang("python", "def f():\n  ")), 12},
      {doc(pre("x:<a>")), Key::Enter, 0, doc(pre("x:\n")), 4},
      // Two empty lines at the end: leave the block.
      {doc(pre("code\n\n<a>")), Key::Enter, 0, doc(pre("code"), p()), 7},
      {doc(pre("code\n \n\t<a>  ")), Key::Enter, 0, doc(pre("code"), p()), 7},
      // Tab and Shift-Tab.
      {doc(pre("a<a>b")), Key::Tab, 0, doc(pre("a  b")), 4},
      {doc(pre("  x\n\ty<a>")), Key::Tab, ModShift, doc(pre("  x\ny")), 6},
      {doc(pre("  x<a>\n   y")), Key::Tab, ModShift, doc(pre("x\n   y")), 2},
      {doc(pre("x<a>")), Key::Tab, ModShift, doc(pre("x")), 2},
      // Backspace in an empty block makes it a paragraph.
      {doc(pre("<a>")), Key::Backspace, 0, doc(p()), 1},
      // ArrowDown at the end of the last block: a paragraph below.
      {doc(pre("x<a>")), Key::Down, 0, doc(pre("x"), p()), 4},
      // Mod-Enter leaves the block.
      {doc(pre("a<a>b"), p("z")), Key::Enter, kModKey, doc(pre("ab"), p(), p("z")), 5},
  };
  for (Case& c : cases) {
    Editor ed(c.before);
    EXPECT(ed.key(c.key, c.mods));
    EXPECT_EDITOR(ed, c.after);
    EXPECT_HEADS(ed.state, c.head);
  }
  {
    // Tab over several lines indents each, keeping a selection that starts at a line start.
    Editor ed(doc(pre("<a>x\ny<b>")));
    EXPECT(ed.key(Key::Tab));
    EXPECT_EDITOR(ed, doc(pre("  x\n  y")));
    EXPECT_EQ(ed.sel().anchor(), 1);
    EXPECT_EQ(ed.sel().head(), 8);
    EXPECT(ed.key(Key::Tab, ModShift));
    EXPECT_EDITOR(ed, doc(pre("x\ny")));
  }
  {
    // Mod-a selects the block's content, then everything.
    Editor ed(doc(p("q"), pre("ab<a>c")));
    EXPECT(ed.key(Key::A, kModKey));
    EXPECT_EQ(ed.sel().from(), 4);
    EXPECT_EQ(ed.sel().to(), 7);
    EXPECT(ed.key(Key::A, kModKey));
    EXPECT(ed.sel().is_all());
  }
}

TEST(model_plugin_code_toggle) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(pre("ab\ncd<a>")));
    EXPECT(ed.key(Key::C, kModKey | ModAlt));
    EXPECT_EDITOR(ed, doc(p("ab"), p("cd")));
    EXPECT_HEADS(ed.state, 7);
  }
  {
    // Several paragraphs become one block, one line each.
    Editor ed(doc(p("<a>ab"), p("cd<b>")));
    EXPECT(ed.key(Key::C, kModKey | ModAlt));
    EXPECT_EDITOR(ed, doc(pre("ab\ncd")));
    EXPECT_EQ(ed.sel().from(), 1);
    EXPECT_EQ(ed.sel().to(), 6);
    EXPECT(ed.key(Key::C, kModKey | ModAlt));
    EXPECT_EDITOR(ed, doc(p("ab"), p("cd")));
  }
  {
    Editor ed(doc(p("a<a>b")));
    EXPECT(ed.run(set_code_block("ts")));
    EXPECT_EDITOR(ed, doc(pre_lang("typescript", "ab")));
    EXPECT(ed.run(set_code_language("Python3")));
    EXPECT_EDITOR(ed, doc(pre_lang("python", "ab")));
    EXPECT(ed.run(set_code_language("plain")));
    EXPECT_EDITOR(ed, doc(pre("ab")));
  }
}

// ------------------------------------------------------------------------------------------
// Lists

TEST(model_plugin_list_toggling) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("a<a>")));
    EXPECT(ed.key(Key::Num8, kModKey | ModShift));
    EXPECT_EDITOR(ed, doc(ul(li(p("a")))));
    EXPECT_HEADS(ed.state, 4);
    // Another kind converts the list.
    EXPECT(ed.key(Key::Num7, kModKey | ModShift));
    EXPECT_EDITOR(ed, doc(ol(li(p("a")))));
    EXPECT(ed.key(Key::Num9, kModKey | ModShift));
    EXPECT_EDITOR(ed, doc(tl(ti(false, p("a")))));
    EXPECT_HEADS(ed.state, 4);
    // The same kind lifts the items out.
    EXPECT(ed.key(Key::Num9, kModKey | ModShift));
    EXPECT_EDITOR(ed, doc(p("a")));
  }
  {
    // Adjacent lists of the same kind join.
    Editor ed(doc(ul(li(p("a"))), p("b<a>")));
    EXPECT(ed.key(Key::Num8, kModKey | ModShift));
    EXPECT_EDITOR(ed, doc(ul(li(p("a")), li(p("b")))));
  }
  {
    // Several paragraphs become several items.
    Editor ed(doc(p("<a>a"), p("b<b>")));
    EXPECT(ed.run(toggle_bullet_list()));
    EXPECT_EDITOR(ed, doc(ul(li(p("a")), li(p("b")))));
  }
  {
    // At the top of an item: a nested list in the item before.
    Editor ed(doc(ul(li(p("a")), li(p("<a>b")))));
    EXPECT(ed.run(wrap_in_list("ordered_list")));
    EXPECT_EDITOR(ed, doc(ul(li(p("a"), ol(li(p("b")))))));
  }
}

TEST(model_plugin_list_items) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  struct Case {
    Tagged before;
    Key key;
    u8 mods;
    Tagged after;
  };
  Case cases[] = {
      // Enter splits the item; in an empty last item it lifts it out.
      {doc(ul(li(p("ab<a>cd")))), Key::Enter, 0, doc(ul(li(p("ab")), li(p("cd"))))},
      {doc(ul(li(p("a")), li(p("<a>")))), Key::Enter, 0, doc(ul(li(p("a"))), p())},
      // In a nested list, an empty last item becomes an item of the outer list.
      {doc(ul(li(p("a"), ul(li(p("b")), li(p("<a>")))))), Key::Enter, 0, doc(ul(li(p("a"), ul(li(p("b")))), li(p())))},
      // Tab sinks, Shift-Tab lifts.
      {doc(ul(li(p("a")), li(p("b<a>")))), Key::Tab, 0, doc(ul(li(p("a"), ul(li(p("b"))))))},
      {doc(ul(li(p("a"), ul(li(p("b<a>")))))), Key::Tab, ModShift, doc(ul(li(p("a")), li(p("b"))))},
      {doc(ul(li(p("a<a>")))), Key::Tab, ModShift, doc(p("a"))},
      // Items after the lifted one become its children.
      {doc(ul(li(p("a"), ul(li(p("<a>b")), li(p("c")))))), Key::Tab, ModShift, doc(ul(li(p("a")), li(p("b"), ul(li(p("c"))))))},
      // Sinking next to a nested list joins it.
      {doc(ul(li(p("a"), ul(li(p("b")))), li(p("<a>c")))), Key::Tab, 0, doc(ul(li(p("a"), ul(li(p("b")), li(p("c"))))))},
      // Backspace: the first item lifts, others join the item before.
      {doc(ul(li(p("<a>a")), li(p("b")))), Key::Backspace, 0, doc(p("a"), ul(li(p("b"))))},
      {doc(ul(li(p("a")), li(p("<a>b")))), Key::Backspace, 0, doc(ul(li(p("ab"))))},
      // A nested ordered list counts from 1.
      {doc(ol_from(3, li(p("a")), li(p("b<a>")))), Key::Tab, 0, doc(ol_from(3, li(p("a"), ol_from(1, li(p("b"))))))},
  };
  for (Case& c : cases) {
    Editor ed(c.before);
    EXPECT(ed.key(c.key, c.mods));
    EXPECT_EDITOR(ed, c.after);
    const char* problem = selection_problem(ed.sel(), ed.doc());
    EXPECTF(!problem, "%s", problem);
  }
  {
    // Tab and Shift-Tab are swallowed in a list even when nothing moves.
    Editor ed(doc(ul(li(p("a<a>")))));
    EXPECT(ed.key(Key::Tab));
    EXPECT_EDITOR(ed, doc(ul(li(p("a")))));
    Editor out(doc(p("a<a>")));
    EXPECT(!out.key(Key::Tab));
  }
}

TEST(model_plugin_task_lists) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("<a>")));
    ed.type("[ ] x");
    EXPECT_EDITOR(ed, doc(tl(ti(false, p("x")))));
  }
  {
    Editor ed(doc(p("<a>")));
    ed.type("[x] y");
    EXPECT_EDITOR(ed, doc(tl(ti(true, p("y")))));
    // Mod-Enter toggles; Enter makes a new unchecked item.
    EXPECT(ed.key(Key::Enter, kModKey));
    EXPECT_EDITOR(ed, doc(tl(ti(false, p("y")))));
    EXPECT(ed.key(Key::Enter, kModKey));
    EXPECT(ed.key(Key::Enter));
    EXPECT_EDITOR(ed, doc(tl(ti(true, p("y")), ti(false, p()))));
  }
  {
    // At the start of a bullet item, the whole list becomes a task list.
    Editor ed(doc(ul(li(p("a")), li(p("<a>")))));
    ed.type("[x] ");
    EXPECT_EDITOR(ed, doc(tl(ti(false, p("a")), ti(true, p()))));
  }
  {
    // Enter at the start of a checked item: the new item above is unchecked.
    Editor ed(doc(tl(ti(true, p("<a>a")))));
    EXPECT(ed.key(Key::Enter));
    EXPECT_EDITOR(ed, doc(tl(ti(false, p()), ti(true, p("a")))));
  }
  {
    // Every task item in the selection follows the first one.
    Editor ed(doc(tl(ti(false, p("<a>a")), ti(true, p("b<b>")))));
    EXPECT(ed.run(toggle_task_checked()));
    EXPECT_EDITOR(ed, doc(tl(ti(true, p("a")), ti(true, p("b")))));
  }
}

TEST(model_plugin_list_rules) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("<a>")));
    ed.type("- a");
    EXPECT_EDITOR(ed, doc(ul(li(p("a")))));
  }
  {
    Editor ed(doc(p("<a>")));
    ed.type("3. a");
    EXPECT_EDITOR(ed, doc(ol_from(3, li(p("a")))));
  }
  {
    // An ordered list continues the one above when the numbers do.
    Editor ed(doc(ol(li(p("a"))), p("<a>")));
    ed.type("2. b");
    EXPECT_EDITOR(ed, doc(ol(li(p("a")), li(p("b")))));
    Editor gap(doc(ol(li(p("a"))), p("<a>")));
    gap.type("5. b");
    EXPECT_EDITOR(gap, doc(ol(li(p("a"))), ol_from(5, li(p("b")))));
  }
  {
    // Bullet lists join with the list above and below.
    Editor ed(doc(ul(li(p("a"))), p("<a>"), ul(li(p("c")))));
    ed.type("* b");
    EXPECT_EDITOR(ed, doc(ul(li(p("a")), li(p("b")), li(p("c")))));
  }
}

TEST(model_plugin_list_lift_middle_item_splits_list) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  Editor ed(doc(ul(li(p("a")), li(p("<a>b")), li(p("c")))));
  EXPECT(ed.key(Key::Tab, ModShift));
  EXPECT_EDITOR(ed, doc(ul(li(p("a"))), p("b"), ul(li(p("c")))));
  EXPECT_HEADS(ed.state, 8);
}

TEST(model_plugin_list_split_with_selection_deletes_first) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  Editor ed(doc(ul(li(p("a<a>bc<b>d")))));
  EXPECT(ed.key(Key::Enter));
  EXPECT_EDITOR(ed, doc(ul(li(p("a")), li(p("d")))));
  EXPECT_HEADS(ed.state, 8);
}

TEST(model_plugin_list_sink_range_nests_all_selected_items) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  Editor ed(doc(ul(li(p("a")), li(p("<a>b")), li(p("c<b>")))));
  EXPECT(ed.key(Key::Tab));
  EXPECT_EDITOR(ed, doc(ul(li(p("a"), ul(li(p("b")), li(p("c")))))));
  EXPECT_HEADS(ed.state, 14);
  EXPECT(ed.state->selection.anchor() == 8);
}

TEST(model_plugin_list_enter_in_empty_middle_nested_item) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  Editor ed(doc(ul(li(p("a"), ul(li(p("b")), li(p("<a>")), li(p("c")))))));
  EXPECT(ed.key(Key::Enter));
  EXPECT_EDITOR(ed, doc(ul(li(p("a"), ul(li(p("b")))), li(p(), ul(li(p("c")))))));
  EXPECT_HEADS(ed.state, 15);
}

// Sinking ordered items creates a nested list starting at 1 and preserves any inner list's start.
TEST(model_plugin_lists_sink_ordered_preserves_inner_start) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  Editor ed(doc(ol_from(3, li(p("a")), li(p("b"), ol_from(5, li(p("<a>c")))), li(p("d<b>")))));
  EXPECT(ed.key(Key::Tab));
  EXPECT_EDITOR(ed, doc(ol_from(3, li(p("a"), ol_from(1, li(p("b"), ol_from(5, li(p("c")))), li(p("d")))))));
}

// Enter in an empty last nested item lifts into a fresh outer item and moves trailing outer blocks.
TEST(model_plugin_list_enter_in_empty_nested_item_before_paragraph) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  Editor ed(doc(ul(li(p("a"), ul(li(p("b")), li(p("<a>"))), p("c")))));
  EXPECT(ed.key(Key::Enter));
  EXPECT_EDITOR(ed, doc(ul(li(p("a"), ul(li(p("b")))), li(p(), p("c")))));
  EXPECT_HEADS(ed.state, 15);
}

// Enter in an empty trailing block of a nested item lifts into a fresh outer item without dropping
// trailing siblings of the outer item.
TEST(model_plugin_list_enter_in_empty_paragraph_of_nested_item_preserves_paragraph_after) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  Editor ed(doc(ul(li(p("a"), ul(li(p("b")), li(p("d")), li(p("x"), p("y"), p("<a>"))), p("c")))));
  EXPECT(ed.key(Key::Enter));
  EXPECT_EDITOR(ed, doc(ul(li(p("a"), ul(li(p("b")), li(p("d")), li(p("x"), p("y")))), li(p(), p("c")))));
  EXPECT_HEADS(ed.state, 28);
}

static void lists_prop_collect_text(const Node* node, String& out) {
  if (node->is_text()) {
    out.append(node->text());
    return;
  }
  node->for_each([&](const Node* child, i32, i32) { lists_prop_collect_text(child, out); });
}

static NodeRef lists_prop_textblock(const Schema* s, Str type_name, Rng& r, u32& next_id, bool empty) {
  const NodeType* type = s->node_type(type_name);
  AttrsRef a;
  if (type_name == Str("heading")) a = attrs(type, "level", (i32)(1 + r.below(3)));
  if (empty) {
    NodeRef n = type->create_checked(a.get(), Fragment());
    IW_CHECK(n);
    return n;
  }
  String tok;
  tok.appendf("t%u;", next_id++);
  NodeRef txt = text_node(s, tok.str());
  const Node* kids[] = {txt.get()};
  NodeRef n = type->create_checked(a.get(), Fragment::from_array({kids, 1}));
  IW_CHECK(n);
  return n;
}

static const NodeType* lists_prop_pick_list(const Schema* s, Rng& r, AttrsRef& list_attrs, const NodeType*& item_type) {
  u32 kind = r.below(3);
  const NodeType* list = s->node_type(kind == 0 ? Str("bullet_list") : kind == 1 ? Str("ordered_list") : Str("task_list"));
  item_type = s->node_type(kind == 2 ? Str("task_item") : Str("list_item"));
  list_attrs = AttrsRef();
  if (kind == 1) {
    static const i32 kStarts[] = {1, 3, 5};
    i32 start = kStarts[r.below(IW_COUNT(kStarts))];
    if (start != 1) list_attrs = attrs(list, "start", start);
  }
  return list;
}

static NodeRef lists_prop_sublist(const Schema* s, Rng& r, u32& next_id) {
  AttrsRef list_attrs;
  const NodeType* item_type = nullptr;
  const NodeType* list_type = lists_prop_pick_list(s, r, list_attrs, item_type);
  Array<NodeRef> items;
  for (u32 n = 1 + r.below(2); n > 0; n--) {
    NodeRef p = lists_prop_textblock(s, "paragraph", r, next_id, false);
    const Node* kids[] = {p.get()};
    AttrsRef ia = item_type->name == Str("task_item") ? attrs(item_type, "checked", r.chance(50)) : AttrsRef();
    NodeRef it = item_type->create_checked(ia.get(), Fragment::from_array({kids, 1}));
    IW_CHECK(it);
    items.push(move(it));
  }
  Array<const Node*> raw;
  for (const NodeRef& it : items) raw.push(it.get());
  NodeRef n = list_type->create_checked(list_attrs.get(), Fragment::from_array(raw.slice()));
  IW_CHECK(n);
  return n;
}

static NodeRef lists_prop_trailing_block(const Schema* s, Rng& r, u32& next_id) {
  u32 kind = r.below(3);
  if (kind == 0) return lists_prop_textblock(s, "paragraph", r, next_id, false);
  if (kind == 1) return lists_prop_textblock(s, "heading", r, next_id, false);
  return lists_prop_sublist(s, r, next_id);
}

static NodeRef lists_prop_entry(const Schema* s, const NodeType* item_type, Rng& r, u32& next_id) {
  Array<NodeRef> kids;
  kids.push(lists_prop_textblock(s, "paragraph", r, next_id, false));
  if (r.chance(30)) kids.push(lists_prop_trailing_block(s, r, next_id));
  Array<const Node*> raw;
  for (const NodeRef& k : kids) raw.push(k.get());
  AttrsRef ia = item_type->name == Str("task_item") ? attrs(item_type, "checked", r.chance(50)) : AttrsRef();
  NodeRef it = item_type->create_checked(ia.get(), Fragment::from_array(raw.slice()));
  IW_CHECK(it);
  return it;
}

// Builds a nested list chain of `levels` (>= 2) ending in an empty trailing textblock inside the
// last item of the innermost list, recording the caret position inside that empty textblock.
static NodeRef lists_prop_build_chain(const Schema* s, Rng& r, u32& next_id, i32 levels, bool allow_empty_outer, i32& caret_rel) {
  AttrsRef list_attrs;
  const NodeType* item_type = nullptr;
  const NodeType* list_type = lists_prop_pick_list(s, r, list_attrs, item_type);
  Array<NodeRef> items;
  u32 before_count = r.below(3);
  for (u32 i = 0; i < before_count; i++) items.push(lists_prop_entry(s, item_type, r, next_id));

  i32 offset = 1;  // inside list_type
  for (const NodeRef& it : items) offset += it->node_size();

  Array<NodeRef> active_kids;
  i32 active_inner_pos = 1;  // inside active item
  if (levels == 1) {
    // Innermost last item: 0..2 preceding blocks, then the empty target textblock.
    u32 pre = r.below(3);
    if (pre > 0) {
      active_kids.push(lists_prop_textblock(s, "paragraph", r, next_id, false));
      for (u32 i = 1; i < pre; i++) {
        active_kids.push(lists_prop_textblock(s, r.chance(50) ? Str("heading") : Str("paragraph"), r, next_id, false));
      }
    }
    for (const NodeRef& k : active_kids) active_inner_pos += k->node_size();
    Str target_type = (pre > 0 && r.chance(40)) ? Str("heading") : Str("paragraph");
    active_kids.push(lists_prop_textblock(s, target_type, r, next_id, true));
    active_inner_pos += 1;  // inside empty target textblock
  } else {
    bool omit_leading = allow_empty_outer && levels == 2 && r.chance(45);
    if (!omit_leading) {
      active_kids.push(lists_prop_textblock(s, "paragraph", r, next_id, false));
      if (r.chance(30)) active_kids.push(lists_prop_trailing_block(s, r, next_id));
    }
    for (const NodeRef& k : active_kids) active_inner_pos += k->node_size();
    i32 child_caret = 0;
    active_kids.push(lists_prop_build_chain(s, r, next_id, levels - 1, allow_empty_outer, child_caret));
    active_inner_pos += child_caret;
    u32 trailing = r.below(4);
    for (u32 i = 0; i < trailing; i++) active_kids.push(lists_prop_trailing_block(s, r, next_id));
  }

  Array<const Node*> raw_kids;
  for (const NodeRef& k : active_kids) raw_kids.push(k.get());
  AttrsRef active_attrs = item_type->name == Str("task_item") ? attrs(item_type, "checked", r.chance(60)) : AttrsRef();
  NodeRef active = item_type->create_checked(active_attrs.get(), Fragment::from_array(raw_kids.slice()));
  IW_CHECK(active);
  items.push(move(active));
  caret_rel = offset + active_inner_pos;

  // Outer levels (above the innermost list) may also have sibling items after the active item.
  if (levels > 1) {
    u32 after_count = r.below(3);
    for (u32 i = 0; i < after_count; i++) items.push(lists_prop_entry(s, item_type, r, next_id));
  }

  Array<const Node*> raw_items;
  for (const NodeRef& it : items) raw_items.push(it.get());
  NodeRef list = list_type->create_checked(list_attrs.get(), Fragment::from_array(raw_items.slice()));
  IW_CHECK(list);
  return list;
}

static void lists_prop_verify_enter(const Schema* s, u32 seeds, bool allow_empty_outer) {
  for (u32 seed = 0; seed < seeds; seed++) {
    Rng r{91000u + (allow_empty_outer ? 1000u : 0u) + seed};
    u32 next_id = 0;
    i32 levels = 2 + (i32)r.below(3);  // 2..4 list levels deep
    Array<NodeRef> top;
    i32 doc_caret = 0;
    if (r.chance(40)) {
      NodeRef lead = lists_prop_textblock(s, "paragraph", r, next_id, false);
      doc_caret += lead->node_size();
      top.push(move(lead));
    }
    i32 chain_caret = 0;
    top.push(lists_prop_build_chain(s, r, next_id, levels, allow_empty_outer, chain_caret));
    doc_caret += chain_caret;
    if (r.chance(40)) top.push(lists_prop_textblock(s, "paragraph", r, next_id, false));

    Array<const Node*> raw;
    for (const NodeRef& b : top) raw.push(b.get());
    NodeRef d = s->top_node_type->create_checked(nullptr, Fragment::from_array(raw.slice()));
    REQUIRE(d && d->check() == nullptr);

    Selection sel = text_selection(d.get(), doc_caret);
    String err;
    StateRef st = state_create({.schema = s, .doc = d.get(), .selection = &sel}, &err);
    REQUIRE(st);

    const ResolvedPos& before_from = st->selection.from_pos();
    i32 outer_entry_depth = before_from.depth - 3;
    i32 outer_list_depth = before_from.depth - 4;
    const Node* outer_entry = before_from.node(outer_entry_depth);
    const NodeType* outer_entry_type = outer_entry->type;
    i32 outer_entry_idx = before_from.index(outer_list_depth);
    i32 outer_list_count = before_from.node(outer_list_depth)->child_count();
    i32 trailing_count = outer_entry->child_count() - before_from.index_after(outer_entry_depth);

    String before_text;
    lists_prop_collect_text(d.get(), before_text);

    ExecResult res = exec(split_list_item(), st);
    REQUIRE(res.ok);
    const Node* after_doc = res.state->doc.get();
    EXPECT(after_doc->check() == nullptr);

    const Selection& after_sel = res.state->selection;
    REQUIRE(after_sel.is_text() && after_sel.empty());
    REQUIRE(after_sel.head() >= 0 && after_sel.head() <= after_doc->content_size());

    String after_text;
    lists_prop_collect_text(after_doc, after_text);
    EXPECT_EQ(after_text.str(), before_text.str());

    const ResolvedPos& head = after_sel.head_pos();
    EXPECT_EQ(head.depth, outer_entry_depth + 1);
    EXPECT(head.parent()->is_textblock() && head.parent()->content_size() == 0);
    EXPECT_EQ(head.index(-1), 0);
    EXPECT(head.node(-1)->type == outer_entry_type);
    if (outer_entry_type->name == Str("task_item")) {
      EXPECT(!head.node(-1)->attr("checked").bool_or(false));
    }
    EXPECT_EQ(head.node(-1)->child_count(), 1 + trailing_count);
    EXPECT_EQ(head.index(-2), outer_entry_idx + 1);
    EXPECT_EQ(head.node(-2)->child_count(), outer_list_count + 1);
  }
}

TEST(model_plugin_list_enter_nested_property) {
  MODEL_LEAK_CHECK();
  lists_prop_verify_enter(real_schema(), 120, false);

  static const AttrSpec kStart[] = {{.name = "start", .default_value = 1}};
  static const AttrSpec kChecked[] = {{.name = "checked", .default_value = false}};
  static const AttrSpec kLevel[] = {{.name = "level", .default_value = 1}};
  static const NodeSpec kNodes[] = {
      {.name = "doc", .content = "block+"},
      {.name = "paragraph", .content = "text*", .group = "block"},
      {.name = "heading", .content = "text*", .group = "block", .attrs = {kLevel, 1}},
      {.name = "bullet_list", .content = "list_item+", .group = "block list"},
      {.name = "ordered_list", .content = "list_item+", .group = "block list", .attrs = {kStart, 1}},
      {.name = "task_list", .content = "task_item+", .group = "block list"},
      {.name = "list_item", .content = "block+", .defining = true},
      {.name = "task_item", .content = "block+", .attrs = {kChecked, 1}, .defining = true},
      {.name = "text"},
  };
  String err;
  SchemaRef block_plus = schema_create({.nodes = {kNodes, IW_COUNT(kNodes)}}, &err);
  REQUIRE(block_plus);
  lists_prop_verify_enter(block_plus.get(), 40, true);
}

// Sinking into a custom list with required attributes preserves them and resets "start" when present.
TEST(model_plugin_list_sink_required_list_attrs) {
  MODEL_LEAK_CHECK();
  static const AttrSpec kBulletAttrs[] = {{.name = "kind", .required = true, .validate = "string"}};
  static const AttrSpec kOrderedAttrs[] = {
      {.name = "kind", .required = true, .validate = "string"},
      {.name = "start", .default_value = 1, .validate = "number"},
  };
  static const NodeSpec kNodes[] = {
      {.name = "doc", .content = "block+"},
      {.name = "paragraph", .content = "text*", .group = "block"},
      {.name = "bullet_list", .content = "list_item+", .group = "block list", .attrs = {kBulletAttrs, 1}},
      {.name = "ordered_list", .content = "list_item+", .group = "block list", .attrs = {kOrderedAttrs, 2}},
      {.name = "list_item", .content = "paragraph block*", .defining = true},
      {.name = "text"},
  };
  String err;
  SchemaRef s = schema_create({.nodes = {kNodes, IW_COUNT(kNodes)}}, &err);
  REQUIRE(s);
  const NodeType* p_type = s->node_type("paragraph");
  const NodeType* li_type = s->node_type("list_item");
  const NodeType* ul_type = s->node_type("bullet_list");
  const NodeType* ol_type = s->node_type("ordered_list");

  auto make_p = [&](Str text) {
    NodeRef t = text_node(s.get(), text);
    return p_type->create_with(nullptr, t.get());
  };

  // Case 1: bullet_list with required string attr "kind" (no default).
  {
    NodeRef pa = make_p("a"), pb = make_p("b");
    NodeRef lia = li_type->create_with(nullptr, pa.get());
    NodeRef lib = li_type->create_with(nullptr, pb.get());
    const Node* items[] = {lia.get(), lib.get()};
    AttrInit init[] = {{"kind", Value::string("dash")}};
    AttrsRef ul_attrs = ul_type->compute_attrs({init, 1});
    REQUIRE(ul_attrs);
    NodeRef list = ul_type->create_checked(ul_attrs.get(), Fragment::from_array({items, 2}));
    REQUIRE(list);
    NodeRef d = s->top_node_type->create_with(nullptr, list.get());
    REQUIRE(d && d->check() == nullptr);
    Selection sel = text_selection(d.get(), 8);  // inside "b"
    StateRef st = state_create({.schema = s.get(), .doc = d.get(), .selection = &sel}, &err);
    REQUIRE(st);
    ExecResult r = exec(sink_list_item(), st);
    REQUIRE(r.ok);
    EXPECT(r.state->doc->check() == nullptr);
    const Node* outer = r.state->doc->child(0);
    REQUIRE_EQ(outer->child_count(), 1);
    const Node* host = outer->child(0);
    REQUIRE_EQ(host->child_count(), 2);
    const Node* nested = host->child(1);
    EXPECT(nested->type == ul_type);
    EXPECT_EQ(nested->attr("kind").str(), Str("dash"));
  }

  // Case 2: ordered_list with required string attr "kind" AND "start" (preserving inner list's start).
  {
    NodeRef pa = make_p("a"), pb = make_p("b"), pc = make_p("c");
    NodeRef lia = li_type->create_with(nullptr, pa.get());
    NodeRef lic = li_type->create_with(nullptr, pc.get());
    AttrInit inner_init[] = {{"kind", Value::string("roman")}, {"start", 7}};
    AttrsRef inner_attrs = ol_type->compute_attrs({inner_init, 2});
    REQUIRE(inner_attrs);
    NodeRef inner_ol = ol_type->create_with(inner_attrs.get(), lic.get());
    const Node* lib_kids[] = {pb.get(), inner_ol.get()};
    NodeRef lib = li_type->create_checked(nullptr, Fragment::from_array({lib_kids, 2}));
    const Node* items[] = {lia.get(), lib.get()};
    AttrInit outer_init[] = {{"kind", Value::string("roman")}, {"start", 4}};
    AttrsRef outer_attrs = ol_type->compute_attrs({outer_init, 2});
    REQUIRE(outer_attrs);
    NodeRef list = ol_type->create_checked(outer_attrs.get(), Fragment::from_array({items, 2}));
    REQUIRE(list);
    NodeRef d = s->top_node_type->create_with(nullptr, list.get());
    REQUIRE(d && d->check() == nullptr);
    Selection sel = text_selection(d.get(), 8);  // inside "b"
    StateRef st = state_create({.schema = s.get(), .doc = d.get(), .selection = &sel}, &err);
    REQUIRE(st);
    ExecResult r = exec(sink_list_item(), st);
    REQUIRE(r.ok);
    EXPECT(r.state->doc->check() == nullptr);
    const Node* outer = r.state->doc->child(0);
    EXPECT_EQ(outer->attr("kind").str(), Str("roman"));
    EXPECT_EQ(outer->attr("start").int_or(0), 4);
    REQUIRE_EQ(outer->child_count(), 1);
    const Node* nested = outer->child(0)->child(1);
    EXPECT(nested->type == ol_type);
    EXPECT_EQ(nested->attr("kind").str(), Str("roman"));
    EXPECT_EQ(nested->attr("start").int_or(0), 1);
    const Node* preserved = nested->child(0)->child(1);
    EXPECT(preserved->type == ol_type);
    EXPECT_EQ(preserved->attr("kind").str(), Str("roman"));
    EXPECT_EQ(preserved->attr("start").int_or(0), 7);
  }
}

// Leading-child attachment in wrap_in_list refuses cleanly when the preceding sibling is a leaf node.
TEST(model_plugin_list_wrap_after_leaf_sibling) {
  MODEL_LEAK_CHECK();
  static const NodeSpec kNodes[] = {
      {.name = "doc", .content = "block+"},
      {.name = "paragraph", .content = "text*", .group = "block"},
      {.name = "horizontal_rule", .group = "block"},
      {.name = "bullet_list", .content = "list_item+", .group = "block list"},
      {.name = "mixed_list", .content = "(horizontal_rule | list_item)+", .group = "block list"},
      {.name = "list_item", .content = "paragraph block*", .defining = true},
      {.name = "text"},
  };
  String err;
  SchemaRef s = schema_create({.nodes = {kNodes, IW_COUNT(kNodes)}}, &err);
  REQUIRE(s);
  NodeRef hr = s->node_type("horizontal_rule")->create();
  NodeRef ta = text_node(s.get(), "a");
  NodeRef pa = s->node_type("paragraph")->create_with(nullptr, ta.get());
  NodeRef item = s->node_type("list_item")->create_with(nullptr, pa.get());
  const Node* kids[] = {hr.get(), item.get()};
  NodeRef mixed = s->node_type("mixed_list")->create_checked(nullptr, Fragment::from_array({kids, 2}));
  REQUIRE(mixed);
  NodeRef d = s->top_node_type->create_with(nullptr, mixed.get());
  REQUIRE(d && d->check() == nullptr);

  // Pos 4 is inside paragraph("a"): 0:<mixed_list> 1:<hr/> 2:<li 3:<p 4:'a'.
  Selection sel = text_selection(d.get(), 4);
  StateRef st = state_create({.schema = s.get(), .doc = d.get(), .selection = &sel}, &err);
  REQUIRE(st);
  const NodeType* ul_type = s->node_type("bullet_list");
  EXPECT(!wrap_in_list(*st, nullptr, ul_type));
  bool dispatched = false;
  DispatchFn disp = [&](Transaction&) { dispatched = true; };
  EXPECT(!wrap_in_list(*st, &disp, ul_type));
  EXPECT(!dispatched);
}

// Wrapping many paragraphs into a list and attaching a multi-paragraph entry split all boundaries.
TEST(model_plugin_list_wrap_many_and_attach_multi) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  const Schema* s = real_schema();
  const NodeType* p_type = s->node_type("paragraph");
  const NodeType* ul_type = s->node_type("bullet_list");

  // 500 paragraphs wrapped into a single bullet_list with 500 items.
  {
    constexpr i32 kCount = 500;
    Array<NodeRef> paras;
    Array<const Node*> raw;
    paras.reserve(kCount);
    raw.reserve(kCount);
    for (i32 i = 0; i < kCount; i++) {
      String label;
      label.appendf("p%d", i);
      NodeRef txt = text_node(s, label.str());
      paras.push(p_type->create_with(nullptr, txt.get()));
      raw.push(paras.last().get());
    }
    NodeRef d = s->top_node_type->create_checked(nullptr, Fragment::from_array(raw.slice()));
    REQUIRE(d && d->check() == nullptr);
    Selection sel = text_selection(d.get(), 1, d->content_size() - 1);
    String err;
    StateRef st = state_create({.schema = s, .doc = d.get(), .selection = &sel}, &err);
    REQUIRE(st);
    StateRef cur = st;
    DispatchFn disp = [&](Transaction& tr) { cur = cur->apply(tr); };
    REQUIRE(wrap_in_list(*st, &disp, ul_type));
    EXPECT(cur->doc->check() == nullptr);
    REQUIRE_EQ(cur->doc->child_count(), 1);
    const Node* list = cur->doc->child(0);
    EXPECT(list->type == ul_type);
    REQUIRE_EQ(list->child_count(), kCount);
    for (i32 i = 0; i < kCount; i++) {
      String want;
      want.appendf("p%d", i);
      const Node* item = list->child(i);
      REQUIRE_EQ(item->child_count(), 1);
      EXPECT_EQ(item->child(0)->text_content().str(), want.str());
    }
  }

  // Multi-paragraph leading-child attachment into preceding list item.
  {
    Editor ed(doc(ul(li(p("a")), li(p("<a>b"), p("c"), p("d<b>")))));
    StateRef cur = ed.state;
    DispatchFn disp = [&](Transaction& tr) { cur = cur->apply(tr); };
    REQUIRE(wrap_in_list(*ed.state, &disp, ul_type));
    EXPECT(cur->doc->check() == nullptr);
    EXPECT_DOC(cur->doc.get(), doc(ul(li(p("a"), ul(li(p("b")), li(p("c")), li(p("d")))))));
  }
}

// The lists' golden corpus: random documents of lists (bullet, ordered, task; nested ones) and
// paragraphs; from every caret position and a few ranges, each of the keys and typed text lists
// handle, from the same state: the state after it. Updated for #176 M5 (seed 16 step 34 Q9 fix).
// corpus Lists: 30 seeds, 469 steps
static const char kListsCorpus[] =
    "214615a8c36c7 29d2 5d147ee23360d32ce7d594891e 6ef3 036ccc 4eb5b625307b3518fa8190e4cfc6435 86ff8c1f7e"
    "a174e0279 5d194 dac158c0a3238946b62c95ece90d02e 46341f 387b0ecd033f7 3da2605b4c7ab6c43 66a 5e8af8a 7"
    "f39761932739cfd45508178d 45a435621c8e0ee5b8f3522ba5bbd9 9ed45e1fb387e407bd00cee0527d85f783fdb a694a1"
    "62b6af1782fa10d73f038c8d1d5c7b65 55a698a0966571b023bf53b75a8355388f4 065cc97e47 7fc4598a097855f97eff"
    "649 29 44e7c53124f1 6e3 16067d7 25d1c31f68a fec 3588 021eeda757f3da2d9ecfe9b f3e06339d1b8067d84642";
static const u64 kListsCorpusTotal = 0xc60f03aed71ee2e2ull;

static NodeRef lists_corpus_paragraph(const Schema* s, Rng& r) {
  static const Str texts[] = {"", "a", "bc", "x y", "-", "1.", "[ ]", "*", ">", "**b*", "#"};
  Str t = texts[r.below(IW_COUNT(texts))];
  NodeRef text = t.len() ? text_node(s, t) : NodeRef();
  const Node* kids[] = {text.get()};
  NodeRef n = s->node_type("paragraph")->create_checked(nullptr, Fragment::from_array({kids, text ? 1u : 0u}));
  IW_CHECK(n);
  return n;
}

static NodeRef lists_corpus_list(const Schema* s, Rng& r, i32 depth) {
  u32 kind = r.below(3);
  const NodeType* list = s->node_type(kind == 0 ? Str("bullet_list") : kind == 1 ? Str("ordered_list") : Str("task_list"));
  const NodeType* item = s->node_type(kind == 2 ? Str("task_item") : Str("list_item"));
  AttrsRef list_attrs;
  if (kind == 1 && r.chance(30)) list_attrs = attrs(list, "start", 3);
  Array<NodeRef> items;
  for (u32 n = 1 + r.below(3); n > 0; n--) {
    Array<NodeRef> kids;
    kids.push(lists_corpus_paragraph(s, r));
    if (depth < 1 && r.chance(30)) kids.push(lists_corpus_list(s, r, depth + 1));
    else if (r.chance(15)) kids.push(lists_corpus_paragraph(s, r));
    AttrsRef item_attrs;
    if (kind == 2) item_attrs = attrs(item, "checked", r.chance(50));
    Array<const Node*> raw;
    for (const NodeRef& k : kids) raw.push(k.get());
    NodeRef it = item->create_checked(item_attrs.get(), Fragment::from_array(raw.slice()));
    IW_CHECK(it);
    items.push(move(it));
  }
  Array<const Node*> raw;
  for (const NodeRef& k : items) raw.push(k.get());
  NodeRef n = list->create_checked(list_attrs.get(), Fragment::from_array(raw.slice()));
  IW_CHECK(n);
  return n;
}

static NodeRef lists_corpus_doc(const Schema* s, Rng& r) {
  Array<NodeRef> blocks;
  for (u32 n = 1 + r.below(3); n > 0; n--) {
    if (r.chance(70)) blocks.push(lists_corpus_list(s, r, 0));
    else blocks.push(lists_corpus_paragraph(s, r));
  }
  Array<const Node*> raw;
  for (const NodeRef& b : blocks) raw.push(b.get());
  NodeRef d = s->top_node_type->create_checked(nullptr, Fragment::from_array(raw.slice()));
  IW_CHECK(d && d->check() == nullptr);
  return d;
}

TEST(model_plugin_lists_corpus) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  const Schema* s = real_schema();
  Array<PluginRef> plugins;
  real_plugins(plugins);
  static const char* const kActions[] = {"Enter",
                                         "Backspace",
                                         "Delete",
                                         "Tab",
                                         "Shift-Tab",
                                         "Mod-Shift-8",
                                         "Mod-Shift-7",
                                         "Mod-Shift-9",
                                         "Mod-Enter",
                                         "type space",
                                         "type space, Backspace",
                                         "type *",
                                         "type *, Backspace",
                                         "type space, Mod-z",
                                         "Enter, Enter"};
  Corpus corpus("Lists", kListsCorpus, kListsCorpusTotal, __FILE__, __LINE__);
  String data;
  Array<Selection> sels;
  for (u32 seed = 0; seed < 30; seed++) {
    corpus.begin_seed();
    Rng r{7000 + seed};
    NodeRef d = lists_corpus_doc(s, r);
    sels.clear();
    caret_positions(d.get(), sels);
    u32 carets = sels.len;
    for (u32 i = 0; i < 3 && carets > 1; i++) {
      i32 anchor = sels[r.below(carets)].head();
      i32 head = sels[r.below(carets)].head();
      if (anchor != head) sels.push(text_selection(d.get(), anchor, head));
    }
    for (const Selection& sel : sels) {
      StateRef st = state_create({.schema = s, .doc = d.get(), .selection = &sel, .plugins = plugins.slice()});
      REQUIRE(st);
      data.clear();
      for (u32 a = 0; a < IW_COUNT(kActions); a++) {
        Editor ed(st);
        bool handled = true;
        switch (a) {
          case 0: handled = ed.key(Key::Enter); break;
          case 1: handled = ed.key(Key::Backspace); break;
          case 2: handled = ed.key(Key::Delete); break;
          case 3: handled = ed.key(Key::Tab); break;
          case 4: handled = ed.key(Key::Tab, ModShift); break;
          case 5: handled = ed.key(Key::Num8, kModKey | ModShift); break;
          case 6: handled = ed.key(Key::Num7, kModKey | ModShift); break;
          case 7: handled = ed.key(Key::Num9, kModKey | ModShift); break;
          case 8: handled = ed.key(Key::Enter, kModKey); break;
          case 9: ed.type(" "); break;
          case 10:
            ed.type(" ");
            handled = ed.key(Key::Backspace);
            break;
          case 11: ed.type("*"); break;
          case 12:
            ed.type("*");
            handled = ed.key(Key::Backspace);
            break;
          case 13:
            ed.type(" ");
            handled = ed.key(Key::Z, kModKey);
            break;
          default:
            ed.key(Key::Enter);
            handled = ed.key(Key::Enter);
            break;
        }
        data.appendf("%s %d ", kActions[a], handled);
        corpus_state(data, *ed.state, d.get());
      }
      corpus.add(data.str(), [&](String& out) {
        String ds = d->to_string();
        out.appendf("doc %s, selection ", ds.c_str());
        sel.append_string(out);
        out.appendf(":\n%s", data.c_str());
      });
    }
    corpus.end_seed();
  }
  corpus.finish();
}

// ------------------------------------------------------------------------------------------
// Toggles (toggle.test.ts) and callouts

// plugins/toggle-callout/test/toggle.test.ts: a new toggle gets an empty body, and Enter at the
// summary end moves into it.
TEST(model_plugin_toggle_test_ts) {
  MODEL_LEAK_CHECK();
  static const NodeSpec nodes[] = {
      {.name = "doc", .content = "block+"},
      {.name = "paragraph", .content = "text*", .group = "block"},
      {.name = "text"},
  };
  PluginSpec schema_spec;
  schema_spec.schema.nodes = {nodes, IW_COUNT(nodes)};
  PluginRef plugins[] = {plugin_create(schema_spec), toggle_plugin()};
  String err;
  StateRef base = state_create({.plugins = {plugins, 2}}, &err);
  REQUIRE(base);
  const Schema* schema = base->schema();
  NodeRef text = text_node(schema, "Sum");
  NodeRef para = schema->node_type("paragraph")->create_with(nullptr, text.get());
  NodeRef d = schema->node_type("doc")->create_with(nullptr, para.get());
  Selection sel = text_selection(d.get(), 4);
  StateRef state = state_create({.doc = d.get(), .selection = &sel, .plugins = {plugins, 2}}, &err);
  REQUIRE(state);
  ExecResult r = exec(insert_toggle(), state);
  REQUIRE(r.ok);
  state = r.state;
  EXPECT_EQ(node_json(state->doc.get()).str(),
            Str(R"({"type":"doc","content":[{"type":"toggle","attrs":{"open":true},"content":[{"type":"toggle_summary","content":[{"type":"text","text":"Sum"}]},{"type":"paragraph"}]}]})"));
  // The caret is at the summary end (after "Sum").
  EXPECT_EQ(state->selection.head(), 5);
  NodeRef before = state->doc;
  r = exec(enter_in_summary(), state);
  REQUIRE(r.ok);
  state = r.state;
  EXPECT(state->doc->eq(before.get()));  // no second body paragraph
  EXPECT_EQ(state->selection.head_pos().parent()->type->name, Str("paragraph"));
  EXPECT_EQ(state->selection.head(), 7);
}

TEST(model_plugin_toggle_editing) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("<a>")));
    ed.type(">> x");
    EXPECT_EDITOR(ed, doc(tog(true, summary("x"), p())));
    EXPECT_HEADS(ed.state, 3);
  }
  struct Case {
    Tagged before;
    Key key;
    u8 mods;
    Tagged after;
    i32 head;
  };
  Case cases[] = {
      // Enter in the summary: the text after the caret starts the body.
      {doc(tog(true, summary("ab<a>cd"), p("body"))), Key::Enter, 0, doc(tog(true, summary("ab"), p("cd"), p("body"))), 6},
      // An empty toggle turns back into paragraphs.
      {doc(tog(true, summary("<a>"), p())), Key::Enter, 0, doc(p(), p()), 1},
      // Backspace at the summary start unwraps.
      {doc(tog(true, summary("<a>ab"), p("c"))), Key::Backspace, 0, doc(p("ab"), p("c")), 1},
      // Enter in a closed toggle's summary opens it.
      {doc(tog(false, summary("s<a>"), p("b"))), Key::Enter, 0, doc(tog(true, summary("s"), p(), p("b"))), 5},
      // Closed: Backspace after the toggle joins the summary, Delete at its end pulls the next block.
      {doc(tog(false, summary("s"), p("hidden")), p("<a>x")), Key::Backspace, 0, doc(tog(false, summary("sx"), p("hidden"))), 3},
      {doc(tog(false, summary("s<a>"), p("hidden")), p("x")), Key::Delete, 0, doc(tog(false, summary("sx"), p("hidden"))), 4},
      {doc(tog(false, summary("s<a>"), p("hidden"))), Key::Delete, 0, doc(tog(false, summary("s"), p("hidden"))), 3},
      // Mod-Enter in the summary opens and closes.
      {doc(tog(true, summary("s<a>"), p("b"))), Key::Enter, kModKey, doc(tog(false, summary("s"), p("b"))), 3},
  };
  for (Case& c : cases) {
    Editor ed(c.before);
    EXPECT(ed.key(c.key, c.mods));
    EXPECT_EDITOR(ed, c.after);
    EXPECT_HEADS(ed.state, c.head);
  }
  {
    // Delete at a closed summary end selects a selectable node after it.
    Editor ed(doc(tog(false, summary("s<a>"), p("hidden")), img()));
    EXPECT(ed.key(Key::Delete));
    EXPECT_SEL(ed.sel(), "Node", 13);
  }
  {
    // A node selection or another block is replaced by an empty toggle.
    Tagged d = doc(p("x"), img());
    Selection s = node_selection(d.get(), 3);
    Editor ed(d, &s);
    EXPECT(ed.run(insert_toggle()));
    EXPECT_EDITOR(ed, doc(p("x"), tog(true, summary(), p())));
  }
}

TEST(model_plugin_toggle_hidden_selection) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  // toggle 0, summary 1, "s" 2..3, body p 4 (content 5..11), toggle end 13, "after" from 14.
  Tagged d = doc(tog(false, summary("s"), p("hidden")), p("<a>after"));
  {
    // Moving back into the hidden body lands at the summary end.
    Editor ed(d);
    Transaction tr = ed.state->tr();
    tr.set_selection(text_selection(ed.doc(), 6));
    ed.dispatch(&ed, tr);
    EXPECT_HEADS(ed.state, 3);
  }
  {
    // Moving forward into it goes past the toggle.
    Editor ed(d);
    Transaction tr = ed.state->tr();
    tr.set_selection(text_selection(ed.doc(), 2));
    ed.dispatch(&ed, tr);
    Transaction tr2 = ed.state->tr();
    tr2.set_selection(text_selection(ed.doc(), 6));
    ed.dispatch(&ed, tr2);
    EXPECT_HEADS(ed.state, 14);
  }
  {
    // Closing a toggle around the caret moves it to the summary.
    Editor ed(doc(tog(true, summary("s"), p("b<a>"))));
    EXPECT(ed.run(toggle_open()));
    EXPECT_EDITOR(ed, doc(tog(false, summary("s"), p("b"))));
    EXPECT_HEADS(ed.state, 3);
    EXPECT(ed.run(toggle_open(0)));
    EXPECT_EDITOR(ed, doc(tog(true, summary("s"), p("b"))));
  }
  {
    // A selection whose anchor is hidden collapses.
    Editor ed(doc(tog(true, summary("s"), p("hidden")), p("after")));
    Transaction tr = ed.state->tr();
    tr.set_selection(text_selection(ed.doc(), 6, 16));
    ed.dispatch(&ed, tr);
    EXPECT(ed.run(toggle_open(0)));
    EXPECT(ed.sel().empty());
    EXPECT_HEADS(ed.state, 16);
  }
}

TEST(model_plugin_callouts) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  EXPECT_EQ(callout_variant("TIP"), Str("success"));
  EXPECT_EQ(callout_variant(" danger "), Str("error"));
  EXPECT_EQ(callout_variant("Note"), Str("note"));
  EXPECT(!callout_variant("foo").len());
  {
    Editor ed(doc(p("<a>")));
    ed.type(":::tip x");
    EXPECT_EDITOR(ed, doc(callout("success", p("x"))));
  }
  {
    // GitHub alerts: in a quote, or typed in one go.
    Editor ed(doc(p("<a>")));
    ed.type("> [!WARNING] x");
    EXPECT_EDITOR(ed, doc(callout("warning", p("x"))));
    Editor ed2(doc(p("<a>")));
    ed2.type(">[!caution] y");
    EXPECT_EDITOR(ed2, doc(callout("error", p("y"))));
  }
  {
    Editor ed(doc(p("<a>")));
    ed.type(":::nope ");
    EXPECT_EDITOR(ed, doc(p(":::nope ")));
  }
  {
    Editor ed(doc(p("a<a>")));
    EXPECT(ed.run(set_callout("warning")));
    EXPECT_EDITOR(ed, doc(callout("warning", p("a"))));
    EXPECT(ed.run(set_callout("danger", "\U0001F525")));
    const Node* c = ed.doc()->first_child();
    EXPECT_EQ(c->attr("variant").str(), Str("error"));
    EXPECT_EQ(c->attr("icon").str(), Str("\U0001F525"));
    EXPECT(ed.run(set_callout("note", "")));
    EXPECT(ed.doc()->first_child()->attr("icon").is_null());
    EXPECT(ed.run(cycle_callout(0)));
    EXPECT_EQ(ed.doc()->first_child()->attr("variant").str(), Str("info"));
    EXPECT(ed.run(cycle_callout(0, -1)));
    EXPECT(ed.run(cycle_callout(0, -1)));
    EXPECT_EQ(ed.doc()->first_child()->attr("variant").str(), Str("error"));
    EXPECT(!ed.can(cycle_callout(1)));
    EXPECT(ed.run(unset_callout()));
    EXPECT_EDITOR(ed, doc(p("a")));
    EXPECT(!ed.can(unset_callout()));
  }
}

// ------------------------------------------------------------------------------------------
// Links

static String sanitized(Str href, Slice<const Str> protocols = {}) {
  String out;
  return sanitize_href(href, protocols, &out) ? move(out) : String(Str("<blocked>"));
}

static String autolinked(Str word) {
  String out;
  return autolink_href(word, &out) ? move(out) : String(Str("<none>"));
}

TEST(model_plugin_link_urls) {
  EXPECT_EQ(url_scheme("HTTPS://x").str(), Str("https"));
  EXPECT_EQ(url_scheme("java\tscript:alert(1)").str(), Str("javascript"));
  EXPECT_EQ(url_scheme(" \x01mailto:a@b.co").str(), Str("mailto"));
  EXPECT_EQ(url_scheme("/rel/x:y").str(), Str(""));
  EXPECT_EQ(url_scheme("1ab:").str(), Str(""));

  EXPECT_EQ(sanitized("javascript:alert(1)").str(), Str("<blocked>"));
  EXPECT_EQ(sanitized(" JaVa\nScRiPt:x").str(), Str("<blocked>"));
  EXPECT_EQ(sanitized("file:///etc/passwd").str(), Str("<blocked>"));
  EXPECT_EQ(sanitized("  https://a.b/c ").str(), Str("https://a.b/c"));
  EXPECT_EQ(sanitized("data:image/PNG;base64,AA").str(), Str("data:image/PNG;base64,AA"));
  EXPECT_EQ(sanitized("data:text/html,<b>").str(), Str("<blocked>"));
  EXPECT_EQ(sanitized("obsidian://open").str(), Str("<blocked>"));
  const Str extra[] = {"Obsidian:"};
  EXPECT_EQ(sanitized("obsidian://open", {extra, 1}).str(), Str("obsidian://open"));
  EXPECT_EQ(sanitized("#frag").str(), Str("#frag"));
  EXPECT_EQ(sanitized(" \t").str(), Str("<blocked>"));

  EXPECT_EQ(normalize_href("example.com").str(), Str("https://example.com"));
  EXPECT_EQ(normalize_href(" a@b.co ").str(), Str("mailto:a@b.co"));
  EXPECT_EQ(normalize_href("localhost:3000/x").str(), Str("https://localhost:3000/x"));
  EXPECT_EQ(normalize_href("localhost").str(), Str("https://localhost"));
  EXPECT_EQ(normalize_href("host:8080").str(), Str("https://host:8080"));
  EXPECT_EQ(normalize_href("/path").str(), Str("/path"));
  EXPECT_EQ(normalize_href("../up").str(), Str("../up"));
  EXPECT_EQ(normalize_href("mailto:x@y.z").str(), Str("mailto:x@y.z"));
  EXPECT_EQ(normalize_href("word").str(), Str("word"));
  EXPECT_EQ(normalize_href(".hidden").str(), Str(".hidden"));
  EXPECT_EQ(normalize_href("a.b/c").str(), Str("https://a.b/c"));

  EXPECT_EQ(trim_url("example.com."), Str("example.com"));
  EXPECT_EQ(trim_url("example.com)"), Str("example.com"));
  EXPECT_EQ(trim_url("en.wikipedia.org/wiki/Foo_(bar)"), Str("en.wikipedia.org/wiki/Foo_(bar)"));
  EXPECT_EQ(trim_url("x.com/!?\"'"), Str("x.com/"));

  EXPECT_EQ(autolinked("https://example.com/a?b=1").str(), Str("https://example.com/a?b=1"));
  EXPECT_EQ(autolinked("HTTP://localhost:3000/x").str(), Str("HTTP://localhost:3000/x"));
  EXPECT_EQ(autolinked("https://intranet/x").str(), Str("<none>"));
  EXPECT_EQ(autolinked("https://user@site.org").str(), Str("https://user@site.org"));
  EXPECT_EQ(autolinked("http://a.b:99999").str(), Str("<none>"));
  EXPECT_EQ(autolinked("http://").str(), Str("<none>"));
  EXPECT_EQ(autolinked("www.example.com").str(), Str("https://www.example.com"));
  EXPECT_EQ(autolinked("www.x").str(), Str("<none>"));
  EXPECT_EQ(autolinked("example.com").str(), Str("https://example.com"));
  EXPECT_EQ(autolinked("x.io/path?q=1#h").str(), Str("https://x.io/path?q=1#h"));
  EXPECT_EQ(autolinked("README.md").str(), Str("<none>"));
  EXPECT_EQ(autolinked("a@b.co").str(), Str("mailto:a@b.co"));
  EXPECT_EQ(autolinked("mailto:a@b.co").str(), Str("mailto:a@b.co"));
  EXPECT_EQ(autolinked("a@b").str(), Str("<none>"));
  EXPECT_EQ(autolinked("1.2.3.4").str(), Str("<none>"));
  EXPECT_EQ(autolinked("abc").str(), Str("<none>"));
  EXPECT_EQ(autolinked("-x.com").str(), Str("<none>"));

  EXPECT_EQ(display_url("https://www.example.com/").str(), Str("example.com"));
  EXPECT_EQ(display_url("mailto:a@b.co").str(), Str("a@b.co"));
  String long_url("https://example.com/");
  for (u32 i = 0; i < 60; i++) long_url.append(i % 10 == 0 ? Str("\u00E9") : Str("a"));
  String shown = display_url(long_url.str());
  usize cps = 0;
  for (char c : shown.str()) cps += ((u8)c & 0xC0) != 0x80;
  EXPECT_EQ(cps, (usize)48);
  EXPECT(find(shown.str(), Str("\u2026")) == 31);  // 29 code points, two of them 2 bytes
}

TEST(model_plugin_link_commands) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("a <a>text<b> b")));
    DispatchFn d = [&ed](Transaction& tr) { ed.dispatch(&ed, tr); };
    EXPECT(!set_link(*ed.state, &d, {.href = "javascript:alert(1)"}));
    EXPECT(set_link(*ed.state, &d, {.href = " https://x.org "}));
    EXPECT_EDITOR(ed, doc(p("a ", link("https://x.org", "text"), " b")));
    EXPECT(active_link(*ed.state));
    // At a caret inside the link, set_link updates the whole link and unset_link removes it.
    Transaction tr = ed.state->tr();
    tr.set_selection(text_selection(ed.doc(), 5));
    ed.dispatch(&ed, tr);
    LinkRange r;
    EXPECT(link_at_caret(*ed.state, &r));
    EXPECT(r.from == 3 && r.to == 7);
    EXPECT(set_link(*ed.state, &d, {.href = "https://y.org"}));
    EXPECT_EDITOR(ed, doc(p("a ", link("https://y.org", "text"), " b")));
    EXPECT(ed.run(unset_link()));
    EXPECT_EDITOR(ed, doc(p("a text b")));
    EXPECT(!ed.can(unset_link()));
  }
  {
    // At the edges of a link the caret is not in it (links are not inclusive).
    Editor ed(doc(p(link("https://x.org", "<a>ab"), "<b>")));
    LinkRange r;
    Transaction tr = ed.state->tr();
    tr.set_selection(text_selection(ed.doc(), 1));
    ed.dispatch(&ed, tr);
    EXPECT(!link_at_caret(*ed.state, &r));
    EXPECT(link_range_at(*ed.state, 1, &r) && r.from == 1 && r.to == 3);
    EXPECT(link_range_at(*ed.state, 3, &r) && r.from == 1 && r.to == 3);
  }
  {
    // toggle_link unlinks a selection that has a link, else links it.
    Editor ed(doc(p("<a>ab", link("https://x.org", "cd"), "<b>")));
    DispatchFn d = [&ed](Transaction& tr) { ed.dispatch(&ed, tr); };
    EXPECT(toggle_link(*ed.state, &d, {.href = "https://z.org"}));
    EXPECT_EDITOR(ed, doc(p("abcd")));
    EXPECT(toggle_link(*ed.state, &d, {.href = "https://z.org", .title = "Z"}));
    const Node* text = ed.doc()->first_child()->first_child();
    EXPECT_EQ(text->marks->count, 1u);
    EXPECT_EQ((*text->marks)[0]->attr("title").str(), Str("Z"));
  }
  {
    // The link editor's state follows the document.
    Editor ed(doc(p("x <a>ab<b>")));
    EXPECT(!ed.can(close_link_editor()));
    EXPECT(ed.key(Key::K, kModKey));
    const LinkState* s = link_state(*ed.state);
    REQUIRE(s && s->editing);
    EXPECT(s->from == 3 && s->to == 5);
    Transaction tr = ed.state->tr();
    tr.insert_text("zz", 1, 1);
    ed.dispatch(&ed, tr);
    s = link_state(*ed.state);
    EXPECT(s->editing && s->from == 5 && s->to == 7);
    EXPECT(ed.run(close_link_editor()));
    EXPECT(!link_state(*ed.state)->editing);
    Editor code(doc(pre("a<a>")));
    EXPECT(!code.can(open_link_editor()));
  }
}

TEST(model_plugin_autolink) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("<a>")));
    ed.type("see example.com now");
    EXPECT_EDITOR(ed, doc(p("see ", link("https://example.com", "example.com"), " now")));
  }
  {
    // Closing punctuation triggers; trailing punctuation is not part of the link.
    Editor ed(doc(p("<a>")));
    ed.type("(www.x.org/a_(b)).");
    EXPECT_EDITOR(ed, doc(p("(", link("https://www.x.org/a_(b)", "www.x.org/a_(b)"), ").")));
  }
  {
    // A link made at ')' mid-URL is replaced by the longer one.
    Editor ed(doc(p("<a>")));
    ed.type("x.io/a)b ");
    EXPECT_EDITOR(ed, doc(p(link("https://x.io/a)b", "x.io/a)b"), " ")));
  }
  {
    Editor ed(doc(p("mail a@b.co<a>")));
    EXPECT(ed.key(Key::Enter));
    EXPECT_EDITOR(ed, doc(p("mail ", link("mailto:a@b.co", "a@b.co")), p()));
  }
  {
    // Not in code, and not over a link the user made.
    Editor ed(doc(p(code("x<a>"))));
    ed.type("example.com ");
    EXPECT_EDITOR(ed, doc(p(code("xexample.com "))));
    Editor user(doc(p(link("https://other.org", "example.com"), "<a>")));
    user.type(" ");
    EXPECT_EDITOR(user, doc(p(link("https://other.org", "example.com"), " ")));
    Editor block(doc(pre("<a>")));
    block.type("example.com ");
    EXPECT_EDITOR(block, doc(pre("example.com ")));
  }
  {
    // Markdown links.
    Editor ed(doc(p("<a>")));
    ed.type("a [text](example.com) b");
    EXPECT_EDITOR(ed, doc(p("a ", link("https://example.com", "text"), " b")));
    Editor bad(doc(p("<a>")));
    bad.type("[x](javascript:alert)");
    EXPECT_EDITOR(bad, doc(p("[x](javascript:alert)")));
  }
}

TEST(model_plugin_link_paste) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    Editor ed(doc(p("a <a>text<b> b")));
    Transaction tr;
    EXPECT(link_on_paste(*ed.state, " https://x.org ", &tr));
    ed.dispatch(&ed, tr);
    EXPECT_EDITOR(ed, doc(p("a ", link("https://x.org", "text"), " b")));
  }
  {
    Editor ed(doc(p(strong("a<a>"))));
    Transaction tr;
    EXPECT(link_on_paste(*ed.state, "example.com", &tr));
    ed.dispatch(&ed, tr);
    MarkRef l = mt("link")->create(attrs(mt("link"), "href", "https://example.com").get());
    EXPECT_EDITOR(ed, doc(p(strong("a", marked(l.get(), "example.com")))));
    EXPECT_HEADS(ed.state, 13);
  }
  {
    Editor ed(doc(p("<a>")));
    Transaction tr;
    EXPECT(!link_on_paste(*ed.state, "two words.com", &tr));
    EXPECT(!link_on_paste(*ed.state, "javascript:alert(1)", &tr));
    EXPECT(!link_on_paste(*ed.state, "custom://thing", &tr));  // not an allowed scheme
    EXPECT(link_on_paste(*ed.state, "https://intranet/x", &tr));
    Editor code(doc(pre("<a>")));
    EXPECT(!link_on_paste(*code.state, "example.com", &tr));
    Editor across(doc(p("<a>a"), p("b<b>")));
    EXPECT(!link_on_paste(*across.state, "example.com", &tr));
  }
}

}  // namespace iw::test_model