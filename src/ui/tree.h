#pragma once
// Declarative components: functions that return element descriptions (Nodes), hooks for state
// that persists across renders, and reconciliation that turns descriptions into the persistent
// element tree of ui/dom.h with minimal changes and precise dirty bits.
//
//   struct CounterProps { i32 start = 0; };
//   Node* Counter(const CounterProps& p) {
//     StateHandle<i32> count = use_state(p.start);
//     use_effect([=] { log_info("count %d", count.get()); }, count.get());
//     return div("flex flex-col gap-2",
//                txt("text-sm text-muted-foreground", fmt("Count: %d", count.get())),
//                el(Tag::Button, "h-9 px-4", "Increment")->on_click([count] { count.set(count.get() + 1); }));
//   }
//   Document doc;
//   Ui ui;
//   ui.options.request_frame = [w] { platform::window_request_frame(w); };
//   ui.mount(&doc, Counter, CounterProps{.start = 1});
//
// Frame driver (the app): run_timers(), render() (renders dirty components, reconciles, updates
// elements and dirty bits), style and layout, flush_layout_effects() (overlays measure and
// position; may dirty components: render and lay out again), paint, flush_effects(). next_timer()
// tells when to request the next frame for timers. The testing toolkit (ui/testing.h) drives it
// headlessly.
//
// Three layers:
// - Nodes: throwaway descriptions of one render, bump-allocated in the rendering component's
//   render region with everything else the render allocates (props copies, fmt / str /
//   alloc results, callback copies). A region lives until its component renders again and
//   that render pass ends, and longer while anything still points into it: instances whose props
//   or children came from it, renders that read a memo value or a context value made by it,
//   effects whose body or cleanup it captured. So nodes handed to children (children, slot
//   props such as an icon or a title node), memoized views (such as fmt results) and nodes in
//   context values stay valid as long as they are used. Nodes kept in state or refs are not: debug
//   builds check that every node reconciled belongs to a live render.
// - Components: persistent instances with hook state, key and a copy of the last props.
// - Elements: the persistent DOM. The tree module owns their structure and content (classes,
//   attributes, text, handlers, derived state bits), never style, layout or paint results.
//
// Strings given to builders are views, read when the render function returns: string literals,
// fmt / str results, props, state and app data are fine; a String local to the render
// function is not (use fmt or str). Elements keep their own copies (class strings interned).
// Ternaries of literals decay to const char*: write cond ? Str("a") : Str("b").
//
// Nodes are immutable once handed on: children() and slot props give const Node*. To change
// one (the asChild pattern: a trigger merging its handlers into the child it is given), copy it
// into the current render with clone(node) and modify the copy:
//   Node* Trigger(const TriggerProps& p) {
//     return clone(children()[0])->on_click(p.on_toggle)->attr("data-state", p.open ? Str("open") : Str("closed"));
//   }
// Modifiers on a node another render created are a bug (debug builds assert).
//
// Memo: a component node whose props equal the instance's props (and that has no children, no
// pending state and no context change) is skipped with its whole subtree. Equality is operator==
// when the props type has one (a bare f32 compares numerically), else bytes (equal views point to
// the same data). Every props copy clears its padding (clear_padding), so equal values have equal
// bytes in any field order; floating-point fields compare by bits, so -0 after +0 costs one render.
// Callbacks (Fn) compare by function and captured bytes, their padding cleared too. operator== may
// compare contents (Str text): when it says equal while the bytes differ, the instance keeps its
// previous props and the region they point into, for at most 8 of its creator's renders (then it
// renders again), which bounds the memory such props pin. The text must still be there at the next
// compare: a parent's state String frees its old buffer when it changes, so compare a caller's Str
// by view (detail::same_view: pointer and length), or copy it in own() (see component()). Root props
// are never memo-compared.
//
// Hooks are identified by call site (file, line, column, captured by default arguments) plus an
// occurrence count for calls from loops, so hooks may be called conditionally. Custom hooks
// (functions that call hooks) take a Site last and open a HookScope with it, so each call of the
// custom hook gets its own hooks:
//   StateHandle<bool> use_toggle(bool init, Site site = Site()) {
//     HookScope scope(site);
//     return use_state(init);
//   }
// Loop occurrences are positional: skipping the first item can assign its state to the next.
// Debug builds warn once per instance if repeated calls change count, a surviving site changes
// hook kind, or surviving sites change relative order. Replacing independent sites is quiet.
// Skipping a hook at an independent site does not shift other hooks. For a varying list of
// stateful components, use component(Row, props)->key(id). Debug warns once per creator in a Ui
// session for an unkeyed component's occupied slot changing type/key, or an explicit repeat/map
// changing unkeyed row count. Changing arity or filling holes alone is quiet outside those lists.
// These checks do not change hook lookup or reconciliation.
// A hook keeps its storage until the component unmounts; an effect or timer that a render does
// not call is cleaned up (stopped) and starts over when called again. Effects run children
// before parents, every cleanup before any new run, layout effects before effects; unmounting
// cleans up children before parents. Hook values may be non-trivial (String, Array): they are
// destroyed on unmount.
//
// Callbacks capture by value (Fn captures are trivially copyable): StateHandle, Ref and TimerId
// handles, ids, pointers to app data. Handles are generation checked: using one after its
// component unmounted reads a default value and ignores writes (one debug log), never crashes.
// Views into render memory (fmt results) captured by a callback are valid until the component
// renders again. The element handler lists always hold the latest render's callbacks.
//
// Controlled inputs: ->value(v) makes an Input or TextArea show v. What the user types changes
// the element right away (Ui::set_element_text), then its component renders again, so an edit
// the handlers did not accept into state is reverted (like React). Handlers take the new value from
// the Input event: ->on_input([v](Event& e) { v.set(String(e.text)); }). Uncontrolled inputs start
// from ->default_value(v) and keep what the user types.
//
// The first Ui establishes the UI thread for the lifetime of the process. From a worker,
// use platform::post([h] { h.set(5); }) if that owner runs the platform main loop. A custom
// host with another UI thread must queue the callback for its owner instead.
// The use_state handle is StateHandle<T>; State is the pseudo-class bit enum of ui/dom.h.
#include "base/base.h"
#include "ui/dom.h"

