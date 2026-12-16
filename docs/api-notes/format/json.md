RFC 8259 JSON DOM parser allocated in an `Arena`, plus a streaming JSON writer and serializer.

`format/json.h` (namespace `iw::json`) parses untrusted JSON iteratively without call-stack recursion, validates UTF-8, decodes `\uXXXX` escapes including UTF-16 surrogate pairs, and reports byte offset, 1-based line, and 1-based byte column on failure. Parsed `Value` nodes are 16 bytes, trivial to shallow-copy, and freed all at once with the `Arena`. Unescaped strings borrow directly into the input `Str` unless `ParseOptions::copy_strings` is `true`, so keep the input alive as long as the DOM unless copying is enabled. Numbers are IEEE 754 `f64` values with locale-independent, correctly rounded parsing and shortest round-tripping serialization.

Public signatures share `u8`, `u32`, `usize`, and `f64` (`base/core.h`), `Arena` (`base/memory.h`), `Slice` (`base/array.h`), and `Str` and `String` (`base/str.h`).

## Type

Discriminator enum (`u8`) stored in `Value::type` identifying the six RFC 8259 JSON value kinds: `Null`, `Bool`, `Number`, `String`, `Array`, and `Object`. Default-constructed `Value` instances hold `Type::Null`.

## type_Type.inc

Selects the `Type::Null` enumerator as a compile-time constant. Switch over `v.type` when dispatching across all six JSON kinds, or use `Value::is_*()` predicates and `*_or()` accessors for single-type extraction.

## Value

16-byte tagged union representing one parsed or constructed JSON value (`Type type = Type::Null`, `bool boolean = false`, `u32 len = 0`, and union storage for `f64 num`, `const char* str`, `const Value* items`, or `const Member* members`). Copies are shallow and share the underlying `Arena` data with no destructors. Typed predicates (`is_*`), fallback getters (`bool_or`, `number_or`, `string_or`), slice accessors (`array`, `object`), and chained lookups (`operator[]`, `find`, `has`) handle type mismatches without throwing or aborting.

## type_Value.inc

Reads the elements of `self` as a `Slice<const Value>` via `self.array()`. When `self` is not a `Type::Array`, `array()` returns an empty slice so range-based `for (const Value& item : self.array())` loops execute zero iterations safely.

## Value::is_null

Returns `true` when `type == Type::Null`. Because missing lookups from `operator[]` and `find` return `kNull`, check `has(key)` when you need to distinguish an absent member from an explicit JSON `null`.

## Value_is_null.inc

Tests whether `self` holds a JSON `null` value via `self.is_null()`. Commonly paired with `Value::find` or `Value::operator[]` to detect either a missing entry or an explicit `null`.

## Value::is_bool

Returns `true` when `type == Type::Bool` (JSON `true` or `false`), and `false` for numbers, strings, `null`, arrays, and objects without performing implicit truthiness conversions or coercing numeric zero or one.

## Value_is_bool.inc

Checks whether `self` is a JSON boolean via `self.is_bool()`, returning `bool`. Follow with `self.bool_or(false)` or read `self.boolean` directly once you know the node holds an explicit boolean rather than a missing or differently typed value.

## Value::is_number

Returns `true` when `type == Type::Number`. Parsed JSON numbers are always finite IEEE 754 `f64` values (overflowing inputs fail parsing with `"number out of range"`, while underflows become `0.0`, `-0.0`, or subnormals).

## Value_is_number.inc

Checks whether `self` holds a JSON number via `self.is_number()`, returning `bool`. Use before casting `self.num` to an integer type or when distinguishing an explicit numeric zero from a fallback default value.

## Value::is_string

Returns `true` when `type == Type::String`. When `is_string()` holds, `string()` returns a valid UTF-8 `Str` of `len` bytes pointing into the input or parse `Arena` (unless constructed via `make_string` with unvalidated bytes).

## Value_is_string.inc

Tests whether `self` is a JSON string via `self.is_string()`, returning `bool`. Distinguishes an explicit empty string `""` from a missing or non-string value, both of which `string()` maps to an empty `Str`.

## Value::is_array

Returns `true` when `type == Type::Array`. When `true`, `array()` exposes all `len` elements in document order and `operator[](i)` indexes individual elements with bounds-checked fallback to shared `kNull`.

## Value_is_array.inc

Checks whether `self` is a JSON array via `self.is_array()`, returning `bool`. Distinguishes an explicit empty JSON array `[]` from a missing or differently typed value before iterating `self.array()`.

