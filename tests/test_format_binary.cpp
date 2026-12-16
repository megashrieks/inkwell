// The binary format and the chunked container (port of inkwell-ts packages/format-binary tests plus
// the C++ additions): lossless round trips against the JSON format, placeholders and migrations,
// version checks, damaged input and incremental chunk updates.
#include "model_plugins.h"
#include "format/binary.h"
#include "format/format.h"
#include "model/perf.h"

namespace iw::test_model {

using format::ChunkedDoc;
using format::ChunkUpdate;
using format::Decoded;
using format::Encoded;
using format::kBinaryFormat;
using format::kJsonFormat;

static const format::BinaryOptions kBinStoredOptions = {.compression = format::kStoredCompressorId};
static const format::Format kBinStored = {.name = "binary-stored", .create = kBinaryFormat.create, .options = &kBinStoredOptions};
static const format::Format* const kBinFormats[] = {&kBinaryFormat, &kBinStored};

static Decoded bin_json_load(const Schema* schema, Str text) { return format::codec_for(schema, &kJsonFormat)->decode(text); }
static String bin_json(const Schema* schema, const Node* doc) { return format::codec_for(schema, &kJsonFormat)->encode(doc).data.clone(); }

// Encodes doc in both binary variants and checks they decode to the same document with the losses
// the JSON format reports (placeholders are reported again on every load), re-encode to the same
// bytes and save the same JSON.
static void bin_check_round_trip(const Schema* schema, const Node* doc, const char* what) {
  u32 json_losses = bin_json_load(schema, bin_json(schema, doc).str()).losses.len;
  for (const format::Format* f : kBinFormats) {
    format::Codec* codec = format::codec_for(schema, f);
    Encoded e = codec->encode(doc);
    EXPECTF(format::is_binary_doc(e.data.str()), "%s: magic", what);
    EXPECTF(e.losses.len == 0, "%s: encode losses", what);
    Decoded d = codec->decode(e.data.str());
    EXPECTF(d.doc, "%s (%.*s): %s", what, (int)f->name.len(), f->name.ptr, d.error ? d.error : "");
    if (!d.doc) continue;
    EXPECTF(d.doc->eq(doc), "%s (%.*s): document differs", what, (int)f->name.len(), f->name.ptr);
    EXPECTF(d.losses.len == json_losses, "%s: %u losses, JSON %u", what, d.losses.len, json_losses);
    EXPECTF(d.doc->check() == nullptr, "%s: invalid result", what);
    Encoded again = codec->encode(d.doc.get());
    EXPECTF(again.data.str() == e.data.str(), "%s: re-encoding differs", what);
    EXPECTF(bin_json(schema, d.doc.get()).str() == bin_json(schema, doc).str(), "%s: JSON differs", what);
  }
}

// A document of count paragraphs and headings with marks, links and lists (the bench fixture).
static NodeRef bin_fixture(u32 count) {
  String text = fixture_json(count);
  Decoded d = bin_json_load(real_schema(), text.str());
  IW_CHECK(d.doc);
  return d.doc;
}

TEST(binary_round_trips_random_documents) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  Rng rng{31};
  char what[32];
  for (u32 i = 0; i < 150; i++) {
    NodeRef doc = random_doc_for(schema, rng);
    snprintf(what, sizeof what, "random doc %u", i);
    bin_check_round_trip(schema, doc.get(), what);
  }
}

TEST(binary_round_trips_fixture_and_is_smaller) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  NodeRef doc = bin_fixture(400);
  bin_check_round_trip(schema, doc.get(), "fixture");
  String json = bin_json(schema, doc.get());
  Encoded packed = format::codec_for(schema, &kBinaryFormat)->encode(doc.get());
  Encoded stored = format::codec_for(schema, &kBinStored)->encode(doc.get());
  EXPECTF(stored.data.len() < json.len() / 2, "stored %zu vs JSON %zu", stored.data.len(), json.len());
  EXPECTF(packed.data.len() < stored.data.len() / 2, "deflated %zu vs stored %zu", packed.data.len(), stored.data.len());
  // Tables of attributes in a document; empty documents.
  NodeRef table = bench_table(schema, 30, 5);
  NodeRef table_doc = schema->top_node_type->create_with(nullptr, table.get());
  bin_check_round_trip(schema, table_doc.get(), "table");
  NodeRef empty = schema->top_node_type->create_and_fill();
  bin_check_round_trip(schema, empty.get(), "empty");
}

TEST(binary_attribute_values_round_trip) {
  MODEL_LEAK_CHECK();
  StateRef state = state_create({}, nullptr);
  REQUIRE(state);
  const Schema* schema = state->schema();
  // Placeholders keep arbitrary JSON: every value kind, numbers of every shape, repeated strings
  // and keys (interned), long strings and nesting.
  String saved("{\"format\":\"inkwell\",\"v\":1,\"doc\":{\"type\":\"doc\",\"content\":[");
  saved.append(R"({"type":"widget","attrs":{"n":[0,1,-1,127,128,-128,16384,9007199254740992,-9007199254740992,)"
               R"(9007199254740994,0.5,-2.25,1e300,-1e-300,123456789.125],"b":[true,false,null],)"
               R"("s":["x","x","y","x",""],"o":{"k":{"k":{"k":[]}},"e":{}},"widget":"widget"}},)");
  saved.append("{\"type\":\"paragraph\",\"content\":[{\"type\":\"text\",\"text\":\"a\"},{\"type\":\"chip\",\"attrs\":{\"long\":\"");
  for (u32 i = 0; i < 300; i++) saved.append('z');
  saved.append("\"},\"marks\":[{\"type\":\"glow\"}]},{\"type\":\"text\",\"text\":\"b\",\"marks\":[{\"type\":\"glow\",\"attrs\":{\"c\":[1,{\"d\":2}]}}]}]},");
  saved.append("{\"type\":\"deep\",\"attrs\":{\"v\":");
  for (u32 i = 0; i < 200; i++) saved.append('[');
  for (u32 i = 0; i < 200; i++) saved.append(']');
  saved.append("}}]}}");
  Decoded d = bin_json_load(schema, saved.str());
  REQUIRE(d.doc);
  EXPECT(d.losses.len >= 4);
  bin_check_round_trip(schema, d.doc.get(), "placeholder values");
  // The JSON saved from the binary round trip is the input, value for value.
  Decoded back = format::codec_for(schema, &kBinaryFormat)->decode(format::codec_for(schema, &kBinaryFormat)->encode(d.doc.get()).data.str());
  REQUIRE(back.doc);
  String out = bin_json(schema, back.doc.get());
  Arena arena{};
  json::Value a, b;
  REQUIRE(json::parse(out.str(), arena, &a));
  REQUIRE(json::parse(saved.str(), arena, &b));
  EXPECT(json::equal(a.find("doc"), b.find("doc")));
  arena_destroy(arena);
}

// Heading with a level, a strong mark, and a v2 heading whose migration doubles the level.
static const AttrSpec kBinLevel[] = {{.name = "level", .default_value = 1, .validate = "number"}};
static const MarkSpec kBinStrong[] = {{.name = "strong"}};
static void bin_heading_migrate(const json::Value& node, u32 from, Arena& arena, Array<json::Value>& out) {
  if (from >= 2) {
    out.push(node);
    return;
  }
  json::Member attrs[] = {{"level", json::make_number(node.find("attrs").find("level").number_or(1) * 2)}};
  Array<json::Member> members;
  for (const json::Member& m : node.object())
    if (m.key != Str("attrs")) members.push(m);
  members.push({"attrs", json::make_object(arena, {attrs, 1})});
  out.push(json::make_object(arena, members.slice()));
}
static const NodeSpec kBinHeading[] = {{.name = "heading", .content = "inline*", .group = "block", .attrs = {kBinLevel, 1}}};
static const NodeSpec kBinHeadingV2[] = {
    {.name = "heading", .content = "inline*", .group = "block", .attrs = {kBinLevel, 1}, .version = 2, .migrate = bin_heading_migrate}};

