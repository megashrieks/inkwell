# `text/fonts.h`

Font collection managing generic font families (`Sans`, `Serif`, `Mono`), CSS Fonts 4 style matching, synthetic bold/oblique flags, and lazy per-codepoint fallback chains.

`text/fonts.h` discovers and memory-maps system fonts on demand rather than scanning at startup. On Windows, discovery reads known face filenames from the system fonts directory and maps each file lazily on first match; on macOS, discovery inspects known system font paths and enumerates up to `64` faces per collection; on Linux, discovery scans font directories configured via `FONTCONFIG_FILE` or standard system and user font configuration paths plus standard font directories, matching candidate families by filename prefix and OpenType family name while preferring normal width (`width == 5`). A `FontCollection` is single-threaded (UI thread only) and owns every `Font` loaded into it, so returned `FaceRef::font` pointers stay valid until `fonts_destroy`.

Public signatures share `u8`, `u16`, `u32`, `u64`, `f64`, and `usize` (`base/core.h`), `Str` (`base/str.h`), and `Font` (`text/font.h`).

```cpp
enum class Generic : u8 {
  Sans, Serif, Mono
};
```

Scoped `u8` enum identifying the three generic font families managed by a `FontCollection`: `Generic::Sans` (UI sans-serif), `Generic::Serif` (editorial serif), and `Generic::Mono` (fixed-width monospace). Used as the family key in `FontStyle`, `fonts_add`, and `fonts_family_name`.

Example (`type_Generic.inc`):

```cpp
#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

auto example(FontCollection* c) {
  return fonts_family_name(c, Generic::Sans);
}
```

Calls `fonts_family_name(c, Generic::Sans)` to lazily discover the collection's sans-serif generic family and return its resolved family name as a borrowed `Str`. Discovery runs at most once per family and `fonts_add` sets the family name only while empty, so a non-empty returned view stays valid until `fonts_destroy(c)` (an empty view from an unpopulated family may be populated by a later `fonts_add`).

```cpp
enum Synth : u8 {
  SynthNone = 0, SynthBold = 1, SynthOblique = 2
};
```

Unscoped `u8` bitmask enum specifying rasterization-time style synthesis when no close weight or true italic face is available: `SynthNone = 0`, `SynthBold = 1` (set when `style.weight > face.weight + 200`), and `SynthOblique = 2` (set when `style.italic && !face.font.italic`). Synthesis alters glyph drawing without changing glyph advance widths.

Example (`type_Synth.inc`):

```cpp
#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

constexpr auto example = Synth::SynthNone;
```

Binds compile-time constant `example` to `Synth::SynthNone` (`0`), indicating a matched face requires neither synthetic bold emboldening nor synthetic oblique slanting during glyph rasterization. Combine `SynthBold` and `SynthOblique` with bitwise OR when testing rasterizer synthesis paths.

```cpp
struct FaceRef {
  const Font* font = nullptr;
  u8 synth = SynthNone;
  u8 position = 0;
};
```

Lightweight value pairing a borrowed `const Font* font = nullptr` with `u8 synth = SynthNone` (bitmask of `Synth` flags) and `u8 position = 0` (script position set by layout for subscript/superscript runs, left `0` by `fonts_match` and `fonts_fallback`). Supports value equality (`operator==`) across all three fields; `font` is null only when the collection has no loadable face at all.

Example (`type_FaceRef.inc`):

```cpp
#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

auto example(FontCollection* c, FaceRef primary) {
  return fonts_fallback(c, FontStyle{}, primary, 1);
}
```

Calls `fonts_fallback(c, FontStyle{}, primary, 1)` to query the collection's fallback chain for code point `1` (`U+0001`) under default `FontStyle{}` (`Sans`, weight `400`, upright), returning `primary` unchanged when no fallback face maps that code point.

```cpp
struct FontStyle {
  Generic family = Generic::Sans;
  u16 weight = 400;
  bool italic = false;
};
```

Style request passed to `fonts_match` and `fonts_fallback`: `Generic family = Generic::Sans`, `u16 weight = 400` (CSS Fonts 4 range `1..1000`), and `bool italic = false`. Weight matching follows CSS Fonts 4 rules (`400..500` searches up to `500` first, then lighter descending, then heavier; `< 400` prefers lighter; `> 500` prefers heavier) after matching `italic`.

