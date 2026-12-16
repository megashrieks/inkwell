#pragma once
// Runtime: the frame pipeline of one UI. Owns the document, the component tree (Ui), the glyph
// atlas text and icons draw from, and the frame's draw list, and wires the modules together:
//
//   frame():  finished image loads and decodes (ui/images.h) -> timers -> animations (transitions
//             and keyframes take their values at the frame's time; exits that end unmount their
//             content in this frame's render) -> render (dirty
//             components) -> styles (style changes start transitions) -> layout (text measured
//             through TextLayouts kept on Element::text_layout, text controls through the text
//             input module) -> container query recheck -> layout effects -> overlays (anchored
//             content follows its anchor, focus scopes move the focus: ui/overlay.h) -> text input
//             (focus, caret into view, blink) (they may render again, or restyle and lay out again:
//             back to the render) -> image upload -> paint (damage only, text and icons into the
//             glyph atlas) -> atlas upload -> backend render -> commit budget-selected thumbnails
//             from this paint -> effects -> hover refresh under a resting pointer
//             (when the tree, styles or layout changed, or anchored content moved)
//   input():  a platform event -> events (hit testing, DOM dispatch, hover, focus, scrolling) -> the
//             text input module's default actions (editing, selection, input methods); handlers
//             set state, which schedules the next frame
//
// Everything is incremental: a frame visits only what the dirty bits reach, paints only the damage
// and renders nothing when nothing changed. Without input, timers or animations no frame runs at
// all (wake_at() is 0): an idle app uses no CPU. While something animates on screen (ui/anim.h),
// wake_at() asks for the next frame one display frame later; a host whose present waits for
// vsync asks at once instead (AppWindow does, so frames follow the display's refresh). A focused
// text control's blinking caret asks for a frame per blink (damaging the caret only) and stops
// blinking after a while without input.
//
//   ui::Runtime rt;
//   rt.resize({1280, 800}, 1.5f);
//   rt.mount(App);
//   rt.frame(backend);  // when content requests a frame
//   if (!rt.trim_idle(backend)) rt.frame(backend);  // when only rt.wake_at() came due
//
// ui/app_window.h runs a Runtime in a window (startup, frame requests, cursors); the testing toolkit
// (ui/testing.h) runs one headless, optionally with the CPU rasterizer for pixels.
//
// Ownership: element text layouts are created on first measurement. Short labels use size-classed
// slabs; matching text and shaping styles can reuse a live label's run, but never its lines.
// Fitting compact labels paint without a line array; explicit geometry queries materialize it.
// Mounted menu content can recycle bounded heap backing buffers across closes, never slab blocks.
// Layouts are freed when their element is destroyed; the destroy hook (Document::on_destroy)
// also releases what overlays, events, layout, paint, the text input module (TextField) and the
// cascade (style_release: interned styles are reference counted) keep on the element.
// One thread (the UI thread).
#include "gpu/gpu.h"
#include "text/glyph_atlas.h"
#include "ui/anim.h"
#include "ui/cascade.h"
#include "ui/events.h"
#include "ui/layout.h"
#include "ui/text_input.h"
#include "ui/theme.h"
#include "ui/tree.h"
#include "ui/window.h"

namespace iw::text {
struct FontCollection;
namespace label_internal { struct LabelStore; }
}

