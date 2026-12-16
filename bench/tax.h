#pragma once
// The abstraction tax suite (bench/tax_*.cpp, issue #158): each abstraction the library offers
// against the same result written by hand against the layer below it, by a strong engineer who
// knows exactly what the frame needs. Both sides run in alternating samples (Bench::pair) and
// must produce the same output: identical draw lists byte for byte (same quads, batches, clips,
// damage and clear color: the same pixels on every backend), identical styles or identical
// values. A case reports, beside the abstraction's own numbers:
//   tax_x            abstraction / hand (median per iteration; tax_p10 and tax_p90: its spread)
//   hand_ns          the hand-written side per iteration
//   extra_allocs     calling-thread heap allocations per iteration the abstraction adds (workers excluded)
//   abs_bytes, hand_bytes   memory each side keeps for the workload (where it applies)
//   identical        1 when both sides produced the same output
// The target of every case is tax_x <= 1.05 with the same bytes, no extra allocations and the
// same pixels (#158); tools/perf.ps1 prints the table and fails above -TaxThreshold.
#include "harness.h"
#include "scenes.h"

namespace iw::bench {

template<typename T> bool same_array(const Array<T>& a, const Array<T>& b) {
  return a.len == b.len && (a.len == 0 || memcmp(a.data, b.data, a.len * sizeof(T)) == 0);
}

// Batches field by field (their tail padding is not initialized).
inline bool same_batch(const gpu::Batch& a, const gpu::Batch& b) {
  return a.first == b.first && a.gray == b.gray && a.image == b.image && a.needs == b.needs;
}
inline bool same_batches(const Array<gpu::Batch>& a, const Array<gpu::Batch>& b) {
  if (a.len != b.len) return false;
  for (u32 i = 0; i < a.len; i++)
    if (!same_batch(a[i], b[i])) return false;
  return true;
}

inline void print_quad(const char* side, u32 i, const gpu::Quad& q) {
  printf("    %s quad %u: kind %u (%.2f %.2f %.2f %.2f) uv (%u %u %u %u) color %02x%02x%02x%02x border %u/%02x%02x%02x%02x "
         "radius %u %u %u %u soft %u clip %u\n",
         side, i, q.kind, q.x0, q.y0, q.x1, q.y1, q.u0, q.v0, q.u1, q.v1, q.color.r, q.color.g, q.color.b, q.color.a, q.border,
         q.border_color.r, q.border_color.g, q.border_color.b, q.border_color.a, q.radius[0], q.radius[1], q.radius[2],
         q.radius[3], q.softness, q.clip);
}

// Byte-equal draw lists; with report, prints the first difference (the hand side's bug to fix).
inline bool same_draw_list(const gpu::DrawList& a, const gpu::DrawList& h, bool report = true) {
  bool ok = true;
  if (!same_array(a.quads, h.quads)) {
    ok = false;
    if (report) {
      printf("    quads differ: %u (abstraction) vs %u (hand)\n", a.quads.len, h.quads.len);
      for (u32 i = 0; i < max(a.quads.len, h.quads.len); i++) {
        if (i < a.quads.len && i < h.quads.len && memcmp(&a.quads[i], &h.quads[i], sizeof(gpu::Quad)) == 0) continue;
        if (i < a.quads.len) print_quad("abs ", i, a.quads[i]);
        if (i < h.quads.len) print_quad("hand", i, h.quads[i]);
        break;
      }
    }
  }
  if (!same_batches(a.batches, h.batches)) {
    ok = false;
    if (report) {
      printf("    batches differ: %u vs %u\n", a.batches.len, h.batches.len);
      for (u32 i = 0; i < min(a.batches.len, h.batches.len); i++)
        if (!same_batch(a.batches[i], h.batches[i]))
          printf("    batch %u: first %u/%u gray %u/%u image %u/%u needs %u/%u\n", i, a.batches[i].first, h.batches[i].first,
                 a.batches[i].gray, h.batches[i].gray, a.batches[i].image, h.batches[i].image, a.batches[i].needs,
                 h.batches[i].needs);
    }
  }
  if (!same_array(a.clips, h.clips)) {
    ok = false;
    if (report) {
      printf("    clips differ: %u vs %u\n", a.clips.len, h.clips.len);
      for (u32 i = 0; i < a.clips.len; i++) {
        const gpu::Clip& c = a.clips[i];
        printf("    abs  clip %u: (%.2f %.2f %.2f %.2f) r %.2f\n", i, c.rect.x0, c.rect.y0, c.rect.x1, c.rect.y1, c.radius[0]);
      }
      for (u32 i = 0; i < h.clips.len; i++) {
        const gpu::Clip& c = h.clips[i];
        printf("    hand clip %u: (%.2f %.2f %.2f %.2f) r %.2f\n", i, c.rect.x0, c.rect.y0, c.rect.x1, c.rect.y1, c.radius[0]);
      }
    }
  }
  if (!same_array(a.damage, h.damage)) {
    ok = false;
    if (report) {
      printf("    damage differs: %u vs %u\n", a.damage.len, h.damage.len);
      for (const RectI& r : a.damage) printf("    abs  damage (%d %d %d %d)\n", r.x0, r.y0, r.x1, r.y1);
      for (const RectI& r : h.damage) printf("    hand damage (%d %d %d %d)\n", r.x0, r.y0, r.x1, r.y1);
    }
  }
  if (!same_array(a.gradients, h.gradients) || !same_array(a.layers, h.layers)) {
    ok = false;
    if (report) printf("    gradients or layers differ\n");
  }
  if (memcmp(&a.clear, &h.clear, sizeof(Color)) || a.transforms != h.transforms ||
      memcmp(&a.move, &h.move, sizeof(a.move))) {
    ok = false;
    if (report)
      printf("    clear, transforms or move differ: %02x%02x%02x%02x vs %02x%02x%02x%02x\n", a.clear.r, a.clear.g, a.clear.b,
             a.clear.a, h.clear.r, h.clear.g, h.clear.b, h.clear.a);
  }
  return ok;
}

// Heap bytes a draw list holds (its arrays' capacities).
inline u64 draw_list_bytes(const gpu::DrawList& dl) {
  return (u64)dl.quads.cap * sizeof(gpu::Quad) + (u64)dl.batches.cap * sizeof(gpu::Batch) +
         (u64)dl.clips.cap * sizeof(gpu::Clip) + (u64)dl.gradients.cap * sizeof(gpu::Gradient) +
         (u64)dl.layers.cap * sizeof(gpu::Layer) + (u64)dl.damage.cap * sizeof(RectI);
}

inline void report_bytes(Bench& b, f64 abs_bytes, f64 hand_bytes) {
  b.metric("abs_bytes", abs_bytes, "bytes");
  b.metric("hand_bytes", hand_bytes, "bytes");
  if (hand_bytes > 0) b.metric("bytes_x", abs_bytes / hand_bytes, "x");
}

// A runtime mounting one root component (frozen clock, instant animations, light theme), for the
// cases that compare two apps.
struct TaxApp {
  Runtime rt;
  explicit TaxApp(Node* (*root)(), V2 vp = {1280, 800}) : rt(Scene::options()) {
    classes_set_log_unknown(false);
    rt.resize(vp, 1);
    rt.mount(root);
    iw::ui::detail::replace_root_element_classes(rt.ui, kSceneLight);
    settle();
  }
  void frame() { rt.frame(nullptr); }
  void settle() {
    for (u32 i = 0; i < 16 && rt.pending(); i++) frame();
  }
  void send(platform::Event e) {
    e.time = kSceneClock;
    rt.input(e);
  }
};

// Both apps repaint everything: their whole draw lists compare.
inline bool same_full_frames(TaxApp* a, TaxApp* h) {
  a->rt.repaint();
  a->frame();
  h->rt.repaint();
  h->frame();
  return same_draw_list(a->rt.dl, h->rt.dl);
}

}  // namespace iw::bench
