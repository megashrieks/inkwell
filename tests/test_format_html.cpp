// HTML format (port of inkwell-ts packages/format-html/test/html.test.ts plus the C++ additions):
// round trips through to_dom and parse rules, JSON fallbacks, foreign markup, the light DOM,
// clipboard slices and text.
#include "model_plugins.h"
#include "format/html.h"
#include "model/serialize.h"

namespace iw::test_model {

using format::Decoded;
using format::Encoded;
using format::kHtmlFormat;

static bool html_has_loss(Slice<const format::Loss> losses, Str type, Str reason, Str fallback = Str()) {
  for (const format::Loss& l : losses)
    if (l.type.str() == type && l.reason.str() == reason && l.fallback.str() == fallback) return true;
  return false;
}

static NodeRef html_parse(Str html) { return format::parse_html(html, real_schema()); }

// ------------------------------------------------------------------------------------------
// Ported from html.test.ts

TEST(format_html_documents_round_trip_without_a_dom) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  Tagged d = doc(h2("A < B & \"c\""), p("x", strong("bold", em("both")), br(), code("y")), ul(li(p("one"))), table(trow(th(p("h")))));
  format::Codec* codec = format::codec_for(real_schema(), &kHtmlFormat);
  Encoded e = codec->encode(d.get());
  EXPECTF(starts_with(e.data.str(), "<h2>A &lt; B &amp; \"c\"</h2><p>x<strong>bold<em>both</em></strong><br>"), "%s", e.data.c_str());
  EXPECT_EQ(e.losses.len, 0u);
  Decoded back = codec->decode(e.data.str());
  EXPECT_EQ(back.losses.len, 0u);
  EXPECT_DOC(back.doc, d);
}

TEST(format_html_nodes_without_to_dom_are_written_as_json) {
  MODEL_LEAK_CHECK();
  static const AttrSpec size[] = {{.name = "size", .default_value = 1}};
  static const NodeSpec widget[] = {{.name = "widget", .group = "block", .attrs = {size, 1}, .atomic = true}};
  PluginSpec spec{.name = "widget"};
  spec.schema.nodes = {widget, 1};
  PluginRef plugins[] = {blocks_plugin(), plugin_create(spec)};
  String err;
  StateRef state = state_create({.plugins = {plugins, 2}}, &err);
  REQUIRE(state);
  NodeRef d = node_from_json_text(
      state->schema(), R"({"type":"doc","content":[{"type":"paragraph","content":[{"type":"text","text":"a"}]},{"type":"widget","attrs":{"size":3}}]})");
  REQUIRE(d);
  Encoded e = format::serialize(*state, &kHtmlFormat, d.get());
  EXPECTF(find(e.data.str(), "<div data-unknown=\"widget\" data-json=\"{&quot;type&quot;:&quot;widget&quot;") >= 0, "%s", e.data.c_str());
  REQUIRE_EQ(e.losses.len, 1u);
  EXPECT_EQ(e.losses[0].type.str(), "widget");
  EXPECT_EQ(e.losses[0].fallback.str(), "json");
  Decoded back = format::deserialize(*state, &kHtmlFormat, e.data.str());
  EXPECT_DOC(back.doc, d);
}

// ------------------------------------------------------------------------------------------
// Round trips of every node and mark of the real plugins

