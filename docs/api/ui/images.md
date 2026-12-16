# `ui/images.h`

Asynchronous PNG and JPEG image loading, in-memory asset registration, status hooks, and per-window texture cache configuration in `namespace iw::ui`. Public signatures share `u8`, `u32`, `u64`, and `f64` (`base/core.h`); `Slice` (`base/array.h`); `Str` (`base/str.h`); `Document` (`ui/dom.h`); and `Node` and `Site` (`ui/tree.h`).

Image decoding runs on a shared pool of up to `4` worker threads so file I/O and decompression never block the UI thread; all functions in this header are called from the UI thread. Decoded mip levels (`ceil(w / 2^k) x ceil(h / 2^k)`, capped at `8192` px per side) are cached per `Document` under an LRU byte budget (`ImageOptions::budget`).

```cpp
enum class ImageStatus : u8 {
  Idle, Loading, Loaded, Error
};
```

Scoped `u8` enum reporting an image source's lifecycle in a `Document`: `ImageStatus::Idle` (empty `src`), `ImageStatus::Loading` (reading file, probing header, or running the initial decode), `ImageStatus::Loaded` (at least one mip level decoded successfully), and `ImageStatus::Error` (unreadable or missing file, unsupported or corrupt format, or failed texture upload).

```cpp
Str image_status_name(ImageStatus s);
```

Returns a static lowercase `Str` label for `s`: `"idle"`, `"loading"`, `"loaded"`, or `"error"` (and `"?"` for out-of-range enum values). The returned string view points to static storage, so it requires no allocation or lifetime management when formatting diagnostics, accessibility attributes, or logs.

Example (`type_ImageStatus.inc`):

```cpp
#include "ui/images.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return image_status_name(ImageStatus::Idle);
}
```

Converts `ImageStatus::Idle` to its static string name `"idle"` via `image_status_name(ImageStatus::Idle)`. Pair `image_status_name` with `use_image_status` when rendering diagnostic status badges, debug overlays, or readable test failure messages without switching manually over each enum value.

```cpp
void image_register(Str src, Slice<const u8> bytes);
```

Registers an immutable copy of `bytes` under process-wide name `src` (UI thread only) so `Img` elements and `use_image_status` serve `src` from memory instead of disk. Re-registering an existing `src` replaces its blob immediately without waiting for old worker jobs, increments the source generation across every live `Document`, drops previously decoded levels, and restarts loading from the new bytes.

Example (`image_register.inc`):

```cpp
#include "ui/images.h"

using namespace iw;
using namespace iw::ui;

auto example(Slice<const u8> bytes) {
  return image_register("Notes", bytes);
}
```

Copies `Slice<const u8> bytes` into the process-wide image registry under the key `"Notes"` via `image_register("Notes", bytes)`, allowing any `img(..., "Notes")` element in any window to decode from memory without touching the filesystem.

```cpp
void image_unregister(Str src);
```

Removes `src` from the process-wide memory registry (UI thread only; no-op if unregistered). Across every live `Document` holding a registered source named `src`, increments its generation, releases cached levels and memory bytes, and either orphans the source (if no views or watchers remain, starting no disk I/O) or falls back to probing the filesystem path `src` and repainting active views.

Example (`image_unregister.inc`):

```cpp
#include "ui/images.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return image_unregister("Notes");
}
```

Removes the `"Notes"` entry from the process-wide memory registry via `image_unregister("Notes")`. Remaining views bound to `"Notes"` fall back to disk lookup while idle sources release without issuing file reads.

```cpp
Node* img(Str classes, Str src, Str alt = {});
```

Constructs and returns a `Tag::Img` element node via `el(Tag::Img, classes)->attr("src", src)->attr("alt", alt)`. Pass a file path or registered memory name in `src`, utility classes such as `object-cover` or `rounded-full` in `classes`, and the accessible description in `alt` (or empty `Str{}` for decorative images).

Example (`img.inc`):

```cpp
#include "ui/images.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return img("gap-2", "Notes");
}
```

Builds a `Tag::Img` node via `img("gap-2", "Notes")` with default empty `alt` text. Supply a descriptive fourth `alt` argument whenever the image conveys information to assistive technologies, or keep it empty for purely decorative graphics.

```cpp
ImageStatus use_image_status(Str src, Site site = Site());
```

Component hook (keyed at `site`, `Site` from `ui/tree.h`) returning the current `ImageStatus` of `src` in `document()`. Returns `ImageStatus::Idle` when `doc` is null or `src` is empty; otherwise starts header probing synchronously during render, attaches a watcher in `use_effect` that ensures a preview decode (`level 0`, or the smallest mip level with longer side `>= 128 px`, capped at `8192 px`), and re-renders the component whenever status transitions so fallback content can swap seamlessly once `ImageStatus::Loaded` arrives.