namespace iw::ui {

struct Ui;
class Theme;
struct Runtime;
struct Node;
struct Component;

using AnyFn = void (*)();

// Where a hook is called. Captured by default arguments at the caller.
struct Site {
  const char* file;
  u32 line;
  u32 column;
  constexpr Site(const char* f = __builtin_FILE(), u32 l = __builtin_LINE(), u32 c = __builtin_COLUMN())
      : file(f), line(l), column(c) {}
};

// Opened by custom hooks with the Site they take (see the top): the hooks called while it is
// open are keyed by that call site too, so each call of the custom hook has its own hooks, and
// a conditional call shifts nothing. Scopes nest.
struct HookScope {
  explicit HookScope(const Site& site);
  ~HookScope();
  HookScope(const HookScope&) = delete;
  HookScope& operator=(const HookScope&) = delete;
  Ui& ui;
  u64 saved;
};

namespace detail {
// Active Ui while a component render or once() build is running. Plain global: the single-UI-thread
// invariant is enforced by bind_ui_thread() and avoids TLS overhead on every node builder and hook.
extern Ui* g_build;
[[noreturn]] void panic_outside_render(const char* fn);
IW_INLINE Ui& active_ui(const char* fn) {
#if IW_DEBUG
  check_ui_thread(fn);
#endif
  if (IW_UNLIKELY(!g_build)) panic_outside_render(fn);
  return *g_build;
}

// Low-level class replacement for the cascade benchmarks and the runtime's theme controller.
void replace_root_element_classes(Ui& ui, Classes classes);

struct Region;

template<typename T> inline constexpr bool is_void = false;
template<> inline constexpr bool is_void<void> = true;
template<typename T> struct RemoveCv { using Type = T; };
template<typename T> struct RemoveCv<const T> { using Type = T; };
template<typename T> using Plain = typename RemoveCv<typename RemoveRef<T>::Type>::Type;

// Equality for state setters, memo and dependency lists: operator== when the type has one, bytes
// when it has unique object representations, otherwise never equal.
template<typename T> bool values_equal(const T& a, const T& b) {
  if constexpr (requires(const T& x, const T& y) { (bool)(x == y); }) return (bool)(a == b);
  else if constexpr (__has_unique_object_representations(T)) return memcmp(&a, &b, sizeof(T)) == 0;
  else return false;
}
inline bool values_equal(const String& a, const String& b) { return a.str() == b.str(); }
template<typename T> bool values_equal(const Array<T>& a, const Array<T>& b) {
  if (a.len != b.len) return false;
  for (u32 i = 0; i < a.len; i++)
    if (!values_equal(a[i], b[i])) return false;
  return true;
}
template<typename T> inline constexpr bool has_equality =
    requires(const T& x, const T& y) { (bool)(x == y); } || __has_unique_object_representations(T);
// Ui::verify only, false otherwise: a and b hold the same text.
bool verify_same_text(Str a, Str b);
// Props equality for a Str a caller passed: the same view (pointer and length; two empty texts
// are equal), without reading the text, which may be gone by the next compare (see Memo).
// Ui::verify also counts the same text as equal, so a fmt label made again is not reported.
inline bool same_view(Str a, Str b) {
  return a.len() == b.len() && (a.ptr == b.ptr || !a.len() || verify_same_text(a, b));
}

// Generation-checked hook slot table shared by every Ui on the thread. Entry 0 is never valid.
struct HandleEntry {
  void* value;
  Component* owner;
  u32 gen;
  union {
    u32 next_free;
    bool paint_binding;  // live entries only; distinguishes the payload when a node ref commits
  };
};
extern Array<HandleEntry> g_handles;
#if IW_DEBUG
#define IW_TREE_UI_THREAD(operation) ::iw::ui::detail::check_ui_thread(#operation)
#else
#define IW_TREE_UI_THREAD(operation) ((void)0)
#endif
IW_INLINE void* handle_value(u32 index, u32 gen) {
  if (index >= g_handles.len) return nullptr;
  const HandleEntry& e = g_handles.data[index];
  return e.gen == gen ? e.value : nullptr;
}
void handle_changed(u32 index);  // marks the owning component dirty
bool queue_handle_change(u32 index);  // dirty only, for a batch that requests its frame afterwards
void dead_handle(const char* what);
extern u32 g_dead_handle_uses;  // writes through handles of unmounted components (ignored)
template<typename T> T& dead_value() {
  static T v{};
  return v;
}
template<typename T> const void* type_tag() {
  static const char tag = 0;
  return &tag;
}
#if IW_DEBUG
struct OnceSite {
  const char* file;
  const char* function;
  u32 line;
  u32 column;
  constexpr OnceSite(const char* f = __builtin_FILE(), const char* fn = __builtin_FUNCTION(),
                     u32 l = __builtin_LINE(), u32 c = __builtin_COLUMN())
      : file(f), function(fn), line(l), column(c) {}
};
extern thread_local bool g_in_once;
[[noreturn]] void panic_in_once(const char* what, const Site* hook_site = nullptr);
struct PropsType;
struct BuildScope {
  Ui* prev;
  bool saved_once = false;
  Ui* saved_once_ui = nullptr;
  const PropsType* saved_once_type = nullptr;
  u32 saved_once_id = 0;
  OnceSite saved_once_site = {};
  explicit BuildScope(Ui* next);
  ~BuildScope();
  BuildScope(const BuildScope&) = delete;
  BuildScope& operator=(const BuildScope&) = delete;
};
#else
struct BuildScope {
  Ui* prev;
  explicit BuildScope(Ui* next) : prev(g_build) { g_build = next; }
  ~BuildScope() { g_build = prev; }
  BuildScope(const BuildScope&) = delete;
  BuildScope& operator=(const BuildScope&) = delete;
};
#endif

}  // namespace detail

// Handle to a use_state value. Trivially copyable: capture it by value in callbacks.
template<typename T> struct StateHandle {
  u32 index = 0;
  u32 gen = 0;

  bool alive() const { return detail::handle_value(index, gen) != nullptr; }
  // The current value (a default T once the component unmounted).
  const T& get() const {
#if IW_DEBUG
    if (IW_UNLIKELY(detail::g_in_once)) detail::panic_in_once("state read");
#endif
    if (T* p = (T*)detail::handle_value(index, gen)) return *p;
    return detail::dead_value<T>();
  }
  // Stores v and schedules a render of the component. Equal values are ignored. Several sets
  // before the next render cost one render. Applies immediately: get() returns v right away.
  void set(T v) const {
    IW_TREE_UI_THREAD(StateHandle::set);
#if IW_DEBUG
    if (IW_UNLIKELY(detail::g_in_once)) detail::panic_in_once("state write");
#endif
    T* p = (T*)detail::handle_value(index, gen);
    if (!p) {
      detail::dead_handle("StateHandle::set on an unmounted component");
      return;
    }
    if (detail::values_equal(*p, v)) return;
    *p = move(v);
    detail::handle_changed(index);
  }
  // f(T&) edits the value in place, then the component re-renders.
  template<typename F> void update(F&& f) const {
    IW_TREE_UI_THREAD(StateHandle::update);
#if IW_DEBUG
    if (IW_UNLIKELY(detail::g_in_once)) detail::panic_in_once("state write");
#endif
    T* p = (T*)detail::handle_value(index, gen);
    if (!p) {
      detail::dead_handle("StateHandle::update on an unmounted component");
      return;
    }
    f(*p);
    detail::handle_changed(index);
  }
};

// Handle to a use_ref value: persistent storage that does not re-render when written.
template<typename T> struct Ref {
  u32 index = 0;
  u32 gen = 0;

  // Null once the component unmounted.
  T* ptr() const { return (T*)detail::handle_value(index, gen); }
  T& get() const {
    if (T* p = ptr()) return *p;
    return detail::dead_value<T>();
  }
  void set(T v) const {
    if (T* p = ptr()) *p = move(v);
  }
};

namespace detail {
struct UiState;
struct PaintBinding {
  // Node's existing ref machinery writes the first member. The checked slot and its
  // scheduling owner share the same 16-byte pool class as an Element* alone.
  Element* element;
  UiState* owner;
};
static_assert(__is_standard_layout(PaintBinding) && offsetof(PaintBinding, element) == 0);
class PaintRef {
 public:
  PaintRef() = default;
  explicit PaintRef(Ref<PaintBinding> binding) : slot(binding) {}
  const PaintRef* operator->() const { return this; }
  void set_translate(f32 dx, f32 dy) const;
 private:
  Ref<PaintBinding> slot;
  friend struct iw::ui::Node;
};
}  // namespace detail

// Context: a value provided to a subtree (provide) and read below (use_context). Declare
// contexts as globals: their address is their identity.
//   inline const Context<bool> kDense{false};
template<typename T> struct Context {
  T fallback;  // read when no provider is above
  constexpr Context() : fallback() {}
  constexpr explicit Context(T v) : fallback(v) {}
};

// Effect callback: a lambda returning nothing, or returning its cleanup (a lambda or Fn<void()>).
// Implicitly constructed at the call, which records the hook's call site.
struct EffectFn {
  Fn<Fn<void()>()> fn;
  Site site;
  template<typename F> EffectFn(F f, Site s = Site()) : site(s) {
    if constexpr (detail::is_void<decltype(f())>) fn = [f]() -> Fn<void()> {
      f();
      return nullptr;
    };
    else fn = f;
  }
};

// Timer hook callback (records the call site like EffectFn).
struct Callback {
  Fn<void()> fn;
  Site site;
  template<typename F> Callback(F f, Site s = Site()) : fn(f), site(s) {}
};

struct TimerId {
  u32 index = 0;
  u32 gen = 0;
};

// Several dependencies for use_memo: use_memo(fn, deps(a, b)).
template<typename... D> struct DepList;
template<> struct DepList<> {};
template<typename H, typename... T> struct DepList<H, T...> {
  const H& head;
  DepList<T...> tail;
};
inline DepList<> deps() { return {}; }
template<typename H, typename... T> DepList<H, T...> deps(const H& h, const T&... t) { return {h, deps(t...)}; }

template<typename S, typename A> struct Reducer {
  StateHandle<S> state;
  S (*reduce)(const S&, const A&) = nullptr;
  const S& get() const { return state.get(); }
  void dispatch(const A& action) const {
    IW_TREE_UI_THREAD(Reducer::dispatch);
    if (state.alive()) state.set(reduce(state.get(), action));
  }
};

#if IW_DEBUG
namespace overlay { template<typename T> struct Controlled; }  // overlay.h: component() checks its debug flags
#endif
namespace detail {

// Stored dependency values: Str dependencies keep a copy of their text.
template<typename T> struct DepValue {
  using Type = T;
};
template<usize N> struct DepValue<char[N]> {
  using Type = Str;
};
template<typename T> struct DepCell {
  T v;
  void assign(const T& x) { v = x; }
  bool same(const T& x) const { return values_equal(v, x); }
};
template<> struct DepCell<Str> {
  String v;
  void assign(Str x) {
    v.clear();
    v.append(x);
  }
  bool same(Str x) const { return v.str() == x; }
};
template<usize N> IW_INLINE Str dep_view(const char (&s)[N]) { return Str(s, N - 1); }
template<typename T> IW_INLINE const T& dep_view(const T& v) { return v; }

template<typename... T> struct DepStore;
template<> struct DepStore<> {
  void assign(const DepList<>&) {}
  bool same(const DepList<>&) const { return true; }
};
template<typename H, typename... T> struct DepStore<H, T...> {
  DepCell<typename DepValue<H>::Type> head;
  DepStore<T...> tail;
  void assign(const DepList<H, T...>& d) {
    head.assign(dep_view(d.head));
    tail.assign(d.tail);
  }
  bool same(const DepList<H, T...>& d) const { return head.same(dep_view(d.head)) && tail.same(d.tail); }
};
template<typename T> struct IsDepList {
  static constexpr bool value = false;
};
template<typename... T> struct IsDepList<DepList<T...>> {
  static constexpr bool value = true;
};

enum class HookKind : u8 { State, Ref, Effect, LayoutEffect, Memo, Context, Id, Timer, Subscription };

// One hook of a component instance.
#if IW_DEBUG
struct Interned;
#endif
struct HookSlot {
#if IW_DEBUG
  Interned* diagnostic_file = nullptr;
  u32 diagnostic_line = 0;
#endif
  u64 key = 0;                 // call site and occurrence
  void* value = nullptr;       // pool block
  void (*dtor)(void*) = nullptr;
  const void* type = nullptr;  // type_tag of the value (a call site in a template may change type)
  u32 size = 0;                // pool block size
  u32 handle = 0;              // g_handles index
  u32 epoch = 0;               // the component's render count when last called
  HookKind kind = HookKind::State;
#if IW_DEBUG
  u32 render_order = 0;  // 1-based position when last visited
  bool repeated = false;
#endif
};

struct EffectData {
  Fn<Fn<void()>()> body;
  Fn<void()> cleanup;
  void* deps = nullptr;  // DepStore<...>, pool block
  void (*deps_dtor)(void*) = nullptr;
  const void* deps_type = nullptr;
  Region* body_region = nullptr;     // the render the pending body comes from (held until it runs)
  Region* cleanup_region = nullptr;  // the render the cleanup's body came from (held until it runs)
  u32 deps_size = 0;
  bool pending = false;  // deps changed: run cleanup and body at the next flush
  bool queued = false;
  bool layout = false;
  bool drop = false;     // not called by the last render: run the cleanup only
};

// region first: hook teardown releases it without knowing R and S.
template<typename R, typename S> struct MemoData {
  Region* region;  // the render that computed value (it may point into that render's memory)
  R value;
  S deps;
};

// use_timeout / use_interval state. Cancels its timer when the hook is destroyed.
struct TimerState {
  Ui* ui = nullptr;
  Fn<void()> cb;  // the latest callback
  TimerId id;
  bool restart = false;  // a render did not call the hook: the timer stopped, it starts over when called
  ~TimerState();
};
template<typename S> struct TimerData {
  TimerState t;  // first: the hook value pointer is the TimerState
  S deps;
};

template<typename T> void destroy(void* p) { ((T*)p)->~T(); }

// Hook slot of the rendering component for this call site (created empty when new; value null).
// The pointer is valid until the next hook call.
HookSlot* hook_get(Ui& ui, const Site& site, HookKind kind, const void* type);
// Allocates the slot's value storage and registers its handle.
void* hook_alloc(Ui& ui, HookSlot* h, u32 size, u32 align, void (*dtor)(void*));
template<typename T, typename... A> T* hook_construct(Ui& ui, HookSlot* h, A&&... args) {
  void* p = hook_alloc(ui, h, sizeof(T), alignof(T), IW_TRIVIAL_DTOR(T) ? nullptr : &destroy<T>);
  return IW_NEW(p) T(forward<A>(args)...);
}
void* deps_alloc(Ui& ui, EffectData* e, u32 size, u32 align, void (*dtor)(void*), const void* type);
void effect_changed(Ui& ui, HookSlot* h, EffectData* e, const EffectFn& fn);
bool verifying(Ui& ui);
void verify_mismatch(Ui& ui, const Site& site, const char* what);
#if IW_DEBUG
// The rendering component got a Controlled<Str> that still views a caller's String (ptr): its
// props type misses own(). Reports once per props type; not for the root, whose props follow the
// mount contract (Ui::mount).
void report_borrowed_controlled(Ui& ui, const char* ptr);
// A set value given at site that a component cannot change (it has no change callback and is
// neither read only nor disabled): "ui: <file>:<line>:<column>: <what>". Reports once per site.
void report_fixed_value(Ui& ui, const Site& site, const char* what);
#endif
const void* context_hook(Ui& ui, const Site& site, const void* ctx);
const void* context_at(const Element* el, const void* ctx);
Ui* element_ui(const Element* el);  // mounted host or synthetic root; null once retirement begins
Ref<Element*> element_ref(const Element* el);  // the ref el's node binds (->ref); {} for none
void timer_hook(Ui& ui, TimerState* t, u32 handle, const Callback& cb, f64 ms, bool interval, bool changed);
// Points *slot at the rendering component's region (a reference), releasing the previous one.
void pin_render(Ui& ui, Region** slot);
// The rendering component's region keeps r alive (it reads something r holds).
void pin_region(Ui& ui, Region* r);

// Type-erased operations on one component props type.
struct PropsType {
  u32 size;
  u32 align;
  bool (*equal)(const void* a, const void* b);  // null: never equal
  bool bytewise;                                // equal compares bytes
  // Opt-in: equal values also have identical borrowed pointers (including captures), so a
  // memo hit can release the previous parent region even when the bytes differ (+0 and -0).
  bool memo_equal_keeps_references = false;
  void (*copy)(void* dst, const void* src);     // copy-constructs into raw storage
  Node* (*render)(AnyFn fn, const void* props);
  const char* (*name)();  // a string containing the props type name (debug output)
#if IW_DEBUG
  void (*check_node_key)(const void*, u64) = nullptr;
  Str component_name;
  bool library = false;  // a library call (LibraryComponent): named, and traced at the caller's line
  // The prop holding byte (its member name in *name when name is not null), or -1.
  i32 (*prop_index)(const void*, u32, const char** name) = nullptr;
#endif
};
#if IW_DEBUG
// Clang visits members in declaration order. A scalar inside a nested struct belongs to
// the outer prop. Inspect addresses, not field values (in particular, never follow a Str).
struct PropVisitor {
  usize byte;
  i32 index = -1, found = -1;
  const char *member = nullptr, *found_member = nullptr;
  template<typename... A> void operator()(const char*, const A&...) {}
  template<usize N, typename... V>
  void operator()(const char* fmt, const char (&indent)[N], const char*, const char* name, const V&... v) {
    (void)indent;
    if (N == 3) {
      ++index;
      member = name;
    }
    if constexpr (sizeof...(V) == 1) {
      auto check = [&](auto& value) {
        using T = Plain<decltype(value)>;
        usize addr = (usize)&value, size = sizeof(T);
        if constexpr (__is_pointer(T)) {
          if constexpr (requires { sizeof(*value); }) {
            if (strstr(fmt, "*%p")) { addr = (usize)value; size = sizeof(*value); }
          }
        }
        if (byte >= addr && byte - addr < size) {
          found = index;
          found_member = member;
        }
      };
      (check(v), ...);
    }
  }
};
template<typename P> i32 prop_at_byte(const void* p, u32 byte, const char** name) {
  if constexpr (__is_class(P) && __is_aggregate(P) && __is_standard_layout(P)) {
    PropVisitor visit{(usize)p + byte};
    __builtin_dump_struct((const P*)p, visit);
    if (name) *name = visit.found_member;
    return visit.found;
  } else return -1;
}
// The Controlled<Str> members of a props type (overlay.h): where their set and borrowed flags are,
// found by the same walk once per type. At most kMax members per type are checked.
struct BorrowFlags {
  static constexpr u32 kMax = 8;
  u32 count = 0;
  struct At {
    u32 set, borrowed;   // byte offsets in the props
    const char* member;  // the props member holding it (the outer one in a nested struct)
  } at[kMax] = {};
};
struct BorrowVisitor {
  usize base;
  BorrowFlags* flags;
  const char* member = nullptr;
  template<typename... A> void operator()(const char*, const A&...) {}
  template<usize N, typename... V>
  void operator()(const char*, const char (&)[N], const char*, const char* name, const V&... v) {
    if (N == 3) member = name;
    (add(v), ...);
  }
  template<typename V> void add(const V& v) {
    if constexpr (is_same<V, const overlay::Controlled<Str>*>)
      if (flags->count < BorrowFlags::kMax)
        flags->at[flags->count++] = {(u32)((usize)&v->set - base), (u32)((usize)&v->borrowed - base), member};
  }
};
// The component's props (type) hold a Controlled<Str> member that still views a caller's String
// after component()'s copy: the type misses own(). Reports once per props type, as report_borrowed_controlled.
void report_borrowed_props(Ui& ui, const PropsType* type, const char* member);
// component()'s props copy, after own() when P has it. A type the walk cannot visit is not checked; one
// with no Controlled<Str> member does no work after its first call.
template<typename P> void check_borrowed_props(Ui& ui, const PropsType* type, const P* copy) {
  if constexpr (__is_class(P) && __is_aggregate(P) && __is_standard_layout(P)) {
    static const BorrowFlags flags = [copy] {
      BorrowFlags found;
      BorrowVisitor visit{(usize)copy, &found};
      __builtin_dump_struct(copy, visit);
      return found;
    }();
    const u8* bytes = (const u8*)copy;
    for (u32 i = 0; i < flags.count; ++i) {
      if (bytes[flags.at[i].set] && bytes[flags.at[i].borrowed]) {
        report_borrowed_props(ui, type, flags.at[i].member);
        return;
      }
    }
  }
}

template<typename P> constexpr auto node_key_check() -> void (*)(const void*, u64) {
  if constexpr (requires(const P& p, u64 key) { p.debug_check_node_key(key); })
    return [](const void* p, u64 key) { ((const P*)p)->debug_check_node_key(key); };
  else return nullptr;
}
#endif
template<typename P> struct PropsOps {
  static bool equal(const void* a, const void* b) { return values_equal(*(const P*)a, *(const P*)b); }
  static bool bytes_equal(const void* a, const void* b) { return memcmp(a, b, sizeof(P)) == 0; }
  static void copy(void* dst, const void* src) { clear_padding(IW_NEW(dst) P(*(const P*)src)); }
  static Node* render(AnyFn fn, const void* props) { return ((Node* (*)(const P&))fn)(*(const P*)props); }
  static const char* name() { return __PRETTY_FUNCTION__; }
};
template<typename P> inline constexpr bool memo_equal_keeps_references = requires { requires P::memo_equal_keeps_references; };
template<typename P> inline constexpr bool has_props_operator_eq = requires(const P& x, const P& y) { (bool)(x == y); };
// Props without operator== compare by bytes: every copy clears its padding (see Memo).
template<typename P> inline constexpr bool props_bytewise = !has_props_operator_eq<P> && IW_TRIVIAL_COPY(P);
template<typename P> inline constexpr PropsType kPropsType = {
    .size = sizeof(P),
    .align = alignof(P),
    .equal = props_bytewise<P> ? &PropsOps<P>::bytes_equal : has_equality<P> ? &PropsOps<P>::equal : nullptr,
    .bytewise = props_bytewise<P>,
    .memo_equal_keeps_references = memo_equal_keeps_references<P>,
    .copy = &PropsOps<P>::copy,
    .render = &PropsOps<P>::render,
    .name = &PropsOps<P>::name,
#if IW_DEBUG
    .check_node_key = node_key_check<P>(),
    .prop_index = &prop_at_byte<P>,
#endif
};
struct NoProps {
  bool operator==(const NoProps&) const { return true; }
};
inline constexpr PropsType kNoPropsType = {
    .size = 0, .align = 1, .equal = &PropsOps<NoProps>::equal, .bytewise = false,
    .copy = &PropsOps<NoProps>::copy,
    .render = [](AnyFn fn, const void*) { return ((Node* (*)())fn)(); },
    .name = [] { return "[P = NoProps]"; },
};

template<typename P> P component_props(Node* (*)(const P&));
NoProps component_props(Node* (*)());
template<auto F> using ComponentProps = decltype(component_props(F));
template<auto F> constexpr const PropsType* component_type() {
  if constexpr (is_same<decltype(F), Node* (*)()>) return &kNoPropsType;
  else return &kPropsType<ComponentProps<F>>;
}
#if IW_DEBUG
consteval Str signature_function_name(Str sig) {
  constexpr Str marker = "F = ";
  for (usize i = 0; i + marker.len() < sig.len(); ++i) {
    if (__builtin_memcmp(sig.ptr + i, marker.ptr, marker.len()) != 0) continue;
    usize start = i + marker.len();
    if (sig[start] == '&') ++start;
    usize end = sig.len() - 1;  // the outer ']', not one inside a template argument
    for (usize j = start; j < end; ++j) if (sig[j] == ';') { end = j; break; }
    return {sig.ptr + start, end - start};
  }
  return {};
}
template<auto F> consteval Str function_name() {
  constexpr Str name = signature_function_name(__PRETTY_FUNCTION__);
  static_assert(!name.empty(), "expected a clang signature containing F = component");
  return name;
}
template<auto F> inline constexpr PropsType kNamedType = [] {
  PropsType t = *component_type<F>();
  t.component_name = function_name<F>();
  return t;
}();
template<auto F> inline constexpr PropsType kLibraryType = [] {
  PropsType t = kNamedType<F>;
  t.library = true;
  return t;
}();
#endif
template<auto F> constexpr const PropsType* named_type() {
#if IW_DEBUG
  return &kNamedType<F>;
#else
  return component_type<F>();
#endif
}

// Type-erased operations on one context value type.
struct ValueType {
  u32 size;
  u32 align;
  bool (*equal)(const void* a, const void* b);  // null: never equal
};
template<typename T> inline constexpr ValueType kValueType = {
    .size = sizeof(T),
    .align = alignof(T),
    .equal = has_equality<T> ? &PropsOps<T>::equal : nullptr,
};

}  // namespace detail

enum class NodeKind : u8 { Element, Component, Fragment, Provider, Portal, Once };

enum NodeFlags : u8 {
  NodeKeyed = 1 << 0,
  NodeValue = 1 << 1,      // value() was called: the tree controls an input's text
  NodeTabIndex = 1 << 2,   // tab_index() was called
  NodeFocusable = 1 << 3,  // focusable() was called
  NodeFocusableOn = 1 << 4,
  NodeDefaultValue = 1 << 5,  // default_value() was called: the text of a new element
  NodeColorRuns = 1 << 6,
};

// A description of one element, component, fragment, context provider or portal, valid during
// the render pass. Modifiers chain: div("...")->key(id)->attr("data-state", "open").
struct Node {
  NodeKind kind = NodeKind::Element;
  Tag tag = Tag::Div;
  u8 flags = 0;
  u8 reserved = 0;
  u32 child_count = 0;
  u64 key_value = 0;
  Node* const* children = nullptr;
  Component* owner = nullptr;  // the component whose render created the node
#if IW_DEBUG
  u32 serial = 0;  // the render region that holds it (checked: nodes live as long as it)
#endif

