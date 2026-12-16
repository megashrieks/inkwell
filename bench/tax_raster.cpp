// Abstraction tax (#158, #186): a full 1280x800 list frame through the CPU backend's persistent
// pool versus the same plan and band raster through a hand-written parked pool. The hand side
// keeps its static band assignment and mutex/condition-variable barrier independent of the
// library scheduler. This compares worker dispatch, not independent rasterizers:
// both paths share run_band. Verify visible row content and compare complete canvases before timing.
#include "tax.h"
#include "raster_check.h"
#include "text/text_layout.h"

using namespace iw;
using namespace iw::bench;

namespace {

struct HandRasterPool;
HandRasterPool* parked_new(gpu::Backend* gb);
void parked_delete(HandRasterPool* p);
void parked_frame(HandRasterPool* p, const gpu::DrawList& dl);
void canvas_fill(gpu::Backend* gb, u32 v);

}  // namespace

BENCH(tax_raster_frame) {
  gpu::Backend* gb = gpu::create_cpu_backend(nullptr);
  Scene* s = heap_new<Scene>(SceneKind::List);
  s->settle();
  V2i vp = {(i32)s->viewport.x, (i32)s->viewport.y};
  gb->resize(vp);
  text::atlas_drop_texture(&s->rt.atlas);
  text::atlas_upload(&s->rt.atlas, gb);

  gpu::DrawList full;
  s->rt.repaint();
  s->frame();
  RecordedFrame rec;
  record_frame(&rec, s->rt.dl);
  emit_direct(full, rec);
  full.damage.clear();
  full.damage.push({0, 0, vp.x, vp.y});
  for (gpu::Batch& bt : full.batches)
    if (!bt.gray) bt.gray = s->rt.atlas.texture;

  HandRasterPool* pool = parked_new(gb);

  // Same pixels: the canvas filled with a marker before each path's frame, then read back.
  usize bytes = (usize)vp.x * (usize)vp.y * 4;
  u8* pa = (u8*)heap_alloc(bytes);
  u8* ph = (u8*)heap_alloc(bytes);
  canvas_fill(gb, 0x5a5a5a5a);
  gb->render(full);
  bool ok = gb->read_pixels({0, 0, vp.x, vp.y}, pa);
  canvas_fill(gb, 0xa5a5a5a5);
  parked_frame(pool, full);
  ok = ok && gb->read_pixels({0, 0, vp.x, vp.y}, ph) && memcmp(pa, ph, bytes) == 0;
  const Str row_ids[] = {"row-a", "row-b"};
  for (Str id : row_ids) {
    Element* row = s->by_id(id);
    Element* label = row->first ? row->first->next : nullptr;
    ok = ok && label && raster_label_has_ink((const u32*)pa, vp, element_box(label, &s->rt.doc).border);
  }
  heap_free(pa);
  heap_free(ph);

  gpu::Backend* volatile through = gb;  // the app holds the interface, as Runtime does
  if (!ok) b.require_work(false, "worker dispatch requires matching canvases with ink in both visible release labels");
  else b.pair([&] { through->render(full); }, [&] { parked_frame(pool, full); }, [&] { return ok; });

  parked_delete(pool);
  text::atlas_drop_texture(&s->rt.atlas);
  heap_delete(s);
  heap_delete(gb);
}

// Implementation files last (unity build).
#include "unity_ui.inc"

// Direct raster work, excluding the unrelated full-frame canvas clear: a thin
// three-sided outline must visit perimeter pixels, never its entire padding box.
BENCH(raster_asymmetric_border) {
  constexpr i32 w = 1024, h = 768;
  Array<u32> pixels;
  pixels.resize(w * h);
  gpu::Target target = {pixels.data, w, {0, 0, w, h}};
  gpu::Clip clip = {{0, 0, w, h}};
  gpu::Quad q = {.x1 = w, .y1 = h, .u0 = 16, .v0 = 16, .u1 = 16, .color = rgb(0xFF0000),
                 .radius = {0, 96, 96, 0}, .border = 7, .kind = gpu::QuadBorder};
  gpu::Rasterizer raster = {};
  u64 samples = raster.border(target, q, clip);
  IW_CHECK(samples >= 2 * w + h - 24 && samples < 2 * (2 * w + h));
  b.metric("edge_samples", (f64)samples, "px");
  b.run([&] { keep(raster.border(target, q, clip)); });
}