namespace iw::ui {

namespace runtime_detail { struct FrameRequestBatch; }

// The frame interval animations ask for when nothing else paces frames (wake_at(), Screen): 60 Hz.
constexpr u64 kAnimFrameNs = 16666667;
// How long a runtime stays idle before its backend trims (Runtime::trim_at).
constexpr u64 kTrimIdleNs = 2'000'000'000;

struct RuntimeOptions {
  text::FontCollection* fonts = nullptr;  // text and icons; null: the system fonts (text::fonts_system)
  i32 atlas_size = 1024;                  // glyph atlas side in texels, grows up to atlas_max
  i32 atlas_max = 4096;
  MediaPrefs media;                       // prefers-reduced-motion, pointer: coarse
  // Transitions and finite keyframe animations jump to their end state at once (reduced motion
  // does the same; infinite animations still run). The testing toolkit's default: end states
  // without stepping time.
  bool instant_animations = false;
  // FrameStats keeps each stage's time (timers_ms to effects_ms, paint.update_ms and emit_ms): a
  // clock read per stage, about 14 a frame. Off, only total_ms is measured. For statistics displays,
  // traces and benchmarks of the stages.
  bool stage_times = false;
  // The clock of timers, animations, overlay scrollbars and input events (time_ns units). Null:
  // time_ns. The testing toolkit installs a fake clock.
  Fn<u64()> now;
};

// Light or dark: the system's choice, followed live, or the app's.
enum class ThemeMode : u8 { System, Light, Dark };

// The mode's settings word: "system", "light" or "dark".
Str theme_mode_name(ThemeMode mode);
// Reads a settings word, exactly "system", "light" or "dark". Anything else, for example "Dark" or
// "blue", returns false and leaves *mode unchanged.
bool theme_mode_parse(Str text, ThemeMode* mode);

// One controller per runtime: the mode and the theme, a row of themes() (ui/theme.h). A component
// can capture the pointer in its event handlers:
//   Theme* theme = use_theme();
//   return Button({.on_click = [theme] { theme->set_mode(ThemeMode::Dark); }}, "Go dark");
// rt.theme.set_row(*theme_find("blue")) paints Blue's light row, or its dark row when dark() is
// true. A theme with one mode keeps it whatever the mode: under Graphite Lime (dark only) dark() is
// true in Light mode too, and mode() still returns Light, so picking Blue next shows Blue light.
class Theme {
 public:
  Theme(const Theme&) = delete;
  Theme& operator=(const Theme&) = delete;
  ThemeMode mode() const { return mode_; }
  // The effective appearance: the mode, the system preference in System mode, or the theme's only
  // mode (true under a dark-only theme, false under a light-only one).
  bool dark() const { return dark(row()); }
  // The appearance `row` would have under the current mode: dark() asks it for row(). A picker
  // shows each theme's swatches with it: under Graphite Lime (dark only) in Light mode, dark() is
  // true but dark(*theme_find("blue")) is false, so Blue's swatches show its light row (#fafafa).
  bool dark(const ThemeRow& row) const;
  void set_mode(ThemeMode mode);
  void set_root_classes(Str classes);  // copied; classes besides the managed `dark` token
  const ThemeRow& row() const;         // Inkwell (themes()[0]) until set_row
  // The theme's palette rows color every token the window's elements do not declare (a subtree's
  // [--primary:#b91c1c] still wins). O(1) and no allocation; requests a frame when the rows change,
  // and that frame restyles every element without layout or transitions. The row must be one of
  // themes(): another address panics.
  void set_row(const ThemeRow& row);