static StateRef bin_state(i32 heading_version) {
  PluginSpec spec{.name = "heading"};
  if (heading_version) spec.schema.nodes = {heading_version == 2 ? kBinHeadingV2 : kBinHeading, 1};
  if (heading_version) spec.schema.marks = {kBinStrong, 1};
  PluginRef plugin = plugin_create(spec);
  String err;
  StateRef s = state_create({.plugins = {&plugin, heading_version ? 1u : 0u}}, &err);
  if (!s) IW_PANIC("binary test state: %s", err.c_str());
  return s;
}

static NodeRef bin_heading_doc(const Schema* s, i32 level) {
  NodeRef t = text_node(s, "Title");
  NodeRef h = s->node_type("heading")->create_with(attrs(s->node_type("heading"), "level", level).get(), t.get());
  MarkRef strong = s->mark_type("strong")->create();
  MarkSetRef set = add_to_set(strong.get(), nullptr);
  NodeRef bold = text_node(s, "bold", set.get());
  NodeRef p = s->node_type("paragraph")->create_with(nullptr, bold.get());
  const Node* kids[] = {h.get(), p.get()};
  Fragment content = Fragment::from_array({kids, 2});
  return s->top_node_type->create(nullptr, &content);
}

TEST(binary_placeholders_restore_and_revive) {
  MODEL_LEAK_CHECK();
  StateRef full = bin_state(1);
  StateRef bare = bin_state(0);
  NodeRef doc = bin_heading_doc(full->schema(), 3);
  Encoded saved = format::serialize(*full, &kBinaryFormat, doc.get());
  // Without the plugin: placeholders for the heading and the mark, reported as losses.
  Decoded d = format::deserialize(*bare, &kBinaryFormat, saved.data.str());
  REQUIRE(d.doc);
  EXPECT_EQ(d.doc->to_string().str(), "doc(unknown_block, paragraph(unknown_mark(\"bold\")))");
  EXPECT_EQ(d.losses.len, 2u);
  // The placeholders survive a binary save there and come back to life with the plugin.
  Encoded kept = format::serialize(*bare, &kBinaryFormat, d.doc.get());
  bin_check_round_trip(bare->schema(), d.doc.get(), "placeholders");
  Decoded revived = format::deserialize(*full, &kBinaryFormat, kept.data.str());
  REQUIRE(revived.doc);
  EXPECT(revived.doc->eq(doc.get()));
  EXPECT_EQ(revived.losses.len, 0u);
  // The same as through JSON.
  Decoded via_json = format::deserialize(*bare, &kJsonFormat, format::serialize(*full, &kJsonFormat, doc.get()).data.str());
  REQUIRE(via_json.doc);
  EXPECT(via_json.doc->eq(d.doc.get()));
}

TEST(binary_migrations_and_versions) {
  MODEL_LEAK_CHECK();
  StateRef v1 = bin_state(1);
  StateRef v2 = bin_state(2);
  NodeRef doc = bin_heading_doc(v1->schema(), 3);
  Encoded saved = format::serialize(*v1, &kBinaryFormat, doc.get());
  // An older save migrates (through the lenient loader).
  Decoded d = format::deserialize(*v2, &kBinaryFormat, saved.data.str());
  REQUIRE(d.doc);
  EXPECT_EQ(d.doc->first_child()->attr("level").num, 6.0);
  EXPECT_EQ(d.losses.len, 0u);
  // A save of the current version is not migrated again.
  Encoded current = format::serialize(*v2, &kBinaryFormat, d.doc.get());
  Decoded again = format::deserialize(*v2, &kBinaryFormat, current.data.str());
  REQUIRE(again.doc);
  EXPECT(again.doc->eq(d.doc.get()));
  // A placeholder of a newer type version keeps its version through a binary save.
  StateRef bare = bin_state(0);
  Decoded held = format::deserialize(*bare, &kBinaryFormat, current.data.str());
  REQUIRE(held.doc);
  Encoded resaved = format::serialize(*bare, &kBinaryFormat, held.doc.get());
  Decoded back = format::deserialize(*v2, &kBinaryFormat, resaved.data.str());
  REQUIRE(back.doc);
  EXPECT(back.doc->eq(d.doc.get()));
  // Newer and unknown versions of the container are refused.
  String newer = current.data.clone();
  newer.buf[4] = (char)(format::kBinaryVersion + 1);
  Decoded refused = format::deserialize(*v2, &kBinaryFormat, newer.str());
  EXPECT(!refused.doc && refused.error);
  EXPECT(!format::deserialize(*v2, &kBinaryFormat, "INKB").doc);
  EXPECT(!format::deserialize(*v2, &kBinaryFormat, "{\"type\":\"doc\"}").doc);
}

// Decoding must not crash on any input and must give valid documents when it succeeds.
static void bin_decode_any(const Schema* schema, const format::Format* f, Str data) {
  Decoded d = format::codec_for(schema, f)->decode(data);
  if (d.doc) EXPECT(d.doc->check() == nullptr && d.doc->type == schema->top_node_type);
  else EXPECT(d.error != nullptr);
}

TEST(binary_damaged_input) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  Rng rng{5};
  NodeRef doc = random_doc_for(schema, rng);
  for (const format::Format* f : kBinFormats) {
    String good = format::codec_for(schema, f)->encode(doc.get()).data.clone();
    for (usize n = 0; n < good.len(); n++) bin_decode_any(schema, f, sub(good.str(), 0, n));
    String bad;
    for (u32 round = 0; round < 3000; round++) {
      bad = good.clone();
      for (u32 k = 1 + rng.below(4); k > 0; k--) bad.buf[5 + rng.below((u32)bad.len() - 5)] = (char)rng.below(256);
      bin_decode_any(schema, f, bad.str());
    }
  }
  // Huge counts and sizes: nothing is allocated for what the bytes cannot hold.
  const u8 huge[][24] = {
      {'I', 'N', 'K', 'B', 1, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F},
      {'I', 'N', 'K', 'B', 1, 1, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F, 0x03, 0x00},
      {'I', 'N', 'K', 'B', 1, 0, 3, 0xFF, 0xFF, 0x7F, 0, 0, 0},
      {'I', 'N', 'K', 'B', 1, 0, 1, 0, 9, 1, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F, 0, 0, 0, 0, 0, 0, 0},
      {'I', 'N', 'K', 'B', 1, 7, 1, 2, 3},
      {'I', 'N', 'K', 'B', 0, 0, 0, 0},
  };
  for (const auto& h : huge) bin_decode_any(schema, &kBinaryFormat, Str((const char*)h, sizeof h));
}

TEST(binary_invalid_content_takes_the_lenient_path) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  // Bad UTF-8 in a stored file: decoded like the JSON loader would (scrubbed, reported).
  NodeRef doc = bin_fixture(3);
  String data = format::codec_for(schema, &kBinStored)->encode(doc.get()).data.clone();
  Str s = data.str();
  usize at = 0;
  while (at + 1 < s.len() && !(s.ptr[at] >= 'a' && s.ptr[at] <= 'z' && s.ptr[at + 1] >= 'a' && s.ptr[at + 1] <= 'z' && at > 200)) at++;
  REQUIRE(at + 1 < s.len());
  data.buf[at] = (char)0xFF;
  Decoded d = format::codec_for(schema, &kBinStored)->decode(data.str());
  REQUIRE(d.doc);
  EXPECT(d.doc->check() == nullptr);
  EXPECT(!d.doc->eq(doc.get()));
}