## Value::is_object

Returns `true` when `type == Type::Object`. When `true`, `object()` returns all `len` `Member` entries in source order, and `find` and `has` search member keys linearly across those entries.

## Value_is_object.inc

Tests whether `self` is a JSON object via `self.is_object()`, returning `bool`. Useful when validating required schema shape before calling `self.object()`, `self.find(...)`, or `self.has(...)` on untrusted input.

## Value::bool_or

Returns `boolean` when `type == Type::Bool`, otherwise returns `fallback` without modifying `*this`. Enables concise schema extraction with defaults on chained lookups such as `doc.find("enabled").bool_or(true)` even when intermediate keys are absent.

## Value_bool_or.inc

Extracts a boolean from `self` via `self.bool_or(true)`, returning the stored JSON boolean when `self.is_bool()` holds and falling back to `true` whenever `self` is missing (`kNull`) or holds a non-boolean JSON type.

## Value::number_or

Returns `num` when `type == Type::Number`, otherwise returns `fallback` without modifying `*this`. Safe to call at the end of a `find` or `operator[]` lookup chain because missing entries resolve to `kNull`.

## Value_number_or.inc

Extracts a floating-point number from `self` via `self.number_or(1.0)`, returning `self.num` when `self` holds a JSON number and falling back to `1.0` if `self` is `null` or any non-numeric JSON type.

## Value::string_or

Returns `Str(str, len)` when `type == Type::String`, otherwise returns `fallback`. Note that an explicit empty JSON string `""` is still `Type::String` and returns `""` rather than `fallback`.

## Value_string_or.inc

Extracts a `Str` view from `self` via `self.string_or("Notes")`, returning `"Notes"` only when `self` is missing or not `Type::String` (an explicit empty JSON string `""` still returns `""`).

## Value::string

Returns `Str(str, len)` when `type == Type::String`, or an empty `Str()` for any other type. The returned view points into either the original input text or the parse `Arena` (not guaranteed NUL-terminated).

## Value_string.inc

Reads the string payload of `self` via `self.string()`, returning an empty `Str` if `self` is not a string. Keep the `Arena` (and input text unless `copy_strings` was set) alive while using the view.

## Value::array

Returns `Slice<const Value>(items, len)` when `type == Type::Array`, or an empty `Slice<const Value>()` for any other type. Enables direct range-based `for` loops without pre-checking `is_array()` or null pointers.

## Value::object

Returns `Slice<const Member>(members, len)` when `type == Type::Object`, or an empty `Slice<const Member>()` for any other type. Members appear in original parsed (or constructed) order, including any duplicate keys.

## Value_object.inc

Returns the `Slice<const Member>` entries of `self` via `self.object()`. Iterating `for (const Member& m : self.object())` preserves document key order and safely does nothing when `self` is not an object.

## Value::operator[]

Returns `items[i]` when `type == Type::Array` and `i < len`; otherwise returns a reference to shared `kNull`. Safe to chain without intermediate bounds or type checks, for example `doc["items"][0].string()`.

## Value_operator.inc

Indexes element `1` of `self` via `self.operator[](1)` (written `self[1]` in idiomatic code), returning a `const Value&` to that item or `kNull` when `self` is not an array or has fewer than two elements.

## Value::find

Performs a linear scan over `members[0..len)` when `type == Type::Object` and returns the first member whose `key == key`, or `kNull` if absent or if `*this` is not an object. For duplicate keys in JSON input, the first occurrence wins. Linear scan suits typical small document objects; index large objects externally if needed.

## Value_find.inc

Looks up member `"Notes"` on `self` via `self.find("Notes")`, returning its `const Value&` (or `kNull` if missing or not an object) so callers can chain `.string_or(...)` or `.number_or(...)`.

## Value::has

Performs a linear scan over `members[0..len)` and returns `true` if `type == Type::Object` and any member matches `key`, or `false` otherwise. Unlike `!find(key).is_null()`, `has(key)` returns `true` for `"key": null`.

## Value_has.inc

Checks whether JSON object `self` contains a member named `"Notes"` via `self.has("Notes")`, returning `bool`. Returns `true` even when `"Notes"` maps to `null`, reliably distinguishing presence from missing keys.

## Member

One key/value pair of a JSON object: `Str key` and `Value value`. Stored contiguously in the parse `Arena` in input order (or copied into the arena by `make_object`).

## type_Member.inc

