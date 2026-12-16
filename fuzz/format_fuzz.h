#pragma once
// Shared by the document format fuzz targets (binary, envelope, html, markdown): the editor states
// they decode into, the properties every decoded document must have, and the implementation files
// (fuzz/format_unity.inc, included last by each target).
//
// Two states: every real plugin (src/model/plugins), and only blocks and marks, where the types of
// the other plugins become placeholders and the decoders take their lenient paths.
#include "base/base.h"
#include "format/binary.h"
#include "format/format.h"
#include "format/html.h"
#include "format/markdown_format.h"
#include "model/model.h"
#include "model/plugins/basics.h"
#include "model/plugins/code.h"
#include "model/plugins/links.h"
#include "model/plugins/lists.h"
#include "model/plugins/quote.h"
#include "model/plugins/tables.h"
#include "model/plugins/toggle.h"
#include "model/serialize.h"
#include "model/state.h"

namespace iw::fuzz {

inline const model::EditorState* format_state(bool full) {
  static model::StateRef states[2];
  model::StateRef& s = states[full ? 1 : 0];
  if (!s) {
    static const model::MentionTrigger kTriggers[] = {{.trigger = "@", .kind = "user"}, {.trigger = "#", .kind = "tag"}};
    Array<model::PluginRef> plugins;
    plugins.push(model::blocks_plugin());
    plugins.push(model::marks_plugin());
    if (full) {
      plugins.push(model::lists_plugin());
      plugins.push(model::quote_divider_plugin());
      plugins.push(model::code_block_plugin());
      plugins.push(model::toggle_callout_plugin());
      plugins.push(model::images_plugin());
      plugins.push(model::tables_plugin());
      plugins.push(model::links_plugin());
      plugins.push(model::mention_plugin({.triggers = {kTriggers, 2}}));
    }
    String err;
    s = model::state_create({.plugins = plugins.slice()}, &err);
    if (!s) IW_PANIC("fuzz state: %s", err.c_str());
  }
  return s.get();
}

inline void expect_valid(const model::Node* doc, const char* what) {
  const char* invalid = doc->check();
  if (invalid) IW_PANIC("%s: decoded document fails check: %s", what, invalid);
}

// The lossless formats give back the same document.
inline void expect_round_trip(const model::EditorState& state, const format::Format* f, const model::Node* doc) {
  format::Encoded e = format::serialize(state, f, doc);
  format::Decoded d = format::deserialize(state, f, e.data.str());
  if (!d.doc) IW_PANIC("%.*s round trip: %s", (int)f->name.len(), f->name.ptr, d.error ? d.error : "no document");
  if (!d.doc->eq(doc)) {
    String a = model::node_json(doc), b = model::node_json(d.doc.get());
    IW_PANIC("%.*s round trip: the document differs\n%.*s\n%.*s", (int)f->name.len(), f->name.ptr, (int)min(a.len(), (usize)4000), a.str().ptr,
             (int)min(b.len(), (usize)4000), b.str().ptr);
  }
}

// Chunk stores: chunk id to bytes (id 0 is never a chunk's; the fuzz targets keep the index there).
struct ChunkStore {
  HashMap<u32, String> pieces;
  u64 end = 0;  // past the largest id stored
  void put(u32 id, Str bytes) {
    pieces.set(id, String(bytes));
    if (id >= end) end = (u64)id + 1;
  }
  Str get(u32 id) const {
    const String* s = pieces.find(id);
    return s ? s->str() : Str();
  }
  // A save in the documented order: write the dirty chunks, store the index, commit, then delete
  // the removed chunks.
  void write(const format::ChunkUpdate& u) {
    for (const format::ChunkBytes& c : u.dirty) put(c.id, c.bytes.str());
  }
  void commit(format::ChunkedDoc& chunks, const format::ChunkUpdate& u) {
    if (!chunks.commit(u)) IW_PANIC("chunks: the latest update does not commit");
    for (u32 id : u.removed) pieces.remove(id);
  }
  void apply(format::ChunkedDoc& chunks, const format::ChunkUpdate& u) {
    write(u);
    commit(chunks, u);
  }
  format::ChunkFetch fetch() const {
    const ChunkStore* self = this;
    return [self](u32 id, Str* bytes) {
      const String* s = self->pieces.find(id);
      if (!s) return false;
      *bytes = s->str();
      return true;
    };
  }
};

// Saving in small chunks and loading them back gives the same document.
inline void expect_chunk_round_trip(const model::Schema* schema, const model::Node* doc) {
  ChunkStore store;
  format::ChunkedDoc chunks(schema, {.target = 64});
  format::ChunkUpdate u = chunks.update(doc);
  store.apply(chunks, u);
  format::ChunkedDoc reopened(schema);
  format::Decoded d = reopened.load(u.index.str(), store.fetch());
  if (!d.doc) IW_PANIC("chunk round trip: %s", d.error ? d.error : "no document");
  if (!d.doc->eq(doc)) IW_PANIC("chunk round trip: the document differs");
}

// Every decoded document: valid, and the same after the JSON envelope, the binary format and
// chunks.
inline void expect_document(const model::EditorState& state, const model::Node* doc, const char* what) {
  expect_valid(doc, what);
  expect_round_trip(state, &format::kJsonFormat, doc);
  expect_round_trip(state, &format::kBinaryFormat, doc);
  expect_chunk_round_trip(state.schema(), doc);
}

inline void write_seed(const char* dir, const char* name, u8 mode, Str bytes) {
  String path, data;
  path.appendf("%s/%s", dir, name);
  data.append((char)mode);
  data.append(bytes);
  if (!file_write(path.str(), data.str().ptr, data.len())) IW_PANIC("cannot write %s", path.c_str());
}

}  // namespace iw::fuzz
