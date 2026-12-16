#pragma once
#include "ui/runtime.h"

namespace gallery {
using namespace iw;

// Every declared case is reported, even if its driver never reached a measured frame.
enum class BenchWork { EveryFrame, AllowSomeEmpty, Unavailable };

inline int bench_exit(bool written, bool idle, u64 quiet_frames, bool semantic_error) {
  if (!written || !idle || semantic_error) return 2;
  return quiet_frames ? 1 : 0;
}

struct Series {
 private:
  friend struct BenchCases;
  Series(const char* name, BenchWork work) : name(name), work(work) {}

 public:
  const char* name;
  BenchWork work;
  u32 empty_frames = 0;
  u32 checked_frames = 0;
  const char* missed_effect = nullptr;
  Array<f64> total, render, style, layout, paint, paint_update, paint_emit, visited, submit, finish, gpu, damage_kpx, quads,
      restyled, laid_out, repainted;

  void record_work(u32 styles, u64 layouts, u32 paints) {
    restyled.push(styles);
    laid_out.push((f64)layouts);
    repainted.push(paints);
    if (!styles && !layouts && !paints) empty_frames++;
  }
  void check_work(String& errors) const {
    u32 frames = restyled.len;
    if (work == BenchWork::Unavailable && !frames) return;
    if (missed_effect) errors.appendf("case %s: %s\n", name, missed_effect);
    if (checked_frames != frames) errors.appendf("case %s: missing interaction check after a measured frame\n", name);
    if (empty_frames == frames)
      errors.appendf("case %s did no work (frames: %u); check the scripted target and input\n", name, frames);
    else if (empty_frames && work != BenchWork::AllowSomeEmpty)
      errors.appendf("case %s did no work in %u of %u measured frames; check the scripted target and input\n",
                     name, empty_frames, frames);
  }
  void observe(bool matched, const char* why) {
    if (!matched && !missed_effect) missed_effect = why;
    if (restyled.len == checked_frames + 1) checked_frames++;
  }
};

struct BenchDevice {
  bool replaced = false;
  // surface is the window's own slot: a close answered while finish waits (a render thread's wait
  // answers the window's messages) clears it and frees the surface with its backend, and ends the
  // series' frames.
  template<typename Surface, typename Check>
  void finish_frame(Surface*& surface, Check check, Series* s, const ui::FrameStats& f, f64 resize_ms) {
    check(surface);
    if (replaced) return;
    auto* backend = surface->backend;
    u64 t = time_ns();
    backend->finish();
    f64 finish = ms_since(t);
    if (!s || !surface) return;
    s->total.push(f.total_ms + resize_ms);
    s->render.push(f.render_ms);
    s->style.push(f.style_ms);
    s->layout.push(f.layout_ms);
    s->paint.push(f.paint_ms);
    s->paint_update.push(f.paint.update_ms);
    s->paint_emit.push(f.paint.emit_ms);
    s->visited.push(f.paint.visited);
    s->submit.push(f.gpu_ms);
    s->finish.push(finish);
    f64 gpu_ms = backend->stats().gpu_ms;
    if (gpu_ms >= 0) s->gpu.push(gpu_ms);
    s->damage_kpx.push((f64)f.paint.damage_px * 1e-3);
    s->quads.push(f.paint.quads);
    s->record_work(f.style.changed, f.layout.runs, f.paint.updated);
  }
};

struct BenchCases {
  Array<Series*> all;
  ~BenchCases() {
    for (Series* s : all) heap_delete(s);
  }

  Series& add(const char* name, BenchWork work = BenchWork::EveryFrame) {
    Series* s = IW_NEW(heap_alloc(sizeof(Series))) Series(name, work);
    all.push(s);
    return *s;
  }
};
}  // namespace gallery
