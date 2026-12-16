// The GPU backends of this platform for bench executables (unity build), after unity_ui.inc or
// unity_base.inc (they include the OS headers): Direct3D 11 and OpenGL on Windows, OpenGL on Linux,
// Metal on macOS.
#if IW_OS_WINDOWS
#include "gpu/gpu_d3d11.cpp"
#include "gpu/gpu_gl.cpp"
#include "gpu/gl_context_wgl.cpp"
#elif IW_OS_MACOS
#include "gpu/gpu_metal.mm"
#else
#include "gpu/gpu_gl.cpp"
#include "gpu/gl_context_glx.cpp"
#endif