  // Identity among siblings: keyed nodes match the element or component instance with the same
  // key and type wherever it moved; unkeyed nodes match by position.
  Node* key(u64 k);
  Node* key(Str k);

  // Element nodes only. Attribute names starting with "--" are inline custom properties.
  // On another node (a component a library call mounts, a fragment) an element modifier is a
  // bug: debug stops, naming the modifier and the component; release logs the first one and
  // writes nothing.
  Node* attr(Str name, Str value);
  Node* data(Str name, Str value);  // "data-" name
  Node* aria(Str name, Str value);  // "aria-" name
  // A custom property: the name starts with "--" (->var("--sidebar-width", "16rem")), read by classes
  // like w-(--sidebar-width). Debug builds log a name without "--" (once per component).
  Node* var(Str name, Str value, Site site = Site()) {
#if IW_DEBUG
    element_only("var");
    if (!starts_with(name, "--")) warn_var_name(name, site);
#else
    (void)site;
#endif
    return attr(name, value);
  }
  // Element-local layout value, not an inherited CSS text variable.
  // Example: div("basis-(--panel-a)")->style_num("--panel-a", 37.5f, Unit::Percent).
  Node* style_num(Str name, f32 value, Unit unit);
  Node* role(Str r) { return element_only("role")->attr("role", r); }
  Node* test_id(Str v) { return element_only("test_id")->attr("data-testid", v); }
  Node* placeholder(Str v) { return element_only("placeholder")->attr("placeholder", v); }
  // What the element is to its window: a title bar's caption, a window button (data-window-area,
  // read in the subtrees of ui/window.h's use_window_areas).
  Node* window_area(platform::HitArea a);
  // Boolean attributes (present with an empty value when on). They derive the element's
  // StateDisabled, StateChecked... bits.
  Node* disabled(bool on = true) { return element_only("disabled")->flag_attr("disabled", on); }
  Node* checked(bool on = true) { return element_only("checked")->flag_attr("checked", on); }
  Node* indeterminate(bool on = true) { return element_only("indeterminate")->flag_attr("indeterminate", on); }
  Node* read_only(bool on = true) { return element_only("read_only")->flag_attr("readonly", on); }
  Node* required(bool on = true) { return element_only("required")->flag_attr("required", on); }
  Node* open(bool on = true) { return element_only("open")->flag_attr("open", on); }
  // Input and TextArea value (controlled input). Without it the tree leaves the element's text alone.
  Node* value(Str v);
  // Input and TextArea initial value (uncontrolled input): set when the element is created, then
  // the user's to edit (React's defaultValue).
  Node* default_value(Str v);
  // >= 0: focusable and in the tab order (positive values first); negative: focusable, not tabbable
  // (HTML tabindex="-1"; Element::tab_index stores -2, see ui/dom.h).
  // Default: 0 for Button, Input, TextArea and A with href, otherwise not focusable.
  Node* tab_index(i32 i);
  Node* focusable(bool on);
  // Handlers run during event dispatch (ui/dom.h). A null Fn adds nothing.
  Node* on(EventType type, Fn<void(Event&)> fn, bool capture = false);
  template<typename F> Node* on_click(F&& f) { return on(EventType::Click, event_fn(f)); }
  // Example: el->on_context_menu([](Event& e) { show_menu(e.target); }).
  template<typename F> Node* on_context_menu(F&& f) { return on(EventType::ContextMenu, event_fn(f)); }
  template<typename F> Node* on_double_click(F&& f) { return on(EventType::DoubleClick, event_fn(f)); }
  template<typename F> Node* on_pointer_down(F&& f) { return on(EventType::PointerDown, event_fn(f)); }
  template<typename F> Node* on_pointer_up(F&& f) { return on(EventType::PointerUp, event_fn(f)); }
  template<typename F> Node* on_pointer_enter(F&& f) { return on(EventType::PointerEnter, event_fn(f)); }
  template<typename F> Node* on_pointer_leave(F&& f) { return on(EventType::PointerLeave, event_fn(f)); }
  template<typename F> Node* on_key_down(F&& f) { return on(EventType::KeyDown, event_fn(f)); }
  template<typename F> Node* on_key_up(F&& f) { return on(EventType::KeyUp, event_fn(f)); }
  template<typename F> Node* on_text(F&& f) { return on(EventType::Text, event_fn(f)); }
  template<typename F> Node* on_focus(F&& f) { return on(EventType::Focus, event_fn(f)); }
  template<typename F> Node* on_blur(F&& f) { return on(EventType::Blur, event_fn(f)); }
  // Input and TextArea: the user changed the value (e.text: the new value, like React's onChange),
  // the value was committed (blur, Enter); Form: submitted (Enter in an input, a submit button).
  template<typename F> Node* on_input(F&& f) { return on(EventType::Input, event_fn(f)); }
  template<typename F> Node* on_change(F&& f) { return on(EventType::Change, event_fn(f)); }
  template<typename F> Node* on_submit(F&& f) { return on(EventType::Submit, event_fn(f)); }
  // Filled with the element after the render pass commits, cleared (null) when it is destroyed.
  Node* ref(Ref<Element*> r);
  Node* ref(detail::PaintRef r) { return ref(Ref<Element*>{r.slot.index, r.slot.gen}); }