TEST(format_html_round_trips_every_plugin_node) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  const Schema* schema = real_schema();
  NodeRef ann = nt("mention")->create(attrs(nt("mention"), "id", "u1", "label", "Ann").get());
  Tagged d = doc(h1("Title"), p("a ", strong("b"), " ", link("https://x.com/?a=1&b=2", "link"), br(), "c"),
                 ul(li(p("one")), li(p("two"), ol_from(3, li(p("three"))))), tl(ti(true, p("done")), ti(false, p("todo"))),
                 blockquote(p("q")), pre_lang("javascript", "let x = 1;\n  y < 2"), hr(), img("a.png"), callout("warning", p("careful")),
                 tog(true, summary("sum"), p("body")), table(trow(th(p("h1")), th(p("h2"))), trow(td(p("c1")), td(p("c2")))),
                 p(" two  spaces ", Tagged{ann, {}}, " "));
  format::Codec* codec = format::codec_for(schema, &kHtmlFormat);
  Encoded e = codec->encode(d.get());
  EXPECTF(e.losses.len == 0, "%s", e.losses.len ? e.losses[0].reason.c_str() : "");
  Decoded back = codec->decode(e.data.str());
  EXPECTF(back.losses.len == 0, "%s: %s", back.losses.len ? back.losses[0].type.c_str() : "", back.losses.len ? back.losses[0].reason.c_str() : "");
  EXPECT_DOC(back.doc, d);
  EXPECT(!back.doc->check());
  // Marks: every mark type of the marks plugin.
  Tagged marks = doc(p(strong("s"), em("e"), code("c"), link("/rel", "l")));
  NodeRef all = node_from_json_text(schema,
                                     R"({"type":"doc","content":[{"type":"paragraph","content":[)"
                                     R"({"type":"text","text":"u","marks":[{"type":"underline"}]},{"type":"text","text":"s","marks":[{"type":"strike"}]},)"
                                     R"({"type":"text","text":"h","marks":[{"type":"highlight"}]},{"type":"text","text":"2","marks":[{"type":"subscript"}]},)"
                                     R"({"type":"text","text":"3","marks":[{"type":"superscript"}]}]}]})");
  REQUIRE(all);
  const Node* both[] = {marks.get(), all.get()};
  for (const Node* n : both) {
    Encoded m = codec->encode(n);
    EXPECT_EQ(m.losses.len, 0u);
    EXPECT_DOC(codec->decode(m.data.str()).doc.get(), n);
  }
}

TEST(format_html_unknown_content_round_trips) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  const Schema* schema = real_schema();
  Decoded saved = format::codec_for(schema, &format::kJsonFormat)
                      ->decode(R"({"type":"doc","content":[{"type":"gizmo","attrs":{"a":[1,"<&>"]}},{"type":"paragraph","content":[)"
                               R"({"type":"text","text":"x"},{"type":"emoji","attrs":{"n":"wave"}},{"type":"text","text":"g","marks":[{"type":"glow"}]}]}]})");
  REQUIRE(saved.doc);
  format::Codec* codec = format::codec_for(schema, &kHtmlFormat);
  Encoded e = codec->encode(saved.doc.get());
  EXPECT(find(e.data.str(), "Unsupported content: gizmo") >= 0);
  // The glow mark has no HTML form: its text is written as JSON.
  EXPECT(html_has_loss(e.losses.slice(), "unknown_mark", "Mark cannot be written as HTML", "json"));
  Decoded back = codec->decode(e.data.str());
  EXPECT_DOC(back.doc, saved.doc);
  String json;
  format::write_node_json(json, back.doc.get());
  EXPECT_EQ(json.str(), R"({"type":"doc","content":[{"type":"gizmo","attrs":{"a":[1,"<&>"]}},{"type":"paragraph","content":[)"
                        R"({"type":"text","text":"x"},{"type":"emoji","attrs":{"n":"wave"}},{"type":"text","text":"g","marks":[{"type":"glow"}]}]}]})");
}

TEST(format_html_malformed_to_dom_falls_back_to_json) {
  MODEL_LEAK_CHECK();
  // A hole that is not its element's only child cannot be written as HTML.
  static const ParseRule rule[] = {{.tag = "section"}};
  static const NodeSpec box[] = {{.name = "box",
                                  .content = "paragraph+",
                                  .group = "block",
                                  .to_dom = [](const Node*, format::DomWriter& w) {
                                    w.open("section");
                                    w.text("label");
                                    w.hole();
                                    w.close();
                                  },
                                  .parse_dom = {rule, 1}}};
  PluginSpec spec{.name = "box"};
  spec.schema.nodes = {box, 1};
  PluginRef plugins[] = {blocks_plugin(), plugin_create(spec)};
  StateRef state = state_create({.plugins = {plugins, 2}});
  REQUIRE(state);
  NodeRef d = node_from_json_text(state->schema(),
                                  R"({"type":"doc","content":[{"type":"box","content":[{"type":"paragraph","content":[{"type":"text","text":"in"}]}]}]})");
  REQUIRE(d);
  Encoded e = format::serialize(*state, &kHtmlFormat, d.get());
  REQUIRE_EQ(e.losses.len, 1u);
  EXPECT_EQ(e.losses[0].reason.str(), "toDOM output cannot be written as HTML");
  EXPECT_DOC(format::deserialize(*state, &kHtmlFormat, e.data.str()).doc, d);
}

// ------------------------------------------------------------------------------------------
// Foreign markup