Example (`use_image_status.inc`):

```cpp
#include "ui/images.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return use_image_status("Notes");
}
```

Subscribes the calling component to `"Notes"` via `use_image_status("Notes")`, returning `ImageStatus` (`Loading`, `Loaded`, or `Error`) so the component can render a placeholder or fallback initials until pixels are ready.

```cpp
struct ImageOptions {
  u64 budget = (u64)256 << 20;
  bool manual = false;
};
```

Per-document image cache settings passed to `images_configure`: `u64 budget = (u64)256 << 20` (`256 MiB` limit for RGBA8 decoded pixels at `4` bytes per pixel per window) and `bool manual = false` (when `true`, worker completions apply only when `images_wait` is called (`images_poll` and `images_pending` return `false` and `images_wake` does not request frames), enabling deterministic loading-state tests).

Example (`type_ImageOptions.inc`):

```cpp
#include "ui/images.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, const ImageOptions& o) {
  return images_configure(doc, o);
}
```

Applies a `const ImageOptions& o` configuration to `Document* doc` via `images_configure(doc, o)`, updating the window's decoded-pixel cache budget and manual-completion mode and marking the root dirty so eviction or manual polling takes effect on the next paint pass.

```cpp
struct ImageStats {
  u32 sources = 0;
  u32 entries = 0;
  u32 resident = 0;
  u64 bytes = 0;
  u64 peak_bytes = 0;
  u32 probes = 0;
  u32 decodes = 0;
  u32 uploads = 0;
  u32 hits = 0;
  u32 misses = 0;
  u32 evictions = 0;
  u32 cancelled = 0;
  u32 errors = 0;
  u32 in_flight = 0;
  f64 decode_ms = 0;
};
```

Per-document telemetry snapshot returned by `image_stats`: live counts `sources` (known sources), `entries` (cached decoded levels on the LRU list), `resident` (levels uploaded to the backend or decoded headlessly), `bytes` (ready, resident, plus reserved in-flight decode bytes), `peak_bytes`, and mutex-protected `in_flight` worker jobs; plus cumulative counters `probes`, `decodes`, `uploads`, `hits`, `misses`, `evictions`, `cancelled` (cancelled versioned file jobs), `errors`, and total worker `decode_ms`.

Example (`type_ImageStats.inc`):

```cpp
#include "ui/images.h"

using namespace iw;
using namespace iw::ui;

auto example(const ImageStats& value) { return value.sources; }
```

Reads `value.sources` from a `const ImageStats& value` snapshot to inspect how many distinct image sources (file paths and registered memory names) are currently tracked in a document's per-window cache alongside hit, miss, and eviction totals.

```cpp
ImageStats image_stats(const Document* doc);
```

Returns an `ImageStats` snapshot for non-null `doc` (or all zeroes if `doc->image_state` has not been created yet). Combines cumulative cache counters with live LRU entry/resident counts, ready/resident pixel bytes plus reserved in-flight decode bytes, and (under the worker-pool mutex when `sources > 0`) the active `in_flight` job count.

Example (`image_stats.inc`):

```cpp
#include "ui/images.h"

using namespace iw;
using namespace iw::ui;

auto example(const Document* doc) {
  return image_stats(doc);
}
```

Snapshots the document's image cache metrics via `image_stats(doc)` to monitor hit/miss ratios, LRU evictions, resident byte usage against `ImageOptions::budget`, decode errors, and cumulative worker decode time in milliseconds.

```cpp
u64 image_bytes(const Document* doc, Str src);
```

Returns the decoded pixel bytes currently cached for `src` in non-null `doc` (`0` if `doc->image_state` is null or `src` has no cached levels). When versioned file thumbnails (`data-src-version`) are present, sums matching LRU entries across all cached revisions of `src`.

Example (`image_bytes.inc`):

```cpp
#include "ui/images.h"

using namespace iw;
using namespace iw::ui;

auto example(const Document* doc) {
  return image_bytes(doc, "Notes");
}
```

Queries `image_bytes(doc, "Notes")` to report how many bytes of decoded RGBA8 texture memory (at `4` bytes per pixel across all cached mip levels and versions) the `"Notes"` image currently occupies in `doc`'s per-window cache.

```cpp
void images_configure(Document* doc, const ImageOptions& o);
```

Applies `o` to non-null `doc`'s image cache (creating `doc->image_state` on first use), schedules next-frame cache re-planning and budget enforcement, and marks `doc->root` `DirtyPaint` so the updated budget or `manual` mode takes effect on the next frame.

Example: `type_ImageOptions.inc`, above.