  // Converts a callback with or without the Event& parameter.
  template<typename F> static Fn<void(Event&)> event_fn(F& f) {
    using P = detail::Plain<F>;
    if constexpr (is_same<P, decltype(nullptr)>) {
      return {};
    } else if constexpr (is_same<P, Fn<void(Event&)>>) {
      return f;
    } else if constexpr (is_same<P, Fn<void()>>) {
      return wrap_fn(f);
    } else if constexpr (requires(P& g, Event& e) { g(e); }) {
      return Fn<void(Event&)>(f);
    } else {
      P g = f;
      return [g](Event&) { g(); };
    }
  }
  static Fn<void(Event&)> wrap_fn(const Fn<void()>& f);  // copies f into the render region

 private:
  Node* flag_attr(Str name, bool on) {
    if (on) return attr(name, Str());
#if IW_DEBUG
    check_modifiable_debug();
#endif
    return this;
  }
  // Debug builds check the kind in the inline modifiers too, so the report names the one called.
  Node* element_only([[maybe_unused]] const char* modifier) {
#if IW_DEBUG
    if (kind != NodeKind::Element) refuse_modifier(modifier);
#endif
    return this;
  }
  Node* refuse_modifier(const char* modifier, Str name = {});
#if IW_DEBUG
  void check_modifiable_debug() const;
  void warn_var_name(Str name, const Site& site);
#endif
};

// Element and text nodes.
namespace detail {
struct NumericBinding {
  NumericValue value;
  const NumericBinding* next;
};
}  // namespace detail
struct ElementNode : Node {
  const detail::NumericBinding* numeric = nullptr;
  Classes classes;
  Str text;  // Text: the text; Input/TextArea: the value (NodeValue) or initial value (NodeDefaultValue)
  Attr* attrs = nullptr;
  Handler* handlers = nullptr;
  u16 attr_count = 0, attr_cap = 0;
  u16 handler_count = 0, handler_cap = 0;
  i32 tab_index_value = -1;
  u32 icon = 0;
  Ref<Element*> ref_handle;
};

struct ComponentNode : Node {
  AnyFn fn = nullptr;
  const detail::PropsType* type = nullptr;
  const void* props = nullptr;  // copy in the creator's region
  detail::Region* region = nullptr;  // the region holding the node, props and children
};
struct RunTextNode : ElementNode {
  Slice<const text::ColorRun> runs;
};

struct ProviderNode : Node {
  const void* context = nullptr;
  const detail::ValueType* type = nullptr;
  const void* value = nullptr;       // copy in the creator's region
  detail::Region* region = nullptr;  // the creator's region: what the value may point into
};

struct OnceNode : Node {
  Node* (*fn)() = nullptr;
#if IW_DEBUG
  detail::OnceSite site = {};
#endif
};

namespace detail {
template<typename T> struct RemovePtr { using Type = T; };
template<typename T> struct RemovePtr<T*> { using Type = T; };
template<typename T>
inline constexpr bool is_node_ptr = __is_pointer(Plain<T>) &&
    __is_base_of(Node, Plain<typename RemovePtr<Plain<T>>::Type>);
}  // namespace detail

struct UiOptions {
  // Called when a render is needed (state set, context change): the app requests a frame. Called
  // once until the next render(). A changed paint-only ref also requests a frame, once until paint.
  Fn<void()> request_frame;
  // Timer clock in time_ns units. Null: time_ns. The testing toolkit installs a fake clock.
  Fn<u64()> now;
  // Moves keyboard focus to el (the events module provides it; the testing toolkit installs its
  // own). Components call current_ui().focus(el).
  Fn<void(Element*)> focus;
  // Called after the tree replaced the text of an Input or TextArea: a render's value() or
  // default_value(), or set_element_text. The text input module brings its state up to date.
  Fn<void(Element*)> text_changed;
  // After each render pass, re-render every component and check that the output equals the
  // current tree (catches impure components and missing dependencies). Doubles render cost:
  // tests and debugging only.
  bool verify = false;
};

// Counters of the last render pass.
struct RenderStats {
  u32 rendered = 0;    // component renders
  u32 skipped = 0;     // memoized components skipped with their subtree
  u32 touched = 0;     // elements reconciled (compared, updated or created)
  u32 created = 0;     // elements created
  u32 removed = 0;     // elements destroyed
  u32 inserted = 0;    // elements inserted into a parent (created or moved)
  u32 moved = 0;       // existing elements moved within their parent
  u32 changed = 0;     // existing elements whose classes, attributes, state or text changed
  u64 node_bytes = 0;  // render region bytes allocated
};

#if IW_DEBUG
enum class RenderReason : u8 { Forced, State, Parent, Props, Context };
struct RenderEntry {
  Str component;
  u32 instance;
  RenderReason reason;
  u8 pass = 1;  // 1-based layout/render pass within the frame
  i32 hook = -1, prop = -1, first_diff_byte = -1;
  AnyFn function = nullptr;
  Site site = {nullptr, 0, 0};  // dynamic function's call site
};
struct RenderLogOptions { bool highlight_updates = false; };
#endif

struct MemoryStats {
  u32 elements = 0;
  u32 components = 0;
  u32 hooks = 0;
  u32 regions = 0;           // live render regions
  u32 interned = 0;          // distinct class strings
  u32 element_size = 0;      // the pool block of an element with the tree's bookkeeping
  u32 component_size = 0;    // sizeof a component instance
  u64 element_bytes = 0;     // elements with their text, attribute and handler storage
  u64 component_bytes = 0;   // instances with their props copies, hook slots and hook values
  u64 region_bytes = 0;      // render regions: each component's latest render (and pinned ones)
  u64 other_bytes = 0;       // fragments, providers, portals, interned class strings
  u64 pool_bytes = 0;        // pool blocks in use (all of the above)
  u64 pool_reserved = 0;     // obtained from the heap, free blocks included
  u64 cold_bytes = 0;        // elements' cold blocks (dom.h ElementCold): on the heap, outside the pool
};

namespace detail {
struct UiState;
ElementNode* new_element(Ui& ui, Tag tag, Classes classes);
Node* new_fragment(Ui& ui, Node* const* children, u32 count);
#if IW_DEBUG
constexpr u8 kExplicitListFlag = 1 << 7;
#endif
IW_INLINE Node* new_list_fragment(Ui& ui, Node* const* children, u32 count) {
  Node* n = new_fragment(ui, children, count);
#if IW_DEBUG
  n->flags |= kExplicitListFlag;
#endif
  return n;
}
// Children arrays keep holes (null) where a child argument was null or an empty string, so
// unkeyed siblings keep their positions when a conditional child comes and goes.
void add_child(Ui& ui, Node** out, u32& k, Node* n);
inline void add_child(Ui&, Node** out, u32& k, decltype(nullptr)) { out[k++] = nullptr; }
void add_child(Ui& ui, Node** out, u32& k, Str s);
template<usize N> void add_child(Ui& ui, Node** out, u32& k, const char (&s)[N]) { add_child(ui, out, k, Str(s, N - 1)); }
void add_child(Ui& ui, Node** out, u32& k, const String& s);
void add_child(Ui& ui, Node** out, u32& k, Slice<Node* const> list);
inline void add_child(Ui& ui, Node** out, u32& k, Slice<Node*> list) { add_child(ui, out, k, Slice<Node* const>(list)); }
// Nodes are never modified once built: const ones (children, slot props) are placed as they are.
inline void add_child(Ui& ui, Node** out, u32& k, const Node* n) { add_child(ui, out, k, (Node*)n); }
inline void add_child(Ui& ui, Node** out, u32& k, Slice<const Node* const> list) {
  add_child(ui, out, k, Slice<Node* const>((Node* const*)list.data, list.len));
}
}  // namespace detail

template<auto F> struct LibraryComponent;
template<auto F> struct LibraryNode;
namespace detail {
template<typename T> inline constexpr bool is_library_component = false;
template<auto F> inline constexpr bool is_library_component<LibraryComponent<F>> = true;
template<typename T> inline constexpr bool is_library_node = false;
template<auto F> inline constexpr bool is_library_node<LibraryNode<F>> = true;
// A function or lambda whose body returns a library call, auto X() { return Tabs({}); },
// returns LibraryNode: component() and mount refuse it with IW_RETURNS_LIBRARY_CALL. A library
// component itself keeps its own message.
template<typename F> inline constexpr bool returns_library_call =
    !is_library_component<Plain<F>> && requires(F& f) { requires is_library_node<decltype(f())>; };
// The props of such a function in the template forms, component<X>({...}) and mount<X>(), come from X's
// type, as with component_props: a braced {...} never deduces a parameter.
template<auto L, typename P> P library_call_props(LibraryNode<L> (*)(const P&));
template<auto L> NoProps library_call_props(LibraryNode<L> (*)());
template<auto F> using LibraryCallProps = decltype(library_call_props(F));
}  // namespace detail
#define IW_RETURNS_LIBRARY_CALL \
  "a component that returns a library call returns Node*: auto X(const P& p) -> Node* { ... }"

struct Ui {
  UiOptions options;

