// libFuzzer target: documents in the binary format and chunk stores are untrusted input (files on
// disk, chunks from a server). The first byte picks the mode:
//   0, 1: a binary document decoded with every plugin (0) or only blocks and marks (1, the lenient
//         path with placeholders): when it decodes, the document must pass check() and survive the
//         JSON, binary and chunk round trips. Uncompressed, the losses of shared dictionary
//         entries are added again for every node that reuses them in work linear in the input.
//   2, 3: a chunk store, the same two states: the rest is pieces (u16 little-endian length, bytes),
//         piece 0 the index and piece i chunk i. When it loads, the document has the properties
//         above; updating the loaded chunks with it and reloading the updated store gives it back.
//         Then a few edits picked by a hash of the input (typing, Enter, deletes, marks, new
//         blocks) are saved as updates of the loaded chunks, each fully (chunks, index, commit,
//         removals), interrupted (some of its chunks, no index) or without the commit (chunks and
//         index): after every write the last stored index still loads its version, and after a
//         full save the new index loads the edit. Seeds with an index whose next chunk id is near
//         2^32 - 1 reach the ids that wrap around.
//   4:    JSON envelope text loaded with every plugin, then the round trips (fuzzes the encoder).
// "binary_fuzz.exe --seeds <dir>" writes seed inputs for every mode (tools/fuzz.ps1).
#include "format_fuzz.h"
#include "model/perf.h"

#include <stdio.h>
#include <stdlib.h>

using namespace iw;
using namespace iw::fuzz;

