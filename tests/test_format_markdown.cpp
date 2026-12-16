// Markdown format (port of inkwell-ts packages/format-markdown/test/markdown.test.ts plus the C++
// additions): round trips through the real plugins' contributions, JSON fallbacks, plugin syntax
// switched off, pasting helpers.
#include "model_plugins.h"
#include "format/markdown_format.h"
#include "model/serialize.h"
#include "text/syntax.h"

namespace iw::test_model {

using format::Decoded;
using format::Encoded;
using format::kMarkdownFormat;

// The real plugins and a state over them (markdown contributions come with the configuration).
struct MdFixture {
  Array<PluginRef> plugins;
  StateRef state;
  MdFixture() {
    real_plugins(plugins, false);
    String err;
    state = state_create({.schema = real_schema(), .plugins = plugins.slice()}, &err);
    if (!state) IW_PANIC("markdown fixture: %s", err.c_str());
  }
  format::Codec* codec() const { return format::codec_for(state->config.get(), &kMarkdownFormat); }
  NodeRef doc(Str content) const {
    String json("{\"type\":\"doc\",\"content\":[");
    json.append(content);
    json.append("]}");
    const char* err = nullptr;
    NodeRef d = node_from_json_text(real_schema(), json.str(), &err);
    if (!d) IW_PANIC("markdown fixture doc: %s", err ? err : "?");
    return d;
  }
};

static bool md_line(Str text, Str line) {
  for (usize i = 0; i <= text.len();) {
    isize nl = find(text, '\n', i);
    usize end = nl < 0 ? text.len() : (usize)nl;
    if (sub(text, i, end - i) == line) return true;
    if (nl < 0) return false;
    i = end + 1;
  }
  return false;
}

static void md_print_losses(Slice<const format::Loss> losses) {
  for (const format::Loss& l : losses) log_info("loss: %s: %s (%s)", l.type.c_str(), l.reason.c_str(), l.fallback.c_str());
}

// ------------------------------------------------------------------------------------------
// Ported from markdown.test.ts

TEST(format_markdown_every_node_and_mark_round_trips) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  NodeRef d = f.doc(
      R"({"type":"heading","attrs":{"level":2},"content":[{"type":"text","text":"Title "},{"type":"text","text":"bold","marks":[{"type":"strong"}]}]},)"
      R"({"type":"paragraph","content":[{"type":"text","text":"\u00a0lead "},{"type":"text","text":"em","marks":[{"type":"em"}]},)"
      R"({"type":"text","text":"s","marks":[{"type":"strike"}]},{"type":"text","text":"c`d","marks":[{"type":"code"}]},)"
      R"({"type":"text","text":"h","marks":[{"type":"highlight"}]},{"type":"text","text":"2","marks":[{"type":"subscript"}]},)"
      R"({"type":"text","text":"3","marks":[{"type":"superscript"}]},{"type":"text","text":"u","marks":[{"type":"underline"}]},)"
      R"({"type":"text","text":" link ","marks":[{"type":"link","attrs":{"href":"https://example.com/a b","title":"T","target":null}}]}]},)"
      R"({"type":"paragraph","content":[{"type":"text","text":"a","marks":[{"type":"strong"}]},{"type":"text","text":"b","marks":[{"type":"strong"},{"type":"em"}]},)"
      R"({"type":"text","text":"c","marks":[{"type":"em"}]},{"type":"text","text":" "},{"type":"text","text":"x","marks":[{"type":"em"}]},)"
      R"({"type":"text","text":" ","marks":[{"type":"strong"}]},{"type":"text","text":"y"}]},)"
      R"({"type":"paragraph","content":[{"type":"text","text":"a"},{"type":"hard_break"},{"type":"text","text":" b "},)"
      R"({"type":"mention","attrs":{"id":"u 1","label":"Ann","char":"@","kind":"user"}}]},)"
      R"({"type":"blockquote","content":[{"type":"paragraph","content":[{"type":"text","text":"quote"}]},)"
      R"({"type":"blockquote","content":[{"type":"paragraph","content":[{"type":"text","text":"inner"}]}]}]},)"
      R"({"type":"horizontal_rule"},)"
      R"({"type":"code_block","attrs":{"language":"javascript"},"content":[{"type":"text","text":"let x = 1;\n\n```\n  y"}]},)"
      R"({"type":"bullet_list","content":[{"type":"list_item","content":[{"type":"paragraph","content":[{"type":"text","text":"one"}]}]},)"
      R"({"type":"list_item","content":[{"type":"paragraph","content":[{"type":"text","text":"two"}]},{"type":"ordered_list","attrs":{"start":3},)"
      R"("content":[{"type":"list_item","content":[{"type":"paragraph","content":[{"type":"text","text":"three"}]}]}]}]}]},)"
      R"({"type":"task_list","content":[{"type":"task_item","attrs":{"checked":true},"content":[{"type":"paragraph","content":[{"type":"text","text":"done"}]}]},)"
      R"({"type":"task_item","attrs":{"checked":false},"content":[{"type":"paragraph","content":[{"type":"text","text":"[x] todo"}]}]}]},)"
      R"({"type":"image","attrs":{"src":"a.png","alt":"A [b]","title":null,"width":200,"align":"center","id":null}},)"
      R"({"type":"attachment","attrs":{"href":"f.pdf","name":"File.pdf","size":1234,"mime":"application/pdf","id":null}},)"
      R"({"type":"callout","attrs":{"variant":"warning","icon":null},"content":[{"type":"paragraph","content":[{"type":"text","text":"careful"}]}]},)"
      R"({"type":"toggle","attrs":{"open":true},"content":[{"type":"toggle_summary","content":[{"type":"text","text":"sum"}]},)"
      R"({"type":"paragraph","content":[{"type":"text","text":"body"}]}]},)"
      R"({"type":"table","content":[{"type":"table_row","content":[{"type":"table_header","content":[{"type":"paragraph","content":[{"type":"text","text":"h|1"}]}]},)"
      R"({"type":"table_header","content":[{"type":"paragraph","content":[{"type":"text","text":"h2","marks":[{"type":"strong"}]}]}]}]},)"
      R"({"type":"table_row","content":[{"type":"table_cell","content":[{"type":"paragraph","content":[{"type":"text","text":"c1"}]}]},)"
      R"({"type":"table_cell","content":[{"type":"paragraph"}]}]}]},)"
      R"({"type":"paragraph","content":[{"type":"text","text":"# not a heading, 1. not a list, *not em*, | pipes |, <b>, &amp;"}]})");
  format::Codec* codec = f.codec();
  Encoded e = codec->encode(d.get());
  md_print_losses(e.losses.slice());
  EXPECT_EQ(e.losses.len, 0u);
  Decoded back = codec->decode(e.data.str());
  md_print_losses(back.losses.slice());
  EXPECT_EQ(back.losses.len, 0u);
  EXPECTF(back.doc->eq(d.get()), "markdown:\n%s\nback: %s", e.data.c_str(), back.doc->to_string().c_str());
  Encoded again = codec->encode(back.doc.get());
  EXPECT(again.data.str() == e.data.str());
  Str md = e.data.str();
  EXPECTF(md_line(md, "## Title **bold**"), "%s", e.data.c_str());
  EXPECT(md_line(md, "> [!warning]"));
  EXPECT(md_line(md, "- [x] done") || md_line(md, "* [x] done"));
  EXPECT(md_line(md, "<details open>"));
  EXPECT(find(md, "```inkwell") < 0 && find(md, "data-inkwell") < 0);
}

TEST(format_markdown_table_in_a_cell_falls_back_to_html) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  NodeRef d = f.doc(
      R"({"type":"table","content":[{"type":"table_row","content":[{"type":"table_header","content":[)"
      R"({"type":"table","content":[{"type":"table_row","content":[{"type":"table_header","content":[{"type":"paragraph","content":[{"type":"text","text":"in"}]}]}]}]}]}]}]})");
  Encoded e = f.codec()->encode(d.get());
  // The outer table has no markdown form; its toDOM markup is an HTML block that reads back.
  EXPECTF(starts_with(e.data.str(), "<table") && find(e.data.str(), '\n') < 0, "%s", e.data.c_str());
  REQUIRE_EQ(e.losses.len, 1u);
  EXPECT_EQ(e.losses[0].type.str(), "table");
  EXPECT_EQ(e.losses[0].fallback.str(), "html");
  EXPECT_EQ(e.losses[0].reason.str(), "Not representable in markdown, written as HTML");
  EXPECT_DOC(f.codec()->decode(e.data.str()).doc, d);
}

