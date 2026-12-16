#pragma once
// Offscreen rendering for tests: a backend's canvas and pixel comparisons (defined in test_gpu.cpp), for
// the GPU tests and the paint tests (tests_ui.cpp): test_gpu::Canvas cpu(64, 32); cpu.render(dl);
#include "test.h"
#include "gpu/gpu.h"

namespace iw::test_gpu {

// A backend's offscreen canvas. Takes ownership of the backend.
struct Canvas {
  gpu::Backend* backend;
  i32 w, h;
  Array<u8> px;  // RGBA8 after each render
  Canvas(gpu::Backend* b, i32 w_, i32 h_) : backend(b), w(w_), h(h_) {
    backend->resize({w, h});
    px.resize((u32)(w * h * 4));
  }
  Canvas(i32 w_, i32 h_, bool reference = false)
      : Canvas(gpu::create_cpu_backend(nullptr, {.reference = reference}), w_, h_) {}
  ~Canvas() { heap_delete(backend); }
  Canvas(const Canvas&) = delete;
  Canvas& operator=(const Canvas&) = delete;
  // Without damage the whole canvas is redrawn.
  void render(gpu::DrawList& dl) {
    if (dl.damage.empty()) dl.damage.push({0, 0, w, h});
    backend->render(dl);
    IW_CHECK(backend->read_pixels({0, 0, w, h}, px.data));
  }
  Color at(i32 x, i32 y) const {
    const u8* p = &px[(u32)((y * w + x) * 4)];
    return {p[0], p[1], p[2], p[3]};
  }
};

struct Diff {
  u32 over = 0;   // pixels with a channel off by more than the tolerance
  u32 worst = 0;  // largest channel difference
  i32 x = 0, y = 0;
};

// Pixels of a and b (same size) whose channels differ by more than tolerance; region: only there.
Diff compare_region(const Canvas& a, const Canvas& b, RectI region, u32 tolerance);
Diff compare(const Canvas& a, const Canvas& b, u32 tolerance);
// Every GPU backend this machine has, offscreen (at most cap). The caller deletes them.
u32 gpu_backends(gpu::Backend** out, u32 cap);

}  // namespace iw::test_gpu