namespace {

const format::BinaryOptions kStoredOptions = {.compression = format::kStoredCompressorId};
const format::Format kBinaryStored = {.name = "binary-stored", .create = format::kBinaryFormat.create, .options = &kStoredOptions};

void decode_binary(bool full, Str data) {
  const model::EditorState* state = format_state(full);
  // Uncompressed, every replay step stands for input bytes: a node's reference to an entry, or a
  // loss or reuse while converting an entry (a member, a mark).
  bool stored = data.len() >= 6 && (u8)data.ptr[5] == format::kStoredCompressorId;
  static u32 replay = model::perf_counter_id("format.loss_replay");
  if (stored) {
    model::perf_reset();
    model::perf_enable();
  }
  format::Decoded d = format::deserialize(*state, &format::kBinaryFormat, data);
  if (stored) {
    model::perf_enable(false);
    u64 steps = model::perf_counter(replay);
    model::perf_reset();
    if (steps > 8 * (u64)data.len() + 256) IW_PANIC("binary: %llu loss replay steps for %zu bytes", (unsigned long long)steps, (size_t)data.len());
  }
  if (!d.doc) return;
  expect_document(*state, d.doc.get(), "binary");
}

struct FuzzRng {
  u64 s;
  u32 below(u32 n) {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return n ? (u32)(s % n) : 0;
  }
};

// One edit at a position anywhere in the document; edits that do not apply change nothing.
model::NodeRef edit_document(const model::Schema* schema, const model::Node* doc, FuzzRng& rng) {
  model::StateRef state = model::state_create({.schema = schema, .doc = doc}, nullptr);
  if (!state) IW_PANIC("chunks: no state for the loaded document");
  model::Transaction tr = state->tr();
  i32 size = doc->content_size();
  i32 pos = (i32)rng.below((u32)size + 1);
  i32 to = min(size, pos + (i32)rng.below(64));
  switch (rng.below(5)) {
    case 0: tr.insert_text("typed", pos); break;
    case 1:
      if (model::can_split(doc, pos)) tr.split(pos);
      break;
    case 2: tr.delete_range(pos, to); break;
    case 3: {
      const model::MarkType* strong = schema->mark_type("strong");
      if (strong) tr.add_mark(pos, to, strong->create().get());
      break;
    }
    default: {
      const model::NodeType* paragraph = schema->node_type("paragraph");
      if (!paragraph) break;
      model::NodeRef text = model::text_node(schema, "new block");
      model::NodeRef block = paragraph->create_with(nullptr, text.get());
      tr.insert(pos, block.get());
    }
  }
  return state->apply(tr)->doc;
}

format::Decoded load_store(const model::Schema* schema, Str index, const ChunkStore& store) {
  format::ChunkedDoc chunks(schema);
  return chunks.load(index, store.fetch());
}

void load_chunks(bool full, Str data) {
  const model::EditorState* state = format_state(full);
  FuzzRng rng{hash_bytes(data.ptr, data.len(), 0x5eed) | 1};
  ChunkStore store;
  u32 id = 0;
  while (data.len() >= 2) {
    usize n = (usize)(u8)data.ptr[0] | (usize)(u8)data.ptr[1] << 8;
    data = Str(data.ptr + 2, data.len() - 2);
    if (n > data.len()) n = data.len();
    store.put(id++, Str(data.ptr, n));
    data = Str(data.ptr + n, data.len() - n);
  }
  if (!store.end) return;
  format::ChunkedDoc chunks(state->schema(), {.target = 64});
  format::Decoded d = chunks.load(store.get(0), store.fetch());
  if (!d.doc) return;
  if (chunks.doc() && chunks.doc() != d.doc.get()) IW_PANIC("chunks: doc() is not the loaded document");
  expect_document(*state, d.doc.get(), "chunks");
  for (i32 pos = 0; pos <= d.doc->content_size(); pos += 7) (void)chunks.locate(pos);
  format::ChunkUpdate u = chunks.update(d.doc.get());
  store.apply(chunks, u);
  format::Decoded again = load_store(state->schema(), u.index.str(), store);
  if (!again.doc) IW_PANIC("chunks: the updated store does not load: %s", again.error ? again.error : "");
  if (!again.doc->eq(d.doc.get())) IW_PANIC("chunks: the updated store loads a different document");

  // stored: the version the stored index holds; doc: the latest edit.
  model::NodeRef stored = d.doc;
  model::NodeRef doc = d.doc;
  String index = move(u.index);
  for (u32 round = 0; round < 4; round++) {
    model::NodeRef edited = edit_document(state->schema(), doc.get(), rng);
    expect_valid(edited.get(), "chunks edit");
    format::ChunkUpdate e = chunks.update(edited.get());
    doc = edited;
    u32 how = rng.below(4);
    if (how == 1) {
      // Interrupted: some of the chunks, no index.
      u32 n = rng.below(e.dirty.len + 1);
      for (u32 i = 0; i < n; i++) store.put(e.dirty[i].id, e.dirty[i].bytes.str());
    } else {
      store.write(e);
    }
    format::Decoded old = load_store(state->schema(), index.str(), store);
    if (!old.doc || !old.doc->eq(stored.get())) IW_PANIC("chunks: new chunks before the index change the stored version");
    if (how == 1) continue;
    index = move(e.index);
    stored = edited;
    if (how == 2) {
      // Stored without the commit: the next save must keep this index loadable too.
      format::Decoded now = load_store(state->schema(), index.str(), store);
      if (!now.doc || !now.doc->eq(edited.get())) IW_PANIC("chunks: the uncommitted index does not load the edit");
      continue;
    }
    store.commit(chunks, e);
    format::Decoded now = load_store(state->schema(), index.str(), store);
    if (!now.doc) IW_PANIC("chunks: the edited store does not load: %s", now.error ? now.error : "");
    if (!now.doc->eq(edited.get())) IW_PANIC("chunks: the edited store loads a different document");
  }
}

// An uncompressed chunk index with its next chunk id replaced (the tree column's first varint).
String index_with_next_id(Str index, u32 next) {
  const u8* p = (const u8*)index.ptr;
  if (index.len() <= 6 || p[5] != format::kStoredCompressorId) IW_PANIC("seed index: not uncompressed");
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
void encode_json(Str text) {
  const model::EditorState* state = format_state(true);
  format::Decoded d = format::deserialize(*state, &format::kJsonFormat, text);
  if (!d.doc) return;
  expect_document(*state, d.doc.get(), "binary from JSON");
}

const char* const kSeedDocs[] = {
    R"({"type":"doc","content":[{"type":"heading","attrs":{"level":2},"content":[{"type":"text","text":"Title"}]},)"
    R"({"type":"paragraph","content":[{"type":"text","text":"Hello "},{"type":"text","marks":[{"type":"strong"}],"text":"bold"},)"
    R"({"type":"text","marks":[{"type":"link","attrs":{"href":"https://x.org"}}],"text":" link"}]},)"
    R"({"type":"bullet_list","content":[{"type":"list_item","content":[{"type":"paragraph","content":[{"type":"text","text":"one"}]}]}]},)"
    R"({"type":"code_block","attrs":{"language":"c"},"content":[{"type":"text","text":"int x;"}]},)"
    R"({"type":"table","content":[{"type":"table_row","content":[{"type":"table_cell","content":[{"type":"paragraph"}]},)"
    R"({"type":"table_cell","content":[{"type":"paragraph","content":[{"type":"text","text":"c"}]}]}]}]}]})",
    R"({"format":"inkwell","v":1,"doc":{"type":"doc","content":[{"type":"widget","attrs":{"n":[1,-2,0.5],"s":"x","o":{"k":null}}},)"
    R"({"type":"paragraph","content":[{"type":"text","text":"a","marks":[{"type":"glow","attrs":{"c":true}}]}]}]}})",
    // Text runs that share sets of unknown marks and a link with an unknown attribute.
    R"({"type":"doc","content":[{"type":"paragraph","content":[{"type":"text","text":"a","marks":[{"type":"glow","attrs":{"c":1}},{"type":"link","attrs":{"href":"u","z":1}}]},{"type":"text","text":"b","marks":[{"type":"glow","attrs":{"c":1}},{"type":"x"},{"type":"link","attrs":{"href":"u","z":1}}]},{"type":"text","text":"a","marks":[{"type":"glow","attrs":{"c":1}},{"type":"link","attrs":{"href":"u","z":1}}]},{"type":"text","text":"b","marks":[{"type":"glow","attrs":{"c":1}},{"type":"x"},{"type":"link","attrs":{"href":"u","z":1}}]},{"type":"text","text":"a","marks":[{"type":"glow","attrs":{"c":1}},{"type":"link","attrs":{"href":"u","z":1}}]},{"type":"text","text":"b","marks":[{"type":"glow","attrs":{"c":1}},{"type":"x"},{"type":"link","attrs":{"href":"u","z":1}}]}]})"
    R"(,{"type":"paragraph","content":[{"type":"text","text":"a","marks":[{"type":"glow","attrs":{"c":1}},{"type":"link","attrs":{"href":"u","z":1}}]},{"type":"text","text":"b","marks":[{"type":"glow","attrs":{"c":1}},{"type":"x"},{"type":"link","attrs":{"href":"u","z":1}}]},{"type":"text","text":"a","marks":[{"type":"glow","attrs":{"c":1}},{"type":"link","attrs":{"href":"u","z":1}}]},{"type":"text","text":"b","marks":[{"type":"glow","attrs":{"c":1}},{"type":"x"},{"type":"link","attrs":{"href":"u","z":1}}]},{"type":"text","text":"a","marks":[{"type":"glow","attrs":{"c":1}},{"type":"link","attrs":{"href":"u","z":1}}]},{"type":"text","text":"b","marks":[{"type":"glow","attrs":{"c":1}},{"type":"x"},{"type":"link","attrs":{"href":"u","z":1}}]}]}]})",
};

void write_seeds(const char* dir) {
  const model::EditorState* state = format_state(true);
  char name[32];
  u32 n = 0;
  for (const char* json : kSeedDocs) {
    format::Decoded d = format::deserialize(*state, &format::kJsonFormat, cstr(json));
    if (!d.doc) IW_PANIC("seed document: %s", d.error);
    snprintf(name, sizeof name, "seed%u", n++);
    write_seed(dir, name, 4, cstr(json));
    const format::Format* formats[] = {&format::kBinaryFormat, &kBinaryStored};
    for (const format::Format* f : formats) {
      format::Encoded e = format::serialize(*state, f, d.doc.get());
      for (u8 mode = 0; mode < 2; mode++) {
        snprintf(name, sizeof name, "seed%u", n++);
        write_seed(dir, name, mode, e.data.str());
      }
    }
    // Compressed, and uncompressed with the next id 2 before 2^32 - 1 (the next saves wrap).
    for (u32 wrap = 0; wrap < 2; wrap++) {
      format::ChunkedOptions options{.target = 64};
      if (wrap) options.binary.compression = format::kStoredCompressorId;
      format::ChunkedDoc chunks(state->schema(), options);
      format::ChunkUpdate u = chunks.update(d.doc.get());
      ChunkStore store;
      store.apply(chunks, u);
      store.put(0, wrap ? index_with_next_id(u.index.str(), 0xFFFFFFFEu).str() : u.index.str());
      String pieces;
      for (u32 id = 0; id < store.end; id++) {
        Str p = store.get(id);
        pieces.append((char)(p.len() & 0xFF));
        pieces.append((char)(p.len() >> 8));
        pieces.append(p);
      }
      for (u8 mode = 2; mode < 4; mode++) {
        snprintf(name, sizeof name, "seed%u", n++);
        write_seed(dir, name, mode, pieces.str());
      }
    }
  }
}

}  // namespace

extern "C" int LLVMFuzzerInitialize(int* argc, char*** argv) {
  if (*argc >= 3 && cstr((*argv)[1]) == Str("--seeds")) {
    write_seeds((*argv)[2]);
    exit(0);
  }
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0) return 0;
  Str rest((const char*)data + 1, size - 1);
  switch (data[0] % 5) {
    case 0: decode_binary(true, rest); break;
    case 1: decode_binary(false, rest); break;
    case 2: load_chunks(true, rest); break;
    case 3: load_chunks(false, rest); break;
    case 4: encode_json(rest); break;
  }
  return 0;
}

#include "format_unity.inc"
