// Images (ui/images.h): registered memory sources, the decoder thread pool, the per-document cache
// of sources and decoded levels, and Img elements.
//
// Ownership: everything is the UI thread's except jobs while they are queued or running. A job
// owns its inputs (a path, or bytes kept alive by its source: a registered blob, or the file the
// header job read) and its results; the worker hands it back on its document's done list (under the
// pool mutex) and the UI thread applies it in images_poll or images_wait.
#include "ui/images.h"
#include "ui/charts/surface_internal.h"
#include "base/file_read_internal.h"

namespace iw::ui {

namespace images_detail {
struct ImgSource;
struct ImgLevel;
struct ImgJob;
}  // namespace images_detail

// An Img element's binding to its source (Element::image).
struct ImageView {
  i32 wanted = -1;
  i32 assigned = -1;
  Element* el = nullptr;
  images_detail::ImgSource* source = nullptr;
  ImageView* prev = nullptr;  // the source's views
  ImageView* next = nullptr;
};

struct ImageState {
  charts::detail::ChartSurface* charts = nullptr;
  Document* doc = nullptr;
  ImageOptions options;
  HashMap<u64, images_detail::ImgSource*> sources;
  Array<images_detail::ImgSource*> active;  // bound views or status watchers, not cold cache entries
  ImageView* free_views = nullptr;  // image/document card recycling, bounded like cold file levels
  u32 free_view_count = 0;
  // ImgLevel levels with pixels (Ready, Resident), most recently painted first.
  images_detail::ImgLevel* lru_head = nullptr;
  images_detail::ImgLevel* lru_tail = nullptr;
  Array<images_detail::ImgLevel*> ready;     // decoded, waiting for the frame to commit them
  Array<images_detail::ImgSource*> orphans;  // sources that lost their last user (freed when still unused)
  Array<gpu::Texture> dead;                 // textures to destroy at the next upload
  u64 bytes = 0;       // ready and resident pixels
  u64 reserved = 0;    // submitted decodes, including completed results not yet applied
  bool plan = false;   // painted views asked for a missing level
  bool budget_changed = false;
  u64 file_bytes = 0;  // encoded files kept for decodes to come
  u32 version_jobs = 0;  // queued or not yet applied; zero on the warm path
  u32 version_levels = 0;
  ImageStats stats;
  gpu::Backend* backend = nullptr;  // the textures' backend (the last images_upload's)
  ImageState* live_prev = nullptr;
  ImageState* live_next = nullptr;
  // Under the pool mutex.
  images_detail::ImgJob* done_head = nullptr;
  images_detail::ImgJob* done_tail = nullptr;
  u32 in_flight = 0;
};

Str image_status_name(ImageStatus s) {
  switch (s) {
    case ImageStatus::Idle: return "idle";
    case ImageStatus::Loading: return "loading";
    case ImageStatus::Loaded: return "loaded";
    case ImageStatus::Error: return "error";
  }
  return "?";
}

namespace images_detail {

constexpr i32 kImgPreviewSide = 128;       // the hook's preview: the smallest level at least this long
constexpr i32 kImgMaxTextureSide = 8192;   // levels are raised until both sides fit (every backend's limit)
constexpr u64 kImgFileBudget = 32 << 20;   // encoded files kept between a header and its decodes
constexpr u32 kImgMaxWorkers = 4;
constexpr u32 kImgFileLevels = 512;  // bound cold thumbnail metadata even for 1 x 1 files

// ---------------------------------------------------------------------------------------------
// ImgRegistered sources (process-wide, UI thread)

// Reference counts are UI-thread only. Jobs borrow immutable data until their completion is applied.
struct ImgBlob {
  Array<u8> data;
  u32 refs = 1;
};
ImgBlob* img_retain(ImgBlob* b) {
  if (b) b->refs++;
  return b;
}
void img_drop(ImgBlob*& b) {
  if (b && !--b->refs) heap_delete(b);
  b = nullptr;
}

struct ImgRegistered {
  String name;
  ImgBlob* blob = nullptr;
};

Array<ImgRegistered>& img_registry() {
  static Array<ImgRegistered> r;
  return r;
}

const ImgRegistered* img_find_registered(Str name) {
  for (const ImgRegistered& r : img_registry())
    if (r.name.str() == name) return &r;
  return nullptr;
}

// ---------------------------------------------------------------------------------------------
// Sources and decoded levels (UI thread)

enum class ImgLevelState : u8 { Queued, Ready, Resident, Failed };

struct ImgLevel {
  ImgSource* source = nullptr;
  ImgLevel* next = nullptr;  // the source's levels
  ImgLevel* lru_prev = nullptr;
  ImgLevel* lru_next = nullptr;
  u32 level = 0;
  ImgLevelState state = ImgLevelState::Queued;
  i32 w = 0, h = 0;
  codec::Image pixels;  // Ready: until uploaded
  gpu::Texture texture = 0;
  u64 bytes = 0;
  u64 last_used = 0;  // Document::frame it was last painted (or decoded)
  bool in_lru = false;
};

struct ImgSource {
  String src;
  String version;
  u64 key = 0;
  ImgBlob* memory = nullptr;
  u64 generation = 1, fingerprint = 0;
  u32 demand = 0, selected = 0;
  u32 active_index = UINT32_MAX;
  bool registered = false;
  ImgBlob* file = nullptr;  // shared with jobs for this generation
  ImageStatus status = ImageStatus::Loading;
  bool probed = false;
  bool probing = false;
  bool loaded = false;     // a decode succeeded (use_image_status's Loaded)
  bool orphan_listed = false;
  codec::ImageInfo info;
  ImgLevel* levels = nullptr;
  ImageView* views = nullptr;
  Array<StateHandle<u32>> watchers;  // use_image_status hooks
  u32 jobs = 0;
  u64 last_used = 0;  // Document::frame
};

// ---------------------------------------------------------------------------------------------
// Jobs and the worker pool

struct ImgJob {
  ImgJob* next = nullptr;
  ImageState* owner = nullptr;
  ImgSource* source = nullptr;
  ImgLevel* target = nullptr;  // decodes
  u64 generation = 0, fingerprint = 0, reserved = 0;
  bool changed = false;
  ImgBlob* input = nullptr;
  ~ImgJob() { img_drop(input); }
  String path;                // a file to read (empty: bytes)
  i32 level = -1;             // -1: the header only
  bool keep_file = false;     // header jobs of files: hand the file's bytes back
  bool listed_local = false;
  // Results.
  bool read_failed = false;
  codec::ImageError error = codec::ImageError::None;
  codec::ImageInfo info;
  codec::Image pixels;
  Array<u8> file;
  u64 ns = 0;
};

struct ImgPool {
  Mutex mu;
  CondVar work;  // a job was queued
  CondVar done;  // a job finished
  ImgJob* head = nullptr;
  ImgJob* tail = nullptr;
  Thread* workers[kImgMaxWorkers] = {};
  u32 threads = 0, idle = 0;
  bool stopping = false;
  void (*waker)() = nullptr;
  bool wake_posted = false;

