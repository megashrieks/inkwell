#pragma once
// The platform half of the OpenGL backend: a GL 3.3+ context bound to a window and current on the
// calling thread. WGL on Windows (gl_context_wgl.cpp), GLX on Linux X11 (gl_context_glx.cpp).
#include "gpu/gpu.h"

namespace iw::gpu {

struct GLTimings {
  Timing items[12];
  u32 count = 0;
  u64 t = 0;  // end of the previous step
  void mark(Str step) {
    u64 now = time_ns();
    if (count < IW_COUNT(items)) items[count++] = {step, (f64)(now - t) * 1e-6};
    t = now;
    if (init_step_hook) {
      init_step_hook(step);
      t = time_ns();  // not charged to the next step
    }
  }
};

struct GLContext;
// native_window: what platform::window_native returns, or null for an offscreen context (a hidden
// window on WGL, a pbuffer on GLX) that renders only into framebuffer objects. Marks each step in
// timings. Returns null and sets err on failure. core: the context is a core profile (otherwise a
// compatible 3.3+ one).
GLContext* gl_context_create(void* native_window, const GLOptions& options, GLTimings* timings, bool* core,
                             String* err);
void gl_context_destroy(GLContext* c);
// Any GL entry point, core 1.1 ones included.
void* gl_context_proc(GLContext* c, const char* name);
void gl_context_swap(GLContext* c);
void gl_context_swap_interval(GLContext* c, int interval);

}  // namespace iw::gpu