Example (`type_FontStyle.inc`):

```cpp
#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

auto example(FontCollection* c) {
  return fonts_match(c, FontStyle{});
}
```

Calls `fonts_match(c, FontStyle{})` to resolve the default regular upright sans-serif style (`Generic::Sans`, weight `400`, `italic = false`) against `c`, lazily discovering and mapping only the selected face and returning a `FaceRef` ready for shaping.

```cpp
struct FontCollection;
```

Opaque handle owning generic families (`Sans`, `Serif`, `Mono`), fallback families, match and fallback caches, and any native shaping face handles. Obtain the process-wide singleton from `fonts_system()`, a fresh system-configured collection from `fonts_create_system()`, or an empty collection from `fonts_create()`. Single-threaded; destroy owned collections with `fonts_destroy`.

Example (`type_FontCollection.inc`):

```cpp
#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

auto example(FontCollection* c) {
  return fonts_destroy(c);
}
```

Calls `fonts_destroy(c)` to unmap every loaded `Font`, release native shaping handles, and free all heap memory owned by an explicit `FontCollection*` created via `fonts_create` or `fonts_create_system`. Safe to call with `nullptr`; never pass `fonts_system()`.

```cpp
FontCollection* fonts_system();
```

Returns the process-wide default system `FontCollection*`, lazily constructing it on the first call via `fonts_create_system()`. No font files are opened until a matching or naming query runs. Do not pass this singleton to `fonts_destroy`; use `fonts_create_system()` when an isolated or destroyable collection is required.

Example (`fonts_system.inc`):

```cpp
#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return fonts_system();
}
```

Obtains the shared process-wide system `FontCollection*` via `fonts_system()`. Creating or accessing the singleton performs no disk I/O until a subsequent `fonts_match`, `fonts_fallback`, or `fonts_family_name` call triggers lazy discovery.

```cpp
FontCollection* fonts_create_system();
```

Allocates and returns a new `FontCollection*` configured with the host operating system's default generic family specs and fallback chain. No directories are scanned and no font files are opened until first use. Caller owns the returned collection and must release it with `fonts_destroy`.

Example (`fonts_create_system.inc`):

```cpp
#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return fonts_create_system();
}
```

Creates a fresh, caller-owned system `FontCollection*` via `fonts_create_system()`. Useful for isolated tests or custom `fonts_add` overrides without mutating the process-wide `fonts_system()` singleton; free with `fonts_destroy` when done.

```cpp
FontCollection* fonts_create();
```

Allocates and returns an empty `FontCollection*` with no system font specs and no fallback families. Populate it explicitly with `fonts_add` for deterministic, self-contained tests or bundled-font rendering without touching host system fonts. Caller must free it with `fonts_destroy`.

Example (`fonts_create.inc`):

```cpp
#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

auto example() {
  return fonts_create();
}
```

Creates an empty, caller-owned `FontCollection*` via `fonts_create()` that performs no system font discovery. Register bundled or test fonts with `fonts_add`, and release the collection with `fonts_destroy`.

```cpp
void fonts_destroy(FontCollection* c);
```

Releases all native shaping face handles, unloads every loaded `Font` across all generic and fallback families, and frees `c`. Passing `nullptr` is a safe no-op. Invalidates every `FaceRef::font` pointer and `Str` previously returned by `c`; do not call on the `fonts_system()` singleton.

Example: `type_FontCollection.inc`, above.

```cpp
bool fonts_add(FontCollection* c, Generic family, bool fallback, Str path, const u8* data = nullptr,
               usize size = 0, u32 index = 0);
```

