#pragma once
// Surface: the backend of a window from its first frame on, with the startup the spike measured
// (apps/spike, tools/startup.ps1). The first frames draw with the CPU rasterizer, which presents
// at once, while the GPU device is created; then the GPU backend takes over and draws the same
// pixels (the backends match pixel for pixel), so nothing visibly changes:
//   - Direct3D 11 (Windows): driver loading takes tens of ms, so the device is created on a worker
//     thread started with the surface (after the window: both load DLLs under the loader lock),
//     then handed to the main thread, which creates the swap chain; from then on the backend
//     draws and presents on a render thread of its own (SurfaceOptions::render_thread).
//   - OpenGL (Linux; Windows on request) and Metal (macOS): created on the main thread after the
//     window showed its first frame (the Intel GL driver crashes when loaded on another thread).
//     OpenGL keeps its compiled programs in the app's cache folder (platform::Folder::Cache,
//     inkwell), so later starts skip compiling GLSL.
// A lost device (driver update, GPU reset) falls back to the CPU rasterizer until a new device is
// ready. The glue between the platform layer (windows, threads, posted tasks) and the backends.
//
//   gpu::Surface* s = gpu::surface_create(window, {.changed = [app] { app->redraw_all(); }});
//   gpu::surface_resize(s, platform::window_size_px(window));
//   platform::window_show(window);  // the first frame renders with s->backend (the CPU rasterizer)
//   ...                             // each frame: if (s->backend->ready()) { s->backend->submit(dl);
//                                   //   gpu::surface_check(s); } (else ready requests the frame again)
//   gpu::surface_destroy(s);        // before platform::window_destroy(window)
#include "gpu/gpu.h"
#include "platform/platform.h"

namespace iw::gpu {

enum class SurfaceGpu : u8 {
  Auto,    // Direct3D 11 on Windows, OpenGL on Linux, Metal on macOS
  OpenGL,  // OpenGL on Windows too (elsewhere the same as Auto)
  Warp,    // Direct3D 11 on the software rasterizer (Windows; elsewhere the same as Auto)
  None,    // the CPU rasterizer only
};

// Direct3D 11: whether the device keeps the driver's worker threads (D3D11Options::driver_threads).
// Without them the driver submits on the thread that renders: less memory (the gallery's commit is
// about 19 MB lower), but each render() takes longer on that thread.
//   gpu::surface_create(window, {.render_thread = false, .driver_threads = gpu::DriverThreads::Off});
enum class DriverThreads : u8 {
  Auto,  // off with render_thread (the render thread does the submit work), on without it
  On,    // the driver's worker threads: more memory, shorter render() on the thread that renders
  Off,   // the driver submits on the thread that renders: less memory, longer render() there
};

struct SurfaceOptions {
  SurfaceGpu gpu = SurfaceGpu::Auto;
  bool vsync = true;
  // Direct3D 11: the backend renders, presents and waits for the display on a thread of its own
  // (create_render_thread), so the app's thread never waits for the driver. False: on the app's thread.
  bool render_thread = true;
  // Direct3D 11: resolved once, when the device is created. {} creates it without the driver's
  // worker threads, {.render_thread = false} with them.
  DriverThreads driver_threads = DriverThreads::Auto;
  // True: the GPU takes over by itself, from a task posted to the main thread. False: the app takes
  // it with surface_join and surface_attach (benchmarks timing each step); device losses still
  // recover by themselves.
  bool auto_attach = true;
  // Main thread: another backend took over (the GPU, or the CPU rasterizer after a device loss).
  // Its canvas is empty and the old backend's textures are gone: create them again, draw everything.
  Fn<void()> changed;
};

struct SurfaceWork;  // surface.cpp: a GPU being created
struct SurfaceWake;  // surface.cpp: the render thread asking for a frame

struct Surface {
  Backend* backend = nullptr;  // draws now: the CPU rasterizer until the GPU takes over; never null
  bool on_gpu = false;         // backend is the GPU's
  bool threaded = false;       // the GPU device is created on a worker thread (Direct3D 11)
  u64 gpu_ready = 0;           // time_ns the worker finished the device (0: no worker, or not yet)
  String gpu_error;            // why the GPU did not take over (empty: it did, or it is coming)
  // Internal.
  platform::Window* window = nullptr;
  SurfaceOptions options;
  V2i size;
  SurfaceWork* work = nullptr;
  SurfaceWake* wake = nullptr;
};

// Creates the CPU rasterizer for window w (it presents the first frame at once) and starts the GPU.
// Call right after platform::window_create, before the slow parts of startup.
Surface* surface_create(platform::Window* w, const SurfaceOptions& o = {});
// Destroys the backend and joins the worker. Call before platform::window_destroy (an OpenGL
// context goes before its window).
void surface_destroy(Surface* s);
// The drawable size (platform::window_size_px), kept for a backend that takes over later.
void surface_resize(Surface* s, V2i size_px);
void surface_set_vsync(Surface* s, bool on);
// After rendering: a lost device falls back to the CPU rasterizer (calls changed) and starts
// creating a new one.
void surface_check(Surface* s);
// With auto_attach false: blocks until the worker created the Direct3D 11 device (nothing to wait
// for with OpenGL and Metal), ...
void surface_join(Surface* s);
// ... then creates the GPU backend for the window and switches to it (calls changed). False when
// no GPU is available (gpu_error says why): the CPU rasterizer stays.
bool surface_attach(Surface* s);

}  // namespace iw::gpu
