#pragma once
// The columnar binary format (port of inkwell-ts packages/format-binary) and the chunked
// container for incremental saves of large documents.
//
// A binary document is the same tree the JSON envelope holds, laid out for size and speed:
//
//   file    := "INKB", version byte, frame([tables, section])
//   frame   := compressor id byte (0 stored, 1 DEFLATE, others registered: see Compressor),
//              [raw size varint when compressed], body
//   tables  := saved type versions, then the node and mark types the sections use (name, flags,
//              attribute names), each referenced by its index
//   section := columns, each a varint length and bytes:
//              struct   per node in pre-order: type, then child count * 2 + nested flag
//              marks    per node: mark set id (0: none)
//              attrs    per element with attributes: attribute set id (0: the type's defaults)
//              payload  per placeholder: the original JSON as a tagged value
//              lengths  per text node: UTF-8 byte length
//              text     all text, concatenated
//              attrdict attribute sets: type, then one tagged value per attribute
//              markdict marks: type, then one tagged value per attribute
//              sets     mark sets: mark count, then mark ids
//
// Integers are LEB128 varints. Tagged values are JSON-like (null, bools, unsigned and negative
// integers, doubles, strings, arrays, objects); strings under 256 bytes are interned per column
// and repeats are written as references. Attribute sets, marks and mark sets are dictionaries, so
// a node costs a few bytes plus its text.
//
// Decoding builds nodes straight from the columns when the stored types match the schema (same
// names, versions and attributes) and the content is valid. Otherwise (types from plugins that are
// not installed, older versions to migrate, content that does not fit) it reads the document as
// JSON and goes through the lenient loader (load_doc_json), so the result and its losses are what
// the JSON format gives for the same document. Input is untrusted: every read is bounds checked,
// counts are limited by the bytes left, decompression stops at the declared size, and damaged data
// returns an error instead of crashing.
//
//   Codec* codec = codec_for(state.config.get(), &kBinaryFormat);
//   Encoded saved = codec->encode(state.doc.get());     // saved.data holds the bytes
//   Decoded loaded = codec->decode(saved.data.str());   // loaded.doc->eq(state.doc.get())
//
// ChunkedDoc splits a document into chunks of about 32 KB of content, each an independent section
// with an id, plus a small index. After an edit only the chunks it touched are written, each under a
// new id, so the stored chunks of the last saved index are never overwritten:
//
//   ChunkedDoc chunks(schema);
//   ChunkUpdate first = chunks.update(doc);   // every chunk, then only what changes
//   ChunkUpdate next = chunks.update(edited);  // next.dirty: the chunk holding the edit
//   // Store next.dirty, then next.index, then chunks.commit(next), then delete next.removed.
//   ChunkedDoc reopened(schema);
//   Decoded d = reopened.load(next.index.str(), [store](u32 id, Str* bytes) { return store->get(id, bytes); });
#include "format/format.h"