// Bad UTF-8 in a placeholder's type name or payload, or in text, reads as U+FFFD, as the JSON
// loader reads it, so the document saves and loads the same through JSON (found by the fuzzers).
// Many distinct placeholder names and versions encode and decode through the tables' name lookups.
TEST(binary_bad_utf8_in_names_and_values) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  String text("{\"type\":\"doc\",\"content\":[{\"type\":\"wqzget\",\"attrs\":{\"src\":\"wqzsrc\"}},");
  text.append("{\"type\":\"paragraph\",\"content\":[{\"type\":\"text\",\"text\":\"wqztext\"}]}");
  for (u32 i = 0; i < 3000; i++) text.appendf(",{\"type\":\"unknown_block\",\"attrs\":{\"json\":{\"type\":\"kind%u\"},\"version\":%u}}", i, i % 3 + 1);
  text.append("]}");
  Decoded loaded = bin_json_load(schema, text.str());
  REQUIRE(loaded.doc);
  bin_check_round_trip(schema, loaded.doc.get(), "many placeholders");
  String data = format::codec_for(schema, &kBinStored)->encode(loaded.doc.get()).data.clone();
  u32 patched = 0;
  for (isize at = 0; (at = find(data.str(), "wqz", (usize)at)) >= 0; at++, patched++) data.buf[(usize)at + 1] = (char)0xFF;
  EXPECT(patched >= 3);
  Decoded d = format::codec_for(schema, &kBinStored)->decode(data.str());
  REQUIRE(d.doc);
  EXPECT(d.doc->check() == nullptr);
  String json = bin_json(schema, d.doc.get());
  EXPECT(find(json.str(), "wqz") < 0);
  EXPECT(find(json.str(), "zget") >= 0 && find(json.str(), "zsrc") >= 0 && find(json.str(), "ztext") >= 0);
  Decoded again = bin_json_load(schema, json.str());
  REQUIRE(again.doc);
  EXPECT(again.doc->eq(d.doc.get()));
}

TEST(binary_deep_documents_match_json) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  // Blockquotes 500 deep: the loader keeps 400 levels, as from JSON.
  const NodeType* quote = schema->node_type("blockquote");
  NodeRef inner = schema->node_type("paragraph")->create_and_fill();
  for (i32 i = 0; i < 500; i++) inner = quote->create_with(nullptr, inner.get());
  NodeRef doc = schema->top_node_type->create_with(nullptr, inner.get());
  String json = bin_json(schema, doc.get());
  Decoded via_json = bin_json_load(schema, json.str());
  Decoded via_binary = format::codec_for(schema, &kBinaryFormat)->decode(format::codec_for(schema, &kBinaryFormat)->encode(doc.get()).data.str());
  REQUIRE(via_json.doc && via_binary.doc);
  EXPECT(via_binary.doc->eq(via_json.doc.get()));
  EXPECT_EQ(via_binary.losses.len, via_json.losses.len);
}

// paragraphs copies of a paragraph whose text carries marks unknown marks (x0, x1...): unknown
// marks exclude nothing, so they stack without limit.
static NodeRef bin_unknown_marks_doc(const Schema* schema, u32 marks, u32 paragraphs) {
  String text("{\"type\":\"doc\",\"content\":[{\"type\":\"paragraph\",\"content\":[{\"type\":\"text\",\"text\":\"a\",\"marks\":[");
  for (u32 i = 0; i < marks; i++) text.appendf("%s{\"type\":\"x%u\"}", i ? "," : "", i);
  text.append("]}]}]}");
  Decoded loaded = bin_json_load(schema, text.str());
  IW_CHECK(loaded.doc && set_count(loaded.doc->first_child()->first_child()->marks) == marks);
  Array<const Node*> kids;
  for (u32 i = 0; i < paragraphs; i++) kids.push(loaded.doc->first_child());
  Fragment content = Fragment::from_array(kids.slice());
  return schema->top_node_type->create(nullptr, &content);
}

// Same losses (type, reason, fallback and count), in the same order.
static void bin_expect_same_losses(const Decoded& a, const Decoded& b, const char* what) {
  REQUIRE_EQ(a.losses.len, b.losses.len);
  for (u32 i = 0; i < a.losses.len; i++) {
    const format::Loss& x = a.losses[i];
    const format::Loss& y = b.losses[i];
    EXPECTF(x.type.str() == y.type.str() && x.reason.str() == y.reason.str() && x.fallback.str() == y.fallback.str() && x.count == y.count,
            "%s: loss %u differs (%u, %u)", what, i, x.count, y.count);
  }
}

static u64 bin_allocs() { return heap_alloc_count() + mem_stats().allocs; }

// A mark set larger than any fixed buffer encodes, decodes and saves in chunks (review finding).
TEST(binary_mark_sets_over_64_marks) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  NodeRef doc = bin_unknown_marks_doc(schema, 65, 3);
  bin_check_round_trip(schema, doc.get(), "65 marks");
  ChunkedDoc chunks(schema);
  ChunkUpdate u = chunks.update(doc.get());
  REQUIRE_EQ(u.dirty.len, 1u);
  ChunkedDoc reopened(schema);
  Decoded d = reopened.load(u.index.str(), [&](u32 id, Str* bytes) {
    if (id != u.dirty[0].id) return false;
    *bytes = u.dirty[0].bytes.str();
    return true;
  });
  REQUIRE(d.doc);
  EXPECT(d.doc->eq(doc.get()));
}

// Dictionary entries that many nodes share (a mark set, an attribute set) are converted once by
// the lenient loader, not once per node, and the losses still count every node (review finding).
TEST(binary_shared_dictionaries_load_in_linear_time) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  format::Codec* codec = format::codec_for(schema, &kBinStored);
  {
    // 200 paragraphs share one set of 200 unknown marks.
    NodeRef doc = bin_unknown_marks_doc(schema, 200, 200);
    String data = codec->encode(doc.get()).data.clone();
    u64 before = bin_allocs();
    Decoded d = codec->decode(data.str());
    u64 work = bin_allocs() - before;
    REQUIRE(d.doc);
    EXPECT(d.doc->eq(doc.get()));
    EXPECTF(work < 20000, "%llu allocations for 200 nodes and 200 marks", (unsigned long long)work);
    bin_expect_same_losses(d, bin_json_load(schema, bin_json(schema, doc.get()).str()), "shared marks");
  }
  {
    // 200 blocks of a type with 1000 attributes share one attribute set, read without the type
    // (placeholders) and with a narrower version of it (unsupported attributes).
    Array<String> names;
    Array<AttrSpec> wide_attrs;
    Array<AttrInit> values;
    for (u32 i = 0; i < 1000; i++) names.emplace().appendf("a%u", i);
    for (u32 i = 0; i < 1000; i++) wide_attrs.push({.name = names[i].str(), .default_value = 0});
    for (u32 i = 0; i < 1000; i++) values.push({names[i].str(), Value(1)});
    const NodeSpec specs[] = {{.name = "wide", .content = "inline*", .group = "block", .attrs = {wide_attrs.data, 1000}},
                              {.name = "wide", .content = "inline*", .group = "block", .attrs = {wide_attrs.data, 1}}};
    auto make = [&](u32 which) {
      PluginSpec spec{.name = "wide"};
      spec.schema.nodes = {&specs[which], 1};
      PluginRef plugin = plugin_create(spec);
      String err;
      StateRef s = state_create({.plugins = {&plugin, 1}}, &err);
      IW_CHECK(s);
      return s;
    };
    StateRef full = make(0);
    StateRef narrow = make(1);
    StateRef bare = bin_state(0);
    const NodeType* wide = full->schema()->node_type("wide");
    AttrsRef a = wide->compute_attrs(values.slice());
    REQUIRE(a);
    NodeRef block = wide->create(a.get());
    Array<const Node*> kids;
    for (u32 i = 0; i < 200; i++) kids.push(block.get());
    Fragment content = Fragment::from_array(kids.slice());
    NodeRef doc = full->schema()->top_node_type->create(nullptr, &content);
    String data = format::serialize(*full, &kBinStored, doc.get()).data.clone();
    String json = format::serialize(*full, &kJsonFormat, doc.get()).data.clone();
    const StateRef* readers[] = {&narrow, &bare};
    for (const StateRef* r : readers) {
      u64 before = bin_allocs();
      Decoded d = format::deserialize(**r, &kBinStored, data.str());
      u64 work = bin_allocs() - before;
      REQUIRE(d.doc);
      EXPECTF(work < 30000, "%llu allocations for 200 nodes sharing 1000 attributes", (unsigned long long)work);
      Decoded via_json = format::deserialize(**r, &kJsonFormat, json.str());
      REQUIRE(via_json.doc);
      EXPECT(d.doc->eq(via_json.doc.get()));
      bin_expect_same_losses(d, via_json, "shared attributes");
    }
  }
}

