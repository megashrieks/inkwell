#pragma once
// Events: converts platform input into UI events (ui/dom.h), dispatches them through the element
// tree like the DOM, and maintains the interaction state the cascade styles (hover, active, focus
// bits on elements). Also scrolling: the wheel, thumb dragging, track paging, scroll_into_view,
// scroll snapping (scroll_snap).
//
// Pointer: events target the topmost element under the pointer (hit_test, reverse paint order);
// text nodes (ui/dom.h is_text_node) are never targets, their parent is, like in the DOM (the
// cursor still follows the text: the I-beam over text).
// Pressing a button captures the pointer: moves and the release go to the pressed element until
// every button is up (set_pointer_capture redirects them explicitly). When the window loses focus
// during a press, or the captured element is destroyed (it gets the event while still attached),
// the captured element gets PointerCancel instead of the release. Hover follows
// the pointer: StateHover on the hovered element and its ancestors, PointerLeave on the elements
// left (innermost first) and PointerEnter on the ones entered (outermost first). StateActive marks
// the element pressed with the primary button and its ancestors until release. A click fires on
// the nearest common ancestor of the press and release targets (down and up on the same element or
// a descendant clicks that element), DoubleClick after the second click (the platform counts
// clicks), and ContextMenu on the secondary button (on release on Windows, on press elsewhere,
// like browsers). The Menu key and Shift+F10 (a KeyDown no handler prevented) dispatch ContextMenu
// on the focused element too, with no button and pos at the middle of its visible box.
// Touch and pen (Event::pointer: the pointer's id, type, pressure, tilt, pen buttons): a touch
// contact or a pen that presses or moves while no press is under way becomes the primary pointer,
// like the mouse: hover, StateActive, focus, clicks and text selection follow it (a lifted contact
// leaves the window: nothing stays hovered). Contacts and pens that press while another pointer is
// pressed get their own press: implicit capture to the pressed element, PointerDown, PointerMove
// and PointerUp (or PointerCancel) carrying their Event::pointer.id, their own drags (use_drag,
// ui/gesture.h: two fingers drag two sliders), and no hover, active state, focus or click. A mouse
// press while a contact or a pen holds the primary pointer cancels that press (PointerCancel).
// Touch panning: a touch press no drag claimed that moves 8 px pans the nearest scroll container
// in the pressed element's containing block chain that can scroll along the movement's main axis,
// when the touch-action of the elements up to it allows that axis (Style::touch_action:
// touch-none, touch-pan-x, touch-pan-y); the press gets PointerCancel, and the container follows
// the contact until it lifts. Movement past a scroll limit continues in the containing
// scrollable ancestor (always: overscroll-behavior is not supported). A contact that lifts moving
// at 100 px/s or more (its last 100 ms) flings: the container glides on, slowing down
// exponentially (a 2000 px/s release glides about 640 px and rests 1.5 s later), until any new
// press stops it (that tap clicks nothing). The glide stops at the container's limit, or, when the
// pan itself moved an ancestor, carries on there. No glide with reduced motion
// (MediaPrefs::reduced_motion), after a contact rested over 50 ms, or for the mouse and pens.
// A container with snap stops (scroll_snap) glides to the stop its way instead, in the same time,
// and a pan that does not fling settles on the nearest stop.
// Nested drags claim first: a slider in a carousel takes
// the contacts that start on it, a vertical swipe over a horizontal carousel pans the page.
// Elements inside a disabled element (StateDisabled) receive no pointer events, and still hide the
// elements below them (the hit test stops there). Events come in pairs though: an element that got
// PointerEnter or PointerDown still gets its PointerLeave, the moves while pressed and PointerUp
// after becoming disabled (a tooltip on a button that disables itself closes).
//
// Focus: on pointer down (unless prevented) the nearest focusable ancestor-or-self of the target
// takes focus, or the focus goes away. Tab and Shift+Tab move it through the tab order. StateFocus
// on the focused element, StateFocusVisible when the focus came from the keyboard (always for
// text inputs), StateFocusWithin on it and its ancestors. Changes dispatch Blur and FocusOut on the
// element losing focus, then Focus and FocusIn on the one gaining it. Keys and text go to the
// focused element, else the root. A focused button clicks on Enter (press) and Space (release),
// with Event::clicks 0 like the DOM's keyboard clicks. A click on a submit button (a Button in a
// Form whose type is submit or absent) that no handler prevented submits the form: Submit
// dispatches on the Form (see click()).
// When the focused element can no longer take focus (disabled, hidden, not rendered anymore),
// events_update and the next key or text input drop it without events (the browsers' focus fixup).
//
// Wheel: Wheel events go to the target (bubbling); unless prevented, the nearest scroll container
// in its containing block chain that can scroll in the wheel's direction scrolls (overflow scroll or
// auto), a Scroll event follows (not bubbling), and its overlay scrollbars show for a while.
// On a container with snap stops (scroll_snap) a notch goes to the next stop its way, and a
// touchpad's scrolling settles on the nearest stop once it pauses.
//
// Modal layers: while Document::modal is set (the overlays module's topmost open modal layer,
// ui/overlay.h), the content that paints below it is inert (is_inert), like the page behind an HTML
// modal dialog: a press, a move or a wheel over it hits nothing (the document listeners still hear
// presses, with a null target), it cannot take focus, Tab cycles through the modal layer and the
// layers after it only, and the wheel never scrolls its scroll containers (the scroll lock).
//
// The inert attribute (StateInert, HTML inert): an element that has it and its subtree take no
// pointer events (unlike modal inertness, a press, a move or a wheel there reaches what paints
// below, as with pointer-events: none), cannot take focus (a focused one loses it like a disabled
// one) and are not in the tab order. A route page leaving with its exit animation is inert.
//
// Every state change goes through mark_dirty(el, DirtyStyle) (the cascade restyles), scroll
// changes through mark_dirty(el, DirtyPaint).
#include "ui/paint.h"

