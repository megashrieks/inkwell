// bench_formats: the document formats (format/format.h, binary.h, markdown_format.h, html.h) on the
// fixture document (tests/model_fixture.h) with 1k, 10k and 100k top-level blocks (about 0.5, 5
// and 50 MB of saved JSON; the JSON and binary formats also on 1 MB and 10 MB): encoding and
// decoding with the JSON envelope, the binary format (DEFLATE at the default level and at level 1,
// and stored), markdown and HTML, with sizes; and the chunked container on 100k blocks: the update
// after a one-character edit, a full save and a full load. Throughput is in JSON megabytes per
// second for every format, so the numbers compare.
#include "heap_probe.h"
#include "../tests/model_fixture.h"
#include "format/binary.h"
#include "format/html.h"
#include "format/markdown_format.h"

namespace iw::test_model {

using namespace iw::bench;

static const format::BinaryOptions kStoredOptions = {.compression = format::kStoredCompressorId};
static const format::Format kBinaryStored = {.name = "binary-stored", .create = format::kBinaryFormat.create, .options = &kStoredOptions};
static const format::BinaryOptions kFastOptions = {.level = 1};
static const format::Format kBinaryFast = {.name = "binary-fast", .create = format::kBinaryFormat.create, .options = &kFastOptions};

// The fixture with every plugin.
struct FormatDoc {
  Array<PluginRef> plugins;
  StateRef st;
  u64 json_bytes = 0;
  explicit FormatDoc(u32 blocks) {
    const Schema* s = real_schema();
    real_plugins(plugins);
    String text = fixture_json(blocks);
    NodeRef doc = node_from_json_text(s, text.str());
    IW_CHECK(doc);
    st = state_create({.schema = s, .doc = doc.get(), .plugins = plugins.slice()});
    IW_CHECK(st);
    json_bytes = format::serialize(*st, &format::kJsonFormat).data.len();
  }
};

static void bench_encode(Bench& b, u32 blocks, const format::Format* f) {
  FormatDoc* d = heap_new<FormatDoc>(blocks);
  u64 bytes = 0;
  auto encode = [&] { bytes = format::serialize(*d->st, f).data.len(); };
  b.run(encode);
  if (blocks == 1000) HeapProbe::measure(b, encode);
  b.require_work(bytes != 0, "the encoder must produce a document");
  b.metric("bytes", (f64)bytes, "B");
  b.metric("json_bytes", (f64)d->json_bytes, "B");
  b.metric("of_json", (f64)bytes / (f64)d->json_bytes);
  b.metric("mb_per_s", (f64)d->json_bytes / (b.stats.median * 1e-9) / (1 << 20), "MB/s");
  heap_delete(d);
}

static void bench_decode(Bench& b, u32 blocks, const format::Format* f) {
  FormatDoc* d = heap_new<FormatDoc>(blocks);
  String data = format::serialize(*d->st, f).data.clone();
  auto decode = [&] {
    format::Decoded back = format::deserialize(*d->st, f, data.str());
    IW_CHECK(back.doc);
  };
  b.run(decode);
  if (blocks == 1000) HeapProbe::measure(b, decode);
  b.metric("bytes", (f64)data.len(), "B");
  b.metric("mb_per_s", (f64)d->json_bytes / (b.stats.median * 1e-9) / (1 << 20), "MB/s");
  heap_delete(d);
}

#define FORMAT_BENCH(name, format, blocks, suffix)                                    \
  BENCH(format_##name##_encode_##suffix) { bench_encode(b, blocks, format); }         \
  BENCH(format_##name##_decode_##suffix) { bench_decode(b, blocks, format); }
#define FORMAT_BENCH_SIZES(name, format)  \
  FORMAT_BENCH(name, format, 1000, 1k)    \
  FORMAT_BENCH(name, format, 10000, 10k)  \
  FORMAT_BENCH(name, format, 100000, 100k)

FORMAT_BENCH_SIZES(json, &format::kJsonFormat)
FORMAT_BENCH_SIZES(binary, &format::kBinaryFormat)
FORMAT_BENCH_SIZES(binary_stored, &kBinaryStored)
FORMAT_BENCH_SIZES(binary_fast, &kBinaryFast)
FORMAT_BENCH_SIZES(markdown, &format::kMarkdownFormat)
FORMAT_BENCH_SIZES(html, &format::kHtmlFormat)
// The JSON and binary formats on 1 MB and 10 MB of saved JSON (about 1.9k and 19k blocks).
FORMAT_BENCH(json, &format::kJsonFormat, 1900, 1mb)
FORMAT_BENCH(json, &format::kJsonFormat, 19000, 10mb)
FORMAT_BENCH(binary, &format::kBinaryFormat, 1900, 1mb)
FORMAT_BENCH(binary, &format::kBinaryFormat, 19000, 10mb)

// The chunked update after typing one character (alternating between two documents that differ by
// it, so each update has one changed chunk).
BENCH(format_chunked_update_100k) {
  FormatDoc* d = heap_new<FormatDoc>(100000);
  const Node* a = d->st->doc.get();
  Transaction tr = d->st->tr();
  tr.insert_text("x", text_pos_near(a, middle(a)));
  StateRef edited = d->st->apply(tr);
  const Node* docs[] = {a, edited->doc.get()};
  format::ChunkedDoc* chunks = heap_new<format::ChunkedDoc>(d->st->schema());
  format::ChunkUpdate first = chunks->update(a);
  chunks->commit(first);
  u64 total = first.index.len();
  for (const format::ChunkBytes& c : first.dirty) total += c.bytes.len();
  u32 next = 1;
  u64 written = 0;
  b.run([&] {
    format::ChunkUpdate u = chunks->update(docs[next]);
    chunks->commit(u);
    next ^= 1;
    written = u.index.len();
    for (const format::ChunkBytes& c : u.dirty) written += c.bytes.len();
  });
  b.metric("chunks", (f64)chunks->chunk_count());
  b.metric("stored_bytes", (f64)total, "B");
  b.metric("written_bytes", (f64)written, "B");
  heap_delete(chunks);
  heap_delete(d);
}

// Saving every chunk (the first update) and loading them all back.
BENCH(format_chunked_save_100k) {
  FormatDoc* d = heap_new<FormatDoc>(100000);
  const Schema* s = d->st->schema();
  b.run([&] {
    format::ChunkedDoc chunks(s);
    format::ChunkUpdate first = chunks.update(d->st->doc.get());
    IW_CHECK(first.dirty.len);
  });
  b.metric("mb_per_s", (f64)d->json_bytes / (b.stats.median * 1e-9) / (1 << 20), "MB/s");
  heap_delete(d);
}

BENCH(format_chunked_load_100k) {
  FormatDoc* d = heap_new<FormatDoc>(100000);
  const Schema* s = d->st->schema();
  Array<String> store;
  String index;
  {
    format::ChunkedDoc chunks(s);
    format::ChunkUpdate first = chunks.update(d->st->doc.get());
    for (format::ChunkBytes& c : first.dirty) {
      if (store.len <= c.id) store.resize(c.id + 1);
      store[c.id] = static_cast<String&&>(c.bytes);
    }
    index = static_cast<String&&>(first.index);
  }
  Array<String>* stored = &store;
  format::ChunkFetch fetch = [stored](u32 id, Str* bytes) {
    if (id >= stored->len) return false;
    *bytes = (*stored)[id].str();
    return true;
  };
  b.run([&] {
    format::ChunkedDoc chunks(s);
    format::Decoded back = chunks.load(index.str(), fetch);
    IW_CHECK(back.doc);
  });
  b.metric("mb_per_s", (f64)d->json_bytes / (b.stats.median * 1e-9) / (1 << 20), "MB/s");
  heap_delete(d);
}

}  // namespace iw::test_model

// Implementation files last (unity build).
#include "unity_model.inc"
#include "unity_base.inc"
