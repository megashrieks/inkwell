#pragma once
// GPU backend benchmarks (bench_gpu_quads, bench_gpu_shadows, bench_gpu_text): one draw list of a
// 1920 x 1080 frame, fully damaged, rendered by each backend of this machine offscreen, then finish()
// (the GPU drew it). Reported: the time per frame until the GPU is done, the CPU time of render()
// (upload and submission: submit_ns) and the GPU's own time when the backend measures it (gpu_ns).
// Backends: Direct3D 11 on each adapter (Windows: d3d11_0 is the default adapter, d3d11_1 the next
// one of a hybrid laptop), WARP, OpenGL, Metal, and the CPU rasterizer.
#include "harness.h"
#include "gpu/gpu.h"

#include <stdlib.h>

namespace iw::bench {

enum class GpuScene { Rects, TurnedRects, SmallRects, Shadows, BigShadows, Rings, Glyphs };
enum class GpuKind { D3D11Default, D3D11Second, Warp, OpenGL, Metal, Cpu };

// Rotation by deg degrees (clockwise on screen: y points down) around c.
inline gfx::Xform gpu_bench_rotation(V2 c, f32 deg) {
  f32 r = deg * (3.14159265f / 180.0f), cs = cosf(r), sn = sinf(r);
  return {cs, sn, -sn, cs, c.x - (cs * c.x - sn * c.y), c.y - (sn * c.x + cs * c.y)};
}

// The grid of 10k boxes (100 x 100, overlapping) of the rect and shadow scenes.
inline Rect gpu_bench_box(u32 i) {
  f32 x = (f32)(i % 100) * 19.2f, y = (f32)(i / 100) * 10.8f;
  return {x, y, x + 48, y + 24};
}

inline void gpu_bench_build(gpu::DrawList& dl, GpuScene s, gpu::Texture atlas) {
  dl.reset();
  dl.clear = rgb(0xF4F4F5);
  dl.damage.push({0, 0, 1920, 1080});
  if (s == GpuScene::SmallRects) {  // the spike's scene: 100k translucent rounded rects, 6 to 30 px
    Rng rng;
    for (u32 i = 0; i < 100000; i++) {
      f32 x = rng.unit() * 1920, y = rng.unit() * 1080, w = rng.range(6, 30), h = w * rng.range(0.5f, 2);
      f32 alpha = rng.range(0.55f, 1), radius = rng.range(0, 0.5f) * min(w, h);
      dl.rounded({x, y, x + w, y + h}, with_alpha(rgb(0x5B8DEF), alpha), radius);
    }
    return;
  }
  if (s == GpuScene::Glyphs) {  // a screen of text: 30k 1:1 glyph quads at whole pixels
    for (u32 i = 0; i < 30000; i++) {
      f32 x = floorf((f32)(i % 200) * 9.5f), y = (f32)(i / 200) * 7;
      i32 u = (i32)(i * 9 % 248);
      dl.glyph({x, y, x + 8, y + 12}, {u, 0, u + 8, 12}, rgb(0x18181B), atlas);
    }
    return;
  }
  for (u32 i = 0; i < 10000; i++) {
    Rect r = gpu_bench_box(i);
    dl.clip = 0;
    switch (s) {
      case GpuScene::Rects:
      case GpuScene::TurnedRects: {
        if (s == GpuScene::TurnedRects)
          dl.clip = dl.add_transform(gpu_bench_rotation({(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f}, (f32)(i * 7 % 360)));
        gpu::Quad& q = dl.rounded(r, rgb(0xFFFFFF), 6);
        q.border = gpu::fx(1);
        q.border_color = rgb(0xE4E4E7);
        break;
      }
      case GpuScene::Shadows: dl.shadow(r, 6, {0, 4}, 6, -1, rgba(0x0000001A)); break;
      case GpuScene::BigShadows: dl.shadow(r, 6, {0, 20}, 25, -5, rgba(0x0000001A)); break;
      case GpuScene::Rings: dl.shadow(r, 6, {0, 0}, 0, 3, rgba(0x3B82F680)); break;
      default: break;
    }
  }
}

inline gpu::Backend* gpu_bench_backend(GpuKind k, String* why) {
  gpu::Backend* b = nullptr;
  String err;
  switch (k) {
    case GpuKind::D3D11Default:
    case GpuKind::D3D11Second:
    case GpuKind::Warp: {
#if IW_OS_WINDOWS
      gpu::D3D11Options o = {.debug = false, .warp = k == GpuKind::Warp, .adapter = k == GpuKind::D3D11Second ? 1 : -1};
      if (gpu::D3D11Device* d = gpu::d3d11_create_device(o, &err)) b = gpu::create_d3d11_backend(d, nullptr, &err);
      if (b && k != GpuKind::Warp && find(b->device(), Str("Basic Render")) >= 0) {
        heap_delete(b);
        b = nullptr;
        err.clear();
        err.append("only the software adapter");
      }
#else
      err.append("Direct3D 11 is Windows only");
#endif
      break;
    }
    case GpuKind::OpenGL:
#if IW_OS_MACOS
      err.append("OpenGL is not built on macOS");
#else
      b = gpu::create_gl_backend(nullptr, {.debug = false}, &err);
#endif
      break;
    case GpuKind::Metal:
#if IW_OS_MACOS
      b = gpu::create_metal_backend(nullptr, &err);
#else
      err.append("Metal is macOS only");
#endif
      break;
    case GpuKind::Cpu: b = gpu::create_cpu_backend(nullptr); break;
  }
  if (!b) why->append(err.str());
  return b;
}

inline void gpu_bench(Bench& b, GpuScene scene, GpuKind kind) {
  // The software rasterizers take from a tenth of a second (WARP, 10k shadows) to 16 s (the CPU
  // rasterizer, 10k big shadows) per frame here: they run the scenes a first frame looks like
  // (rects, glyphs) unless IW_BENCH_SOFTWARE is set, so a full pass stays within minutes.
  bool software = kind == GpuKind::Warp || kind == GpuKind::Cpu;
  if (software && scene != GpuScene::Rects && scene != GpuScene::Glyphs && !getenv("IW_BENCH_SOFTWARE")) {
    b.skip("software rasterizer: rects and glyphs only (set IW_BENCH_SOFTWARE for every scene)");
    return;
  }
  static String why;
  why.clear();
  gpu::Backend* g = gpu_bench_backend(kind, &why);
  if (!g) {
    b.skip(why.c_str());
    return;
  }
  g->resize({1920, 1080});
  g->set_vsync(false);
  u8 coverage[256 * 16];
  for (u32 i = 0; i < IW_COUNT(coverage); i++) coverage[i] = (u8)(i * 37 % 251);
  gpu::Texture atlas = g->texture_create(256, 16, gpu::TexFormat::R8);
  g->texture_update(atlas, {0, 0, 256, 16}, coverage, 256);
  gpu::DrawList dl;
  gpu_bench_build(dl, scene, atlas);
  b.metric("quads", dl.quads.len);
  g->render(dl);
  g->finish();
  b.run([&] {
    u64 t0 = time_ns();
    g->render(dl);
    b.count("submit_ns", (f64)(time_ns() - t0));
    g->finish();
    if (g->stats().gpu_ms >= 0) b.count("gpu_ns", g->stats().gpu_ms * 1e6);
  });
  b.metric("device_lost", g->device_lost() ? 1 : 0);
  printf("    %.*s: %.*s\n", (int)g->name().len(), g->name().ptr, (int)g->device().len(), g->device().ptr);
  g->texture_destroy(atlas);
  heap_delete(g);
}

}  // namespace iw::bench

// The cases of one scene on every backend kind (those this machine lacks are skipped).
#define IW_GPU_CASES(name, scene) \
  BENCH(gpu_##name##_d3d11_0) { gpu_bench(b, scene, GpuKind::D3D11Default); } \
  BENCH(gpu_##name##_d3d11_1) { gpu_bench(b, scene, GpuKind::D3D11Second); } \
  BENCH(gpu_##name##_warp) { gpu_bench(b, scene, GpuKind::Warp); } \
  BENCH(gpu_##name##_gl) { gpu_bench(b, scene, GpuKind::OpenGL); } \
  BENCH(gpu_##name##_metal) { gpu_bench(b, scene, GpuKind::Metal); } \
  BENCH(gpu_##name##_cpu) { gpu_bench(b, scene, GpuKind::Cpu); }
