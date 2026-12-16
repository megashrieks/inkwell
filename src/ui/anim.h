#pragma once
// Animations: CSS transitions and keyframe animations on the element tree, and presence (content
// that stays mounted while its exit animation runs). The runtime drives them (ui/runtime.h): they
// cost nothing when nothing animates, and while something does, each frame touches only the
// elements that animate.
//
// Transitions (CSS Transitions semantics). When the cascade changes an element's computed style
// (ResolveOptions::changed), each animatable value listed by its transition-property
// (Style::transition_props) moves from its value before the change (the current value when a
// transition already runs) to the new one, over transition_ms after transition_delay_ms with
// transition_easing (cubic-bezier, solved like browsers):
//   - colors: background, text, border, outline, decoration, fill and stroke, interpolated in
//     Oklab with premultiplied alpha (CSS Color 4: transparent to a color fades without gray);
//   - opacity, blur, border radii;
//   - box shadows, layer by layer: the compiler's list is always inset-shadow, inset-ring, ring-offset,
//     ring, shadow with transparent placeholders for the unset ones, and layers pair like browsers
//     pair those lists (a focus ring grows out of nothing under a shadow-xs); lists that pair an
//     inset layer with an outer one change at once, as in CSS;
//   - transforms: translate, scale, rotate and skew, component by component;
//   - sizes when listed (width, height, padding, margin, inset: transition-all lists them): these
//     lay the element out again every frame, nothing else does. auto and a length do not
//     interpolate: they change at once.
// A change while a transition runs starts from the current value; going back to where it came
// from is shortened like CSS does (reversing shortening factor). Text, icons and borders that get
// a transitioning color by inheritance or currentColor follow it (CSS computes their colors from
// the animated one): a ghost button's label fades with its hover color. Elements created, and
// elements of a subtree displayed again, have nothing to transition from (CSS's before-change
// style): their values start where the style puts them.
//
// Keyframe animations (Style::animation), with CSS's duration, delay, easing, iteration count (0:
// infinite), direction and fill mode:
//   spin, ping, pulse, bounce    the compiler's keyframes;
//   enter, exit                  animate-in (180 ms) settles slide-in travel at 80% of eased
//                                progress; fade, zoom and rotation finish together. animate-out
//                                (120 ms) holds resting opacity for the first 25% of eased progress
//                                while moving towards the requested exit transform.
//                                Example: "animate-in fade-in-0 slide-in-from-top-2 duration-300".
//   accordion-down/up,           height from 0 to the content's height and back.
//   collapsible-down/up          Open in 200 ms, close in 150 ms. The content's height is
//                                measured from the children's boxes of the last layout
//                                (anim_content_height), so it is right even when the content
//                                changed since the last open; it is what the reference publishes as
//                                --ui-accordion-content-height / --ui-collapsible-content-
//                                height, which the Accordion and Collapsible components
//                                (ui/components/accordion.h) set too, for classes that read them;
//   caret-blink                  animation presets's.
// An animation starts when an element is created with it, when its name changes and when the
// element is displayed again; display: none cancels it, like in CSS. Changed parameters (duration,
// delay...) apply without a restart. A transition on the same value wins over an animation.
//
// Where the values go: while anything runs on an element, Element::style points to an animated
// copy of its computed style (Element::computed_style keeps the cascade's), updated in place:
// layout, paint, hit testing and text drawing read the animated values without knowing, and the
// cascade never runs for a frame. A frame (anim_tick) writes only the animated values of the
// elements that animate and marks them DirtyPaint (DirtyLayout when a size or height animates),
// so paint damages exactly their area: a spinner repaints its icon only. While an opacity or a
// transform animates, the element is a stacking context (as browsers make it), so its paint order
// does not change mid-animation. Opacity goes through paint's group opacity (ui/paint.h): an
// element below opacity 1 whose subtree can overlap itself composites through an offscreen layer
// (gpu::DrawList::push_layer), and DirtyPaint on the element is all it needs each frame. When
// nothing runs, the animated copy goes away and no frame is requested: idle stays at 0% CPU.
// Infinite animations that do not show ask for no frames either: elements scrolled away or
// clipped out by a scroll container (their last paint missed the viewport), and elements no paint
// reaches (inside sr-only content; nothing starts inside display: none at all). Their time keeps
// running, and they move again from the frame a paint shows them. Keyframes that hold a value for
// a stretch of their cycle (caret-blink's on and off phases, ping's last quarter) ask for the
// frame where the stretch ends, not for every frame of it. With preset or linear easing, a fade-only exit
// sleeps until its fade begins; a travel-only entrance sleeps once its translation has settled.
//
// Reduced motion (MediaPrefs::reduced_motion: the OS setting, which the runtime gets from the
// platform layer): transitions and finite animations jump to their end state (their end still
// reports, so exits unmount at once); infinite ones (spinners, pulses, the caret blink) keep
// running, since they show that something is in progress. Rules can test it themselves with
// motion-safe: and motion-reduce:. A theme switch should not animate every color either: the
// runtime's theme switches (Theme::set_mode, set_root_classes, the system's theme) call
// anim_skip_transitions(doc), as should an app that switches the theme's classes itself
// (next-themes' disableTransitionOnChange).
//
// Presence (reference behavior). Content that animates out keeps rendering after it closes, with
// data-state="closed", until its exit animation or transitions end, then unmounts in the frame
// they end (before paint, so the element never snaps back to its open state on screen). Reopening
// during the exit keeps it mounted (data-state="open" again: its enter animation restarts). The
// root element of the content (the one given the ref) is the one whose animations count:
//
//   Node* Panel(const PanelProps& p) {
//     PresenceState pr = use_presence(p.open);
//     if (!pr.mounted) return nullptr;
//     return div("data-[state=open]:animate-in data-[state=closed]:animate-out fade-in-0 fade-out-0 "
//                   "zoom-in-95 zoom-out-95", p.children...)
//         ->data("state", pr.open ? Str("open") : Str("closed"))
//         ->ref(pr.ref);
//   }
//   // or, wrapping an element node: Presence({.present = open}, div(...))
//
// Overlays (dialogs, popovers, tooltips, menus, sheets) plug in the same way. Their primitives take
// `open` and put data-state on their parts; the component that owns `open` decides mounting with
// presence: it calls use_presence(open) (or wraps the content in Presence), renders the portal
// and its content while `mounted`, passes `pr.open` as the primitive's open (data-state="closed"
// starts the component exit classes: data-[state=closed]:animate-out fade-out-0 zoom-out-95 ...) and
// puts the ref on the animated root (the content; a backdrop that animates too gets a presence of
// its own). Focus trapping and dismissal treat the content as closed as soon as `open` is false
// (it is leaving, and pointer-events stay as the classes say); on_exit_complete tells when it is
// gone (return focus, drop the portal). Keyed lists (route transitions, toasts) keep their entries
// in state and give each entry a Presence, dropping the entry from on_exit_complete.
//
// Not thread safe: the UI thread.
#include "ui/tree.h"