 private:
  friend struct Runtime;
  friend Theme* use_theme(Site);
  explicit Theme(Runtime& rt) : rt_(rt) {}
  struct Watch;
  Runtime& rt_;
  Watch* watchers_ = nullptr;
  ThemeMode mode_ = ThemeMode::System;
  const ThemeRow* row_ = nullptr;  // null: Inkwell
  String classes_;
  String dark_classes_;  // "dark " + classes_: the root's classes while dark(), built once
  void publish(bool changed, bool needs_frame);
};

// Subscribes this component to changes of mode, theme row, effective darkness or root classes, and
// in System mode of the system's dark flag (Runtime::set_system_theme), until a render omits the
// hook or the component unmounts. A standalone Ui without a Runtime returns nullptr.
Theme* use_theme(Site site = Site());

// The window chrome a style gives: its background as the title bar (an opaque canvas: what the
// root's background leaves transparent is white, as frames clear it), its text color as the title
// text, its border color over the background as the border, dark when the background is. For the
// root these are the resolved --background, --foreground and --border tokens (the base layer puts
// bg-background, text-foreground and border-border there), so custom themes drive the chrome too; a
// title bar drawn by the UI takes the same tokens.
platform::WindowChrome chrome_of(const Style& root);

// What the last frame did and cost. Times are wall clock ms: total_ms always, each stage's with
// RuntimeOptions::stage_times (else 0).
struct FrameStats {
  u64 frame = 0;      // Document::frame
  u64 at = 0;         // its time (the runtime clock)
  f64 timers_ms = 0;  // due timer callbacks
  f64 anim_ms = 0;    // animations: values at the frame's time written into animated styles
  f64 render_ms = 0;  // component renders and reconciliation
  f64 style_ms = 0;   // the cascade (container rechecks included; transitions start there)
  f64 layout_ms = 0;  // layout and text measurement
  f64 paint_ms = 0;   // the dirty walk, damage and draw list emission (text and icons included)
  f64 gpu_ms = 0;     // atlas upload and the backend's render call (submission, not GPU time)
  f64 effects_ms = 0; // layout effects and effects
  f64 access_ms = 0;  // the accessibility tree's update (ui/a11y.h), while assistive technologies look
  f64 total_ms = 0;
  bool timed = false;  // the stage times were measured (RuntimeOptions::stage_times)
  u32 passes = 0;     // render, style and layout rounds (layout effects and container queries add some)
  RenderStats render;  // summed over the passes
  ResolveStats style;
  LayoutStats layout;
  PaintStats paint;
  AnimStats anim;      // at the end of the frame
  u32 text_sets = 0;   // element text layouts created or changed (text, style or scale)
  u32 glyph_rasters = 0;  // glyphs and icons rasterized into the atlas
  // Work counters: deterministic for a given change, so tests and CI budget them (timings are not).
  u64 allocs = 0;         // heap allocations on the UI thread during the frame (0 in steady state)
  u32 glyph_lookups = 0;  // glyph atlas lookups (text and icons drawn)
  u32 text_shapes = 0;    // texts shaped (new text or font style)
  u32 text_lines = 0;     // texts whose lines were built (new text or width)
  bool rendered = false;  // the backend drew damage
  bool rebuilt = false;   // the atlas grew or evicted glyphs the frame used: built twice
};

struct Runtime {
  Document doc;
  Ui ui;
  text::GlyphAtlas atlas;
  gpu::DrawList dl;
  text::FontCollection* fonts = nullptr;
  RuntimeOptions options;
  // Editing in Input and TextArea elements (ui/text_input.h). Hosts wire its platform services
  // (text_input.host: input methods, clipboard) and may tune text_input.options.
  TextInput text_input;
  FrameStats stats;  // the last frame
  platform::Cursor cursor = platform::Cursor::Arrow;  // what the pointer should show (input, frames)
  // The window shows (platform::window_visible): false while it is minimized, covered by other
  // windows or on displays that are off. Animations ask for no frames meanwhile (anim_wake_at,
  // animating); their clock runs on, so the first frame after shows them where time has got to.
  // Timers, input and state sets still run frames. Set it with set_visible, which also tells the
  // components reading ui/window.h's use_window_visible.
  bool visible = true;
  void set_visible(bool v);
  // Whether the host should follow the window's occlusion into visible: animations run, or a
  // component reads use_window_visible.
  bool wants_visibility() const;
  // Called when a frame is needed: a state set (by a handler, a timer, an effect, a posted task).
  // The host requests one (window_request_frame). Input that changes hover, focus or scrolling
  // without setting state reports it in EventResult::handled instead.
  Fn<void()> request_frame;
  // Called before timers and renders unless the frame is only for the idle trim. State set here
  // renders in this frame without requesting another: a statistics display shows the last frame's
  // numbers whenever content needs a frame, so idle stays idle.
  Fn<void()> on_frame_start;
  // Optional overlay on a damaged frame, after paint and before submission. Neither hook wakes the runtime.
  // A frame call from either hook coalesces with the current frame; it cannot consume its damage.
  Fn<void(gpu::DrawList*)> on_paint;
  // Observe the completed frame after effects and window updates.
  Fn<void()> on_frame_end;