// A reused shared conversion adds its losses again in constant time, however many it has: 50,000
// nodes share 2000 unknown marks, or 2000 attributes a narrower type does not know. Replaying
// every loss per node was 1e8 steps here and about 2.4e9 for a 1 MB file (review finding).
TEST(binary_shared_losses_replay_in_linear_time) {
  MODEL_LEAK_CHECK();
  const u32 k = 2000, n = 50000;
  u32 replay = perf_counter_id("format.loss_replay");
  auto load = [&](const EditorState& reader, Str data, u64* steps) {
    perf_reset();
    perf_enable();
    Decoded d = format::deserialize(reader, &kBinStored, data);
    perf_enable(false);
    *steps = perf_counter(replay);
    perf_reset();
    return d;
  };
  {
    StateRef state = bin_state(0);
    NodeRef doc = bin_unknown_marks_doc(state->schema(), k, n);
    String data = format::serialize(*state, &kBinStored, doc.get()).data.clone();
    u64 steps = 0;
    Decoded d = load(*state, data.str(), &steps);
    REQUIRE(d.doc);
    EXPECT(d.doc->eq(doc.get()));
    EXPECTF(steps <= k + n + 16, "%llu replay steps for %u nodes sharing %u marks", (unsigned long long)steps, n, k);
    REQUIRE_EQ(d.losses.len, k);
    bool counts = true;
    for (const format::Loss& l : d.losses) counts = counts && l.count == n && l.fallback.str() == "placeholder";
    EXPECT(counts);
  }
  {
    Array<String> names;
    Array<AttrSpec> wide_attrs;
    Array<AttrInit> values;
    for (u32 i = 0; i < k; i++) names.emplace().appendf("a%u", i);
    for (u32 i = 0; i < k; i++) wide_attrs.push({.name = names[i].str(), .default_value = 0});
    for (u32 i = 0; i < k; i++) values.push({names[i].str(), Value(1)});
    const NodeSpec specs[] = {{.name = "wide", .content = "inline*", .group = "block", .attrs = {wide_attrs.data, k}},
                              {.name = "wide", .content = "inline*", .group = "block", .attrs = {wide_attrs.data, 1}}};
    auto make = [&](u32 which) {
      PluginSpec spec{.name = "wide"};
      spec.schema.nodes = {&specs[which], 1};
      PluginRef plugin = plugin_create(spec);
      String err;
      StateRef s = state_create({.plugins = {&plugin, 1}}, &err);
      IW_CHECK(s);
      return s;
    };
    StateRef full = make(0);
    StateRef narrow = make(1);
    const NodeType* wide = full->schema()->node_type("wide");
    AttrsRef a = wide->compute_attrs(values.slice());
    REQUIRE(a);
    NodeRef block = wide->create(a.get());
    Array<const Node*> kids;
    for (u32 i = 0; i < n; i++) kids.push(block.get());
    Fragment content = Fragment::from_array(kids.slice());
    NodeRef doc = full->schema()->top_node_type->create(nullptr, &content);
    String data = format::serialize(*full, &kBinStored, doc.get()).data.clone();
    u64 steps = 0;
    Decoded d = load(*narrow, data.str(), &steps);
    REQUIRE(d.doc);
    EXPECT_EQ(d.doc->child_count(), (i32)n);
    EXPECTF(steps <= k + n + 16, "%llu replay steps for %u nodes sharing %u attributes", (unsigned long long)steps, n, k);
    REQUIRE_EQ(d.losses.len, k - 1);
    bool counts = true;
    for (const format::Loss& l : d.losses) counts = counts && l.count == n && starts_with(l.reason.str(), "Unsupported attribute ");
    EXPECT(counts);
  }
  {
    // Sets {tag} and {tag, flag} share the tag entry, whose attribute b the reader lacks: the
    // second set reuses the attributes inside its own conversion, and each of its reuses must
    // count them too.
    static const AttrSpec two[] = {{.name = "a", .default_value = 0}, {.name = "b", .default_value = 0}};
    const MarkSpec specs[] = {{.name = "tag", .attrs = {two, 2}}, {.name = "flag"}, {.name = "tag", .attrs = {two, 1}}};
    auto make = [&](u32 first) {
      PluginSpec spec{.name = "tags"};
      spec.schema.marks = {&specs[first], 2};
      PluginRef plugin = plugin_create(spec);
      String err;
      StateRef s = state_create({.plugins = {&plugin, 1}}, &err);
      IW_CHECK(s);
      return s;
    };
    StateRef full = make(0);
    StateRef narrow = make(1);
    const Schema* schema = full->schema();
    const AttrInit init[] = {{"a", Value(1)}, {"b", Value(1)}};
    AttrsRef attrs = schema->mark_type("tag")->compute_attrs({init, 2});
    REQUIRE(attrs);
    MarkRef tag = schema->mark_type("tag")->create(attrs.get());
    MarkRef flag = schema->mark_type("flag")->create();
    MarkSetRef one = add_to_set(tag.get(), nullptr);
    MarkSetRef both = add_to_set(flag.get(), one.get());
    NodeRef x = text_node(schema, "x", one.get());
    NodeRef y = text_node(schema, "y", both.get());
    Array<const Node*> runs;
    for (u32 i = 0; i < 1000; i++) runs.push(i % 2 ? y.get() : x.get());
    Fragment line = Fragment::from_array(runs.slice());
    NodeRef p = schema->node_type("paragraph")->create(nullptr, &line);
    NodeRef doc = schema->top_node_type->create_with(nullptr, p.get());
    String data = format::serialize(*full, &kBinStored, doc.get()).data.clone();
    String json = format::serialize(*full, &kJsonFormat, doc.get()).data.clone();
    u64 steps = 0;
    Decoded d = load(*narrow, data.str(), &steps);
    Decoded via_json = format::deserialize(*narrow, &kJsonFormat, json.str());
    REQUIRE(d.doc && via_json.doc);
    EXPECT(d.doc->eq(via_json.doc.get()));
    bin_expect_same_losses(d, via_json, "attributes reused in a set");
    REQUIRE_EQ(d.losses.len, 1u);
    EXPECT_EQ(d.losses[0].count, 1000u);
    EXPECT(steps <= 1000 + 16);
  }
}
// Valid encoder output always loads, however many nodes share large mark sets: one-character runs
// alternating between 2000 unknown marks and the same plus strong, with strong known and unknown
// (review finding).
TEST(binary_large_shared_mark_sets_always_load) {
  MODEL_LEAK_CHECK();
  StateRef full = bin_state(1);
  StateRef bare = bin_state(0);
  const Schema* schema = full->schema();
  NodeRef base = bin_unknown_marks_doc(schema, 2000, 1);
  const MarkSet* plain = base->first_child()->first_child()->marks;
  MarkRef strong = schema->mark_type("strong")->create();
  MarkSetRef bold = add_to_set(strong.get(), plain);
  REQUIRE_EQ(set_count(bold.get()), 2001u);
  NodeRef a = text_node(schema, "a", plain);
  NodeRef b = text_node(schema, "b", bold.get());
  Array<const Node*> runs;
  for (u32 i = 0; i < 100; i++) runs.push(i % 2 ? b.get() : a.get());
  Fragment line = Fragment::from_array(runs.slice());
  NodeRef p = schema->node_type("paragraph")->create(nullptr, &line);
  Array<const Node*> kids;
  for (u32 i = 0; i < 500; i++) kids.push(p.get());
  Fragment content = Fragment::from_array(kids.slice());
  NodeRef doc = schema->top_node_type->create(nullptr, &content);
  String data = format::serialize(*full, &kBinStored, doc.get()).data.clone();
  Decoded fast = format::deserialize(*full, &kBinStored, data.str());
  REQUIRE(fast.doc);
  EXPECT(fast.doc->eq(doc.get()));
  // Every unknown mark is kept as a placeholder and reported once per text node, as JSON does.
  REQUIRE_EQ(fast.losses.len, 2000u);
  EXPECT_EQ(fast.losses[0].count, 50000u);
  EXPECT_EQ(fast.losses[0].fallback.str(), Str("placeholder"));
  Decoded slow = format::deserialize(*bare, &kBinStored, data.str());
  REQUIRE(slow.doc);
  EXPECT_EQ(slow.doc->content_size(), doc->content_size());
  EXPECT_EQ(slow.doc->child_count(), 500);
  REQUIRE_EQ(slow.losses.len, 2001u);  // strong is unknown there too
}

