// Format layer core (port of inkwell-ts packages/core/test/format.test.ts plus the C++ additions):
// placeholders, migrations, lenient attributes, content repair, canonical JSON memoized per chunk,
// plain text.
#include "model_plugins.h"
#include "format/format.h"

#include <stdlib.h>

namespace iw::test_model {

using format::Decoded;
using format::Encoded;
using format::kJsonFormat;
using format::kTextFormat;

// ------------------------------------------------------------------------------------------
// Helpers

static const AttrSpec kFmtLevel[] = {{.name = "level", .default_value = 1, .validate = "number"}};
static const MarkSpec kFmtStrong[] = {{.name = "strong"}};

// heading {size} -> heading {level} (TS: level = Number(size)).
static void fmt_heading_migrate(const json::Value& node, u32 from, Arena& arena, Array<json::Value>& out) {
  if (from >= 2) {
    out.push(node);
    return;
  }
  const json::Value& size = node.find("attrs").find("size");
  String digits(size.string());
  f64 level = size.is_number() ? size.num : atof(digits.c_str());
  json::Member attrs[] = {{"level", json::make_number(level)}};
  Array<json::Member> members;
  for (const json::Member& m : node.object())
    members.push(m.key == Str("attrs") ? json::Member{m.key, json::make_object(arena, {attrs, 1})} : m);
  out.push(json::make_object(arena, members.slice()));
}

static const NodeSpec kFmtHeading[] = {{.name = "heading", .content = "inline*", .group = "block", .attrs = {kFmtLevel, 1}}};
static const NodeSpec kFmtHeadingV2[] = {
    {.name = "heading", .content = "inline*", .group = "block", .attrs = {kFmtLevel, 1}, .version = 2, .migrate = fmt_heading_migrate}};

static StateRef fmt_heading_state(bool v2) {
  PluginSpec spec{.name = "heading"};
  spec.schema.nodes = {v2 ? kFmtHeadingV2 : kFmtHeading, 1};
  spec.schema.marks = {kFmtStrong, 1};
  PluginRef plugin = plugin_create(spec);
  String err;
  StateRef s = state_create({.plugins = {&plugin, 1}}, &err);
  if (!s) IW_PANIC("format test state: %s", err.c_str());
  return s;
}

static bool fmt_parse(Arena& arena, Str text, json::Value* out) { return json::parse(text, arena, out, nullptr, {.copy_strings = true}); }

// The canonical JSON written without the memo (expected output for the memoized codec).
static String fmt_plain_json(const Schema* schema, const Node* doc) {
  String body;
  format::VersionLog found;
  format::write_node_json(body, doc, &found);
  format::dedupe_versions(found);
  Array<format::TypeVersion> current;
  format::type_versions(schema, current);
  String out;
  format::write_envelope_head(out, current.slice(), found.slice());
  out.append(body.str());
  out.append('}');
  return out;
}

static bool fmt_has_loss(const Decoded& d, Str type, Str reason, Str fallback = Str()) {
  for (const format::Loss& l : d.losses)
    if (l.type.str() == type && l.reason.str() == reason && l.fallback.str() == fallback) return true;
  return false;
}

static Decoded fmt_load(const Schema* schema, Str text) { return format::codec_for(schema, &kJsonFormat)->decode(text); }

// ------------------------------------------------------------------------------------------
// Ported from format.test.ts

TEST(format_placeholders_round_trip) {
  MODEL_LEAK_CHECK();
  StateRef state = fmt_heading_state(false);
  const Str saved =
      R"({"type":"doc","content":[{"type":"widget","attrs":{"size":3},"content":[{"type":"paragraph"}]},)"
      R"({"type":"paragraph","content":[{"type":"text","text":"hi "},{"type":"emoji","attrs":{"name":"wave"}},)"
      R"({"type":"text","text":"glow","marks":[{"type":"glow","attrs":{"c":1}}]}]}]})";
  String envelope("{\"format\":\"inkwell\",\"v\":1,\"doc\":");
  envelope.append(saved);
  envelope.append('}');
  Decoded d = format::deserialize(*state, &kJsonFormat, envelope.str());
  REQUIRE(d.doc);
  EXPECT_EQ(d.doc->to_string().str(), "doc(unknown_block, paragraph(\"hi \", unknown_inline, unknown_mark(\"glow\")))");
  REQUIRE_EQ(d.losses.len, 3u);
  EXPECT_EQ(d.losses[0].type.str(), "widget");
  EXPECT_EQ(d.losses[0].fallback.str(), "placeholder");
  EXPECT_EQ(d.losses[1].type.str(), "emoji");
  EXPECT_EQ(d.losses[1].fallback.str(), "placeholder");
  EXPECT_EQ(d.losses[2].type.str(), "glow");
  EXPECT_EQ(d.losses[2].fallback.str(), "placeholder");
  EXPECT_EQ(d.losses[1].path.len, 2u);
  Encoded e = format::serialize(*state, &kJsonFormat, d.doc.get());
  Arena arena{};
  json::Value out, want;
  REQUIRE(fmt_parse(arena, e.data.str(), &out));
  REQUIRE(fmt_parse(arena, saved, &want));
  EXPECT(json::equal(out.find("doc"), want));
  EXPECT(!out.has("types"));
  arena_destroy(arena);
}

// An inline placeholder keeps its marks on the node, not in its payload: a mark that does not load
// is dropped once, and saving and loading again gives the same document (found by the fuzzers).
TEST(format_inline_placeholder_marks_stay_on_the_node) {
  MODEL_LEAK_CHECK();
  StateRef state = fmt_heading_state(false);
  const Str saved = R"({"type":"doc","content":[{"type":"paragraph","content":[)"
                    R"({"type":"emoji","text":"a","marks":[{"t":"glow"},{"type":"strong"}]}]}]})";
  Decoded d = format::deserialize(*state, &kJsonFormat, saved);
  REQUIRE(d.doc);
  EXPECT_EQ(d.doc->to_string().str(), "doc(paragraph(strong(unknown_inline)))");
  EXPECT(fmt_has_loss(d, "?", "Malformed mark"));
  Encoded e = format::serialize(*state, &kJsonFormat, d.doc.get());
  Decoded again = format::deserialize(*state, &kJsonFormat, e.data.str());
  REQUIRE(again.doc);
  EXPECT(again.doc->eq(d.doc.get()));
  EXPECT_EQ(format::serialize(*state, &kJsonFormat, again.doc.get()).data.str(), e.data.str());
}

// A repeated key keeps its first value (as lookups see it), small and large objects alike, so a
// payload equals itself and its reload (found by the fuzzers).
TEST(format_repeated_keys_keep_the_first) {
  MODEL_LEAK_CHECK();
  StateRef state = fmt_heading_state(false);
  String saved(R"({"type":"doc","content":[{"type":"widget","x":1,"x":2,"big":{)");
  for (u32 i = 0; i < 20; i++) saved.appendf("\"k%u\":%u,", i, i);
  saved.append(R"("k3":99}}]})");
  Decoded d = format::deserialize(*state, &kJsonFormat, saved.str());
  REQUIRE(d.doc);
  EXPECT(d.doc->eq(d.doc.get()));
  Encoded e = format::serialize(*state, &kJsonFormat, d.doc.get());
  EXPECT(find(e.data.str(), "\"x\":1") >= 0);
  EXPECT(find(e.data.str(), "\"x\":2") < 0);
  EXPECT(find(e.data.str(), "\"k3\":3,") >= 0);
  EXPECT(find(e.data.str(), "99") < 0);
  Decoded again = format::deserialize(*state, &kJsonFormat, e.data.str());
  REQUIRE(again.doc);
  EXPECT(again.doc->eq(d.doc.get()));
}

TEST(format_migrations_and_envelope_versions) {
  MODEL_LEAK_CHECK();
  StateRef state = fmt_heading_state(true);
  Decoded d = format::deserialize(
      *state, &kJsonFormat, R"({"type":"doc","content":[{"type":"heading","attrs":{"size":"2"},"content":[{"type":"text","text":"T"}]}]})");
  REQUIRE(d.doc);
  EXPECT_EQ(d.doc->first_child()->attr("level").num, 2.0);
  EXPECT_EQ(d.losses.len, 0u);
  Encoded e = format::serialize(*state, &kJsonFormat, d.doc.get());
  EXPECT(starts_with(e.data.str(), R"({"format":"inkwell","v":1,"types":{"heading":2},"doc":)"));
  // A save of the current version is not migrated again.
  Decoded again = format::deserialize(*state, &kJsonFormat, e.data.str());
  REQUIRE(again.doc);
  EXPECT(again.doc->eq(d.doc.get()));
  // Envelopes from a newer inkwell are refused.
  Decoded newer = format::deserialize(*state, &kJsonFormat, R"({"format":"inkwell","v":2,"doc":{"type":"doc"}})");
  EXPECT(!newer.doc && newer.error);
}

TEST(format_invalid_attributes_fall_back) {
  MODEL_LEAK_CHECK();
  StateRef state = fmt_heading_state(false);
  Decoded d = format::deserialize(*state, &kJsonFormat, R"({"type":"doc","content":[{"type":"heading","attrs":{"level":"big","extra":1}}]})");
  REQUIRE(d.doc);
  EXPECT_EQ(d.doc->first_child()->attr("level").num, 1.0);
  REQUIRE_EQ(d.losses.len, 2u);
  EXPECT_EQ(d.losses[0].reason.str(), "Unsupported attribute extra");
  EXPECT_EQ(d.losses[1].reason.str(), "Invalid value for attribute level");
  EXPECT_EQ(d.losses[1].fallback.str(), "default");
}

TEST(format_json_memo_matches_plain_writer_across_edits) {
  // Plugins and the shared schema first: their first creation fills static caches the leak check
  // would count.
  Array<PluginRef> plugins;
  real_plugins(plugins, false);
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  String text;
  Array<NodeRef> blocks;
  for (i32 i = 0; i < 400; i++) {
    text.clear();
    text.appendf("paragraph %d with some \"quoted\" text \xC3\xA9", i);
    NodeRef t = text_node(schema, text.str());
    blocks.push(schema->node_type("paragraph")->create_with(nullptr, t.get()));
  }
  Fragment content = Fragment::from_array(Slice<const Node* const>((const Node* const*)blocks.data, blocks.len));
  NodeRef doc = schema->top_node_type->create(nullptr, &content);
  String err;
  StateRef state = state_create({.schema = schema, .doc = doc.get(), .plugins = plugins.slice()}, &err);
  REQUIRE(state);
  format::Codec* codec = format::codec_for(state->config.get(), &kJsonFormat);
  EXPECT(codec == format::codec_for(state->config.get(), &kJsonFormat));
  Rng rng{7};
  for (i32 round = 0; round < 40; round++) {
    Encoded e = codec->encode(state->doc.get());
    String want = fmt_plain_json(schema, state->doc.get());
    EXPECTF(e.data.str() == want.str(), "round %d: memoized JSON differs", round);
    if (round % 8 == 0) {
      Decoded d = codec->decode(e.data.str());
      REQUIRE(d.doc);
      EXPECT(d.doc->eq(state->doc.get()));
      EXPECT_EQ(d.losses.len, 0u);
    }
    Transaction tr = state->tr();
    i32 pos = 1 + (i32)rng.below((u32)state->doc->content_size() - 2);
    ResolvedPos rp = resolve(state->doc.get(), pos);
    if (rp.parent()->inline_content()) {
      i32 at = rp.start() + min(3, rp.parent()->content_size());
      if (round % 3 == 0 && !inside_char(resolve(state->doc.get(), at))) tr.split(at);
      else tr.insert_text("x", rp.start());
    }
    state = state->apply(tr);
  }
}

TEST(format_json_records_unknown_versions_on_memo_hits) {
  MODEL_LEAK_CHECK();
  const Schema* schema = real_schema();
  String saved("{\"format\":\"inkwell\",\"v\":1,\"types\":{\"widget\":3},\"doc\":{\"type\":\"doc\",\"content\":[");
  for (i32 i = 0; i < 200; i++) {
    saved.appendf("%s{\"type\":\"paragraph\",\"content\":[{\"type\":\"text\",\"text\":\"block number %d of the document\"}]}", i ? "," : "", i);
    if (i == 100) saved.append(",{\"type\":\"widget\",\"attrs\":{\"x\":1}}");
  }
  saved.append("]}}");
  Decoded d = fmt_load(schema, saved.str());
  REQUIRE(d.doc);
  EXPECT(fmt_has_loss(d, "widget", "Unknown node type", "placeholder"));
  format::Codec* codec = format::codec_for(schema, &kJsonFormat);
  Encoded first = codec->encode(d.doc.get());
  Encoded second = codec->encode(d.doc.get());
  EXPECT(first.data.str() == saved.str());
  EXPECT(second.data.str() == saved.str());
}

// ------------------------------------------------------------------------------------------
// Lenient loading and repair (C++ additions: every decoded document is valid)

TEST(format_lenient_loading_repairs_content) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  const Schema* schema = real_schema();
  {
    Decoded d = fmt_load(schema, R"({"type":"doc","content":[{"type":"text","text":"loose"},{"type":"text","text":"!","marks":[{"type":"em"}]}]})");
    REQUIRE(d.doc);
    EXPECT_DOC(d.doc, doc(p("loose", em("!"))));
  }
  {
    Decoded d = fmt_load(schema, R"({"type":"doc","content":[{"type":"paragraph","content":[{"type":"paragraph"},{"type":"text","text":"a"}]}]})");
    REQUIRE(d.doc);
    EXPECT_DOC(d.doc, doc(p("a")));
    EXPECT(fmt_has_loss(d, "paragraph", "Invalid content"));
  }
  {
    Decoded d = fmt_load(schema, R"({"type":"doc","content":[{"type":"code_block","content":[{"type":"text","text":"x","marks":[{"type":"strong"}]}]}]})");
    REQUIRE(d.doc);
    EXPECT_DOC(d.doc, doc(pre("x")));
    EXPECT(fmt_has_loss(d, "strong", "Mark not allowed in code_block"));
  }
  {
    Decoded d = fmt_load(schema, R"({"type":"doc","content":[{"type":"bullet_list"}]})");
    REQUIRE(d.doc);
    EXPECT_DOC(d.doc, doc(ul(li(p()))));
  }
  {
    // A block placeholder in inline content becomes an inline one (the payload is kept).
    Decoded d = fmt_load(
        schema, R"({"type":"doc","content":[{"type":"paragraph","content":[{"type":"unknown_block","attrs":{"json":{"type":"w"},"version":2}}]}]})");
    REQUIRE(d.doc);
    EXPECT_EQ(d.doc->to_string().str(), "doc(paragraph(unknown_inline))");
    String back;
    format::write_node_json(back, d.doc.get());
    EXPECT_EQ(back.str(), R"({"type":"doc","content":[{"type":"paragraph","content":[{"type":"w"}]}]})");
  }
  {
    // Not a document: wrapped when it is a block, otherwise an empty document.
    Decoded d = fmt_load(schema, R"({"type":"paragraph","content":[{"type":"text","text":"p"}]})");
    REQUIRE(d.doc);
    EXPECT_DOC(d.doc, doc(p("p")));
    Decoded e = fmt_load(schema, "42");
    REQUIRE(e.doc);
    EXPECT_DOC(e.doc, doc(p()));
    EXPECT(fmt_has_loss(e, "?", "Malformed node"));
    EXPECT(fmt_has_loss(e, "?", "Not a document", "empty document"));
    Decoded f = fmt_load(schema, "{not json");
    EXPECT(!f.doc && f.error);
  }
  {
    // Repeats fold into one loss with a count; unknown marks keep their payload.
    Decoded d = fmt_load(schema,
                         R"({"type":"doc","content":[{"type":"gizmo"},{"type":"gizmo"},{"type":"paragraph","content":[)"
                         R"({"type":"text","text":"g","marks":[{"type":"glow","attrs":{"c":[1,{"d":null}]}}]}]}]})");
    REQUIRE(d.doc);
    REQUIRE_EQ(d.losses.len, 2u);
    EXPECT_EQ(d.losses[0].count, 2u);
    String back;
    format::write_node_json(back, d.doc.get());
    EXPECT_EQ(back.str(),
              R"({"type":"doc","content":[{"type":"gizmo"},{"type":"gizmo"},{"type":"paragraph","content":[)"
              R"({"type":"text","text":"g","marks":[{"type":"glow","attrs":{"c":[1,{"d":null}]}}]}]}]})");
  }
  {
    // Invalid UTF-8 becomes U+FFFD.
    Decoded d = fmt_load(schema, "{\"type\":\"doc\",\"content\":[{\"type\":\"paragraph\",\"content\":[{\"type\":\"text\",\"text\":\"a\xFF b\"}]}]}");
    REQUIRE(d.doc);
    EXPECT_DOC(d.doc, doc(p("a\xEF\xBF\xBD b")));
  }
}