  // ---- Theme. The root carries the class `dark` (the component's .dark tokens, like <html class="dark">)
  // when the theme is dark: in System mode when the platform's is (the host passes it with
  // set_system_theme, live), else as the mode says. Using the controller opts into managed root
  // classes. A change switches every color at once, in one frame, skipping transitions.
  //
  //   rt.theme.set_mode(ThemeMode::System);  // follow the system, live
  //   rt.theme.set_root_classes("[--background:#fdf6e3] [--foreground:#586e75]");
  Theme theme{*this};
  platform::SystemTheme system_theme;        // read-only: set_system_theme
  // The host passes platform::system_theme() before the first frame and after each
  // EventKind::SystemTheme. Its reduced_motion becomes options.media.reduced_motion
  // (prefers-reduced-motion). What leaves the theme as it was (the accent color, or anything
  // outside System mode) costs no frame. In System mode a change of `dark` renders the use_theme
  // readers again even when the window stays as it was (under Graphite Lime, dark only): what
  // they show of other themes follows it (Theme::dark(row)).
  void set_system_theme(const platform::SystemTheme& theme);
  // The window chrome in the theme's colors: chrome_of the root's style, checked at the end of
  // every frame (a pointer compare unless the root restyled). on_chrome hears each change
  // (AppWindow calls platform::window_set_chrome); a title bar drawn by the UI uses the same
  // tokens.
  platform::WindowChrome chrome;
  Fn<void(const platform::WindowChrome&)> on_chrome;
  // Before the first frame, for a window that appears before it (X11 maps the window first):
  // resolves the root's style (only the root exists before the first render) and reports the
  // chrome, so the window appears with it. Elsewhere the first frame reports it in time.
  void update_chrome();

  // ---- The window (ui/window.h). The host passes the window's state (platform::window_frame)
  // before the first frame and after each EventKind::WindowState: components reading it
  // (use_window_frame, TitleBar) render again when it changed. The regions of the window areas the
  // UI declares (a title bar drawn by the UI: its caption, its window buttons) are collected at the
  // end of each frame that changed what paints; on_hit_regions hears each change (AppWindow calls
  // platform::window_set_hit_regions). on_window_command hears what the UI asks of the window
  // (window_command: TitleBar's minimize, maximize, restore and close buttons).
  void set_window_frame(const platform::WindowFrame& f);
  Fn<void(Slice<const platform::HitRegion>)> on_hit_regions;
  Fn<void(WindowCommand, V2)> on_window_command;

  explicit Runtime(const RuntimeOptions& o = {});
  ~Runtime();
  Runtime(const Runtime&) = delete;
  Runtime& operator=(const Runtime&) = delete;

  template<auto F> void mount(const detail::ComponentProps<F>& props = {}) {
    ui.mount<F>(&doc, props);
    theme_pending = theme_managed;
  }
#if IW_DEBUG
  template<typename P> void mount(Node* (*root)(const P&), const P& props, Site site = Site()) {
    ui.mount(&doc, root, props, site);
    theme_pending = theme_managed;
  }
  void mount(Node* (*root)(), Site site = Site()) {
    ui.mount(&doc, root, site);
    theme_pending = theme_managed;
  }
  template<auto F> void mount(const LibraryComponent<F>&, const detail::ComponentProps<F>& props = {}, Site site = Site()) {
    mount(F, props, site);
  }
#else
  template<typename P> void mount(Node* (*root)(const P&), const P& props) {
    ui.mount(&doc, root, props);
    theme_pending = theme_managed;
  }
  void mount(Node* (*root)()) {
    ui.mount(&doc, root);
    theme_pending = theme_managed;
  }
  template<auto F> void mount(const LibraryComponent<F>&, const detail::ComponentProps<F>& props = {}) { mount(F, props); }
#endif
  template<typename F, typename... A> requires detail::returns_library_call<F>
  void mount(F&&, A&&...) = delete(IW_RETURNS_LIBRARY_CALL);
  template<auto L, typename P, typename... A>
  void mount(LibraryNode<L> (*)(const P&), const P&, A&&...) = delete(IW_RETURNS_LIBRARY_CALL);
  template<auto F> void mount(const detail::LibraryCallProps<F>& = {}) = delete(IW_RETURNS_LIBRARY_CALL);

