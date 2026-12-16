#pragma once
// The overhead suite: the UI stack against the direct path for one scene (bench_overhead_<scene>).
// For each interaction the UI path is the whole thing an app pays for a frame (the input event, then
// render, styles, layout and paint on the headless runtime); the direct path emits the same draw list
// from precomputed quads (scenes.h: emit_direct), the least CPU work a renderer can do for that
// frame. Both feed the same backend, measured once on the recorded draw lists (the platform's GPU
// backend offscreen: Direct3D 11, Metal or OpenGL; the CPU rasterizer without a GPU).
//
// Each case reports, beside the UI path's time per frame (the harness's numbers) and its stage
// counters (restyled, paint_updated...):
//   stage_*_ns         the stages per frame (total, render, style, layout, paint), from frames run
//                      after the measured ones with RuntimeOptions::stage_times (its clock reads
//                      would add 5 to 15% to a hover frame); the first frame case counts them in
//                      its iterations (render_ns...)
//   direct_ns          the direct path per frame
//   overhead_x         UI CPU / direct CPU: how far the abstraction is from drawing directly
//   submit_ns          the backend's render() call (CPU: upload and command submission)
//   gpu_frame_ns       render() then finish(): until the GPU drew it (offscreen, no present)
//   end_to_end_x       (UI CPU + submit) / (direct CPU + submit): the factor the user feels
//   identical          1 when the direct path's draw list equals the UI's byte for byte
// The first frame case also reports memory: bytes per element (the UI's own accounting and the
// process's private bytes) against bytes per quad of the draw list.
#include "harness.h"
#include "scenes.h"
#include "text/text_layout.h"

