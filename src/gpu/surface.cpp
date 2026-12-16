// Surface: a window's backend from the first frame on (see surface.h).
#include "gpu/surface.h"
#if IW_OS_WINDOWS
#include "gpu/surface_d3d11_internal.h"
#endif

namespace iw::gpu {

// A GPU being created for a surface. Direct3D 11 devices come from a worker thread; the task that
// attaches a GPU runs on the main thread (platform::post). A surface destroyed while that task is
// queued leaves this record to it: the task frees it.
struct SurfaceWork {
  Surface* surface = nullptr;  // null once the surface is gone
  Thread* thread = nullptr;
  D3D11Device* device = nullptr;  // written by the worker, read after the join
  String err;
  u64 ready = 0;
  bool queued = false;  // a task for the main thread is (or will be) posted
#if IW_OS_WINDOWS
  u64 layer_size = 0;  // first CPU frame with visible layers; width and height published together
#endif
};

// The render thread's ready callback (create_render_thread): posts a task requesting a frame,
// at most one at a time. Kept for the surface's life (backends come and go); a surface destroyed
// while the task is queued leaves this record to it: the task frees it. Its fields are a cache line
// (64 bytes) from the heap blocks around it: the render thread stores queued as it asks for a frame,
// which next to a UI block (e.g. a 16-byte one the heap put after this) costs the UI a miss on it.
struct SurfaceWake {
  u8 gap0[64];
  Surface* surface = nullptr;  // main thread: null once the surface is gone
  bool queued = false;         // atomic: a task is posted
  u8 gap1[64];
};
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winvalid-offsetof"
static_assert(offsetof(SurfaceWake, surface) >= 63 && sizeof(SurfaceWake) >= offsetof(SurfaceWake, queued) + 64,
              "SurfaceWake's fields may share a cache line with the heap blocks around it");
#pragma clang diagnostic pop

namespace surface_detail {

IW_INLINE bool use_d3d11(const SurfaceOptions& o) {
#if IW_OS_WINDOWS
  return o.gpu == SurfaceGpu::Auto || o.gpu == SurfaceGpu::Warp;
#else
  (void)o;
  return false;
#endif
}

bool use_driver_threads(const SurfaceOptions& o) {
  if (o.driver_threads == DriverThreads::Auto) return !o.render_thread;
  return o.driver_threads == DriverThreads::On;
}

void free_work(SurfaceWork* w) {
  if (w->thread) thread_join(w->thread);
  if (w->device) d3d11_destroy_device(w->device);
  heap_delete(w);
}

// Main thread: the GPU is ready to take over (or failed).
void attach_task(SurfaceWork* w) {
  Surface* s = w->surface;
  if (!s) {
    free_work(w);
    return;
  }
  w->queued = false;
  surface_attach(s);
}

// Starts creating the GPU: the Direct3D 11 device on a worker, OpenGL and Metal from a task.
void start(Surface* s, bool post) {
  if (s->options.gpu == SurfaceGpu::None) return;
  SurfaceWork* w = heap_new<SurfaceWork>();
  w->surface = s;
  w->queued = post;
  s->work = w;
  s->threaded = use_d3d11(s->options);
  if (!s->threaded) {
    if (post) platform::post([w] { attach_task(w); });
    return;
  }
  D3D11Options o;
  o.warp = s->options.gpu == SurfaceGpu::Warp;
  o.driver_threads = use_driver_threads(s->options);
  w->thread = thread_start(
      [w, o, post] {
        w->device = d3d11_create_device(o, &w->err);
#if IW_OS_WINDOWS
        u64 size = __atomic_load_n(&w->layer_size, __ATOMIC_RELAXED);
        if (w->device && size) warm_layer(w->device, {(i32)(size >> 32), (i32)(u32)size});
#endif
        w->ready = time_ns();
        if (post) platform::post([w] { attach_task(w); });
      },
      "gpu device");
}

// The app's cache folder, where OpenGL keeps its compiled programs (GLOptions::cache_dir).
Str cache_dir(Arena& a) {
  Str base = platform::known_folder(a, platform::Folder::Cache);
  if (base.empty()) return {};
#if IW_OS_WINDOWS
  const char app[] = "\\inkwell";
#else
  const char app[] = "/inkwell";
#endif
  char* p = arena_array<char>(a, base.len() + sizeof app);
  memcpy(p, base.ptr, base.len());
  memcpy(p + base.len(), app, sizeof app);
  return Str(p, base.len() + sizeof app - 1);
}

// Main thread.
void wake_task(SurfaceWake* w) {
  __atomic_store_n(&w->queued, false, __ATOMIC_RELEASE);
  if (!w->surface) {
    heap_delete(w);
    return;
  }
  platform::window_request_frame(w->surface->window);
}

// The render thread: its next frame can go (or the device was lost).
void wake(SurfaceWake* w) {
  if (!__atomic_exchange_n(&w->queued, true, __ATOMIC_ACQ_REL)) platform::post([w] { wake_task(w); });
}

void switch_to(Surface* s, Backend* b, bool gpu) {
  b->resize(s->size);
  b->set_vsync(s->options.vsync);
  heap_delete(s->backend);
  s->backend = b;
  s->on_gpu = gpu;
  if (s->options.changed) s->options.changed();
}

}  // namespace surface_detail

Surface* surface_create(platform::Window* w, const SurfaceOptions& o) {
  Surface* s = heap_new<Surface>();
  s->window = w;
  s->options = o;
  s->size = platform::window_size_px(w);
  surface_detail::start(s, o.auto_attach);  // first: the worker loads drivers meanwhile
  s->backend = create_cpu_backend(platform::window_native(w));
  s->backend->resize(s->size);
  s->backend->set_vsync(o.vsync);
  return s;
}

void surface_destroy(Surface* s) {
  if (!s) return;
  heap_delete(s->backend);  // joins a render thread: no wake comes after this
  if (SurfaceWake* w = s->wake) {
    if (__atomic_load_n(&w->queued, __ATOMIC_ACQUIRE)) w->surface = nullptr;  // its task frees it
    else heap_delete(w);
  }
  if (SurfaceWork* w = s->work) {
    if (w->thread) {
      thread_join(w->thread);
      w->thread = nullptr;
    }
    if (w->queued) w->surface = nullptr;  // its task frees it
    else surface_detail::free_work(w);
  }
  heap_delete(s);
}

void surface_resize(Surface* s, V2i size_px) {
  if (s->size == size_px) return;
  s->size = size_px;
  s->backend->resize(size_px);
}

void surface_set_vsync(Surface* s, bool on) {
  s->options.vsync = on;
  s->backend->set_vsync(on);
}

void surface_check(Surface* s) {
#if IW_OS_WINDOWS
  if (s->work && s->threaded && !s->on_gpu && s->backend->stats().layers &&
      !__atomic_load_n(&s->work->layer_size, __ATOMIC_RELAXED)) {
    V2i hint = surface_detail::cpu_layer_hint(s->backend);
    __atomic_store_n(&s->work->layer_size, ((u64)(u32)hint.x << 32) | (u32)hint.y, __ATOMIC_RELAXED);
  }
#endif
  if (!s->backend->device_lost()) return;
  log_info("gpu: device lost, drawing on the CPU until a new one is ready");
  surface_detail::switch_to(s, create_cpu_backend(platform::window_native(s->window)), false);
  if (!s->work) surface_detail::start(s, true);  // else the GPU still coming takes over
}

void surface_join(Surface* s) {
  SurfaceWork* w = s->work;
  if (!w || !w->thread) return;
  thread_join(w->thread);
  w->thread = nullptr;
  s->gpu_ready = w->ready;
}

bool surface_attach(Surface* s) {
  SurfaceWork* w = s->work;
  if (!w || w->queued) return false;  // nothing coming, or its task attaches it
  surface_join(s);
  void* native = platform::window_native(s->window);
  String err;
  Backend* b = nullptr;
  if (s->threaded) {
    D3D11Device* device = w->device;
    w->device = nullptr;
    if (device) b = create_d3d11_backend(device, native, &err);  // takes the device, even on failure
    else err = move(w->err);
    if (b && s->options.render_thread) {
      if (!s->wake) {
        s->wake = heap_new<SurfaceWake>();
        s->wake->surface = s;
      }
      SurfaceWake* wk = s->wake;
      b = create_render_thread(b, {.ready = [wk] { surface_detail::wake(wk); }});
    }
  } else {
#if IW_OS_MACOS
    b = create_metal_backend(native, &err);
#else
    ArenaScope scope(scratch());
    GLOptions gl;
    gl.cache_dir = surface_detail::cache_dir(scratch());
    b = create_gl_backend(native, gl, &err);
#endif
  }
  s->work = nullptr;
  surface_detail::free_work(w);
  if (!b) {
    s->gpu_error = move(err);
    log_info("gpu: no GPU backend (%s), staying on the CPU rasterizer", s->gpu_error.c_str());
    return false;
  }
  s->gpu_error.clear();
  surface_detail::switch_to(s, b, true);
  return true;
}

}  // namespace iw::gpu