TEST(format_markdown_tables_come_from_the_tables_plugin) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  NodeRef d = f.doc(
      R"({"type":"table","content":[{"type":"table_row","content":[{"type":"table_header","content":[{"type":"paragraph","content":[{"type":"text","text":"h1"}]}]}]},)"
      R"({"type":"table_row","content":[{"type":"table_cell","content":[{"type":"paragraph","content":[{"type":"text","text":"c1"}]}]}]}]})");
  EXPECT_EQ(f.codec()->encode(d.get()).data.str(), "| h1 |\n| --- |\n| c1 |");
  Decoded parsed = f.codec()->decode("| h1 |\n| --- |\n| c1 |");
  EXPECT_EQ(parsed.doc->first_child()->type->name, "table");
  // The same plugin with its markdown contribution taken away (the original keeps owning its data).
  Array<PluginRef> originals;
  real_plugins(originals, false);
  Array<PluginRef> plugins;
  for (const PluginRef& p : originals) {
    if (p->spec.name != Str("tables")) {
      plugins.push(p);
      continue;
    }
    PluginSpec spec = p->spec;
    spec.extensions = {};
    spec.destroy_data = nullptr;
    plugins.push(plugin_create(spec));
  }
  StateRef without = state_create({.schema = real_schema(), .plugins = plugins.slice()});
  REQUIRE(without);
  Encoded e = format::codec_for(without->config.get(), &kMarkdownFormat)->encode(d.get());
  EXPECT(starts_with(e.data.str(), "<table"));
  REQUIRE(e.losses.len >= 1);
  EXPECT_EQ(e.losses[0].fallback.str(), "html");
  EXPECT_EQ(e.losses[0].reason.str(), "No markdown syntax, written as HTML");
  EXPECT_DOC(format::codec_for(without->config.get(), &kMarkdownFormat)->decode(e.data.str()).doc, d);
}

TEST(format_markdown_inline_nodes_without_syntax_use_a_json_span) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  NodeRef d = f.doc(
      R"({"type":"paragraph","content":[{"type":"text","text":"a "},{"type":"mention","attrs":{"id":"","label":"x","char":"@","kind":null}},)"
      R"({"type":"text","text":" b"}]})");
  Encoded e = f.codec()->encode(d.get());
  EXPECTF(starts_with(e.data.str(), "a <span data-inkwell=\"") && ends_with(e.data.str(), "\">@x</span> b"), "%s",
          e.data.c_str());
  REQUIRE_EQ(e.losses.len, 1u);
  EXPECT_EQ(e.losses[0].type.str(), "mention");
  EXPECT_EQ(e.losses[0].fallback.str(), "json");
  EXPECT_DOC(f.codec()->decode(e.data.str()).doc, d);
}

