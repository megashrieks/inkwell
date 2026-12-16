#pragma once
// Images: Img elements (Tag::Img) showing PNG and JPEG images from files or from bytes in memory,
// decoded on worker threads at the size they are displayed at, kept in a texture cache per window.
//
//   img("size-24 rounded-full object-cover", "C:/photos/cat.jpg", "A cat")
//   el(Tag::Img, "aspect-video w-full rounded-lg object-cover")->attr("src", "hero")->attr("alt", "Hero")
//
// Sources: the src attribute is a file path, or a name given to bytes in memory with
// image_register (embedded assets, downloads, the clipboard). An empty src shows nothing.
//
// Loading never blocks the UI thread. The first layout or paint that needs an Img's source starts
// a worker reading the file and parsing its header (size, EXIF orientation); the window gets a
// frame when it is done. Paint then asks for the image at the resolution it is displayed at (its
// object-fit box in device px): JPEG decodes at 1/2, 1/4 or 1/8 directly (DCT scaling), PNG and
// the rest are box-filtered down. Decoded sizes are levels of the natural size (level k: the size
// divided by 2^k, rounded up; the smallest level at least as large as the displayed box), so a
// resize decodes again only when it crosses a level, and an image shown at several sizes is
// decoded once per level. While the right level is decoding, an Img shows another level of the
// same image if one is in the cache, else nothing: its background shows through (bg-muted makes a
// placeholder). An Img whose source fails to load or decode shows nothing.
//
// Layout: an Img's natural size is its image's size in px (EXIF rotations by 90 degrees swap width
// and height) once the header is known, else its width and height attributes (width="640"
// height="480", like HTML's), else 0 x 0. With one dimension given (or aspect-ratio), the other
// follows the natural ratio. By default an image sits inline and shrinks to fit its container.
//
// Paint: object-fit (object-contain, object-cover, object-fill (the default), object-none,
// object-scale-down) sizes the image in the content box and object-position (object-center (the
// default), object-top, object-left-bottom, object-[25%_75%]...) places it; the image is clipped
// to the content box with the element's rounded corners (rounded-full makes a circle).
//
// Cache: per window (Document), keyed by source and level, shared by every Img showing it,
// uploaded to the GPU once (the CPU copy is freed then). Decodes reserve their output bytes before
// dispatch. Visible placements with a nonempty object-fit area share the budget, at reduced
// resolution when necessary; other levels are evicted least recently used first. A lost backend's
// images decode again as they are painted.
// For fixed-size file thumbnails, attach the listing's revision to the Img:
//   img("size-8 object-cover", path)->data("src-version", revision);
// A nonempty revision keys the disk file by (path, revision); layout does not start I/O.
// Only visible placements request pixels. Queued work without a visible consumer is cancelled;
// reservations are released before admitting replacement decodes. A codec already running may
// finish; after paint records the current placements at the current device scale, the cache
// uploads only their budget-selected levels. A newly uploaded thumbnail repaints its views.
// Cold versioned levels are also evicted above 512 levels, independently of pixel size.
// On Windows, versioned files use listing path semantics and reject redirected or recall-marked
// leaves. Ordinary (unversioned) file and registered sources keep their usual loading behavior.
//
// Show fallback content until an image is ready, optionally after a delay (use_timeout):
//
//   ImageStatus st = use_image_status(p.src);
//   return st == ImageStatus::Loaded ? img("aspect-square size-full", p.src, p.alt)
//                                    : div("bg-muted flex size-full items-center justify-center", p.initials);
//
// Threads: everything here runs on the UI thread except the decoding, which runs on a pool of
// worker threads shared by all windows (started on first use, at most 4).
#include "codec/image.h"
#include "gpu/gpu.h"
#include "ui/paint.h"
#include "ui/tree.h"