  Ui();
  ~Ui();
  Ui(const Ui&) = delete;
  Ui& operator=(const Ui&) = delete;

  // Creates doc->root and mounts the root component under it. Renders at the next render(). The
  // props are copied as they are (own() is not called): what they point to (a String, a slice, a
  // router) must outlive the root.
  template<typename P> void mount(Document* doc, Node* (*root)(const P&), const P& props
#if IW_DEBUG
                                  , Site site = Site()
#endif
  ) {
    static_assert(IW_TRIVIAL_DTOR(P), "props must be trivially destructible (they are copied into render regions)");
    mount_impl(doc, (AnyFn)root, &detail::kPropsType<P>, &props
#if IW_DEBUG
               , site
#endif
    );
  }
  void mount(Document* doc, Node* (*root)()
#if IW_DEBUG
             , Site site = Site()
#endif
  );
  template<auto F> void mount(Document* doc, const detail::ComponentProps<F>& props = {}) {
    static_assert(IW_TRIVIAL_DTOR(detail::ComponentProps<F>), "props must be trivially destructible");
    mount_impl(doc, (AnyFn)F, detail::named_type<F>(), &props);
  }
  template<typename F, typename... A> requires detail::returns_library_call<F>
  void mount(Document*, F&&, A&&...) = delete(IW_RETURNS_LIBRARY_CALL);
  template<auto L, typename P, typename... A>
  void mount(Document*, LibraryNode<L> (*)(const P&), const P&, A&&...) = delete(IW_RETURNS_LIBRARY_CALL);
  template<auto F> void mount(Document*, const detail::LibraryCallProps<F>& = {}) = delete(IW_RETURNS_LIBRARY_CALL);
  // Unmounts everything (effect cleanups run) and destroys doc->root.
  void unmount();
  Document* document() const;
  // The element portals render into (created on first use: the last child of doc->root). It is the
  // top layer: a fixed stacking context with the largest z-index and no height ("fixed inset-x-0
  // top-0 h-0 z-[2147483647]"), so portal content paints above everything the page paints (z-index
  // included), later portals above earlier ones, and the root covers nothing itself.
  Element* overlay_root();