  // The viewport in logical px and the device scale (window_size_px / window_scale). A new scale
  // measures every text again (line boxes round in device px).
  void resize(V2 viewport, f32 scale);
  // Handles a platform input event (keys, text, pointer, wheel, window focus). Window events
  // (Resize, Scale, Close, Expose) are the host's.
  EventResult input(const platform::Event& e);
  // Runs a frame and renders its damage with backend (null: no rendering, headless tests).
  void frame(gpu::Backend* backend);
  // At a timed wake only: release idle layers without running a frame. False: run the frame.
  bool trim_idle(gpu::Backend* backend);
  // A frame has work now: renders, effects, dirty elements, a due timer, a repaint. (Running
  // animations do not count: they ask for frames through wake_at().)
  bool pending();
  // When a frame is needed next (timers, overlay scrollbars fading out, animations: one frame
  // interval after the last frame while something moves on screen, a caret blink, the idle trim),
  // time_ns units; 0: never.
  u64 wake_at() const;
  // The animations' part of wake_at(): 0 when nothing animates (or only infinite animations off
  // screen) or the window does not show (visible).
  u64 anim_wake_at() const;
  // Something moves in the next frame (a transition or animation past its delay, on screen, in a
  // window that shows).
  bool animating() const;
  // Animations run (on screen in the document), whether or not the window shows: while they do,
  // the host follows the window's occlusion (platform::window_track_occlusion) into visible.
  bool anim_active() const;
  // The backend changed or lost its canvas (GPU takeover, device loss, an expose): textures
  // belong to the old one, everything is drawn again.
  void backend_changed();
  // Before destroying a live backend that has rendered this runtime. Otherwise that backend
  // must outlive the runtime. For an already lost backend call backend_changed instead.
  void detach_backend(gpu::Backend* backend);
  void repaint();  // everything is drawn again (expose)
  // The destroy hook installed as Document::on_destroy: animations (anim_release), overlays
  // (pointers to it), events (hover moves to the surviving parent with its PointerLeave, focus
  // fixup, press cancelled), paint (damage, cache), layout (cache), the element's text layout and
  // its styles (style_release). Public for tests that replace the hook and chain it.
  void element_destroyed(Element* el);
  // The runtime clock.
  u64 now() const;

  // ---- Text and icons (the callbacks the pipeline installs; public for tests and tools).
  // The element's text layout with current line geometry at its logical content width, ready for
  // hit testing, caret and selection queries. Text inputs use their TextField's block instead.
  TextLayout* text_of(Element* el);
  MeasuredText measure_text(Element* el, f32 width);
  StrutMetrics font_metrics(const TextStyle& ts);
  Rect text_ink(const Element* el);
  void draw_text(const ContentPaint& cp);
  void draw_icon(const ContentPaint& cp);

  // ---- Internal.
  LayoutContext layout_ctx;
  PaintContext paint_ctx;
  HashMap<u64, StrutMetrics> struts;  // font_metrics cache
  text::label_internal::LabelStore* label_store = nullptr;
  bool absorb_requests = false;  // inside the render passes of a frame: requests need no new frame
  runtime_detail::FrameRequestBatch* request_batch = nullptr;  // outermost input/resize/frame
  void request_work_frame();
  u64* host_wake_slot = nullptr;  // owned by the native window; cleared before its destruction
  void arm_work_wake();
  void schedule_work();
  bool repaint_all = true;       // the next frame damages everything
  // When the backend lets go of what only a later frame would reuse (Backend::trim: layer targets):
  // kTrimIdleNs after the last frame drawn while nothing asks for another; 0 when not idle or
  // nothing is held. A hover moments later finds its targets still there.
  u64 trim_at = 0;
  // The glyph atlas's textures a render thread could not create (Backend::texture_failed): when
  // they are created again (content_wake_at wakes the frame that does).
  text::AtlasRecovery atlas_recovery;
  u64 content_wake_at() const;  // wake_at() without the trim
  mutable u64 anim_deadline = 0;
  u64 animation_deadline() const;
  u32 text_sets = 0;             // text input or style updates to cached layouts this frame
  bool theme_managed = false;    // opted in: the runtime owns the root's classes
  bool theme_pending = false;    // a theme call came before the root existed: the next frame applies it
  bool chrome_reported = false;  // on_chrome heard `chrome`
  const Style* chrome_style = nullptr;  // the root style `chrome` comes from
  u32 chrome_generation = 0;            // and style_generation() then
  bool apply_theme();   // updates the classes without calling the host; true if the root needs a frame
  void report_chrome(); // `chrome` from the root's style; on_chrome when it changed

 private:
  u32 backend_generation_ = 0;
};

namespace runtime_detail {
// Synchronize the label's inputs without requesting line geometry (measurement, ink and paint).
TextLayout* prepare_text(Runtime& rt, Element* el);
}

}  // namespace iw::ui
