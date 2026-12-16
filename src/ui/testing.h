#pragma once
// Headless testing toolkit for components, in the spirit of React Testing Library: mount a
// component without a window on the real frame pipeline (ui/runtime.h: styles, layout with real
// text, paint; pixels from the CPU rasterizer when asked), find elements the way a user does
// (text, role and accessible name, label, placeholder, test id), fire user events, flush renders
// and effects, drive fake timers, play the system's theme changes and print the element tree.
//
//   Screen screen;
//   screen.on_error = [](const char* m) { iw::test::fail(__FILE__, __LINE__, "%s", m); };
//   screen.mount(Counter, CounterProps{.start = 1});
//   screen.click(screen.get_by_role(Role::Button, "Increment"));
//   EXPECT(screen.query_by_text("Count: 2"));
//
// Queries: get_by_* returns the only match and reports an error (returning null) for none or
// several; query_by_* returns null for none and reports several; get_all_by_* reports none;
// query_all_by_* never reports. Text matches compare whitespace-normalized text: exact, or
// substring with Match::Substring. Elements inside aria-hidden="true" or hidden subtrees are not
// found by role.
//
// Text elements (Tag::Text) without classes are text nodes (ui/dom.h is_text_node): they
// contribute to their parent's text, and queries return the parent. Text elements with classes
// behave like a <span>.
//
// Events go through the events module as platform input does (ui/events.h): pointer events land
// at the center of the visible part of the element's box, so hit testing decides what is pressed
// or hovered (an element covered by another one, outside the window or without a box reports an
// error and gets nothing); keys go to the focused element with the module's defaults (Tab
// navigation, Enter and Space on buttons). Text controls edit through the runtime's text input
// module (ui/text_input.h) exactly as in a window: type() clicks the control, puts the caret at the
// end of its value (like user-event) and types; key() presses a key (Backspace, arrows,
// shortcuts). The module's platform services are the screen's: a private clipboard (clipboard,
// primary) and recorded input method calls. Every event is followed by act(), as frames follow
// platform events.
#include "ui/a11y.h"
#include "ui/runtime.h"

namespace iw::ui::testing {

enum class Match : u8 { Exact, Substring };

// Roles and names are the accessibility tree's (ui/a11y.h): what assistive technologies are told.
// role_of(el): the role attribute, else the implicit role of its tag and attributes; role_name(r):
// "button"...
using ::iw::ui::Role;
using ::iw::ui::role_of;
using ::iw::ui::role_name;
// Text of el's subtree (text elements concatenated).
String text_content(const Element* el);
// Accessible name (ui/a11y.h access_name): aria-labelledby, aria-label, associated label (form
// controls), alt (img), content (roles named from content), title, placeholder.
String accessible_name(const Element* el);
// The element's own disabled state (native disabled or aria-disabled="true"); null is false.
// Example: is_disabled(screen.get_by_role(Role::Button, "Save")).
bool is_disabled(const Element* el);
// Current input or textarea value, not its placeholder or display text. Null and other tags
// return an empty view. Read before editing or unmounting: the element owns the bytes.
// Example: value(screen.get_by_role(Role::Textbox, "Email")) == "a@b.c".
Str value(const Element* el);

struct Screen;

// Queries over the subtree of a scope element (the document root, or within(el)).
struct Queries {
  Screen* screen = nullptr;
  Element* scope = nullptr;  // null: the document root

  Element* get_by_text(Str text, Match m = Match::Exact) const;
  Element* query_by_text(Str text, Match m = Match::Exact) const;
  Array<Element*> get_all_by_text(Str text, Match m = Match::Exact) const;
  Array<Element*> query_all_by_text(Str text, Match m = Match::Exact) const;

  // name: the accessible name (empty: any name).
  Element* get_by_role(Role role, Str name = {}, Match m = Match::Exact) const;
  Element* query_by_role(Role role, Str name = {}, Match m = Match::Exact) const;
  Array<Element*> get_all_by_role(Role role, Str name = {}, Match m = Match::Exact) const;
  Array<Element*> query_all_by_role(Role role, Str name = {}, Match m = Match::Exact) const;