// ------------------------------------------------------------------------------------------
// Plain text

TEST(format_plain_text) {
  REAL_SCHEMA();
  MODEL_LEAK_CHECK();
  const Schema* schema = real_schema();
  format::Codec* codec = format::codec_for(schema, &kTextFormat);
  Tagged d = doc(h1("Title"), p("a", br(), strong("b")), ul(li(p("item"))), hr(), img(""));
  Encoded e = codec->encode(d.get());
  EXPECT_EQ(e.data.str(), "Title\na\nb\nitem\n---");
  REQUIRE_EQ(e.losses.len, 2u);
  EXPECT_EQ(e.losses[0].type.str(), "strong");
  EXPECT_EQ(e.losses[0].reason.str(), "Marks are not kept in plain text");
  EXPECT_EQ(e.losses[1].type.str(), "image");
  EXPECT_EQ(e.losses[1].reason.str(), "No plain text form");
  Decoded back = codec->decode("one\n\ntwo \xFF");
  REQUIRE(back.doc);
  EXPECT_DOC(back.doc, doc(p("one"), p(), p("two \xEF\xBF\xBD")));
  static const format::TextOptions kBlank = {.block_separator = "\n\n"};
  static const format::Format kBlankText = {.name = "text", .create = kTextFormat.create, .options = &kBlank};
  EXPECT_EQ(format::codec_for(schema, &kBlankText)->encode(doc(p("x"), p("y")).get()).data.str(), "x\n\ny");
}

}  // namespace iw::test_model