namespace iw::bench {

enum class Interaction : u8 { Hover, Focus, Scroll, Text, Theme, Resize };

// The platform's GPU backend, offscreen, created on first use (the CPU rasterizer without one).
inline gpu::Backend* overhead_backend() {
  static gpu::Backend* backend = nullptr;
  static bool tried = false;
  if (tried) return backend;
  tried = true;
  String err;
#if IW_OS_WINDOWS
  gpu::D3D11Device* d = gpu::d3d11_create_device({.debug = false}, &err);
  backend = d ? gpu::create_d3d11_backend(d, nullptr, &err) : nullptr;
#elif IW_OS_MACOS
  backend = gpu::create_metal_backend(nullptr, &err);
#else
  backend = gpu::create_gl_backend(nullptr, {.debug = false}, &err);
#endif
  if (!backend) {
    printf("    no GPU backend (%s): the CPU rasterizer stands in\n", err.c_str());
    backend = gpu::create_cpu_backend(nullptr);
  }
  backend->set_vsync(false);
  return backend;
}

// One recorded frame on the backend, alternating two frames: render() timed alone (submit), then
// finish() (GPU done). Glyph quads of a headless frame name no texture: the atlas is uploaded and
// the batches given its texture.
inline void measure_backend(Bench& b, Runtime& rt, V2 viewport, RecordedFrame* frames, u32 nframes) {
  gpu::Backend* gb = overhead_backend();
  gb->resize({(i32)viewport.x, (i32)viewport.y});
  text::atlas_drop_texture(&rt.atlas);
  text::atlas_upload(&rt.atlas, gb);
  gpu::DrawList* lists = (gpu::DrawList*)heap_alloc(sizeof(gpu::DrawList) * nframes);
  for (u32 i = 0; i < nframes; i++) {
    IW_NEW(&lists[i]) gpu::DrawList();
    emit_direct(lists[i], frames[i]);
    for (gpu::Batch& bt : lists[i].batches)
      if (!bt.gray) bt.gray = rt.atlas.texture;
  }
  // The first frame of a fresh canvas draws everything: start from a full frame.
  {
    gpu::DrawList full;
    emit_direct(full, frames[0]);
    full.damage.clear();
    full.damage.push({0, 0, (i32)viewport.x, (i32)viewport.y});
    for (gpu::Batch& bt : full.batches)
      if (!bt.gray) bt.gray = rt.atlas.texture;
    gb->render(full);
    gb->finish();
  }
  u32 k = 0;
  f64 submit_sum = 0;
  u64 calls = 0;
  Stats frame = b.measure([&] {
    u64 t0 = time_ns();
    gb->render(lists[k++ % nframes]);
    submit_sum += (f64)(time_ns() - t0);
    calls++;
    gb->finish();
  });
  if (calls) b.metric("submit_ns", submit_sum / (f64)calls, "ns");
  b.metric("gpu_frame_ns", frame.median, "ns");
  for (u32 i = 0; i < nframes; i++) lists[i].~DrawList();
  heap_free(lists);
  text::atlas_drop_texture(&rt.atlas);  // the texture belongs to that backend
}

inline void interact(Scene* s, Interaction it) {
  switch (it) {
    case Interaction::Hover: s->hover(); break;
    case Interaction::Focus: s->focus(); break;
    case Interaction::Scroll: s->scroll(); break;
    case Interaction::Text: s->text(); break;
    case Interaction::Theme: s->theme(); break;
    case Interaction::Resize: s->resize(); break;
  }
}

inline void report_overhead(Bench& b, Stats direct, bool identical) {
  f64 ui = b.stats.median;
  b.metric("direct_ns", direct.median, "ns");
  b.metric("identical", identical ? 1 : 0);
  if (direct.median > 0) b.metric("overhead_x", ui / direct.median, "x");
}

inline void report_end_to_end(Bench& b, Stats direct) {
  f64 submit = 0;
  for (u32 i = 0; i < b.metric_keys.len; i++)
    if (strcmp(b.metric_keys[i], "submit_ns") == 0) submit = b.metric_values[i];
  if (direct.median + submit > 0) b.metric("end_to_end_x", (b.stats.median + submit) / (direct.median + submit), "x");
}

// The stage times of an interaction (stage_*_ns metrics, means), from frames timed apart from the
// measured ones. stage_total_ns is the whole interaction, as the measured iterations time it;
// stage_input_ns what ran before its frame (the input handling: the Tab walk, a hover hit test).
inline void stage_metrics(Bench& b, Scene* s, Interaction it) {
  constexpr u32 kFrames = 32;
  s->rt.options.stage_times = true;
  f64 total = 0, frame = 0, render = 0, style = 0, layout = 0, paint = 0;
  for (u32 i = 0; i < kFrames; i++) {
    u64 t0 = time_ns();
    interact(s, it);
    total += (f64)(time_ns() - t0) * 1e-6;
    const FrameStats& f = s->rt.stats;
    frame += f.total_ms;
    render += f.render_ms;
    style += f.style_ms;
    layout += f.layout_ms;
    paint += f.paint_ms;
  }
  s->rt.options.stage_times = false;
  f64 k = 1e6 / kFrames;
  b.metric("stage_total_ns", total * k, "ns");
  b.metric("stage_input_ns", max(total - frame, 0.0) * k, "ns");
  b.metric("stage_render_ns", render * k, "ns");
  b.metric("stage_style_ns", style * k, "ns");
  b.metric("stage_layout_ns", layout * k, "ns");
  b.metric("stage_paint_ns", paint * k, "ns");
}

// An interaction, frame after frame (two states alternating).
inline void overhead_interaction(Bench& b, SceneKind kind, Interaction it) {
  Scene* s = heap_new<Scene>(kind);
  s->settle();
  for (u32 i = 0; i < 4; i++) interact(s, it);  // both states seen, their styles and glyphs cached
  // The two frames the iterations alternate between, recorded; the next two must repeat them.
  RecordedFrame frames[2];
  for (RecordedFrame& f : frames) {
    interact(s, it);
    record_frame(&f, s->rt.dl);
  }
  bool deterministic = true;
  for (RecordedFrame& f : frames) {
    interact(s, it);
    deterministic &= same_frame(s->rt.dl, f);
  }
  b.metric("elements", s->elements());
  f32 scroll_y = 0;
  Element* focus_before = nullptr;
  b.run(steps([&] {
    if (it == Interaction::Scroll) scroll_y = s->scroller()->scroll().y;
    focus_before = s->rt.doc.focus;
  }, [&] { interact(s, it); }, [&] {
    switch (it) {
      case Interaction::Hover:
        b.require_work(!!(s->hover_target()->state & StateHover) == s->hovered, "expected hover target did not change");
        break;
      case Interaction::Focus:
        b.require_work(s->rt.doc.focus && s->rt.doc.focus != focus_before && (s->rt.doc.focus->state & StateFocusVisible),
                       "Tab did not move keyboard focus");
        break;
      case Interaction::Scroll:
        b.require_work(s->scrolled ? s->scroller()->scroll().y > scroll_y : s->scroller()->scroll().y < scroll_y,
                       "wheel did not change the intended scroll offset");
        break;
      case Interaction::Text: b.require_work(s->rt.stats.text_sets != 0, "ticker text did not change"); break;
      case Interaction::Theme:
        b.require_work(s->rt.doc.root->classes == (s->dark ? kSceneDark : kSceneLight), "theme classes did not change");
        break;
      case Interaction::Resize:
        b.require_work(s->rt.doc.viewport.x == (s->wide ? s->viewport.x : s->viewport.x - 360), "viewport did not resize");
        break;
    }
    count_frame(b, s->rt.stats);
  }));
  stage_metrics(b, s, it);
  // The direct path: the same two frames from their recorded quads.
  gpu::DrawList dl;
  u32 k = 0;
  Stats direct = b.measure([&] { emit_direct(dl, frames[k++ & 1]); });
  emit_direct(dl, frames[0]);
  report_overhead(b, direct, same_frame(dl, frames[0]) && deterministic);
  b.metric("frame_quads", (frames[0].quads.len + frames[1].quads.len) * 0.5);
  measure_backend(b, s->rt, s->viewport, frames, 2);
  report_end_to_end(b, direct);
  heap_delete(s);
}

// The first frame: mount and the first full frame of a new runtime (styles, layout and text of every
// element; the process's class, style and glyph caches are warm after the first iteration: the very
// first one, process-cold, is reported apart), against emitting the whole frame's quads.
inline void overhead_first_frame(Bench& b, SceneKind kind) {
  // Process-cold: the first mount and frame of this process (class compilation, interning, font
  // loading and glyph rasterization included).
  u64 mem0 = private_bytes();
  u64 t0 = time_ns();
  Scene* s = heap_new<Scene>(kind);
  s->frame();
  b.metric("cold_first_frame_ms", ms_since(t0), "ms");
  s->settle();
  u64 mem1 = private_bytes();
  RecordedFrame frame;
  s->rt.repaint();
  s->frame();
  record_frame(&frame, s->rt.dl);
  // Memory: the UI's accounting per element against the draw list's bytes per quad.
  MemoryStats ms = s->rt.ui.memory();
  StyleMemoryStats sm = style_memory_stats();
  u32 n = max(1u, ms.elements);
  b.metric("elements", ms.elements);
  b.metric("quads", frame.quads.len);
  b.metric("element_size", sizeof(Element), "bytes");
  b.metric("style_size", sizeof(Style), "bytes");
  b.metric("tree_bytes_per_element", (f64)ms.pool_bytes / n, "bytes");
  b.metric("style_bytes_per_element", (f64)sm.bytes / n, "bytes");
  b.metric("layout_cache_bytes_per_element", (f64)sizeof_layout_cache(), "bytes");
  b.metric("paint_cache_bytes_per_element", (f64)sizeof(PaintCache), "bytes");
  b.metric("private_bytes_per_element", (f64)(mem1 - mem0) / n, "bytes");
  b.metric("quad_bytes", sizeof(gpu::Quad), "bytes");
  b.metric("quads_per_element", (f64)frame.quads.len / n);
  heap_delete(s);
  Scene* f = nullptr;
  u64 a = 0;
  b.run(steps([&] { a = time_ns(); }, [&] {
    f = heap_new<Scene>(kind);
    f->rt.options.stage_times = true;  // milliseconds a frame: the clock reads do not show
    f->frame();
  }, [&] {
    b.require_work(f->rt.stats.render.created && f->rt.stats.paint.quads, "first frame did not mount and paint the scene");
    b.count("first_frame_ns", (f64)(time_ns() - a));
    count_frame(b, f->rt.stats);
    heap_delete(f);
  }));
  gpu::DrawList dl;
  Stats direct = b.measure([&] { emit_direct(dl, frame); });
  emit_direct(dl, frame);
  report_overhead(b, direct, same_frame(dl, frame));
  Scene* r = heap_new<Scene>(kind);
  r->settle();
  measure_backend(b, r->rt, r->viewport, &frame, 1);
  report_end_to_end(b, direct);
  heap_delete(r);
}

}  // namespace iw::bench

// The cases of one scene's overhead executable.
#define IW_OVERHEAD_CASES(scene, kind) \
  BENCH(overhead_##scene##_first_frame) { overhead_first_frame(b, kind); } \
  BENCH(overhead_##scene##_hover) { overhead_interaction(b, kind, Interaction::Hover); } \
  BENCH(overhead_##scene##_scroll) { overhead_interaction(b, kind, Interaction::Scroll); } \
  BENCH(overhead_##scene##_text) { overhead_interaction(b, kind, Interaction::Text); } \
  BENCH(overhead_##scene##_theme) { overhead_interaction(b, kind, Interaction::Theme); } \
  BENCH(overhead_##scene##_resize) { overhead_interaction(b, kind, Interaction::Resize); }