  // Form controls labelled by text (label element, aria-label, aria-labelledby).
  Element* get_by_label_text(Str text, Match m = Match::Exact) const;
  Element* query_by_label_text(Str text, Match m = Match::Exact) const;

  Element* get_by_placeholder(Str text, Match m = Match::Exact) const;
  Element* query_by_placeholder(Str text, Match m = Match::Exact) const;

  // data-testid.
  Element* get_by_test_id(Str id) const;
  Element* query_by_test_id(Str id) const;

  Element* root() const;
};

struct UnknownClass {
  Str token;
  Str component;  // available attribution including element path in debug, empty in release
};

struct ScreenOptions {
  V2 viewport = {1024, 768};  // logical px
  f32 scale = 1;              // device px per logical px
  bool pixels = false;        // render with the CPU rasterizer (Screen::pixel)
  // Run transitions and keyframe animations on the fake clock (advance() steps 60 Hz frames while
  // something animates). Off by default: transitions and finite animations jump to their end
  // states, so a hover shows its final color at once (infinite ones, like a spinner, still run).
  bool animate = false;
  bool fail_on_unknown_classes = true;  // teardown calls on_error, or panics if no handler was installed
  text::FontCollection* fonts = nullptr;  // borrowed for the screen's lifetime; null: the system fonts
};

// A mounted component on the frame pipeline, with a fake clock. Owns the runtime (the document,
// the Ui, text and paint state).
struct Screen : Queries {
  Runtime rt;
  Document& doc;  // rt.doc
  Ui& ui;         // rt.ui
  u64 clock = 1000000000;  // fake time_ns, advanced by advance()
  u32 frames_requested = 0;  // frame requests from state changes (ui.options.request_frame)
  u32 chrome_changes = 0;    // window chrome changes the runtime reported (Runtime::on_chrome, rt.chrome)
  // The window areas the UI declares (ui/window.h): the regions the runtime last reported
  // (Runtime::on_hit_regions) and how many times it did, and what the UI asked of the window
  // (window_command: TitleBar's buttons), in order.
  Array<platform::HitRegion> hit_regions;
  u32 hit_region_changes = 0;
  Array<WindowCommand> window_commands;
  gpu::Backend* canvas = nullptr;  // the CPU rasterizer (ScreenOptions::pixels)
  // Receives query, event and teardown errors. Tests route it to their failure report.
  // A handler (and anything it captures) must remain valid through Screen destruction.
  Fn<void(const char*)> on_error;
  // The text input module's platform services: the clipboard and the PRIMARY selection (written by
  // copies and pointer selections, read by pastes), and what input methods were told.
  String clipboard, primary;
  bool ime_enabled = true;  // window_set_ime_enabled
  Rect ime_rect;            // window_set_ime_rect: the caret
  u32 ime_rect_calls = 0;   // window_set_ime_rect calls (the platform hears only changes)
  u32 ime_finishes = 0;     // window_ime_finish calls (a composition committed by the app)

  Screen();
  explicit Screen(const ScreenOptions& o);
  ~Screen();
  Screen(const Screen&) = delete;
  Screen& operator=(const Screen&) = delete;

  // Screen s(ScreenOptions{.fail_on_unknown_classes = false}); s.mount(TypoView);
  // EXPECT_EQ(s.unknown_classes()[0].token, "text-forground");
  // Re-query after rendering; the strings belong to this Screen and survive unmount.
  Slice<const UnknownClass> unknown_classes() const { return unknown_.slice(); }