Eagerly loads a single OpenType face into `c` from `data`/`size` (when `data != nullptr`, via `font_init`, borrowing `data` for the collection's lifetime) or from filesystem `path` (when `data == nullptr`, via `font_load`), using collection face `index`. When `fallback` is `false`, appends the face to `c`'s `family` slot and marks that family discovered (preventing lazy system discovery for that generic family); when `fallback` is `true`, appends a new single-face fallback family. Clears match and fallback caches, sets the family name if empty, increments the internal revision, and returns `true`; returns `false` without mutating family lists or caches if loading fails.

Example (`fonts_add.inc`):

```cpp
#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

auto example(FontCollection* c, Str path) {
  return fonts_add(c, Generic::Sans, true, path);
}
```

Registers the font file at `path` into `c` as a fallback family (`fallback = true`) via `fonts_add(c, Generic::Sans, true, path)`, using default `data = nullptr`, `size = 0`, and `index = 0`. Returns `true` if the face mapped and parsed cleanly.

```cpp
FaceRef fonts_match(FontCollection* c, FontStyle style);
```

Resolves `style` against `c`'s requested `Generic` family, triggering lazy discovery on first use and selecting the best face by `italic` match (and normal width preference on Linux) followed by CSS Fonts 4 weight ranking, caching results for multiples of `100` in `100..1000`. Sets `SynthBold` when `style.weight > face.weight + 200` and `SynthOblique` when `style.italic && !face.font.italic`. If the requested family yields no loadable face, walks the fallback chain; returns `{nullptr, 0, 0}` only when no font in `c` can load.

Example: `type_FontStyle.inc`, above.

```cpp
FaceRef fonts_fallback(FontCollection* c, FontStyle style, FaceRef primary, u32 cp);
```

Finds a fallback face in `c` that defines a non-zero glyph for Unicode code point `cp` when `primary` does not, returning `primary` unchanged if no fallback covers `cp`. For `Emoji_Presentation` code points (looked up in the sparse `ucd::kEmojiPresentation` table within outer bounding spans `U+231A..U+2B55` and `U+1F004..U+1FAF8`), prefers the first face with a color glyph over earlier outline-only faces. On macOS and Linux system collections, lazily appends Devanagari and Thai script fallbacks on the first miss in `U+0900..U+097F` or `U+0E01..U+0E5B`; on Linux, also tries other discovered widths in the requested family and performs a one-time color-font scan on an `Emoji_Presentation` miss. Caches resolutions per `cp` on Windows/macOS (up to `255` fallback families) and per `(cp, family, weight, italic)` on Linux.

Example: `type_FaceRef.inc`, above.

```cpp
Str fonts_family_name(FontCollection* c, Generic family);
```

Triggers lazy discovery of generic `family` in `c` and returns its resolved family name as a borrowed `Str` (empty when no usable face was found). Discovery runs at most once per family and `fonts_add` sets the family name only when empty, so a non-empty returned view points into `c`'s internal `String` storage and stays valid until `fonts_destroy(c)` (an empty view from an unpopulated family may later be populated by `fonts_add`).

Example: `type_Generic.inc`, above.

```cpp
struct FontStats {
  u32 faces_known = 0;
  u32 faces_loaded = 0;
  f64 load_ms = 0;
  f64 discover_ms = 0;
  u32 fallback_chars = 0;
  u64 mapped_bytes = 0;
};
```

Diagnostic counters returned by `fonts_stats`: `u32 faces_known = 0` (discovered or added faces across all generic and fallback families), `u32 faces_loaded = 0` (faces successfully loaded so far), `f64 load_ms = 0` (cumulative face load time in milliseconds), `f64 discover_ms = 0` (cumulative discovery time in milliseconds), `u32 fallback_chars = 0` (distinct fallback cache-miss lookups performed), and `u64 mapped_bytes = 0` (sum of `font.size` across all loaded faces).

Example (`type_FontStats.inc`):

```cpp
#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

auto example(const FontStats& value) { return value.faces_known; }
```

Reads `value.faces_known` from a `FontStats` snapshot, returning the count of faces registered across all discovered generic and fallback families (including lazy faces whose files have not yet been opened on disk).

```cpp
FontStats fonts_stats(const FontCollection* c);
```

Collects and returns a `FontStats` snapshot from `c` without triggering any discovery or font loading. Useful for telemetry, memory-footprint accounting (`mapped_bytes`), and verifying that startup remains lazy (`faces_loaded`, `discover_ms`, `load_ms`).

Example (`fonts_stats.inc`):

```cpp
#include "text/fonts.h"

using namespace iw;
using namespace iw::text;

auto example(const FontCollection* c) {
  return fonts_stats(c);
}
```

Calls `fonts_stats(c)` on a `const FontCollection*` to capture current discovery, loading, fallback-lookup, and mapped-byte diagnostics without side effects or lazy disk I/O, making it safe to sample during startup benchmarks or diagnostics panels.