// ------------------------------------------------------------------------------------------
// Chunked storage

struct BinStore {
  HashMap<u32, String> chunks;
  Array<u32> written;          // every id ever stored
  HashMap<u32, u8> committed;  // the chunks of the stored index
  String index;
  u32 count = 0;

  // A save in the documented order: the dirty chunks, then the index, the commit and the removals.
  // A crash before the index leaves the last saved version intact. write_some stores only the first
  // n dirty chunks (a save that failed or was interrupted).
  void write_some(const ChunkUpdate& u, u32 n) {
    for (u32 i = 0; i < n && i < u.dirty.len; i++) {
      const format::ChunkBytes& c = u.dirty[i];
      EXPECTF(!committed.contains(c.id), "dirty chunk %u overwrites a chunk of the stored index", c.id);
      String* s = chunks.find(c.id);
      if (!s || !s->len()) count++;
      chunks.set(c.id, c.bytes.clone());
      written.push(c.id);
    }
  }
  void write(const ChunkUpdate& u) { write_some(u, u.dirty.len); }
  void commit(ChunkedDoc& doc, const ChunkUpdate& u) {
    index = u.index.clone();
    EXPECT(doc.commit(u));
    // Removed ids an interrupted save never stored are skipped.
    for (u32 id : u.removed) {
      String* s = chunks.find(id);
      if (s && s->len()) {
        s->clear();
        count--;
      }
    }
    committed = HashMap<u32, u8>();
    for (u32 id : written) {
      const String* s = chunks.find(id);
      if (s && s->len()) committed.set(id, 1);
    }
  }
  void apply(ChunkedDoc& doc, const ChunkUpdate& u) {
    write(u);
    commit(doc, u);
  }
  Decoded load(ChunkedDoc& into) {
    return into.load(index.str(), [this](u32 id, Str* bytes) {
      const String* s = chunks.find(id);
      if (!s || !s->len()) return false;
      *bytes = s->str();
      return true;
    });
  }
};

static NodeRef bin_edit(const Schema* schema, const Node* doc, Rng& rng) {
  StateRef state = state_create({.schema = schema, .doc = doc}, nullptr);
  Transaction tr = state->tr();
  i32 pos = text_pos_near(doc, (i32)rng.below((u32)doc->content_size()));
  switch (rng.below(4)) {
    case 0: tr.insert_text("edit", pos); break;
    case 1: tr.split(pos); break;
    case 2: tr.delete_range(pos, min(pos + 1 + (i32)rng.below(40), doc->content_size() - 1)); break;
    default: {
      NodeRef p = schema->node_type("paragraph")->create_with(nullptr, text_node(schema, "new block").get());
      tr.insert(resolve(doc, pos).before(1), p.get());
    }
  }
  return state->apply(tr)->doc;
}

TEST(binary_chunks_update_incrementally) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  NodeRef doc = bin_fixture(3000);
  ChunkedDoc chunks(schema, {.target = 8192});
  BinStore store;
  ChunkUpdate first = chunks.update(doc.get());
  EXPECT_EQ(first.removed.len, 0u);
  EXPECTF(first.dirty.len > 20, "%u chunks", first.dirty.len);
  EXPECT_EQ(first.dirty.len, chunks.chunk_count());
  store.apply(chunks, first);
  // An edit rewrites the chunk holding it.
  i32 pos = middle(doc.get());
  u32 at = chunks.locate(pos);
  EXPECT(at != 0);
  StateRef state = state_create({.schema = schema, .doc = doc.get()}, nullptr);
  Transaction tr = state->tr();
  tr.insert_text("typed", pos);
  NodeRef edited = state->apply(tr)->doc;
  ChunkUpdate next = chunks.update(edited.get());
  // Under a new id, so the stored chunk stays until the new index is saved.
  REQUIRE_EQ(next.dirty.len, 1u);
  EXPECT(next.dirty[0].id != at);
  REQUIRE_EQ(next.removed.len, 1u);
  EXPECT_EQ(next.removed[0], at);
  EXPECT_EQ(chunks.locate(pos), next.dirty[0].id);
  store.apply(chunks, next);
  // Nothing changed: only the index.
  ChunkUpdate same = chunks.update(edited.get());
  EXPECT_EQ(same.dirty.len, 0u);
  // A reload keeps the layout: the next edit is incremental too.
  ChunkedDoc reopened(schema, {.target = 8192});
  Decoded d = store.load(reopened);
  REQUIRE(d.doc);
  EXPECT(d.doc->eq(edited.get()));
  EXPECT_EQ(d.losses.len, 0u);
  EXPECT_EQ(reopened.chunk_count(), chunks.chunk_count());
  StateRef s2 = state_create({.schema = schema, .doc = d.doc.get()}, nullptr);
  Transaction tr2 = s2->tr();
  tr2.insert_text("again", 3);
  NodeRef edited2 = s2->apply(tr2)->doc;
  ChunkUpdate after = reopened.update(edited2.get());
  EXPECT_EQ(after.dirty.len, 1u);
  EXPECT_EQ(after.removed.len, 1u);
  EXPECT(reopened.locate(-1) == 0 && reopened.locate(edited2->content_size()) == 0);
}

TEST(binary_chunks_nest_large_tables) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  NodeRef table = bench_table(schema, 800, 4);
  NodeRef intro = schema->node_type("paragraph")->create_with(nullptr, text_node(schema, "intro").get());
  const Node* kids[] = {intro.get(), table.get(), intro.get()};
  Fragment content = Fragment::from_array({kids, 3});
  NodeRef doc = schema->top_node_type->create(nullptr, &content);
  ChunkedDoc chunks(schema, {.target = 4096});
  BinStore store;
  ChunkUpdate first = chunks.update(doc.get());
  store.apply(chunks, first);
  EXPECTF(chunks.chunk_count() > 5, "%u chunks", chunks.chunk_count());
  // Typing in a cell deep in the table rewrites one of the table's chunks.
  i32 pos = text_pos_near(doc.get(), doc->content_size() * 3 / 4);
  u32 at = chunks.locate(pos);
  StateRef state = state_create({.schema = schema, .doc = doc.get()}, nullptr);
  Transaction tr = state->tr();
  tr.insert_text("x", pos);
  NodeRef edited = state->apply(tr)->doc;
  ChunkUpdate next = chunks.update(edited.get());
  REQUIRE_EQ(next.dirty.len, 1u);
  EXPECT(next.dirty[0].id != at);
  EXPECT(next.removed.len == 1 && next.removed[0] == at);
  EXPECT(next.dirty[0].bytes.len() < 4 * 4096);
  store.apply(chunks, next);
  ChunkedDoc reopened(schema, {.target = 4096});
  Decoded d = store.load(reopened);
  REQUIRE(d.doc);
  EXPECT(d.doc->eq(edited.get()));
  EXPECT_EQ(reopened.chunk_count(), chunks.chunk_count());
}