// ------------------------------------------------------------------------------------------
// C++ additions

TEST(format_markdown_reads_common_markdown) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  format::Codec* codec = f.codec();
  auto parse = [&](Str md) { return codec->decode(md).doc; };
  EXPECT_DOC(parse("Title\n=====\n\nSub\n---\n\n# H1 #\n"), doc(h1("Title"), h2("Sub"), h1("H1")));
  EXPECT_DOC(parse("a *b* __c__ ***d*** `e` [l](/x) <https://y.z> www.w.com\nnext  \nbreak"),
             doc(p("a ", em("b"), " ", strong("c"), " ", strong(em("d")), " ", code("e"), " ", link("/x", "l"), " ",
                   link("https://y.z", "https://y.z"), " ", link("https://www.w.com", "www.w.com"), " next", br(), "break")));
  EXPECT_DOC(parse("* one\n* two\n\n  more\n\n1) x\n2) y\n\n> quote\nlazy\n\n    code\n\n~~~\nfenced\n~~~\n\n***"),
             doc(ul(li(p("one")), li(p("two"), p("more"))), ol(li(p("x")), li(p("y"))), blockquote(p("quote lazy")), pre("code"),
                 pre("fenced"), hr()));
  // javascript: links never become links.
  EXPECT_DOC(parse("[x](javascript:alert(1))"), doc(p("[x](javascript:alert(1))")));
  // Placeholders of unknown types survive in the ```inkwell fence.
  Decoded saved =
      format::codec_for(real_schema(), &format::kJsonFormat)
          ->decode(
              R"({"type":"doc","content":[{"type":"gizmo","attrs":{"a":1}},{"type":"paragraph","content":[{"type":"text","text":"t"}]}]})");
  Encoded e = codec->encode(saved.doc.get());
  EXPECT(starts_with(e.data.str(), "```inkwell\n{\"type\":\"gizmo\",\"attrs\":{\"a\":1}}\n```"));
  Decoded back = codec->decode(e.data.str());
  String json;
  format::write_node_json(json, back.doc.get());
  EXPECT_EQ(
      json.str(),
      R"({"type":"doc","content":[{"type":"gizmo","attrs":{"a":1}},{"type":"paragraph","content":[{"type":"text","text":"t"}]}]})");
}

// A ```tsx fence loads and saves as "tsx", and the code in it lexes as tsx: `<div>` is a tag.
// Before, "tsx" became "typescript", whose lexer has no tags.
TEST(format_markdown_tsx_fence_keeps_its_language) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  format::Codec* codec = f.codec();
  Decoded d = codec->decode("```tsx\nconst a = <div>;\n```");
  REQUIRE(d.doc && d.doc->child_count() == 1);
  const Node* block = d.doc->child(0);
  EXPECT_EQ(block->type->name, "code_block");
  EXPECT_EQ(block->attr("language").str(), "tsx");
  REQUIRE_EQ(block->child_count(), 1);
  EXPECT_EQ(block->child(0)->text(), "const a = <div>;");
  Encoded e = codec->encode(d.doc.get());
  EXPECT_EQ(e.data.str(), "```tsx\nconst a = <div>;\n```");
  syntax::Lang lang = syntax::lang_from_name(block->attr("language").str());
  EXPECT(lang == syntax::Lang::Tsx);
  Array<syntax::Span> spans;
  syntax::highlight(lang, "<div>", &spans);
  u32 tags = 0;
  for (const syntax::Span& s : spans) tags += s.tok == syntax::Tok::Tag && s.from == 1 && s.to == 4;
  EXPECT_EQ(tags, 1u);
}

TEST(format_markdown_paste_helpers) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  const Configuration* config = f.state->config.get();
  EXPECT(format::looks_like_markdown(config, "some **bold** text"));
  EXPECT(format::looks_like_markdown(config, "intro\n\n- item\n- item"));
  EXPECT(format::looks_like_markdown(config, "| a | b |\n|---|---|"));
  EXPECT(!format::looks_like_markdown(config, "just a sentence, 2 * 3 = 6."));
  DocSlice slice = format::markdown_to_slice(config, "pasted *text*");
  EXPECT_EQ(slice.open_start, 1);
  EXPECT_EQ(slice.open_end, 1);
  Encoded inline_md = format::markdown_from_fragment(config, p("x ", strong("y")).get()->content());
  EXPECT_EQ(inline_md.data.str(), "x **y**");
}

// ------------------------------------------------------------------------------------------
// Saving with the source bytes kept

// "start-end:first+count" for each source block.
static String md_blocks(const format::MdSource& s) {
  String out;
  for (const format::MdSourceBlock& b : s.blocks)
    out.appendf("%s%u-%u:%u+%u", out.len() ? " " : "", b.start, b.end, b.first, b.count);
  return out;
}