namespace iw::format {

// A frame compressor, found by the id byte a frame starts with. The built-ins (kStoredCompressor,
// kDeflateCompressor) take ids 0 and 1; others are registered through BinaryOptions::compressors
// with any other id. Nothing is global: a codec or ChunkedDoc resolves its table once, and a frame
// costs one indirect call. Both functions may run on any thread holding the codec, so context must
// be immutable or synchronized by its owner.
//
//   static bool rle_pack(const void*, Slice<const u8> in, Array<u8>* out) { ... }
//   static bool rle_unpack(const void*, Slice<const u8> in, usize size, Array<u8>* out) { ... }
//   static const Compressor kRle[] = {{.id = 7, .name = "rle", .compress = rle_pack, .decompress = rle_unpack}};
//   BinaryOptions o = {.compression = 7, .compressors = {kRle, 1}};
//
// A frame is written with the selected compressor only when the result is smaller; otherwise (and
// for bodies under 64 bytes) it is stored. Reading a frame whose id is not in the table fails with
// an error.
struct Compressor {
  u8 id = 0;
  Str name;
  // Appends the compressed in to *out. False to store the frame instead.
  bool (*compress)(const void* context, Slice<const u8> in, Array<u8>* out) = nullptr;
  // Writes the decompressed in to *out (empty), which must come to exactly size bytes (at most
  // 1 GiB, as the frame declares). It must stop at size bytes (and fail) on input that would give
  // more. False when in is damaged; any other length than size is rejected too.
  bool (*decompress)(const void* context, Slice<const u8> in, usize size, Array<u8>* out) = nullptr;
  const void* context = nullptr;
};

constexpr u8 kStoredCompressorId = 0;  // the body as is (no size, no call)
constexpr u8 kDeflateCompressorId = 1;  // raw DEFLATE (RFC 1951); context: the level as an integer (null: 6)

extern const Compressor kStoredCompressor;
extern const Compressor kDeflateCompressor;  // level 6

struct BinaryOptions {
  u8 compression = kDeflateCompressorId;  // id of the compressor frames are written with
  u32 level = 6;                          // DEFLATE level, 1 (fast) to 9 (small)
  // Compressors besides the built-ins, for writing (by compression) and reading. Ids must be
  // unique and not 0 or 1; the array must outlive every codec and ChunkedDoc made with it.
  Slice<const Compressor> compressors;
};

constexpr u32 kBinaryVersion = 1;
constexpr u32 kChunkVersion = 1;

// The binary format; Format::options may point to BinaryOptions (null: the defaults above).
extern const Format kBinaryFormat;

// Whether data starts with the binary document magic ("INKB").
bool is_binary_doc(Str data);

// ---------------------------------------------------------------------------------------------
// Chunked storage

struct ChunkedOptions {
  u32 target = 32768;  // chunk size in document positions (at least 64)
  BinaryOptions binary;
};

struct ChunkBytes {
  u32 id;
  String bytes;
};

// Save it in this order: store the dirty chunks, then the index, then call ChunkedDoc::commit, and
// only then delete the removed chunks. Dirty chunks never use an id of the last committed index, so
// a save interrupted or failed at any point leaves that index (or the new one) loadable with all
// its chunks. Until a commit, every update writes again the chunks no committed index holds (an
// unchanged one under the same id and with the same bytes) and lists every chunk replaced since
// the last commit in removed, so the next save completes one that did not finish.
struct ChunkUpdate {
  Array<ChunkBytes> dirty;  // new, changed and not yet committed chunks to store
  Array<u32> removed;       // chunks to delete after the commit (some may never have been stored)
  String index;             // the new index (always rewritten; small)
  u64 serial = 0;           // which update this is (see ChunkedDoc::commit)
};

// Returns the stored bytes of chunk id in *bytes (valid until load returns), false when missing.
using ChunkFetch = Fn<bool(u32 id, Str* bytes)>;

struct ChunkedState;

// Tracks how a document is split into chunks and produces incremental updates. A child far bigger
// than a chunk (a huge table or list) becomes a nested container with chunks of its own, so an
// edit inside it rewrites one of its chunks. Changes are found by node identity: unchanged
// children are the same objects, so finding an edit costs O(log n).
struct ChunkedDoc {
  explicit ChunkedDoc(const model::Schema* schema, const ChunkedOptions& options = {});
  ~ChunkedDoc();
  ChunkedDoc(const ChunkedDoc&) = delete;
  ChunkedDoc& operator=(const ChunkedDoc&) = delete;

  // Brings the chunks in line with doc. The first call (and the first after a load that had to
  // migrate) writes every chunk.
  ChunkUpdate update(const model::Node* doc);
  // Records that every chunk and the index of u are stored, so later updates write only what
  // changes and the ids in u.removed may be given out again once deleted (delete them before the
  // next update). False, changing nothing, when u is not the latest update.
  bool commit(const ChunkUpdate& u);
  // Loads a document from an index and its chunks, replacing what this tracked. When the stored
  // types match the schema the chunk layout is kept, so the next update writes only changes;
  // otherwise the document goes through the lenient JSON loader and the next update rewrites
  // every chunk (and removes the old ones).
  Decoded load(Str index, const ChunkFetch& fetch);

  // The document as of the last update or load (null before, and after a load that went through
  // the JSON loader: it keeps no chunk layout until the next update).
  const model::Node* doc() const;
  // The id of the chunk holding the content at document position pos (0 when out of range).
  u32 locate(i32 pos) const;
  u32 chunk_count() const;

  ChunkedState* state;
};

}  // namespace iw::format