TEST(format_html_parses_foreign_markup) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  {
    format::LossLog losses;
    NodeRef d = format::parse_html(
        "<meta charset=\"utf-8\"><b style=\"font-weight:normal;\" id=\"docs-internal-guid-1\"><p><span style=\"font-weight:700\">Bold</span> and "
        "<span style=\"font-style:italic\">it</span></p></b><script>alert('<p>x</p>')</script><p onclick=\"x()\">a&nbsp;&amp;&#x1F600;&bogus;</p>"
        "loose<li>stray</li><p><br></p><a href=\"javascript:alert(1)\">bad</a><style>p{}</style>",
        real_schema(), {.losses = &losses});
    EXPECT_DOC(d, doc(p(strong("Bold"), " and ", em("it")), p("a &\xF0\x9F\x98\x80&bogus;"), p("loose"), ul(li(p("stray"))), p(), p("bad")));
    EXPECT_EQ(losses.list.len, 0u);
  }
  // Whitespace collapses like a browser renders it; pre keeps it.
  EXPECT_DOC(html_parse("<p>  a \n  b  </p>\n\n<p>c<br>  d</p><pre>x\n  y\r\nz</pre>"), doc(p("a b"), p("c", br(), "d"), pre("x\n  y\nz")));
  // Bold that a style takes back, nested lists, loose inline content between blocks.
  EXPECT_DOC(html_parse("<b>x<span style=\"font-weight: normal\">y</span></b><ul><li>a<ul><li>b</li></ul></li></ul>tail"),
             doc(p(strong("x"), "y"), ul(li(p("a"), ul(li(p("b"))))), p("tail")));
  // Task lists from rendered markdown and word processor lists.
  EXPECT_DOC(html_parse("<ul class=\"contains-task-list\"><li class=\"task-list-item\"><input type=\"checkbox\" checked> done</li></ul>"),
             doc(tl(ti(true, p("done")))));
  NodeRef word = html_parse(
      "<html xmlns:o=\"urn:schemas-microsoft-com:office:office\"><body>\n"
      "<p class=MsoListParagraph style='mso-list:l0 level1 lfo1'><span style='mso-list:Ignore'>1.<span>&nbsp;&nbsp;</span></span>One</p>\n"
      "<p class=MsoListParagraph style='mso-list:l0 level2 lfo1'><span style='mso-list:Ignore'>o<span>&nbsp;</span></span>Sub</p>\n"
      "<p class=MsoListParagraph style='mso-list:l0 level1 lfo1'><span style='mso-list:Ignore'>2.<span>&nbsp;</span></span>Two</p>\n"
      "</body></html>");
  EXPECT_DOC(word, doc(ol(li(p("One"), ul(li(p("Sub")))), li(p("Two")))));
  // Unsupported elements and content without a place are reported.
  format::LossLog losses;
  NodeRef d = format::parse_html("<p>a<iframe src=\"x\"></iframe></p><table><tr><td>c</td></tr></table>", real_schema(), {.losses = &losses});
  EXPECT_DOC(d, doc(p("a"), table(trow(td(p("c"))))));
  EXPECT(html_has_loss(losses.list.slice(), "iframe", "Unsupported element"));
  // Deep nesting is cut off, never a crash.
  String deep;
  for (i32 i = 0; i < 2000; i++) deep.append("<div><blockquote>");
  deep.append("x");
  NodeRef deep_doc = html_parse(deep.str());
  EXPECT(!deep_doc->check());
}

TEST(format_html_light_dom_and_selectors) {
  MODEL_LEAK_CHECK();
  Arena& a = scratch();
  ArenaScope scope(a);
  format::DomNode* body = format::dom_parse(
      "<div id=\"m\" class=\"x  y\"><p>one<p>two</div><ul><li>a<li data-k=\"v-w\">b</ul><textarea>&lt;p&gt;</textarea>"
      "<script><p>raw</p></script><!-- c --><P CLASS=Up>u</P><img src=a.png/><br/>tail",
      a);
  String text;
  body->text_content(text);
  EXPECT_EQ(text.str(), "onetwoab<p><p>raw</p>utail");
  const format::DomNode* div = body->first_element();
  REQUIRE(div);
  EXPECT_EQ(div->name, "div");
  EXPECT(div->matches("div#m.x.y") && div->matches("body > div") && !div->matches("ul div"));
  Array<format::DomNode*> ps;
  body->query_all("div > p", ps);
  EXPECT_EQ(ps.len, 2u);
  EXPECT(body->query("li[data-k|=v]") && body->query("li[data-k^=v-]") && body->query("li[data-k$=w]") && body->query("li[data-k*=\"-\"]"));
  EXPECT(!body->query("li[data-k=v]") && !body->query("p[") && body->query("p.Up") && !body->query("p.up"));
  EXPECT(body->query("p.Up, P") && body->query("ul li + nothing") == nullptr);
  const format::DomNode* img = body->query("img");
  REQUIRE(img);
  EXPECT_EQ(img->attr_or("src"), "a.png/");
  EXPECT(img->next && img->next->name == Str("br"));
}

