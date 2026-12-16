// GLX half of the OpenGL backend (Linux, X11 windows): config matching the window's visual, core
// 3.3 context, swap.
//
// GLX rather than EGL on X11 because it reaches the GPU in more setups: under WSLg the Mesa d3d12
// driver renders through GLX's software presentation path, while EGL on X11 needs DRI3, which
// WSLg's X server lacks (EGL fell back to llvmpipe there). libGL is loaded at runtime and the few
// GLX entry points are declared here: no GL or GLX headers, so no Xlib macros in the unity build.
#include "gpu/gl_context.h"
#include "platform/native.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

namespace iw::gpu {

namespace glx_detail {

// Space-delimited token check against a GLX extension string.
inline bool has_extension(const char* extensions, const char* name) {
  if (!extensions || !name || !*name) return false;
  const char* p = extensions;
  while (*p) {
    while (*p == ' ') p++;
    const char* start = p;
    while (*p && *p != ' ') p++;
    const char* n = name;
    const char* s = start;
    while (s < p && *n && *s == *n) {
      s++;
      n++;
    }
    if (s == p && *n == '\0') return true;
  }
  return false;
}

// glXGetProcAddressARB returns a non-null dispatch stub even when the screen lacks the extension;
// Mesa segfaults in glXCreateContextAttribsARB when called on a screen whose DRI driver failed.
inline bool can_create_core_context(const char* extensions) {
  return has_extension(extensions, "GLX_ARB_create_context") && has_extension(extensions, "GLX_ARB_create_context_profile");
}

// Minimal COM ABI for libdxcore.so under WSL (dxcore_interface.h). Explicit vtable structs avoid
// C++ RTTI / UBSan vptr checks across the shared-library boundary.
struct DxGuid {
  u32 d1;
  u16 d2;
  u16 d3;
  u8 d4[8];
};
static_assert(sizeof(DxGuid) == 16);

struct DxAdapter;
struct DxAdapterVtbl {
  i32 (*query_interface)(DxAdapter*, const DxGuid*, void**);
  u32 (*add_ref)(DxAdapter*);
  u32 (*release)(DxAdapter*);
  bool (*is_valid)(DxAdapter*);
  bool (*is_attribute_supported)(DxAdapter*, const DxGuid*);
  bool (*is_property_supported)(DxAdapter*, u32);
  i32 (*get_property)(DxAdapter*, u32 property, usize size, void* data);
};
static_assert(offsetof(DxAdapterVtbl, release) == 2 * sizeof(void*));
static_assert(offsetof(DxAdapterVtbl, get_property) == 6 * sizeof(void*));
struct DxAdapter {
  const DxAdapterVtbl* vtbl;
};

struct DxAdapterList;
struct DxAdapterListVtbl {
  i32 (*query_interface)(DxAdapterList*, const DxGuid*, void**);
  u32 (*add_ref)(DxAdapterList*);
  u32 (*release)(DxAdapterList*);
  i32 (*get_adapter)(DxAdapterList*, u32 index, const DxGuid* riid, void** out);
  u32 (*get_adapter_count)(DxAdapterList*);
};
static_assert(offsetof(DxAdapterListVtbl, release) == 2 * sizeof(void*));
static_assert(offsetof(DxAdapterListVtbl, get_adapter) == 3 * sizeof(void*));
static_assert(offsetof(DxAdapterListVtbl, get_adapter_count) == 4 * sizeof(void*));
struct DxAdapterList {
  const DxAdapterListVtbl* vtbl;
};

struct DxFactory;
struct DxFactoryVtbl {
  i32 (*query_interface)(DxFactory*, const DxGuid*, void**);
  u32 (*add_ref)(DxFactory*);
  u32 (*release)(DxFactory*);
  i32 (*create_adapter_list)(DxFactory*, u32 num_attributes, const DxGuid* attributes, const DxGuid* riid, void** out);
};
static_assert(offsetof(DxFactoryVtbl, release) == 2 * sizeof(void*));
static_assert(offsetof(DxFactoryVtbl, create_adapter_list) == 3 * sizeof(void*));
struct DxFactory {
  const DxFactoryVtbl* vtbl;
};

using PfnDxCoreCreateAdapterFactory = i32 (*)(const DxGuid* riid, void** factory);

inline constexpr DxGuid kIidDxCoreAdapterFactory = {
    0x78ee5945u, 0xc36eu, 0x4b13u, {0xa6, 0x69, 0x00, 0x5d, 0xd1, 0x1c, 0x0f, 0x06}};
inline constexpr DxGuid kIidDxCoreAdapterList = {0x526c7776u, 0x40e9u, 0x459bu, {0xb7, 0x11, 0xf3, 0x2a, 0xd7, 0x6d, 0xfc, 0x28}};
inline constexpr DxGuid kIidDxCoreAdapter = {0xf0db4c7fu, 0xfe5au, 0x42a2u, {0xbd, 0x62, 0xf2, 0xa6, 0xcf, 0x6f, 0xc8, 0x3e}};
inline constexpr DxGuid kAttrD3D12Graphics = {0x0c9ece4du, 0x2f6eu, 0x4f01u, {0x8c, 0x96, 0xe8, 0x9e, 0x33, 0x1b, 0x47, 0xb1}};
inline constexpr u32 kPropIsHardware = 11;

inline bool dxcore_has_hardware_d3d12_adapter(PfnDxCoreCreateAdapterFactory create_factory) {
  if (!create_factory) return false;
  DxFactory* factory = nullptr;
  if (create_factory(&kIidDxCoreAdapterFactory, (void**)&factory) < 0 || !factory) return false;
  DxAdapterList* list = nullptr;
  bool found = false;
  if (factory->vtbl->create_adapter_list(factory, 1, &kAttrD3D12Graphics, &kIidDxCoreAdapterList, (void**)&list) >= 0 && list) {
    u32 count = list->vtbl->get_adapter_count(list);
    for (u32 i = 0; i < count && !found; i++) {
      DxAdapter* adapter = nullptr;
      if (list->vtbl->get_adapter(list, i, &kIidDxCoreAdapter, (void**)&adapter) < 0 || !adapter) continue;
      u8 is_hardware = 0;
      if (adapter->vtbl->get_property(adapter, kPropIsHardware, sizeof(is_hardware), &is_hardware) >= 0 && is_hardware)
        found = true;
      adapter->vtbl->release(adapter);
    }
    list->vtbl->release(list);
  }
  factory->vtbl->release(factory);
  return found;
}

struct DxCoreProbeOps {
  void* (*load_existing)() = nullptr;
  void* (*load_fresh)() = nullptr;
  bool (*probe)(void* handle) = nullptr;
};

// libdxcore.so statically links libc++abi and registers a pthread key destructor that is never
// deleted; internal exceptions (such as the 0xd0000001 factory failure) bind that key on the
// calling thread. Unloading libdxcore.so unmaps the destructor and segfaults when a worker thread
// later exits. It also opens /dev/dxg in .init_array and never closes it in .fini_array.
// Once loaded and probed, never unload it on any path: keep our reference after a fresh load
// (hardware or no hardware) and on the RTLD_NOLOAD path (so another owner's later dlclose cannot
// unmap code our thread ran). On WSL hosts where /dev/dxg opens with no hardware adapter, this
// intentionally keeps libdxcore.so's single /dev/dxg fd open for the life of the process.
inline bool probe_dxcore_library(const DxCoreProbeOps& ops) {
  if (!ops.probe) return false;
  void* existing = ops.load_existing ? ops.load_existing() : nullptr;
  void* handle = existing ? existing : (ops.load_fresh ? ops.load_fresh() : nullptr);
  if (!handle) return false;
  return ops.probe(handle);
}

inline DxCoreProbeOps dxcore_live_probe_ops() {
  return {
      // glibc requires RTLD_LAZY or RTLD_NOW alongside RTLD_NOLOAD (otherwise EINVAL).
      .load_existing = []() { return dlopen("libdxcore.so", RTLD_LAZY | RTLD_NOLOAD | RTLD_LOCAL); },
      .load_fresh = []() { return dlopen("libdxcore.so", RTLD_NOW | RTLD_LOCAL); },
      .probe =
          [](void* handle) {
            auto create_factory = (PfnDxCoreCreateAdapterFactory)dlsym(handle, "DXCoreCreateAdapterFactory");
            return dxcore_has_hardware_d3d12_adapter(create_factory);
          },
  };
}

inline bool probe_wsl_d3d12_adapter() {
  // On headless WSL setups without a host GPU, /dev/dxg still exists as a device node (access
  // F_OK succeeds) while open() fails with EBADF; bail out before loading any shared library.
  int fd = open("/dev/dxg", O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  close(fd);
  void* d3d12 = dlopen("libd3d12.so", RTLD_LAZY | RTLD_LOCAL);
  bool has_d3d12 = d3d12 && dlsym(d3d12, "D3D12CreateDevice");
  if (d3d12) dlclose(d3d12);
  if (!has_d3d12) return false;
  return probe_dxcore_library(dxcore_live_probe_ops());
}

inline bool should_prefer_wsl_d3d12(bool asan, const char* env_driver, bool (*probe)()) {
  if (asan || env_driver || !probe) return false;
  return probe();
}

}  // namespace glx_detail

// GLX 1.3 and GLX_ARB_create_context (Khronos glx.h / glxext.h).
using GLXFBConfig = struct GLXFBConfigRec*;
using GLXContext = struct GLXContextRec*;
using XID = unsigned long;
static constexpr int GLX_DOUBLEBUFFER = 5;
static constexpr int GLX_RED_SIZE = 8;
static constexpr int GLX_GREEN_SIZE = 9;
static constexpr int GLX_BLUE_SIZE = 10;
static constexpr int GLX_DRAWABLE_TYPE = 0x8010;
static constexpr int GLX_RENDER_TYPE = 0x8011;
static constexpr int GLX_VISUAL_ID = 0x800B;
static constexpr int GLX_WINDOW_BIT = 0x1;
static constexpr int GLX_RGBA_BIT = 0x1;
static constexpr int GLX_CONTEXT_MAJOR_VERSION_ARB = 0x2091;
static constexpr int GLX_CONTEXT_MINOR_VERSION_ARB = 0x2092;
static constexpr int GLX_CONTEXT_FLAGS_ARB = 0x2094;
static constexpr int GLX_CONTEXT_PROFILE_MASK_ARB = 0x9126;
static constexpr int GLX_CONTEXT_DEBUG_BIT_ARB = 0x1;
static constexpr int GLX_CONTEXT_CORE_PROFILE_BIT_ARB = 0x1;
static constexpr int GLX_PBUFFER_BIT = 0x4;
static constexpr int GLX_PBUFFER_HEIGHT = 0x8040;
static constexpr int GLX_PBUFFER_WIDTH = 0x8041;

static struct {
  void* lib;
  GLXFBConfig* (*choose_fb_config)(void* dpy, int screen, const int* attribs, int* n);
  int (*get_fb_config_attrib)(void* dpy, GLXFBConfig config, int attribute, int* value);
  const char* (*query_extensions_string)(void* dpy, int screen);
  int (*make_current)(void* dpy, XID drawable, GLXContext ctx);
  void (*swap_buffers)(void* dpy, XID drawable);
  void (*destroy_context)(void* dpy, GLXContext ctx);
  void* (*get_proc_address)(const unsigned char* name);
  int (*x_free)(void* data);  // XFree, from libX11 (already loaded by the platform layer)
  // Offscreen contexts (GLX 1.3 pbuffers).
  XID (*create_pbuffer)(void* dpy, GLXFBConfig config, const int* attribs);
  void (*destroy_pbuffer)(void* dpy, XID pbuffer);
  int (*make_context_current)(void* dpy, XID draw, XID read, GLXContext ctx);
} glx;

static bool load_glx() {
  if (glx.lib) return true;
  // Under WSL the GPU is reached through Mesa's d3d12 driver, which Mesa does not pick on its own.
  // Only force it when a hardware D3D12 graphics adapter is actually reachable (headless WSL VMs
  // expose /dev/dxg without an adapter, making Mesa's drisw screen fail instead of falling back to
  // llvmpipe). Not in ASan builds: the d3d12 screen fails under the sanitizer runtime.
  if (glx_detail::should_prefer_wsl_d3d12(IW_ASAN != 0, getenv("GALLIUM_DRIVER"), glx_detail::probe_wsl_d3d12_adapter))
    setenv("GALLIUM_DRIVER", "d3d12", 0);
  void* lib = dlopen("libGL.so.1", RTLD_NOW | RTLD_LOCAL);
  if (!lib) return false;
  auto sym = [lib](const char* name) { return dlsym(lib, name); };
  glx.choose_fb_config = (decltype(glx.choose_fb_config))sym("glXChooseFBConfig");
  glx.get_fb_config_attrib = (decltype(glx.get_fb_config_attrib))sym("glXGetFBConfigAttrib");
  glx.query_extensions_string = (decltype(glx.query_extensions_string))sym("glXQueryExtensionsString");
  glx.make_current = (decltype(glx.make_current))sym("glXMakeCurrent");
  glx.swap_buffers = (decltype(glx.swap_buffers))sym("glXSwapBuffers");
  glx.destroy_context = (decltype(glx.destroy_context))sym("glXDestroyContext");
  glx.get_proc_address = (decltype(glx.get_proc_address))sym("glXGetProcAddressARB");
  glx.x_free = (decltype(glx.x_free))dlsym(RTLD_DEFAULT, "XFree");
  glx.create_pbuffer = (decltype(glx.create_pbuffer))sym("glXCreatePbuffer");
  glx.destroy_pbuffer = (decltype(glx.destroy_pbuffer))sym("glXDestroyPbuffer");
  glx.make_context_current = (decltype(glx.make_context_current))sym("glXMakeContextCurrent");
  if (!glx.choose_fb_config || !glx.get_fb_config_attrib || !glx.query_extensions_string || !glx.make_current ||
      !glx.swap_buffers || !glx.destroy_context || !glx.get_proc_address || !glx.x_free) {
    dlclose(lib);
    return false;
  }
  glx.lib = lib;
  return true;
}

using PfnCreateContextAttribs = GLXContext (*)(void* dpy, GLXFBConfig config, GLXContext share, int direct, const int* attribs);
using PfnSwapIntervalExt = void (*)(void* dpy, XID drawable, int interval);
using PfnSwapIntervalMesa = int (*)(unsigned interval);

struct GLContext {
  void* dpy = nullptr;
  XID window = 0;  // the window, or the pbuffer of an offscreen context
  GLXContext ctx = nullptr;
  PfnSwapIntervalExt swap_interval_ext = nullptr;
  PfnSwapIntervalMesa swap_interval_mesa = nullptr;
  bool offscreen = false;  // owns dpy (its own connection) and the pbuffer
  int (*close_display)(void* dpy) = nullptr;
};

void* gl_context_proc(GLContext*, const char* name) { return glx.get_proc_address((const unsigned char*)name); }

// A GL 3.3 core context for config, current on drawable (the window, or the pbuffer).
static bool create_context(GLContext* c, int screen, GLXFBConfig config, const GLOptions& opt, bool* core, String* err) {
  const char* exts = glx.query_extensions_string(c->dpy, screen);
  auto create = glx_detail::can_create_core_context(exts)
                    ? (PfnCreateContextAttribs)gl_context_proc(c, "glXCreateContextAttribsARB")
                    : nullptr;
  if (!create) {
    err->append("GLX_ARB_create_context is missing");
    return false;
  }
  const int context_attribs[] = {GLX_CONTEXT_MAJOR_VERSION_ARB,
                                 3,
                                 GLX_CONTEXT_MINOR_VERSION_ARB,
                                 3,
                                 GLX_CONTEXT_PROFILE_MASK_ARB,
                                 GLX_CONTEXT_CORE_PROFILE_BIT_ARB,
                                 GLX_CONTEXT_FLAGS_ARB,
                                 opt.debug ? GLX_CONTEXT_DEBUG_BIT_ARB : 0,
                                 0};
  c->ctx = create(c->dpy, config, nullptr, 1, context_attribs);
  bool current = c->ctx && (c->offscreen ? glx.make_context_current(c->dpy, c->window, c->window, c->ctx)
                                         : glx.make_current(c->dpy, c->window, c->ctx));
  if (!current) {
    err->append("OpenGL 3.3 core is not available");
    return false;
  }
  *core = true;
  c->swap_interval_ext = (PfnSwapIntervalExt)gl_context_proc(c, "glXSwapIntervalEXT");
  c->swap_interval_mesa = (PfnSwapIntervalMesa)gl_context_proc(c, "glXSwapIntervalMESA");
  return true;
}

// Offscreen (tests): an own display connection and a small pbuffer to be current on; the backend
// renders into its canvas framebuffer. Fails without an X display.
static bool init_offscreen(GLContext* c, const GLOptions& opt, GLTimings* t, bool* core, String* err) {
  // libX11 goes global, so load_glx finds XFree in it.
  void* x11 = dlopen("libX11.so.6", RTLD_NOW | RTLD_GLOBAL);
  auto open_display = x11 ? (void* (*)(const char*))dlsym(x11, "XOpenDisplay") : nullptr;
  auto default_screen = x11 ? (int (*)(void*))dlsym(x11, "XDefaultScreen") : nullptr;
  c->close_display = x11 ? (int (*)(void*))dlsym(x11, "XCloseDisplay") : nullptr;
  if (!open_display || !default_screen || !c->close_display || !(c->dpy = open_display(nullptr))) {
    err->append("no X display");
    return false;
  }
  c->offscreen = true;
  if (!load_glx() || !glx.create_pbuffer || !glx.destroy_pbuffer || !glx.make_context_current) {
    err->append("libGL.so.1 with GLX 1.3 is not available");
    return false;
  }
  t->mark("load libGL");
  const int attribs[] = {GLX_RENDER_TYPE, GLX_RGBA_BIT, GLX_DRAWABLE_TYPE, GLX_PBUFFER_BIT, GLX_RED_SIZE, 8,
                         GLX_GREEN_SIZE,  8,            GLX_BLUE_SIZE,     8,               0};
  int screen = default_screen(c->dpy);
  int n = 0;
  GLXFBConfig* configs = glx.choose_fb_config(c->dpy, screen, attribs, &n);
  GLXFBConfig config = n > 0 ? configs[0] : nullptr;
  if (configs) glx.x_free(configs);
  if (!config) {
    err->append("no GLX config renders to a pbuffer");
    return false;
  }
  const int size[] = {GLX_PBUFFER_WIDTH, 16, GLX_PBUFFER_HEIGHT, 16, 0};
  c->window = glx.create_pbuffer(c->dpy, config, size);
  if (!c->window) {
    err->append("glXCreatePbuffer failed");
    return false;
  }
  if (!create_context(c, screen, config, opt, core, err)) return false;
  t->mark("context");
  return true;
}

static bool init(GLContext* c, const X11Native* x, const GLOptions& opt, GLTimings* t, bool* core, String* err) {
  if (!x) return init_offscreen(c, opt, t, core, err);
  if (!x->display) {
    err->append("no X11 window");
    return false;
  }
  if (!load_glx()) {
    err->append("libGL.so.1 with GLX 1.3 is not available");
    return false;
  }
  t->mark("load libGL");
  c->dpy = x->display;
  c->window = x->window;
  // An X window's visual is fixed at creation: the config must render to that visual.
  const int attribs[] = {GLX_RENDER_TYPE, GLX_RGBA_BIT, GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT, GLX_DOUBLEBUFFER, 1,
                         GLX_RED_SIZE,    8,            GLX_GREEN_SIZE,    8,              GLX_BLUE_SIZE,    8, 0};
  int n = 0;
  GLXFBConfig* configs = glx.choose_fb_config(c->dpy, x->screen, attribs, &n);  // loads the driver: slow
  t->mark("glXChooseFBConfig");
  GLXFBConfig config = nullptr;
  for (int i = 0; i < n && !config; i++) {
    int id = 0;
    if (glx.get_fb_config_attrib(c->dpy, configs[i], GLX_VISUAL_ID, &id) == 0 && (unsigned long)id == x->visual_id)
      config = configs[i];
  }
  if (configs) glx.x_free(configs);
  if (!config) {
    err->appendf("no GLX config renders to the window's visual 0x%lx (%d candidates)", x->visual_id, n);
    return false;
  }
  if (!create_context(c, x->screen, config, opt, core, err)) return false;
  t->mark("context");
  return true;
}

GLContext* gl_context_create(void* native_window, const GLOptions& options, GLTimings* timings, bool* core,
                             String* err) {
  GLContext* c = heap_new<GLContext>();
  if (!init(c, (const X11Native*)native_window, options, timings, core, err)) {
    gl_context_destroy(c);
    return nullptr;
  }
  return c;
}

void gl_context_destroy(GLContext* c) {
  if (!c) return;
  if (c->ctx) {
    glx.make_current(c->dpy, 0, nullptr);
    glx.destroy_context(c->dpy, c->ctx);
  }
  if (c->offscreen) {
    if (c->window) glx.destroy_pbuffer(c->dpy, c->window);
    if (c->dpy) c->close_display(c->dpy);
  }
  heap_delete(c);
}

void gl_context_swap(GLContext* c) { glx.swap_buffers(c->dpy, c->window); }

void gl_context_swap_interval(GLContext* c, int interval) {
  if (c->swap_interval_ext) c->swap_interval_ext(c->dpy, c->window, interval);
  else if (c->swap_interval_mesa) c->swap_interval_mesa((unsigned)interval);
}

}  // namespace iw::gpu