TEST(format_markdown_source_block_ranges) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  const Configuration* config = f.state->config.get();
  format::MdSource s;
  Decoded d = format::markdown_decode_source(config, "a\n\n# b", &s);
  EXPECT(s.doc.get() == d.doc.get());
  EXPECT_EQ(md_blocks(s).str(), "0-1:0+1 3-6:1+1");
  EXPECT_EQ(s.text.str(), "a\n\n# b");
  // A comment makes no node, so it lies in the gap before y; one HTML block makes two paragraphs.
  d = format::markdown_decode_source(config, "x\n\n<p>a</p><p>b</p>\n\n<!-- c -->\ny  \n\n", &s);
  EXPECT_DOC(d.doc, doc(p("x"), p("a"), p("b"), p("y")));
  EXPECT_EQ(md_blocks(s).str(), "0-1:0+1 3-19:1+2 32-35:3+1");
  // Children the parse did not make (an empty file gets an empty paragraph) belong to no block.
  d = format::markdown_decode_source(config, "\n", &s);
  EXPECT_DOC(d.doc, doc(p()));
  EXPECT(s.doc.get() == d.doc.get());
  EXPECT_EQ(s.blocks.len, 0u);
}

TEST(format_markdown_source_save_keeps_unchanged_bytes) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  const Configuration* config = f.state->config.get();
  Str md = "Title\n=====\n\n<!-- note -->\nsnake_case\n\n* a\n* b\n\nold\n";
  format::MdSource s;
  Decoded d = format::markdown_decode_source(config, md, &s);
  // The writer alone would rewrite every block before old and drop the comment.
  EXPECT_EQ(f.codec()->encode(d.doc.get()).data.str(), "# Title\n\nsnake\\_case\n\n- a\n- b\n\nold");
  format::MdSourceSave r = format::markdown_encode_source(config, d.doc.get(), s);
  EXPECT_EQ(r.encoded.data.str(), md);
  EXPECT(!r.plain);
  EXPECT_EQ(r.kept, 4u);
  auto kid = [](const Node* parent, i32 i) { return NodeRef(parent->child(i)); };
  // old edited: only its bytes change. saved may be the source itself.
  Tagged e = doc(kid(d.doc.get(), 0), kid(d.doc.get(), 1), kid(d.doc.get(), 2), p("new"));
  r = format::markdown_encode_source(config, e.get(), s, &s);
  EXPECT_EQ(r.encoded.data.str(), "Title\n=====\n\n<!-- note -->\nsnake_case\n\n* a\n* b\n\nnew\n");
  EXPECT(!r.plain);
  EXPECT_EQ(r.kept, 3u);
  REQUIRE_EQ(r.replaced.len, 1u);
  EXPECT_EQ(r.replaced[0], 3u);
  EXPECT(s.doc.get() == e.get());
  EXPECT_EQ(s.text.str(), r.encoded.data.str());
  // The next save works from that one: the list edited, new kept.
  Tagged e2 = doc(kid(e.get(), 0), kid(e.get(), 1), ul(li(p("a")), li(p("c"))), kid(e.get(), 3));
  r = format::markdown_encode_source(config, e2.get(), s, &s);
  EXPECT_EQ(r.encoded.data.str(), "Title\n=====\n\n<!-- note -->\nsnake_case\n\n- a\n- c\n\nnew\n");
  EXPECT_EQ(r.kept, 3u);
}

TEST(format_markdown_source_save_insert_delete_move) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  const Configuration* config = f.state->config.get();
  auto save = [&](Str md, auto edit) {
    format::MdSource s;
    Decoded d = format::markdown_decode_source(config, md, &s);
    auto kid = [&](i32 i) { return NodeRef(d.doc->child(i)); };
    Tagged e = edit(kid);
    format::MdSourceSave r = format::markdown_encode_source(config, e.get(), s);
    Decoded back = f.codec()->decode(r.encoded.data.str());
    EXPECT_DOC(back.doc, e);
    EXPECT(!r.plain);
    return r;
  };
  // Inserted between two blocks.
  format::MdSourceSave r = save("a\n\nb", [](auto kid) { return doc(kid(0), p("x"), kid(1)); });
  EXPECT_EQ(r.encoded.data.str(), "a\n\nx\n\nb");
  EXPECT_EQ(r.replaced.len, 0u);
  // Changed in place: the comment before it and the blank lines around it stay.
  r = save("a\n\n<!-- c -->\nold\n\n\nb\n", [](auto kid) { return doc(kid(0), p("new"), kid(2)); });
  EXPECT_EQ(r.encoded.data.str(), "a\n\n<!-- c -->\nnew\n\n\nb\n");
  REQUIRE_EQ(r.replaced.len, 1u);
  EXPECT_EQ(r.replaced[0], 1u);
  // Deleted: the comment before it stays after the block before it.
  r = save("a\n\n<!-- c -->\nb\n\nc", [](auto kid) { return doc(kid(0), kid(2)); });
  EXPECT_EQ(r.encoded.data.str(), "a\n\n<!-- c -->\n\nc");
  EXPECT_EQ(r.kept, 2u);
  // Moved: each block keeps its bytes, and a comment on the line before it moves with it.
  r = save("a\n\n<!-- x -->\nb\n\n> c", [](auto kid) { return doc(kid(1), kid(0), kid(2)); });
  EXPECT_EQ(r.encoded.data.str(), "<!-- x -->\nb\n\na\n\n> c");
  EXPECT_EQ(r.kept, 3u);
  // An edit undone while another block changed: a node equal to the loaded one in its place keeps
  // the loaded bytes.
  r = save("a\n\n* x\n* y\n\nb", [](auto kid) { return doc(p("c"), ul(li(p("x")), li(p("y"))), kid(2)); });
  EXPECT_EQ(r.encoded.data.str(), "c\n\n* x\n* y\n\nb");
  EXPECT_EQ(r.kept, 2u);
  // A changed block that would join the block before it is written after a blank line instead.
  r = save("snake_case\n- b", [](auto kid) { return doc(kid(0), p("b")); });
  EXPECT_EQ(r.encoded.data.str(), "snake_case\n\nb");
  EXPECT_EQ(r.kept, 1u);
}