// ------------------------------------------------------------------------------------------
// Clipboard

TEST(format_html_slices_and_clipboard_text) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  const Schema* schema = real_schema();
  Tagged d = doc(p("hello ", strong("world")), ul(li(p("one")), li(p("two"))), p("end"));
  // From the middle of the first paragraph to the middle of the second item.
  DocSlice slice = node_slice(d.get(), 3, 24);
  String html;
  format::slice_to_html(html, slice, schema);
  EXPECTF(starts_with(html.str(), "<p data-ink-slice=\"1 3\">"), "%s", html.c_str());
  DocSlice back = format::parse_html_slice(html.str(), schema);
  EXPECTF(back.eq(slice), "%d %d", back.open_start, back.open_end);
  // Foreign HTML opens as far as it can.
  DocSlice foreign = format::parse_html_slice("<p>just <em>text</em></p>", schema);
  EXPECT_EQ(foreign.open_start, 1);
  EXPECT_EQ(foreign.open_end, 1);
  // Inline-only fragments get a span to carry the depths.
  String inline_html;
  format::slice_to_html(inline_html, DocSlice{Fragment::from_node(text_node(schema, "t").get()), 0, 0}, schema);
  EXPECT_EQ(inline_html.str(), "<span data-ink-slice=\"0 0\">t</span>");
  String text;
  format::fragment_to_text(text, d->content());
  EXPECT_EQ(text.str(), "hello world\n\none\ntwo\n\nend");
}

// ------------------------------------------------------------------------------------------
// Audit regressions (F-01 through F-04)

TEST(format_html_many_distinct_marks_do_not_uaf) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  const Schema* schema = real_schema();
  // 1 outer strong mark + 12 distinct link marks exceeds HtmlWriter::mark_pieces initial capacity (8).
  String html("<p><strong>");
  String want_inner("<strong>");
  for (i32 i = 1; i <= 12; i++) {
    char num[16];
    snprintf(num, sizeof num, "%d", i);
    html.append("<a href=\"https://");
    html.append(cstr(num));
    html.append(".example\">");
    html.append(cstr(num));
    html.append("</a>");
    want_inner.append("<a href=\"https://");
    want_inner.append(cstr(num));
    want_inner.append(".example\" rel=\"noopener noreferrer nofollow\" class=\"ink-link\">");
    want_inner.append(cstr(num));
    want_inner.append("</a>");
  }
  html.append("</strong></p>");
  want_inner.append("</strong>");
  String want("<p>");
  want.append(want_inner.str());
  want.append("</p>");
  NodeRef d = format::parse_html(html.str(), schema);
  REQUIRE(d && d->child_count() == 1);
  const Fragment& inline_frag = d->child(0)->content();
  REQUIRE(inline_frag.child_count() > 0 && inline_frag.first_child()->is_inline());
  String out;
  format::render_html(out, d.get());
  EXPECT_EQ(out.str(), want.str());
  // Exercise render_html_fragment's inline path (is_inline == true) closes loop after reallocation.
  String frag_out;
  format::render_html_fragment(frag_out, inline_frag, schema);
  EXPECT_EQ(frag_out.str(), want_inner.str());
  // Exercise render_html_fragment's inline-to-block closes flush after reallocation.
  Array<const Node*> mixed_nodes;
  inline_frag.for_each([&](const Node* child, i32, i32) { mixed_nodes.push(child); });
  Tagged tail = p("tail");
  mixed_nodes.push(tail.get());
  Fragment mixed = Fragment::from_array(mixed_nodes.slice());
  String mixed_out;
  format::render_html_fragment(mixed_out, mixed, schema);
  String want_mixed(want_inner.str());
  want_mixed.append("<p>tail</p>");
  EXPECT_EQ(mixed_out.str(), want_mixed.str());
  NodeRef back = format::parse_html(out.str(), schema);
  EXPECT_DOC(back, d);
}