Constructs a `Type::Object` `Value` from a `Slice<const Member>` via `make_object(a, members)`, allocating the member array and copying every member's `key` string bytes into `Arena` `a` while preserving key order.

## kNull

Global shared `const Value` with `Type::Null` returned by reference from `Value::operator[]` and `Value::find` on out-of-range indices, missing keys, or type mismatches so lookups can chain without allocation or null pointers.

## kNull.inc

Returns a copy of the global `kNull` sentinel `Value` (`Type::Null`). Functions returning `const Value&` for missing JSON lookups can return `kNull` directly to stay consistent with `Value::find` and `Value::operator[]`.

## ParseOptions

Configuration passed to `parse`: `u32 max_depth = 1024` (maximum container nesting depth; deeper nesting fails with `"nesting too deep"`), `bool copy_strings = false` (when `true`, copies every non-empty string into the `Arena` so the DOM outlives `text`), and `bool replace_invalid = false` (when `true`, replaces invalid UTF-8 bytes and unpaired `\uXXXX` surrogate escapes with `U+FFFD` instead of failing).

## type_ParseOptions.inc

Reads the configured nesting limit `value.max_depth` (default `1024`) from `ParseOptions`. Lower `max_depth` when parsing untrusted payloads with tight memory budgets, or enable `copy_strings` when discarding the source text buffer immediately.

## Error

Diagnostic populated by `parse` on failure when `err != nullptr`: `usize offset = 0` (0-based byte offset into `text`), `u32 line = 0` (1-based line number counting `'\n'`), `u32 column = 0` (1-based byte column within `line`), and `const char* message = ""` (static string literal describing the first error).

## type_Error.inc

Reads the 0-based byte offset `value.offset` from a `json::Error` populated after `parse` returns `false`. Combine `offset`, `line`, `column`, and `message` to report exact syntax diagnostics to users or logs.

## parse

Parses one RFC 8259 JSON value from `text` into `*out`, allocating arrays, objects, and escaped (or copied) strings in `arena`. Skips an optional leading UTF-8 BOM (`0xEF 0xBB 0xBF`) and allows leading and trailing JSON whitespace (`' '`, `'\n'`, `'\r'`, `'\t'`), rejecting any trailing tokens. Rejects leading zeros in numbers, unescaped control bytes `< 0x20`, overflowing numbers (`1e999`), strings longer than `0xFFFFFFFF` bytes (or `0xFFFFFFFF / 3` raw bytes when escaped), and nesting deeper than `options.max_depth`. On failure, resets `*out` to `Type::Null`, fills `*err` if non-null, and returns `false`.

## parse.inc

Parses the JSON object `{"title":"Notes","count":3}` into `*out` using `arena` via `parse(...)` with default `ParseOptions`, returning `true` on success. Pass an `Error*` fourth argument to inspect failure offsets and messages.

## make_bool

Constructs a `Type::Bool` `Value` holding `b` in place without allocating from any `Arena`. Use when programmatically building JSON DOM trees for unit tests, schema defaults, or structured format conversions.

## make_bool.inc

Creates a JSON boolean `Value` set to `true` via `make_bool(true)`. Pair with `make_object` or `make_array` to assemble a DOM tree in code before passing it to `write` or `equal`.

## make_number

Constructs a `Type::Number` `Value` holding `f64 n` without arena allocation. Unlike `parse`, `make_number` accepts any `f64` including `NaN` or infinities; `write_number` and `write` later serialize non-finite numbers as `"null"`.

## make_number.inc

Creates a JSON number `Value` holding `1.0` via `make_number(1.0)` without arena allocation. When serialized with `write` or `write_number`, exact integers below `2^53` emit without a decimal fraction (`"1"`).

## make_string

Constructs a `Type::String` `Value` by copying `s` into `Arena` `a` (allocating at least 1 byte even for empty strings; not NUL-terminated). Caller retains ownership of `a`, and the returned `Value` remains valid until `a` is reset or destroyed.

## make_string.inc

Copies the string `"Notes"` into `Arena` `a` and wraps it as a `Type::String` `Value` via `make_string(a, "Notes")`. Because bytes are copied into `a`, temporary source strings may be freed afterward.

## make_array

Constructs a `Type::Array` `Value` by allocating `items.len` `Value` slots in `Arena` `a` and shallow-copying each element from `items` (sets `items = nullptr` when empty). Any nested strings or containers inside `items` must already live in `a` or outlive the DOM.

## make_array.inc

