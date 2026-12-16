#pragma once
// The window around a UI, for components: its state (active, maximized, fullscreen, who draws the
// title bar: platform::WindowFrame) and the areas of a title bar drawn by the UI, which the
// platform answers the system's hit tests with (platform::HitArea: the caption that moves the
// window, the window buttons). ui/components/titlebar.h is such a bar.
//
//   Node* Bar() {
//     const platform::WindowFrame& f = ui::use_window_frame();  // renders again when it changes
//     Ref<Element*> areas = ui::use_window_areas();
//     return div("flex h-10 items-center data-[active=false]:text-muted-foreground",
//                   txt("px-3 text-sm", "Files"),
//                   Button({.on_click = open_menu}, "File"),  // takes input: stays the app's
//                   div("flex-1"),                              // empty: moves the window
//                   el(Tag::Button, "w-[46px] self-stretch", icon("size-4", icons::X))
//                       ->window_area(platform::HitArea::Close)
//                       ->on_click([w] { platform::window_request_close(w); }))
//         ->window_area(platform::HitArea::Caption)
//         ->data("active", f.active ? Str("true") : Str("false"))
//         ->ref(areas);
//   }
//
// Areas. An element marked with Node::window_area(area) is that area of the window over its border
// box (as painted: transforms, scrolling and clips applied), when it is inside a subtree whose root
// carries the ref of use_window_areas (the root may be marked itself). Only those subtrees are
// walked, so a document of any size costs nothing more. Inside a Caption area, the elements that
// take input are Client by themselves: focusable ones (buttons, inputs, links, tab_index) and
// those with pointer handlers (PointerDown, Click, PointerEnter...), so tabs, menus and fields in a
// title bar keep working while its empty space moves the window. Mark an element Client to keep
// something else the app's, or Caption to move the window from inside a Client area. Elements not
// displayed (display none), invisible (visibility hidden) or ignoring the pointer (pointer-events
// none) declare nothing themselves. The regions follow tree order, which is paint order in a bar:
// the last one holding a point decides (platform::hit_area_at), points in none are Client.
// The element's data-window-area attribute holds the area ("caption", "client", "minimize",
// "maximize", "close", "system-menu"), for classes such as data-[window-area=close]:hover:bg-...
//
// The runtime collects the regions at the end of each frame that changed what paints (a walk of
// the registered subtrees: tens of elements in a title bar) and reports them when they changed
// (Runtime::on_hit_regions; AppWindow passes them to platform::window_set_hit_regions). The window's
// state comes from the host: AppWindow passes platform::window_frame on every
// EventKind::WindowState (Runtime::set_window_frame), and the components reading it render again.
// The testing toolkit plays states (Screen::window_frame) and records the regions.
#include "ui/tree.h"

namespace iw::ui {

// The window's state (the host's last Runtime::set_window_frame; a default WindowFrame until then:
// the system's title bar, inactive). The component renders again when it changes.
const platform::WindowFrame& use_window_frame(Site site = Site());

// Whether the window shows (Runtime::visible): false while it is minimized or, as the host follows
// the window's occlusion while a component reads this, covered by other windows. The component
// renders again when it changes: Toaster's toasts stop their timers meanwhile.
bool use_window_visible(Site site = Site());

// A ref for the root of a subtree whose elements declare window areas (Node::window_area): attach
// it with Node::ref. Several subtrees may declare areas; their regions follow in the order the
// subtrees registered (the order their components mounted).
Ref<Element*> use_window_areas(Site site = Site());

// The data-window-area value of an area ("caption"...), and back (Client for anything else).
Str window_area_name(platform::HitArea a);
platform::HitArea window_area_parse(Str s);

// What the UI asks of its window (TitleBar's buttons). The host acts on it (AppWindow: the
// platform's window_minimize, window_maximize...), after the handler that asked returns.
enum class WindowCommand : u8 {
  Minimize,
  Maximize,
  Restore,     // from maximized back to the normal size
  Close,       // like the system's close button: the host decides (AppWindow closes)
  SystemMenu,  // the system menu at the command's position (logical px)
  Fullscreen,
  ExitFullscreen,
  SystemTitleBar,  // the system draws the title bar from now on (platform::window_set_title_bar)
  AppTitleBar,     // the UI does (a TitleBar)
};
// Called from event handlers: window_command(doc, WindowCommand::Close).
void window_command(Document* doc, WindowCommand c, V2 at = {});

// ---- Host side (the runtime and the testing toolkit call these).

struct WindowState;

// The state components read: watchers of use_window_frame render again when it changed.
void window_set_frame(Document* doc, const platform::WindowFrame& f);
const platform::WindowFrame& window_frame(const Document* doc);
// Whether the window shows, since now (time_ns): watchers of use_window_visible render again when
// it changed (Runtime::set_visible calls it).
void window_set_visible(Document* doc, bool visible, u64 now);
// A clock that stands still while the window does not show: now minus the time it spent hidden.
// Deadlines measured on it (Toaster's close timers) do not pass while the window is minimized or
// covered, even when no frame ran between the change and now. Both take the runtime's clock
// (Runtime::now(), time_ns); a now earlier than the last hide (another clock) logs once in debug
// builds (detail::g_window_clock_misuses counts those calls).
//
//   u64 started = window_shown_time(doc, rt.now());  // when the toast showed
//   bool due = window_shown_time(doc, rt.now()) - started >= 4'000'000'000ull;  // minimized time skipped
u64 window_shown_time(const Document* doc, u64 now);
namespace detail {
// Internal responsive composition: notify only when the logical viewport crosses md.
bool use_below_md();
void viewport_width_changed(Document* doc, f32 before, f32 after);
extern u32 g_window_clock_misuses;
}
// A component reads use_window_visible: the host follows the window's occlusion meanwhile.
bool window_visibility_watched(const Document* doc);
// Where window_command goes (the runtime installs its own: Runtime::on_window_command).
void window_set_command_handler(Document* doc, Fn<void(WindowCommand, V2)> fn);
// Collects the regions of the registered subtrees (after paint: the boxes are final) when the
// frame painted something (painted: paint data was recomputed) or the subtrees changed. Returns
// whether the regions differ from the last ones returned (an empty list at first is no change).
bool window_regions_update(Document* doc, bool painted);
Slice<const platform::HitRegion> window_regions(const Document* doc);
// Frees the document's window state (after unmounting: the hooks' cleanups have run).
void window_shutdown(Document* doc);

}  // namespace iw::ui