// A save interrupted after the chunks but before the index keeps the last saved version loadable,
// for edits that change a chunk's child count (Enter) or add table entries (the first bold), and
// the next save finishes cleanly (review finding).
TEST(binary_chunks_interrupted_save_keeps_the_last_saved_version) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  Array<NodeRef> paragraphs;
  Array<const Node*> kids;
  for (u32 i = 0; i < 2000; i++) {
    String text;
    text.appendf("paragraph number %u with some plain text", i);
    paragraphs.push(schema->node_type("paragraph")->create_with(nullptr, text_node(schema, text.str()).get()));
    kids.push(paragraphs.last().get());
  }
  Fragment content = Fragment::from_array(kids.slice());
  NodeRef doc = schema->top_node_type->create(nullptr, &content);
  ChunkedDoc chunks(schema, {.target = 4096});
  BinStore store;
  ChunkUpdate u = chunks.update(doc.get());
  store.apply(chunks, u);
  MarkRef strong = schema->mark_type("strong")->create();
  for (u32 edit = 0; edit < 3; edit++) {
    StateRef state = state_create({.schema = schema, .doc = doc.get()}, nullptr);
    Transaction tr = state->tr();
    i32 pos = text_pos_near(doc.get(), middle(doc.get()));
    if (edit == 0) tr.split(pos);
    else if (edit == 1) tr.add_mark(pos, pos + 4, strong.get());
    else tr.delete_range(pos, text_pos_near(doc.get(), doc->content_size() * 3 / 4));
    NodeRef edited = state->apply(tr)->doc;
    REQUIRE(!edited->eq(doc.get()));
    u = chunks.update(edited.get());
    REQUIRE(u.dirty.len > 0);
    store.write(u);
    {
      ChunkedDoc old(schema, {.target = 4096});
      Decoded d = store.load(old);
      REQUIRE(d.doc);
      EXPECTF(d.doc->eq(doc.get()), "edit %u: the last saved version differs", edit);
      EXPECT_EQ(d.losses.len, 0u);
    }
    store.commit(chunks, u);
    EXPECTF(store.count == chunks.chunk_count(), "edit %u: %u stored, %u chunks", edit, store.count, chunks.chunk_count());
    ChunkedDoc reopened(schema, {.target = 4096});
    Decoded d = store.load(reopened);
    REQUIRE(d.doc);
    EXPECTF(d.doc->eq(edited.get()), "edit %u: the new version differs", edit);
    doc = edited;
  }
}

// An uncompressed chunk index with its next chunk id replaced.
static String bin_index_with_next_id(Str index, u32 next) {
  const u8* p = (const u8*)index.ptr;
  IW_CHECK(index.len() > 6 && p[5] == format::kStoredCompressorId);
  usize at = 6;
  auto varint = [&] {
    u64 v = 0;
    for (u32 shift = 0;; shift += 7) {
      u8 b = p[at++];
      v |= (u64)(b & 0x7F) << shift;
      if (b < 0x80) return v;
    }
  };
  auto put = [](String& out, u64 v) {
    for (; v >= 0x80; v >>= 7) out.append((char)(v | 0x80));
    out.append((char)v);
  };
  for (u32 column = 0; column < 2; column++) at += (usize)varint();
  usize tree_len_at = at;
  u64 tree_len = varint();
  usize id_at = at;
  (void)varint();
  usize old_id_len = at - id_at;
  String id;
  put(id, next);
  String out(Str(index.ptr, tree_len_at));
  put(out, tree_len - old_id_len + id.len());
  out.append(id.str());
  out.append(Str(index.ptr + at, index.len() - at));
  return out;
}

// Chunk ids that reach 2^32 - 1 start over at 1 without reusing an id in use (id 0 is invalid).
TEST(binary_chunks_ids_wrap_around) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  const format::ChunkedOptions options{.target = 64, .binary = {.compression = format::kStoredCompressorId}};
  NodeRef doc = bin_fixture(40);
  ChunkedDoc chunks(schema, options);
  BinStore store;
  ChunkUpdate u = chunks.update(doc.get());
  REQUIRE(u.dirty.len > 4);
  store.apply(chunks, u);
  store.index = bin_index_with_next_id(store.index.str(), 0xFFFFFFFEu);
  ChunkedDoc reopened(schema, options);
  Decoded d = store.load(reopened);
  REQUIRE(d.doc);
  REQUIRE(d.doc->eq(doc.get()));
  for (u32 round = 0; round < 4; round++) {
    StateRef state = state_create({.schema = schema, .doc = doc.get()}, nullptr);
    Transaction tr = state->tr();
    for (i32 pos = 1; pos < doc->content_size(); pos += 50) tr.insert_text("w", text_pos_near(tr.doc.get(), pos));
    NodeRef edited = state->apply(tr)->doc;
    u = reopened.update(edited.get());
    REQUIRE(u.dirty.len > 2);
    for (const format::ChunkBytes& c : u.dirty) EXPECTF(c.id != 0, "round %u: chunk id 0", round);
    store.apply(reopened, u);
    ChunkedDoc again(schema, options);
    Decoded loaded = store.load(again);
    REQUIRE(loaded.doc);
    EXPECTF(loaded.doc->eq(edited.get()), "round %u: the document differs", round);
    doc = edited;
  }
  EXPECT_EQ(store.count, reopened.chunk_count());
}

// A save that stored only some of its chunks (and no index) is completed by the next save, which
// writes the missing chunks again and removes what both replaced (review finding).
TEST(binary_chunks_failed_save_is_completed_by_the_next) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  const format::ChunkedOptions options{.target = 1024};
  NodeRef doc = bin_fixture(400);
  ChunkedDoc chunks(schema, options);
  BinStore store;
  ChunkUpdate u = chunks.update(doc.get());
  store.apply(chunks, u);
  NodeRef saved = doc;
  Rng rng{5};
  for (u32 round = 0; round < 8; round++) {
    NodeRef edited = bin_edit(schema, doc.get(), rng);
    ChunkUpdate failed = chunks.update(edited.get());
    store.write_some(failed, failed.dirty.len / 2);
    doc = bin_edit(schema, edited.get(), rng);
    u = chunks.update(doc.get());
    store.write(u);
    {
      ChunkedDoc old(schema, options);
      Decoded d = store.load(old);
      REQUIRE(d.doc);
      EXPECTF(d.doc->eq(saved.get()), "round %u: the last saved version differs", round);
    }
    store.commit(chunks, u);
    EXPECTF(store.count == chunks.chunk_count(), "round %u: %u stored, %u chunks", round, store.count, chunks.chunk_count());
    ChunkedDoc reopened(schema, options);
    Decoded d = store.load(reopened);
    REQUIRE(d.doc);
    EXPECTF(d.doc->eq(doc.get()), "round %u: the new version differs", round);
    saved = doc;
  }
}