// A file of comments and no block: what is typed into it goes after them, as after a comment before
// a first block, and nothing follows it.
TEST(format_markdown_source_save_comments_only) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  const Configuration* config = f.state->config.get();
  // md read, then saved as it is or with x typed into its empty paragraph.
  auto save = [&](Str md, bool typed) {
    format::MdSource s;
    Decoded d = format::markdown_decode_source(config, md, &s);
    EXPECT_DOC(d.doc, doc(p()));
    EXPECT_EQ(s.blocks.len, 0u);
    Tagged x = doc(p("x"));
    const Node* e = typed ? x.get() : d.doc.get();
    format::MdSourceSave r = format::markdown_encode_source(config, e, s);
    EXPECT(!r.plain);
    Decoded back = f.codec()->decode(r.encoded.data.str());
    EXPECT_DOC(back.doc.get(), e);
    return move(r.encoded.data);
  };
  EXPECT_EQ(save("<!-- c -->\n", true).str(), "<!-- c -->\n\nx\n");
  EXPECT_EQ(save("<!-- a -->\n\n<!-- b -->\n", true).str(), "<!-- a -->\n\n<!-- b -->\n\nx\n");
  EXPECT_EQ(save("<!-- c -->\r\n", true).str(), "<!-- c -->\r\n\r\nx\r\n");
  // As before: the file unchanged, an empty file, and an unclosed comment (it would take in what
  // follows it, so it stays last).
  EXPECT_EQ(save("<!-- c -->\n", false).str(), "<!-- c -->\n");
  EXPECT_EQ(save("", true).str(), "x");
  EXPECT_EQ(save("<!-- c\n", true).str(), "x\n\n<!-- c\n");
}

TEST(format_markdown_source_save_line_ends) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  const Configuration* config = f.state->config.get();
  format::MdSource s;
  Decoded d = format::markdown_decode_source(config, "Title\r\n=====\r\n\r\nold\r\n", &s);
  Tagged e = doc(NodeRef(d.doc->child(0)), p("new"), ul(li(p("a")), li(p("b"))));
  format::MdSourceSave r = format::markdown_encode_source(config, e.get(), s);
  EXPECT_EQ(r.encoded.data.str(), "Title\r\n=====\r\n\r\nnew\r\n\r\n- a\r\n- b\r\n");
  // No source: the writer's markdown.
  format::MdSource none;
  r = format::markdown_encode_source(config, e.get(), none);
  EXPECT(r.plain);
  EXPECT_EQ(r.encoded.data.str(), "# Title\n\nnew\n\n- a\n- b");
}

TEST(format_markdown_source_save_reads_back) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  const Configuration* config = f.state->config.get();
  format::MdSource s;
  // A new list after a kept "* a" would join it, so the whole document is the writer's markdown.
  Decoded d = format::markdown_decode_source(config, "* a", &s);
  Tagged e = doc(NodeRef(d.doc->child(0)), ul(li(p("x"))));
  format::MdSourceSave r = format::markdown_encode_source(config, e.get(), s);
  EXPECT_EQ(r.encoded.data.str(), "- a\n\n* x");
  EXPECT(r.plain);
  EXPECT_EQ(r.kept, 0u);
  // An empty paragraph reads back from neither form, so the kept bytes stay, with its loss.
  d = format::markdown_decode_source(config, "Title\n=====\n\nold", &s);
  Tagged g = doc(NodeRef(d.doc->child(0)), p(), NodeRef(d.doc->child(1)));
  r = format::markdown_encode_source(config, g.get(), s);
  EXPECT_EQ(r.encoded.data.str(), "Title\n=====\n\nold");
  EXPECT(!r.plain);
  EXPECT_EQ(r.kept, 2u);
  REQUIRE_EQ(r.encoded.losses.len, 1u);
  REQUIRE_EQ(r.encoded.losses[0].path.len, 1u);
  EXPECT_EQ(r.encoded.losses[0].path[0], 1);
}

TEST(format_markdown_source_holds_the_loaded_document) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  const Configuration* config = f.state->config.get();
  format::MdSource s;
  Decoded d = format::markdown_decode_source(config, "Title\n=====\n\nold\n\nlast", &s);
  const Node* old = d.doc->child(1);
  NodeRef title(d.doc->child(0)), last(d.doc->child(2));
  // The editor drops the loaded document once old is deleted; the source still holds it...
  i64 live = mem_stats().live_objects;
  d.doc = NodeRef();
  EXPECT_EQ(mem_stats().live_objects, live);
  // ...so a paragraph typed later cannot take old's address and be saved as old's bytes.
  Flat typed;
  String want("Title\n=====\n\n");
  for (u32 i = 0; i < 64; i++) {
    typed.nodes.push(p("new").node);
    EXPECTF(typed.nodes.last().get() != old, "paragraph %u", i);
    want.append("new\n\n");
  }
  want.append("last");
  Tagged e = doc(title, typed, last);
  format::MdSourceSave r = format::markdown_encode_source(config, e.get(), s);
  EXPECT_EQ(r.encoded.data.str(), want.str());
}

// ------------------------------------------------------------------------------------------
// HTML fallback: nodes and marks without markdown syntax are written as their toDOM markup when it
// reads back exactly, and as JSON otherwise.