Builds a JSON array `Value` in `Arena` `a` from `Slice<const Value> items` via `make_array(a, items)`. Useful for constructing expected DOM fixtures in tests or assembling dynamic JSON documents.

## make_object

Constructs a `Type::Object` `Value` in `Arena` `a` from `members`, allocating the `Member` array and copying every member's `key` string bytes into `a` while shallow-copying each `member.value`. Preserves member order verbatim, including duplicate keys if present.

## equal

Iterative deep structural equality comparison between `a` and `b` using an explicit heap work stack (safe for arbitrarily deep DOMs). Types must match; numbers compare with IEEE `==` (`0.0 == -0.0` is `true`, `NaN != NaN`); strings compare byte-for-byte; arrays compare element-by-element; and objects compare members **in order** (both key and value at each index `i`, not unordered key-set equality).

## equal.inc

Performs a deep structural comparison of JSON values `a` and `b` via `equal(a, b)` and returns `bool`. Remember that object member order is significant when comparing two `Type::Object` values.

## WriteOptions

Formatting options for `Writer` and `write`: `u32 indent = 0` (spaces per nesting level; `0` emits compact single-line JSON with `":"` and no newlines, while non-zero emits newlines, `depth * indent` leading spaces, and `": "` after keys) and `bool ascii_only = false` (escapes every non-ASCII code point as `\uXXXX`, using UTF-16 surrogate pairs above `U+FFFF`).

## type_WriteOptions.inc

Reads `value.indent` from a `WriteOptions` struct (default `0` for compact output). Set `indent = 2` for human-readable configuration files or debug dumps, and `ascii_only = true` when emitting pure-ASCII JSON.

## write_number

Appends the shortest locale-independent decimal representation of `v` that parses back to the exact same IEEE 754 `f64` bits. Non-finite values (`NaN`, `+inf`, `-inf`) append `"null"`; zero preserves sign (`"0"` or `"-0"`); exact integers with `|v| < 2^53` append plain digits without `.0` or an exponent; all other normals and subnormals emit shortest round-tripping `%.<prec>g` text with `'.'` regardless of the active C locale.

## write_number.inc

Appends the JSON numeric serialization of `1.0` (formatted as plain integer `"1"`) to `out` via `write_number(out, 1.0)`. Use `write_number` directly when building custom JSON fragments without instantiating a `Writer`.

## write_string

