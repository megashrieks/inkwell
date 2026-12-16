#pragma once
// Toaster (inkwell ui): toasts stacked in a corner of the window.
//   - <Toaster> (mount one, e.g. in the app root) shows the toasts that toast() and its typed
//     variants create anywhere (click handlers, timers): a collapsed stack of at most
//     `visible_toasts`, the newest in front, the older ones peeking out behind it, smaller.
//     Hovering the stack expands it into a list; Alt+T expands it and focuses it, Escape
//     collapses it, and so does the focus leaving it (unless hovered). Toasts past
//     visible_toasts take no Tab stops and are hidden from accessibility.
//   - A toast closes after its duration (4 s by default; loading toasts stay). The timer pauses
//     while the stack is expanded, while the pointer presses it, while the keyboard focus is in
//     it, and while the window does not show (minimized or covered, counted from the change
//     itself, not the next frame), and then carries on with the time left.
//   - A closed toast animates out and leaves when its exit transitions end.
//   - Swiping a toast towards its corner's edges (down or right at bottom-right) past 45 px, or
//     faster than 0.11 px per ms, flings it out; other directions resist and spring back.
//   - toast(title, {.id = id}) updates a toast in place (a loading toast becoming a success).
//
//   Toaster({})  // once
//   toast("Event has been created", {.description = "Sunday, December 03, 2023 at 9:00 AM",
//                                    .action = {.label = "Undo", .on_click = [](Event&) {}}});
//   u32 id = toast_loading("Loading...");
//   ...
//   toast_success("Event has been created", {.id = id});
//
// Motion is transitions (ui/anim.h) between the states Toaster's stylesheet describes, which the
// toast computes into variables: no frames while nothing moves, none while the window is hidden.
// Each toast keeps one heap string (its texts); a Toaster without toasts renders an empty live
// region and costs nothing per frame.
//
// Not thread safe: the UI thread.
#include "ui/anim.h"
#include "ui/components/common.h"
#include "ui/events.h"
#include "ui/gesture.h"
#include "ui/icons.h"
#include "ui/window.h"

namespace iw::ui::components {

enum class ToastType : u8 { Default, Success, Info, Warning, Error, Loading };
enum class ToastPosition : u8 { TopLeft, TopCenter, TopRight, BottomLeft, BottomCenter, BottomRight };

// A toast's duration that never ends (an infinite duration).
constexpr f64 kToastForever = -1;

struct ToastButton {
  Str label;  // empty: no button
  // Runs before the toast closes; e.prevent_default() keeps an action's toast open.
  Fn<void(Event&)> on_click;
};

struct ToastOptions {
  u32 id = 0;  // an existing toast's id: update it in place (0: a new toast)
  Str description;
  ToastButton action;  // the primary button (shown last)
  ToastButton cancel;  // the secondary button
  f64 duration = 0;    // ms (0: the Toaster's; kToastForever: no timer)
  bool dismissible = true;  // false: no swipe, no close button
  Str test_id;              // data-testid of the toast
  Fn<void(u32 id)> on_dismiss;     // closed by the user (swipe, close button) or toast_dismiss
  Fn<void(u32 id)> on_auto_close;  // closed by its timer
};

struct ToasterProps {
  ToastPosition position = ToastPosition::BottomRight;
  bool expand = false;        // always expanded (expandByDefault)
  bool close_button = false;  // a close button on every toast
  bool rich_colors = false;   // tint typed toasts for the current theme
  f64 duration = 4000;        // ms, of toasts that do not give one
  u32 visible_toasts = 3;
  f32 gap = 14;               // px between expanded toasts
  f32 offset = 24;            // px from the window's edges
  Str classes;
};

namespace detail {

struct ToastRecord {
  u32 id = 0;
  ToastType type = ToastType::Default;
  bool dismissible = true;
  bool deleted = false;   // toast_dismiss asked: the toast closes at its next render
  bool removed = false;   // closing: animates out, then leaves the list
  bool measured = false;  // height is known (it takes part in the stack's offsets)
  bool had_loader = false;
  u64 promise = 0;
  u32 version = 0;        // bumped by updates (the toast measures itself again)
  u32 generation = 0;     // bumped when a new toast takes the id of one still leaving (its key)
  f32 height = 0;         // natural border-box height
  f32 offset_before_remove = 0;
  f64 duration = 0;
  String text;  // description, action label, cancel label, test id, then replaceable title
  u32 title_len = 0, desc_len = 0, action_len = 0, cancel_len = 0, test_len = 0;
  Fn<void(Event&)> action, cancel;
  Fn<void(u32)> on_dismiss, on_auto_close;

