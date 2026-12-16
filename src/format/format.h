#pragma once
// Serialization formats (port of inkwell-ts packages/core/src/format.ts and unknown.ts).
//
// A Format turns a document into data and back. Canonical JSON and plain text live here; markdown
// (format/markdown_format.h), HTML (format/html.h) and the columnar binary format (format/binary.h) sit
// next to them, and anyone can add more. Formats are plug and play: a format builds a Codec per
// configuration from what plugins contributed under its key (PluginSpec::extensions), so a plugin
// that adds a node also teaches the markdown and HTML formats to write and read it. Codecs are
// cached per configuration (or schema) and format.
//
// Lossy formats never drop content silently: encode and decode report Loss entries saying what
// could not be represented and how it was kept. Loading is lenient and never fails on content:
// nodes and marks of plugins that are not installed become placeholders (unknown_block,
// unknown_inline, unknown_mark) holding the original JSON, which is written back unchanged on save;
// invalid attribute values fall back to their defaults; content that does not fit its parent is
// completed, wrapped or dropped; saved types older than the schema's go through the specs' migrate
// functions first. Every decoded document passes Node::check and holds valid UTF-8. Only data that
// cannot be read at all (not JSON, a newer envelope version, a damaged binary file) is an error.
//
// The saved form (kJson) is an envelope: {"format":"inkwell","v":1,"types":{...},"doc":{...}}, where
// "types" lists the versions of node and mark types that are not 1 (left out when there are none).
// Encoding memoizes per subtree: an edit only re-serializes the B-tree chunks it touched.
#include "format/json.h"
#include "model/state.h"

namespace iw::format {

// ---------------------------------------------------------------------------------------------
// Losses

struct Loss {
  Array<i32> path;  // child indices from the document down to the first affected node
  String type;      // the node or mark type involved
  String reason;
  String fallback;  // how the content was kept ("placeholder", "default", "json"...); empty: dropped
  u32 count = 1;    // how many times it happened (repeats fold into the first entry)
};

// Collects losses, folding repeats (same type, reason and fallback) into one entry with a count.
struct LossLog {
  Array<Loss> list;
  HashMap<u64, u32> index;  // key hash -> first entry with that hash

  void add(Slice<const i32> path, Str type, Str reason, Str fallback = Str());
  // Adds every entry of other (counts included).
  void add_all(const LossLog& other);
};

// ---------------------------------------------------------------------------------------------
// Formats and codecs

struct Encoded {
  String data;  // UTF-8 text, or bytes for binary formats
  Array<Loss> losses;
};

struct Decoded {
  model::NodeRef doc;            // null when the data could not be read (see error)
  Array<Loss> losses;
  const char* error = nullptr;   // static message when doc is null
};

// A format's encoder and decoder for one schema and its plugins' contributions. Codecs may keep
// memo state between calls: like the schema, a codec belongs to one thread at a time.
struct Codec {
  virtual ~Codec() = default;
  virtual Encoded encode(const model::Node* doc) = 0;
  virtual Decoded decode(Str data) = 0;
};

// Identifies what plugins contribute to a format: PluginExtension{&key, &rules}.
struct FormatKey {
  const char* name;
};

struct FormatContext {
  const model::Schema* schema = nullptr;
  // The data of the plugins' extensions under the format's key, highest priority first.
  Slice<const void* const> contributions;
};

// A format: a static description that makes codecs. Format objects must outlive the
// configurations and schemas they are used with (codecs are cached by their address).
struct Format {
  Str name;
  const FormatKey* key = nullptr;  // contributions key (null: takes none)
  Codec* (*create)(const Format* format, const FormatContext& context) = nullptr;  // heap_new'd
  const void* options = nullptr;   // format specific (TextOptions for kText)
};

// Lossless canonical JSON text: the saved form (an envelope, see above).
extern const Format kJsonFormat;
// Plain text: textblocks as lines (leaves by their to_text), marks and structure reported as
// losses. Decoding makes one default textblock per line.
extern const Format kTextFormat;

struct TextOptions {
  Str block_separator = "\n";
};

// The codec of format for a configuration (with its plugins' contributions) or a bare schema (no
// contributions). Built once, cached with the configuration or schema, valid while it lives.
Codec* codec_for(const model::Configuration* config, const Format* format);
Codec* codec_for(const model::Schema* schema, const Format* format);
// An uncached codec owned by the caller (heap_delete it).
Codec* codec_create(const model::Schema* schema, Slice<const void* const> contributions, const Format* format);

// Encodes a state's document (or doc) with a format, decodes data into the state's schema.
Encoded serialize(const model::EditorState& state, const Format* format, const model::Node* doc = nullptr);
Decoded deserialize(const model::EditorState& state, const Format* format, Str data);

// ---------------------------------------------------------------------------------------------
// Placeholders (unknown types)

constexpr Str kUnknownBlock = "unknown_block";
constexpr Str kUnknownInline = "unknown_inline";
constexpr Str kUnknownMark = "unknown_mark";

bool is_unknown(const model::Node* node);
bool is_unknown_mark(const model::Mark* mark);

// Builds the set that adding the marks one by one with model::add_to_set gives, in time linear in
// the marks (add_to_set costs the size of the set so far), for large sets from untrusted input.
// Marks of a type that excludes nothing (placeholders) stack without limit.
struct MarkSetBuilder {
  void add(const model::Mark* mark);
  // The set, and starts over.
  model::MarkSetRef finish();