static u32 md_count_fallback(Slice<const format::Loss> losses, Str fallback) {
  u32 n = 0;
  for (const format::Loss& l : losses) n += l.fallback.str() == fallback ? l.count : 0;
  return n;
}

TEST(format_markdown_block_html_fallback_round_trips) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  // A newline in the icon has no alert syntax, so the callout becomes an HTML block.
  NodeRef d = f.doc(
      R"({"type":"paragraph","content":[{"type":"text","text":"before"}]},)"
      R"({"type":"callout","attrs":{"variant":"warning","icon":"a\nb"},"content":[{"type":"paragraph","content":[{"type":"text","text":"careful "},)"
      R"({"type":"text","text":"now","marks":[{"type":"strong"}]}]}]},)"
      R"({"type":"paragraph","content":[{"type":"text","text":"after"}]})");
  Encoded e = f.codec()->encode(d.get());
  md_print_losses(e.losses.slice());
  Str md = e.data.str();
  EXPECTF(starts_with(md, "before\n\n<aside ") && ends_with(md, "</aside>\n\nafter") && find(md, "a&#10;b") >= 0, "%s",
          e.data.c_str());
  EXPECT(find(md, "```inkwell") < 0);
  REQUIRE_EQ(e.losses.len, 1u);
  EXPECT_EQ(e.losses[0].type.str(), "callout");
  EXPECT_EQ(e.losses[0].fallback.str(), "html");
  EXPECT_EQ(e.losses[0].reason.str(), "Not representable in markdown, written as HTML");
  EXPECT_EQ(e.losses[0].path.len, 1u);
  EXPECT_EQ(e.losses[0].path[0], 1);
  Decoded back = f.codec()->decode(md);
  md_print_losses(back.losses.slice());
  EXPECT_EQ(back.losses.len, 0u);
  EXPECT_DOC(back.doc, d);
  EXPECT_EQ(f.codec()->encode(back.doc.get()).data.str(), md);
  // Inside containers: a quote and the last block of a list item.
  NodeRef nested = f.doc(
      R"({"type":"blockquote","content":[{"type":"callout","attrs":{"variant":"info","icon":"x\ny"},"content":[{"type":"paragraph","content":[{"type":"text","text":"q"}]}]},)"
      R"({"type":"paragraph","content":[{"type":"text","text":"tail"}]}]},)"
      R"({"type":"bullet_list","content":[{"type":"list_item","content":[{"type":"paragraph","content":[{"type":"text","text":"p"}]},{"type":"callout","attrs":{"variant":"info","icon":"x\ny"},)"
      R"("content":[{"type":"paragraph","content":[{"type":"text","text":"l"}]}]}]},{"type":"list_item","content":[{"type":"paragraph","content":[{"type":"text","text":"two"}]}]}]})");
  Encoded n = f.codec()->encode(nested.get());
  md_print_losses(n.losses.slice());
  EXPECT_EQ(md_count_fallback(n.losses.slice(), "html"), 2u);
  EXPECT_EQ(md_count_fallback(n.losses.slice(), "json"), 0u);
  Decoded nested_back = f.codec()->decode(n.data.str());
  EXPECT_EQ(nested_back.losses.len, 0u);
  EXPECTF(nested_back.doc->eq(nested.get()), "markdown:\n%s\nback: %s", n.data.c_str(), nested_back.doc->to_string().c_str());
}

TEST(format_markdown_inline_html_fallback_round_trips) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  // A newline in the label has no link syntax, so the mention becomes inline HTML; markdown
  // punctuation inside it is written as character references.
  NodeRef d = f.doc(
      R"({"type":"paragraph","content":[{"type":"text","text":"a "},{"type":"mention","attrs":{"id":"7","label":"x\ny </span> <!-- `*_[z]| &amp;","char":"@","kind":null}},)"
      R"({"type":"text","text":" b "},{"type":"text","text":"em","marks":[{"type":"em"}]},)"
      R"({"type":"mention","attrs":{"id":"8","label":"p\nq","char":"@","kind":null},"marks":[{"type":"em"}]},{"type":"text","text":"`"}]})");
  Encoded e = f.codec()->encode(d.get());
  md_print_losses(e.losses.slice());
  Str md = e.data.str();
  EXPECTF(starts_with(md, "a <span ") && find(md, "data-inkwell") < 0 && find(md, '\n') < 0 && find(md, "&#96;") >= 0, "%s",
          e.data.c_str());
  REQUIRE_EQ(e.losses.len, 1u);
  EXPECT_EQ(e.losses[0].count, 2u);
  EXPECT_EQ(e.losses[0].type.str(), "mention");
  EXPECT_EQ(e.losses[0].fallback.str(), "html");
  EXPECT_EQ(e.losses[0].reason.str(), "Not representable in markdown, written as HTML");
  Decoded back = f.codec()->decode(md);
  md_print_losses(back.losses.slice());
  EXPECT_EQ(back.losses.len, 0u);
  EXPECTF(back.doc->eq(d.get()), "markdown:\n%s\nback: %s", e.data.c_str(), back.doc->to_string().c_str());
}