  // Renders dirty components top-down, reconciles their output, updates elements and dirty bits
  // and queues effects. Cheap when nothing is dirty.
  void render();
  // Runs queued layout effects (after layout, before paint), then effects (after paint).
  void flush_layout_effects();
  void flush_effects();
  // Fires due timers (call at the start of a frame).
  void run_timers();
  // Due time of the earliest timer (time_ns clock); false when none.
  bool next_timer(u64* due) const;
  bool needs_render() const;
  bool has_effects() const;
  u64 now() const;
  const RenderStats& stats() const;
#if IW_DEBUG
  // ui.set_render_logging(true, {.highlight_updates = true}); ui.mount<Page>(&doc);
  // All attempts in the last completed frame, including layout-effect passes and retries,
  // excluding memo hits and verification. A standalone render() publishes just that call.
  // The next publication, disable or unmount invalidates the view. Use format_render_log() to keep text.
  void set_render_logging(bool enabled, RenderLogOptions options = {});
  Slice<const RenderEntry> render_log() const;
  String format_render_log() const;
#endif
  MemoryStats memory() const;
  // Re-renders every component without side effects and compares the output with the current
  // tree. Returns false and appends what differs to report (when given) for impure components.
  // Props compared by view (detail::same_view) compare text here: Link({.to =
  // fmt("/docs/%d", id)}) made again is not reported.
  bool verify(String* report = nullptr);
  // Moves keyboard focus (options.focus).
  void focus(Element* el);
  // Replaces the text of an element this Ui created: what the user typed into an Input or
  // TextArea (the text input module, the testing toolkit). Marks `dirty` (by default layout and
  // paint; the text input module passes what the change needs: it damages the changed lines itself).
  // A later render overwrites it only when the node's value() differs.
  void set_element_text(Element* el, Str text, u16 dirty = DirtyLayout | DirtyPaint);

  // ---- Timers (any time). Callbacks run from run_timers().
  TimerId set_timeout(Fn<void()> fn, f64 ms);
  TimerId set_interval(Fn<void()> fn, f64 ms);
  void clear_timer(TimerId id);

 private:
  friend struct Runtime;
#if IW_DEBUG
  void begin_render_frame();
  void render_pass(u8 frame_pass);
  void publish_render_frame();
#endif
  u32 live_elements() const;
  friend Theme* use_theme(Site);
  Theme* theme_ = nullptr;

 public:
  // ---- Internal.
  detail::UiState* s_ = nullptr;
  u8* bump_ = nullptr;  // render region bump allocation
  u8* bump_end_ = nullptr;