  template<auto F> void mount(const detail::ComponentProps<F>& props = {}) {
    rt.mount<F>(props);
    act();
  }
#if IW_DEBUG
  // Exact attempt sequence, including repeats. Accepts qualified or short function names.
  bool expect_rendered(Slice<const Str> names) const;
  template<usize N> bool expect_rendered(const Str (&names)[N]) const { return expect_rendered({names, N}); }
  template<typename P> void mount(Node* (*fn)(const P&), const P& props, Site site = Site()) {
    rt.mount(fn, props, site);
    act();
  }
  void mount(Node* (*fn)(), Site site = Site()) { rt.mount(fn, site); act(); }
  template<auto F> void mount(const LibraryComponent<F>&, const detail::ComponentProps<F>& props = {}, Site site = Site()) {
    mount(F, props, site);
  }
#else
  template<typename P> void mount(Node* (*fn)(const P&), const P& props) {
    rt.mount(fn, props);
    act();
  }
  void mount(Node* (*fn)());
  template<auto F> void mount(const LibraryComponent<F>&, const detail::ComponentProps<F>& props = {}) { mount(F, props); }
#endif
  template<typename F, typename... A> requires detail::returns_library_call<F>
  void mount(F&&, A&&...) = delete(IW_RETURNS_LIBRARY_CALL);
  template<auto L, typename P, typename... A>
  void mount(LibraryNode<L> (*)(const P&), const P&, A&&...) = delete(IW_RETURNS_LIBRARY_CALL);
  template<auto F> void mount(const detail::LibraryCallProps<F>& = {}) = delete(IW_RETURNS_LIBRARY_CALL);

  // Runs frames (renders, styles, layout, paint, effects) until nothing is pending. Image loads and
  // decodes (ui/images.h) finish within it: it waits for the workers and runs the frames their
  // results ask for, unless hold_images.
  void act();
  // Image loads and decodes stay unfinished until load_images(): the loading state is visible.
  bool hold_images = false;
  // Waits for the image loads and decodes started so far (and the ones their results start), with
  // the frames they ask for.
  void load_images();
  // Moves the fake clock forward, running a frame at every time the runtime asks for one, in order
  // (due timers, animation frames at 60 Hz while something animates as a display would ask for
  // them, caret blinks, auto-scrolling, scrollbars fading out), each with act(); ms = 0 runs the
  // frame of the current time only.
  void advance(f64 ms);
  // A new window size (logical px) and device scale, then act().
  void resize(V2 viewport, f32 scale = 1);
  // The platform's theme changed (what EventKind::SystemTheme brings a window): the runtime takes
  // it (Runtime::set_system_theme), then act().
  void system_theme(const platform::SystemTheme& theme);
  // The window's state changed (what EventKind::WindowState brings a window: maximized, inactive,
  // the title bar drawn by the UI...): the runtime takes it (Runtime::set_window_frame), then act()
  // (before mount(), the state is the first frame's).
  void window_frame(const platform::WindowFrame& f);
  // What the platform answers the system at p (logical px) from the reported regions: the area of
  // the last region holding p, Client in none (platform::hit_area_at).
  platform::HitArea hit_area(V2 p) const;

  Queries within(Element* el);

