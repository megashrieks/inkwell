// GPU tests (src/gpu): draw lists, the CPU raster and the offscreen backends. One translation unit of the
// tests executable (tests.cpp).
#include "test_hooks.h"
#include "test.h"
#include <stdio.h>
#include <stdlib.h>

#include "test_gpu.cpp"

#include "gpu/gpu.cpp"
#include "gpu/gpu_cpu.cpp"
#include "gpu/render_thread.cpp"
#include "gpu/surface.cpp"
#if IW_OS_WINDOWS
#include "gpu/gpu_d3d11.cpp"
#include "gpu/gpu_gl.cpp"
#include "gpu/gl_context_wgl.cpp"
#include "test_gpu_win32.cpp"  // after windows.h
#elif IW_OS_MACOS
#include "gpu/gpu_metal.mm"  // after test_gpu.cpp's Metal hooks
#else
#include "gpu/gpu_gl.cpp"
#include "gpu/gl_context_glx.cpp"
#include "test_gpu_glx.cpp"
#endif
#include "test_color_glyph_page_native.cpp"  // after the native backends
