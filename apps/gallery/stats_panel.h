#pragma once
// Live numbers in a corner: what the last frame cost (style, layout, paint, render), what it drew
// (quads, damage) and the process memory: private resident (Task Manager's "Memory"), commit, and
// the GPU memory the driver charges (refreshed twice a second). They come in at the start of each frame
// (Runtime::on_frame_start) and render in that frame, so the panel never asks for frames: an idle
// window stays idle, and the numbers describe the frame before the one that shows them.
#include "section.h"
#include "platform/private_memory_fields.h"
#include "ui/app_window.h"

#include <stdio.h>

namespace gallery {

struct StatsPanelProps {
  AppWindow* app = nullptr;
  bool operator==(const StatsPanelProps&) const = default;
};

struct FrameSnapshot {
  FrameStats frame;
  gpu::Stats gpu;     // the backend's last render
  u64 private_bytes = 0;
  u64 private_resident = 0;
  platform::detail::PrivateMemoryFields memory_fields;
  u64 gpu_bytes = 0;          // gpu::Backend::memory(): local + non-local
  Str backend;        // the backend's name, valid while it draws
};

inline FrameSnapshot take_snapshot(AppWindow* app) {
  static u64 gpu_at = 0, gpu_bytes = 0;  // a kernel call: at most twice a second
  FrameSnapshot s;
  s.frame = app->rt.stats;
  platform::MemoryUsage m = platform::detail::read_memory_usage(&s.memory_fields);
  s.private_bytes = m.private_bytes;
  s.private_resident = m.private_working_set;
  if (app->surface) {
    s.gpu = app->surface->backend->stats();
    s.backend = app->surface->backend->name();
    if (time_ns() - gpu_at > 500'000'000) {
      gpu::GpuMemory g = app->surface->backend->memory();
      gpu_bytes = g.local + g.non_local;
      gpu_at = time_ns();
    }
    s.gpu_bytes = gpu_bytes;
  }
  return s;
}

inline Node* StatsPanel(const StatsPanelProps& p) {
  StateHandle<FrameSnapshot> snap = use_state(FrameSnapshot{});
  use_effect([app = p.app, snap] {
    app->rt.on_frame_start = [app, snap] {
#if IW_DEBUG
      // Expiring our own outline must not update this observer and start another flash.
      auto log = app->rt.ui.render_log();
      if (log.len == 1 && log[0].function == (AnyFn)StatsPanel && !app->rt.pending()) return;
#endif
      snap.set(take_snapshot(app));
    };
    return [app] { app->rt.on_frame_start = nullptr; };
  });
  const FrameSnapshot& s = snap.get();
  const FrameStats& f = s.frame;
#if IW_DEBUG
  String renders = current_ui().format_render_log();
#endif
  return div(
      "pointer-events-none fixed right-3 bottom-3 z-30 flex flex-col gap-0.5 rounded-none border bg-background/90 px-3 "
      "py-2 font-mono text-[11px] leading-4 text-muted-foreground shadow-sm",
      txt("text-foreground", s.backend.len() ? s.backend : Str("starting")),
#if IW_DEBUG
      renders.len() ? txt("max-h-40 overflow-hidden whitespace-pre", str(renders.str())) : nullptr,
#endif
      txt("", fmt("frame %llu  total %.2f ms", (unsigned long long)f.frame, f.total_ms)),
      txt("", fmt("style %.2f  layout %.2f  paint %.2f  render %.2f", f.style_ms, f.layout_ms, f.paint_ms, f.gpu_ms)),
      txt("", fmt("quads %u  damage %u rects %.1f kpx", f.paint.quads, f.paint.damage_rects,
                         (f64)f.paint.damage_px * 1e-3)),
      txt("", fmt("restyled %u  laid out %u  repainted %u", f.style.changed, (u32)f.layout.runs, f.paint.updated)),
      txt("", fmt("animating %u  transitions %u  keyframes %u (%u off screen)", f.anim.elements, f.anim.transitions,
                         f.anim.animations, f.anim.offscreen)),
      txt("", fmt("memory %.1f MB  commit %.1f MB  gpu %.1f MB", (f64)s.private_resident / 1048576.0,
                         (f64)s.private_bytes / 1048576.0, (f64)s.gpu_bytes / 1048576.0)));
}

}  // namespace gallery