namespace iw::ui {

enum class ImageStatus : u8 {
  Idle,     // empty src
  Loading,  // reading the file, parsing the header, or decoding the first time
  Loaded,   // at least one level decoded successfully
  Error,    // a missing or unreadable file, an unsupported format, corrupt data, too large
};
Str image_status_name(ImageStatus s);

// Serves src from bytes in memory instead of the file system (any string works as a name:
// "assets/avatar.png", "clipboard:1"). The registry owns an immutable copy. Replacing a name
// invalidates its old generation without waiting for its workers and supplies new bytes for
// loads that start afterwards. Process-wide (every window), UI thread only.
void image_register(Str src, Slice<const u8> bytes);
// Remaining consumers fall back to the file of the same name. Without consumers, no read starts.
void image_unregister(Str src);

// An Img element node: classes, the source and the alternative text (the accessible name; empty
// for decorative images).
Node* img(Str classes, Str src, Str alt = {});

// Hook: the status of src in this window. The component renders again when it changes. Loads src
// if nothing has: its header, then a preview decode (the image or the level of it whose longer
// side is closest above 128 px), so Loaded means the data decodes and an Img showing src paints
// at once (without a frame of nothing). An empty src is Idle.
ImageStatus use_image_status(Str src, Site site = Site());

// Where object-fit and object-position put an image of natural size `natural` (px) in the
// content box: the rect the whole image covers (it may extend past the box, which clips it).
// pos_x and pos_y: object-position (percentages of the free space, like background-position).
Rect object_fit_rect(Rect content, V2 natural, ObjectFit fit, Length pos_x, Length pos_y);

// The level to decode a w x h image (oriented px) at to show it as large as `shown` (device px):
// the largest k with ceil(w / 2^k) >= shown.x and ceil(h / 2^k) >= shown.y. 0 when shown is at
// least the natural size.
u32 image_level_for(i32 w, i32 h, V2 shown);

struct ImageOptions {
  u64 budget = (u64)256 << 20;  // decoded bytes kept per window (RGBA8: 4 per pixel)
  // Tests: completions apply only in images_wait (and the frames it runs), so a test sees the
  // loading state until it waits. The testing Screen sets it.
  bool manual = false;
};

struct ImageStats {
  u32 sources = 0;       // distinct sources known (files and registered names)
  u32 entries = 0;       // decoded images (source and level) in the cache
  u32 resident = 0;      // ... uploaded to the backend (or decoded, without a backend)
  u64 bytes = 0;         // resident, ready and reserved output bytes (queued/running/completed decodes)
  u64 peak_bytes = 0;
  u32 probes = 0;        // header loads started
  u32 decodes = 0;       // decodes started
  u32 uploads = 0;       // textures created
  u32 hits = 0;          // paints that found their level in the cache
  u32 misses = 0;        // paints that had to ask for it
  u32 evictions = 0;     // decoded images released over budget
  u32 cancelled = 0;     // versioned file jobs removed before a worker picked them up
  u32 errors = 0;        // failed loads and decodes
  u32 in_flight = 0;     // jobs queued or running on the workers
  f64 decode_ms = 0;     // worker time spent decoding (sum over jobs)
};
ImageStats image_stats(const Document* doc);
// The bytes the decoded images of src take in this window's cache (0: none), for memory reports.
u64 image_bytes(const Document* doc, Str src);

// ---------------------------------------------------------------------------------------------
// For the runtime (ui/runtime.h wires these) and the testing toolkit.

// Options of the document's image cache (created on first use with these).
void images_configure(Document* doc, const ImageOptions& o);
// Called from a worker thread when results are ready for some window (thread safe; set once by the
// host: AppWindow posts a task to the UI thread that calls images_wake). Null: nobody is told
// (tests poll with images_wait).
void images_set_waker(void (*wake)());
// On the UI thread after the waker ran: each window with results calls its request_frame.
void images_wake();
// Frame start: applies finished loads and decodes (marks Img elements for layout and paint,
// updates use_image_status hooks). True when something changed.
bool images_poll(Document* doc);
// Before paint: uploads ordinary decoded images (null backend: headless, they count as resident).
void images_upload(Document* doc, gpu::Backend* backend);
// After rendering: plan current placements, commit ready thumbnails and trim the cache.
void images_end_frame(Document* doc, gpu::Backend* backend);
// The backend could not create texture t after all (gpu::Backend::texture_failed): the image
// level it held fails as a failed upload does (its bytes no longer count, the source reports the
// error). False: no level holds t.
bool images_texture_failed(Document* doc, gpu::Texture t);
// Results wait for images_poll (the runtime is pending).
bool images_pending(const Document* doc);
// Jobs of this document are queued or running.
bool images_busy(const Document* doc);
// Blocks until the document's jobs are done, then applies their results (images_poll).
void images_wait(Document* doc);

// Natural size of an Img element (LayoutContext::natural_size); starts loading its source.
V2 images_natural_size(Document* doc, Element* el);
// Draws an Img element (PaintContext::draw_image).
void images_draw(Document* doc, const ContentPaint& cp);
// The element is destroyed (Document::on_destroy).
void images_release(Document* doc, Element* el);
// The backend lost its textures: every decoded image is dropped (decoded again when painted).
void images_backend_changed(Document* doc, bool release = false);
// Frees the document's image state; waits for its running jobs.
void images_shutdown(Document* doc, gpu::Backend* backend = nullptr);

}  // namespace iw::ui