namespace iw::ui {

// DOM dispatch: capture handlers from the root down to the target's parent, the target's handlers
// (capture ones first), then, for bubbling types, the other handlers from the parent up to the
// root. The path is fixed before the first handler runs. stop_propagation lets the current
// element's remaining handlers run, then stops; prevent_default is reported in e.prevented.
// Returns whether any handler ran. With a document, its listeners (add_document_listener) take part
// too, and e.target may be null: only they hear the event then.
bool dispatch(Document* doc, Event& e);
// dispatch without its capture pass: the target's handlers that are not capture ones, then, for
// bubbling types, the handlers from the parent up to the root and the document's bubbling
// listeners. For an event that a capture handler held back (stopped and prevented) to deliver
// later, after its capture pass already ran: each handler hears it once. e starts unstopped (a new
// Event, or the held one with stopped and prevented cleared). A pointer event reaches the press it
// was part of, which it neither begins nor ends again. Returns whether any handler ran.
//
//   // A capture handler holds a key: e.stop_propagation(); e.prevent_default(); then, later:
//   Event late{.type = EventType::KeyDown, .target = target, .key = key, .mods = mods};
//   dispatch_bubbling(doc, late);
//   key_default(doc, late);  // Tab moves the focus unless a bubbling handler prevented it
//   // Its KeyUp, held while the KeyDown waited, follows: Space clicks the button it pressed.
//   Event up{.type = EventType::KeyUp, .target = target, .key = key, .mods = mods};
//   dispatch_bubbling(doc, up);
//   key_default(doc, up);
bool dispatch_bubbling(Document* doc, Event& e);
// What events_handle does after a key's handlers. After a KeyDown that no handler prevented: Tab
// and Shift+Tab move the focus, the Menu key and Shift+F10 dispatch ContextMenu, Enter clicks a
// focused button and Space presses it, and arrows and paging keys scroll a focused scroll
// container. After a KeyUp: the release of the Space that pressed a button ends the press (the
// button is no longer active) and clicks the button, unless a handler prevented the release or the
// focus left the button. Nothing for other types. For a held key: dispatch_bubbling, then this;
// hold its KeyUp as long as the KeyDown waits, so Space's click follows its press.
void key_default(Document* doc, const Event& e);
// PointerEnter, PointerLeave, Focus, Blur and Scroll do not bubble.
bool event_bubbles(EventType t);

// Document listeners, like the DOM's document.addEventListener: every event dispatched in doc
// reaches them (input through events_handle, focus changes, dispatch(doc, e); Scroll from the
// wheel and scrollbar drags, not scroll_to's, which has no document), including presses and
// releases over no element (PointerDown and PointerUp with a null target). Capture listeners run
// first, in registration order, before any element's capture handlers; bubbling listeners run
// last, after the root's bubbling handlers, for event types that bubble. They are one node above
// the root: stop_propagation in one skips the elements (or the bubbling listeners), not the rest of
// its pass. Listeners see e.current == null. The listeners an event reaches are fixed before the
// first one runs, so listeners may add and remove listeners. Window-level shortcuts (a router's
// back and forward keys and mouse buttons) and overlays (dismissal on Escape or a press outside, a
// tooltip closing when its trigger scrolls) use them. Returns the id for remove_document_listener
// (never 0). Steady state allocates nothing.
u32 add_document_listener(Document* doc, EventType type, Fn<void(Event&)> fn, bool capture = false);
void remove_document_listener(Document* doc, u32 id);

struct EventResult {
  bool handled = false;  // a handler ran, or state, focus or scrolling changed: run a frame
  // A handler called prevent_default on the event dispatched for it (PointerDown, KeyDown, KeyUp,
  // Text): the caller skips its own default action (text insertion, shortcuts, starting a selection).
  bool prevented = false;
  // What the event was dispatched to: the pressed element (MouseDown), the focused element or the
  // root (keys, text). Null when nothing got it (a press on nothing or on a disabled element).
  Element* target = nullptr;
  platform::Cursor cursor = platform::Cursor::Arrow;  // for window_set_cursor
  // Whose press a pointer event (MouseDown, MouseMove, MouseUp, MouseCancel) was part of: the
  // primary pointer's (text controls select with it), another contact's or pen's, or a touch pan
  // (the press is over: a text selection drag stops). Takeover: a mouse press that cancelled the
  // touch or pen press the primary pointer had, and is the primary press now (a selection drag of
  // the old press stops before it).
  enum class PointerRole : u8 { Primary, Secondary, Pan, Takeover };
  PointerRole pointer_role = PointerRole::Primary;
};

// Handles a platform event of the window showing doc. Window events (Resize, Scale, Close, Expose)
// are the app's and return unhandled. e.time (0: now) drives the overlay scrollbar timers.
EventResult events_handle(Document* doc, const platform::Event& e);
// Hit tests again at the resting pointer and updates hover (PointerEnter/Leave) and the cursor,
// and drops the focus of an element that can no longer have it: call after a paint when the tree,
// the styles or the layout changed under a pointer that did not move. rehit false: what is under
// the pointer did not move (only colors and the like changed): no hit test, hover stays.
// Pass the frame timestamp for layout-driven re-hits (0: use the owning UI clock).
EventResult events_update(Document* doc, bool rehit = true, u64 now = 0);
// A scroll offset changed (scroll_to, scroll_into_view, keys, a scrollbar) since the last hit test
// at the resting pointer: what is under it may have moved without a style or layout change.
bool events_scrolled(const Document* doc);
// For code that writes a scroll offset directly (Element::set_scroll) instead of scroll_to.
void events_note_scroll();

// Focusable: Button, Input, TextArea and A with href by default, or el->focusable, or
// tab_index >= 0; never when disabled, invisible, not rendered (display: none on it or an ancestor)
// or inside an inert subtree (StateInert). In the tab order: tab_index >= 0, or tab_index == -1 for
// the elements focusable by default; tab_index < -1 keeps a focusable element out of it (HTML
// tabindex="-1").
bool is_focusable(const Element* el);
bool is_tabbable(const Element* el);
// Whether el is in an explicitly inert subtree (the inert attribute), or is behind the
// document's modal layer (Document::modal). An element behind the modal is neither the
// boundary, inside it, nor in a subtree that paints above it. Below the common ancestor of el and
// the boundary, the outermost positioned element or stacking context of each path ranks the two
// subtrees like CSS paint order (z-index: negative, in flow, 0 and auto, positive; then tree order),
// so the top layer's later layers and its higher tiers (toasts) stay interactive while the page and
// the layers opened before the boundary are inert. Inert elements get no pointer events (a hit on
// one hits nothing), cannot take focus (focus() ignores them, a focused one loses the focus like a
// disabled one), and their scroll containers ignore the wheel. Tab walks from the boundary on in
// tree order (focus_next). O(depth).
bool is_inert(const Document* doc, const Element* el);
// Moves the focus to el (null: blur), dispatching the focus events. visible: show the focus
// (StateFocusVisible), as after keyboard navigation; text inputs always show it.
void focus(Document* doc, Element* el, bool visible);
// The last input was a key press rather than a pointer press: what components pass as visible
// when they move the focus themselves (arrow keys in a menu show it, a click handler does not).
bool last_input_keyboard(const Document* doc);
// Blurs el if it has focus (null: whatever has focus).
void blur(Document* doc, Element* el = nullptr);
// Tab navigation: positive tab_index ascending first, then 0 in tree order; wraps around. From an
// element outside the tab order (a focusable container, a button disabled while focused), or with
// nothing focused from where the focus was last (the element that lost it, a pressed element that
// could not take it), the next candidate after that element in tree order (the previous one
// backward). The new focus scrolls into view (scroll_into_view), like browsers do. Returns the
// newly focused element (null when nothing is tabbable, or when its focus or scroll handlers moved
// the focus elsewhere, released it or closed the document).
Element* focus_next(Document* doc, bool backward);
// Keyboard navigation's move: focuses el (shown, like after a key) and scrolls it into view. The
// focus and scroll handlers run application code that may release el or root (when given), move
// the focus or close the document: el scrolls only if the document, el and root survived and el
// still has the focus, and it returns whether that still holds after the scroll. Callers read
// nothing the handlers may have released afterwards.
bool focus_into_view(Document* doc, Element* el, Element* root = nullptr);

// How scroll_to moves: Instant jumps; Smooth eases there in 200 ms on the runtime's frames
// (instant with reduced motion, MediaPrefs::reduced_motion, or for a document no Runtime owns).
// Any user scrolling or instant scroll of the container stops a smooth scroll where it is.
enum class ScrollBehavior : u8 { Instant, Smooth };
struct ScrollOptions {
  ScrollBehavior behavior = ScrollBehavior::Instant;
  bool snap = false;  // go to el's stop (scroll_snap) nearest offset instead of offset itself
};
// Scrolls a scroll container to offset (clamped to [0, scroll_max]), dispatching Scroll in its UI's
// document (its listeners run too). Returns false when nothing moved (Smooth: when it will not).
//   scroll_to(carousel, {carousel->scroll().x + 300, 0}, {.behavior = ScrollBehavior::Smooth, .snap = true});
bool scroll_to(Element* el, V2 offset, const ScrollOptions& options = {});

// Scroll snapping, like a CSS mandatory scroll snap with explicit positions: stops are scroll
// offsets (logical px, physical like Element::scroll(): x 0 is the content's left end, in right to
// left content too) along each axis that the user's scrolling of a scroll container comes to
// rest on. A wheel notch, an arrow key, Page Up/Down, Home/End and a press on the scrollbar track
// go to the next stop their way (counted from where a smooth scroll to a stop is heading: quick
// notches skip ahead); a touchpad's precise wheel, a thumb drag and a touch pan follow the input
// freely, then settle on the nearest stop (the touchpad 120 ms after its last delta or once its
// deltas go to another container, the others on release); a fling glides to a stop its way, its
// distance stretched or shortened to end there in the same time. Settling is a smooth scroll
// (ScrollBehavior::Smooth); when another container's smooth scroll or fling starts meanwhile, the
// settle or glide ends on its stop at once. Stops are clamped to [0, scroll_max] when used, in any
// order, duplicates allowed; an axis without stops scrolls freely. scroll_to (unless
// ScrollOptions::snap), scroll_into_view and focus reveals land exactly where asked.
struct ScrollSnap {
  Slice<const f32> x;
  Slice<const f32> y;
};
// Replaces el's stops with a copy of snap's (both empty clears them). el must be a scroll
// container in doc; the stops are dropped when el is destroyed. Scroll containers without stops
// do no extra work (input tests one count) and keep their size.
//   static const f32 pages[] = {0, 300, 600, 900};
//   scroll_snap(doc, carousel, {.x = {pages, IW_COUNT(pages)}});
// Misuse (an element that is not a scroll container: kept, they apply once it scrolls; a stop that
// is not finite: dropped) is counted in detail::g_scroll_snap_misuses and logged once in debug
// builds.
void scroll_snap(Document* doc, Element* el, const ScrollSnap& snap);
namespace detail {
extern u32 g_scroll_snap_misuses;
}
// Scrolls the scroll containers in el's containing block chain the least amount that shows its
// border box (CSS block/inline "nearest"). Uses the current layout. Their Scroll handlers may
// release el, a container or the document: the walk stops after the scroll that did. Returns
// whether anything moved.
bool scroll_into_view(Element* el);
// Scrolls the scroll containers in el's containing block chain so r (window logical px, a part of
// el such as a line of its text) shows: aligned vertically (ScrollAlign, ui/dom.h), the least amount
// horizontally.
bool scroll_rect_into_view(Element* el, Rect r, ScrollAlign align = ScrollAlign::Nearest);

// Pointer moves and releases go to el until the buttons are up or the capture is released.
// Replacing or releasing capture during a press sends PointerCancel to the old target. Each
// pointer has its own capture: pointer is the Event::pointer.id of the press's events, or
// kPrimaryPointer (the primary pointer's: the mouse, or the contact that pressed first). A pointer
// that is not down (a contact that lifted, even the primary one's) is ignored and logged once in
// debug builds (detail::g_stray_pointer_capture); releasing its capture does nothing.
//
//   el->on(EventType::PointerDown, [doc](Event& e) {
//     set_pointer_capture(doc, e.current, e.pointer.id);  // this finger's moves come here
//   });
constexpr u32 kPrimaryPointer = ~0u;
void set_pointer_capture(Document* doc, Element* el, u32 pointer = kPrimaryPointer);
void release_pointer_capture(Document* doc, u32 pointer = kPrimaryPointer);
namespace detail {
extern u32 g_stray_pointer_capture;
}
// The press under way clicks nothing: its release synthesizes no Click or DoubleClick, wherever it
// lands (a gesture that used the press, such as a drag, consumes it). The next press clicks again.
// Call it during the press (its PointerDown, PointerMove and PointerUp handlers); anywhere else,
// such as the Click it would have stopped, it does nothing and logs once in debug builds
// (detail::g_stray_consume_press counts those calls). Called from another touch contact's or
// pen's handler, it leaves the primary press alone.
//
//   el->on(EventType::PointerMove, [doc, from](Event& e) {
//     if (len(e.pos - from) > 4) consume_press(doc);  // a drag now: the release clicks nothing
//   });
void consume_press(Document* doc);
namespace detail {
extern u32 g_stray_consume_press;
}
// The element the press under way started on, or null, and its button. During a PointerUp it is
// the press that release ends: a menu opened by a press on its trigger selects the item that same
// press is released over, not one a stray release lands on.
Element* pointer_press(Document* doc, platform::MouseButton* button = nullptr);
// Whether the press a PointerDown carries (Event::press) may still activate what it pressed. Its
// activation starts before any handler hears the press and ends with the release of its button, a
// newer press of the same pointer, the press cancelled (the window lost focus or the mouse
// capture, a touch pan took it), Escape pressed anywhere, or its target becoming disabled or inert
// (a disabled ancestor, the inert attribute, a modal layer opening above it), even if that is
// undone later. Each pointer has its own: a second finger's press neither ends nor is ended by a
// first finger's (one press id counter serves all pointers, so an id names one press). Code that
// runs other handlers before acting on a press (releasing capture sends PointerCancel) checks it
// afterwards:
//   u32 press = e.press;
//   release_pointer_capture(doc, e.pointer.id);
//   if (!press_active(doc, press)) return;  // released, replaced, cancelled or disabled meanwhile
bool press_active(const Document* doc, u32 press);
// Ends the activation of the presses under way (press_active, any pointer's) that started on el or
// inside it: a control whose committed state changed under the press (a Select with a new value)
// does not act on it, even if its own PointerDown handler has not run yet.
void end_press_on(Document* doc, const Element* el);

// Activates el like a keyboard click (Click with clicks 0, as Enter on a button) followed by its
// default action: a submit button (a Button inside a Form whose type is submit or absent) submits
// its form. Pointer and keyboard clicks run the same default action. Returns whether a handler ran.
bool click(Document* doc, Element* el, u8 mods = 0);
// Dispatches Submit on form (Event::related: the submit button, null without one).
void submit(Document* doc, Element* form, Element* submitter);
// The Form an element belongs to (its nearest Form ancestor), or null.
Element* form_of(Element* el);
// A Form's default button (implicit submission): its first Button in tree order whose type is
// submit or absent, or null.
Element* default_button(Element* form);

// Wheel notches to px (logical): 100 px per notch on Windows and Linux like Chrome; on macOS 40 px
// per line, and precise (touchpad) deltas are points. +y scrolls down. Shift+wheel scrolls
// horizontally (not on macOS, which does it itself).
V2 wheel_delta(const platform::Event& e);
platform::Cursor platform_cursor(CursorKind k);
// The computed cursor takes precedence. Auto shows an I-beam for text inputs, editable text (the
// nearest contenteditable attribute wins), and selectable static text outside select-none subtrees.
platform::Cursor cursor_for(const Element* el);

// Call before destroying an element (while it is still in the tree): drops the references the
// input state holds to it or its descendants (hover moves to its parent, focus is lost without
// events like the browsers' focus fixup).
void events_release(Document* doc, Element* el);
// The Document::on_destroy fix-up for one element (reported children before parents, while
// attached): the hover moves to its parent, with a PointerLeave when it got a PointerEnter (events
// come in pairs); a focus on it goes without events (focus-within leaves the surviving ancestors,
// Tab continues from its parent); a press on it is cancelled (active, capture, Space, scrollbar
// drag).
void events_destroyed(Document* doc, Element* el);
// An element became disabled or inert, or a modal layer's boundary moved: a press whose target is
// now disabled or inert loses its activation (press_active), whichever pointer pressed it.
void events_press_blocked(Document* doc);
void events_shutdown(Document* doc);

}  // namespace iw::ui