TEST(format_html_pre_whitespace_break_preserves_trailing_text_and_utf8) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  // Prior sibling sets soft_end = true; a white-space:pre span with a newline must not inherit it.
  NodeRef utf8_doc = html_parse("<p>a <span style=\"white-space:pre\">x&#10;&#233;</span></p>");
  REQUIRE(utf8_doc);
  EXPECT(format::utf8_valid(utf8_doc->text_content().str()));
  EXPECTF(!utf8_doc->check(), "%s", utf8_doc->check());
  EXPECT_DOC(utf8_doc, doc(p("a x", br(), "\xC3\xA9")));

  NodeRef ascii_doc = html_parse("<p>a <span style=\"white-space:pre\">x&#10;b</span></p>");
  REQUIRE(ascii_doc);
  EXPECT_DOC(ascii_doc, doc(p("a x", br(), "b")));

  NodeRef pre_space = html_parse("<p>a <span style=\"white-space:pre\">x&#10;b </span></p>");
  REQUIRE(pre_space);
  EXPECT_DOC(pre_space, doc(p("a x", br(), "b ")));

  NodeRef soft_space = html_parse("<p>hello </p>");
  REQUIRE(soft_space);
  EXPECT_DOC(soft_space, doc(p("hello")));
}

TEST(format_html_parse_int_rejects_overflow) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  String nines;
  for (i32 i = 0; i < 309; i++) nines.append('9');
  String neg_nines("-");
  neg_nines.append(nines.str());

  f64 out = 7.0;
  EXPECT(!format::parse_int(nines.str(), &out));
  EXPECT_EQ(out, 7.0);
  EXPECT(!format::parse_int(neg_nines.str(), &out));
  EXPECT_EQ(out, 7.0);
  EXPECT(format::parse_int("9007199254740991", &out));
  EXPECT_EQ(out, 9007199254740991.0);
  EXPECT(!format::parse_int("9007199254740992", &out));
  EXPECT_EQ(out, 9007199254740991.0);
  EXPECT(format::parse_int("-9007199254740991", &out));
  EXPECT_EQ(out, -9007199254740991.0);
  EXPECT(!format::parse_int("-9007199254740992", &out));
  EXPECT_EQ(out, -9007199254740991.0);

  String zeros;
  for (i32 i = 0; i < 400; i++) zeros.append('0');
  zeros.append("42");
  EXPECT(format::parse_int(zeros.str(), &out));
  EXPECT_EQ(out, 42.0);

  // Overflowing integer attributes in HTML must fall back to defaults instead of producing +Inf.
  String td_html("<table><tr><td colspan=\"");
  td_html.append(nines.str());
  td_html.append("\" data-colwidth=\"10\">x</td></tr></table>");
  NodeRef td_doc = html_parse(td_html.str());
  REQUIRE(td_doc);
  EXPECT(!td_doc->check());
  const Node* cell = td_doc->child(0)->child(0)->child(0);
  EXPECT_EQ(cell->attr("colspan").num, 1.0);
  EXPECT(td_doc->to_string().len() > 0);
  NodeRef td_back = node_from_json_text(real_schema(), node_json(td_doc.get()).str());
  EXPECT_DOC(td_back, td_doc);

  String ol_html("<ol start=\"");
  ol_html.append(nines.str());
  ol_html.append("\"><li>x</li></ol>");
  NodeRef ol_doc = html_parse(ol_html.str());
  REQUIRE(ol_doc);
  EXPECT(!ol_doc->check());
  EXPECT_EQ(ol_doc->child(0)->attr("start").num, 1.0);
  EXPECT(ol_doc->to_string().len() > 0);
  NodeRef ol_back = node_from_json_text(real_schema(), node_json(ol_doc.get()).str());
  EXPECT_DOC(ol_back, ol_doc);

  String img_html("<img src=\"a.png\" width=\"");
  img_html.append(nines.str());
  img_html.append("\">");
  NodeRef img_doc = html_parse(img_html.str());
  REQUIRE(img_doc);
  EXPECT(!img_doc->check());
  EXPECT(img_doc->to_string().len() > 0);
  NodeRef img_back = node_from_json_text(real_schema(), node_json(img_doc.get()).str());
  EXPECT_DOC(img_back, img_doc);

  // Legitimate >32-bit file attachment sizes (FileInfo::size is i64) must round-trip through HTML.
  NodeRef big_att = html_parse("<a href=\"big.bin\" download=\"big.bin\" data-attachment data-size=\"5368709120\">big.bin</a>");
  REQUIRE(big_att && big_att->child_count() == 1);
  EXPECT(!big_att->check());
  EXPECT_EQ(big_att->child(0)->attr("size").num, 5368709120.0);
  String big_att_html;
  format::render_html(big_att_html, big_att.get());
  EXPECT_DOC(html_parse(big_att_html.str()), big_att);
}