  // ---- User events (each ends with act()). Null elements report an error.
  // A primary button press and release at the element's center.
  void click(Element* el);
  void double_click(Element* el);
  void triple_click(Element* el);  // in selectable text: selects the line
  // A press and release of another mouse button at the element's center (Middle, Right, the back
  // and forward buttons X1 and X2).
  void press(Element* el, platform::MouseButton button);
  void hover(Element* el);  // the pointer moves to the element's center
  void unhover();           // the pointer leaves the window
  void focus(Element* el);  // focus from code (shown when the last input was a key)
  void blur();
  // Tab (Shift+Tab with shift): moves focus to the next (previous) element in tab order.
  void tab(bool shift = false);
  // Key press (KeyDown, KeyUp) on the focused element, or the root when none.
  void key(platform::Key k, u8 mods = 0);
  // Clicks el, puts the caret at the end of a text control's value and types text: per code point
  // KeyDown, Text (not for control characters: line feeds press Enter), KeyUp.
  void type(Element* el, Str text);
  // Pointer events at a window position (logical px), whatever is there.
  void pointer_move(V2 pos);
  void click_at(V2 pos);
  // A press or release of `button` at pos (the pointer moves there first).
  void pointer_down(V2 pos, platform::MouseButton button = platform::MouseButton::Left);
  void pointer_up(V2 pos, platform::MouseButton button = platform::MouseButton::Left);
  // A primary button drag: a press at the element's center (drag_at: at `from`), `steps` moves
  // evenly to `by` px away spread over ms of the fake clock (advance() between moves: animation
  // frames run), and the release there right after the last move.
  void drag(Element* el, V2 by, u32 steps = 10, f64 ms = 160);
  void drag_at(V2 from, V2 by, u32 steps = 10, f64 ms = 160);
  // Wheel notches at the center of el (platform::Event::wheel: +y rotates away from the user and
  // scrolls up).
  void wheel(Element* el, V2 notches);
  // Touch input: contact id (nonzero: 0 is the mouse) goes down, moves, lifts (touch_up also
  // leaves the window, as a lifted contact does) or the system takes it (touch_cancel). Contacts
  // down at once are a multi-touch gesture; touch pressure is 0.5. pointer_input sends any pointer
  // event of any pointer (a pen with pressure and tilt: platform::PointerInfo).
  //
  //   screen.touch_down(1, a);
  //   screen.touch_down(2, b);  // a second finger while the first is down
  //   screen.touch_move(2, b + V2{40, 0});
  void touch_down(u32 id, V2 pos);
  void touch_move(u32 id, V2 pos);
  void touch_up(u32 id, V2 pos);
  void touch_cancel(u32 id, V2 pos);
  void pointer_input(platform::EventKind kind, V2 pos, const platform::PointerInfo& pointer,
                     platform::MouseButton button = platform::MouseButton::Left);
  // Dispatches e to e.target through the events module (capture and bubble, no default actions).
  void dispatch(Event& e);

  // ---- Selectable static text (UserSelect::Text and UserSelect::All regions).
  // Selects the UTF-8 bytes [from, to) of text_content(el) as a pointer drag would (from > to:
  // backward), damaging the lines whose highlight changed, then act(). Fails (false) when the range
  // is not text of one selectable region.
  //
  //   screen.select_text(screen.get_by_text("Hello world"), 6, 11);
  //   EXPECT(screen.selected_text().str() == "world");
  bool select_text(Element* el, u32 from, u32 to);
  // The selected text as Ctrl+C copies it (plain text, select-none parts omitted; empty: none).
  String selected_text() const;

  // ---- Geometry and pixels.
  // The element's border box in the window (logical px): scroll offsets and translations applied.
  Rect box(const Element* el) const;
  // Checks the center of the label's cap-height-to-baseline band (or its line box if the
  // face has no cap height) against the content box, in logical px. Includes nested labels
  // and single-line input text. Icon-only controls have no text to assert.
  // screen.expect_text_centered(screen.get_by_role(Role::Button, "Save"), 2);
  bool expect_text_centered(Element* el, f32 tolerance = 2);
  // A canvas pixel (device px) of the last frame (ScreenOptions::pixels).
  Color pixel(i32 x, i32 y);

  // The element tree as indented markup: tags, classes, attributes, text. Stable: use it for
  // snapshots. el: the subtree to print (null: the document's content).
  String debug(const Element* el = nullptr) const;

  void fail(const char* format, ...) const IW_PRINTF(2, 3);
  // The last reported error (tests about the toolkit itself).
  mutable String last_error;
  mutable u32 errors = 0;

  // The runtime's destroy hook (Document::on_destroy): tests that replace the hook chain it.
  void element_removed(Element* el);

 private:
  bool fail_unknown_ = true;
  Array<UnknownClass> unknown_;
  Array<String> unknown_text_;
  void collect_unknown(const Element* el, const ClassSet* set);
  void init(const ScreenOptions& o);
  // Where a pointer reaches el: the center of its visible box, which must hit el or inside it.
  bool point_on(Element* el, const char* what, V2* out);
  void send(platform::Event e);
  Array<u8> pixels_;  // read_pixels buffer: the canvas of frame pixels_frame_ (one readback a frame)
  u64 pixels_frame_ = ~0ull;
};
}  // namespace iw::ui::testing
