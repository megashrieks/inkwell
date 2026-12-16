#pragma once
// What a GPU backend needs to draw into a platform window: platform::window_native returns it.
// Windows: the HWND itself. X11: a pointer to X11Native. No OS headers here (both the platform
// layer and the backends include this).
#include "base/core.h"

namespace iw {

struct X11Native {
  void* display = nullptr;  // Display*
  unsigned long window = 0;  // Window
  void* visual = nullptr;    // Visual* of the window (the default visual, TrueColor)
  unsigned long visual_id = 0;
  int depth = 0;
  int screen = 0;
  // Copies rect (x, y, w, h) of a top-down image of 0xAARRGGBB pixels (stride in pixels, at least
  // y + h rows) to the same rect of the window. The CPU backend presents with it (XPutImage).
  void (*put_image)(const X11Native* self, const u32* pixels, i32 stride, i32 x, i32 y, i32 w, i32 h) = nullptr;
};

struct MacNative {
  void* view = nullptr;   // NSView*, layer-backed and flipped (y down)
  void* layer = nullptr;  // CALayer* of the view: CPU frames become its contents, GPU layers go inside
  f32 scale = 1;          // backing scale factor
  // Shows a whole top-down canvas of 0xAARRGGBB premultiplied pixels (stride in pixels) as the
  // view's content. The CPU backend presents with it.
  void (*put_image)(const MacNative* self, const u32* pixels, i32 stride, i32 w, i32 h) = nullptr;
};

}  // namespace iw