TEST(format_html_table_large_colspan_does_not_narrow_colwidth) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  // 4294967298 == 2^32 + 2 fits in parse_int (<= 2^53 - 1) but overflows u32.
  NodeRef wide = html_parse("<table><tr><td colspan=\"4294967298\" data-colwidth=\"120,80\">x</td></tr></table>");
  REQUIRE(wide && wide->child_count() == 1);
  EXPECT(!wide->check());
  const Node* wide_cell = wide->child(0)->child(0)->child(0);
  EXPECT_EQ(wide_cell->attr("colspan").num, 4294967298.0);
  EXPECT(wide_cell->attr("colwidth").is_null());

  NodeRef wide_th = html_parse("<table><tr><th colspan=\"4294967297\" data-colwidth=\"120\">h</th></tr></table>");
  REQUIRE(wide_th && wide_th->child_count() == 1);
  EXPECT(!wide_th->check());
  const Node* wide_hdr = wide_th->child(0)->child(0)->child(0);
  EXPECT_EQ(wide_hdr->attr("colspan").num, 4294967297.0);
  EXPECT(wide_hdr->attr("colwidth").is_null());

  NodeRef normal = html_parse("<table><tr><td colspan=\"2\" data-colwidth=\"120,80\">x</td></tr></table>");
  REQUIRE(normal && normal->child_count() == 1);
  EXPECT(!normal->check());
  const Node* normal_cell = normal->child(0)->child(0)->child(0);
  EXPECT_EQ(normal_cell->attr("colspan").num, 2.0);
  Value expected[] = {Value(120), Value(80)};
  EXPECT(normal_cell->attr("colwidth") == Value::array({expected, 2}));
}

TEST(format_html_dom_parse_many_bare_lt_stays_linear) {
  MODEL_LEAK_CHECK();
  String input;
  constexpr usize kCount = 131072;
  for (usize i = 0; i < kCount; i++) input.append('<');
  Arena a{};
  format::DomNode* body = format::dom_parse(input.str(), a);
  REQUIRE(body && body->first && body->first == body->last && body->first->is_text());
  EXPECT_EQ(body->first->value.len(), kCount);
  EXPECT(a.pos < 1024 * 1024);

  // Text coalescing across comments, transparent tags, unmatched close tags, entities, and bare '<'.
  format::DomNode* merged = format::dom_parse("a<!-- c -->b<html data-x=\"&amp;\">c</html>d</span>e&amp;f<1", a);
  REQUIRE(merged && merged->first && merged->first == merged->last && merged->first->is_text());
  EXPECT_EQ(merged->first->value, "abcde&f<1");
  arena_destroy(a);
}

TEST(format_html_many_adjacent_inline_spans_stay_linear) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  const Schema* schema = real_schema();
  constexpr u32 kCount = 100000;
  String html("<p>");
  for (u32 i = 0; i < kCount; i++) html.append("<span>x</span>");
  html.append("</p>");

  perf_reset();
  perf_enable();
  NodeRef d = format::parse_html(html.str(), schema);
  perf_enable(false);
  u64 bytes = perf_counter((u32)Counter::TextBytes);
  perf_reset();

  REQUIRE(d && d->child_count() == 1);
  EXPECT(!d->check());
  const Node* para = d->child(0);
  REQUIRE_EQ(para->child_count(), 1);
  Str text = para->child(0)->text();
  EXPECT_EQ(text.len(), (usize)kCount);
  EXPECT(text[0] == 'x' && text[kCount - 1] == 'x');
  EXPECTF(bytes <= (u64)kCount * 2, "TextBytes=%llu", (unsigned long long)bytes);

  // Trailing collapsible space across split runs still trims cleanly, and loss paths use joined child counts.
  EXPECT_DOC(html_parse("<p><span>a</span><span> </span></p>"), doc(p("a")));
  format::LossLog losses;
  NodeRef loss_doc =
      format::parse_html("<p><span>a</span><span>b</span><iframe src=\"x\"></iframe></p>", schema, {.losses = &losses});
  EXPECT_DOC(loss_doc, doc(p("ab")));
  REQUIRE_EQ(losses.list.len, 1u);
  REQUIRE_EQ(losses.list[0].path.len, 2u);
  EXPECT_EQ(losses.list[0].path[0], 0);
  EXPECT_EQ(losses.list[0].path[1], 1);
}

}  // namespace iw::test_model
