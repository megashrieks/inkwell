// libFuzzer target: JSON is untrusted input (documents on disk, pasted editor data, steps from
// collaborators). The first byte picks the mode, the rest is the JSON text:
//   0: raw JSON: parse, write back, parse again; both parses must be equal.
//   1: a document in a small editor schema: when it builds, it must pass check(), and serializing
//      it must give JSON that builds the same document again.
//   2: a step applied to a fixed document: when it applies, the result must pass check().
#include "base/base.h"
#include "format/json.h"
#include "model/model.h"
#include "model/serialize.h"
#include "model/step.h"

using namespace iw;

namespace {

const model::Schema* fuzz_schema() {
  static model::SchemaRef s;
  if (!s) {
    static const model::AttrSpec href[] = {{.name = "href"}};
    static const model::NodeSpec nodes[] = {
        {.name = "doc", .content = "block+"},
        {.name = "paragraph", .content = "inline*", .group = "block"},
        {.name = "blockquote", .content = "block+", .group = "block"},
        {.name = "code_block", .content = "text*", .marks = "", .group = "block"},
        {.name = "text", .group = "inline", .inline_ = true},
        {.name = "mention", .group = "inline", .inline_ = true, .atomic = true},
        {.name = "hard_break", .group = "inline", .inline_ = true},
    };
    static const model::MarkSpec marks[] = {
        {.name = "link", .attrs = {href, 1}, .inclusive = false},
        {.name = "em"},
        {.name = "strong"},
        {.name = "code", .excludes = "_", .code = true},
    };
    String err;
    s = model::schema_create({.nodes = {nodes, IW_COUNT(nodes)}, .marks = {marks, IW_COUNT(marks)}}, &err);
    if (!s) IW_PANIC("fuzz schema: %s", err.c_str());
  }
  return s.get();
}

void emit(json::Writer& w, const json::Value& v) {
  switch (v.type) {
    case json::Type::Null: w.null(); break;
    case json::Type::Bool: w.boolean(v.boolean); break;
    case json::Type::Number: w.number(v.num); break;
    case json::Type::String: w.string(v.string()); break;
    case json::Type::Array:
      w.begin_array();
      for (const json::Value& item : v.array()) emit(w, item);
      w.end_array();
      break;
    case json::Type::Object:
      w.begin_object();
      for (const json::Member& m : v.object()) {
        w.key(m.key);
        emit(w, m.value);
      }
      w.end_object();
      break;
  }
}

void raw_round_trip(Str text, bool replace_invalid) {
  Arena& a = scratch();
  ArenaScope scope(a);
  json::Value v;
  if (!json::parse(text, a, &v, nullptr, {.replace_invalid = replace_invalid})) return;
  String out;
  json::Writer w{&out};
  emit(w, v);
  json::Value again;
  IW_CHECK(json::parse(out.str(), a, &again));
  IW_CHECK(json::equal(v, again));
}

void document_round_trip(Str text) {
  const model::Schema* schema = fuzz_schema();
  model::NodeRef doc = model::node_from_json_text(schema, text);
  if (!doc) return;
  const char* invalid = doc.get()->check();
  if (invalid) IW_PANIC("document from JSON fails check: %s", invalid);
  String first = model::node_json(doc.get());
  model::NodeRef again = model::node_from_json_text(schema, first.str());
  IW_CHECK(again);
  String second = model::node_json(again.get());
  IW_CHECK(first.str() == second.str());
}

void apply_step(Str text) {
  const model::Schema* schema = fuzz_schema();
  static model::NodeRef base;
  if (!base) {
    base = model::node_from_json_text(
        schema,
        "{\"type\":\"doc\",\"content\":[{\"type\":\"paragraph\",\"content\":[{\"type\":\"text\",\"text\":\"Hello \"},"
        "{\"type\":\"text\",\"text\":\"world\",\"marks\":[{\"type\":\"strong\"}]},{\"type\":\"mention\"}]},"
        "{\"type\":\"blockquote\",\"content\":[{\"type\":\"paragraph\"}]},"
        "{\"type\":\"code_block\",\"content\":[{\"type\":\"text\",\"text\":\"let x = 1;\"}]}]}");
    IW_CHECK(base);
  }
  Arena& a = scratch();
  ArenaScope scope(a);
  json::Value v;
  if (!json::parse(text, a, &v)) return;
  model::Step step = model::step_from_json(schema, v);
  if (!step) return;  // rejected: steps must be checked before use
  model::StepResult r = step.apply(base.get());
  if (!r.ok()) return;
  const char* invalid = r.doc.get()->check();
  if (invalid) IW_PANIC("step result fails check: %s", invalid);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0) return 0;
  Str text((const char*)data + 1, size - 1);
  switch (data[0] % 4) {
    case 0: raw_round_trip(text, false); break;
    case 1: raw_round_trip(text, true); break;
    case 2: document_round_trip(text); break;
    case 3: apply_step(text); break;
  }
  return 0;
}

#include "format/json.cpp"
#include "model/core.cpp"
#include "model/schema.cpp"
#include "model/fragment.cpp"
#include "model/node.cpp"
#include "model/step.cpp"
#include "model/transform.cpp"
#include "model/text.cpp"
#include "model/regex.cpp"
#include "model/selection.cpp"
#include "model/caret.cpp"
#include "model/state.cpp"
#include "model/commands.cpp"
#include "model/keymap.cpp"
#include "model/inputrules.cpp"
#include "model/history.cpp"
#include "model/serialize.cpp"
#include "model/perf.cpp"
#include "base/base.cpp"
