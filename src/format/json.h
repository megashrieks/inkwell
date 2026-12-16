#pragma once
// JSON (RFC 8259): a DOM parser and a streaming writer.
//
// The parser is iterative (no recursion, so nesting depth costs no stack), validates UTF-8,
// decodes \u escapes including surrogate pairs, and reports the byte offset, line and column of
// the first error. Input is untrusted: malformed text of any shape returns an error, never a
// crash. The DOM lives in an arena: one bump allocation per container and per escaped string, no
// destructors, released with the arena. Strings without escapes point into the input text, so the
// input must outlive the DOM (set ParseOptions::copy_strings otherwise).
//
// Numbers are IEEE doubles. Parsing is correctly rounded and writing emits the shortest text that
// parses back to the same bits, so number -> text -> number round trips are exact. A number too
// large for a double (1e999) is an error ("number out of range"); one too small to be nonzero
// becomes 0 or a subnormal, as in JavaScript.
//
//   Arena arena{};
//   json::Value doc;
//   json::Error err;
//   if (!json::parse(text, arena, &doc, &err)) log_info("%u:%u: %s", err.line, err.column, err.message);
//   f64 level = doc.find("attrs").find("level").number_or(1);
//
//   String out;
//   json::Writer w{&out};
//   w.begin_object();
//   w.key("type");
//   w.string("doc");
//   w.end_object();
#include "base/base.h"

namespace iw::json {

enum class Type : u8 { Null, Bool, Number, String, Array, Object };

struct Member;

// A parsed value. 16 bytes; copies are shallow (they share the arena data).
struct Value {
  Type type = Type::Null;
  bool boolean = false;
  u32 len = 0;  // String: bytes, Array: items, Object: members
  union {
    f64 num;
    const char* str;
    const Value* items;
    const Member* members;
  };

  Value() : num(0) {}

  bool is_null() const { return type == Type::Null; }
  bool is_bool() const { return type == Type::Bool; }
  bool is_number() const { return type == Type::Number; }
  bool is_string() const { return type == Type::String; }
  bool is_array() const { return type == Type::Array; }
  bool is_object() const { return type == Type::Object; }

  // Typed accessors with a fallback for other types.
  bool bool_or(bool fallback) const { return type == Type::Bool ? boolean : fallback; }
  f64 number_or(f64 fallback) const { return type == Type::Number ? num : fallback; }
  Str string_or(Str fallback) const { return type == Type::String ? Str(str, len) : fallback; }
  Str string() const { return type == Type::String ? Str(str, len) : Str(); }

  // Array items (an empty slice for other types).
  Slice<const Value> array() const { return type == Type::Array ? Slice<const Value>(items, len) : Slice<const Value>(); }
  Slice<const Member> object() const;
  // Array item i, or a null value when out of range or not an array.
  const Value& operator[](usize i) const;
  // Object member by key (the first one for duplicate keys), or a null value. Linear: objects in
  // documents are small; index large objects yourself.
  const Value& find(Str key) const;
  bool has(Str key) const;
};

struct Member {
  Str key;
  Value value;
};

inline Slice<const Member> Value::object() const {
  return type == Type::Object ? Slice<const Member>(members, len) : Slice<const Member>();
}

// A shared null value (what lookups return for missing entries).
extern const Value kNull;

struct ParseOptions {
  u32 max_depth = 1024;          // deeper nesting is an error
  bool copy_strings = false;     // copy every string into the arena (the DOM then outlives the input)
  bool replace_invalid = false;  // invalid UTF-8 and unpaired surrogate escapes become U+FFFD instead of errors
};

struct Error {
  usize offset = 0;  // byte offset of the error
  u32 line = 0;      // 1-based
  u32 column = 0;    // 1-based, in bytes
  const char* message = "";
};

// Parses text into out (allocated in arena). On failure returns false, fills err (optional) and
// leaves out null. Leading and trailing whitespace is allowed, anything else after the value is
// an error. A leading UTF-8 byte order mark is skipped.
bool parse(Str text, Arena& arena, Value* out, Error* err = nullptr, const ParseOptions& options = {});

// Builders for DOMs made in code (tests, conversions). Strings and arrays are copied into the arena.
Value make_bool(bool b);
Value make_number(f64 n);
Value make_string(Arena& a, Str s);
Value make_array(Arena& a, Slice<const Value> items);
Value make_object(Arena& a, Slice<const Member> members);

// Deep equality. Numbers compare by value (0 == -0; parsed JSON never holds NaN), object members
// in order.
bool equal(const Value& a, const Value& b);

// ---------------------------------------------------------------------------------------------
// Writer

struct WriteOptions {
  u32 indent = 0;           // spaces per level; 0 writes compact JSON
  bool ascii_only = false;  // escape every non-ASCII character as \uXXXX (surrogate pairs above U+FFFF)
};

// Appends the shortest decimal text that parses back to exactly v (integers without a fraction or
// exponent). Non-finite values, which JSON cannot represent, write "null".
void write_number(String& out, f64 v);
// Appends s as a JSON string literal. Invalid UTF-8 in s is written as U+FFFD, so the output is
// always valid JSON.
void write_string(String& out, Str s, bool ascii_only = false);

// Streaming writer: emits JSON while walking a structure, without building a DOM. Commas, colons
// and indentation are inserted automatically. Each value call writes one value: an array item,
// an object member value after key(), or the top-level value. Misuse (a value where a key is
// expected, unbalanced end calls) asserts in debug builds.
struct Writer {
  String* out = nullptr;
  WriteOptions options;

  void begin_object();
  void end_object();
  void begin_array();
  void end_array();
  void key(Str k);
  void null();
  void boolean(bool b);
  void number(f64 n);
  void string(Str s);
  void value(const Value& v);
  // Already serialized JSON for one value (a memoized subtree). Not validated.
  void raw(Str json_text);

  // Open containers: bit 0 set for objects, bit 1 set once the container has an entry.
  Array<u8> stack;
  bool after_key = false;

 private:
  void before_value();
  void close(u8 kind, char c);
  void newline(u32 depth);
};

// Serializes a DOM value.
void write(String& out, const Value& v, const WriteOptions& options = {});

}  // namespace iw::json