  Array<Array<const model::Mark*>> by_rank;  // the marks of each type, in order
  Array<u32> generation;                     // by rank: bumped when its marks are dropped
  Array<u32> present;                        // ranks with marks
  HashMap<const model::Mark*, u32> members;  // mark: its rank's generation when added
  Array<model::MarkRef> keep;
};

// ---------------------------------------------------------------------------------------------
// Envelope, versions and migrations

constexpr Str kFormatId = "inkwell";
constexpr u32 kEnvelopeVersion = 1;  // version of the envelope layout itself

struct TypeVersion {
  Str name;
  u32 version;
};

// Current versions of the schema's node and mark types that are not 1 (nodes, then marks).
void type_versions(const model::Schema* schema, Array<TypeVersion>& out);
// Whether content saved with these versions (missing names: 1) needs migrating.
bool needs_upgrade(const model::Schema* schema, Slice<const TypeVersion> saved);
// Runs the specs' migrate functions over saved document JSON, building changed parts in arena.
// Returns json itself when nothing needs migrating.
json::Value upgrade_json(const model::Schema* schema, const json::Value& json, Slice<const TypeVersion> saved, Arena& arena);

// Loads saved document JSON leniently (migrations first). Never fails: anything unusable yields
// an empty document and a loss. shared: arrays and objects of the JSON may be shared by many nodes
// (the binary format's mark sets and attribute dictionaries), so each is converted once and reused,
// keeping the time linear in the distinct JSON instead of in what it expands to.
Decoded load_doc_json(const model::Schema* schema, const json::Value& json, Slice<const TypeVersion> saved = {}, bool shared = false);
// Reads an envelope (or bare node JSON, as model::node_json writes it) and loads it. Fails only
// for an envelope of a newer version.
Decoded load_envelope(const model::Schema* schema, const json::Value& json);
// Loads one node leniently (placeholders for unknown types, defaults for invalid attributes, content
// repaired), as a child of a node with inline content when inline_parent. Null when dropped.
model::NodeRef load_node_json(const model::Schema* schema, const json::Value& json, bool inline_parent, LossLog* losses = nullptr);

// Saved versions from an envelope's "types" object (names point into the JSON).
void read_versions(const json::Value& types, Array<TypeVersion>& out);
u32 saved_version(Slice<const TypeVersion> saved, Str name);
// saved_version in constant time per lookup (the first entry of a name wins, as there).
struct SavedVersions {
  HashMap<Str, u32> first;
  explicit SavedVersions(Slice<const TypeVersion> saved);
  u32 get(Str name) const;
};

// ---------------------------------------------------------------------------------------------
// Writing JSON (placeholders write back the content they stand for)

// Unknown types met while writing whose saved version is not 1, in the order found (duplicates
// possible: dedupe_versions folds them).
using VersionLog = Array<TypeVersion>;
void dedupe_versions(VersionLog& log);

// Appends the JSON of a mark, a node (with its subtree) or a model value. Placeholders write the
// original JSON; an inline placeholder takes the marks it has now. versions (optional) collects
// the saved versions of unknown types.
void write_mark_json(String& out, const model::Mark* mark, VersionLog* versions = nullptr);
void write_node_json(String& out, const model::Node* node, VersionLog* versions = nullptr);
void write_value_json(String& out, const model::Value& value);
// The envelope head up to the document: {"format":"inkwell","v":1[,"types":{...}],"doc":
void write_envelope_head(String& out, Slice<const TypeVersion> current, Slice<const TypeVersion> unknown);
// A JSON DOM copy of a model value (arena allocated).
json::Value value_to_dom(const model::Value& value, Arena& arena);

// ---------------------------------------------------------------------------------------------
// Utilities shared by the formats

// Whether s is valid UTF-8 (no overlongs, surrogates or code points above U+10FFFF).
bool utf8_valid(Str s);
// Appends s to out with every invalid UTF-8 sequence replaced by U+FFFD.
void utf8_scrub(String& out, Str s);

// Which marks node types allow, remembered per type and mark set (sets are interned): checking the
// children of many nodes that share a large set costs its size once instead of once per child, so
// loaders of untrusted input stay linear in it.
struct MarkFit {
  struct Dropped {
    const model::MarkType* type;
    u32 count;  // marks of the type in the set
  };
  struct Entry {
    model::MarkSetRef set;      // the key, kept so its address is not reused
    model::MarkSetRef allowed;  // the marks of set the node type allows
    bool all;                   // allowed is set
    Array<Dropped> dropped;     // the other marks, by type in set order
  };
  // The entry for set (not null) in a node of type. Valid until the next call.
  const Entry& entry(const model::NodeType* type, const model::MarkSet* set);
  // type->valid_content(content), with the marks checked through the entries.
  bool valid_content(const model::NodeType* type, const model::Fragment& content);

  Array<HashMap<const model::MarkSet*, Entry>> by_type;  // by NodeType::index
};

// Builds valid content for a node of type from children (each valid on its own): runs of children
// that do not fit are wrapped (inline content in a paragraph) or completed with required nodes,
// marks the type does not allow are removed, and what still does not fit is dropped. Problems go to
// losses (path: the parent's). False when no valid content can be made (a required child that
// cannot be created). fit (optional) remembers the mark checks across calls.
bool fit_content(const model::NodeType* type, Slice<const model::Node* const> children, model::Fragment* out, LossLog* losses,
                 Slice<const i32> path, MarkFit* fit = nullptr);

}  // namespace iw::format
