// WGL half of the OpenGL backend (Windows): pixel format, context, swap.
#include "gpu/gl_context.h"
#include "gpu/gl_api.h"

#include <windows.h>

namespace iw::gpu {

// WGL_ARB_create_context and WGL_ARB_create_context_profile (Khronos wglext.h).
static constexpr int WGL_CONTEXT_MAJOR_VERSION_ARB = 0x2091;
static constexpr int WGL_CONTEXT_MINOR_VERSION_ARB = 0x2092;
static constexpr int WGL_CONTEXT_FLAGS_ARB = 0x2094;
static constexpr int WGL_CONTEXT_PROFILE_MASK_ARB = 0x9126;
static constexpr int WGL_CONTEXT_DEBUG_BIT_ARB = 0x0001;
static constexpr int WGL_CONTEXT_FORWARD_COMPATIBLE_BIT_ARB = 0x0002;
static constexpr int WGL_CONTEXT_CORE_PROFILE_BIT_ARB = 0x0001;
using PfnCreateContextAttribs = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
using PfnSwapInterval = BOOL(WINAPI*)(int);

// opengl32.dll is loaded on first use, so processes that render with another backend never map it
// (or the GL driver it loads).
static struct {
  HMODULE dll;
  HGLRC(WINAPI* create_context)(HDC);
  BOOL(WINAPI* make_current)(HDC, HGLRC);
  BOOL(WINAPI* delete_context)(HGLRC);
  PROC(WINAPI* get_proc_address)(LPCSTR);
} wgl;

static bool load_wgl() {
  if (wgl.dll) return true;
  HMODULE m = LoadLibraryW(L"opengl32.dll");
  if (!m) return false;
  wgl.create_context = (decltype(wgl.create_context))(void*)GetProcAddress(m, "wglCreateContext");
  wgl.make_current = (decltype(wgl.make_current))(void*)GetProcAddress(m, "wglMakeCurrent");
  wgl.delete_context = (decltype(wgl.delete_context))(void*)GetProcAddress(m, "wglDeleteContext");
  wgl.get_proc_address = (decltype(wgl.get_proc_address))(void*)GetProcAddress(m, "wglGetProcAddress");
  if (!wgl.create_context || !wgl.make_current || !wgl.delete_context || !wgl.get_proc_address) {
    FreeLibrary(m);
    return false;
  }
  wgl.dll = m;
  return true;
}

struct GLContext {
  HWND hwnd = nullptr;
  HDC dc = nullptr;
  HGLRC rc = nullptr;
  PfnSwapInterval swap_interval = nullptr;
  bool own_window = false;  // offscreen: a hidden window just for the pixel format
};

void* gl_context_proc(GLContext*, const char* name) {
  void* p = (void*)wgl.get_proc_address(name);
  intptr_t v = (intptr_t)p;
  // Drivers return small sentinels for unknown names; GL 1.1 entry points only exist in opengl32.dll.
  if (v == 0 || v == 1 || v == 2 || v == 3 || v == -1) p = (void*)GetProcAddress(wgl.dll, name);
  return p;
}

static bool fail(String* err, const char* what) {
  err->appendf("%s (error %lu)", what, GetLastError());
  return false;
}

static bool init(GLContext* c, HWND hwnd, const GLOptions& opt, GLTimings* t, bool* core, String* err) {
  if (!hwnd) {
    // Offscreen (tests): WGL needs a window for its pixel format, so a hidden one stands in. Its
    // class keeps one DC for the window's lifetime, like the platform layer's.
    static const wchar_t kClass[] = L"iw_gl_offscreen";
    WNDCLASSW wc = {};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClass;
    RegisterClassW(&wc);  // fails harmlessly when a previous context registered it
    hwnd = CreateWindowExW(0, kClass, L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) return fail(err, "cannot create a hidden window for an offscreen context");
    c->own_window = true;
  }
  c->hwnd = hwnd;
  if (!load_wgl()) return fail(err, "opengl32.dll is not available");
  t->mark("load opengl32");
  c->dc = GetDC(hwnd);  // the window class has CS_OWNDC: one DC for the window's lifetime
  if (!c->dc) return fail(err, "GetDC failed");
  PIXELFORMATDESCRIPTOR pfd = {};
  pfd.nSize = sizeof pfd;
  pfd.nVersion = 1;
  pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER | PFD_SUPPORT_COMPOSITION;
  pfd.iPixelType = PFD_TYPE_RGBA;
  pfd.cColorBits = 24;
  pfd.iLayerType = PFD_MAIN_PLANE;
  int format = ChoosePixelFormat(c->dc, &pfd);  // loads the driver (ICD): usually the slowest step
  t->mark("ChoosePixelFormat");
  if (!format || !SetPixelFormat(c->dc, format, &pfd)) return fail(err, "no usable pixel format");
  t->mark("SetPixelFormat");
  HGLRC legacy = wgl.create_context(c->dc);
  if (!legacy) return fail(err, "wglCreateContext failed");
  t->mark("wglCreateContext");
  if (!wgl.make_current(c->dc, legacy)) {
    wgl.delete_context(legacy);
    return fail(err, "wglMakeCurrent failed");
  }
  t->mark("wglMakeCurrent");

  // The first context is a compatibility context of the newest version the driver supports.
  // Reusing it when it is 3.3+ saves creating a second context.
  auto get_string = (gl::PFN_GetString)gl_context_proc(c, "glGetString");
  const char* version = get_string ? (const char*)get_string(GL_VERSION) : nullptr;
  int major = 0, minor = 0;
  if (version) {
    major = version[0] - '0';
    minor = version[1] == '.' ? version[2] - '0' : 0;
  }
  *core = opt.core || major < 3 || (major == 3 && minor < 3);
  if (*core) {
    auto create = (PfnCreateContextAttribs)gl_context_proc(c, "wglCreateContextAttribsARB");
    int flags = WGL_CONTEXT_FORWARD_COMPATIBLE_BIT_ARB | (opt.debug ? WGL_CONTEXT_DEBUG_BIT_ARB : 0);
    const int attribs[] = {WGL_CONTEXT_MAJOR_VERSION_ARB, 3, WGL_CONTEXT_MINOR_VERSION_ARB, 3, WGL_CONTEXT_PROFILE_MASK_ARB,
                           WGL_CONTEXT_CORE_PROFILE_BIT_ARB, WGL_CONTEXT_FLAGS_ARB, flags, 0};
    c->rc = create ? create(c->dc, nullptr, attribs) : nullptr;
    wgl.make_current(nullptr, nullptr);
    wgl.delete_context(legacy);
    if (!c->rc || !wgl.make_current(c->dc, c->rc)) return fail(err, "OpenGL 3.3 is not available");
    t->mark("wglCreateContextAttribsARB");
  } else {
    c->rc = legacy;
  }
  c->swap_interval = (PfnSwapInterval)gl_context_proc(c, "wglSwapIntervalEXT");
  return true;
}

GLContext* gl_context_create(void* native_window, const GLOptions& options, GLTimings* timings, bool* core,
                             String* err) {
  GLContext* c = heap_new<GLContext>();
  if (!init(c, (HWND)native_window, options, timings, core, err)) {
    gl_context_destroy(c);
    return nullptr;
  }
  return c;
}

void gl_context_destroy(GLContext* c) {
  if (!c) return;
  if (c->rc) {
    wgl.make_current(nullptr, nullptr);
    wgl.delete_context(c->rc);
  }
  if (c->dc) ReleaseDC(c->hwnd, c->dc);
  if (c->own_window) DestroyWindow(c->hwnd);
  heap_delete(c);
}

void gl_context_swap(GLContext* c) { SwapBuffers(c->dc); }

void gl_context_swap_interval(GLContext* c, int interval) {
  if (c->swap_interval) c->swap_interval(interval);
}

}  // namespace iw::gpu