  Str part(u32 from, u32 len) const { return Str(text.c_str() + from, len); }
  Str title() const { return part(desc_len + action_len + cancel_len + test_len, title_len); }
  Str description() const { return part(0, desc_len); }
  Str action_label() const { return part(desc_len, action_len); }
  Str cancel_label() const { return part(desc_len + action_len, cancel_len); }
  Str test_id() const { return part(desc_len + action_len + cancel_len, test_len); }
};
using ToastList = Array<ToastRecord>;  // oldest first

// The mounted Toasters' lists: toast() reaches every one.
inline Array<StateHandle<ToastList>>& toasters() {
  static Array<StateHandle<ToastList>> list;
  return list;
}

inline ToastRecord* find_toast(ToastList& l, u32 id) {
  for (ToastRecord& r : l)
    if (r.id == id) return &r;
  return nullptr;
}
inline const ToastRecord* find_toast(const ToastList& l, u32 id) {
  for (const ToastRecord& r : l)
    if (r.id == id) return &r;
  return nullptr;
}

inline void fill_toast(ToastRecord& r, ToastType type, Str title, const ToastOptions& o) {
  r.had_loader = r.type == ToastType::Loading || type == ToastType::Loading;
  r.type = type;
  r.dismissible = o.dismissible;
  r.deleted = false;
  r.version++;
  r.duration = o.duration;
  r.text.clear();
  usize bytes = title.len() + o.description.len() + o.action.label.len() + o.cancel.label.len() + o.test_id.len() + 1;
  IW_CHECK(bytes <= 0xFFFFFFFFu);
  if (bytes > 1) r.text.buf.grow_for((u32)bytes);
  r.text.append(o.description);
  r.text.append(o.action.label);
  r.text.append(o.cancel.label);
  r.text.append(o.test_id);
  r.text.append(title);
  r.title_len = (u32)title.len();
  r.desc_len = (u32)o.description.len();
  r.action_len = (u32)o.action.label.len();
  r.cancel_len = (u32)o.cancel.label.len();
  r.test_len = (u32)o.test_id.len();
  r.action = o.action.on_click;
  r.cancel = o.cancel.on_click;
  r.on_dismiss = o.on_dismiss;
  r.on_auto_close = o.on_auto_close;
}

inline u32 show_toast(ToastType type, Str title, const ToastOptions& o, u64 promise = 0) {
  static u32 next_id = 0;
  u32 id = o.id ? o.id : ++next_id;
  for (const StateHandle<ToastList>& h : toasters()) {
    h.update([&](ToastList& l) {
      ToastRecord* r = find_toast(l, id);
      if (!r || r->removed) {
        u32 gen = r ? r->generation + 1 : 0;
        if (r) l.remove((u32)(r - l.data));
        l.push(ToastRecord{});
        r = &l[l.len - 1];
        r->id = id;
        r->generation = gen;
      }
      fill_toast(*r, type, title, o);
      r->promise = promise;
    });
  }

  return id;
}

inline u64 next_toast_promise() {
  static u64 serial = 0;
  return ++serial;
}

// Starts a toast's exit: it animates out from where it stands, then leaves the list.
inline void delete_toast(StateHandle<ToastList> list, u32 id, f32 offset) {
  ToastRecord* r = find_toast((ToastList&)list.get(), id);
  if (!r || r->removed) return;
  list.update([id, offset](ToastList& l) {
    ToastRecord* t = find_toast(l, id);
    t->removed = true;
    t->offset_before_remove = offset;
  });
}

inline void call_dismiss_hook(StateHandle<ToastList> list, u32 id) {
  const ToastRecord* r = find_toast(list.get(), id);
  if (!r) return;
  Fn<void(u32)> f = r->on_dismiss;
  if (f) f(id);
}

// Whether el is inside (or is) root.
inline bool contains(const Element* root, const Element* el) {
  for (; el; el = el->parent)
    if (el == root) return true;
  return false;
}

// Whether a press on `t` belongs to a button of the toast (Toaster leaves those to the button).
inline bool in_button(const Element* t) {
  for (; t && t->tag != Tag::Li; t = t->parent)
    if (t->tag == Tag::Button) return true;
  return false;
}

enum : u8 { SwipeTop = 1, SwipeBottom = 2, SwipeLeft = 4, SwipeRight = 8 };

inline bool toast_bottom(ToastPosition p) { return p >= ToastPosition::BottomLeft; }
inline u8 toast_x(ToastPosition p) { return (u8)p % 3; }  // 0 left, 1 center, 2 right
inline u8 swipe_directions(ToastPosition p) {
  u8 x = toast_x(p);
  return (toast_bottom(p) ? SwipeBottom : SwipeTop) | (x == 0 ? SwipeLeft : x == 2 ? SwipeRight : 0);
}

// What a toast keeps between renders besides its record.
struct ToastLocal {
  bool mounted = false;   // set after the first paint: the enter transition starts
  bool swiping = false;   // pressed (no transitions; follows the pointer)
  bool swiped = false;    // moved while pressed
  bool swipe_out = false; // flung out
  u8 axis = 0;            // 0 none yet, 1 x, 2 y
  u8 out_dir = 0;         // Swipe* of the fling
  f32 sx = 0, sy = 0;     // the swipe amounts (px)
  bool operator==(const ToastLocal& o) const {
    return mounted == o.mounted && swiping == o.swiping && swiped == o.swiped && swipe_out == o.swipe_out &&
           axis == o.axis && out_dir == o.out_dir && sx == o.sx && sy == o.sy;
  }
};

struct ToastClock {
  f64 duration = -2;  // the duration the time left belongs to
  u64 promise = 0;
  f64 remaining = 0;  // ms
  u64 started = 0;    // when the running stretch started (window_shown_time)
  u32 id = 0;         // what the timer closes, and its offset now (the timer's callback is small)
  f32 offset = 0;
};

struct ToastItemProps {
  StateHandle<ToastList> list;
  u32 id = 0, index = 0, count = 0, visible_toasts = 3;
  // The toast reads its record through list. These copies of what changes in the record make the
  // change render the toast again (memo compares props).
  u32 version = 0;
  f32 height = 0;
  bool deleted = false, removed = false;
  f32 offset = 0, front_height = 0, gap = 14;
  f64 duration = 4000;
  ToastPosition position = ToastPosition::BottomRight;
  bool expanded = false, expand_default = false, paused = false, close_button = false, rich_colors = false;
};

constexpr Str kToastEase = "ease-[cubic-bezier(0.25,0.1,0.25,1)]";  // CSS ease

}  // namespace detail

// the component's Toaster: the class and the color variables it hands Toaster.
constexpr Str kToaster =
    "group [--normal-bg:var(--card)] [--normal-text:var(--card-foreground)] "
    "[--normal-border:var(--border)] [--border-radius:0px]";
// Toaster's stylesheet ([data-toaster-toaster], [data-toaster-toast][data-styled=true] and parts).
constexpr Str kToasterList = "fixed z-[999999999] m-0 w-(--width) list-none p-0 outline-none";
constexpr Str kToast =
    "absolute z-(--z-index) flex w-(--width) translate-x-(--tx) translate-y-(--ty) scale-(--s) items-center gap-2 "
    "rounded-(--border-radius) border border-(--normal-border) bg-(--normal-bg) px-4 py-3 text-sm text-(--normal-text) "
    "opacity-(--o) shadow-md outline-none wrap-anywhere touch-none "
    "focus-visible:ring-1 focus-visible:ring-ring";
constexpr Str kToastTransition = "transition-[transform,opacity,height,box-shadow] duration-[400ms]";
constexpr Str kToastChild = "transition-opacity duration-[400ms]";
constexpr Str kToastIcon = "relative ml-[-2px] mr-[2px] flex size-4 shrink-0 items-center justify-start";
constexpr Str kToastContent = "flex min-w-0 flex-1 flex-col gap-0.5";
constexpr Str kToastTitle = "text-sm font-semibold leading-[1.4]";
constexpr Str kToastDescription = "text-xs font-normal leading-[1.4] text-muted-foreground";
constexpr Str kToastButton =
    "ml-auto flex h-6 shrink-0 cursor-pointer items-center rounded-none bg-(--normal-text) px-2 text-xs "
    "font-semibold text-(--normal-bg) outline-none focus-visible:ring-1 focus-visible:ring-ring";
constexpr Str kToastCancel = "bg-[rgba(0,0,0,0.08)] text-(--normal-text) dark:bg-[rgba(255,255,255,0.3)]";
constexpr Str kToastClose =
    "absolute top-0 left-0 z-[1] flex size-5 -translate-x-[35%] -translate-y-[35%] cursor-pointer items-center "
    "justify-center rounded-none border border-(--normal-border) bg-(--normal-bg) p-0 text-(--normal-text) "
    "hover:bg-accent hover:text-foreground";

// A new toast (or, with options.id, an update of that toast). Returns its id. Without a mounted
// Toaster nothing shows.
inline u32 toast(Str title, const ToastOptions& o = {}) { return detail::show_toast(ToastType::Default, title, o); }
inline u32 toast_success(Str title, const ToastOptions& o = {}) { return detail::show_toast(ToastType::Success, title, o); }
inline u32 toast_info(Str title, const ToastOptions& o = {}) { return detail::show_toast(ToastType::Info, title, o); }
inline u32 toast_warning(Str title, const ToastOptions& o = {}) { return detail::show_toast(ToastType::Warning, title, o); }
inline u32 toast_error(Str title, const ToastOptions& o = {}) { return detail::show_toast(ToastType::Error, title, o); }
// A spinner and no timer: update it (toast_success(..., {.id = id})) or dismiss it.
inline u32 toast_loading(Str title, const ToastOptions& o = {}) { return detail::show_toast(ToastType::Loading, title, o); }

template<typename Start> u32 toast_promise(Str loading, Start&& start, const ToastOptions& o = {});

// Copy into the task's UI-thread callback. Only the first result for the still-live toast wins.
class ToastCompletion {
  template<typename Start> friend u32 toast_promise(Str, Start&&, const ToastOptions&);
  u64 serial;
  explicit ToastCompletion(u64 s) : serial(s) {}