  bool runnable() const {
#if defined(IW_TEST_HOLD_IMAGE_QUEUE)
    if (IW_TEST_HOLD_IMAGE_QUEUE) return false;
#endif
    return head != nullptr;
  }
};

ImgPool* g_img_pool = nullptr;
void (*g_img_waker)() = nullptr;

ImgPool& img_pool() {
  if (!g_img_pool) {
    g_img_pool = heap_new<ImgPool>();
    g_img_pool->waker = g_img_waker;
  }
  return *g_img_pool;
}

ImageState* g_img_live = nullptr;  // every document's image state (UI thread)

void img_run_job(ImgJob* j) {
  u64 t0 = time_ns();
  Slice<const u8> data = j->input ? j->input->data.slice() : Slice<const u8>{};
  Array<u8> file;
  if (j->path.len()) {
    bool read = j->listed_local ? file_read_detail::read_listed_local(j->path.str(), &file) : file_read(j->path.str(), &file);
    if (!read) {
      j->read_failed = true;
      j->ns = time_ns() - t0;
      return;
    }
    data = file.slice();
    u64 fingerprint = hash_bytes(data.data, data.len);
    j->changed = j->level >= 0 && j->fingerprint != fingerprint;
    j->fingerprint = fingerprint;
  }
  if (j->level < 0 || j->changed) {
    j->error = codec::image_probe(data, &j->info);
    if (j->error == codec::ImageError::None && (j->keep_file || j->changed)) j->file = move(file);
  } else {
    j->error = codec::image_decode(data, (u32)j->level, &j->pixels, {}, &j->info);
  }
  j->ns = time_ns() - t0;
}

void img_worker_main() {
  ImgPool& p = img_pool();
  for (;;) {
    ImgJob* j;
    {
      MutexLock l(p.mu);
      p.idle++;
      while (!p.runnable() && !p.stopping) cond_wait(&p.work, &p.mu);
      if (p.stopping) return;
      p.idle--;
      j = p.head;
      p.head = j->next;
      if (!p.head) p.tail = nullptr;
    }
    img_run_job(j);
    Fn<void()> wake;
    {
      MutexLock l(p.mu);
      ImageState* st = j->owner;
      j->next = nullptr;
      (st->done_tail ? st->done_tail->next : st->done_head) = j;
      st->done_tail = j;
      st->in_flight--;
      if (p.waker && !p.wake_posted) {
        p.wake_posted = true;
        wake = p.waker;
      }
      cond_wake_all(&p.done);
    }
    if (wake) wake();
  }
}

u32 img_max_workers() { return clamp<u32>(cpu_count() > 1 ? cpu_count() - 1 : 1, 1, kImgMaxWorkers); }

void img_submit(ImageState* st, ImgJob* j) {
  ImgPool& p = img_pool();
  bool spawn = false;
  {
    MutexLock l(p.mu);
    j->next = nullptr;
    (p.tail ? p.tail->next : p.head) = j;
    p.tail = j;
    st->in_flight++;
    if (p.idle == 0 && p.threads < img_max_workers()) {
      p.threads++;
      spawn = true;
    }
    cond_wake_one(&p.work);
  }
  j->source->jobs++;
  if (j->source->version.len()) st->version_jobs++;
  if (spawn) p.workers[p.threads - 1] = thread_start([] { img_worker_main(); }, "iw image decoder");
}

// ---------------------------------------------------------------------------------------------
// Cache bookkeeping

ImageState* img_state(Document* doc) {
  if (!doc->image_state) {
    ImageState* st = heap_new<ImageState>();
    st->doc = doc;
    st->options.manual = doc->manual_images;
    st->live_next = g_img_live;
    if (g_img_live) g_img_live->live_prev = st;
    g_img_live = st;
    doc->image_state = st;
  }
  return doc->image_state;
}

IW_INLINE i32 img_shrink(i32 v, u32 level) { return (i32)(((i64)v + ((i64)1 << level) - 1) >> level); }

void img_lru_unlink(ImageState* st, ImgLevel* d) {
  if (!d->in_lru) return;
  (d->lru_prev ? d->lru_prev->lru_next : st->lru_head) = d->lru_next;
  (d->lru_next ? d->lru_next->lru_prev : st->lru_tail) = d->lru_prev;
  d->lru_prev = d->lru_next = nullptr;
  d->in_lru = false;
}

void img_lru_front(ImageState* st, ImgLevel* d) {
  if (d->in_lru && st->lru_head == d) return;
  img_lru_unlink(st, d);
  d->lru_next = st->lru_head;
  if (st->lru_head) st->lru_head->lru_prev = d;
  st->lru_head = d;
  if (!st->lru_tail) st->lru_tail = d;
  d->in_lru = true;
}

void img_views_dirty(ImgSource* s, u16 bits) {
  for (ImageView* v = s->views; v; v = v->next) mark_dirty(v->el, bits);
}

void img_sync_active(ImageState* st, ImgSource* s) {
  if (s->views || s->watchers.len) {
    if (s->active_index == UINT32_MAX) {
      s->active_index = st->active.len;
      st->active.push(s);
    }
  } else if (s->active_index != UINT32_MAX) {
    u32 i = s->active_index;
    st->active.last()->active_index = i;
    st->active.remove_swap(i);
    s->active_index = UINT32_MAX;
    s->selected = 0;
  }
}

bool img_pinned(const ImgLevel* d) { return (d->source->selected & (1u << d->level)) != 0; }

// Renders the hooks watching s again.
void img_notify(ImageState* st, ImgSource* s) {
  for (u32 i = 0; i < s->watchers.len;) {
    StateHandle<u32> h = s->watchers[i];
    if (!h.alive()) {
      s->watchers.remove_swap(i);
      continue;
    }
    h.update([](u32& v) { v++; });
    i++;
  }
  img_sync_active(st, s);
}

bool img_unused(const ImgSource* s) {
  if (s->jobs || s->views || s->watchers.len) return false;
  for (ImgLevel* d = s->levels; d; d = d->next)
    if (d->state != ImgLevelState::Failed) return false;
  return true;
}

void img_maybe_orphan(ImageState* st, ImgSource* s) {
  if (s->orphan_listed || !img_unused(s)) return;
  s->orphan_listed = true;
  st->orphans.push(s);
}

void img_release_file(ImageState* st, ImgSource* s) {
  if (s->file) st->file_bytes -= s->file->data.len;
  img_drop(s->file);
}

// Drops a decoded level (its texture is destroyed at the next upload).
void img_drop_level(ImageState* st, ImgLevel* d, bool destroy_texture) {
  ImgSource* s = d->source;
  for (ImgLevel** p = &s->levels; *p; p = &(*p)->next)
    if (*p == d) {
      *p = d->next;
      break;
    }
  img_lru_unlink(st, d);
  if (d->state == ImgLevelState::Ready || d->state == ImgLevelState::Resident) {
    st->bytes -= d->bytes;
    if (s->version.len()) st->version_levels--;
  }
  if (d->state == ImgLevelState::Ready)
    for (u32 i = 0; i < st->ready.len; i++)
      if (st->ready[i] == d) {
        st->ready.remove_swap(i);
        break;
      }
  if (d->texture && destroy_texture) st->dead.push(d->texture);
  heap_delete(d);
  img_maybe_orphan(st, s);
}

ImgJob* img_new_job(ImageState* st, ImgSource* s, i32 level) {
  ImgJob* j = heap_new<ImgJob>();
  j->owner = st;
  j->source = s;
  j->level = level;
  j->generation = s->generation;
  j->fingerprint = s->fingerprint;
  j->listed_local = s->version.len() != 0;
  if (s->registered || s->file) j->input = img_retain(s->registered ? s->memory : s->file);
  else j->path.append(s->src.str());
  return j;
}

void img_fail_source(ImageState* st, ImgSource* s, const char* why) {
  if (s->status == ImageStatus::Error) return;
  s->status = ImageStatus::Error;
  st->stats.errors++;
  log_info("image: %s: %s", s->src.c_str(), why);
  img_views_dirty(s, DirtyLayout | DirtyPaint);
  img_notify(st, s);
}

// Even memory sources can have long marker chains: probe them on workers too.
void img_start_probe(ImageState* st, ImgSource* s) {
  st->stats.probes++;
  s->probing = true;
  ImgJob* j = img_new_job(st, s, -1);
  j->keep_file = !s->registered;
  img_submit(st, j);
}

// A deferred file probe starts on real demand, including a status hook attaching after layout.
void img_ensure_probe(ImageState* st, ImgSource* s) {
  if (!s->probing && !s->probed && s->status == ImageStatus::Loading) img_start_probe(st, s);
}

ImgSource* img_find_source(ImageState* st, Str src, bool create, Str version = {}) {
  u64 key = hash_bytes(src.ptr, src.len(), 0x696D67);
  if (version.len()) key = hash_bytes(version.ptr, version.len(), key);
  for (;; key++) {
    ImgSource** s = st->sources.find(key);
    if (!s) break;
    if ((*s)->src.str() != src || (*s)->version.str() != version) continue;
    // New demand can arrive before an unregistered, unused source is collected.
    if (create) img_ensure_probe(st, *s);
    return *s;
  }
  if (!create) return nullptr;
  ImgSource* s = heap_new<ImgSource>();
  s->src.append(src);
  if (version.len()) s->version.append(version);
  s->key = key;
  s->last_used = st->doc->frame;
  if (const ImgRegistered* r = version.len() ? nullptr : img_find_registered(src)) {
    s->memory = img_retain(r->blob);
    s->registered = true;
  }
  st->sources.set(key, s);
  st->stats.sources = st->sources.len;
  img_start_probe(st, s);
  return s;
}

void img_free_source(ImageState* st, ImgSource* s) {
  while (s->levels) img_drop_level(st, s->levels, true);
  img_release_file(st, s);
  img_drop(s->memory);
  st->sources.remove(s->key);
  st->stats.sources = st->sources.len;
  heap_delete(s);
}

ImgLevel* img_find_level(ImgSource* s, u32 level) {
  for (ImgLevel* d = s->levels; d; d = d->next)
    if (d->level == level) return d;
  return nullptr;
}

// A level ready to draw: `level` if resident, else the nearest resident one (finer first).
ImgLevel* img_best_resident(ImgSource* s, u32 level) {
  ImgLevel* best = nullptr;
  u32 best_cost = 0xFFFFFFFF;
  for (ImgLevel* d = s->levels; d; d = d->next) {
    if (d->state != ImgLevelState::Resident) continue;
    u32 cost = d->level <= level ? (level - d->level) * 2 : (d->level - level) * 2 + 1;
    if (cost < best_cost) best = d, best_cost = cost;
  }
  return best;
}

ImgLevel* img_request_level(ImageState* st, ImgSource* s, u32 level) {
  if (ImgLevel* d = img_find_level(s, level)) return d;
  u64 n = (u64)img_shrink(s->info.w, level) * img_shrink(s->info.h, level) * 4;
  if (n + st->bytes + st->reserved > st->options.budget) return nullptr;
  ImgLevel* d = heap_new<ImgLevel>();
  d->source = s;
  d->level = level;
  d->w = img_shrink(s->info.w, level);
  d->h = img_shrink(s->info.h, level);
  d->next = s->levels;
  s->levels = d;
  ImgJob* j = img_new_job(st, s, (i32)level);
  j->target = d;
  j->reserved = (u64)d->w * d->h * 4;
  st->reserved += j->reserved;
  st->stats.peak_bytes = max(st->stats.peak_bytes, st->reserved + st->bytes);
  img_submit(st, j);
  st->stats.decodes++;
  return d;
}

// The smallest level that fits a texture (huge images displayed large).
u32 img_texture_level(const codec::ImageInfo& info) {
  u32 k = 0;
  while (k < 30 && (img_shrink(info.w, k) > kImgMaxTextureSide || img_shrink(info.h, k) > kImgMaxTextureSide)) k++;
  return k;
}

// use_image_status's preview: the smallest level whose longer side is at least kImgPreviewSide.
void img_ensure_preview(ImageState* st, ImgSource* s) {
  if (!s->probed || s->loaded || s->status == ImageStatus::Error) return;
  for (ImgLevel* d = s->levels; d; d = d->next)
    if (d->state != ImgLevelState::Failed) return;  // a decode is on its way
  st->plan = true;
  if (st->doc->root) mark_dirty(st->doc->root, DirtyPaint);
}

Str img_attr(const Element* el, Str name) {
  const Attr* a = find_attr(el, name);
  return a ? a->value : Str();
}

bool img_visible(const Document* doc, const Element* el) {
  if (!el->style || el->style->visibility != Visibility::Visible) return false;
  ElementBox b = element_box(el, doc);
  return !intersect(intersect(b.border, b.clip), {0, 0, doc->viewport.x, doc->viewport.y}).empty();
}

bool img_wanted(const ImageState* st, const ImgSource* s, i32 level) {
  for (ImageView* v = s->views; v; v = v->next)
    if ((level < 0 || level == v->assigned) && img_attr(v->el, "src") == s->src.str() &&
        img_attr(v->el, "data-src-version") == s->version.str() && img_visible(st->doc, v->el)) return true;
  return false;
}

bool img_job_wanted(const ImgJob* j) {
  return j->generation == j->source->generation && img_wanted(j->owner, j->source, j->level);
}

void img_discard(ImageState* st, ImgJob* j) {
  ImgSource* s = j->source;
  s->jobs--;
  st->version_jobs--;
  st->reserved -= j->reserved;
  if (j->reserved && st->plan && st->doc->root) mark_dirty(st->doc->root, DirtyPaint);
  if (s->generation == j->generation) {
    if (j->level < 0) s->probing = false;
    else img_drop_level(st, j->target, true);
    if (!s->jobs) img_release_file(st, s);
  }
  heap_delete(j);
  img_maybe_orphan(st, s);
}

// Detach queued work under the pool lock; release reservations and UI-owned objects outside it.
void img_cancel_hidden(ImageState* st) {
  ImgPool& p = img_pool();
  ImgJob* dropped = nullptr;
  {
    MutexLock lock(p.mu);
    ImgJob* prev = nullptr;
    for (ImgJob* j = p.head; j;) {
      ImgJob* next = j->next;
      if (j->owner == st && j->source->version.len() && !img_job_wanted(j)) {
        (prev ? prev->next : p.head) = next;
        if (p.tail == j) p.tail = prev;
        j->next = dropped;
        dropped = j;
        st->in_flight--;
        st->stats.cancelled++;
      } else prev = j;
      j = next;
    }
  }
  while (dropped) {
    ImgJob* next = dropped->next;
    img_discard(st, dropped);
    dropped = next;
  }
}

void img_apply(ImageState* st, ImgJob* j) {
  ImgSource* s = j->source;
  if (s->version.len()) {
    if (!img_job_wanted(j)) {
      img_discard(st, j);
      return;
    }
    st->version_jobs--;
  }
  s->jobs--;
  st->reserved -= j->reserved;
  if (s->generation != j->generation) {
    if (j->reserved) st->plan = true;
    heap_delete(j);
    img_maybe_orphan(st, s);
    return;
  }
  if (j->level >= 0) st->stats.decode_ms += (f64)j->ns * 1e-6;
  if (j->changed) {
    s->generation++;
    while (s->levels) img_drop_level(st, s->levels, true);
    img_release_file(st, s);
    s->probed = s->loaded = false;
    s->status = ImageStatus::Loading;
    img_notify(st, s);
  }
  if (j->level < 0 || j->changed) {
    s->probing = false;
    if (j->read_failed) {
      img_fail_source(st, s, "cannot read the file");
    } else if (j->error != codec::ImageError::None) {
      img_fail_source(st, s, image_error_name(j->error).ptr);
    } else {
      s->probed = true;
      s->info = j->info;
      s->fingerprint = j->fingerprint;
      if (j->file.len && st->file_bytes + j->file.len <= kImgFileBudget) {
        s->file = heap_new<ImgBlob>();
        s->file->data = move(j->file);
        st->file_bytes += s->file->data.len;
      }
      img_views_dirty(s, DirtyLayout | DirtyPaint);
      if (s->watchers.len) img_ensure_preview(st, s);
    }
  } else {
    ImgLevel* d = j->target;
    if (j->error == codec::ImageError::None && !j->read_failed &&
        (j->pixels.w != d->w || j->pixels.h != d->h || j->pixels.w > kImgMaxTextureSide || j->pixels.h > kImgMaxTextureSide))
      j->error = codec::ImageError::TooLarge;
    if (j->read_failed || j->error != codec::ImageError::None) {
      d->state = ImgLevelState::Failed;
      img_fail_source(st, s, j->read_failed ? "cannot read the file" : image_error_name(j->error).ptr);
    } else {
      d->pixels = move(j->pixels);
      d->w = d->pixels.w;
      d->h = d->pixels.h;
      d->bytes = (u64)d->w * d->h * 4;
      d->state = ImgLevelState::Ready;
      d->last_used = st->doc->frame;
      st->bytes += d->bytes;
      if (s->version.len()) st->version_levels++;
      st->stats.peak_bytes = max(st->stats.peak_bytes, st->bytes);
      st->ready.push(d);
      img_lru_front(st, d);
      if (!s->probed) {
        s->probed = true;
        s->info = j->info;
        img_views_dirty(s, DirtyLayout);
      }
      for (ImageView* v = s->views; v; v = v->next) {
        // Only a placement that paints this source again can claim a ready thumbnail.
        // Keep assigned intact for other jobs applied before that paint.
        if (s->version.len()) v->wanted = -1;
        mark_dirty(v->el, DirtyPaint);
      }
      if (!s->loaded) {
        s->loaded = true;
        s->status = ImageStatus::Loaded;
        img_notify(st, s);
      }
    }
    // Later decodes read the file again: the bytes are not kept past the decodes queued now.
    if (!s->jobs) img_release_file(st, s);
  }
  heap_delete(j);
  img_maybe_orphan(st, s);
}

// Applies the document's finished jobs, in completion order.
bool img_apply_done(ImageState* st) {
  ImgJob* list;
  {
    MutexLock l(img_pool().mu);
    list = st->done_head;
    st->done_head = st->done_tail = nullptr;
  }
  bool any = list != nullptr;
  while (list) {
    ImgJob* next = list->next;
    img_apply(st, list);
    list = next;
  }
  return any;
}

void img_unlink_view(ImageState* st, ImageView* v) {
  ImgSource* s = v->source;
  if (!s) return;
  (v->prev ? v->prev->next : s->views) = v->next;
  if (v->next) v->next->prev = v->prev;
  v->prev = v->next = nullptr;
  v->source = nullptr;
  if (v->wanted >= 0) st->plan = true;
  v->wanted = -1;
  v->assigned = -1;
  img_sync_active(st, s);
  img_maybe_orphan(st, s);
}

// The element's view, bound to its src attribute (null: no src).
ImageView* img_bind(ImageState* st, Element* el, bool painting) {
  Str src = img_attr(el, "src"), version = img_attr(el, "data-src-version");
  ImageView* v = el->image();
  if (v && v->source && v->source->src.str() == src && v->source->version.str() == version) {
    if (painting && version.len() && !v->source->probed && !v->source->probing && img_visible(st->doc, el))
      img_ensure_probe(st, v->source);
    return v;
  }
  if (v) img_unlink_view(st, v);
  if (src.empty() || (version.len() && (!painting || !img_visible(st->doc, el)))) return nullptr;
  if (!v) {
    if (version.len() && st->free_views) {
      v = st->free_views;
      st->free_views = v->next;
      st->free_view_count--;
      *v = {};
    } else v = heap_new<ImageView>();
    v->el = el;
    el->set_image(v);
  }
  ImgSource* s = img_find_source(st, src, true, version);
  v->source = s;
  v->next = s->views;
  if (s->views) s->views->prev = v;
  s->views = v;
  img_sync_active(st, s);
  return v;
}

f32 img_attr_number(const Element* el, Str name) {
  const Attr* a = find_attr(el, name);
  if (!a || a->value.empty() || a->value.len() > 31) return 0;
  char buf[32];
  memcpy(buf, a->value.ptr, a->value.len());
  buf[a->value.len()] = 0;
  f64 v = strtod(buf, nullptr);
  return v > 0 && v < 1e6 ? (f32)v : 0;
}

// Radii of the content box: the border radii (CSS-clamped to the border box) minus the borders and
// padding between the two boxes.
void img_content_radii(const Style& s, Rect box, Rect content, f32 k, f32 out[4]) {
  f32 w = box.w(), h = box.h(), cap = max(w, h);
  f32 r[4];
  for (u32 i = 0; i < 4; i++) r[i] = min(s.radius[i] * k, cap);
  f32 f = 1;
  if (r[0] + r[1] > w) f = min(f, w / (r[0] + r[1]));
  if (r[3] + r[2] > w) f = min(f, w / (r[3] + r[2]));
  if (r[0] + r[3] > h) f = min(f, h / (r[0] + r[3]));
  if (r[1] + r[2] > h) f = min(f, h / (r[1] + r[2]));
  f32 il = content.x0 - box.x0, it = content.y0 - box.y0, ir = box.x1 - content.x1, ib = box.y1 - content.y1;
  out[0] = max(0.0f, r[0] * f - max(il, it));
  out[1] = max(0.0f, r[1] * f - max(ir, it));
  out[2] = max(0.0f, r[2] * f - max(ir, ib));
  out[3] = max(0.0f, r[3] * f - max(il, ib));
}

void img_upload(ImageState* st, gpu::Backend* backend, ImgLevel* d) {
  bool valid = d->w > 0 && d->h > 0 && d->w <= kImgMaxTextureSide && d->h <= kImgMaxTextureSide;
  if (valid && backend) {
    d->texture = backend->texture_create(d->w, d->h, gpu::TexFormat::RGBA8);
    if (d->texture) {
      backend->texture_update(d->texture, {0, 0, d->w, d->h}, d->pixels.rgba.data, d->w);
      st->stats.uploads++;
    }
  }
  d->pixels.rgba.release();
  if (!valid || (backend && !d->texture && !backend->device_lost())) {
    st->bytes -= d->bytes;
    if (d->source->version.len()) st->version_levels--;
    d->bytes = 0;
    img_lru_unlink(st, d);
    d->state = ImgLevelState::Failed;
    img_fail_source(st, d->source, "texture upload failed");
    return;
  }
  d->state = ImgLevelState::Resident;
}

// Ordinary images can upload before paint. Versioned levels wait for paint's actual placements
// and the shared budget assignment. An accepted level then damages its views for display.
void img_flush_ready(ImageState* st, gpu::Backend* backend, bool painted) {
  u32 kept = 0;
  for (ImgLevel* d : st->ready) {
    if (!painted && d->source->version.len()) {
      st->ready[kept++] = d;
      continue;
    }
    img_upload(st, backend, d);
    if (painted) img_views_dirty(d->source, DirtyPaint);
  }
  st->ready.resize(kept);
}

void img_trim(ImageState* st, u64 reserved, u32 max_file_levels) {
  for (ImgLevel* d = st->lru_tail; d;) {
    bool over_budget = st->bytes + reserved > st->options.budget;
    if (!over_budget && st->version_levels <= max_file_levels) break;
    ImgLevel* prev = d->lru_prev;
    if (!img_pinned(d) && (over_budget || d->source->version.len())) {
      st->stats.evictions++;
      img_drop_level(st, d, true);
    }
    d = prev;
  }
}

u64 img_level_bytes(const ImgSource* s, u32 k) {
  return (u64)img_shrink(s->info.w, k) * img_shrink(s->info.h, k) * 4;
}

// Only run on a miss, a budget change or a deferred admission. The dirty paint walk can skip
// undamaged visible elements, so include their last requested level when dividing the budget.
#ifndef IW_TEST_IMAGE_PLAN_VISIT
#define IW_TEST_IMAGE_PLAN_VISIT() ((void)0)
#endif
void img_plan(ImageState* st, bool painted_delivery = false) {
  st->plan = false;
  for (ImgSource* s : st->active) {
    IW_TEST_IMAGE_PLAN_VISIT();
    s->demand = 0;
    if (!s->probed || s->status == ImageStatus::Error) continue;
    for (ImageView* v = s->views; v; v = v->next) {
      if (v->wanted >= 0 && img_visible(st->doc, v->el)) s->demand |= 1u << v->wanted;
    }
    if (!s->demand && s->watchers.len && !s->loaded) {
      u32 k = 0;
      while (k < 30 && max(img_shrink(s->info.w, k + 1), img_shrink(s->info.h, k + 1)) >= kImgPreviewSide) k++;
      s->demand = 1u << max(k, img_texture_level(s->info));
    }
  }
  u32 bias = 0;
  for (;;) {
    u64 total = 0;
    for (ImgSource* s : st->active) {
      IW_TEST_IMAGE_PLAN_VISIT();
      s->selected = 0;
      for (u32 bits = s->demand, k = 0; bits; bits >>= 1, k++) if (bits & 1) {
        u32 level = min(30u, k + bias);
        if (!(s->selected & (1u << level))) total += img_level_bytes(s, level);
        s->selected |= 1u << level;
      }
    }
    if (total <= st->options.budget || bias == 30) break;
    bias++;
  }
  for (ImgSource* s : st->active) {
    IW_TEST_IMAGE_PLAN_VISIT();
    for (ImageView* v = s->views; v; v = v->next) {
      i32 level = v->wanted < 0 ? -1 : min(30, v->wanted + (i32)bias);
      // Paint may have used its fallback before this batch changed the shared bias.
      if (painted_delivery && level >= 0 && level != v->assigned) mark_dirty(v->el, DirtyPaint);
      v->assigned = level;
    }
  }
  // Return obsolete ready pixels and reservations before evicting or admitting replacements.
  if (painted_delivery) {
    for (u32 i = 0; i < st->ready.len;) {
      ImgLevel* d = st->ready[i];
      if (d->source->version.len() && !img_pinned(d)) img_drop_level(st, d, true);
      else i++;
    }
  }
  if (st->version_jobs) img_cancel_hidden(st);
  for (ImgSource* s : st->active) {
    IW_TEST_IMAGE_PLAN_VISIT();
    for (u32 bits = s->selected, k = 0; bits; bits >>= 1, k++) if (bits & 1) {
      if (img_find_level(s, k)) continue;
      u64 n = img_level_bytes(s, k);
      for (ImgLevel* d = st->lru_tail; d && st->bytes + st->reserved + n > st->options.budget;) {
        IW_TEST_IMAGE_PLAN_VISIT();
        ImgLevel* prev = d->lru_prev;
        if (!img_pinned(d)) {
          st->stats.evictions++;
          img_drop_level(st, d, true);
        }
        d = prev;
      }
      if (!img_request_level(st, s, k) && st->reserved) st->plan = true;
    }
  }
}

}  // namespace images_detail

using namespace images_detail;

void charts::detail::ChartSurface::bind(Document* document) {
  if (doc) return;
  doc = document;
  auto* st = img_state(doc);
  next = st->charts;
  st->charts = this;
}

void charts::detail::ChartSurface::release() {
  if (!doc) return;
  auto* st = doc->image_state;
  auto** at = &st->charts;
  while (*at != this) at = &(*at)->next;
  *at = next;
  if (texture) st->dead.push(texture);
  texture = 0; doc = nullptr; next = nullptr;
}

gpu::Texture charts::detail::ChartSurface::upload(Slice<const Color> pixels, i32 w, i32 h, bool changed) {
  auto* st = doc->image_state;
  auto* backend = st->backend;
  if (!backend) return 0;
  if (texture && (w != width || h != height)) {
    st->dead.push(texture);
    texture = 0;
  }
  if (!texture) {
    texture = backend->texture_create(w, h, gpu::TexFormat::RGBA8);
    width = w; height = h; changed = true;
  }
  if (texture && changed) backend->texture_update(texture, {0, 0, w, h}, pixels.data, w);
  return texture;
}

// ---------------------------------------------------------------------------------------------
// Public

void image_register(Str src, Slice<const u8> bytes) {
  ImgBlob* blob = heap_new<ImgBlob>();
  blob->data.append(bytes.data, (u32)bytes.len);
  Array<ImgRegistered>& reg = img_registry();
  bool found = false;
  for (ImgRegistered& r : reg)
    if (r.name.str() == src) {
      img_drop(r.blob);
      r.blob = blob;
      found = true;
      break;
    }
  if (!found) {
    ImgRegistered& r = reg.push({});
    r.name.append(src);
    r.blob = blob;
  }
  // Sources of that name load again from the new bytes, in every window.
  for (ImageState* st = g_img_live; st; st = st->live_next) {
    ImgSource* s = img_find_source(st, src, false);
    if (!s) continue;
    s->generation++;
    while (s->levels) img_drop_level(st, s->levels, true);
    img_release_file(st, s);
    img_drop(s->memory);
    s->memory = img_retain(blob);
    s->registered = true;
    s->status = ImageStatus::Loading;
    s->probed = s->loaded = false;
    img_start_probe(st, s);
    img_views_dirty(s, DirtyLayout | DirtyPaint);
    img_notify(st, s);
  }
}

void image_unregister(Str src) {
  Array<ImgRegistered>& reg = img_registry();
  for (u32 i = 0; i < reg.len; i++)
    if (reg[i].name.str() == src) {
      img_drop(reg[i].blob);
      reg.remove_swap(i);
      break;
    }
  for (ImageState* st = g_img_live; st; st = st->live_next) {
    ImgSource* s = img_find_source(st, src, false);
    if (!s || !s->registered) continue;
    s->generation++;
    while (s->levels) img_drop_level(st, s->levels, true);
    img_drop(s->memory);
    img_release_file(st, s);
    s->registered = false;
    s->status = ImageStatus::Loading;
    s->probing = s->probed = s->loaded = false;
    if (!s->views && !s->watchers.len) {
      img_maybe_orphan(st, s);
      continue;
    }
    img_start_probe(st, s);  // remaining consumers fall back to the file
    img_views_dirty(s, DirtyLayout | DirtyPaint);
    img_notify(st, s);
  }
}

Node* img(Str classes, Str src, Str alt) { return el(Tag::Img, classes)->attr("src", src)->attr("alt", alt); }

ImageStatus use_image_status(Str src, Site site) {
  HookScope scope(site);
  StateHandle<u32> version = use_state<u32>(0);
  Document* doc = document();
  ImageStatus status = ImageStatus::Idle;
  u64 key = 0;
  if (doc && !src.empty()) {
    ImageState* st = img_state(doc);
    ImgSource* s = img_find_source(st, src, true);
    s->last_used = doc->frame;
    key = s->key;
    status = s->status == ImageStatus::Error ? ImageStatus::Error : s->loaded ? ImageStatus::Loaded : ImageStatus::Loading;
  }
  use_effect(
      [doc, key, version]() -> Fn<void()> {
        if (!key || !doc || !doc->image_state) return nullptr;
        ImageState* st = doc->image_state;
        ImgSource** sp = st->sources.find(key);
        if (!sp) return nullptr;
        ImgSource* s = *sp;
        s->watchers.push(version);
        img_sync_active(st, s);
        img_ensure_probe(st, s);
        img_ensure_preview(st, s);
        return [doc, key, version] {
          ImageState* st2 = doc->image_state;
          if (!st2) return;
          ImgSource** p = st2->sources.find(key);
          if (!p) return;
          ImgSource* src2 = *p;
          for (u32 i = 0; i < src2->watchers.len; i++)
            if (src2->watchers[i].index == version.index && src2->watchers[i].gen == version.gen) {
              src2->watchers.remove_swap(i);
              break;
            }
          img_sync_active(st2, src2);
          img_maybe_orphan(st2, src2);
        };
      },
      key);
  return status;
}

Rect object_fit_rect(Rect content, V2 natural, ObjectFit fit, Length pos_x, Length pos_y) {
  f32 cw = content.w(), ch = content.h();
  f32 w = natural.x, h = natural.y;
  if (!(w > 0 && h > 0)) return content;
  switch (fit) {
    case ObjectFit::Fill: w = cw, h = ch; break;
    case ObjectFit::Contain: {
      f32 s = min(cw / w, ch / h);
      w *= s, h *= s;
      break;
    }
    case ObjectFit::Cover: {
      f32 s = max(cw / w, ch / h);
      w *= s, h *= s;
      break;
    }
    case ObjectFit::None: break;
    case ObjectFit::ScaleDown: {
      f32 s = min(1.0f, min(cw / w, ch / h));
      w *= s, h *= s;
      break;
    }
  }
  // Percentages place the image's point at the box's (of the free space, like background-position).
  f32 x = content.x0 + resolve(pos_x, cw - w), y = content.y0 + resolve(pos_y, ch - h);
  return {x, y, x + w, y + h};
}

u32 image_level_for(i32 w, i32 h, V2 shown) {
  if (w <= 0 || h <= 0) return 0;
  // Half a pixel of slack: a box of 100.2 px still takes the 100 px level.
  f32 sx = shown.x - 0.5f, sy = shown.y - 0.5f;
  u32 k = 0;
  while (k < 30 && (w > (1 << k) || h > (1 << k))) {
    if ((f32)img_shrink(w, k + 1) < sx || (f32)img_shrink(h, k + 1) < sy) break;
    k++;
  }
  return k;
}

ImageStats image_stats(const Document* doc) {
  const ImageState* st = doc->image_state;
  if (!st) return {};
  ImageStats s = st->stats;
  s.sources = st->sources.len;
  s.bytes = st->bytes + st->reserved;
  for (const ImgLevel* d = st->lru_head; d; d = d->lru_next) {
    s.entries++;
    if (d->state == ImgLevelState::Resident) s.resident++;
  }
  if (st->sources.len) {
    MutexLock l(img_pool().mu);
    s.in_flight = st->in_flight;
  }
  return s;
}

u64 image_bytes(const Document* doc, Str src) {
  ImageState* st = doc->image_state;
  if (!st) return 0;
  u64 n = 0;
  if (!st->version_levels) {
    if (ImgSource* s = img_find_source(st, src, false))
      for (const ImgLevel* d = s->levels; d; d = d->next) n += d->bytes;
    return n;
  }
  for (const ImgLevel* d = st->lru_head; d; d = d->lru_next)
    if (d->source->src.str() == src) n += d->bytes;
  return n;
}

void images_configure(Document* doc, const ImageOptions& o) {
  ImageState* st = img_state(doc);
  st->options = o;
  st->plan = true;
  st->budget_changed = true;
  if (doc->root) mark_dirty(doc->root, DirtyPaint);
}

void images_set_waker(void (*wake)()) {
  g_img_waker = wake;
  if (g_img_pool) {
    MutexLock l(g_img_pool->mu);
    g_img_pool->waker = wake;
  }
}

void images_wake() {
  if (!g_img_pool) return;
  {
    MutexLock l(img_pool().mu);
    img_pool().wake_posted = false;
  }
  for (ImageState* st = g_img_live; st; st = st->live_next) {
    const Fn<void()>* request = st->doc->image_request_frame;
    if (!st->sources.len || st->options.manual || !request || !*request) continue;
    bool has;
    {
      MutexLock l(img_pool().mu);
      has = st->done_head != nullptr;
    }
    if (has) (*request)();
  }
}

bool images_poll(Document* doc) {
  ImageState* st = doc->image_state;
  // A queued or completed job keeps its source alive. A chart texture
  // alone must not initialize or lock the image decoder pool.
  if (!st || !st->sources.len || st->options.manual) return false;
  return img_apply_done(st);
}

void images_upload(Document* doc, gpu::Backend* backend) {
  ImageState* st = doc->image_state;
  if (!st) return;
  if (backend != st->backend) {
    // Textures of another backend: unusable here (the runtime calls images_backend_changed when it
    // knows; a host switching backends without it gets them decoded again).
    images_backend_changed(doc);
    st->backend = backend;
  }
  // When the budget changes during a versioned completion, decide the whole batch together
  // after paint. A new placement can change the bias even for a view that did not resize.
  bool defer_budget = false;
  if (st->budget_changed || st->bytes + st->reserved > st->options.budget) {
    for (ImgLevel* d : st->ready)
      if (d->source->version.len()) { defer_budget = true; break; }
    if (!defer_budget) {
      if (st->budget_changed) {
        st->budget_changed = false;
        img_plan(st);
      }
      img_trim(st, st->reserved, UINT32_MAX);
    }
  }
  if (backend) {
    for (gpu::Texture t : st->dead) backend->texture_destroy(t);
    st->dead.clear();
  }
  if (!defer_budget && st->ready.len) img_flush_ready(st, backend, false);
  // Sources nothing used since the last frame.
  for (u32 i = 0; i < st->orphans.len;) {
    ImgSource* s = st->orphans[i];
    if (!img_unused(s)) {
      s->orphan_listed = false;
      st->orphans.remove_swap(i);
    } else if (s->last_used + 1 < doc->frame) {
      st->orphans.remove_swap(i);
      img_free_source(st, s);
    } else {
      i++;
    }
  }
}

bool images_texture_failed(Document* doc, gpu::Texture t) {
  ImageState* st = doc->image_state;
  if (!st || !t) return false;
  for (ImgLevel* d = st->lru_head; d; d = d->lru_next) {
    if (d->state != ImgLevelState::Resident || d->texture != t) continue;
    st->dead.push(t);  // the handle stays valid until destroyed
    d->texture = 0;
    st->bytes -= d->bytes;
    d->bytes = 0;
    img_lru_unlink(st, d);
    d->state = ImgLevelState::Failed;
    img_views_dirty(d->source, DirtyPaint);
    img_fail_source(st, d->source, "texture upload failed");
    return true;
  }
  return false;
}

void images_end_frame(Document* doc, gpu::Backend* backend) {
  ImageState* st = doc->image_state;
  if (!st) return;
  bool delivery = st->ready.len != 0;
  if (st->plan || delivery) {
    st->budget_changed = false;
    img_plan(st, delivery);
  } else if (st->version_jobs) img_cancel_hidden(st);
  img_trim(st, delivery ? st->reserved : 0, kImgFileLevels);
  if (backend) {
    for (gpu::Texture t : st->dead) backend->texture_destroy(t);
    st->dead.clear();
  }
  if (st->ready.len) img_flush_ready(st, backend, true);
}

bool images_pending(const Document* doc) {
  const ImageState* st = doc->image_state;
  if (!st || !st->sources.len || st->options.manual) return false;
  MutexLock l(img_pool().mu);
  return st->done_head != nullptr;
}

bool images_busy(const Document* doc) {
  const ImageState* st = doc->image_state;
  if (!st || !st->sources.len) return false;
  MutexLock l(img_pool().mu);
  return st->in_flight || st->done_head;
}

void images_wait(Document* doc) {
  ImageState* st = doc->image_state;
  if (!st || !st->sources.len) return;
  ImgPool& p = img_pool();
  do {
    {
      MutexLock l(p.mu);
      while (st->in_flight) cond_wait(&p.done, &p.mu);
    }
  } while (img_apply_done(st));  // applying a probe can enqueue a preview decode
}

V2 images_natural_size(Document* doc, Element* el) {
  if (el->tag != Tag::Img) return {};
  ImageState* st = img_state(doc);
  if (ImageView* v = img_bind(st, el, false)) {
    ImgSource* s = v->source;
    s->last_used = doc->frame;
    if (s->probed && s->status != ImageStatus::Error) return {(f32)s->info.w, (f32)s->info.h};
  }
  return {img_attr_number(el, "width"), img_attr_number(el, "height")};
}

void images_draw(Document* doc, const ContentPaint& cp) {
  Element* el = cp.el;
  ImageState* st = img_state(doc);
  ImageView* v = img_bind(st, el, true);
  if (!v) return;
  ImgSource* s = v->source;
  s->last_used = doc->frame;
  if (!s->probed || s->status == ImageStatus::Error) return;
  const Style& style = *el->style;
  f32 k = cp.scale;
  // The content box on the pixel grid the background uses (paint.cpp snap: floor(v + 0.5)). At a
  // fractional y (412.4) an unsnapped clip leaves a 0.4 px sliver of a rounded background showing
  // along one edge of a rounded picture (a red rim on an avatar).
  Rect content = {floorf(cp.content.x0 + 0.5f), floorf(cp.content.y0 + 0.5f), floorf(cp.content.x1 + 0.5f),
                  floorf(cp.content.y1 + 0.5f)};
  Length px = style.object_x(), py = style.object_y();
  px.px *= k, py.px *= k;
  Rect fit = object_fit_rect(content, {(f32)s->info.w * k, (f32)s->info.h * k}, style.object_fit, px, py);
  if (!(fit.w() > 0 && fit.h() > 0)) {
    // This placement was visited but needs no pixels. Undamaged placements keep their demand.
    if (v->wanted >= 0) st->plan = true;
    v->wanted = v->assigned = -1;
    return;
  }
  u32 level = max(image_level_for(s->info.w, s->info.h, {fit.w(), fit.h()}), img_texture_level(s->info));
  if (v->wanted != (i32)level) {
    st->plan = true;
    v->wanted = (i32)level;
    v->assigned = (i32)level;
  }
  level = (u32)v->assigned;
  ImgLevel* want = img_find_level(s, level);
  ImgLevel* d = nullptr;
  if (want && want->state == ImgLevelState::Resident) {
    d = want;
    st->stats.hits++;
  } else {
    st->stats.misses++;
    if (!want) st->plan = true;
    d = img_best_resident(s, level);
  }
  if (!d) return;
  d->last_used = doc->frame;
  img_lru_front(st, d);
  if (!d->texture) return;  // headless
  Rect dst = {roundf(fit.x0), roundf(fit.y0), roundf(fit.x1), roundf(fit.y1)};
  f32 r[4];
  img_content_radii(style, cp.box, content, k, r);
  bool clip = r[0] > 0 || r[1] > 0 || r[2] > 0 || r[3] > 0 || dst.x0 < content.x0 - 0.01f ||
              dst.y0 < content.y0 - 0.01f || dst.x1 > content.x1 + 0.01f || dst.y1 > content.y1 + 0.01f;
  gpu::DrawList* dl = cp.dl;
  u16 saved = dl->clip;
  u16 mask = 0;
  if (clip) dl->clip = paint_content_clip(dl, content, r, &mask);
  dl->image(dst, {0, 0, d->w, d->h}, d->texture, cp.opacity).border = mask;
  dl->clip = saved;
}

void images_release(Document* doc, Element* el) {
  ImageView* v = el->image();
  if (!v) return;
  ImageState* st = doc->image_state;
  bool reuse = st && v->source && v->source->version.len() && st->free_view_count < kImgFileLevels;
  if (st) img_unlink_view(st, v);
  if (reuse) {
    v->el = nullptr;
    v->next = st->free_views;
    st->free_views = v;
    st->free_view_count++;
  } else heap_delete(v);
  el->set_image(nullptr);
}

void images_backend_changed(Document* doc, bool release) {
  ImageState* st = doc->image_state;
  if (!st) return;
  for (auto* chart = st->charts; chart; chart = chart->next) {
    if (release && chart->texture && st->backend) st->backend->texture_destroy(chart->texture);
    chart->texture = 0;
  }
  // The textures went with the old backend: drop the levels that had one (decoded again when
  // painted). Levels still waiting for their upload stay.
  for (ImgLevel* d = st->lru_head; d;) {
    ImgLevel* next = d->lru_next;
    if (d->state == ImgLevelState::Resident) {
      if (release && d->texture && st->backend) st->backend->texture_destroy(d->texture);
      d->texture = 0;
      img_views_dirty(d->source, DirtyPaint);
      img_drop_level(st, d, false);
    }
    d = next;
  }
  if (release && st->backend)
    for (gpu::Texture t : st->dead) st->backend->texture_destroy(t);
  st->dead.clear();
  st->backend = nullptr;
}

void images_shutdown(Document* doc, gpu::Backend* backend) {
  ImageState* st = doc->image_state;
  if (!st) return;
  while (st->charts) st->charts->release();
  if (!backend) backend = st->backend;
  ImgJob* dropped = nullptr;
  if (st->sources.len && g_img_pool) {
    ImgPool& p = *g_img_pool;
    MutexLock l(p.mu);
    // Jobs not started yet are taken back; running ones are waited for.
    ImgJob* prev = nullptr;
    for (ImgJob* j = p.head; j;) {
      ImgJob* next = j->next;
      if (j->owner == st) {
        (prev ? prev->next : p.head) = next;
        if (p.tail == j) p.tail = prev;
        j->next = dropped;
        dropped = j;
        st->in_flight--;
      } else {
        prev = j;
      }
      j = next;
    }
    while (st->in_flight) cond_wait(&p.done, &p.mu);
  }
  while (dropped) {
    ImgJob* next = dropped->next;
    heap_delete(dropped);
    dropped = next;
  }
  for (ImgJob* j = st->done_head; j;) {
    ImgJob* next = j->next;
    heap_delete(j);
    j = next;
  }
  st->sources.each([&](u64, ImgSource*& s) {
    for (ImageView* v = s->views; v;) {
      ImageView* next = v->next;
      v->el->set_image(nullptr);
      heap_delete(v);
      v = next;
    }
    s->views = nullptr;
    while (s->levels) {
      ImgLevel* d = s->levels;
      s->levels = d->next;
      if (backend && backend == st->backend && d->texture) backend->texture_destroy(d->texture);
      heap_delete(d);
    }
    img_drop(s->memory);
    img_release_file(st, s);
    heap_delete(s);
  });
  if (backend && backend == st->backend)
    for (gpu::Texture t : st->dead) backend->texture_destroy(t);
  (st->live_prev ? st->live_prev->live_next : g_img_live) = st->live_next;
  if (st->live_next) st->live_next->live_prev = st->live_prev;
  while (ImageView* v = st->free_views) {
    st->free_views = v->next;
    heap_delete(v);
  }
  heap_delete(st);
  doc->image_state = nullptr;
  if (!g_img_live && g_img_pool) {
    ImgPool& p = *g_img_pool;
    {
      MutexLock l(p.mu);
      p.stopping = true;
      cond_wake_all(&p.work);
    }
    for (u32 i = 0; i < p.threads; i++) thread_join(p.workers[i]);
    heap_delete(g_img_pool);
    g_img_pool = nullptr;
  }
}

}  // namespace iw::ui
