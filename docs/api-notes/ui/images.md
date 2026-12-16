Asynchronous PNG and JPEG image loading, in-memory asset registration, status hooks, and per-window texture cache configuration in `namespace iw::ui`. Public signatures share `u8`, `u32`, `u64`, and `f64` (`base/core.h`); `Slice` (`base/array.h`); `Str` (`base/str.h`); `Document` (`ui/dom.h`); and `Node` and `Site` (`ui/tree.h`).

Image decoding runs on a shared pool of up to `4` worker threads so file I/O and decompression never block the UI thread; all functions in this header are called from the UI thread. Decoded mip levels (`ceil(w / 2^k) x ceil(h / 2^k)`, capped at `8192` px per side) are cached per `Document` under an LRU byte budget (`ImageOptions::budget`).

## ImageStatus

Scoped `u8` enum reporting an image source's lifecycle in a `Document`: `ImageStatus::Idle` (empty `src`), `ImageStatus::Loading` (reading file, probing header, or running the initial decode), `ImageStatus::Loaded` (at least one mip level decoded successfully), and `ImageStatus::Error` (unreadable or missing file, unsupported or corrupt format, or failed texture upload).

## image_status_name

Returns a static lowercase `Str` label for `s`: `"idle"`, `"loading"`, `"loaded"`, or `"error"` (and `"?"` for out-of-range enum values). The returned string view points to static storage, so it requires no allocation or lifetime management when formatting diagnostics, accessibility attributes, or logs.

## type_ImageStatus.inc

Converts `ImageStatus::Idle` to its static string name `"idle"` via `image_status_name(ImageStatus::Idle)`. Pair `image_status_name` with `use_image_status` when rendering diagnostic status badges, debug overlays, or readable test failure messages without switching manually over each enum value.

## image_register

Registers an immutable copy of `bytes` under process-wide name `src` (UI thread only) so `Img` elements and `use_image_status` serve `src` from memory instead of disk. Re-registering an existing `src` replaces its blob immediately without waiting for old worker jobs, increments the source generation across every live `Document`, drops previously decoded levels, and restarts loading from the new bytes.

## image_register.inc

Copies `Slice<const u8> bytes` into the process-wide image registry under the key `"Notes"` via `image_register("Notes", bytes)`, allowing any `img(..., "Notes")` element in any window to decode from memory without touching the filesystem.

## image_unregister

Removes `src` from the process-wide memory registry (UI thread only; no-op if unregistered). Across every live `Document` holding a registered source named `src`, increments its generation, releases cached levels and memory bytes, and either orphans the source (if no views or watchers remain, starting no disk I/O) or falls back to probing the filesystem path `src` and repainting active views.

## image_unregister.inc

Removes the `"Notes"` entry from the process-wide memory registry via `image_unregister("Notes")`. Remaining views bound to `"Notes"` fall back to disk lookup while idle sources release without issuing file reads.

## img

Constructs and returns a `Tag::Img` element node via `el(Tag::Img, classes)->attr("src", src)->attr("alt", alt)`. Pass a file path or registered memory name in `src`, utility classes such as `object-cover` or `rounded-full` in `classes`, and the accessible description in `alt` (or empty `Str{}` for decorative images).

## img.inc

Builds a `Tag::Img` node via `img("gap-2", "Notes")` with default empty `alt` text. Supply a descriptive fourth `alt` argument whenever the image conveys information to assistive technologies, or keep it empty for purely decorative graphics.

## use_image_status

Component hook (keyed at `site`, `Site` from `ui/tree.h`) returning the current `ImageStatus` of `src` in `document()`. Returns `ImageStatus::Idle` when `doc` is null or `src` is empty; otherwise starts header probing synchronously during render, attaches a watcher in `use_effect` that ensures a preview decode (`level 0`, or the smallest mip level with longer side `>= 128 px`, capped at `8192 px`), and re-renders the component whenever status transitions so fallback content can swap seamlessly once `ImageStatus::Loaded` arrives.

## use_image_status.inc

Subscribes the calling component to `"Notes"` via `use_image_status("Notes")`, returning `ImageStatus` (`Loading`, `Loaded`, or `Error`) so the component can render a placeholder or fallback initials until pixels are ready.

## ImageOptions

Per-document image cache settings passed to `images_configure`: `u64 budget = (u64)256 << 20` (`256 MiB` limit for RGBA8 decoded pixels at `4` bytes per pixel per window) and `bool manual = false` (when `true`, worker completions apply only when `images_wait` is called (`images_poll` and `images_pending` return `false` and `images_wake` does not request frames), enabling deterministic loading-state tests).

## type_ImageOptions.inc

Applies a `const ImageOptions& o` configuration to `Document* doc` via `images_configure(doc, o)`, updating the window's decoded-pixel cache budget and manual-completion mode and marking the root dirty so eviction or manual polling takes effect on the next paint pass.

## ImageStats

Per-document telemetry snapshot returned by `image_stats`: live counts `sources` (known sources), `entries` (cached decoded levels on the LRU list), `resident` (levels uploaded to the backend or decoded headlessly), `bytes` (ready, resident, plus reserved in-flight decode bytes), `peak_bytes`, and mutex-protected `in_flight` worker jobs; plus cumulative counters `probes`, `decodes`, `uploads`, `hits`, `misses`, `evictions`, `cancelled` (cancelled versioned file jobs), `errors`, and total worker `decode_ms`.

## type_ImageStats.inc

Reads `value.sources` from a `const ImageStats& value` snapshot to inspect how many distinct image sources (file paths and registered memory names) are currently tracked in a document's per-window cache alongside hit, miss, and eviction totals.

## image_stats

Returns an `ImageStats` snapshot for non-null `doc` (or all zeroes if `doc->image_state` has not been created yet). Combines cumulative cache counters with live LRU entry/resident counts, ready/resident pixel bytes plus reserved in-flight decode bytes, and (under the worker-pool mutex when `sources > 0`) the active `in_flight` job count.

## image_stats.inc

Snapshots the document's image cache metrics via `image_stats(doc)` to monitor hit/miss ratios, LRU evictions, resident byte usage against `ImageOptions::budget`, decode errors, and cumulative worker decode time in milliseconds.

## image_bytes

Returns the decoded pixel bytes currently cached for `src` in non-null `doc` (`0` if `doc->image_state` is null or `src` has no cached levels). When versioned file thumbnails (`data-src-version`) are present, sums matching LRU entries across all cached revisions of `src`.

## image_bytes.inc

Queries `image_bytes(doc, "Notes")` to report how many bytes of decoded RGBA8 texture memory (at `4` bytes per pixel across all cached mip levels and versions) the `"Notes"` image currently occupies in `doc`'s per-window cache.

## images_configure

Applies `o` to non-null `doc`'s image cache (creating `doc->image_state` on first use), schedules next-frame cache re-planning and budget enforcement, and marks `doc->root` `DirtyPaint` so the updated budget or `manual` mode takes effect on the next frame.