  void settle(ToastType type, Str title) const {
    for (const auto& h : detail::toasters()) {
      for (const auto& r : h.get()) {
        if (r.promise != serial || r.type != ToastType::Loading || r.deleted || r.removed) continue;
        h.update([&](detail::ToastList& list) {
          auto& t = list[(u32)(&r - list.data)];
          t.type = type;
          t.text.buf.len -= t.title_len;
          if (t.text.buf.len) t.text.buf.data[t.text.buf.len - 1] = 0;
          t.text.append(title);
          t.title_len = (u32)title.len();
          ++t.version;
        });
        break;
      }
    }
  }

public:
  void success(Str title) const { settle(ToastType::Success, title); }
  void error(Str title) const { settle(ToastType::Error, title); }
};

// toast_promise("Saving", [u](ToastCompletion done) {
//   u->set_timeout([done] { done.success("Saved"); }, 200);
// });
// No retained starter, task allocation or polling. A synchronous result is valid too.
template<typename Start> u32 toast_promise(Str loading, Start&& start, const ToastOptions& o) {
  u64 serial = detail::next_toast_promise();
  u32 id = detail::show_toast(ToastType::Loading, loading, o, serial);
  forward<Start>(start)(ToastCompletion(serial));
  return id;
}

// Closes a toast (its on_dismiss runs), or every toast with id 0.
inline void toast_dismiss(u32 id = 0) {
  for (const StateHandle<detail::ToastList>& h : detail::toasters()) {
    h.update([id](detail::ToastList& l) {
      for (detail::ToastRecord& r : l)
        if (!id || r.id == id) r.deleted = true;
    });
  }
}

namespace detail {

// One toast (Toaster's Toast): its record lives in the Toaster's list.
inline Node* ToasterToast(const ToastItemProps& p) {
  StateHandle<ToastLocal> local = use_state(ToastLocal{});
  Ref<ToastClock> clock = use_ref(ToastClock{});
  Ref<Element*> ref = use_ref<Element*>(nullptr);
  const ToastRecord* rec = find_toast(p.list.get(), p.id);
  if (!rec) return nullptr;
  const ToastLocal& L = local.get();
  StateHandle<ToastList> list = p.list;
  u32 id = p.id;
  f32 offset = p.offset;

  // Enter: the first paint shows the toast off its edge, this moves it in.
  use_effect([local] { local.update([](ToastLocal& l) { l.mounted = true; }); });
  // Its natural height, for the stack's offsets (again when its content changes).
  use_layout_effect(
      [ref, list, id] {
        Element* el = ref.get();
        const ToastRecord* r = find_toast(list.get(), id);
        if (!el || !r || r->removed) return;
        f32 h = anim_content_height(el);
        if (r->measured && r->height == h) return;
        list.update([id, h](ToastList& l) {
          ToastRecord* t = find_toast(l, id);
          t->height = h;
          t->measured = true;
        });
      },
      L.mounted, rec->version);
  // toast_dismiss.
  bool deleted = rec->deleted;
  use_effect(
      [list, id, offset, deleted] {
        if (!deleted) return;
        bool was = find_toast(list.get(), id) && !find_toast(list.get(), id)->removed;
        delete_toast(list, id, offset);
        if (was) call_dismiss_hook(list, id);
      },
      deleted);
  // The close timer: runs while the stack is collapsed, idle and showing; keeps the time left. It
  // measures shown time (window_shown_time): a window hidden before a frame could pause the timer
  // (minimized, then restored with the deadline overdue) loses none, the timer finds time left
  // when it fires and waits for it.
  f64 dur = rec->duration ? rec->duration : p.duration;
  ToastClock& c = clock.get();
  u64 promise = rec->promise;
  if (c.duration != dur || c.promise != promise) {
    c.duration = dur;
    c.promise = promise;
    c.remaining = dur;
  }
  c.id = id;
  c.offset = offset;
  bool run = rec->type != ToastType::Loading && dur >= 0 && !p.paused && !rec->removed;
  Ui* u = &current_ui();
  Document* doc = document();
  StateHandle<u32> rearm = use_state<u32>(0);
  use_effect(
      [clock, u, run, promise]() -> Fn<void()> {
        if (!run) return nullptr;
        clock.get().started = window_shown_time(u->document(), u->now());
        return [clock, u, promise] {
          if (ToastClock* k = clock.ptr(); k && k->promise == promise)
            k->remaining -= (f64)(window_shown_time(u->document(), u->now()) - k->started) / 1e6;
        };
      },
      run, dur, promise);
  use_timeout(
      [list, clock, u, rearm] {
        ToastClock& k = clock.get();
        u64 t = window_shown_time(u->document(), u->now());
        f64 left = k.remaining - (f64)(t - k.started) / 1e6;
        if (left >= 1) {
          k.remaining = left;
          k.started = t;
          rearm.update([](u32& v) { v++; });
          return;
        }
        const u32 expired = k.id;
        const ToastRecord* r = find_toast(list.get(), expired);
        if (!r || r->removed || r->deleted || r->type == ToastType::Loading || r->promise != k.promise) return;
        Fn<void(u32)> notify = r->on_auto_close;
        // The hook can reuse this id or unmount the clock. Finish the old record first.
        delete_toast(list, expired, k.offset);
        if (notify) notify(expired);
      },
      run ? max(c.remaining, 0.0) : -1.0, run, dur, promise, rearm.get());
  // Removed: out of the list when its exit transitions end (at once when none runs).
  bool removed = rec->removed;
  use_layout_effect(
      [ref, list, doc, id, removed] {
        if (!removed) return;
        Fn<void()> drop = [list, id] {
          list.update([id](ToastList& l) {
            if (ToastRecord* t = find_toast(l, id)) l.remove((u32)(t - l.data));
          });
        };
        Element* el = ref.get();
        if (el && anim_on_idle(doc, el, drop)) return;
        drop();
      },
      removed);

  // Swipe to dismiss.
  u8 dirs = swipe_directions(p.position);
  bool can_swipe = rec->type != ToastType::Loading && rec->dismissible && !rec->removed;
  Drag drag = use_drag(
      {.axis = DragAxis::Both,
           .threshold = 0,
           .disabled = !can_swipe,
           .accept = [](const Event& e) { return !in_button(e.target); },
           .on_start = [local](const DragInfo&) { local.update([](ToastLocal& l) { l.swiping = true; }); },
           .on_move =
               [local, dirs](const DragInfo& d) {
                 local.update([&](ToastLocal& l) {
                   f32 dx = d.offset.x, dy = d.offset.y;
                   if (!l.axis && (fabsf(dx) > 1 || fabsf(dy) > 1)) l.axis = fabsf(dx) > fabsf(dy) ? 1 : 2;
                   auto damp = [](f32 v) {
                     f32 dv = v * (1 / (1.5f + fabsf(v) / 20));
                     return fabsf(dv) < fabsf(v) ? dv : v;
                   };
                   l.sx = l.sy = 0;
                   if (l.axis == 2 && (dirs & (SwipeTop | SwipeBottom)))
                     l.sy = ((dirs & SwipeTop) && dy < 0) || ((dirs & SwipeBottom) && dy > 0) ? dy : damp(dy);
                   else if (l.axis == 1 && (dirs & (SwipeLeft | SwipeRight)))
                     l.sx = ((dirs & SwipeLeft) && dx < 0) || ((dirs & SwipeRight) && dx > 0) ? dx : damp(dx);
                   if (l.sx != 0 || l.sy != 0) l.swiped = true;
                 });
               },
           .on_end =
               [local, list, id, offset, dirs](const DragInfo& d) {
                 const ToastLocal& l = local.get();
                 // Toaster: the swipe amount over the time since the press, in px per ms.
                 f32 amount = l.axis == 1 ? l.sx : l.sy;
                 f64 ms = (f64)(d.time - d.press_time) / 1e6;
                 f64 velocity = ms > 0 ? fabs(amount) / ms : amount != 0 ? 1e9 : 0;
                 u8 toward = l.axis == 1 ? (l.sx > 0 ? SwipeRight : SwipeLeft) : (l.sy > 0 ? SwipeBottom : SwipeTop);
                 bool fling = !d.cancelled && l.axis && (dirs & toward) && (fabsf(amount) >= 45 || velocity > 0.11);
                 local.update([&](ToastLocal& t) {
                   if (fling) {
                     t.swipe_out = true;
                     t.out_dir = toward;
                     return;
                   }
                   t.sx = t.sy = 0;
                   t.swiped = t.swiping = false;
                   t.axis = 0;
                 });
                 if (fling) {
                   call_dismiss_hook(list, id);
                   delete_toast(list, id, offset);
                 }
               }});

  // Toaster's stylesheet, resolved: where the toast stands (--y), its scale, opacity and height.
  bool bottom = toast_bottom(p.position);
  f32 lift = bottom ? -1.f : 1.f;
  bool front = p.index == 0, visible = p.index + 1 <= p.visible_toasts;
  bool expanded = p.expanded || (p.expand_default && L.mounted);
  f32 off = rec->removed ? rec->offset_before_remove : offset;
  f32 ty_px = 0, ty_pct = -lift * 100, scale = 1, opacity = 0, height = 0;  // height 0: auto
  bool slow_exit = false;
  if (L.mounted) ty_pct = 0, opacity = 1;
  if (!expanded && !front) {
    ty_px = lift * p.gap * (f32)p.index, ty_pct = 0, scale = max(0.f, 1 - 0.05f * (f32)p.index);
    height = p.front_height;
  }
  if (L.mounted && expanded) {
    ty_px = lift * off, ty_pct = 0, scale = 1;
    height = p.expand_default ? 0 : rec->height;
  }
  if (!visible) opacity = 0;
  if (rec->removed && !L.swipe_out) {
    scale = 1, opacity = 0;
    if (front) ty_px = 0, ty_pct = -lift * 100;
    else if (expanded) ty_px = lift * off, ty_pct = -lift * 100;
    else ty_px = 0, ty_pct = 40, slow_exit = true, opacity = visible ? 1.f : 0.f;
  }
  f32 tx_px = 0, tx_pct = 0;
  if (L.swiping || L.swipe_out) tx_px = L.sx, ty_px += L.sy;
  if (L.swipe_out) {
    opacity = 0;
    if (L.out_dir == SwipeLeft) tx_pct = -100;
    else if (L.out_dir == SwipeRight) tx_pct = 100;
    else ty_pct += L.out_dir == SwipeTop ? -100.f : 100.f;
  }
  auto length = [&](f32 px, f32 pct) -> Str {
    if (pct == 0) return fmt("%gpx", (f64)px);
    if (px == 0) return fmt("%g%%", (f64)pct);
    return fmt("calc(%gpx + %g%%)", (f64)px, (f64)pct);
  };
  bool hidden_kids = !expanded && !front;
  Str kid = hidden_kids ? Str("transition-opacity duration-[400ms] ease-[cubic-bezier(0.25,0.1,0.25,1)] opacity-0")
                        : Str("transition-opacity duration-[400ms] ease-[cubic-bezier(0.25,0.1,0.25,1)]");
  Str transition = L.swipe_out ? Str("transition-[transform,opacity] duration-[200ms] ease-[cubic-bezier(0,0,0.58,1)]")
                   : L.swiping ? Str()
                   : slow_exit ? Str("transition-transform duration-[500ms] ease-[cubic-bezier(0.25,0.1,0.25,1)] "
                                     "animate-out fade-out-0 animation-duration-200 fill-mode-forwards")
                               : detail::merge(kToastTransition, detail::kToastEase);
  u8 xs = toast_x(p.position);
  Str classes = fmt("%.*s %s %s %s%s %.*s", (int)kToast.len(), kToast.ptr, bottom ? "bottom-0" : "top-0",
                       xs == 2 ? "right-0" : "left-0", height > 0 ? "h-(--h)" : "", visible ? "" : " pointer-events-none",
                       (int)transition.len(), transition.ptr);

  ToastType type = rec->type;
  bool tinted = p.rich_colors && type >= ToastType::Success && type <= ToastType::Error;
  if (tinted) {
    static constexpr Str colors[] = {
        "[--normal-bg:#ecfdf3] [--normal-border:#b2e8c5] [--normal-text:#146c36] "
        "dark:[--normal-bg:#10291b] dark:[--normal-border:#275739] dark:[--normal-text:#86e5a6]",
        "[--normal-bg:#edf6ff] [--normal-border:#b8dafa] [--normal-text:#1756a1] "
        "dark:[--normal-bg:#112439] dark:[--normal-border:#284c73] dark:[--normal-text:#94caff]",
        "[--normal-bg:#fffae8] [--normal-border:#edda9c] [--normal-text:#80500a] "
        "dark:[--normal-bg:#30250f] dark:[--normal-border:#655024] dark:[--normal-text:#f8cc72]",
        "[--normal-bg:#fff0ef] [--normal-border:#f4c1bc] [--normal-text:#a12a21] "
        "dark:[--normal-bg:#341a19] dark:[--normal-border:#673630] dark:[--normal-text:#ffa79c]"};
    classes = detail::merge(classes, colors[(u8)type - (u8)ToastType::Success]);
  }
  Node* icon_node = nullptr;
  if (type != ToastType::Default) {
    u32 glyph = type == ToastType::Success   ? icons::CircleCheck
                            : type == ToastType::Info    ? icons::Info
                            : type == ToastType::Warning ? icons::TriangleAlert
                            : type == ToastType::Error   ? icons::OctagonX
                                                         : icons::Loader2;
    bool loading = type == ToastType::Loading;
    Str icon_classes = "size-4 ml-[-1px]";
    if (type >= ToastType::Success && type <= ToastType::Error) {
      static constexpr Str kTypedIconClasses[] = {
          "size-4 ml-[-1px] text-(--normal-bg) fill-[#047857] dark:fill-[#10B981]",
          "size-4 ml-[-1px] text-(--normal-bg) fill-[#1D4ED8] dark:fill-[#60A5FA]",
          "size-4 ml-[-1px] text-(--normal-bg) fill-[#B45309] dark:fill-[#F59E0B]",
          "size-4 ml-[-1px] text-(--normal-bg) fill-destructive",
      };
      icon_classes = tinted ? Str("size-4 ml-[-1px] text-(--normal-bg) fill-(--normal-text)")
                            : kTypedIconClasses[(u8)type - (u8)ToastType::Success];
    }
    Node* symbol = loading ? nullptr : icon(icon_classes, glyph);
    if (rec->had_loader) {
      Str on = "absolute inset-0 transition-opacity duration-200 opacity-100";
      Str off = "absolute inset-0 transition-opacity duration-200 opacity-0";
      symbol = div("relative size-4",
                      div(loading ? on : off, icon(loading ? Str("size-4 ml-[-1px] animate-spin") :
                                                                  Str("size-4 ml-[-1px]"), icons::Loader2)),
                      div(loading ? off : on, symbol));
    }
    icon_node = div(detail::merge(kToastIcon, kid), symbol)->data("icon", "");
  }
  Node* close = nullptr;
  if (p.close_button && type != ToastType::Loading) {
    bool dismissible = rec->dismissible;
    close = el(Tag::Button, detail::merge(kToastClose, kid), icon("size-3.5", icons::X))
                ->aria("label", "Close toast")
                ->data("close-button", "")
                ->data("disabled", "false")
                ->on_click([list, id, offset, dismissible] {
                  if (!dismissible) return;
                  delete_toast(list, id, offset);
                  call_dismiss_hook(list, id);
                });
  }
  Node* cancel = nullptr;
  if (rec->cancel_len) {
    bool dismissible = rec->dismissible;
    cancel = el(Tag::Button, fmt("%.*s %.*s %.*s", (int)kToastButton.len(), kToastButton.ptr, (int)kToastCancel.len(),
                                       kToastCancel.ptr, (int)kid.len(), kid.ptr),
                   str(rec->cancel_label()))
                 ->data("button", "")
                 ->data("cancel", "")
                 ->on_click([list, id, offset, dismissible](Event& e) {
                   if (!dismissible) return;
                   const ToastRecord* r = find_toast(list.get(), id);
                   if (Fn<void(Event&)> f = r ? r->cancel : nullptr) f(e);
                   delete_toast(list, id, offset);
                 });
  }
  Node* action = nullptr;
  if (rec->action_len) {
    action = el(Tag::Button, detail::merge(kToastButton, kid), str(rec->action_label()))
                 ->data("button", "")
                 ->data("action", "")
                 ->on_click([list, id, offset](Event& e) {
                   const ToastRecord* r = find_toast(list.get(), id);
                   if (Fn<void(Event&)> f = r ? r->action : nullptr) f(e);
                   if (e.prevented) return;
                   delete_toast(list, id, offset);
                 });
  }
  // The buttons of a hidden toast take no Tab stop.
  Node* buttons[] = {close, cancel, action};
  if (!visible)
    for (Node* b : buttons)
      if (b) b->tab_index(-1);
  Node* content =
      div(detail::merge(kToastContent, kid), div(kToastTitle, str(rec->title()))->data("title", ""),
             rec->desc_len ? div(tinted ? Str("font-normal leading-[1.4]") : kToastDescription,
                                    str(rec->description()))->data("description", "") : nullptr)
          ->data("content", "");
  // The gap between expanded toasts keeps the hover (Toaster's ::after).
  Node* bridge = expanded ? div(fmt("absolute bottom-full left-0 w-full h-[%gpx]", (f64)(p.gap + 1))) : nullptr;
  // Extend the moving hit box back to its original position, behind the toast's controls.
  Node* trail = nullptr;
  if (visible && (L.swiping || rec->removed)) {
    f32 dx = L.swipe_out ? (L.out_dir == SwipeLeft ? -100.f : L.out_dir == SwipeRight ? 100.f : 0.f) : 0.f;
    f32 dy = rec->removed ? ty_pct : 0.f;
    trail = div("absolute z-[-1] left-(--trail-l) right-(--trail-r) top-(--trail-t) bottom-(--trail-b)")
                ->var("--trail-l", length(-max(L.sx, 0.f), -max(dx, 0.f)))
                ->var("--trail-r", length(min(L.sx, 0.f), min(dx, 0.f)))
                ->var("--trail-t", length(-max(L.sy, 0.f), -max(dy, 0.f)))
                ->var("--trail-b", length(min(L.sy, 0.f), min(dy, 0.f)));
  }

  static constexpr Str kTypes[] = {"", "success", "info", "warning", "error", "loading"};
  static constexpr Str kDirs[] = {"", "up", "down", "", "left", "", "", "", "right"};
  Node* li = el(Tag::Li, classes, bridge, close, icon_node, content, cancel, action, trail)
                 ->tab_index(visible ? 0 : -1)
                 ->ref(ref)
                 ->data("toast", "")
                 ->data("styled", "true")
                 ->data("mounted", L.mounted ? Str("true") : Str("false"))
                 ->data("removed", rec->removed ? Str("true") : Str("false"))
                 ->data("visible", visible ? Str("true") : Str("false"))
                 ->data("y-position", bottom ? Str("bottom") : Str("top"))
                 ->data("x-position", xs == 0 ? Str("left") : xs == 1 ? Str("center") : Str("right"))
                 ->data("index", fmt("%u", p.index))
                 ->data("front", front ? Str("true") : Str("false"))
                 ->data("swiping", L.swiping ? Str("true") : Str("false"))
                 ->data("swiped", L.swiped ? Str("true") : Str("false"))
                 ->data("swipe-out", L.swipe_out ? Str("true") : Str("false"))
                 ->data("dismissible", rec->dismissible ? Str("true") : Str("false"))
                 ->data("expanded", expanded ? Str("true") : Str("false"))
                 ->var("--z-index", fmt("%u", p.count - p.index))
                 ->var("--ty", length(ty_px, ty_pct))
                 ->var("--tx", length(tx_px, tx_pct))
                 ->var("--s", fmt("%g", (f64)scale))
                 ->var("--o", fmt("%g", (f64)opacity));
  if (type != ToastType::Default) li->data("type", kTypes[(u8)type]);
  if (L.swipe_out) li->data("swipe-direction", kDirs[L.out_dir]);
  if (height > 0) li->var("--h", fmt("%gpx", (f64)height));
  if (rec->test_len) li->test_id(str(rec->test_id()));
  // Past visible_toasts: out of the tab order and the accessibility tree (it was announced when it
  // came in front).
  if (!visible) li->aria("hidden", "true");
  return drag.bind(li);
}

// <Toaster>: where the toasts show (a fixed list in a corner, above everything, in a portal).
inline Node* Toaster(const ToasterProps& p) {
  StateHandle<detail::ToastList> list = use_state_with([] { return detail::ToastList(); });
  StateHandle<bool> expanded = use_state(false), interacting = use_state(false);
  StateHandle<bool> focused = use_state(false);  // keyboard focus is in the stack
  Ref<Element*> ol = use_ref<Element*>(nullptr);
  use_effect([list] {
    detail::toasters().push(list);
    return [list] {
      Array<StateHandle<detail::ToastList>>& t = detail::toasters();
      for (u32 i = 0; i < t.len; i++)
        if (t[i].index == list.index && t[i].gen == list.gen) {
          t.remove(i);
          break;
        }
    };
  });
  const detail::ToastList& toasts = list.get();
  u32 n = toasts.len;
  // One toast or none: nothing to expand.
  use_effect(
      [expanded, n] {
        if (n <= 1) expanded.set(false);
      },
      n);
  Document* doc = document();
  // The focus left without a FocusOut (the focused toast unmounted, which changes the list): the
  // stack is not focused anymore, and stays expanded only while hovered (a press keeps the timers
  // paused on its own).
  use_layout_effect([doc, ol, focused, expanded] {
    Element* o = ol.get();
    if (!focused.get() || (o && detail::contains(o, doc->focus))) return;
    focused.set(false);
    expanded.set(o && (o->state & StateHover));
  }, focused.get(), list.get().len);
  // Alt+T expands the stack and focuses it; Escape inside collapses it.
  Ui* u = &current_ui();
  use_effect([doc, expanded, ol, u] {
    u32 lid = add_document_listener(doc, EventType::KeyDown, [expanded, ol, u](Event& e) {
      if (e.key == platform::Key::T && (e.mods & platform::ModAlt)) {
        expanded.set(true);
        if (Element* el = ol.get()) u->focus(el);
      }
      if (e.key == platform::Key::Escape) {
        Element* el = ol.get();
        if (el && (el->state & (StateFocus | StateFocusWithin))) expanded.set(false);
      }
    });
    return [doc, lid] { remove_document_listener(doc, lid); };
  });

  Node* body = nullptr;
  if (n) {
    // While toasts show, their timers stop when the window does not.
    bool shown = use_window_visible();
    bool exp = expanded.get();
    bool paused = exp || interacting.get() || focused.get() || !shown;
    // Toaster's heights: the measured toasts still standing, newest first.
    f32 front_height = 0;
    for (u32 i = n; i-- > 0;)
      if (toasts[i].measured && !toasts[i].removed) {
        front_height = toasts[i].height;
        break;
      }
    // The press ended (released anywhere, or cancelled): expanded again follows the hover and the
    // keyboard focus.
    auto settle = [ol, interacting, expanded, focused](Event&) {
      interacting.set(false);
      Element* o = ol.get();
      expanded.set(focused.get() || (o && (o->state & StateHover)));
    };
    Node** kids = alloc<Node*>(n);
    i32 height_index = 0;
    f32 before = 0;
    for (u32 k = 0; k < n; k++) {
      const detail::ToastRecord& r = toasts[n - 1 - k];
      bool in_heights = r.measured && !r.removed;
      f32 offset = in_heights ? (f32)height_index * p.gap + before : -p.gap;
      detail::ToastItemProps tp{.list = list,
                                .id = r.id,
                                .index = k,
                                .count = n,
                                .visible_toasts = p.visible_toasts,
                                .version = r.version,
                                .height = r.height,
                                .deleted = r.deleted,
                                .removed = r.removed,
                                .offset = offset,
                                .front_height = front_height,
                                .gap = p.gap,
                                .duration = p.duration,
                                .position = p.position,
                                .expanded = exp,
                                .expand_default = p.expand,
                                .paused = paused,
                                .close_button = p.close_button,
                                .rich_colors = p.rich_colors};
      kids[k] = component(detail::ToasterToast, tp)->key((u64)r.generation << 32 | r.id);
      if (in_heights) {
        height_index++;
        before += r.height;
      }
    }
    bool bottom = detail::toast_bottom(p.position);
    u8 xs = detail::toast_x(p.position);
    Str place = fmt("%s %s", bottom ? "bottom-(--offset)" : "top-(--offset)",
                       xs == 0 ? "left-(--offset)" : xs == 1 ? "left-1/2 -translate-x-1/2" : "right-(--offset)");
    body = el(Tag::Ol, fmt("%.*s %.*s %.*s %.*s", (int)kToasterList.len(), kToasterList.ptr, (int)place.len(), place.ptr,
                                 (int)kToaster.len(), kToaster.ptr, (int)p.classes.len(), p.classes.ptr),
                 Slice<Node* const>(kids, n))
               ->ref(ol)
               ->tab_index(-1)
               ->data("toaster", "")
               ->data("y-position", bottom ? Str("bottom") : Str("top"))
               ->data("x-position", xs == 0 ? Str("left") : xs == 1 ? Str("center") : Str("right"))
               ->var("--width", "356px")
               ->var("--gap", fmt("%gpx", (f64)p.gap))
               ->var("--offset", fmt("%gpx", (f64)p.offset))
               ->var("--front-toast-height", fmt("%gpx", (f64)front_height))
               ->on(EventType::PointerEnter, [expanded](Event&) { expanded.set(true); })
               ->on(EventType::PointerMove, [expanded](Event&) { expanded.set(true); })
               ->on(EventType::PointerLeave,
                    [expanded, interacting, focused](Event&) {
                      if (!interacting.get() && !focused.get()) expanded.set(false);
                    })
               ->on(EventType::PointerDown,
                    [interacting](Event& e) {
                      const Attr* a = e.target ? find_attr(e.target, "data-dismissible") : nullptr;
                      if (a && a->value == "false") return;
                      interacting.set(true);
                    })
               ->on(EventType::PointerUp, settle)
               ->on(EventType::PointerCancel, settle)
               ->on(EventType::FocusIn, [doc, focused](Event&) { focused.set(doc->focus_visible); })
               ->on(EventType::FocusOut, [ol, focused, expanded, interacting](Event& e) {
                 Element* o = ol.get();
                 if (o && detail::contains(o, e.related)) return;  // moves inside
                 focused.set(false);
                 if (!interacting.get()) expanded.set(o && (o->state & StateHover));
               });
  }
  return portal(el(Tag::Section, "", body)
                       ->aria("label", "Notifications alt+T")
                       ->tab_index(-1)
                       ->aria("live", "polite")
                       ->aria("relevant", "additions text")
                       ->aria("atomic", "false"));
}

}  // namespace detail

inline constexpr LibraryComponent<detail::Toaster> Toaster{};

}  // namespace iw::ui::components
