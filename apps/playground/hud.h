#pragma once
// The perf HUD: what the last frame cost and did, from the same counters as the gallery's stats
// panel (gallery::take_snapshot: FrameStats, the backend's stats and name, the process memory) and
// the UI tree's memory, plus a graph of the last frame times. Like the gallery's panel it never
// asks for frames: Tools samples at the start of each frame something else caused (the numbers
// are the previous frame's), and the panel renders in that frame. The graph is drawn as quads over
// the panel (Tools::on_paint), so it costs no elements, styles or layout.
#include "tools.h"

namespace playground {

constexpr f32 kHudGraphMs = 33.3f;  // the graph's full height

// The panel in the bottom-right corner, left of the dock when it shows.
constexpr Str kHud =
    "pointer-events-none fixed right-3 bottom-3 z-50 flex w-80 flex-col gap-0.5 rounded-md border bg-background/90 px-3 py-2 "
    "font-mono text-[11px] leading-4 text-muted-foreground shadow-sm";
constexpr Str kHudBesideDock =
    "pointer-events-none fixed right-[24.75rem] bottom-3 z-50 flex w-80 flex-col gap-0.5 rounded-md border bg-background/90 px-3 "
    "py-2 font-mono text-[11px] leading-4 text-muted-foreground shadow-sm";

inline Str hud_memory_text(const gallery::FrameSnapshot& s) {
  const auto& fields = s.memory_fields;
  f64 resident = (f64)s.private_resident / 1048576.0, other = (f64)s.private_bytes / 1048576.0;
  if (fields.resident && fields.other) return fmt("%s %.1f MiB  %s %.1f MiB", fields.resident, resident, fields.other, other);
  if (fields.resident) return fmt("%s %.1f MiB", fields.resident, resident);
  if (fields.other) return fmt("%s %.1f MiB", fields.other, other);
  return "Process memory not sampled";
}

inline Node* PerfHud(const ToolProps& p) {
  Tools* t = p.tools;
  (void)use_signal(&t->hud_signal);
  Ref<Element*> root = use_tool_root(t);
  Ref<Element*> graph = use_ref<Element*>(nullptr);
  use_layout_effect([t, graph] {
    t->hud_graph = graph.get();
    return [t] { t->hud_graph = nullptr; };
  });
  const HudSample& s = t->sample;
  const FrameStats& f = s.snap.frame;
  const bool show_times = t->timing != StageTiming::Off;
  auto mb = [](u64 bytes) { return (f64)bytes / 1048576.0; };
  return div(
      t->dock ? kHudBesideDock : kHud,
      div("flex items-baseline justify-between gap-2", txt("truncate text-foreground", s.snap.backend.len() ? s.snap.backend : Str("starting")),
             txt("text-foreground", fmt("frame %llu", (unsigned long long)f.frame))),
      show_times ? txt("text-foreground", fmt("total %.2f ms", f.total_ms))->test_id("hud-total") : nullptr,
      txt("", f.timed ? fmt("render %.2f  style %.2f  layout %.2f", f.render_ms, f.style_ms, f.layout_ms)
                          : Str("Stage times not sampled")),
      f.timed ? txt("", fmt("paint %.2f  submit %.2f  effects %.2f", f.paint_ms, f.gpu_ms, f.effects_ms)) : nullptr,
      txt("", fmt("quads %u  damage %u rects %.1f kpx%s", f.paint.quads, f.paint.damage_rects, (f64)f.paint.damage_px * 1e-3,
                         f.paint.full ? " (full)" : "")),
      txt("", fmt("restyled %u  laid out %u  repainted %u", f.style.changed, (u32)f.layout.runs, f.paint.updated)),
      txt("", fmt("components %u  elements +%u -%u", f.render.rendered, f.render.created, f.render.removed)),
      txt("", fmt("passes %u  allocations %llu", f.passes, (unsigned long long)f.allocs)),
      txt("", fmt("shapes %u  line builds %u  glyph lookups %u", f.text_shapes, f.text_lines, f.glyph_lookups)),
      txt("", fmt("glyphs %u  texts %u%s", f.glyph_rasters, f.text_sets, f.rebuilt ? "  atlas rebuilt" : "")),
      txt("", fmt("animating %u  transitions %u  keyframes %u (%u off)", f.anim.elements, f.anim.transitions, f.anim.animations,
                         f.anim.offscreen)),
      txt("", hud_memory_text(s.snap))->test_id("hud-memory"),
      txt("", fmt("UI pools %.2f MiB  %u elements  %u components", mb(s.ui.pool_bytes), s.ui.elements, s.ui.components)),
      show_times ? div("mt-1 h-10 w-full rounded-sm border bg-muted/40")->ref(graph)->test_id("hud-graph") : nullptr)
      ->ref(root)
      ->attr(kToolAttr, "hud")
      ->role("status")
      ->aria("label", "Frame statistics")
      ->test_id("hud");
}

}  // namespace playground