namespace {

void canvas_fill(gpu::Backend* gb, u32 v) {
  gpu::CpuBackend* b = static_cast<gpu::CpuBackend*>(gb);
  for (i32 i = 0; i < b->stride * b->alloc.y; i++) b->px[i] = v;
}

// Workers 1..n wait for a new generation, raster their bands, count down and park again.
struct HandRasterPool {
  gpu::CpuBackend* b = nullptr;
  Mutex m;
  CondVar wake, done;
  u32 gen = 0, pending = 0;
  bool quit = false;
  u32 n = 0;
  Thread* threads[gpu::kMaxRasterThreads] = {};
};

void hand_raster_bands(gpu::CpuBackend* b, u32 first) {
  for (u32 band = first; band < b->bands.len; band += b->workers) b->run_band(band);
}

void parked_worker(HandRasterPool* p, u32 t) {
  u32 seen = 0;
  for (;;) {
    mutex_lock(&p->m);
    while (p->gen == seen && !p->quit) cond_wait(&p->wake, &p->m);
    seen = p->gen;
    bool quit = p->quit;
    mutex_unlock(&p->m);
    if (quit) return;
    if (t < p->b->workers) hand_raster_bands(p->b, t);
    mutex_lock(&p->m);
    if (--p->pending == 0) cond_wake_one(&p->done);
    mutex_unlock(&p->m);
  }
}

HandRasterPool* parked_new(gpu::Backend* gb) {
  HandRasterPool* p = heap_new<HandRasterPool>();
  p->b = static_cast<gpu::CpuBackend*>(gb);
  p->n = p->b->threads;
  for (u32 t = 1; t < p->n; t++) {
    struct Job {
      HandRasterPool* p;
      u32 t;
      void operator()() const { parked_worker(p, t); }
    };
    p->threads[t] = thread_start(Job{p, t}, "tax raster");
  }
  return p;
}

void parked_delete(HandRasterPool* p) {
  mutex_lock(&p->m);
  p->quit = true;
  cond_wake_all(&p->wake);
  mutex_unlock(&p->m);
  for (u32 t = 1; t < p->n; t++) thread_join(p->threads[t]);
  heap_delete(p);
}

// CpuBackend::render (gpu_cpu.cpp) using the independent hand-written dispatcher.
// Offscreen: no present, and the stats are left out.
void parked_frame(HandRasterPool* p, const gpu::DrawList& dl) {
  gpu::CpuBackend* b = p->b;
  u64 t0 = time_ns();
  RectI rects[gpu::kMaxDamageRects + 1];
  u32 n = gpu::merge_damage(dl.damage.slice(), {0, 0, b->size.x, b->size.y}, rects, gpu::kMaxDamageRects);
  if (n == 0) return;
  b->move_pixels(dl.move);
  b->clear_color = gpu::premultiply(dl.clear);
  b->raster.gradients = dl.gradients.data;
  b->raster.gradient_count = dl.gradients.len;
  u64 damage_px = 0;
  for (u32 i = 0; i < n; i++) damage_px += (u64)rects[i].area();
  gpu::plan_frame(dl, rects, n, &b->plan);
  b->layers.trim(*b, t0);
  b->frame = &dl;
  b->split(damage_px, t0);
  if (b->workers > 1) {
    mutex_lock(&p->m);
    p->pending = p->n - 1;
    p->gen++;
    cond_wake_all(&p->wake);
    mutex_unlock(&p->m);
  }
  hand_raster_bands(b, 0);
  if (b->workers > 1) {
    mutex_lock(&p->m);
    while (p->pending) cond_wait(&p->done, &p->m);
    mutex_unlock(&p->m);
  }
  for (u32 li : b->band_layers)
    if (li != gpu::kNoLayer) b->layers.release(li);
  b->frame = nullptr;
}

}  // namespace