Appends `s` enclosed in double quotes as a valid RFC 8259 JSON string literal. Escapes `"`, `\`, `\n`, `\r`, `\t`, `\b`, `\f`, and other control bytes `< 0x20` as `\u00xx`. Invalid UTF-8 bytes are replaced with `U+FFFD` (raw UTF-8 bytes or `\ufffd` when `ascii_only` is `true`) so output is always valid JSON. When `ascii_only` is `true`, every valid non-ASCII code point is written as `\uXXXX` (or a surrogate pair above `U+FFFF`).

## write_string.inc

Appends `"Notes"` as the quoted JSON string literal `"\"Notes\""` to `out` via `write_string(out, "Notes")` with default `ascii_only = false`. Valid UTF-8 above `0x7F` passes through unescaped unless `ascii_only` is `true`.

## Writer

Streaming JSON serializer that writes directly into `*out` (`String* out = nullptr`) according to `WriteOptions options` without allocating a DOM. Automatically inserts commas, colons (`":"` or `": "`), newlines, and indentation while tracking open containers on an internal stack (empty `{}` and `[]` emit without interior newlines even when indented). Misuse (such as emitting a value in an object without calling `key()` first, calling `key()` outside an object, or unbalanced `end_object()`/`end_array()`) triggers `IW_ASSERT` in debug builds.

## type_Writer.inc

Emits a JSON `null` literal through `Writer` via `self.null()`, automatically inserting any leading comma, newline, and indentation required by the enclosing array or object key before appending `"null"`.

## Writer::begin_object

Writes `'{'` as the next value (handling any leading separator and indentation) and pushes an object frame onto the writer stack. Inside an object frame, alternate `key(...)` with value methods until `end_object()`.

## Writer_begin_object.inc

Opens a JSON object on `self` via `self.begin_object()`, pushing an object container frame onto the writer stack. Pair with `self.key(...)`, value calls, and a matching `self.end_object()` call to emit a complete JSON object.

## Writer::end_object

Closes the innermost open JSON object by writing `'}'` (preceded by a newline and outer indentation if the object had at least one member and `options.indent > 0`). Asserts in debug builds that an object is open and not awaiting a value after `key()`.

## Writer_end_object.inc

Closes the current JSON object on `self` via `self.end_object()`, popping the object frame from the writer stack. Empty objects always emit `{}` on a single line even when `options.indent` is non-zero.

## Writer::begin_array

Writes `'['` as the next value (inserting any enclosing comma and indentation) and pushes an array frame onto the writer stack. Follow with zero or more value calls and a matching `end_array()`.

## Writer_begin_array.inc

Opens a JSON array on `self` via `self.begin_array()`, pushing an array frame onto the writer stack. Subsequent calls to `number`, `string`, `boolean`, `null`, `begin_object`, or nested `begin_array` automatically receive commas and indentation.

## Writer::end_array

Closes the innermost open JSON array by writing `']'` (preceded by a newline and outer indentation if the array had at least one element and `options.indent > 0`). Asserts in debug builds that an array frame is on top of the stack.

## Writer_end_array.inc

Closes the current JSON array on `self` via `self.end_array()`, popping the array frame from the writer stack. Empty arrays always emit `[]` with no interior line break regardless of `options.indent`.

## Writer::key

Writes an object member key `k` escaped via `write_string`, followed by `':'` (or `": "` when `options.indent > 0`), inserting a leading comma and indentation after previous members. Must be called inside an open object when not already expecting a member value (`IW_ASSERT` in debug builds), and must be followed by exactly one value call.

## Writer_key.inc

Emits the JSON object member key `"Notes"` followed by a colon via `self.key("Notes")`. Follow immediately with a single value call (`string`, `number`, `boolean`, `null`, `begin_object`, `begin_array`, `value`, or `raw`).

## Writer::null

Emits the literal `null` as one JSON value (top-level value, array element, or object member value after `key()`), automatically inserting any required leading comma, newline, and indentation for the enclosing container.

## Writer::boolean

Emits `true` or `false` as one JSON value (top-level value, array element, or keyed object member value), automatically inserting any required leading comma, newline, and indentation for the enclosing container.

## Writer_boolean.inc

Writes the JSON boolean literal `true` to `self` via `self.boolean(true)` as the next top-level value, array element, or keyed object member value, emitting separating punctuation and indentation automatically.

## Writer::number

Emits `n` as one JSON value via `write_number(*out, n)` (shortest exact round-tripping decimal, or `"null"` for `NaN` and infinity), automatically inserting any required leading comma, newline, and indentation for the enclosing container.

## Writer_number.inc

Writes the numeric value `1.0` (formatted as plain integer `1`) to `self` via `self.number(1.0)` as the next value in the JSON stream, with enclosing commas and indentation handled automatically.

## Writer::string

Emits `s` as one quoted and escaped JSON string value via `write_string(*out, s, options.ascii_only)`, automatically inserting any required leading comma, newline, and indentation for the enclosing container.

## Writer_string.inc

Writes the quoted JSON string `"Notes"` to `self` via `self.string("Notes")` as the next value in the JSON stream, honoring `self.options.ascii_only` when escaping non-ASCII UTF-8 bytes and inserting commas automatically.

## Writer::value

Iteratively serializes an existing DOM `Value` tree `v` as one JSON value without call-stack recursion, honoring `options.indent` and `options.ascii_only`. Lets streaming code embed parsed or built DOM subtrees inside a larger output stream.

## Writer_value.inc

Serializes an already-constructed or parsed DOM node `v` into the active `Writer` stream via `self.value(v)`, automatically placing it with the right surrounding punctuation and indentation without consuming recursive stack depth.

## Writer::raw

Inserts pre-serialized JSON text `json_text` verbatim as one value (after emitting any required leading comma and indentation). Does **not** validate, escape, or re-indent `json_text`; callers must supply valid JSON representing exactly one value.

## Writer_raw.inc

Splices pre-serialized JSON `{"ok":true}` directly into `self` via `self.raw("{\"ok\":true}")` without re-parsing or re-escaping it. Useful for caching serialized subtrees while streaming larger responses when you already guarantee valid JSON.

## write

Convenience wrapper that constructs a `Writer{&out, options}` and serializes DOM value `v` by appending JSON text to `out` (does not clear any existing contents of `out`). Iterative, so arbitrarily deep DOMs use no recursive stack frames.

## write.inc

Appends compact RFC 8259 JSON for DOM value `v` to `out` via `write(out, v)` using default `WriteOptions`. Pass `{.indent = 2}` as the third argument for pretty-printed output.