// After the ids wrap, the chunks an unfinished save replaced keep their ids until a commit: the
// next save gives out none of the stored index's ids (review finding). The first chunk is replaced
// first, so the wrapped ids start in a gap below a later chunk, which the interrupted save replaces.
TEST(binary_chunks_wrapped_ids_skip_uncommitted_removals) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  const format::ChunkedOptions options{.target = 64, .binary = {.compression = format::kStoredCompressorId}};
  Array<NodeRef> paragraphs;
  Array<const Node*> kids;
  for (u32 i = 0; i < 60; i++) {
    String text;
    text.appendf("paragraph %u with text", i);
    paragraphs.push(schema->node_type("paragraph")->create_with(nullptr, text_node(schema, text.str()).get()));
    kids.push(paragraphs.last().get());
  }
  Fragment content = Fragment::from_array(kids.slice());
  NodeRef doc = schema->top_node_type->create(nullptr, &content);
  auto typed = [&](const Node* d, i32 from, i32 to, i32 step, Str text) {
    StateRef state = state_create({.schema = schema, .doc = d}, nullptr);
    Transaction tr = state->tr();
    for (i32 pos = from; pos < to; pos += step) tr.insert_text(text, text_pos_near(tr.doc.get(), pos));
    return state->apply(tr)->doc;
  };
  ChunkedDoc first(schema, options);
  BinStore store;
  ChunkUpdate u = first.update(doc.get());
  REQUIRE(u.dirty.len > 8);
  store.apply(first, u);
  u32 gap = first.locate(1);
  REQUIRE(gap != 0);
  doc = typed(doc.get(), 1, 2, 1, "g");
  u = first.update(doc.get());
  store.apply(first, u);
  REQUIRE(first.locate(1) != gap);
  store.index = bin_index_with_next_id(store.index.str(), 0xFFFFFFFFu);
  ChunkedDoc chunks(schema, options);
  Decoded loaded = store.load(chunks);
  REQUIRE(loaded.doc && loaded.doc->eq(doc.get()));
  doc = loaded.doc;  // edits keep its unchanged nodes, as in an editor
  // An edit in a chunk with a larger id; the save wraps and is interrupted after its chunks.
  i32 later = 0;
  for (i32 pos = 1; pos < doc->content_size() / 2 && !later; pos++)
    if (chunks.locate(pos) > gap + 2) later = pos;
  REQUIRE(later > 0);
  NodeRef edited = typed(doc.get(), later, later + 1, 1, "w");
  ChunkUpdate interrupted = chunks.update(edited.get());
  REQUIRE(interrupted.dirty.len > 0);
  store.write(interrupted);
  // Edits all over the second half: their new ids must not be ones the stored index uses.
  NodeRef edited2 = typed(edited.get(), edited->content_size() / 2, edited->content_size() - 2, 20, "z");
  u = chunks.update(edited2.get());
  REQUIRE(u.dirty.len > 3);
  store.write(u);
  {
    ChunkedDoc old(schema, options);
    Decoded d = store.load(old);
    REQUIRE(d.doc);
    EXPECT(d.doc->eq(doc.get()));
  }
  store.commit(chunks, u);
  ChunkedDoc reopened(schema, options);
  Decoded d = store.load(reopened);
  REQUIRE(d.doc);
  EXPECT(d.doc->eq(edited2.get()));
  EXPECT_EQ(store.count, chunks.chunk_count());
}
TEST(binary_chunks_random_edits) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  Rng rng{11};
  NodeRef table = bench_table(schema, 200, 3);
  NodeRef body = bin_fixture(600);
  Array<const Node*> kids;
  body->content().collect(0, body->child_count(), kids);
  kids.insert(kids.len / 2, table.get());
  Fragment content = Fragment::from_array(kids.slice());
  NodeRef doc = schema->top_node_type->create(nullptr, &content);
  ChunkedDoc chunks(schema, {.target = 2048});
  BinStore store;
  ChunkUpdate u = chunks.update(doc.get());
  store.apply(chunks, u);
  for (u32 round = 0; round < 120; round++) {
    doc = bin_edit(schema, doc.get(), rng);
    u = chunks.update(doc.get());
    EXPECTF(u.dirty.len <= 4, "round %u: %u dirty chunks", round, u.dirty.len);
    store.apply(chunks, u);
    EXPECTF(store.count == chunks.chunk_count(), "round %u: %u stored, %u chunks", round, store.count, chunks.chunk_count());
    if (round % 20 == 19) {
      ChunkedDoc reopened(schema, {.target = 2048});
      Decoded d = store.load(reopened);
      REQUIRE(d.doc);
      EXPECTF(d.doc->eq(doc.get()), "round %u: reloaded document differs", round);
      EXPECT_EQ(reopened.chunk_count(), chunks.chunk_count());
    }
  }
}

TEST(binary_chunks_damaged_and_migrated) {
  MODEL_LEAK_CHECK();
  StateRef v1 = bin_state(1);
  StateRef v2 = bin_state(2);
  const Schema* s1 = v1->schema();
  Array<NodeRef> blocks;
  Array<const Node*> raw;
  for (i32 i = 0; i < 300; i++) {
    NodeRef d = bin_heading_doc(s1, 1 + i % 3);
    blocks.push(NodeRef(d->first_child()));
    blocks.push(NodeRef(d->last_child()));
  }
  for (const NodeRef& b : blocks) raw.push(b.get());
  Fragment content = Fragment::from_array(raw.slice());
  NodeRef doc = s1->top_node_type->create(nullptr, &content);
  ChunkedDoc chunks(s1, {.target = 512});
  BinStore store;
  ChunkUpdate u = chunks.update(doc.get());
  store.apply(chunks, u);
  u32 total = chunks.chunk_count();
  // A newer schema migrates on load; the next update rewrites everything and drops the old ids.
  ChunkedDoc migrated(v2->schema(), {.target = 512});
  Decoded d = store.load(migrated);
  REQUIRE(d.doc);
  EXPECT_EQ(d.doc->first_child()->attr("level").num, 2.0);
  ChunkUpdate rewrite = migrated.update(d.doc.get());
  EXPECT_EQ(rewrite.removed.len, total);
  EXPECT_EQ(rewrite.dirty.len, migrated.chunk_count());
  // A missing chunk, a damaged chunk and a damaged index are errors, not crashes.
  ChunkedDoc broken(s1, {.target = 512});
  u32 victim = u.dirty[1].id;
  String keep = store.chunks.find(victim)->clone();
  store.chunks.find(victim)->clear();
  Decoded missing = store.load(broken);
  EXPECT(!missing.doc && missing.error);
  Rng rng{3};
  for (u32 round = 0; round < 300; round++) {
    String bad = keep.clone();
    bad.buf[rng.below((u32)bad.len())] = (char)rng.below(256);
    *store.chunks.find(victim) = bad.clone();
    Decoded x = store.load(broken);
    if (x.doc) EXPECT(x.doc->check() == nullptr);
  }
  *store.chunks.find(victim) = move(keep);
  String index = store.index.clone();
  for (usize n = 0; n < index.len(); n++) {
    store.index = String(sub(index.str(), 0, n));
    Decoded x = store.load(broken);
    EXPECT(!x.doc);
  }
  for (u32 round = 0; round < 300; round++) {
    store.index = index.clone();
    store.index.buf[5 + rng.below((u32)index.len() - 5)] = (char)rng.below(256);
    Decoded x = store.load(broken);
    if (x.doc) EXPECT(x.doc->check() == nullptr);
  }
  // The intact store still loads, and a newer index version is refused.
  store.index = index.clone();
  Decoded fine = store.load(broken);
  REQUIRE(fine.doc);
  EXPECT(fine.doc->eq(doc.get()));
  store.index.buf[4] = (char)(format::kChunkVersion + 1);
  EXPECT(!store.load(broken).doc);
}

// ------------------------------------------------------------------------------------------
// Registered compressors

// Run-length pairs (count 1 to 255, byte): tiny, and only smaller on runs.
static bool bin_rle_pack(const void*, Slice<const u8> in, Array<u8>* out) {
  for (usize i = 0; i < in.len;) {
    usize n = 1;
    while (i + n < in.len && n < 255 && in.data[i + n] == in.data[i]) n++;
    out->push((u8)n);
    out->push(in.data[i]);
    i += n;
  }
  return true;
}
static bool bin_rle_unpack(const void*, Slice<const u8> in, usize size, Array<u8>* out) {
  if (in.len % 2) return false;
  for (usize i = 0; i < in.len; i += 2) {
    if (in.data[i] == 0 || out->len + in.data[i] > size) return false;
    for (u32 k = 0; k < in.data[i]; k++) out->push(in.data[i + 1]);
  }
  return true;
}
// Ignores the bound: gives one byte more than the frame declares.
static bool bin_rle_unpack_over(const void* c, Slice<const u8> in, usize size, Array<u8>* out) {
  if (!bin_rle_unpack(c, in, size + 1, out)) return false;
  out->push(0);
  return true;
}

static const format::Compressor kBinRle[] = {{.id = 7, .name = "rle", .compress = bin_rle_pack, .decompress = bin_rle_unpack}};
static const format::Compressor kBinRleOver[] = {{.id = 7, .name = "rle-over", .compress = bin_rle_pack, .decompress = bin_rle_unpack_over}};
// Codecs are cached per format, so the formats live as long as the schema.
static const format::BinaryOptions kBinRleOptions = {.compression = 7, .compressors = {kBinRle, 1}};
static const format::Format kBinRleFormat = {.name = "binary-rle", .create = kBinaryFormat.create, .options = &kBinRleOptions};
static const format::BinaryOptions kBinDeflateRleOptions = {.compressors = {kBinRle, 1}};
static const format::Format kBinDeflateRle = {.name = "binary-deflate-rle", .create = kBinaryFormat.create, .options = &kBinDeflateRleOptions};
static const format::BinaryOptions kBinRleOverOptions = {.compression = 7, .compressors = {kBinRleOver, 1}};
static const format::Format kBinRleOverFormat = {.name = "binary-rle-over", .create = kBinaryFormat.create, .options = &kBinRleOverOptions};
static const format::BinaryOptions kBinMissingOptions = {.compression = 9, .compressors = {kBinRle, 1}};
static const format::Format kBinMissing = {.name = "binary-missing", .create = kBinaryFormat.create, .options = &kBinMissingOptions};