namespace iw::ui {

// What the animations of a document cost and hold (FrameStats::anim: the last frame).
struct AnimStats {
  u32 elements = 0;     // elements with an animated style
  u32 bodies = 0;       // ... their animated styles: elements whose animations are identical share one
  u32 transitions = 0;  // running transitions (their delays included), counted per element
  u32 animations = 0;   // keyframe animations running or filling, per element
  u32 offscreen = 0;    // ... infinite ones that do not show (anim_next_change: they ask for no frames)
  u32 started = 0;      // transitions and animations started this frame
  u32 ended = 0;        // ... ended or cancelled this frame
  u32 written = 0;      // elements whose animated values changed this frame (marked dirty)
  u32 relaid = 0;       // ... of which marked for layout (sizes, heights)
  u32 moved = 0;        // elements whose animated transform or radius changed or was put back:
                        // what is under the pointer may have moved without a layout
  // Memory held: a 56-byte record per animated element (allocated 64 at a time), the bodies (each a
  // copy of a style, about 0.9 KB, and 232 bytes per transition), up to 16 pooled bodies for reuse,
  // the bookkeeping.
  u64 bytes = 0;
};

// ---- Frame driver (the runtime calls these; tests that drive the pipeline by hand too).

// Starts a frame at `now` (time_ns units): every running transition and animation takes its value
// at `now`, written into the animated styles; the elements whose values changed are marked dirty;
// what ended reports its end (presence listeners run here, so the content they unmount goes in
// this frame's render). reduced_motion: MediaPrefs::reduced_motion. Creates the document's state.
void anim_tick(Document* doc, u64 now, bool reduced_motion);
// Internal paint-part transition. Uses the frame clock and reduced-motion policy; never relayouts.
void anim_scrollbar_target(Document* doc, Element* el, u32 axis, u8 target, f32 duration_ms, bool same_endpoint);
void anim_scrollbar_prune(Document* doc);  // layout can remove an axis after the frame's anim_tick
// The cascade's ResolveOptions::changed callback: starts, retargets and cancels the element's
// transitions and animations at the time of the last anim_tick.
void anim_style_changed(Document* doc, Element* el, const Style* old);
// When a value changes next (time_ns): the last tick's time while something moves, the end of a
// delay or of a constant stretch of keyframes otherwise; 0 when nothing runs (or only infinite
// animations that do not show). Elements that do not show (off screen in the last paint, never
// painted, visibility hidden, or fully transparent themselves or through an ancestor) take no
// frames in between: only the end of their transitions and finite animations counts (presence and
// anim_on_idle hear in time), and shown again they move on from where their time is. Call after
// paint: it reads where elements were painted.
u64 anim_next_change(const Document* doc);
// The element is being destroyed: its transitions and animations stop without reporting, and its
// animated style goes (call before style_release).
void anim_release(Document* doc, Element* el);
// Frees the document's animation state (the elements keep their computed styles).
void anim_shutdown(Document* doc);
AnimStats anim_stats(const Document* doc);
// AnimStats::moved of the frame so far (since the last anim_tick), without the walk anim_stats does.
u32 anim_moved(const Document* doc);

// ---- Control

// The style changes of the next frame snap to their new values instead of transitioning, and the
// transitions running on the values they change stop (a theme switch: every color at once, like
// next-themes' disableTransitionOnChange). Keyframe animations are not affected.
void anim_skip_transitions(Document* doc);
// Ends what runs on el now (WAAPI's finish()): its transitions take their end values and a finite
// keyframe animation jumps to its end (filling forwards if it says so); infinite ones keep
// running. Presence and anim_on_idle listeners hear of it in the next anim_tick. Marks el dirty:
// called from a layout effect, the frame lays it out again before paint (the default Collapsible
// skips the opening animation of content that mounts open this way).
void anim_finish(Document* doc, Element* el);

// ---- Queries

// Whether something runs on the element that ends: a transition (or its delay), or a finite
// keyframe animation that has not ended. Infinite animations and finished ones filling forwards
// do not count (presence does not wait for them).
bool anim_running(const Element* el);
// Calls fn once, when nothing runs on el anymore in the sense of anim_running (its transitions and
// finite animation ended or were cancelled): from the anim_tick that sees it, or from the next one
// when a style change ended them. Replaces el's previous listener, registered or already queued; a
// null fn removes it, queued or not. Returns false, keeping nothing, when nothing runs now.
// Destroying the element drops the listener without calling it.
bool anim_on_idle(Document* doc, Element* el, Fn<void()> fn);
// The border-box height of el with height: auto, from its children's boxes in the last layout
// (whatever height an animation currently forces on el): the target of accordion and collapsible
// animations, what the reference publishes as --ui-accordion-content-height.
f32 anim_content_height(const Element* el);

// ---- Presence

struct PresenceState {
  bool mounted = false;  // render the content
  bool open = false;     // its data-state: "open", or "closed" while it animates out
  bool initial = false;  // mounted open by the first render (nothing animated it in)
  Ref<Element*> ref;     // put on the content's root element: its exit animation and transitions are awaited
};
// Keeps the content mounted after present goes false until its exit ends (see the top). on_exit_complete
// runs when the exit ended, before the render that unmounts the content (in the same frame).
PresenceState use_presence(bool present, Fn<void()> on_exit_complete = nullptr, Site site = Site());

struct PresenceProps {
  bool present = false;
  Fn<void()> on_exit_complete;  // the exit ended: the child unmounts in this frame
};
// Renders its only child, an element node, while present and during its exit, with data-state and
// the presence ref added (asChild): Presence({.present = open}, div(...)).
namespace detail { Node* Presence(const PresenceProps& p); }
inline constexpr LibraryComponent<detail::Presence> Presence{};

}  // namespace iw::ui
