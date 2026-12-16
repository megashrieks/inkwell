// The UI stack for bench executables (unity build): text, icons, the UI modules, the runtime and the
// CPU rasterizer, then the harness and base. Include it last.
#include "gfx/raster.cpp"
#include "gfx/stroke.cpp"
#include "gfx/svg.cpp"
#include "text/font.cpp"
#include "text/fonts.cpp"
#include "text/glyph_atlas.cpp"
#include "text/linebreak.cpp"
#include "text/bidi.cpp"
#include "text/shape.cpp"
#include "text/text_layout.cpp"
#include "text/boundaries.cpp"
#include "text/text_block.cpp"
#include "ui/theme.cpp"
#include "ui/classes.cpp"
#include "ui/cascade.cpp"
#include "ui/layout.cpp"
#include "ui/tree.cpp"
#include "ui/paint.cpp"
#include "ui/events.cpp"
#if IW_OS_WINDOWS
// This headless runtime has no native windows or live IME sequences.
bool iw::platform::ime_detail::live_sequence(u64) { return false; }
#endif
// No platform loop runs posted tasks here, so a frame's hold has nothing to defer.
iw::platform::PostedHold::PostedHold() {}
iw::platform::PostedHold::~PostedHold() {}
#include "ui/overlay.cpp"
#include "ui/icons.cpp"
#include "ui/anim.cpp"
#include "ui/gesture.cpp"
#include "ui/runtime.cpp"
#include "ui/a11y.cpp"
#include "ui/window.cpp"
#include "ui/images.cpp"
#include "codec/inflate.cpp"
#include "codec/png.cpp"
#include "codec/jpeg.cpp"
#include "codec/image.cpp"
#include "ui/text_edit.cpp"
#include "ui/text_input.cpp"
#include "ui/static_selection.cpp"
#include "ui/footprint.cpp"
#include "gpu/gpu.cpp"
#include "gpu/gpu_cpu.cpp"
namespace iw::bench {
usize sizeof_layout_cache() { return sizeof(ui::LayoutCache); }
}  // namespace iw::bench
#include "unity_base.inc"
#include "text/native_shape.cpp"