TEST(format_markdown_html_fallback_falls_back_to_json) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  // Blank lines in text do not survive HTML (whitespace collapses): JSON instead. The same for blocks
  // in a toggle body (written without the blank line an HTML block needs after it).
  NodeRef d = f.doc(
      R"({"type":"callout","attrs":{"variant":"info","icon":"i\nj"},"content":[{"type":"paragraph","content":[{"type":"text","text":"a\n\nb"}]}]},)"
      R"({"type":"callout","attrs":{"variant":"info","icon":"i\nj"},"content":[{"type":"paragraph","content":[{"type":"text","text":"</aside> <!-- ``` x\n</div>"}]}]},)"
      R"({"type":"toggle","attrs":{"open":true},"content":[{"type":"toggle_summary","content":[{"type":"text","text":"s"}]},)"
      R"({"type":"callout","attrs":{"variant":"info","icon":"i\nj"},"content":[{"type":"paragraph","content":[{"type":"text","text":"t"}]}]}]})");
  Encoded e = f.codec()->encode(d.get());
  md_print_losses(e.losses.slice());
  EXPECT_EQ(md_count_fallback(e.losses.slice(), "json"), 3u);
  EXPECT_EQ(md_count_fallback(e.losses.slice(), "html"), 0u);
  Decoded back = f.codec()->decode(e.data.str());
  EXPECT_EQ(back.losses.len, 0u);
  EXPECTF(back.doc->eq(d.get()), "markdown:\n%s\nback: %s", e.data.c_str(), back.doc->to_string().c_str());
  // Markup-like text without line breaks stays HTML (escaped by the HTML writer).
  NodeRef tricky = f.doc(
      R"({"type":"callout","attrs":{"variant":"info","icon":"i\nj"},"content":[{"type":"paragraph","content":[{"type":"text","text":"</aside> <!-- ``` x | y </div>"}]}]},)"
      R"({"type":"paragraph","content":[{"type":"text","text":"next"}]})");
  Encoded t = f.codec()->encode(tricky.get());
  md_print_losses(t.losses.slice());
  EXPECT_EQ(md_count_fallback(t.losses.slice(), "html"), 1u);
  Decoded tricky_back = f.codec()->decode(t.data.str());
  EXPECT_EQ(tricky_back.losses.len, 0u);
  EXPECTF(tricky_back.doc->eq(tricky.get()), "markdown:\n%s\nback: %s", t.data.c_str(), tricky_back.doc->to_string().c_str());
  // Unknown placeholders have no HTML of their own: still the ```inkwell fence.
  Decoded saved = format::codec_for(real_schema(), &format::kJsonFormat)
                      ->decode(R"({"type":"doc","content":[{"type":"gizmo","attrs":{"a":1}}]})");
  Encoded g = f.codec()->encode(saved.doc.get());
  EXPECT(starts_with(g.data.str(), "```inkwell\n"));
  REQUIRE_EQ(g.losses.len, 1u);
  EXPECT_EQ(g.losses[0].fallback.str(), "json");
}

TEST(format_markdown_reads_html_blocks_and_inline_html) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  format::Codec* codec = f.codec();
  auto parse = [&](Str md) { return codec->decode(md).doc; };
  // Type 6 blocks end at a blank line and may interrupt a paragraph; markdown inside is not read.
  EXPECT_DOC(parse("para\n<blockquote>\n*x*\n</blockquote>\n\n*y*"), doc(p("para"), blockquote(p("*x*")), p(em("y"))));
  // Type 7 (a lone open tag) does not interrupt a paragraph.
  EXPECT_EQ(parse("a\n<span>\nb")->text_content().str(), "a <span> b");
  // Type 1 runs to its end tag, across blank lines.
  EXPECT_DOC(parse("<pre>x\n\ny</pre>\nz"), doc(pre("x\n\ny"), p("z")));
  // Comments read as nothing.
  EXPECT_DOC(parse("<!-- note\n\n-->\ntext"), doc(p("text")));
  // Inline elements read through the parse rules; an open tag without its end stays text.
  EXPECT_DOC(parse("a <strong>b</strong> *c <em>d</em>* <x>e</x>"), doc(p("a ", strong("b"), " ", em("c ", "d"), " e")));
  EXPECT_EQ(parse("a <b>open")->text_content().str(), "a <b>open");
}

TEST(format_markdown_deep_nesting_does_not_overflow_stack) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  format::Codec* codec = f.codec();
  auto check_deep = [&](Str md, const char* label) {
    Decoded d = codec->decode(md);
    REQUIRE(d.doc);
    EXPECTF(!d.doc->check(), "%s: %s", label, d.doc->check());
    EXPECTF(find(d.doc->text_content().str(), "x") >= 0, "%s: lost text", label);
  };

  {
    String quotes;
    for (i32 i = 0; i < 4000; i++) quotes.append("> ");
    quotes.append("x");
    check_deep(quotes.str(), "blockquotes");
  }
  {
    String lists;
    for (i32 i = 0; i < 4000; i++) lists.append("- ");
    lists.append("x");
    check_deep(lists.str(), "bullet_lists");
  }
  {
    String toggles;
    for (i32 i = 0; i < 2000; i++) toggles.append("<details>\n");
    toggles.append("x\n");
    for (i32 i = 0; i < 2000; i++) toggles.append("</details>\n");
    check_deep(toggles.str(), "toggles");
  }
  {
    String emph;
    for (i32 i = 0; i < 4000; i++) emph.append("*a ");
    emph.append("x");
    for (i32 i = 0; i < 4000; i++) emph.append(" a*");
    check_deep(emph.str(), "emphasis");
  }
  {
    String links;
    for (i32 i = 0; i < 4000; i++) links.append("[a");
    links.append("x");
    for (i32 i = 0; i < 4000; i++) links.append("](https://a.com)");
    check_deep(links.str(), "links");
  }
  {
    String alt;
    for (i32 i = 0; i < 2000; i++) alt.append("*a _b ");
    alt.append("x");
    for (i32 i = 0; i < 2000; i++) alt.append(" b_ a*");
    check_deep(alt.str(), "alternating_delimiters");
  }
}