// Paragraphs of long runs of one letter, which run-length pairs shrink.
static NodeRef bin_runs_doc(const Schema* schema, u32 paragraphs) {
  Array<NodeRef> kids;
  Array<const Node*> raw;
  for (u32 i = 0; i < paragraphs; i++) {
    String text;
    for (u32 k = 0; k < 400; k++) text.append((char)('a' + i % 26));
    kids.push(schema->node_type("paragraph")->create_with(nullptr, text_node(schema, text.str()).get()));
  }
  for (const NodeRef& k : kids) raw.push(k.get());
  Fragment content = Fragment::from_array(raw.slice());
  return schema->top_node_type->create(nullptr, &content);
}

TEST(binary_registered_compressor_round_trips) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  NodeRef doc = bin_runs_doc(schema, 40);
  format::Codec* codec = format::codec_for(schema, &kBinRleFormat);
  Encoded e = codec->encode(doc.get());
  REQUIRE(e.data.len() > 6);
  EXPECT_EQ((u8)e.data.str().ptr[5], (u8)7);
  String stored = format::codec_for(schema, &kBinStored)->encode(doc.get()).data.clone();
  EXPECTF(e.data.len() < stored.len() / 4, "rle %zu vs stored %zu", e.data.len(), stored.len());
  Decoded d = codec->decode(e.data.str());
  REQUIRE(d.doc);
  EXPECT(d.doc->eq(doc.get()));
  EXPECT_EQ(d.losses.len, 0u);
  // Registering one leaves the built-in ids as they were: DEFLATE output is the same bytes, and
  // DEFLATE and stored files still read.
  String plain = format::codec_for(schema, &kBinaryFormat)->encode(doc.get()).data.clone();
  EXPECT(format::codec_for(schema, &kBinDeflateRle)->encode(doc.get()).data.str() == plain.str());
  EXPECT_EQ((u8)plain.str().ptr[5], format::kDeflateCompressorId);
  Decoded from_deflate = codec->decode(plain.str());
  Decoded from_stored = codec->decode(stored.str());
  EXPECT(from_deflate.doc && from_deflate.doc->eq(doc.get()));
  EXPECT(from_stored.doc && from_stored.doc->eq(doc.get()));
  // A codec without it refuses the file with an error.
  Decoded unknown = format::codec_for(schema, &kBinaryFormat)->decode(e.data.str());
  EXPECT(!unknown.doc);
  EXPECT(unknown.error && strstr(unknown.error, "Unknown inkwell binary compressor"));
  // A decompressor giving more than the frame declares is refused, as is one that fails.
  Decoded too_big = format::codec_for(schema, &kBinRleOverFormat)->decode(e.data.str());
  EXPECT(!too_big.doc && too_big.error);
  String cut(sub(e.data.str(), 0, e.data.len() - 1));
  Decoded damaged = codec->decode(cut.str());
  EXPECT(!damaged.doc && damaged.error);
}

TEST(binary_registered_compressor_chunks) {
  const Schema* schema = real_schema();
  MODEL_LEAK_CHECK();
  NodeRef doc = bin_runs_doc(schema, 200);
  const format::ChunkedOptions options{.target = 4096, .binary = {.compression = 7, .compressors = {kBinRle, 1}}};
  ChunkedDoc chunks(schema, options);
  BinStore store;
  ChunkUpdate first = chunks.update(doc.get());
  REQUIRE(first.dirty.len > 4);
  for (const format::ChunkBytes& c : first.dirty) EXPECT_EQ((u8)c.bytes.str().ptr[0], (u8)7);
  store.apply(chunks, first);
  // An edit rewrites one chunk, with the same compressor.
  StateRef state = state_create({.schema = schema, .doc = doc.get()}, nullptr);
  Transaction tr = state->tr();
  tr.insert_text("typed", middle(doc.get()));
  NodeRef edited = state->apply(tr)->doc;
  ChunkUpdate next = chunks.update(edited.get());
  REQUIRE_EQ(next.dirty.len, 1u);
  EXPECT_EQ((u8)next.dirty[0].bytes.str().ptr[0], (u8)7);
  store.apply(chunks, next);
  ChunkedDoc reopened(schema, options);
  Decoded d = store.load(reopened);
  REQUIRE(d.doc);
  EXPECT(d.doc->eq(edited.get()));
  EXPECT_EQ(reopened.chunk_count(), chunks.chunk_count());
  // Without the compressor the load fails cleanly and tracks nothing.
  ChunkedDoc plain(schema, {.target = 4096});
  Decoded unknown = store.load(plain);
  EXPECT(!unknown.doc);
  EXPECT(unknown.error && strstr(unknown.error, "Unknown inkwell binary compressor"));
  EXPECT(plain.doc() == nullptr);
  EXPECT_EQ(plain.chunk_count(), 0u);
  // An oversized chunk is refused.
  ChunkedDoc over(schema, {.target = 4096, .binary = {.compression = 7, .compressors = {kBinRleOver, 1}}});
  Decoded too_big = store.load(over);
  EXPECT(!too_big.doc && too_big.error);
  EXPECT(over.doc() == nullptr);
}

ISOLATED_TEST(binary_compressor_id_diagnostic) {
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "BinaryOptions::compression: no compressor has id 9") ? 0 : 1); });
  format::codec_for(real_schema(), &kBinMissing);
  EXPECT(false);
}

TEST(binary_chunked_rejects_zero_chunk_container) {
  MODEL_LEAK_CHECK();
  static const NodeSpec nodes[] = {
      {.name = "doc", .content = "block*"},
      {.name = "paragraph", .content = "text*", .group = "block"},
      {.name = "text", .group = "inline"},
  };
  SchemaSpec spec{.nodes = {nodes, IW_COUNT(nodes)}};
  String err;
  SchemaRef schema = schema_create(spec, &err);
  REQUIRE(schema);

  const NodeType* doc_type = schema->node_type("doc");
  const NodeType* para_type = schema->node_type("paragraph");
  NodeRef empty_doc = doc_type->create();
  NodeRef t = text_node(schema.get(), "hi");
  Fragment tf = Fragment::from_node(t.get());
  NodeRef p = para_type->create(nullptr, &tf);
  Fragment pf = Fragment::from_node(p.get());
  NodeRef non_empty = doc_type->create(nullptr, &pf);
  REQUIRE(empty_doc && non_empty);

  const format::ChunkedOptions options{.target = 64, .binary = {.compression = format::kStoredCompressorId}};
  ChunkedDoc writer(schema.get(), options);
  ChunkUpdate u = writer.update(empty_doc.get());
  REQUIRE_EQ(u.dirty.len, 1u);

  // Replace the tree column with next_id = 1, chunk count n = 0.
  Str index = u.index.str();
  const u8* bytes = (const u8*)index.ptr;
  REQUIRE(index.len() > 6 && bytes[5] == format::kStoredCompressorId);
  usize at = 6;
  auto varint = [&] {
    u64 v = 0;
    for (u32 shift = 0;; shift += 7) {
      u8 b = bytes[at++];
      v |= (u64)(b & 0x7F) << shift;
      if (b < 0x80) return v;
    }
  };
  for (u32 column = 0; column < 2; column++) at += (usize)varint();
  String crafted(Str(index.ptr, at));
  crafted.append('\x02');
  crafted.append('\x01');
  crafted.append('\x00');

  ChunkedDoc reopened(schema.get(), options);
  auto fetch = [](u32, Str*) -> bool { return false; };
  Decoded d = reopened.load(crafted.str(), fetch);
  if (d.doc) {
    // Unfixed code accepts n = 0 on load and dereferences NULL in update().
    (void)reopened.update(non_empty.get());
  }
  EXPECT(!d.doc && d.error);
  EXPECT(reopened.doc() == nullptr);
  EXPECT_EQ(reopened.chunk_count(), 0u);
}

}  // namespace iw::test_model