  void* alloc_bytes(usize size, usize align) {
    u8* p = (u8*)align_up((usize)bump_, align);
    if (IW_LIKELY(bump_ && p + size <= bump_end_)) {
      bump_ = p + size;
      return p;
    }
    return alloc_slow(size, align);
  }
  void* alloc_slow(usize size, usize align);
#if IW_DEBUG
  Node* trace_node_site(Node*, Site);
#endif
  void mount_impl(Document* doc, AnyFn fn, const detail::PropsType* type, const void* props
#if IW_DEBUG
                  , Site site = {nullptr, 0, 0}
#endif
  );
  Node* component_node(AnyFn fn, const detail::PropsType* type, const void* props, Slice<Node* const> children);
  Node* provider_node(const void* ctx, const detail::ValueType* type, const void* value, Slice<Node* const> children);
  Node* portal_node(Slice<Node* const> children);
  template<typename... C> Slice<Node* const> child_array(C&&... children) {
    if constexpr (sizeof...(C) == 0) {
      return {};
    } else {
      Node** kids = (Node**)alloc_bytes(sizeof(Node*) * sizeof...(C), alignof(Node*));
      u32 k = 0;
      (detail::add_child(*this, kids, k, forward<C>(children)), ...);
      return {kids, k};
    }
  }
  template<typename P, typename... C> Node* component_with_props(AnyFn fn, const detail::PropsType* type,
                                                                  const P& props, C&&... children) {
    static_assert(IW_TRIVIAL_DTOR(P), "props must be trivially destructible (they are copied into render regions)");
    P* copy = (P*)alloc_bytes(sizeof(P), alignof(P));
    clear_padding(IW_NEW(copy) P(props));
    if constexpr (requires(P& p) { p.own(); }) copy->own();
#if IW_DEBUG
    detail::check_borrowed_props(*this, type, copy);
#endif
    return component_node(fn, type, copy, child_array(forward<C>(children)...));
  }
  template<typename... D> void effect_impl(const EffectFn& fn, bool layout, const DepList<D...>& d) {
    using Store = detail::DepStore<D...>;
    detail::HookSlot* h = detail::hook_get(*this, fn.site, layout ? detail::HookKind::LayoutEffect : detail::HookKind::Effect,
                                           detail::type_tag<detail::EffectData>());
    detail::EffectData* e = (detail::EffectData*)h->value;
    if (!e) {
      e = detail::hook_construct<detail::EffectData>(*this, h);
      e->layout = layout;
    } else if (e->deps_type == detail::type_tag<Store>() && ((Store*)e->deps)->same(d)) {
      return;  // dependencies unchanged
    }
    if (detail::verifying(*this)) {
      detail::verify_mismatch(*this, fn.site, "effect dependencies changed without a state or props change");
      return;
    }
    if (e->deps_type != detail::type_tag<Store>()) {
      Store* s = (Store*)detail::deps_alloc(*this, e, sizeof(Store), alignof(Store),
                                            IW_TRIVIAL_DTOR(Store) ? nullptr : &detail::destroy<Store>, detail::type_tag<Store>());
      IW_NEW(s) Store();
    }
    ((Store*)e->deps)->assign(d);
    detail::effect_changed(*this, h, e, fn);
  }
  template<typename F, typename... D> auto memo_impl(F& f, const DepList<D...>& d, const Site& site)
      -> const detail::Plain<decltype(f())>& {
    using R = detail::Plain<decltype(f())>;
    static_assert(!detail::is_node_ptr<R>,
                  "use_memo cannot cache nodes (nodes live for one render): use once for static subtrees");
    using M = detail::MemoData<R, detail::DepStore<D...>>;
    detail::HookSlot* h = detail::hook_get(*this, site, detail::HookKind::Memo, detail::type_tag<M>());
    M* m = (M*)h->value;
    if (!m) {
      m = detail::hook_construct<M>(*this, h, M{nullptr, f(), {}});
      m->deps.assign(d);
      if (!detail::verifying(*this)) detail::pin_render(*this, &m->region);
    } else if (!m->deps.same(d)) {
      if (detail::verifying(*this)) {
        detail::verify_mismatch(*this, site, "memo dependencies changed without a state or props change");
        return m->value;
      }
      m->value = f();
      m->deps.assign(d);
      detail::pin_render(*this, &m->region);
    } else {
      detail::pin_region(*this, m->region);  // this render reads what that render made
    }
    return m->value;
  }
  template<typename... D> void timer_impl(const Callback& cb, f64 ms, bool interval, const DepList<D...>& d) {
    using T = detail::TimerData<detail::DepStore<f64, D...>>;
    detail::HookSlot* h = detail::hook_get(*this, cb.site, detail::HookKind::Timer, detail::type_tag<T>());
    T* t = (T*)h->value;
    bool changed = !t;
    if (!t) t = detail::hook_construct<T>(*this, h);
    DepList<f64, D...> all{ms, d};
    if (!changed) changed = t->t.restart || !t->deps.same(all);
    if (changed && !detail::verifying(*this)) t->deps.assign(all);
    detail::timer_hook(*this, &t->t, h->handle, cb, ms, interval, changed);
  }
};

namespace detail {
template<typename T> T* alloc_in(Ui& ui, usize n) {
  static_assert(IW_TRIVIAL_DTOR(T), "render regions never run destructors");
  return (T*)ui.alloc_bytes(sizeof(T) * n, alignof(T));
}
template<typename... C> Node* build_element(Ui& ui, Tag tag, Classes classes, C&&... children) {
  ElementNode* n = new_element(ui, tag, classes);
  if constexpr (sizeof...(C) > 0) {
    Node** kids = alloc_in<Node*>(ui, sizeof...(C));
    u32 k = 0;
    (add_child(ui, kids, k, forward<C>(children)), ...);
    n->children = kids;
    n->child_count = k;
  }
  return n;
}
Node* text_owned_runs(Ui& ui, Classes classes, Str value, Slice<const text::ColorRun> runs);
#if IW_DEBUG
struct CallSite : Site {
  explicit constexpr CallSite(const char* f = __builtin_FILE(), u32 l = __builtin_LINE()) : Site(f, l, 0) {}
};
// Capture the child-bearing call's location without losing props deduction for braced arguments.
struct FirstChild {
  Site site;
  Node* node;
  FirstChild(const FirstChild&) = default;
  template<typename T>
    requires (!is_same<detail::Plain<T>, FirstChild>)
  FirstChild(const T& child, Site s = Site()) : site(s) {
    u32 count = 0;
    add_child(active_ui("component"), &node, count, child);
  }
};
#endif
}  // namespace detail

// Component function types, for tables of components.
template<typename P> using ComponentFn = Node* (*)(const P&);

// What a library call returns: the node of the component it mounts. It takes ->key() and converts
// to Node* (a child, a return value), but it is not the component's element, so element modifiers
// on it do not compile: put them on an element of yours, or call the body, detail::X(...), in
// place to get its element (its hooks then run in your component).
template<auto F> struct LibraryNode {
  Node* node;
  const LibraryNode* operator->() const { return this; }
  LibraryNode key(u64 k) const { node->key(k); return *this; }
  LibraryNode key(Str k) const { node->key(k); return *this; }
  operator Node*() const { return node; }
};

// A library component (ui/components): Tabs({.default_value = "general"}, TabsList({}, ...)) renders
// detail::Tabs as its own component, like component(detail::Tabs, ...): its hooks keep their state,
// the result takes ->key(), and the debug trace names detail::Tabs and the caller's line.
template<auto F> struct LibraryComponent {
  using Props = detail::ComponentProps<F>;
#if IW_DEBUG
  LibraryNode<F> operator()(const Props& props, detail::CallSite site = detail::CallSite()) const {
    Ui& ui = detail::active_ui("component");
    return {ui.trace_node_site(ui.component_with_props((AnyFn)F, &detail::kLibraryType<F>, props), site)};
  }
  template<typename... C> LibraryNode<F> operator()(const Props& props, detail::FirstChild first, C&&... rest) const {
    Ui& ui = detail::active_ui("component");
    return {ui.trace_node_site(
        ui.component_with_props((AnyFn)F, &detail::kLibraryType<F>, props, first.node, forward<C>(rest)...), first.site)};
  }
#else
  template<typename... C> LibraryNode<F> operator()(const Props& props, C&&... children) const {
    Ui& ui = detail::active_ui("component");
    return {ui.component_with_props((AnyFn)F, &detail::kPropsType<Props>, props, forward<C>(children)...)};
  }
#endif
};

// ---- Free-function builders, hooks, and render accessors (inside a component's render).
// Every entry point targets the active Ui in detail::g_build and panics if called outside render.

inline Ui& current_ui() { return detail::active_ui("current_ui"); }
inline Document* document() { return detail::active_ui("document").document(); }

template<typename... C> inline Node* div(Classes classes, C&&... children) {
  return detail::build_element(detail::active_ui("div"), Tag::Div, classes, forward<C>(children)...);
}
// String children become text elements, null children and empty strings are holes (they keep
// the positions of unkeyed siblings), Slice<Node*> children and map results become fragments
// (their keys are scoped to the list).
template<typename... C> inline Node* el(Tag tag, Classes classes, C&&... children) {
  return detail::build_element(detail::active_ui("el"), tag, classes, forward<C>(children)...);
}
inline Node* el(Tag tag) { return detail::new_element(detail::active_ui("el"), tag, Str()); }
// A text element (Tag::Text) with typography classes.
Node* txt(Classes classes, Str text);
// Snapshots runs, including stack or reusable scratch: txt("", "42", {&number, 1}).
Node* txt(Classes classes, Str text, Slice<const text::ColorRun> runs);
// Fill directly in the current render region; no borrowed pointer or intermediate copy.
// txt_region_runs("", "42", 1, [&](auto runs) { runs[0] = number; });
template<typename Fill> inline Node* txt_region_runs(Classes classes, Str value, u32 count, Fill&& fill) {
  Ui& ui = detail::active_ui("txt_region_runs");
  if (!count) return txt(classes, value);
  auto* owned = detail::alloc_in<text::ColorRun>(ui, count);
  fill(Slice<text::ColorRun>{owned, count});
  return detail::text_owned_runs(ui, classes, value, {owned, count});
}
Node* icon(Classes classes, u32 icon_id);
template<typename... C> inline Node* fragment(C&&... children) {
  Ui& ui = detail::active_ui("fragment");
  Node** kids = detail::alloc_in<Node*>(ui, sizeof...(C) ? sizeof...(C) : 1);
  u32 k = 0;
  (detail::add_child(ui, kids, k, forward<C>(children)), ...);
  return detail::new_fragment(ui, kids, k);
}

// A component instance. props are copied; children are reachable from the component through
// children(). A props type with `void own()` copies what it views (a caller's String)
// into this render's region there, while the caller's values are alive. In debug, a copy that
// still views a caller's String in a Controlled<Str> is reported (detail::check_borrowed_props).
template<auto F, typename... C> requires (!is_same<decltype(F), Node* (*)()>)
inline Node* component(const detail::ComponentProps<F>& props, C&&... children) {
  return detail::active_ui("component").component_with_props((AnyFn)F, detail::named_type<F>(), props,
                                                             forward<C>(children)...);
}
template<auto F, typename... C> requires is_same<decltype(F), Node* (*)()>
inline Node* component(C&&... children) {
  Ui& ui = detail::active_ui("component");
  return ui.component_node((AnyFn)F, detail::named_type<F>(), nullptr, ui.child_array(forward<C>(children)...));
}
// Library components are called directly: Tabs({.default_value = "general"}, TabsList({}, ...)).
template<auto F, typename... C>
Node* component(const LibraryComponent<F>&, const detail::ComponentProps<F>& = {}, C&&...) =
    delete("call library components directly: X({...}, children...)");
template<auto L, typename... C> requires detail::is_library_component<decltype(L)>
Node* component(const typename decltype(L)::Props& = {}, C&&...) =
    delete("call library components directly: X({...}, children...)");
// A component whose body returns a library call returns LibraryNode (a `+` lambda too): declare
// it -> Node*.
template<typename F, typename... C> requires detail::returns_library_call<F>
Node* component(F&&, C&&...) = delete(IW_RETURNS_LIBRARY_CALL);
template<auto L, typename P, typename... C>
Node* component(LibraryNode<L> (*)(const P&), const P&, C&&...) = delete(IW_RETURNS_LIBRARY_CALL);
template<auto F, typename... C> requires (!is_same<detail::LibraryCallProps<F>, detail::NoProps>)
Node* component(const detail::LibraryCallProps<F>&, C&&...) = delete(IW_RETURNS_LIBRARY_CALL);
template<auto F, typename... C> requires is_same<detail::LibraryCallProps<F>, detail::NoProps>
Node* component(C&&...) = delete(IW_RETURNS_LIBRARY_CALL);
#if IW_DEBUG
template<typename P>
inline Node* component(Node* (*fn)(const P&), const P& props, detail::CallSite site = detail::CallSite()) {
  Ui& ui = detail::active_ui("component");
  return ui.trace_node_site(ui.component_with_props((AnyFn)fn, &detail::kPropsType<P>, props), site);
}
inline Node* component(Node* (*fn)(), detail::CallSite site = detail::CallSite()) {
  Ui& ui = detail::active_ui("component");
  return ui.trace_node_site(ui.component_node((AnyFn)fn, &detail::kNoPropsType, nullptr, {}), site);
}
template<typename P, typename... C>
inline Node* component(Node* (*fn)(const P&), const P& props, detail::FirstChild first, C&&... rest) {
  Ui& ui = detail::active_ui("component");
  return ui.trace_node_site(
      ui.component_with_props((AnyFn)fn, &detail::kPropsType<P>, props, first.node, forward<C>(rest)...), first.site);
}
template<typename... C>
inline Node* component(Node* (*fn)(), detail::FirstChild first, C&&... rest) {
  Ui& ui = detail::active_ui("component");
  return ui.trace_node_site(
      ui.component_node((AnyFn)fn, &detail::kNoPropsType, nullptr, ui.child_array(first.node, forward<C>(rest)...)),
      first.site);
}
#else
template<typename P, typename... C>
inline Node* component(Node* (*fn)(const P&), const P& props, C&&... children) {
  return detail::active_ui("component").component_with_props((AnyFn)fn, &detail::kPropsType<P>, props,
                                                             forward<C>(children)...);
}
template<typename... C> inline Node* component(Node* (*fn)(), C&&... children) {
  Ui& ui = detail::active_ui("component");
  return ui.component_node((AnyFn)fn, &detail::kNoPropsType, nullptr, ui.child_array(forward<C>(children)...));
}
#endif

// Provides value to use_context(ctx) below. Consumers re-render when it changes (operator==
// or bytes, see Memo), even below memoized components.
template<typename T, typename... C> inline Node* provide(const Context<T>& ctx, const T& value, C&&... children) {
  static_assert(IW_TRIVIAL_DTOR(T) && IW_TRIVIAL_COPY(T), "context values must be trivially copyable");
  Ui& ui = detail::active_ui("provide");
  T* copy = detail::alloc_in<T>(ui, 1);
  IW_NEW(copy) T(value);
  return ui.provider_node(&ctx, &detail::kValueType<T>, copy, ui.child_array(forward<C>(children)...));
}
// Renders children into a container appended to overlay_root() (dialogs, popovers): their
// elements sit above the rest of the document (the top layer), in order of creation. Context flows
// through; events bubble through the element tree (container, overlay root, document root).
// ui/overlay.h builds dismissable, modal and anchored layers on it.
template<typename... C> inline Node* portal(C&&... children) {
  Ui& ui = detail::active_ui("portal");
  return ui.portal_node(ui.child_array(forward<C>(children)...));
}
// One node per item: f(item) or f(item, index) returns a node (null: a hole). Key the nodes.
template<typename T, typename F> inline Node* map(Slice<T> items, F&& f) {
  Ui& ui = detail::active_ui("map");
  Node** out = detail::alloc_in<Node*>(ui, items.len ? items.len : 1);
  u32 k = 0;
  for (usize i = 0; i < items.len; i++) {
    if constexpr (requires(F& g, T& x) { g(x, 0u); }) out[k++] = f(items.data[i], (u32)i);
    else out[k++] = f(items.data[i]);
  }
  return detail::new_list_fragment(ui, out, k);
}
template<typename T, typename F> inline Node* map(const Array<T>& items, F&& f) {
  return map(Slice<const T>(items.data, items.len), forward<F>(f));
}
// Diagnose a count at the call site so requires-expressions still reject it.
template<typename N, typename F>
  requires(__is_integral(N))
Node* map(N, F&&) __attribute__((diagnose_if(true, "map expects a collection; use repeat(n, fn) for a count", "error")));
// One node per index: repeat(count, [&](u32 i) { return row(i); }).
template<typename F> inline Node* repeat(u32 n, F&& f) {
  Ui& ui = detail::active_ui("repeat");
  Node** out = detail::alloc_in<Node*>(ui, n ? n : 1);
  for (u32 i = 0; i < n; i++) out[i] = f(i);
  return detail::new_list_fragment(ui, out, n);
}
// Static subtree: fn() runs once when mounted and is skipped on later renders of the parent.
// No dependencies: fn must be a captureless lambda or function pointer.
Node* once(Node* (*fn)()
#if IW_DEBUG
           , detail::OnceSite site = detail::OnceSite()
#endif
);
template<typename F>
  requires(!requires(F&& f) { static_cast<Node* (*)()>(f); })
Node* once(F&&)
    __attribute__((diagnose_if(true, "once takes a captureless lambda [] { ... } or function pointer (no captures or dependencies)", "error")));

// printf into the render region (valid until the component renders again, like props).
Str fmt(const char* format, ...) IW_PRINTF(1, 2);
// Copy of s in the render region.
Str str(Str s);
// Uninitialized storage in the render region (valid as long as the region, see the top).
template<typename T> inline T* alloc(usize n) { return detail::alloc_in<T>(detail::active_ui("alloc"), n); }
// Children passed to the rendering component (component(fn, props, children...)), with holes (null)
// where an argument was null. Place them as one child: div("...", children()), or clone one to
// change it.
Slice<const Node* const> children();
// A copy of n in the current render, to modify (asChild): its attributes and handlers are
// copied (modifiers append to the copy only), its children and props are shared (immutable).
Node* clone(const Node* n);

// ---- Hooks: inside a component's render.

template<typename T> inline StateHandle<T> use_state(T init, Site site = Site()) {
  static_assert(!detail::is_node_ptr<T>,
                "nodes live for one render: keep data in state and build nodes each render");
  Ui& ui = detail::active_ui("use_state");
  detail::HookSlot* h = detail::hook_get(ui, site, detail::HookKind::State, detail::type_tag<T>());
  if (!h->value) detail::hook_construct<T>(ui, h, move(init));
  return StateHandle<T>{h->handle, detail::g_handles[h->handle].gen};
}
// init() runs on mount only (expensive or allocating initial values).
template<typename F>
inline auto use_state_with(F&& init, Site site = Site()) -> StateHandle<detail::Plain<decltype(init())>> {
  using T = detail::Plain<decltype(init())>;
  static_assert(!detail::is_node_ptr<T>,
                "nodes live for one render: keep data in state and build nodes each render");
  Ui& ui = detail::active_ui("use_state_with");
  detail::HookSlot* h = detail::hook_get(ui, site, detail::HookKind::State, detail::type_tag<T>());
  if (!h->value) detail::hook_construct<T>(ui, h, init());
  return StateHandle<T>{h->handle, detail::g_handles[h->handle].gen};
}
template<typename S, typename A>
inline Reducer<S, A> use_reducer(S (*reduce)(const S&, const A&), S init, Site site = Site()) {
  (void)detail::active_ui("use_reducer");
  return Reducer<S, A>{use_state(move(init), site), reduce};
}
template<typename T>
  requires (!is_same<detail::Plain<T>, Site>)
inline Ref<T> use_ref(T init, Site site = Site()) {
  static_assert(!detail::is_node_ptr<T>,
                "nodes live for one render: keep data in refs and build nodes each render");
  Ui& ui = detail::active_ui("use_ref");
  detail::HookSlot* h = detail::hook_get(ui, site, detail::HookKind::Ref, detail::type_tag<T>());
  if (!h->value) detail::hook_construct<T>(ui, h, move(init));
  return Ref<T>{h->handle, detail::g_handles[h->handle].gen};
}
// Bind to a node with ->ref(handle). Translation is absolute in logical px, not a layout change.
// A changed offset requests a frame from the Ui where the bound node committed.
inline detail::PaintRef use_ref(Site site = Site()) {
  return detail::PaintRef{use_ref(detail::PaintBinding{}, site)};
}
// Runs effect after the render pass commits (flush_effects), and again whenever a dependency
// changed; the cleanup it returns runs before the next run and on unmount. No dependencies: on
// mount only.
template<typename... D> inline void use_effect(EffectFn effect, const D&... d) {
  detail::active_ui("use_effect").effect_impl(effect, false, deps(d...));
}
// Like use_effect, run after layout and before paint (flush_layout_effects): measure elements.
template<typename... D> inline void use_layout_effect(EffectFn effect, const D&... d) {
  detail::active_ui("use_layout_effect").effect_impl(effect, true, deps(d...));
}
// f() computed on mount and when the dependency changed (several: deps(a, b)); no dependency:
// computed once. The value lives in the hook (non-trivial types are fine).
template<typename F> inline auto use_memo(F&& f, Site site = Site()) -> const detail::Plain<decltype(f())>& {
  return detail::active_ui("use_memo").memo_impl(f, deps(), site);
}
template<typename F, typename D>
  requires (!is_same<detail::Plain<D>, Site>)
inline auto use_memo(F&& f, const D& dep, Site site = Site()) -> const detail::Plain<decltype(f())>& {
  Ui& ui = detail::active_ui("use_memo");
  if constexpr (detail::IsDepList<D>::value) return ui.memo_impl(f, dep, site);
  else return ui.memo_impl(f, deps(dep), site);
}
template<typename T> inline const T& use_context(const Context<T>& ctx, Site site = Site()) {
  const void* v = detail::context_hook(detail::active_ui("use_context"), site, &ctx);
  return v ? *(const T*)v : ctx.fallback;
}
// A unique id that stays the same across renders ("iw-12"), for id / aria attributes.
Str use_id(Site site = Site());
// Calls cb (the latest one) once, ms after mount or after ms or a dependency changed. ms < 0:
// no timer. Cancelled on unmount.
template<typename... D> inline void use_timeout(Callback cb, f64 ms, const D&... d) {
  detail::active_ui("use_timeout").timer_impl(cb, ms, false, deps(d...));
}
// Calls cb (the latest one) every ms; ms <= 0 pauses. Restarts when ms changes.
inline void use_interval(Callback cb, f64 ms) { detail::active_ui("use_interval").timer_impl(cb, ms, true, deps()); }

// The value ctx has where el was rendered: what the nearest provider above the element's node in
// the component tree provides (through portals, like React context), else null (no provider, or an
// element no component rendered). For code outside renders that needs to know which provided scope
// an element belongs to (ui/overlay.h: the dismissable layer an event's target is in), whatever the
// order effects run in. O(depth of the component tree).
template<typename T> const T* context_at(const Element* el, const Context<T>& ctx) {
  return (const T*)detail::context_at(el, &ctx);
}

}  // namespace iw::ui