TEST(format_markdown_many_trigger_chars_stay_linear) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  format::Codec* codec = f.codec();
  constexpr u32 kCount = 100000;
  String md;
  for (u32 i = 0; i < kCount; i++) md.append("ha ");

  perf_reset();
  perf_enable();
  Decoded d = codec->decode(md.str());
  perf_enable(false);
  u64 bytes = perf_counter((u32)Counter::TextBytes);
  perf_reset();

  REQUIRE(d.doc && d.doc->child_count() == 1);
  EXPECT(!d.doc->check());
  const Node* para = d.doc->child(0);
  REQUIRE_EQ(para->child_count(), 1);
  Str text = para->child(0)->text();
  EXPECT_EQ(text.len(), (usize)kCount * 3 - 1);
  EXPECT(starts_with(text, "ha ha "));
  EXPECT(ends_with(text, " ha"));
  EXPECTF(bytes <= (u64)kCount * 3 * 2, "TextBytes=%llu", (unsigned long long)bytes);

  // Mark transitions, inline non-text nodes, nested plain() (mentions), and adjacent same-mark runs.
  EXPECT_DOC(codec->decode("*a*b**c**d").doc, doc(p(em("a"), "b", strong("c"), "d")));
  NodeRef with_br = codec->decode("a<br>b  \nc").doc;
  REQUIRE(with_br && with_br->child_count() == 1);
  REQUIRE_EQ(with_br->child(0)->child_count(), 5);
  EXPECT_EQ(with_br->child(0)->child(0)->text(), "a");
  EXPECT_EQ(with_br->child(0)->child(1)->type->name, "hard_break");
  EXPECT_EQ(with_br->child(0)->child(2)->text(), "b");
  EXPECT_EQ(with_br->child(0)->child(3)->type->name, "hard_break");
  EXPECT_EQ(with_br->child(0)->child(4)->text(), "c");

  NodeRef mention_doc = codec->decode("hi [@*Ada*](mention:1) bye").doc;
  REQUIRE(mention_doc && mention_doc->child_count() == 1);
  REQUIRE_EQ(mention_doc->child(0)->child_count(), 3);
  EXPECT_EQ(mention_doc->child(0)->child(0)->text(), "hi ");
  EXPECT_EQ(mention_doc->child(0)->child(1)->type->name, "mention");
  EXPECT_EQ(mention_doc->child(0)->child(1)->attr("label").str(), "Ada");
  EXPECT_EQ(mention_doc->child(0)->child(2)->text(), " bye");

  NodeRef joined_links = codec->decode("[a](https://example.com)[b](https://example.com)").doc;
  REQUIRE(joined_links && joined_links->child_count() == 1);
  REQUIRE_EQ(joined_links->child(0)->child_count(), 1);
  EXPECT_EQ(joined_links->child(0)->child(0)->text(), "ab");
}

TEST(format_markdown_many_soft_breaks_stay_linear) {
  REAL_SCHEMA();
  MdFixture f;
  MODEL_LEAK_CHECK();
  format::Codec* codec = f.codec();
  constexpr u32 kLines = 20000;
  String md;
  for (u32 i = 0; i < kLines; i++) md.append("12345\n");

  u64 before = heap_alloc_count();
  Decoded d = codec->decode(md.str());
  u64 allocs = heap_alloc_count() - before;

  REQUIRE(d.doc && d.doc->child_count() == 1);
  EXPECT(!d.doc->check());
  const Node* para = d.doc->child(0);
  REQUIRE_EQ(para->child_count(), 1);
  Str text = para->child(0)->text();
  EXPECT_EQ(text.len(), (usize)kLines * 6 - 1);
  EXPECT(starts_with(text, "12345 12345 "));
  EXPECT(ends_with(text, " 12345"));
  EXPECTF(allocs < 2000, "heap_allocs=%llu", (unsigned long long)allocs);

  // Trailing single spaces before soft breaks shrink plain_text in place without per-line copies.
  String spaced;
  for (u32 i = 0; i < kLines; i++) spaced.append("12345 \n");
  u64 before_spaced = heap_alloc_count();
  Decoded d_spaced = codec->decode(spaced.str());
  u64 allocs_spaced = heap_alloc_count() - before_spaced;
  REQUIRE(d_spaced.doc && d_spaced.doc->child_count() == 1);
  REQUIRE_EQ(d_spaced.doc->child(0)->child_count(), 1);
  EXPECT_EQ(d_spaced.doc->child(0)->child(0)->text().len(), (usize)kLines * 6 - 1);
  EXPECTF(allocs_spaced < 2000, "heap_allocs_spaced=%llu", (unsigned long long)allocs_spaced);

  // Space-only plain_text before a hard break trims down to empty without out-of-bounds access.
  NodeRef space_br = codec->decode("*x*  \ny").doc;
  REQUIRE(space_br && space_br->child_count() == 1);
  REQUIRE_EQ(space_br->child(0)->child_count(), 3);
  EXPECT_EQ(space_br->child(0)->child(0)->text(), "x");
  EXPECT_EQ(space_br->child(0)->child(1)->type->name, "hard_break");
  EXPECT_EQ(space_br->child(0)->child(2)->text(), "y");
}

}  // namespace iw::test_model
