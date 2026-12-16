// Declarative component tree (ui/tree.h): render regions, hooks, reconciliation, commit, effects,
// timers and the purity check.
#include "ui/tree.h"
#if IW_DEBUG
#include "ui/paint.h"
#endif
#include "ui/a11y.h"
#include "ui/gesture_internal.h"
#include "ui/diagnostics_internal.h"
#include "ui/file_input_internal.h"
#include "ui/text_input.h"
#include "ui/input_dispatch_internal.h"
#include "ui/region_data.h"
#include "base/size_pool_internal.h"
#include "ui/table_span_internal.h"
#include "ui/row_pool_internal.h"

#include <stdio.h>

namespace iw::ui {

namespace detail {

#if IW_DEBUG
// Only the first constructor sets its own TLS bit. Unlike a numeric OS thread id it cannot
// accidentally match a new thread after the original one exits.
static void bind_ui_thread() {
  if (!__atomic_exchange_n(&ui_thread_bound, true, __ATOMIC_RELAXED)) owns_ui_thread = true;
  IW_TREE_UI_THREAD(Ui::Ui);
}
#endif

Array<HandleEntry> g_handles;
static u32 g_handle_free = 0;
Ui* g_build = nullptr;  // the Ui whose component is rendering: builders, hooks, and node modifiers target it

[[noreturn]] void panic_outside_render(const char* fn) {
  IW_PANIC("ui: %s() called outside a component render (call builders and hooks only inside a component render function)",
           fn);
}

static u32 handle_new(void* value, Component* owner, bool paint_binding) {
  if (g_handles.len == 0) g_handles.push(HandleEntry{nullptr, nullptr, 1, {0}});  // index 0 is never valid
  u32 i = g_handle_free;
  if (i) {
    g_handle_free = g_handles[i].next_free;
  } else {
    i = g_handles.len;
    g_handles.push(HandleEntry{nullptr, nullptr, 1, {0}});
  }
  HandleEntry& e = g_handles[i];
  e.value = value;
  e.owner = owner;
  e.paint_binding = paint_binding;
  return i;
}

static void handle_free(u32 i) {
  if (!i) return;
  HandleEntry& e = g_handles[i];
  e.value = nullptr;
  e.owner = nullptr;
  e.gen = e.gen + 1 ? e.gen + 1 : 1;
  e.next_free = g_handle_free;
  g_handle_free = i;
}

u32 g_dead_handle_uses = 0;

void dead_handle(const char* what) {
  // Logged once per process in debug builds: unmounting while callbacks are in flight is normal.
  if (g_dead_handle_uses++ == 0 && IW_DEBUG) log_info("ui: %s (ignored; later ones are not logged)", what);
  (void)what;
}

using Pool = pool_internal::SizePool<120>;

template<typename T> T* pool_new(Pool& pool) { return IW_NEW(pool.alloc(sizeof(T))) T(); }
template<typename T> void pool_delete(Pool& pool, T* p) {
  p->~T();
  pool.release(p, sizeof(T));
}

// ------------------------------------------------------------------------------------------
// Types

// Interned class string: refcounted by the elements using it.
struct Interned {
  u32 refs;
  u32 len;
  char* text() { return (char*)(this + 1); }
};

// A component render's allocations: its nodes and everything else it allocated (props copies,
// fmt strings, callback copies). Released when its owner rendered again (at the end of that pass)
// and nothing refers to it anymore: instances hold their props source, a region holds the source
// of the props its render read and pins the regions whose memo or context values it read,
// effects hold the regions their body and cleanup came from. One rule for every reader, so
// nodes handed on in any form (children, slot props, memo, context) stay valid while used.
struct RegionBlock {
  RegionBlock* next;
  usize size;
};
// A region held by another: a render that read a memo or context value pins the region it came from.
struct Pin {
  Region* region;
  Pin* next;
};
#if IW_DEBUG
struct ListCreator {
  AnyFn fn = nullptr;
  const PropsType* type = nullptr;
  u32 id = 0;
};
#endif
struct Region {
#if IW_DEBUG
  ListCreator creator;
#endif
  RegionBlock* head = nullptr;
  Region* source = nullptr;
  Pin* pins = nullptr;  // allocated in this region
  u32 refs = 0;
  u32 owner = 0;  // component id
  u32 gen = 0;    // the owner's render count
  u32 used = 0;   // bytes allocated
  u32 serial = 0; // unique (debug checks)
  usize bytes = 0;  // block bytes held
};

enum class FiberKind : u8 { Host, Component, Fragment, Provider, Portal, Once };

// Persistent node of the instance tree. Host fibers own an element; the others are transparent:
// their host descendants are children of the nearest host ancestor (or of a portal's container).
struct Fiber {
  Fiber* parent = nullptr;
  Fiber* child = nullptr;
  Fiber* sibling = nullptr;
  u64 key = 0;
  u32 index = 0;  // position among the siblings at the last reconciliation
  u32 depth = 0;
  FiberKind kind = FiberKind::Host;
  bool keyed = false;
#if IW_DEBUG
  bool reconciled_children = false;
  bool explicit_list = false;
  bool hinted_once = false;
  u8 unchanged_diffs = 0;
  u32 diff_elements = 0;
#endif
};

enum HostFlags : u16 {
  HostSync = 1 << 0,  // the fiber children changed order or were added: reorder the DOM children
  HostDead = 1 << 1,
  HostLis = 1 << 2,   // scratch: stays in place during a sync
  HostControlled = 1 << 3,  // the node sets its value (a controlled input)
  HostPooledCold = 1 << 4,  // attrs or handlers were the first user of the optional block
  HostRetiring = 1 << 5,    // no new motion may retain this host once destruction notifications start
  HostRows = 1 << 6,        // a virtual list's column, or its pinned header's slot (transient_detail::register_rows)
  HostRecycle = 1 << 7,     // in a column: gives its storage to the row pool as it goes
};

// Elements created by the tree. Element first: Element* and HostElement* convert.
struct HostElement {
  Element el;
  Fiber f;
  Fiber* content = nullptr;  // whose fiber children are the DOM children (null: f; a portal for its container)
  Interned* cls = nullptr;
  char* text_buf = nullptr;
  // The attribute buffer (Attr[n] followed by the name and value bytes) and the handler buffer are
  // el's cold attrs and handlers (their data pointers kept at zero lengths, capacities beside them).
  u32 text_cap = 0;     // bytes
  u32 dom_pos = 0;      // scratch: position during a sync
  Ref<Element*> ref;
  u16 hflags = 0;

  void bind_ref(UiState* owner) {
    Element** target = ref.ptr();
    if (!target || (!owner && *target != &el)) return;
    if (g_handles[ref.index].paint_binding)
      reinterpret_cast<PaintBinding*>(target)->owner = owner;
    *target = owner ? &el : nullptr;
  }
};

static HostElement* host_of(Fiber* f) { return (HostElement*)((u8*)f - offsetof(HostElement, f)); }

struct ContextUse;
struct ProviderFiber {
  Fiber f;
  const void* context = nullptr;
  const ValueType* type = nullptr;
  void* value = nullptr;          // pool block
  Region* value_region = nullptr;  // what the value may point into (a reference)
  ContextUse* consumers = nullptr;
};
struct PortalFiber {
  Fiber f;
  HostElement* container = nullptr;
};
struct FragmentFiber {
  Fiber f;
};
struct OnceFiber {
  Fiber f;
  Node* (*fn)() = nullptr;
  Region* region = nullptr;
  Component* owner = nullptr;
#if IW_DEBUG
  OnceSite site = {};
#endif
};

// use_context hook value: subscribes the component to its provider.
struct ContextUse {
  Component* comp = nullptr;
  const void* context = nullptr;
  ProviderFiber* provider = nullptr;
  ContextUse* prev = nullptr;
  ContextUse* next = nullptr;
  void unlink() {
    if (!provider) return;
    (prev ? prev->next : provider->consumers) = next;
    if (next) next->prev = prev;
    provider = nullptr;
    prev = next = nullptr;
  }
  ~ContextUse() { unlink(); }
};

struct IdData {
  char text[20];
  u32 len;
};

struct EffectRef {
  u32 handle;
  u32 gen;
};

struct Timer {
  Fn<void()> fn;
  u64 due = 0;
  u64 period = 0;  // interval, 0 = timeout
  u32 gen = 1;
  u32 next_free = 0;
  bool active = false;
};
struct TimerEntry {
  u64 due;
  u32 index;
  u32 gen;
};

}  // namespace detail

enum ComponentFlags : u16 {
  CompKeyedCaptures = 1 << 8,
  CompDirty = 1 << 0,    // state or context changed: render
  CompQueued = 1 << 1,   // in the dirty queue
  CompDead = 1 << 2,     // unmounted, memory reused after the pass
  CompEffects = 1 << 3,  // effects to queue after the subtree reconciles
#if IW_DEBUG
  CompWarnedRenderRetry = 1 << 4,
  CompLastRenderRetried = 1 << 5,
  CompWarnedRenderRounds = 1 << 6,
  CompWarnedActLoop = 1 << 7,
  CompWarnedVarName = 1 << 9,
#endif
};

struct Component {
  detail::Fiber f;  // first: Fiber* and Component* convert
  Ui* ui = nullptr;
  AnyFn fn = nullptr;
  const detail::PropsType* type = nullptr;
  void* props = nullptr;  // pool block (type->size), the last props rendered or kept
  Node* const* children = nullptr;
  u32 child_count = 0;
  u32 id = 0;
  detail::Region* props_source = nullptr;  // where props and children point (ref)
  detail::Region* region = nullptr;        // the latest render (ref)
  detail::HostElement* host = nullptr;     // DOM parent of the output
  detail::HookSlot* hooks = nullptr;
  u32 hook_count = 0;
  u32 hook_cap = 0;
  u32 renders = 0;
  u32 last_bytes = 0;  // bytes the last render allocated (region sizing)
  u16 cflags = 0;
#if IW_DEBUG
  detail::Interned* first_hook_file = nullptr;
  u32 first_hook_line = 0;
  bool has_signature = false, warned_hook_order = false;
  u32 pending_list_changes = 0;
  detail::ListCreator list_creator;
  HashMap<Str, String> reported_classes;  // views backed by the owning values
  u32 dirty_hook = 0;
#endif
};

Document* gesture_detail::target_document(const Element* target) {
  for (auto* p = target; p; p = p->parent)
    if (p->owner) return p->owner->ui->document();
  return nullptr;
}

namespace detail {

static Component* comp_of(Fiber* f) { return (Component*)f; }

// Generations a kept (operator== equal) props value may lag behind its creator's renders before
// the instance re-renders anyway: bounds the regions such props pin.
constexpr u32 kMaxPinnedGenerations = 8;

#if IW_DEBUG
struct RenderCause {
  RenderReason reason = RenderReason::Forced;
  i32 hook = -1, prop = -1, byte = -1;
};
struct RenderTrace {
  Array<RenderEntry> writing, published;
  u8 pass = 1;
  HashMap<u32, RenderCause> pending;
  HashMap<u32, Site> sites;
  bool highlight = false;
  HashMap<Component*, bool> updated;
  struct Flash { Rect box; u64 until; };
  Array<Flash> flashes;
};
// Only nodes whose call gives a site need one under capture: dynamic ones (component(fn, ...)) and
// library calls. Their trailing payload shares the node's region lifetime, including clones and
// nodes returned by memo or context.
struct LocatedComponentNode : ComponentNode { Site site; };

// Own namespace: HashMap still finds this hash_of by argument lookup, but it does not hide
// iw::hash_of for the files after this one in unity builds.
namespace list_origin {
struct ListOrigin {
  AnyFn fn;
  u64 creator;
  bool operator==(const ListOrigin& rhs) const { return fn == rhs.fn && creator == rhs.creator; }
};
static u64 hash_of(const ListOrigin& key) { return hash_combine(iw::hash_of(key.fn), key.creator); }
}  // namespace list_origin
using list_origin::ListOrigin;
constexpr u64 kAllListCreators = 1ull << 32;

// A call site by its file's text (a header's pointer differs between translation units).
namespace fixed_value {
struct FixedSite {
  Str file;
  u64 at;  // line << 32 | column
  bool operator==(const FixedSite& rhs) const { return at == rhs.at && file == rhs.file; }
};
static u64 hash_of(const FixedSite& key) { return hash_combine(iw::hash_of(key.file), key.at); }
}  // namespace fixed_value
using fixed_value::FixedSite;

struct UnkeyedGroup {
  u32 before = 0, after = 0;
  ListCreator creator;
  bool slot_changed = false;
  Component* stateful = nullptr;
  u32 pending = 0;
};
struct ListChange {
  ListCreator creator;
  u32 next;
};
#endif

namespace capture {
struct Id {
  u64 site, key;
  u32 occurrence;
  bool operator==(const Id&) const = default;
};
inline u64 hash_of(Id id) { return hash_combine(hash_combine(id.site, id.key), id.occurrence); }
struct Entry {
  Id id{};
  HookSlot slot;
  u64 snapshot_scope = 0;
  u32 duplicates = 0;
  bool ambiguous = false;
};
struct Group {
  HashMap<Id, u32> index;
  Array<Entry> entries;
  u32 visited = 0;  // entries in [0, visited) were called by this render
};
}  // namespace capture

struct UiState {
  Ui* ui = nullptr;
  Document* doc = nullptr;
  Pool pool;
  HashMap<Str, Interned*> interned;
  HashMap<Component*, capture::Group> captures;
#if IW_DEBUG
  HashMap<Str, Interned*> hook_files;
  RenderTrace* trace = nullptr;
  Array<u32> previous_positions;
  u32 first_hook_delta = ~0u;
  HashMap<ListOrigin, UnkeyedGroup> list_groups;
  Array<ListOrigin> list_origins;
  Array<ListChange> list_changes;
  HashMap<AnyFn, bool> reported_list_creators;
  HashMap<const PropsType*, bool> reported_borrowed;  // props types missing own() (report_borrowed_controlled)
  HashMap<FixedSite, bool> reported_fixed;  // sites of values no change could reach (report_fixed_value)
#endif
  HostElement* root = nullptr;
  HostElement* overlay = nullptr;
  Component* root_comp = nullptr;

  // Rendering.
  Component* rendering = nullptr;
  Region* region = nullptr;
  RegionBlock* block = nullptr;
  u8* block_data = nullptr;
  u64 hook_scope = 0;     // the open HookScopes (custom hooks), mixed into hook keys
  Array<u64> hook_sites;  // call sites of the rendering component's hooks (occurrence counts)
  u32 hook_cursor = 0;
  u32 pass = 0;
  u32 next_id = 1;
  u32 next_use_id = 1;
  bool in_render = false;
  bool frame_requested = false;
  bool flushing = false;
  // A callback (effect, timer, verify render) may unmount its Ui (generation advances) or destroy
  // it (released: ~Ui leaves this state for the outermost pinned frame to free on its way out).
  u32 state_pin = 0;
  bool released = false;
  u32 generation = 0;
  bool in_once = false;

  // Purity check.
  bool verifying = false;
  bool verify_ok = true;
  String* verify_report = nullptr;
  Array<HookSlot> verify_slots;

  // Queues.
  Array<Component*> dirty, dirty_work;
  // Components to render (and completion markers: their effects queue once the subtree is done).
  // An explicit stack instead of recursion: nesting depth costs no machine stack.
  struct Work {
    Component* c;
    bool complete;
  };
  Array<Work> work;
  struct Unmount {
    Fiber* f;
    bool expanded;  // children pushed: destroy when on top again
  };
  Array<Unmount> unmount_items;
  Array<Fiber*> unmount_stack, walk_stack;
  Array<Region*> release_stack;
  Array<HostElement*> sync;
  Array<HostElement*> ref_queue;
  Array<Region*> superseded;
  Array<Component*> dead_components;
  Array<HostElement*> dead_elements;
  Array<EffectRef> layout_effects, effects, flush_work;

  // Reconciliation scratch (no recursion while in use).
  HashMap<u64, u32> keyed, unkeyed;

  // Timers.
  Array<Timer> timers;
  Array<TimerEntry> timer_heap;
  u32 timer_free = 0;

  RenderStats stats;
  u32 elements = 0, components = 0, hooks = 0, regions = 0;
  u64 region_bytes = 0;
#if IW_DEBUG
  u32 render_write = 0;  // state handle that dirtied its own rendering component
  EffectRef running_effect{};
  HashMap<u32, Region*> live_regions;  // by serial: nodes must belong to one (debug check)
#endif
};

// ------------------------------------------------------------------------------------------
// Scheduling

#if IW_DEBUG
static void append_component_attribution(String& out, const PropsType* type, u32 id) {
  if (!type) return;
  Str sig = cstr(type->name());
  isize p = find(sig, "P = ");
  Str props = p >= 0 && ends_with(sig, "]") ? sub(sig, p + 4, sig.len() - (usize)p - 5) : sig;
  out.appendf("component #%u (props %.*s)", id, (int)props.len(), props.ptr);
}

void append_component_attribution(String& out, const Component* c) {
  if (!c) return;
  append_component_attribution(out, c->type, c->id);
}

void append_element_attribution(String& out, const Element* el) {
  append_component_attribution(out, el->owner);
  Array<const Element*> path;
  for (const Element* p = el; p && p->owner == el->owner; p = p->parent) path.push(p);
  for (u32 i = path.len; i; i--) {
    const Element* p = path[i - 1];
    out.append(" > ");
    out.append(cstr(kTagNames[(u32)p->tag]));
    if (p->prev || p->next) {
      u32 child = 1;
      for (const Element* s = p->prev; s; s = s->prev) child++;
      out.appendf("[%u]", child);
    }
  }
}

bool first_unknown_classes(Component* c, Str classes) {
#ifdef IW_TEST_SHOWN_MAP
  IW_TEST_SHOWN_MAP(&c->reported_classes);
#endif
  if (c->reported_classes.contains(classes)) return false;
  String owned(classes);
  Str key = owned.str();
  c->reported_classes.set(key, move(owned));
  return true;
}

static void append_hook_attribution(String& out, const Component* c, u32 handle) {
  append_component_attribution(out, c);
  if (!handle) return;
  for (u32 i = 0; i < c->hook_count; i++) {
    const HookSlot& h = c->hooks[i];
    if (h.handle == handle) {
      out.appendf(", %shook %u at %s:%u", h.kind == HookKind::LayoutEffect ? "layout effect " :
                  h.kind == HookKind::Effect ? "effect " : "", i,
                  h.diagnostic_file ? h.diagnostic_file->text() : "?", h.diagnostic_line);
      return;
    }
  }
}

bool describe_act_loop(Ui& ui, String& out, String& newly_warned) {
  for (Component* c : ui.s_->dirty) {
    if (c->cflags & CompDead) continue;
    if (!out.str().empty()) out.append("; ");
    usize start = out.len();
    append_hook_attribution(out, c, c->dirty_hook);
    if (!(c->cflags & CompWarnedActLoop)) {
      if (newly_warned.len()) newly_warned.append("; ");
      newly_warned.append(sub(out.str(), start));
      c->cflags |= CompWarnedActLoop;
    }
  }
  return !out.str().empty();
}
#endif

static void request_frame(UiState& s) {
  if (s.in_render || s.frame_requested) return;
  s.frame_requested = true;
  if (s.ui->options.request_frame) {
    BuildScope build_scope(nullptr);
    s.ui->options.request_frame();
  }
}

static bool queue_render(UiState& s, Component* c) {
  if (c->cflags & CompDead) return false;
  c->cflags |= CompDirty;
  if (!(c->cflags & CompQueued)) {
    c->cflags |= CompQueued;
    s.dirty.push(c);
  }
  return true;
}

static void schedule(UiState& s, Component* c) {
#if IW_DEBUG
  c->dirty_hook = 0;
#endif
  if (queue_render(s, c)) request_frame(s);
}

static void verify_note(UiState& s, const char* what, const char* detail = nullptr);

bool queue_handle_change(u32 index) {
  Component* c = g_handles[index].owner;
  if (!c || !c->ui) return false;
  UiState& s = *c->ui->s_;
  if (s.verifying) {
    verify_note(s, "state set during render");
    return false;
  }
#if IW_DEBUG
  if (s.rendering == c) s.render_write = index;
  if (s.trace && !(c->cflags & CompDead)) {
    for (u32 i = 0; i < c->hook_count; ++i) {
      if (c->hooks[i].handle != index) continue;
      s.trace->pending.set(c->id, {c->hooks[i].kind == HookKind::State ? RenderReason::State : RenderReason::Context, (i32)i});
      break;
    }
  }
  c->dirty_hook = index;
  if (s.running_effect.handle && handle_value(s.running_effect.handle, s.running_effect.gen) &&
      g_handles[s.running_effect.handle].owner == c) c->dirty_hook = s.running_effect.handle;
#endif
  return queue_render(s, c);
}

void handle_changed(u32 index) {
  if (queue_handle_change(index)) request_frame(*g_handles[index].owner->ui->s_);
}

static IW_NOINLINE void init_live_translate(Element* el, V2 v) {
  el->cold_block()->live_translate = v;
}

void PaintRef::set_translate(f32 dx, f32 dy) const {
  IW_TREE_UI_THREAD(PaintRef::set_translate);
  PaintBinding* binding = slot.ptr();
  if (!binding || !binding->element || !__builtin_isfinite(dx) || !__builtin_isfinite(dy)) return;
  Element* el = binding->element;
  V2 next{dx, dy};
  if (ElementCold* cold = el->cold) {
    if (cold->live_translate == next) return;
    cold->live_translate = next;
  } else {
    if (next == V2{}) return;
    init_live_translate(el, next);
  }
  UiState& s = *binding->owner;
  mark_dirty(el, DirtyPaint | detail::kPaintGeometry | detail::kSamePaintInk);
  if (s.doc->live_offset_moved) return;
  s.doc->live_offset_moved = true;
  if (auto request = s.ui->options.request_frame) {
    BuildScope build_scope(nullptr);
    request();
  }
}

// ------------------------------------------------------------------------------------------
// Interned class strings

template<auto Table = &UiState::interned> static Interned* intern(UiState& s, Str text) {
  auto& strings = s.*Table;
  if (Interned** found = strings.find(text)) {
    (*found)->refs++;
    return *found;
  }
  Interned* e = (Interned*)s.pool.alloc(sizeof(Interned) + text.len() + 1);
  e->refs = 1;
  e->len = (u32)text.len();
  memcpy(e->text(), text.ptr, text.len());
  e->text()[text.len()] = 0;
  strings.set(Str(e->text(), text.len()), e);
  return e;
}

template<auto Table = &UiState::interned> static void unintern(UiState& s, Interned* e) {
  if (!e || --e->refs) return;
  (s.*Table).remove(Str(e->text(), e->len));
  s.pool.release(e, sizeof(Interned) + e->len + 1);
}

// ------------------------------------------------------------------------------------------
// Regions

static void region_addref(Region* r) {
  if (r) r->refs++;
}

static void release_chain(UiState& s, Region* r, RegionBlock* b) {
  for (; b;) {
    RegionBlock* next = b->next;
    r->bytes -= b->size;
    s.region_bytes -= b->size;
    s.pool.release(b, b->size);
    b = next;
  }
}

static void region_release(UiState& s, Region* r) {
  if (!r || --r->refs) return;
  // Freed: it releases its source and its pins, which may free theirs (iteratively).
  Array<Region*>& todo = s.release_stack;
  u32 base = todo.len;
  ++r->refs;
  todo.push(r);
  while (todo.len > base) {
    Region* x = todo.last();
    todo.pop();
    if (--x->refs) continue;
    if (x->source) todo.push(x->source);
    for (Pin* p = x->pins; p; p = p->next) todo.push(p->region);  // read before the blocks go
#if IW_DEBUG
    s.live_regions.remove(x->serial);
#endif
    release_chain(s, x, x->head);
    s.regions--;
    pool_delete(s.pool, x);
  }
}

// The rendering region holds r until it is released itself.
static void region_pin(UiState& s, Region* r) {
  if (!r || !s.region || r == s.region) return;
  Pin* p = (Pin*)s.ui->alloc_bytes(sizeof(Pin), alignof(Pin));
  p->region = r;
  region_addref(r);
  p->next = s.region->pins;
  s.region->pins = p;
}

// Opens a block of at least min_data bytes.
static RegionBlock* region_add_block(UiState& s, Region* r, usize min_data) {
  usize size = Pool::capacity(min_data + sizeof(RegionBlock));
  RegionBlock* b = (RegionBlock*)s.pool.alloc(size);
  b->size = size;
  b->next = r->head;
  r->head = b;
  r->bytes += size;
  s.region_bytes += size;
  return b;
}

static void region_open_block(UiState& s, usize min_data) {
  Ui& ui = *s.ui;
  if (s.block) s.region->used += (u32)(ui.bump_ - s.block_data);
  RegionBlock* b = region_add_block(s, s.region, min_data);
  s.block = b;
  s.block_data = (u8*)(b + 1);
  ui.bump_ = s.block_data;
  ui.bump_end_ = (u8*)b + b->size;
}

// Process-wide monotonic serial so nested Ui renders never collide on Node::serial.
static u32 g_next_serial = 1;
static u32 alloc_serial() {
  u32 n = __atomic_fetch_add(&g_next_serial, 1u, __ATOMIC_RELAXED);
  if (IW_UNLIKELY(n == 0)) n = __atomic_fetch_add(&g_next_serial, 1u, __ATOMIC_RELAXED);
  return n;
}

static Region* region_new(UiState& s, u32 owner, u32 gen, Region* source) {
  Region* r = pool_new<Region>(s.pool);
  r->refs = 1;
  r->owner = owner;
  r->gen = gen;
  r->source = source;
  r->serial = alloc_serial();
  region_addref(source);
  s.regions++;
#if IW_DEBUG
  s.live_regions.set(r->serial, r);
#endif
  return r;
}

void* replace_region_data(Ui& ui, Region*& slot, usize bytes) {
  UiState& s = *ui.s_;
  IW_CHECK(bytes <= UINT32_MAX);
  region_release(s, slot);
  slot = bytes ? region_new(s, 0, 0, nullptr) : nullptr;
  s.stats.node_bytes += bytes;
  return slot ? region_add_block(s, slot, bytes) + 1 : nullptr;
}

void retain_region_data(Ui& ui, Region*& slot, Region* data) {
  if (slot == data) return;
  region_addref(data);
  region_release(*ui.s_, slot);
  slot = data;
}

// Starts allocating into a new region. hint: bytes the previous render used (0: first render).
// Renders are usually the size they were last time: one block fits it with a little slack (the
// pool's classes add up to 25%). First renders start at 1 KB and chain bigger blocks.
static Region* region_begin(UiState& s, u32 owner, u32 gen, Region* source, u32 hint) {
  IW_ASSERT(!s.region);
  Region* r = region_new(s, owner, gen, source);
  s.region = r;
  s.block = nullptr;
  region_open_block(s, hint ? (usize)hint + hint / 16 + 32 : 1024 - sizeof(RegionBlock));
  return r;
}

static void region_end(UiState& s) {
  Region* r = s.region;
  Ui* ui = s.ui;
  if (s.block && ui) r->used += (u32)(ui->bump_ - s.block_data);
  s.stats.node_bytes += r->used;
  s.region = nullptr;
  s.block = nullptr;
  s.block_data = nullptr;
  if (ui) ui->bump_ = ui->bump_end_ = nullptr;
}

// Debug check: a node belongs to a live render (it was not kept in state past its region).
static void check_node(UiState& s, const Node* n) {
#if IW_DEBUG
  if (!s.live_regions.contains(n->serial))
    IW_PANIC("ui: a node of a render that ended was used (nodes live as long as their render's region: "
             "keep data in state and refs, build nodes each render)");
#else
  (void)s;
  (void)n;
#endif
}

// ------------------------------------------------------------------------------------------
// Hooks

static void hook_destroy_value(UiState& s, HookSlot* h) {
  BuildScope build_scope(nullptr);
  if (h->handle) {
    handle_free(h->handle);
    h->handle = 0;
  }
  if (h->kind == HookKind::Effect || h->kind == HookKind::LayoutEffect) {
    if (EffectData* e = (EffectData*)h->value) {
      if (e->deps) {
        void* deps = e->deps;
        u32 deps_size = e->deps_size;
        void (*deps_dtor)(void*) = e->deps_dtor;
        e->deps = nullptr;
        e->deps_dtor = nullptr;
        e->deps_type = nullptr;
        if (deps_dtor) deps_dtor(deps);
        s.pool.release(deps, deps_size);
      }
      region_release(s, e->body_region);
      region_release(s, e->cleanup_region);
      e->body_region = e->cleanup_region = nullptr;
    }
  }
  if (h->kind == HookKind::Memo && h->value) {
    region_release(s, *(Region**)h->value);  // MemoData starts with its region
    *(Region**)h->value = nullptr;
  }
  if (h->value) {
    void* val = h->value;
    u32 size = h->size;
    void (*dtor)(void*) = h->dtor;
    h->value = nullptr;
    h->dtor = nullptr;
    if (dtor) dtor(val);
    s.pool.release(val, size);
  }
}

void pin_render(Ui& ui, Region** slot) {
  UiState& s = *ui.s_;
  region_addref(s.region);
  region_release(s, *slot);
  *slot = s.region;
}

void pin_region(Ui& ui, Region* r) { region_pin(*ui.s_, r); }

#if IW_DEBUG
struct RunningEffectScope {
  UiState& state;
  EffectRef previous;
  RunningEffectScope(UiState& s, u32 handle) : state(s), previous(s.running_effect) {
    s.running_effect = {handle, g_handles[handle].gen};
  }
  ~RunningEffectScope() { state.running_effect = previous; }
};
#endif

// Runs the cleanup, then lets go of the render its effect body came from (what it captured).
static void run_cleanup(UiState& s, EffectData* e, [[maybe_unused]] u32 handle) {
  if (!e) return;
  Region* region = e->cleanup_region;
  e->cleanup_region = nullptr;  // the cleanup can unmount its own hook; keep its captures pinned locally
  if (e->cleanup) {
    Fn<void()> f = e->cleanup;
    e->cleanup = nullptr;
    BuildScope build_scope(nullptr);
#if IW_DEBUG
    RunningEffectScope effect(s, handle);
#endif
    f();
  }
  region_release(s, region);
}

static void hook_grow(UiState& s, Component* c) {
  u32 cap = c->hook_cap ? c->hook_cap * 2 : 4;
  HookSlot* slots = (HookSlot*)s.pool.alloc(sizeof(HookSlot) * cap);
  if (c->hook_count) memcpy((void*)slots, (void*)c->hooks, sizeof(HookSlot) * c->hook_count);
  if (c->hooks) s.pool.release(c->hooks, sizeof(HookSlot) * c->hook_cap);
  c->hooks = slots;
  c->hook_cap = cap;
}

#if IW_DEBUG
static const char* misuse_props(const PropsType* type) {
  const char* signature = type->name();
  const char* binding = strstr(signature, "[P = ");
  return binding ? binding : signature;
}

static void warn_hook_order(Component* c, u32 index, const char* which, const char* file, u32 line) {
  c->warned_hook_order = true;
  log_info("ui: component #%u %s changed hook order or count at index %u; %s hook at %s:%u; "
           "keep hooks in a consistent order", c->id, misuse_props(c->type), index, which, file ? file : "?", line);
}

static void report_list_change(UiState& s, const ListChange& change, Component* row) {
  const ListCreator& creator = change.creator;
  bool added;
  s.reported_list_creators.get_or_add(creator.fn, &added);
  if (!added) return;
  String location;
  for (Fiber* p = row->f.parent; p; p = p->parent) {
    if (p->kind != FiberKind::Component) continue;
    Component* c = comp_of(p);
    if (c->id == creator.id) {
      if (c->first_hook_file) location.appendf(" (creator hook at %s:%u)", c->first_hook_file->text(), c->first_hook_line);
      break;
    }
  }
  log_info("ui: component #%u %s%s changed an unkeyed list of component #%u %s (row hook at %s:%u); "
           "state may move to another row: add ->key(id)", creator.id, misuse_props(creator.type), location.c_str(),
           row->id, misuse_props(row->type), row->first_hook_file ? row->first_hook_file->text() : "?", row->first_hook_line);
}

static ListCreator list_node_creator(UiState& s, const ComponentNode* n) {
  // A clone borrows the original props region but belongs to the cloning render. Reconciliation
  // checked the node's serial; copy static metadata, not a component or render-region pointer.
  return (*s.live_regions.find(n->serial))->creator;
}

struct OnceOwner {
  Ui* ui = nullptr;
  const PropsType* type = nullptr;
  u32 id = 0;
};

thread_local bool g_in_once = false;
static thread_local OnceOwner g_once_owner = {};
static thread_local OnceSite g_once_site = {};

BuildScope::BuildScope(Ui* next) : prev(g_build) {
  g_build = next;
  if (g_in_once && (!next || next != g_once_owner.ui)) {
    saved_once = true;
    saved_once_ui = g_once_owner.ui;
    saved_once_type = g_once_owner.type;
    saved_once_id = g_once_owner.id;
    saved_once_site = g_once_site;
    g_in_once = false;
    g_once_owner = {};
    g_once_site = {};
  }
}

BuildScope::~BuildScope() {
  g_build = prev;
  if (saved_once) {
    g_in_once = true;
    g_once_owner = {saved_once_ui, saved_once_type, saved_once_id};
    g_once_site = saved_once_site;
  }
}

struct OnceScope {
  bool prev_in;
  OnceOwner prev_owner;
  OnceSite prev_site;
  OnceScope(Ui* ui, const Component* owner, OnceSite site)
      : prev_in(g_in_once), prev_owner(g_once_owner), prev_site(g_once_site) {
    g_in_once = true;
    g_once_owner = owner ? OnceOwner{ui, owner->type, owner->id} : OnceOwner{ui, nullptr, 0};
    g_once_site = site;
  }
  ~OnceScope() {
    g_in_once = prev_in;
    g_once_owner = prev_owner;
    g_once_site = prev_site;
  }
};

[[noreturn]] void panic_in_once(const char* what, const Site* hook_site) {
  String comp;
  if (g_once_owner.type && !g_once_owner.type->component_name.empty()) {
    comp.append(g_once_owner.type->component_name);
    comp.appendf(" (component #%u)", g_once_owner.id);
  } else if (g_once_site.function && g_once_site.function[0]) {
    comp.append(cstr(g_once_site.function));
    if (g_once_owner.type) comp.appendf(" (component #%u)", g_once_owner.id);
  } else if (g_once_owner.type) {
    append_component_attribution(comp, g_once_owner.type, g_once_owner.id);
  } else {
    comp.append("component");
  }
  if (hook_site && hook_site->file) {
    IW_PANIC("once: %s inside once in %s at %s:%u (called at %s:%u); once is for static subtrees only",
             what, comp.c_str(), g_once_site.file ? g_once_site.file : "?", g_once_site.line,
             hook_site->file, hook_site->line);
  }
  IW_PANIC("once: %s inside once in %s at %s:%u; once is for static subtrees only",
           what, comp.c_str(), g_once_site.file ? g_once_site.file : "?", g_once_site.line);
}

struct DiffResult {
  u32 elements = 0;
  bool unchanged = true;
};

static bool handlers_equal(Slice<const Handler> a, const Handler* b, u32 n) {
  if (a.len != n) return false;
  for (u32 i = 0; i < n; i++) {
    if (a.data[i].type != b[i].type || a.data[i].capture != b[i].capture ||
        a.data[i].fn.invoke_ != b[i].fn.invoke_ ||
        (a.data[i].fn.invoke_ && memcmp(a.data[i].fn.storage_, b[i].fn.storage_, sizeof(b[i].fn.storage_)) != 0))
      return false;
  }
  return true;
}

static void maybe_hint_children(Fiber* parent) {
  Component* owner = nullptr;
  for (Fiber* p = parent; p; p = p->parent) {
    if (p->kind == FiberKind::Component) {
      owner = comp_of(p);
      break;
    }
  }
  if (!owner) return;
  for (Fiber* f = parent->child; f; f = f->sibling) {
    if (f->unchanged_diffs >= 3 && f->diff_elements >= 100 && !f->hinted_once) {
      f->hinted_once = true;
      String name;
      if (!owner->type->component_name.empty()) name.append(owner->type->component_name);
      else append_component_attribution(name, owner);
      log_info("ui: static subtree in %s: use once (%u elements unchanged across %u renders)",
               name.c_str(), f->diff_elements, (u32)f->unchanged_diffs);
    }
  }
}
#endif

HookSlot* hook_get(Ui& ui, const Site& site, HookKind kind, const void* type) {
#if IW_DEBUG
  if (IW_UNLIKELY(g_in_once)) panic_in_once("hook call", &site);
#endif
  UiState& s = *ui.s_;
  Component* c = s.rendering;
  if (!c) IW_PANIC("hooks are called while a component renders");
  u64 site_key = hash_combine(s.hook_scope ^ hash_u64((u64)(uintptr_t)site.file), ((u64)site.line << 32) | site.column);
  u32 occurrence = 0;
  for (u32 i = 0; i < s.hook_sites.len; i++) occurrence += s.hook_sites.data[i] == site_key;
  s.hook_sites.push(site_key);
#if IW_DEBUG
  if (!s.verifying) {
    if (!c->first_hook_file && site.file) {
      c->first_hook_file = intern<&UiState::hook_files>(s, cstr(site.file));
      c->first_hook_line = site.line;
    }
  }
#endif
  u64 key = occurrence ? hash_combine(site_key, occurrence) : site_key;

  HookSlot* h = nullptr;
  u32 at = s.hook_cursor;
  if (at < c->hook_count && c->hooks[at].key == key) {
    h = &c->hooks[at];
  } else {
    for (u32 i = 0; i < c->hook_count; i++) {
      if (c->hooks[i].key == key) {
        h = &c->hooks[i];
        at = i;
        break;
      }
    }
  }
  if (s.verifying) {
    if (h && h->kind == kind && h->type == type && h->value) {
      s.hook_cursor = at + 1;
      return h;
    }
    verify_note(s, "a hook the previous render did not call (or of another type)");
    HookSlot& t = s.verify_slots.emplace();
    t.key = key;
    t.kind = kind;
    t.type = type;
    return &t;
  }
#if IW_DEBUG
  if (!c->warned_hook_order) {
    bool present = h && h->epoch == c->renders - 1;
    if (c->has_signature && ((!present && occurrence) || (present && h->kind != kind)))
      s.first_hook_delta = min(s.first_hook_delta, s.previous_positions.len);
    s.previous_positions.push(present ? h->render_order : 0);
  }
#endif
  if (h) {
    s.hook_cursor = at + 1;
    if (h->kind != kind || h->type != type) {  // a call site in a template, now with another type
      if (h->kind == HookKind::Effect || h->kind == HookKind::LayoutEffect) run_cleanup(s, (EffectData*)h->value, h->handle);
      h = &c->hooks[at];
      hook_destroy_value(s, h);
      h = &c->hooks[at];
      h->kind = kind;
      h->type = type;
    }
  } else {
    if (c->hook_count == c->hook_cap) hook_grow(s, c);
    h = IW_NEW(&c->hooks[c->hook_count++]) HookSlot();
    h->key = key;
    h->kind = kind;
    h->type = type;
    s.hook_cursor = c->hook_count;
    s.hooks++;
  }
  h->epoch = c->renders;
#if IW_DEBUG
  h->render_order = s.hook_sites.len;
  h->repeated = occurrence != 0;
  if (!h->diagnostic_file && site.file) h->diagnostic_file = intern(s, cstr(site.file));
  h->diagnostic_line = site.line;
#endif
  return h;
}

HookSlot* keyed_capture_slot(Ui& ui, Site site, u64 key, bool& fresh) {
#if IW_DEBUG
  if (IW_UNLIKELY(g_in_once)) panic_in_once("hook call", &site);
#endif
  UiState& s = *ui.s_;
  Component* c = s.rendering;
  IW_CHECK(c && key);
  auto* group = s.captures.find(c);
  if (!group) {
    if (s.verifying) return nullptr;
    group = &s.captures.get_or_add(c);
    c->cflags |= CompKeyedCaptures;
  }
  auto& g = *group;
  capture::Id id{hash_combine(hash_u64((uintptr_t)site.file),
                              ((u64)site.line << 32) | site.column), key, 0};
  auto* at = g.index.find(id);
  if (at && *at < g.visited) {
#if IW_DEBUG
    IW_PANIC("NativeSelect: duplicate key %llu at %s:%u:%u in component #%u",
             (unsigned long long)key, site.file, site.line, site.column, c->id);
#else
    if (!s.verifying) g.entries[*at].ambiguous = true;
    id.occurrence = ++g.entries[*at].duplicates;
    at = g.index.find(id);
#endif
  }
  if (!at) {
    if (s.verifying) return nullptr;
    at = &g.index.set(id, g.entries.len);
    auto& e = g.entries.emplace();
    e.id = id;
    e.slot.kind = HookKind::Subscription;
    ++s.hooks;
  }
  // Partition as calls arrive: removal at render end touches only absent keys.
  u32 next = g.visited++;
  if (*at != next) {
    *g.index.find(g.entries[next].id) = *at;
    swap(g.entries[next], g.entries[*at]);
    *at = next;
  }
  auto& entry = g.entries[next];
  entry.duplicates = 0;
  // The collision domain is owner/site/key; snapshot reuse additionally needs the same HookScope.
  bool changed_scope = entry.snapshot_scope != s.hook_scope;
  if (s.verifying && changed_scope) return nullptr;
  // A lone survivor can become first, and a returning sibling can become first again.
  // Trust neither occurrence's version until the entire key leaves the render.
  fresh = !s.verifying && (changed_scope || id.occurrence != 0 || entry.ambiguous);
  entry.snapshot_scope = s.hook_scope;
  return &entry.slot;
}

static void finish_keyed_captures(UiState& s, Component* c) {
  auto& g = *s.captures.find(c);
  while (g.entries.len > g.visited) {
    auto& e = g.entries.last();
    hook_destroy_value(s, &e.slot);
    g.index.remove(e.id);
    g.entries.pop();
    --s.hooks;
  }
  g.visited = 0;
  if (!g.entries.len) {
    s.captures.remove(c);
    c->cflags &= ~CompKeyedCaptures;
  }
}

void* hook_alloc(Ui& ui, HookSlot* h, u32 size, u32 align, void (*dtor)(void*)) {
  UiState& s = *ui.s_;
  IW_CHECK(align <= 16);
  if (h->value) hook_destroy_value(s, h);
  void* p = s.pool.alloc(size ? size : 1);
  h->value = p;
  h->size = size ? size : 1;
  h->dtor = dtor;
  h->handle = handle_new(p, s.rendering, h->type == type_tag<PaintBinding>());
  return p;
}

void* deps_alloc(Ui& ui, EffectData* e, u32 size, u32 align, void (*dtor)(void*), const void* type) {
  UiState& s = *ui.s_;
  IW_CHECK(align <= 16);
  if (e->deps) {
    void* old_deps = e->deps;
    u32 old_size = e->deps_size;
    void (*old_dtor)(void*) = e->deps_dtor;
    e->deps = nullptr;
    e->deps_dtor = nullptr;
    e->deps_type = nullptr;
    if (old_dtor) {
      BuildScope build_scope(nullptr);
      old_dtor(old_deps);
    }
    s.pool.release(old_deps, old_size);
  }
  e->deps_size = size ? size : 1;
  e->deps = s.pool.alloc(e->deps_size);
  e->deps_dtor = dtor;
  e->deps_type = type;
  return e->deps;
}

void effect_changed(Ui& ui, HookSlot*, EffectData* e, const EffectFn& fn) {
  UiState& s = *ui.s_;
  e->body = fn.fn;
  // The body may capture views into this render (fmt): keep the region until it ran.
  region_addref(s.region);
  region_release(s, e->body_region);
  e->body_region = s.region;
  e->drop = false;
  if (!e->pending) {
    e->pending = true;
    s.rendering->cflags |= CompEffects;
  }
}

bool verifying(Ui& ui) { return ui.s_->verifying; }

void verify_mismatch(Ui& ui, const Site& site, const char* what) {
  char where[300];
  snprintf(where, sizeof where, "%s:%u:%u", site.file, site.line, site.column);
  verify_note(*ui.s_, what, where);
}

#if IW_DEBUG
// "ui: TabsProps.value views a caller's String: copy it in TabsProps::own() (component #3)".
static void log_borrowed(const PropsType* type, const char* member, const char* where, u32 id) {
  // "[P = iw::ui::components::TabsProps]": the props type's name without its namespaces.
  const char* name = misuse_props(type);
  if (!strncmp(name, "[P = ", 5)) name += 5;
  const char *start = name, *end = name;
  for (; *end && *end != ']' && *end != '<'; ++end)
    if (end[0] == ':' && end[1] == ':') start = end + 2;
  int len = (int)(end - start);
  if (member)
    log_info("ui: %.*s.%s views a caller's String: copy it in %.*s::own() (%s #%u)", len, start, member, len, start,
             where, id);
  else
    log_info("ui: %.*s holds a Controlled<Str> that views a caller's String: copy it in %.*s::own() (%s #%u)", len,
             start, len, start, where, id);
}

void report_borrowed_controlled(Ui& ui, const char* ptr) {
  UiState& s = *ui.s_;
  Component* c = s.rendering;
  // The root's props follow the mount contract (Ui::mount): what they view outlives the root.
  if (!c || c == s.root_comp) return;
  bool added;
  s.reported_borrowed.get_or_add(c->type, &added);
  if (!added) return;
  // The member: the pointer-aligned word of the props that holds ptr.
  const char* member = nullptr;
  if (ptr && c->type->prop_index) {
    for (u32 at = 0; at + sizeof ptr <= c->type->size; at += alignof(const char*)) {
      const char* word;
      memcpy((void*)&word, (const u8*)c->props + at, sizeof word);
      if (word != ptr) continue;
      c->type->prop_index(c->props, at, &member);
      break;
    }
  }
  log_borrowed(c->type, member, "component", c->id);
}

void report_borrowed_props(Ui& ui, const PropsType* type, const char* member) {
  UiState& s = *ui.s_;
  bool added;
  s.reported_borrowed.get_or_add(type, &added);
  // The component does not exist yet: name the one whose render called it.
  if (added) log_borrowed(type, member, "called in component", s.rendering ? s.rendering->id : 0);
}

void report_fixed_value(Ui& ui, const Site& site, const char* what) {
  if (!site.file) return;
  bool added;
  ui.s_->reported_fixed.get_or_add(FixedSite{cstr(site.file), (u64)site.line << 32 | site.column}, &added);
  if (added) log_info("ui: %s:%u:%u: %s", site.file, site.line, site.column, what);
}
#endif

// Hooks the render did not call: subscriptions detach, timers stop, and effects clean up at
// the next flush. Each starts over when called again.
static void end_hooks(UiState& s, Component* c) {
  if (c->cflags & CompKeyedCaptures) finish_keyed_captures(s, c);
  for (u32 i = 0; i < c->hook_count; i++) {
    HookSlot& h = c->hooks[i];
    if (h.epoch == c->renders) continue;
    if (h.kind == HookKind::Subscription) {
      if (h.value) hook_destroy_value(s, &h);
      continue;
    }
    if (h.kind == HookKind::Timer) {
      if (TimerState* t = (TimerState*)h.value) {  // TimerData starts with its TimerState
        if (t->id.index) s.ui->clear_timer(t->id);
        t->id = {};
        t->restart = true;
      }
      continue;
    }
    if (h.kind != HookKind::Effect && h.kind != HookKind::LayoutEffect) continue;
    EffectData* e = (EffectData*)h.value;
    if (!e) continue;
    if (e->deps) {
      void* old_deps = e->deps;
      u32 old_size = e->deps_size;
      void (*old_dtor)(void*) = e->deps_dtor;
      e->deps = nullptr;
      e->deps_dtor = nullptr;
      e->deps_type = nullptr;
      if (old_dtor) {
        BuildScope build_scope(nullptr);
        old_dtor(old_deps);
      }
      s.pool.release(old_deps, old_size);
    }
    if (e->cleanup || e->pending) {
      e->pending = false;
      region_release(s, e->body_region);
      e->body_region = nullptr;
      e->drop = true;
      c->cflags |= CompEffects;
    }
  }
}

// After the component's subtree reconciled: children queue their effects first.
static void queue_effects(UiState& s, Component* c) {
  if (!(c->cflags & CompEffects)) return;
  c->cflags &= ~CompEffects;
  for (u32 i = 0; i < c->hook_count; i++) {
    HookSlot& h = c->hooks[i];
    if (h.kind != HookKind::Effect && h.kind != HookKind::LayoutEffect) continue;
    EffectData* e = (EffectData*)h.value;
    if (!e || e->queued || !(e->pending || e->drop)) continue;
    e->queued = true;
    (e->layout ? s.layout_effects : s.effects).push(EffectRef{h.handle, g_handles[h.handle].gen});
  }
}

static void clear_verify_slots(UiState& s) {
  while (s.verify_slots.len) {
    Array<HookSlot> slots;
    swap(slots, s.verify_slots);
    for (HookSlot& h : slots) hook_destroy_value(s, &h);
  }
}

// Frees a Ui's state once nothing of it runs (~Ui, or the pinned frame whose callback destroyed it).
static void release_ui_state(UiState& s) {
#if IW_DEBUG
  heap_delete(s.trace);
#endif
  s.timers.release();
  s.timer_heap.release();
  clear_verify_slots(s);
  s.pool.destroy();
  heap_delete(&s);
}

struct StatePin {
  UiState& s;
  explicit StatePin(UiState& st) : s(st) { s.state_pin++; }
  ~StatePin() {
    if (--s.state_pin == 0 && s.released) release_ui_state(s);
  }
};

static void flush_queue(UiState& s, Array<EffectRef>& q) {
  if (!q.len || s.flushing) return;
  StatePin pin(s);
  s.flushing = true;
  // An unmount from user code (often followed by a mount) ends delivery to this batch: the old
  // hooks get neither later bodies nor returned cleanups, and the new root is not theirs.
  const u32 generation = s.generation;
  // Effects queued meanwhile (a render inside an effect) wait for the next flush.
  swap(q, s.flush_work);
  Array<EffectRef>& work = s.flush_work;
  for (u32 i = 0; i < work.len && s.generation == generation; i++) {
    EffectData* e = (EffectData*)handle_value(work[i].handle, work[i].gen);
    if (e && e->queued) run_cleanup(s, e, work[i].handle);
  }
  for (u32 i = 0; i < work.len && s.generation == generation; i++) {
    const EffectRef owner = work[i];
    EffectData* e = (EffectData*)handle_value(owner.handle, owner.gen);
    if (!e || !e->queued) continue;
    e->queued = false;
    if (e->drop) {
      e->drop = false;
    } else if (e->pending) {
      auto body = e->body;
      Region* region = e->body_region;
      e->body_region = nullptr;
      e->pending = false;
#if IW_DEBUG
      RunningEffectScope effect(s, owner.handle);
#endif
      auto cleanup = body();
      bool live = s.generation == generation;
      e = live ? (EffectData*)handle_value(owner.handle, owner.gen) : nullptr;
      if (cleanup && e && e->deps) {
        e->cleanup = cleanup;
        e->cleanup_region = region;  // a nested render may already own the next body region
      } else {
        if (cleanup && live) cleanup();  // the hook retired, its Ui did not
        region_release(s, region);
      }
    }
  }
  work.clear();
  s.flushing = false;
}

const void* context_hook(Ui& ui, const Site& site, const void* ctx) {
  UiState& s = *ui.s_;
  HookSlot* h = hook_get(ui, site, HookKind::Context, type_tag<ContextUse>());
  ContextUse* u = (ContextUse*)h->value;
  if (!u) u = hook_construct<ContextUse>(ui, h);
  if (!u->comp || u->context != ctx) {
    u->unlink();
    u->comp = s.rendering;
    u->context = ctx;
    for (Fiber* f = s.rendering->f.parent; f; f = f->parent) {
      if (f->kind != FiberKind::Provider) continue;
      ProviderFiber* p = (ProviderFiber*)f;
      if (p->context != ctx) continue;
      u->provider = p;
      u->next = p->consumers;
      if (u->next) u->next->prev = u;
      p->consumers = u;
      break;
    }
  }
  if (!u->provider) return nullptr;
  // The value may point into the provider's render memory: this render keeps that region alive.
  region_pin(s, u->provider->value_region);
  return u->provider->value;
}

Ui* element_ui(const Element* el) {
  Ui* ui = el->owner ? el->owner->ui : nullptr;
  if (!ui && !el->parent && el->tag == Tag::Div && el->cold && !el->owns_list_marker) ui = static_cast<Ui*>(el->cold->control);
  return ui && !(reinterpret_cast<const HostElement*>(el)->hflags & HostRetiring) ? ui : nullptr;
}

const void* context_at(const Element* el, const void* ctx) {
  // What components rendered are host elements with an owner; the document's root, the overlay
  // root and portal containers have no fiber parent.
  if (!el || !el->owner) return nullptr;
  const HostElement* he = (const HostElement*)el;
  for (const Fiber* f = he->f.parent; f; f = f->parent) {
    if (f->kind != FiberKind::Provider) continue;
    const ProviderFiber* p = (const ProviderFiber*)f;
    if (p->context == ctx) return p->value;
  }
  return nullptr;
}

Ref<Element*> element_ref(const Element* el) { return el && el->owner ? ((const HostElement*)el)->ref : Ref<Element*>{}; }

// ------------------------------------------------------------------------------------------
// Timers

static u64 ms_to_ns(f64 ms) { return ms <= 0 ? 0 : (u64)(ms * 1e6 + 0.5); }

static void heap_push(Array<TimerEntry>& h, TimerEntry e) {
  u32 i = h.len;
  h.push(e);
  while (i > 0) {
    u32 p = (i - 1) / 2;
    if (h[p].due <= h[i].due) break;
    swap(h[p], h[i]);
    i = p;
  }
}

static void heap_pop(Array<TimerEntry>& h) {
  h[0] = h.last();
  h.pop();
  u32 i = 0;
  for (;;) {
    u32 l = 2 * i + 1, r = l + 1, m = i;
    if (l < h.len && h[l].due < h[m].due) m = l;
    if (r < h.len && h[r].due < h[m].due) m = r;
    if (m == i) break;
    swap(h[m], h[i]);
    i = m;
  }
}

static bool timer_live(const UiState& s, const TimerEntry& e) {
  const Timer& t = s.timers[e.index];
  return t.active && t.gen == e.gen && t.due == e.due;
}

static TimerId timer_add(UiState& s, Fn<void()> fn, f64 ms, bool interval) {
  if (s.timers.len == 0) s.timers.emplace();  // index 0 is never valid
  u32 i = s.timer_free;
  if (i) {
    s.timer_free = s.timers[i].next_free;
  } else {
    i = s.timers.len;
    s.timers.emplace();
  }
  Timer& t = s.timers[i];
  u64 period = ms_to_ns(ms);
  t.fn = fn;
  t.period = interval ? max<u64>(period, 1) : 0;
  t.due = s.ui->now() + period;
  t.active = true;
  t.next_free = 0;
  heap_push(s.timer_heap, TimerEntry{t.due, i, t.gen});
  request_frame(s);  // the app learns the new due time from next_timer() after the frame
  return TimerId{i, t.gen};
}

static void timer_remove(UiState& s, u32 i) {
  Timer& t = s.timers[i];
  t.active = false;
  t.fn = nullptr;
  t.gen = t.gen + 1 ? t.gen + 1 : 1;
  t.next_free = s.timer_free;
  s.timer_free = i;
}

TimerState::~TimerState() {
  if (ui && id.index) ui->clear_timer(id);
}

void timer_hook(Ui& ui, TimerState* t, u32 handle, const Callback& cb, f64 ms, bool interval, bool changed) {
  UiState& s = *ui.s_;
  if (s.verifying) return;
  t->ui = &ui;
  t->cb = cb.fn;
  if (!changed) return;
  t->restart = false;
  if (t->id.index) ui.clear_timer(t->id);
  t->id = {};
  if (interval ? ms <= 0 : ms < 0) return;
  u32 gen = g_handles[handle].gen;
  t->id = timer_add(s,
                    [handle, gen, interval] {
                      TimerState* ts = (TimerState*)handle_value(handle, gen);
                      if (!ts) return;
                      if (!interval) ts->id = {};
                      Fn<void()> f = ts->cb;
                      if (f) f();
                    },
                    ms, interval);
}

// ------------------------------------------------------------------------------------------
// Elements

static bool str_eq(Str a, Str b) {
  return a.len() == b.len() && (a.len() == 0 || a.ptr == b.ptr || memcmp(a.ptr, b.ptr, a.len()) == 0);
}

// memcpy that accepts null pointers with zero lengths (empty Str).
static void copy_bytes(void* dst, const void* src, usize n) {
  if (n) memcpy(dst, src, n);
}

// While the document has an accessibility tree (ui/a11y.h), what changes what it reports is marked
// for it too (DirtyAccess, DirtyAccessKids; a sleeping tree keeps the mark itself); nothing otherwise.
static u16 ax_mark(const UiState& s, Element* el, u16 bits) { return s.doc ? access_mark(s.doc, el, bits) : (u16)0; }

static HostElement* element_new(UiState& s, Tag tag) {
  HostElement* he = pool_new<HostElement>(s.pool);
#if IW_DEBUG
  he->el.debug_ui_owned = true;
#endif
  he->el.tag = tag;
  he->el.dirty = DirtyStyle | DirtyLayout | DirtyPaint | ax_mark(s, &he->el, DirtyAccess);
  he->f.kind = FiberKind::Host;
  s.elements++;
  s.stats.created++;
  return he;
}

// A Text element's new text may change the direction of a dir="auto" ancestor: once the document has
// one, the change is a style mark (Document::style_dir_auto).
static u16 tree_text_style_mark(const UiState& s, const Element* el) {
  return el->tag == Tag::Text && s.doc && s.doc->style_dir_auto ? DirtyStyle : 0;
}

static void set_text(UiState& s, HostElement* he, Str text) {
  if (text.len() + 1 > he->text_cap) {
    if (he->text_buf) s.pool.release(he->text_buf, he->text_cap);
    he->text_cap = (u32)Pool::capacity(text.len() + 1);
    he->text_buf = (char*)s.pool.alloc(he->text_cap);
  }
  copy_bytes(he->text_buf, text.ptr, text.len());
  he->text_buf[text.len()] = 0;
  he->el.text = Str(he->text_buf, text.len());
}

static bool attrs_equal(Slice<const Attr> a, const Attr* b, u32 n) {
  if (a.len != n) return false;
  for (u32 i = 0; i < n; i++)
    if (!str_eq(a.data[i].name, b[i].name) || !str_eq(a.data[i].value, b[i].value)) return false;
  return true;
}

static ElementCold* host_cold(UiState& s, HostElement* he) {
  if (!he->el.cold) {
    he->el.cold = pool_new<ElementCold>(s.pool);
    he->hflags |= HostPooledCold;
  }
  return he->el.cold;
}

static void set_attrs(UiState& s, HostElement* he, const Attr* attrs, u32 n) {
  usize bytes = sizeof(Attr) * n;
  for (u32 i = 0; i < n; i++) bytes += attrs[i].name.len() + attrs[i].value.len();
  if (!bytes && !he->el.cold) return;
  ElementCold* c = host_cold(s, he);
  Attr* buf = c->attr_buf;
  if (bytes > c->attr_cap) {
    if (buf) s.pool.release(buf, c->attr_cap);
    c->attr_cap = (u32)Pool::capacity(bytes);
    buf = c->attr_buf = (Attr*)s.pool.alloc(c->attr_cap);
  }
  char* text = (char*)(buf + n);
  for (u32 i = 0; i < n; i++) {
    Attr& a = buf[i];
    copy_bytes(text, attrs[i].name.ptr, attrs[i].name.len());
    a.name = Str(text, attrs[i].name.len());
    text += attrs[i].name.len();
    copy_bytes(text, attrs[i].value.ptr, attrs[i].value.len());
    a.value = Str(text, attrs[i].value.len());
    text += attrs[i].value.len();
  }
  c->attrs = Slice<const Attr>(buf, n);
}

static void set_handlers(UiState& s, HostElement* he, const Handler* handlers, u32 n) {
  if (!n && !he->el.cold) return;
  ElementCold* c = host_cold(s, he);
  Handler* buf = c->handler_buf;
  if (n > c->handler_cap) {
    if (buf) s.pool.release(buf, sizeof(Handler) * c->handler_cap);
    c->handler_cap = (u32)(Pool::capacity(sizeof(Handler) * n) / sizeof(Handler));
    buf = c->handler_buf = (Handler*)s.pool.alloc(sizeof(Handler) * c->handler_cap);
  }
  if (n) memcpy((void*)buf, (const void*)handlers, sizeof(Handler) * n);
  c->handlers = Slice<const Handler>(buf, n);
}

// State bits the tree derives from attributes.
constexpr u32 kTreeState = StateDisabled | StateChecked | StateIndeterminate | StateReadOnly | StateRequired | StateOpen | StateInert;

static u32 derive_state(const Element* el) {
  u32 st = 0;
  for (const Attr& a : el->attrs()) {
    Str n = a.name;
    if (n.len() < 4 || n.len() > 13) continue;
    if (n == Str("disabled")) st |= StateDisabled;
    else if (n == Str("inert")) st |= StateInert;
    else if (n == Str("checked")) st |= StateChecked;
    else if (n == Str("indeterminate")) st |= StateIndeterminate;
    else if (n == Str("readonly")) st |= StateReadOnly;
    else if (n == Str("required")) st |= StateRequired;
    else if (n == Str("open")) st |= StateOpen;
  }
  return st;
}

static bool natively_focusable(const Element* el) {
  switch (el->tag) {
    case Tag::Button:
    case Tag::Input:
    case Tag::TextArea: return true;
    case Tag::A: return find_attr(el, "href") != nullptr;
    default: return false;
  }
}

static bool tree_text_control(const Element* el) { return el->tag == Tag::Input || el->tag == Tag::TextArea; }

// :placeholder-shown of a text control: it has a placeholder and an empty value. Returns whether
// the bit changed.
static bool tree_placeholder_state(Element* el) {
  bool shown = el->text.empty() && find_attr(el, "placeholder");
  if (((el->state & StatePlaceholderShown) != 0) == shown) return false;
  el->state ^= StatePlaceholderShown;
  return true;
}

// Brings the element up to date with its node and marks what changed. fresh: just created.
#if IW_DEBUG
static bool element_apply(UiState& s, HostElement* he, const ElementNode* n, bool fresh) {
#else
static void element_apply(UiState& s, HostElement* he, const ElementNode* n, bool fresh) {
#endif
  Element* el = &he->el;
  s.stats.touched++;
  u16 bits = 0;
  if (!str_eq(n->classes, el->classes)) {
    // A literal (Classes::hash) has static storage: kept as it is. Other strings live in the
    // render region: interned.
    Interned* old = he->cls;
    he->cls = n->classes.len() && !n->classes.hash ? intern(s, n->classes) : nullptr;
    el->classes = he->cls ? Classes(Str(he->cls->text(), he->cls->len)) : n->classes.hash ? n->classes : Classes();
    unintern(s, old);
    bits |= DirtyStyle;
  } else if (n->classes.hash && !el->classes.hash) {
    // The same text as a literal now: keep the literal (pointer compares and no hashing from now on).
    unintern(s, he->cls);
    he->cls = nullptr;
    el->classes = n->classes;
  }
  bool text_set = false;
  bool runs_changed = false;
  if ((n->flags & NodeColorRuns) || el->text_runs()) {
    auto runs = (n->flags & NodeColorRuns) ? static_cast<const RunTextNode*>(n)->runs : Slice<const text::ColorRun>{};
    TextRuns* r = el->text_runs();
    if ((r ? r->len : 0) != runs.len || (runs.len && memcmp(r->data(), runs.data, runs.len * sizeof(*runs.data)))) {
      bool layout = false, paint = false, lines = false;
      for (const text::ColorRun& run : runs) {
        layout |= text::detail::run_font(run) != 0;
        paint |= text::detail::run_paints(run);
        lines |= run.underline || run.strike;
      }
      // Runs that only paint keep the text's lines and shaping: compare what the fonts cover.
      if ((layout || (r && r->layout)) &&
          !text::detail::same_run_fonts(r ? Slice<const text::ColorRun>{r->data(), r->len} : Slice<const text::ColorRun>{}, runs))
        bits |= DirtyLayout;
      usize bytes = sizeof(TextRuns) + runs.len * sizeof(*runs.data);
      if (runs.len && (!r || r->bytes < bytes)) {
        if (r) s.pool.release(r, r->bytes);
        bytes = Pool::capacity(bytes);
        r = (TextRuns*)s.pool.alloc(bytes);
        host_cold(s, he)->control = r;
        r->bytes = (u32)bytes;
      }
      if (runs.len) memcpy(r->data(), runs.data, runs.len * sizeof(*runs.data));
      r->len = (u32)runs.len;
      r->layout = layout;
      r->paint = paint;
      r->lines = lines;
      bits |= DirtyPaint;
      runs_changed = true;
    }
  }
#if IW_DEBUG
  bool controlled_changed = !fresh && (((he->hflags & HostControlled) != 0) != ((n->flags & NodeValue) != 0));
#endif
  he->hflags = (u16)((n->flags & NodeValue) ? he->hflags | HostControlled : he->hflags & ~HostControlled);
  if (n->icon != el->icon) {
    el->icon = n->icon;
    bits |= DirtyPaint;
  }
  if (n->numeric || (el->cold && el->cold->numeric)) {
    auto*& data = host_cold(s, he)->numeric;
    if (!data) data = heap_new<NumericData>();
    u32 i = 0;
    for (auto* b = n->numeric; b; b = b->next, ++i) {
      if (i == data->values.len) data->values.push(b->value), bits |= DirtyStyle;
      else if (!(data->values[i] == b->value)) data->values[i] = b->value, bits |= DirtyStyle;
    }
    if (i != data->values.len) data->values.len = i, bits |= DirtyStyle;
  }
  bool attrs_changed = !attrs_equal(el->attrs(), n->attrs, n->attr_count);
  if (attrs_changed) {
    Element* focused = s.doc ? s.doc->focus : nullptr;
    bool was_password = focused == el && input_detail::password(el);
    u32 old_state = el->state;
    bool was_file = file_input_detail::matches(el);
    if (!fresh && el->parent) {
      Display d = el->style ? el->style->layout.display : Display::None;
      auto changed_span = [&](Str name) {
        return detail::table_attr_span(el->attrs(), name) !=
               detail::table_attr_span({n->attrs, n->attr_count}, name);
      };
      bool cell = d == Display::TableCell || el->tag == Tag::Td || el->tag == Tag::Th;
      if ((cell && (changed_span("colspan") || changed_span("rowspan"))) ||
          ((d == Display::TableColumn || d == Display::TableColumnGroup) && changed_span("span")))
        mark_dirty(el->parent, DirtyLayout);
      // List numbers: the parent of the items numbers them when it lays out (ol start and
      // reversed, li value). Example: <ol start="3"> becoming <ol start="5"> renumbers every item.
      if (IW_UNLIKELY(el->tag == Tag::Ol || el->tag == Tag::Li)) {
        auto changed_attr = [&](Str name) {
          Slice<const Attr> was = el->attrs(), now = {n->attrs, n->attr_count};
          const Attr *a = nullptr, *b = nullptr;
          for (u32 i = 0; i < was.len; i++)
            if (was[i].name == name) a = &was[i];
          for (u32 i = 0; i < now.len; i++)
            if (now[i].name == name) b = &now[i];
          return !a != !b || (a && a->value != b->value);
        };
        if (el->tag == Tag::Ol ? changed_attr("start") || changed_attr("reversed") : changed_attr("value"))
          mark_dirty(el->tag == Tag::Ol ? el : el->parent, DirtyLayout);
      }
    }
    set_attrs(s, he, n->attrs, n->attr_count);
    bool file = file_input_detail::matches(el);
    if (was_file && !file) file_input_detail::cancel(s.doc, el);
    if (!fresh && file && !was_file) {
      // Discard the editor, including undo history and preedit, before it can commit on blur.
      if (s.doc && s.doc->text_input) text_input_release(s.doc->text_input, el);
      if (!(n->flags & NodeValue) && el->text.len()) {
        set_text(s, he, {});
        text_set = true;
      }
      bits |= DirtyLayout | DirtyPaint;
    }
    bits |= DirtyStyle;
    // An Img's src, width and height are its natural size and pixels (ui/images.h).
    if (el->tag == Tag::Img) bits |= DirtyLayout | DirtyPaint;
    u32 st = derive_state(el);
    if ((el->state ^ st) & StateInert) dom_detail::hit_revision++;
    if ((el->state & kTreeState) != st) el->state = (el->state & ~kTreeState) | st;
    if (s.doc && (st & ~old_state & (StateDisabled | StateInert))) events_press_blocked(s.doc);
    if (focused == el && (was_password != input_detail::password(el) || ((old_state ^ st) & StateReadOnly)))
      input_detail::invalidate(s.doc);
    if (focused && ((old_state ^ st) & StateDisabled))
      for (Element* p = focused; p; p = p->parent)
        if (p == el) { input_detail::invalidate(s.doc); break; }
  }
  bool value = el->tag == Tag::Text || (n->flags & NodeValue) || (fresh && (n->flags & NodeDefaultValue));
  if (value) {
    Str shown = file_input_detail::shown_value(el, n->text);
    if (!str_eq(shown, el->text)) {
      set_text(s, he, shown);
      bits |= DirtyLayout | DirtyPaint | tree_text_style_mark(s, el);
      text_set = true;
    }
  }
  if (tree_text_control(el) && tree_placeholder_state(el)) bits |= DirtyStyle;
  if (text_set && tree_text_control(el) && s.ui->options.text_changed) {
    BuildScope build_scope(nullptr);
    s.ui->options.text_changed(el);
  }
  bool native = natively_focusable(el);
  i32 old_tab_index = el->tab_index;
  bool old_focusable = el->focusable;
  el->tab_index = (n->flags & NodeTabIndex) ? (n->tab_index_value < 0 ? -2 : n->tab_index_value) : (native ? 0 : -1);
  el->focusable = (n->flags & NodeFocusable) ? (n->flags & NodeFocusableOn) != 0 : ((n->flags & NodeTabIndex) || native);
  // The accessibility tree (while one exists) hears about changes to what it reports.
  u16 ax = 0;
  if (!fresh && ((bits & (DirtyStyle | DirtyLayout)) || old_tab_index != el->tab_index || old_focusable != el->focusable))
    ax = ax_mark(s, el, DirtyAccess);
#if IW_DEBUG
  bool same_handlers = fresh || handlers_equal(el->handlers(), n->handlers, n->handler_count);
#endif
  set_handlers(s, he, n->handlers, n->handler_count);
#if IW_DEBUG
  if (el->owner != n->owner && n->owner && el->class_set && el->class_set->unknown) {
    el->report_class_owner = true;
    bits |= DirtyStyle;
  }
#endif
  el->owner = n->owner;
  bool ref_changed = n->ref_handle.index != he->ref.index || n->ref_handle.gen != he->ref.gen;
  if (ref_changed) {
    he->bind_ref(nullptr);
    he->ref = n->ref_handle;
    if (he->ref.index) s.ref_queue.push(he);
  }
  if (fresh) {
    el->dirty |= DirtyStyle | DirtyLayout | DirtyPaint | ax_mark(s, el, DirtyAccess);
  } else if (bits || ax) {
    // Runs affect draw colors and glyph slant, not the text layout's line extents.
    // Do not suppress ink invalidation when the same render also replaces the text.
    if (bits && runs_changed && !(bits & DirtyLayout)) bits |= detail::kSamePaintInk;
    mark_dirty(el, bits | ax);
    if (bits) s.stats.changed++;
  }
#if IW_DEBUG
  return fresh || bits || ax || old_tab_index != el->tab_index || old_focusable != el->focusable ||
         controlled_changed || ref_changed || !same_handlers;
#endif
}

// Tells the document's owner (Document::on_destroy) that el goes away, while it is still
// attached: subtrees are notified children before parents, before anything is detached, so the
// hook can move hover to the surviving parent, clear focus-within on surviving ancestors and send
// leave events. Pointers left on el (no hook, or a hook that did not move them) are cleared.
static void element_notify(UiState& s, HostElement* he) {
  he->hflags |= HostRetiring;
  Document* d = s.doc;
  if (!d) return;
  Element* el = &he->el;
  EventRoute::forget(d, el);
  transient_detail::RowPool* rows = he->hflags & HostRecycle ? transient_detail::row_pool(d) : nullptr;
  if (rows) rows->notifying = el;
  if (d->on_destroy) {
    BuildScope build_scope(nullptr);
    d->on_destroy(el);
  }
  if (rows) {
    rows->notifying = nullptr;
    if (el->cold && !(he->hflags & HostPooledCold)) rows->pending[transient_detail::kRowCold]++;
    if (el->parent && (((HostElement*)el->parent)->hflags & HostRows)) rows->row_done(el->parent);
  }
  if (d->hover == el) d->hover = nullptr;
  if (d->active == el) d->active = nullptr;
  if (d->focus == el) {
    d->focus = nullptr;
    d->focus_visible = false;
  }
}

static void element_destroy(UiState& s, HostElement* he) {
  Element* el = &he->el;
  he->bind_ref(nullptr);
  he->ref = {};
  unintern(s, he->cls);
  he->cls = nullptr;
  if (he->text_buf) s.pool.release(he->text_buf, he->text_cap);
  if (ElementCold* c = el->cold) {
    if (TextRuns* r = el->text_runs()) { s.pool.release(r, r->bytes); c->control = nullptr; }
    if (c->attr_buf) s.pool.release(c->attr_buf, c->attr_cap);
    if (c->handler_buf) s.pool.release(c->handler_buf, sizeof(Handler) * c->handler_cap);
    c->attrs = {};
    c->handlers = {};
    c->attr_buf = nullptr;
    c->handler_buf = nullptr;
    c->attr_cap = c->handler_cap = 0;
    if (he->hflags & HostPooledCold) {
      el->cold = nullptr;
      pool_delete(s.pool, c);
    } else if (he->hflags & HostRecycle) {
      transient_detail::RowPool* rows = s.doc ? transient_detail::row_pool(s.doc) : nullptr;
      if (rows && rows->offer_cold(c)) el->cold = nullptr;
    }
  }
  he->text_buf = nullptr;
  el->classes = el->text = Str();
  he->hflags |= HostDead;
  s.dead_elements.push(he);
  s.elements--;
  s.stats.removed++;
}

static void flag_sync(UiState& s, HostElement* host) {
  if (!host || (host->hflags & HostSync)) return;
  host->hflags |= HostSync;
  s.sync.push(host);
}

// ------------------------------------------------------------------------------------------
// Components

static Component* component_new(UiState& s, AnyFn fn, const PropsType* type, const void* props, Region* source,
                                 Fiber* parent, HostElement* host) {
  Component* c = pool_new<Component>(s.pool);
  c->f.kind = FiberKind::Component;
  c->f.parent = parent;
  c->f.depth = parent ? parent->depth + 1 : 0;
  c->ui = s.ui;
  c->fn = fn;
  c->type = type;
  c->id = s.next_id++;
  if (type->size) {
    c->props = s.pool.alloc(type->size);
    type->copy(c->props, props);
  }
  c->props_source = source;
  region_addref(source);
  c->host = host;
  s.components++;
  return c;
}

static void component_destroy(UiState& s, Component* c) {
  c->cflags |= CompDead;  // state set by cleanups schedules nothing
#if IW_DEBUG
  if (s.trace) {
    s.trace->pending.remove(c->id);
    s.trace->sites.remove(c->id);
    s.trace->updated.remove(c);
  }
  unintern<&UiState::hook_files>(s, c->first_hook_file);
  c->first_hook_file = nullptr;
#endif
  for (u32 phase = 0; phase < 2; phase++) {
    HookKind kind = phase == 0 ? HookKind::LayoutEffect : HookKind::Effect;
    for (u32 i = 0; i < c->hook_count; i++) {
      HookSlot& h = c->hooks[i];
      if (h.kind != kind || !h.value) continue;
      EffectData* e = (EffectData*)h.value;
      e->queued = false;
      run_cleanup(s, e, h.handle);
    }
  }
  for (u32 i = 0; i < c->hook_count; i++) {
    hook_destroy_value(s, &c->hooks[i]);
#if IW_DEBUG
    unintern(s, c->hooks[i].diagnostic_file);
#endif
  }
  if (c->cflags & CompKeyedCaptures) {
    s.captures.find(c)->visited = 0;  // teardown mid-verify must still retire every keyed capture
    finish_keyed_captures(s, c);
  }
  s.hooks -= c->hook_count;
  if (c->hooks) s.pool.release(c->hooks, sizeof(HookSlot) * c->hook_cap);
  c->hooks = nullptr;
  c->hook_count = c->hook_cap = 0;
  region_release(s, c->region);
  region_release(s, c->props_source);
  c->region = c->props_source = nullptr;
  if (c->props) s.pool.release(c->props, c->type->size);
  c->props = nullptr;
  s.dead_components.push(c);
  s.components--;
}

#if IW_DEBUG
static DiffResult reconcile_children(UiState& s, Fiber* parent, Node* const* nodes, u32 n, HostElement* host);
#else
static void reconcile_children(UiState& s, Fiber* parent, Node* const* nodes, u32 n, HostElement* host);
#endif

#if IW_DEBUG
static void check_hook_sequence(UiState& s, Component* c) {
  if (c->warned_hook_order) return;
  if (c->has_signature) {
    // Independent sites can disappear without shifting any state. Only a missing additional
    // occurrence of the same scoped site changes the positional slots of a loop.
    for (u32 i = 0; i < c->hook_count; i++) {
      const HookSlot& h = c->hooks[i];
      if (h.repeated && h.epoch == c->renders - 1)
        s.first_hook_delta = min(s.first_hook_delta, h.render_order - 1);
    }
    // Ignore entering/leaving sites when comparing relative order. The first survivor
    // preceding a smaller old position is the start of the inversion in the new render.
    u32 least = ~0u;
    for (u32 i = s.previous_positions.len; i > 0; i--) {
      u32 pos = s.previous_positions[i - 1];
      if (!pos) continue;
      if (pos > least) s.first_hook_delta = min(s.first_hook_delta, i - 1);
      least = min(least, pos);
    }
    if (s.first_hook_delta != ~0u) {
      warn_hook_order(c, s.first_hook_delta, "first", c->first_hook_file ? c->first_hook_file->text() : nullptr, c->first_hook_line);
      return;
    }
  }
  c->has_signature = true;
}
#endif

static void render_component(UiState& s, Component* c) {
  Ui& ui = *s.ui;
#if IW_DEBUG
  c->cflags &= ~CompLastRenderRetried;
#endif
  for (u32 attempt = 0;; attempt++) {
#if IW_DEBUG
    if (RenderTrace* trace = s.trace) {
      RenderCause why;
      if (auto* cause = trace->pending.find(c->id)) {
        why = *cause;
        trace->pending.remove(c->id);
      }
      Str name = c->type->component_name;
      RenderEntry e{name.empty() ? Str("<dynamic>") : name, c->id, why.reason, trace->pass, why.hook, why.prop, why.byte, c->fn};
      if (auto* site = trace->sites.find(c->id)) e.site = *site;
      trace->writing.push(e);
      if (trace->highlight) trace->updated.set(c, true);
    }
#endif
    c->cflags &= ~CompDirty;
    c->renders++;
    Region* previous = c->region;
    c->region = region_begin(s, c->id, c->renders, c->props_source, c->last_bytes);
    if (previous) s.superseded.push(previous);
    s.rendering = c;
    s.hook_sites.clear();
#if IW_DEBUG
    c->region->creator = {c->fn, c->type, c->id};
    s.previous_positions.clear();
    s.first_hook_delta = ~0u;
#endif
    s.hook_cursor = 0;
    s.hook_scope = 0;
#if IW_DEBUG
    s.render_write = 0;
#endif
    Node* out = nullptr;
    {
      BuildScope scope(&ui);
      out = c->type->render(c->fn, c->props);
    }
    s.rendering = nullptr;
#if IW_DEBUG
    check_hook_sequence(s, c);
#endif
    region_end(s);
    c->last_bytes = c->region->used;
    end_hooks(s, c);
    s.stats.rendered++;
    if ((c->cflags & CompDirty) && attempt < 25) continue;  // state set during render: render again
#if IW_DEBUG
    if (c->hook_count)
      for (u32 i = c->pending_list_changes; i; i = s.list_changes[i - 1].next)
        report_list_change(s, s.list_changes[i - 1], c);
    c->pending_list_changes = 0;
#endif
    if (c->cflags & CompDirty) {
#if IW_DEBUG
      c->cflags |= CompLastRenderRetried;
      if (!(c->cflags & CompWarnedRenderRetry)) {
        c->cflags |= CompWarnedRenderRetry;
        String owner;
        append_hook_attribution(owner, c, s.render_write);
        log_info("ui: %s keeps scheduling updates while rendering (gave up after 25 retries); set state in an event handler or effect", owner.c_str());
      }
#else
      log_info("ui: component keeps setting state while rendering (gave up after 25 renders)");
#endif
    }
    // Child components to render are pushed by the reconciliation: in reverse, so the first one
    // renders first, above the marker that completes this component after its subtree.
    s.work.push(UiState::Work{c, true});
    u32 first = s.work.len;
    reconcile_children(s, &c->f, out ? &out : nullptr, out ? 1 : 0, c->host);
#if IW_DEBUG
    maybe_hint_children(&c->f);
#endif
    for (u32 i = first, j = s.work.len; i + 1 < j; i++, j--) swap(s.work[i], s.work[j - 1]);
    return;
  }
}

// A component node at an existing instance: memo check, then render when needed.
// Returns true when the component was scheduled to re-render, false when skipped.
static bool component_update(UiState& s, Component* c, const ComponentNode* n) {
#if IW_DEBUG
  bool retention_refresh = false;
  c->type = n->type;
  if (s.trace) {
    if (n->reserved) s.trace->sites.set(c->id, static_cast<const LocatedComponentNode*>(n)->site);
    else s.trace->sites.remove(c->id);
  }
  if (!c->f.keyed) c->list_creator = list_node_creator(s, n);
#endif
  const PropsType* t = c->type;
  bool same_children = c->child_count == n->child_count &&
                       (n->child_count == 0 || memcmp(c->children, n->children, sizeof(Node*) * n->child_count) == 0);
  if (!(c->cflags & CompDirty) && same_children && t->equal) {
    if (t->size == 0 || memcmp(c->props, n->props, t->size) == 0 ||
        (t->memo_equal_keeps_references && t->equal(c->props, n->props))) {
      // Equal bytes: the same pointers, kept alive through the new source as well (it holds or
      // pins whatever the parent's new render read to make them). The instance's last render
      // read only those, so it moves to the new source too: no old parent render stays alive.
      if (n->region != c->props_source) {
        region_addref(n->region);
        region_release(s, c->props_source);
        c->props_source = n->region;
        if (Region* r = c->region; r && r->source != n->region) {
          region_addref(n->region);
          region_release(s, r->source);
          r->source = n->region;
        }
      }
      c->children = n->children;
      s.stats.skipped++;
      return false;
    }
    if (!t->bytewise && !t->memo_equal_keeps_references && t->equal(c->props, n->props)) {
      // Equal by operator== with other bytes: keep the previous props and the region they point
      // into, for a bounded number of the creator's renders.
      Region* kept = c->props_source;
      if (kept && n->region && kept->owner == n->region->owner && n->region->gen - kept->gen <= kMaxPinnedGenerations) {
        s.stats.skipped++;
        return false;
      }
#if IW_DEBUG
      retention_refresh = true;
#endif
    }
  }
#if IW_DEBUG
  if (s.trace && !(c->cflags & CompDirty)) {
    RenderCause why{RenderReason::Parent};
    if (retention_refresh) why.reason = RenderReason::Forced;
    else if (same_children && t->equal) {
      why.reason = RenderReason::Props;
      for (u32 i = 0; i < t->size; ++i) {
        if (((const u8*)c->props)[i] == ((const u8*)n->props)[i]) continue;
        why.byte = (i32)i;
        if (t->prop_index) why.prop = t->prop_index(n->props, i, nullptr);
        break;
      }
    }
    s.trace->pending.set(c->id, why);
  }
#endif
  if (t->size) t->copy(c->props, n->props);
  c->children = n->children;
  c->child_count = n->child_count;
  if (n->region != c->props_source) {
    region_addref(n->region);
    region_release(s, c->props_source);
    c->props_source = n->region;
  }
  s.work.push(UiState::Work{c, false});
  return true;
}

// Renders c, then every component its reconciliation scheduled, depth first.
static void render_tree(UiState& s, Component* root) {
#if IW_DEBUG
  u32 changes_base = s.list_changes.len;
#endif
  u32 base = s.work.len;
  s.work.push(UiState::Work{root, false});
  while (s.work.len > base) {
    UiState::Work w = s.work.last();
    s.work.pop();
    if (w.complete) queue_effects(s, w.c);
    else if (!(w.c->cflags & CompDead)) render_component(s, w.c);
  }
#if IW_DEBUG
  s.list_changes.resize(changes_base);
#endif
}

// ------------------------------------------------------------------------------------------
// Reconciliation

static bool same_key(const Fiber* f, const Node* n) {
  bool keyed = (n->flags & NodeKeyed) != 0;
  return f->keyed == keyed && (!keyed || f->key == n->key_value);
}

static bool same_type(Fiber* f, const Node* n) {
  switch (n->kind) {
    case NodeKind::Element: return f->kind == FiberKind::Host && host_of(f)->el.tag == n->tag;
    case NodeKind::Component: return f->kind == FiberKind::Component && comp_of(f)->fn == ((const ComponentNode*)n)->fn;
    case NodeKind::Fragment: return f->kind == FiberKind::Fragment;
    case NodeKind::Provider:
      return f->kind == FiberKind::Provider && ((ProviderFiber*)f)->context == ((const ProviderNode*)n)->context;
    case NodeKind::Portal: return f->kind == FiberKind::Portal;
    case NodeKind::Once: return f->kind == FiberKind::Once && ((const OnceFiber*)f)->fn == ((const OnceNode*)n)->fn;
  }
  return false;
}

static void unmount_fiber(UiState& s, Fiber* f, bool detach);

// The overlay root is the top layer: a stacking context above everything the page paints (fixed,
// the largest z-index) with no height, so it covers nothing itself; what portals render paints
// above the page, later portals above earlier ones (ui/overlay.h builds layers on it).
constexpr Classes kTreeOverlayRootClasses = "fixed inset-x-0 top-0 h-0 z-[2147483647]";

static HostElement* overlay_element(UiState& s) {
  if (!s.overlay) {
    IW_CHECK(s.root);
    s.overlay = element_new(s, Tag::Div);
    s.overlay->el.classes = kTreeOverlayRootClasses;
    insert_child(&s.root->el, &s.overlay->el);
    mark_dirty(&s.overlay->el, s.overlay->el.dirty);
    mark_dirty(&s.root->el, DirtyStyle | DirtyLayout | ax_mark(s, &s.root->el, DirtyAccessKids));
  }
  return s.overlay;
}

static bool provider_set(UiState& s, ProviderFiber* p, const ProviderNode* n, bool fresh) {
  if (!fresh) {
    if (p->type == n->type && p->type->equal && p->type->equal(p->value, n->value)) return false;
    if (p->type != n->type) {
      s.pool.release(p->value, p->type->size ? p->type->size : 1);
      p->value = nullptr;
    }
  }
  p->type = n->type;
  if (!p->value) p->value = s.pool.alloc(p->type->size ? p->type->size : 1);
  memcpy(p->value, n->value, p->type->size);
  region_addref(n->region);
  region_release(s, p->value_region);
  p->value_region = n->region;
  if (!fresh)
    for (ContextUse* u = p->consumers; u; u = u->next) {
#if IW_DEBUG
      if (s.trace && !s.trace->pending.contains(u->comp->id)) s.trace->pending.set(u->comp->id, {RenderReason::Context});
#endif
      schedule(s, u->comp);
    }
  return true;
}

static Fiber* create_fiber(UiState& s, Node* node, Fiber* parent, HostElement* host) {
  Fiber* f = nullptr;
  switch (node->kind) {
    case NodeKind::Element: {
      HostElement* he = element_new(s, node->tag);
      if (host && (host->hflags & (HostRows | HostRecycle))) he->hflags |= HostRecycle;
      f = &he->f;
      f->parent = parent;
      f->depth = parent->depth + 1;
      element_apply(s, he, (const ElementNode*)node, true);
      reconcile_children(s, f, node->children, node->child_count, he);
      break;
    }
    case NodeKind::Component: {
      const ComponentNode* n = (const ComponentNode*)node;
      Component* c = component_new(s, n->fn, n->type, n->props, n->region, parent, host);
#if IW_DEBUG
      if (s.trace && n->reserved) s.trace->sites.set(c->id, static_cast<const LocatedComponentNode*>(n)->site);
#endif
      c->children = n->children;
      c->child_count = n->child_count;
      f = &c->f;
      f->keyed = (node->flags & NodeKeyed) != 0;
#if IW_DEBUG
      if (!f->keyed) c->list_creator = list_node_creator(s, n);
#endif
      f->key = node->key_value;
      s.work.push(UiState::Work{c, false});
      return f;
    }
    case NodeKind::Fragment: {
      FragmentFiber* fr = pool_new<FragmentFiber>(s.pool);
      f = &fr->f;
      f->kind = FiberKind::Fragment;
      f->parent = parent;
      f->depth = parent->depth + 1;
      reconcile_children(s, f, node->children, node->child_count, host);
      break;
    }
    case NodeKind::Provider: {
      ProviderFiber* p = pool_new<ProviderFiber>(s.pool);
      const ProviderNode* n = (const ProviderNode*)node;
      p->context = n->context;
      provider_set(s, p, n, true);
      f = &p->f;
      f->kind = FiberKind::Provider;
      f->parent = parent;
      f->depth = parent->depth + 1;
      reconcile_children(s, f, node->children, node->child_count, host);
      break;
    }
    case NodeKind::Portal: {
      PortalFiber* p = pool_new<PortalFiber>(s.pool);
      HostElement* layer = overlay_element(s);
      p->container = element_new(s, Tag::Div);
      p->container->el.owner = node->owner;
      p->container->content = &p->f;
      insert_child(&layer->el, &p->container->el);
      mark_dirty(&p->container->el, p->container->el.dirty);
      mark_dirty(&layer->el, DirtyStyle | DirtyLayout | ax_mark(s, &layer->el, DirtyAccessKids));
      f = &p->f;
      f->kind = FiberKind::Portal;
      f->parent = parent;
      f->depth = parent->depth + 1;
      reconcile_children(s, f, node->children, node->child_count, p->container);
      break;
    }
    case NodeKind::Once: {
      const OnceNode* n = (const OnceNode*)node;
      OnceFiber* of = pool_new<OnceFiber>(s.pool);
      f = &of->f;
      f->kind = FiberKind::Once;
      f->parent = parent;
      f->depth = parent->depth + 1;
      of->fn = n->fn;
      Component* owner = n->owner;
      if (!owner) {
        for (Fiber* p = parent; p; p = p->parent)
          if (p->kind == FiberKind::Component) { owner = comp_of(p); break; }
      }
      of->owner = owner;
#if IW_DEBUG
      of->site = n->site;
#endif
      of->region = region_begin(s, owner ? owner->id : 0, 1, nullptr, 0);
      Component* prev_rendering = s.rendering;
      bool prev_in_once = s.in_once;
      s.rendering = owner;
      s.in_once = true;
#if IW_DEBUG
      if (owner) of->region->creator = {owner->fn, owner->type, owner->id};
#endif
      Node* out = nullptr;
      {
        BuildScope build_scope(s.ui);
#if IW_DEBUG
        OnceScope scope(s.ui, owner, n->site);
#endif
        out = n->fn();
      }
      s.in_once = prev_in_once;
      s.rendering = prev_rendering;
      region_end(s);
      reconcile_children(s, f, out ? &out : nullptr, out ? 1 : 0, host);
      break;
    }
  }
  f->keyed = (node->flags & NodeKeyed) != 0;
  f->key = node->key_value;
  return f;
}

#if IW_DEBUG
static DiffResult update_fiber(UiState& s, Fiber* f, Node* node, HostElement* host) {
  switch (f->kind) {
    case FiberKind::Host: {
      HostElement* he = host_of(f);
      bool changed = element_apply(s, he, (const ElementNode*)node, false);
      DiffResult kids = reconcile_children(s, f, node->children, node->child_count, he);
      DiffResult res = {1 + kids.elements, !changed && kids.unchanged};
      if (!res.unchanged) maybe_hint_children(f);
      return res;
    }
    case FiberKind::Component: {
      bool rerendered = component_update(s, comp_of(f), (const ComponentNode*)node);
      return {0, !rerendered};
    }
    case FiberKind::Fragment: {
      f->explicit_list = (node->flags & kExplicitListFlag) != 0;
      DiffResult res = reconcile_children(s, f, node->children, node->child_count, host);
      if (!res.unchanged) maybe_hint_children(f);
      return res;
    }
    case FiberKind::Provider: {
      bool changed = provider_set(s, (ProviderFiber*)f, (const ProviderNode*)node, false);
      DiffResult kids = reconcile_children(s, f, node->children, node->child_count, host);
      DiffResult res = {kids.elements, !changed && kids.unchanged};
      if (!res.unchanged) maybe_hint_children(f);
      return res;
    }
    case FiberKind::Portal: {
      DiffResult res = reconcile_children(s, f, node->children, node->child_count, ((PortalFiber*)f)->container);
      if (!res.unchanged) maybe_hint_children(f);
      return res;
    }
    case FiberKind::Once:
      s.stats.skipped++;
      return {0, true};
  }
  return {};
}
#else
static void update_fiber(UiState& s, Fiber* f, Node* node, HostElement* host) {
  switch (f->kind) {
    case FiberKind::Host: {
      HostElement* he = host_of(f);
      element_apply(s, he, (const ElementNode*)node, false);
      reconcile_children(s, f, node->children, node->child_count, he);
      break;
    }
    case FiberKind::Component: component_update(s, comp_of(f), (const ComponentNode*)node); break;
    case FiberKind::Fragment:
      reconcile_children(s, f, node->children, node->child_count, host);
      break;
    case FiberKind::Provider:
      provider_set(s, (ProviderFiber*)f, (const ProviderNode*)node, false);
      reconcile_children(s, f, node->children, node->child_count, host);
      break;
    case FiberKind::Portal:
      reconcile_children(s, f, node->children, node->child_count, ((PortalFiber*)f)->container);
      break;
    case FiberKind::Once:
      s.stats.skipped++;
      break;
  }
}
#endif

#if IW_DEBUG
static bool list_slot_changed(Fiber* old, const Node* next) {
  return old && next && (!same_key(old, next) || !same_type(old, next));
}

static u32* check_list_changes(UiState& s, Fiber* parent, Node* const* nodes, u32 n) {
  if (!parent->reconciled_children) {
    parent->reconciled_children = true;
    return nullptr;
  }
  // Align by actual slot index, not by occupied-child ordinal. A new tail or a hole
  // is not a replacement. Explicit repeat/map also diagnoses changing unkeyed counts.
  Fiber* at = parent->child;
  bool candidate = false;
  for (u32 j = 0; j < n || at; j++) {
    if (j >= n) j = at->index;
    Fiber* old = at && at->index == j ? at : nullptr;
    if (old) at = old->sibling;
    const Node* next = j < n ? nodes[j] : nullptr;
    if (!(old && !old->keyed && old->kind == FiberKind::Component) &&
        !(next && !(next->flags & NodeKeyed) && next->kind == NodeKind::Component)) continue;
    if (list_slot_changed(old, next) || (parent->explicit_list && (!old || !next))) {
      candidate = true;
      break;
    }
  }
  if (!candidate) return nullptr;

  auto group_for = [&](ListOrigin key) -> UnkeyedGroup& {
    bool added;
    auto& group = s.list_groups.get_or_add(key, &added);
    if (added) s.list_origins.push(key);
    return group;
  };
  for (Fiber* f = parent->child; f; f = f->sibling) {
    if (f->keyed || f->kind != FiberKind::Component) continue;
    Component* row = comp_of(f);
    auto& total = group_for({row->fn, kAllListCreators});
    total.before++;
    if (row->hook_count) total.stateful = row;
    auto& part = group_for({row->fn, row->list_creator.id});
    part.creator = row->list_creator;
    part.before++;
    part.slot_changed |= f->index < n && list_slot_changed(f, nodes[f->index]);
  }
  at = parent->child;
  for (u32 j = 0; j < n; j++) {
    if (!nodes[j] || (nodes[j]->flags & NodeKeyed) || nodes[j]->kind != NodeKind::Component) continue;
    auto* node = static_cast<const ComponentNode*>(nodes[j]);
    group_for({node->fn, kAllListCreators}).after++;
    ListCreator creator = list_node_creator(s, node);
    auto& part = group_for({node->fn, creator.id});
    part.creator = creator;
    part.after++;
    while (at && at->index < j) at = at->sibling;
    part.slot_changed |= at && at->index == j && list_slot_changed(at, node);
  }

  bool pending = false;
  for (ListOrigin key : s.list_origins) {
    if (key.creator == kAllListCreators) continue;
    const auto& part = *s.list_groups.find(key);
    auto& total = *s.list_groups.find({key.fn, kAllListCreators});
    bool count_change = parent->explicit_list &&
        ((total.before > total.after && part.before > part.after) ||
         (total.after > total.before && part.after > part.before));
    if ((!part.slot_changed && !count_change) || s.reported_list_creators.contains(part.creator.fn)) continue;
    ListChange change{part.creator, total.pending};
    if (total.stateful) report_list_change(s, change, total.stateful);
    else if (total.after) {
      // The contributor need not own the row that will reveal hook state. Share the
      // contributor records with every scheduled row of this type, by index across renders.
      s.list_changes.push(change);
      total.pending = s.list_changes.len;
      pending = true;
    }
  }
  u32* check = pending ? arena_array<u32>(scratch(), n) : nullptr;
  if (check) for (u32 j = 0; j < n; j++) {
    check[j] = 0;
    if (!nodes[j] || (nodes[j]->flags & NodeKeyed) || nodes[j]->kind != NodeKind::Component) continue;
    AnyFn fn = static_cast<const ComponentNode*>(nodes[j])->fn;
    check[j] = s.list_groups.find({fn, kAllListCreators})->pending;
  }
  for (ListOrigin key : s.list_origins) s.list_groups.remove(key);
  s.list_origins.clear();
  return check;
}
#endif

// Matches nodes to the parent's child fibers (same key and type: update; otherwise create, and
// unmount what is left), relinks the fibers in node order and flags the DOM parent for a sync
// when fibers were added or reordered (removals detach right away).
#if IW_DEBUG
static DiffResult reconcile_children(UiState& s, Fiber* parent, Node* const* nodes, u32 n, HostElement* host) {
#else
static void reconcile_children(UiState& s, Fiber* parent, Node* const* nodes, u32 n, HostElement* host) {
#endif
  Fiber* old = parent->child;
  Fiber* head = nullptr;
  Fiber* tail = nullptr;
  bool order_changed = false;
  auto append = [&](Fiber* f, u32 i) {
    f->parent = parent;
    f->index = i;
    f->sibling = nullptr;
    (tail ? tail->sibling : head) = f;
    tail = f;
  };
#if IW_DEBUG
  DiffResult total = {0, true};
  auto record_child_diff = [&](Fiber* f, DiffResult d) {
    total.elements += d.elements;
    if (!d.unchanged) total.unchanged = false;
    if (d.unchanged && d.elements > 0) {
      if (f->unchanged_diffs < 255) f->unchanged_diffs++;
      f->diff_elements = d.elements;
    } else {
      f->unchanged_diffs = 0;
      f->diff_elements = 0;
    }
  };
  for (u32 j = 0; j < n; j++)
    if (nodes[j]) check_node(s, nodes[j]);
  ArenaScope list_scope(scratch());
  u32* check = check_list_changes(s, parent, nodes, n);
  u32 work_start = s.work.len;
#endif
  u32 i = 0;
  // Same keys in the same order (unkeyed: in the same slots): the common case. Holes (null
  // nodes) keep their slots and consume no fiber.
  for (; old && i < n; i++) {
    Node* node = nodes[i];
    if (!node) {
      if (!old->keyed && old->index == i) break;  // the child of this slot went away
      continue;
    }
    if (!same_key(old, node) || (!old->keyed && old->index != i)) break;
    Fiber* next = old->sibling;
    if (same_type(old, node)) {
#if IW_DEBUG
      record_child_diff(old, update_fiber(s, old, node, host));
#else
      update_fiber(s, old, node, host);
#endif
      append(old, i);
    } else {
      unmount_fiber(s, old, true);
      append(create_fiber(s, node, parent, host), i);
      order_changed = true;
#if IW_DEBUG
      total.unchanged = false;
#endif
    }
    old = next;
  }
  if (i == n) {
    while (old) {
      Fiber* next = old->sibling;
      unmount_fiber(s, old, true);
#if IW_DEBUG
      total.unchanged = false;
#endif
      old = next;
    }
  } else if (!old) {
    for (; i < n; i++) {
      if (!nodes[i]) continue;
      append(create_fiber(s, nodes[i], parent, host), i);
      order_changed = true;
#if IW_DEBUG
      total.unchanged = false;
#endif
    }
  } else {
    // General case: keyed nodes match by key wherever the fiber was, unkeyed ones by slot. Short
    // lists scan; long ones use the shared maps, which are emptied key by key afterwards (never
    // cleared whole: a map a huge list grew once must not cost its capacity on later reconciles).
    ArenaScope scope(scratch());
    u32 rest = 0;
    for (Fiber* f = old; f; f = f->sibling) rest++;
    Fiber** olds = arena_array<Fiber*>(scratch(), rest);
    u32 k = 0;
    for (Fiber* f = old; f; f = f->sibling, k++) olds[k] = f;
    bool hashed = rest > 16;
    if (hashed)
      for (u32 j = 0; j < rest; j++) (olds[j]->keyed ? s.keyed : s.unkeyed).set(olds[j]->keyed ? olds[j]->key : (u64)olds[j]->index, j);
    u32 count = n - i;
    Fiber** match = arena_array<Fiber*>(scratch(), count);
    for (u32 j = 0; j < count; j++) {
      Node* node = nodes[i + j];
      match[j] = nullptr;
      if (!node) continue;
      bool keyed = (node->flags & NodeKeyed) != 0;
      u64 want = keyed ? node->key_value : (u64)(i + j);
      u32 at = ~0u;
      if (hashed) {
        if (u32* p = (keyed ? s.keyed : s.unkeyed).find(want)) at = *p;
      } else {
        for (u32 x = 0; x < rest && at == ~0u; x++)
          if (olds[x] && olds[x]->keyed == keyed && (keyed ? olds[x]->key : (u64)olds[x]->index) == want) at = x;
      }
      if (at != ~0u && olds[at] && same_type(olds[at], node)) {
        match[j] = olds[at];
        olds[at] = nullptr;
      }
    }
    if (hashed)
      for (Fiber* f = old; f; f = f->sibling) (f->keyed ? s.keyed : s.unkeyed).remove(f->keyed ? f->key : (u64)f->index);
    for (u32 j = 0; j < rest; j++)
      if (olds[j]) {
        unmount_fiber(s, olds[j], true);
#if IW_DEBUG
        total.unchanged = false;
#endif
      }
    u32 last = 0;
    for (u32 j = 0; j < count; j++) {
      Node* node = nodes[i + j];
      if (!node) continue;
      Fiber* f = match[j];
      if (f) {
        if (f->index < last) order_changed = true;
        last = f->index;
#if IW_DEBUG
        record_child_diff(f, update_fiber(s, f, node, host));
#else
        update_fiber(s, f, node, host);
#endif
        append(f, i + j);
      } else {
        append(create_fiber(s, node, parent, host), i + j);
        order_changed = true;
#if IW_DEBUG
        total.unchanged = false;
#endif
      }
    }
  }
  parent->child = head;
#if IW_DEBUG
  if (order_changed) total.unchanged = false;
  // New rows (including an empty list growing) have not run their hooks yet. Check only
  // immediate children already scheduled to render, never force a render to inspect them.
  if (check) for (u32 j = work_start; j < s.work.len; j++) {
    Component* row = s.work[j].c;
    if (row->f.parent == parent) row->pending_list_changes = check[row->f.index];
  }
#endif
  if (order_changed) flag_sync(s, host);
#if IW_DEBUG
  return total;
#endif
}

static void destroy_fiber(UiState& s, Fiber* f) {
  switch (f->kind) {
    case FiberKind::Host: element_destroy(s, host_of(f)); break;
    case FiberKind::Component: component_destroy(s, comp_of(f)); break;
    case FiberKind::Fragment: pool_delete(s.pool, (FragmentFiber*)f); break;
    case FiberKind::Provider: {
      ProviderFiber* p = (ProviderFiber*)f;
      while (p->consumers) p->consumers->unlink();
      s.pool.release(p->value, p->type->size ? p->type->size : 1);
      region_release(s, p->value_region);
      pool_delete(s.pool, p);
      break;
    }
    case FiberKind::Portal: {
      PortalFiber* p = (PortalFiber*)f;
      Element* box = &p->container->el;
      if (box->parent) {
        Element* layer = box->parent;
        remove_child(box);
        mark_dirty(layer, DirtyStyle | DirtyLayout | DirtyPaint | ax_mark(s, layer, DirtyAccessKids));
      }
      element_destroy(s, p->container);
      pool_delete(s.pool, p);
      break;
    }
    case FiberKind::Once: {
      OnceFiber* of = (OnceFiber*)f;
      region_release(s, of->region);
      pool_delete(s.pool, of);
      break;
    }
  }
}

// Visits f's subtree children before parents, from an explicit stack (depth costs no machine
// stack). A fiber's children are read before it is visited, so visit may free it.
template<typename F> static void post_order(UiState& s, Fiber* f, F&& visit) {
  Array<UiState::Unmount>& items = s.unmount_items;
  u32 bottom = items.len;
  items.push(UiState::Unmount{f, false});
  while (items.len > bottom) {
    UiState::Unmount& top = items.last();
    Fiber* g = top.f;
    if (!top.expanded) {
      top.expanded = true;
      u32 first = items.len;
      for (Fiber* c = g->child; c; c = c->sibling) items.push(UiState::Unmount{c, false});
      for (u32 i = first, j = items.len; i + 1 < j; i++, j--) swap(items[i], items[j - 1]);
    } else {
      items.pop();
      visit(g);
    }
  }
}

// After f's elements were notified: the blocks flagged elements gave back that no row took came
// from the cells of a row that stays (a grid's line that a filter thins: its cards go, the line
// stays), and count as that row's, the topmost flagged host below the column. Walks up only when
// something was given back, and stops at the column or at the first host that does not recycle.
static void row_cells_went(UiState& s, Fiber* f) {
  transient_detail::RowPool* rows = transient_detail::row_pool(s.doc);
  if (!rows || !rows->any_pending()) return;
  const Element* row = nullptr;
  for (Fiber* p = f->parent; p; p = p->parent) {
    if (p->kind == FiberKind::Portal) return;  // its elements live in its container, which does not recycle
    if (p->kind != FiberKind::Host) continue;
    HostElement* h = host_of(p);
    if (h->hflags & HostRows) {
      if (row) rows->cells_went(&h->el, row);
      return;
    }
    if (!(h->hflags & HostRecycle)) return;
    row = &h->el;
  }
}

// Unmounts f and its subtree: tells the document about every element going away while all are
// attached (children before parents), detaches the subtree's topmost elements from their parents
// (when detach), then destroys every fiber, children before parents (effect cleanups run in that
// order).
static void unmount_fiber(UiState& s, Fiber* f, bool detach) {
  BuildScope build_scope(nullptr);
  if (s.doc && s.doc->on_destroy) {
    post_order(s, f, [&](Fiber* g) {
      if (g->kind == FiberKind::Host) element_notify(s, host_of(g));
      else if (g->kind == FiberKind::Portal) element_notify(s, ((PortalFiber*)g)->container);
    });
    row_cells_went(s, f);
  }
  Array<Fiber*>& stack = s.unmount_stack;
  u32 base = stack.len;
  if (detach) {
    stack.push(f);
    while (stack.len > base) {
      Fiber* g = stack.last();
      stack.pop();
      if (g->kind == FiberKind::Host) {
        HostElement* he = host_of(g);
        if (Element* p = he->el.parent) {
          remove_child(&he->el);
          mark_dirty(p, DirtyStyle | DirtyLayout | DirtyPaint | ax_mark(s, p, DirtyAccessKids));
        }
      } else if (g->kind != FiberKind::Portal) {  // a portal's elements live in its container
        for (Fiber* c = g->child; c; c = c->sibling) stack.push(c);
      }
    }
  }
  post_order(s, f, [&](Fiber* g) {
    if (!(s.doc && s.doc->on_destroy)) {  // no hook: only forget pointers into the subtree
      if (g->kind == FiberKind::Host) element_notify(s, host_of(g));
      else if (g->kind == FiberKind::Portal) element_notify(s, ((PortalFiber*)g)->container);
    }
    destroy_fiber(s, g);
  });
  // What no row took counts for no row (with no hook: the cells of a row that stays).
  if (transient_detail::RowPool* rows = s.doc ? transient_detail::row_pool(s.doc) : nullptr)
    for (u32& n : rows->pending) n = 0;
}

// ------------------------------------------------------------------------------------------
// Commit: DOM child order

static u32 count_hosts(Fiber* f) {
  u32 n = 0;
  for (; f; f = f->sibling) {
    if (f->kind == FiberKind::Host) n++;
    else if (f->kind != FiberKind::Portal) n += count_hosts(f->child);
  }
  return n;
}

static void collect_hosts(Fiber* f, HostElement** out, u32* k) {
  for (; f; f = f->sibling) {
    if (f->kind == FiberKind::Host) out[(*k)++] = host_of(f);
    else if (f->kind != FiberKind::Portal) collect_hosts(f->child, out, k);
  }
}

// Orders host's DOM children like its host fibers with the fewest moves: elements on a longest
// increasing subsequence of current positions stay, the others move; new elements are inserted.
static void sync_host(UiState& s, HostElement* host) {
  host->hflags &= ~HostSync;
  Element* parent = &host->el;
  ArenaScope scope(scratch());
  Fiber* first = (host->content ? host->content : &host->f)->child;
  u32 n = count_hosts(first);
  HostElement** want = arena_array<HostElement*>(scratch(), n ? n : 1);
  u32 k = 0;
  collect_hosts(first, want, &k);
  Element* end = host == s.root && s.overlay ? &s.overlay->el : nullptr;  // children from `end` on are not ours

  u32 a = 0;
  Element* cur = parent->first;
  while (a < n && cur && cur != end && cur == &want[a]->el) {
    cur = cur->next;
    a++;
  }
  u32 b = n;
  Element* back = end ? end->prev : parent->last;
  while (b > a && back && back == &want[b - 1]->el) {
    back = back->prev;
    b--;
  }
  if (a == b) return;  // only removals, already applied

  // Positions of the attached middle elements, then a longest increasing subsequence.
  u32 pos = 0;
  for (Element* e = cur; e && e != end; e = e->next) ((HostElement*)e)->dom_pos = pos++;
  u32 m = b - a;
  u32* tails = arena_array<u32>(scratch(), m);  // indexes (into the middle) of the smallest tails
  u32* prev = arena_array<u32>(scratch(), m);
  u32 len = 0;
  for (u32 j = 0; j < m; j++) {
    HostElement* he = want[a + j];
    he->hflags &= ~HostLis;
    if (he->el.parent != parent) continue;
    u32 p = he->dom_pos;
    u32 lo = 0, hi = len;
    while (lo < hi) {
      u32 mid = (lo + hi) / 2;
      if (want[a + tails[mid]]->dom_pos < p) lo = mid + 1;
      else hi = mid;
    }
    prev[j] = lo ? tails[lo - 1] : ~0u;
    tails[lo] = j;
    if (lo == len) len++;
  }
  for (u32 j = len ? tails[len - 1] : ~0u; j != ~0u; j = prev[j]) want[a + j]->hflags |= HostLis;

  Element* next = b < n ? &want[b]->el : end;
  bool changed = false;
  for (u32 j = b; j-- > a;) {
    HostElement* he = want[j];
    Element* el = &he->el;
    if (he->hflags & HostLis) {
      he->hflags &= ~HostLis;
      next = el;
      continue;
    }
    if (el->parent == parent) {
      remove_child(el);
      s.stats.moved++;
    }
    insert_child(parent, el, next);
    s.stats.inserted++;
    mark_dirty(el, el->dirty);  // carries the element's (and its subtree's) dirt to the ancestors
    changed = true;
    next = el;
  }
  // Structural selectors (first:, last:, odd:, has-[...]) depend on the children: style too.
  if (changed) mark_dirty(parent, DirtyStyle | DirtyLayout | ax_mark(s, parent, DirtyAccessKids));
}

// The cells rows that stay lost in the render round count as those rows' (ui/row_pool_internal.h).
static void flush_row_cells(UiState& s) {
  if (transient_detail::RowPool* rows = s.doc ? transient_detail::row_pool(s.doc) : nullptr) rows->flush_cells();
}

static void finish_pass(UiState& s) {
  flush_row_cells(s);  // before the dead elements (a row, a column) are freed
  for (u32 i = 0; i < s.sync.len; i++)
    if (!(s.sync[i]->hflags & HostDead)) sync_host(s, s.sync[i]);
  s.sync.clear();
  for (HostElement* he : s.ref_queue)
    if (!(he->hflags & HostDead)) he->bind_ref(&s);
  s.ref_queue.clear();
  for (Region* r : s.superseded) region_release(s, r);
  s.superseded.clear();
  for (Component* c : s.dead_components) pool_delete(s.pool, c);
  s.dead_components.clear();
  for (HostElement* he : s.dead_elements) pool_delete(s.pool, he);
  s.dead_elements.clear();
}

static void sort_by_depth(Component** a, u32 n) {
  if (n <= 32) {
    for (u32 i = 1; i < n; i++) {
      Component* c = a[i];
      u32 j = i;
      for (; j > 0 && a[j - 1]->f.depth > c->f.depth; j--) a[j] = a[j - 1];
      a[j] = c;
    }
    return;
  }
  ArenaScope scope(scratch());
  Component** tmp = arena_array<Component*>(scratch(), n);
  for (u32 width = 1; width < n; width *= 2) {
    for (u32 lo = 0; lo < n; lo += 2 * width) {
      u32 mid = min(lo + width, n), hi = min(lo + 2 * width, n);
      u32 x = lo, y = mid, o = lo;
      while (x < mid && y < hi) tmp[o++] = a[y]->f.depth < a[x]->f.depth ? a[y++] : a[x++];
      while (x < mid) tmp[o++] = a[x++];
      while (y < hi) tmp[o++] = a[y++];
    }
    memcpy(a, tmp, sizeof(Component*) * n);
  }
}

// ------------------------------------------------------------------------------------------
// Purity check

// Set while verify compares a child's props or children: detail::same_view then compares text.
// Verify replays every component with its committed props, so it reads what they view anyway.
static bool g_verify_compare = false;

bool verify_same_text(Str a, Str b) { return g_verify_compare && a == b; }

static void verify_note(UiState& s, const char* what, const char* detail) {
  s.verify_ok = false;
  if (!s.verify_report) return;
  const char* name = s.rendering ? s.rendering->type->name() : "?";
  s.verify_report->appendf("%s: %s%s%s\n", name, what, detail ? ": " : "", detail ? detail : "");
}

static bool verify_node(UiState& s, const Node* node, Fiber* f);

static bool verify_list(UiState& s, Node* const* nodes, u32 n, Fiber* first) {
  const u32 generation = s.generation;
  Fiber* f = first;
  for (u32 i = 0; i < n; i++) {
    if (!nodes[i]) continue;
    if (!f || !verify_node(s, nodes[i], f)) {
      if (!f) verify_note(s, "output structure differs (more children)");
      return false;
    }
    if (s.released || s.generation != generation) return false;
    f = f->sibling;
  }
  if (f) verify_note(s, "output structure differs (fewer children)");
  return f == nullptr;
}

// Compares two descriptions (children handed to a component, then and now).
static bool verify_same_nodes(const Node* a, const Node* b) {
  if (a == b) return true;
  if (!a || !b) return false;
  if (a->kind != b->kind || a->tag != b->tag || a->key_value != b->key_value || a->child_count != b->child_count ||
      (a->flags & NodeKeyed) != (b->flags & NodeKeyed))
    return false;
  if (a->kind == NodeKind::Element) {
    const ElementNode* x = (const ElementNode*)a;
    const ElementNode* y = (const ElementNode*)b;
    if (!str_eq(x->classes, y->classes) || !str_eq(x->text, y->text) || x->icon != y->icon ||
        x->attr_count != y->attr_count)
      return false;
    for (u32 i = 0; i < x->attr_count; i++)
      if (!str_eq(x->attrs[i].name, y->attrs[i].name) || !str_eq(x->attrs[i].value, y->attrs[i].value)) return false;
    auto* a_num = x->numeric;
    auto* b_num = y->numeric;
    for (; a_num && b_num; a_num = a_num->next, b_num = b_num->next)
      if (!(a_num->value == b_num->value)) return false;
    if (a_num || b_num) return false;
  } else if (a->kind == NodeKind::Component) {
    const ComponentNode* x = (const ComponentNode*)a;
    const ComponentNode* y = (const ComponentNode*)b;
    if (x->fn != y->fn) return false;
    if (!x->type->bytewise && x->type->equal && x->type->size && !x->type->equal(x->props, y->props)) return false;
  } else if (a->kind == NodeKind::Once) {
    if (((const OnceNode*)a)->fn != ((const OnceNode*)b)->fn) return false;
  }
  for (u32 i = 0; i < a->child_count; i++)
    if (!verify_same_nodes(a->children[i], b->children[i])) return false;
  return true;
}

static bool verify_node(UiState& s, const Node* node, Fiber* f) {
  if (!same_key(f, node) || !same_type(f, node)) {
    verify_note(s, "output structure differs (element type, component or key)");
    return false;
  }
  switch (f->kind) {
    case FiberKind::Host: {
      const ElementNode* n = (const ElementNode*)node;
      const Element* el = &host_of(f)->el;
      const char* what = nullptr;
      if (!str_eq(n->classes, el->classes)) what = "classes differ";
      else if ((el->tag == Tag::Text || (n->flags & NodeValue)) &&
               !str_eq(file_input_detail::shown_value(el, n->text), el->text)) what = "text differs";
      else if (n->icon != el->icon) what = "icon differs";
      else if (!attrs_equal(el->attrs(), n->attrs, n->attr_count)) what = "attributes differ";
      else if (n->handler_count != el->handlers().len) what = "handlers differ";
      if (!what && (n->numeric || (el->cold && el->cold->numeric))) {
        const auto* data = el->cold ? el->cold->numeric : nullptr;
        auto* binding = n->numeric;
        u32 i = 0;
        while (binding && data && i < data->values.len && binding->value == data->values[i]) {
          binding = binding->next;
          ++i;
        }
        if (binding || (data && i != data->values.len)) what = "numeric style values differ";
      }
      if (what) {
        verify_note(s, what, el->tag == Tag::Text ? el->text.ptr : nullptr);
        return false;
      }
      return verify_list(s, node->children, node->child_count, f->child);
    }
    case FiberKind::Component: {
      const ComponentNode* n = (const ComponentNode*)node;
      Component* c = comp_of(f);
      // Bytes of fresh props differ whenever they point into the new region: compare with
      // operator== only, where detail::same_view compares text. The child itself is checked on
      // its own.
      g_verify_compare = true;
      const char* what = nullptr;
      if (!c->type->bytewise && c->type->equal && c->type->size && !c->type->equal(c->props, n->props))
        what = "props of a child differ";
      else if (c->child_count != n->child_count)
        what = "children of a child differ";
      for (u32 i = 0; !what && i < n->child_count; i++)
        if (!verify_same_nodes(c->children[i], n->children[i])) what = "children of a child differ";
      g_verify_compare = false;
      if (what) {
        verify_note(s, what);
        return false;
      }
      return true;
    }
    case FiberKind::Provider: {
      const ProviderNode* n = (const ProviderNode*)node;
      ProviderFiber* p = (ProviderFiber*)f;
      if (p->type->equal && !p->type->equal(p->value, n->value)) {
        verify_note(s, "provided context value differs");
        return false;
      }
      return verify_list(s, node->children, node->child_count, f->child);
    }
    case FiberKind::Fragment:
    case FiberKind::Portal: return verify_list(s, node->children, node->child_count, f->child);
    case FiberKind::Once: {
      const OnceNode* n = (const OnceNode*)node;
      OnceFiber* of = (OnceFiber*)f;
      const u32 generation = s.generation;
      Region* r = region_begin(s, of->owner ? of->owner->id : 0, 1, nullptr, of->region ? of->region->used : 0);
      Component* prev_rendering = s.rendering;
      bool prev_in_once = s.in_once;
      s.rendering = of->owner;
      s.in_once = true;
      Node* out = nullptr;
      {
        BuildScope build_scope(s.ui);
#if IW_DEBUG
        OnceScope scope(s.ui, of->owner, n->site);
#endif
        out = n->fn();
      }
      s.in_once = prev_in_once;
      region_end(s);
      bool ok = false;
      if (!s.released && s.generation == generation) {
        s.rendering = prev_rendering;
        ok = verify_list(s, out ? &out : nullptr, out ? 1 : 0, f->child);
      } else {
        s.rendering = nullptr;
      }
      region_release(s, r);
      return ok;
    }
  }
  return true;
}

static void verify_component(UiState& s, Component* c) {
  Ui& ui = *s.ui;
  const u32 generation = s.generation;
  Region* r = region_begin(s, c->id, c->renders, c->props_source, c->last_bytes);
  s.rendering = c;
  s.hook_sites.clear();
  s.hook_cursor = 0;
  s.hook_scope = 0;
  Node* out = nullptr;
  {
    BuildScope scope(&ui);
    out = c->type->render(c->fn, c->props);
  }
  region_end(s);
  if (!s.released && s.generation == generation) {
    if (c->cflags & CompKeyedCaptures) s.captures.find(c)->visited = 0;  // replay never retires captures
    bool ok = verify_list(s, out ? &out : nullptr, out ? 1 : 0, c->f.child);
    if (!s.released && s.generation == generation) {
      if (!ok && s.verify_report) s.verify_report->appendf("  (in %s)\n", c->type->name());
      if (c->cflags & CompKeyedCaptures) s.captures.find(c)->visited = 0;
    }
  }
  s.rendering = nullptr;
  clear_verify_slots(s);
  region_release(s, r);
}

static void verify_fibers(UiState& s, Fiber* root) {
  const u32 generation = s.generation;
  Array<Fiber*>& stack = s.walk_stack;
  u32 base = stack.len;
  stack.push(root);
  while (stack.len > base && !s.released && s.generation == generation) {
    Fiber* f = stack.last();
    stack.pop();
    if (f->kind == FiberKind::Component) {
      verify_component(s, comp_of(f));
      if (s.released || s.generation != generation) break;
    }
    for (Fiber* c = f->child; c; c = c->sibling) stack.push(c);
  }
  if (s.released || s.generation != generation) stack.resize(base);
}

}  // namespace detail

using namespace detail;

void transient_detail::register_rows(Element* column) {
  HostElement* col = (HostElement*)column;
  col->hflags |= HostRows;
  Fiber* root = &col->f;
  for (Fiber* g = root->child; g;) {
    if (g->kind == FiberKind::Host) host_of(g)->hflags |= HostRecycle;
    if (g->kind != FiberKind::Portal && g->child) {
      g = g->child;
      continue;
    }
    while (g != root && !g->sibling) g = g->parent;
    g = g == root ? nullptr : g->sibling;
  }
}

// Components render host elements, the elements with an owner (context_at).
bool transient_detail::recycles(const Element* el) {
  return el && el->owner && (((const HostElement*)el)->hflags & HostRecycle);
}

ElementCold* detail::new_cold_block(Element* el) {
  if (transient_detail::recycles(el)) {
#if IW_DEBUG
    check_element_thread(el, "Element::cold_block");  // the pool is the UI thread's
#endif
    Document* doc = el->owner->ui->document();
    transient_detail::RowPool* rows = doc ? transient_detail::row_pool(doc) : nullptr;
    if (rows && rows->colds.count) return IW_NEW(rows->colds.pop()) ElementCold();
  }
  return heap_new<ElementCold>();
}

// ------------------------------------------------------------------------------------------
// Node building

// Every node starts here: allocated in the current render, stamped with it (debug).
template<typename T> static T* node_new(Ui& ui) {
  T* n = IW_NEW(detail::alloc_in<T>(ui, 1)) T();
  n->owner = ui.s_->rendering;
#if IW_DEBUG
  n->serial = ui.s_->region ? ui.s_->region->serial : 0;
#endif
  return n;
}

static Str copy_str_in(Ui& ui, Str s) {
  if (!s.len()) return {};
  char* p = (char*)ui.alloc_bytes(s.len(), 1);
  memcpy(p, s.ptr, s.len());
  return Str(p, s.len());
}

ElementNode* detail::new_element(Ui& ui, Tag tag, Classes classes) {
  ElementNode* n = node_new<ElementNode>(ui);
  n->tag = tag;
  n->classes = classes;
  return n;
}

Node* detail::new_fragment(Ui& ui, Node* const* children, u32 count) {
  Node* n = node_new<Node>(ui);
  n->kind = NodeKind::Fragment;
  n->children = children;
  n->child_count = count;
  return n;
}

void detail::add_child(Ui&, Node** out, u32& k, Node* n) { out[k++] = n; }

void detail::add_child(Ui& ui, Node** out, u32& k, Str s) {
  if (s.empty()) {
    out[k++] = nullptr;
    return;
  }
  ElementNode* n = new_element(ui, Tag::Text, Str());
  n->text = s;
  out[k++] = n;
}

void detail::add_child(Ui& ui, Node** out, u32& k, const String& s) { add_child(ui, out, k, copy_str_in(ui, s.str())); }

void detail::add_child(Ui& ui, Node** out, u32& k, Slice<Node* const> list) {
  out[k++] = list.len ? new_fragment(ui, list.data, (u32)list.len) : nullptr;
}

static Node* make_text(Ui& ui, Classes classes, Str text) {
  ElementNode* n = detail::new_element(ui, Tag::Text, classes);
  n->text = text;
  return n;
}

Node* txt(Classes classes, Str text) { return make_text(active_ui("txt"), classes, text); }

Node* icon(Classes classes, u32 icon_id) {
  ElementNode* n = detail::new_element(active_ui("icon"), Tag::Icon, classes);
  n->icon = icon_id;
  return n;
}

Node* txt(Classes classes, Str value, Slice<const text::ColorRun> runs) {
  Ui& ui = active_ui("txt");
  if (!runs.len) return make_text(ui, classes, value);
  auto* owned = detail::alloc_in<text::ColorRun>(ui, runs.len);
  memcpy(owned, runs.data, runs.len * sizeof(*owned));
  return detail::text_owned_runs(ui, classes, value, {owned, runs.len});
}

Node* detail::text_owned_runs(Ui& ui, Classes classes, Str value, Slice<const text::ColorRun> runs) {
#if IW_DEBUG
  for (u32 i = 0; i < runs.len; i++) {
    auto r = runs[i];
    int shown = (int)min<usize>(value.len(), 40);
    if (r.from >= r.to || r.to > value.len() || (i && runs[i - 1].to > r.from)) {
      log_info("txt: run %u [%u,%u) for '%.*s' is invalid; use sorted, nonoverlapping UTF-8 byte ranges inside the text (rendering plain text)",
               i, r.from, r.to, shown, value.ptr);
      return make_text(ui, classes, value);
    }
    if (r.weight > 1000 && r.weight != text::kRunBolder) {
      log_info("txt: run %u [%u,%u) for '%.*s' has weight %u; use 0 (the element's), 1..1000 or text::kRunBolder (rendering plain text)",
               i, r.from, r.to, shown, value.ptr, (u32)r.weight);
      return make_text(ui, classes, value);
    }
    if ((u32)r.position > (u32)text::RunPosition::Super) {
      log_info("txt: run %u [%u,%u) for '%.*s' has position %u; use text::RunPosition::Baseline, Sub or Super (rendering plain text)",
               i, r.from, r.to, shown, value.ptr, (u32)r.position);
      return make_text(ui, classes, value);
    }
    if (r.reserved) {
      log_info("txt: run %u [%u,%u) for '%.*s' sets reserved bits; leave ColorRun::reserved at 0 (rendering plain text)",
               i, r.from, r.to, shown, value.ptr);
      return make_text(ui, classes, value);
    }
  }
#endif
  RunTextNode* n = node_new<RunTextNode>(ui);
  n->tag = Tag::Text;
  n->flags |= NodeColorRuns;
  n->classes = classes;
  n->text = value;
  n->runs = runs;
  return n;
}

Node* Ui::component_node(AnyFn fn, const PropsType* type, const void* props, Slice<Node* const> children) {
  ComponentNode* n;
#if IW_DEBUG
  if (s_->trace && (type->component_name.empty() || type->library)) {
    n = node_new<LocatedComponentNode>(*this);
    n->reserved = 1;
  } else
#endif
  n = node_new<ComponentNode>(*this);
  n->kind = NodeKind::Component;
  n->fn = fn;
  n->type = type;
  n->props = props;
  n->region = s_->region;
  n->children = children.data;
  n->child_count = (u32)children.len;
  return n;
}

Node* Ui::provider_node(const void* ctx, const ValueType* type, const void* value, Slice<Node* const> children) {
  ProviderNode* n = node_new<ProviderNode>(*this);
  n->kind = NodeKind::Provider;
  n->context = ctx;
  n->type = type;
  n->value = value;
  n->region = s_->region;
  n->children = children.data;
  n->child_count = (u32)children.len;
  return n;
}

Node* Ui::portal_node(Slice<Node* const> children) {
  Node* n = node_new<Node>(*this);
  n->kind = NodeKind::Portal;
  n->children = children.data;
  n->child_count = (u32)children.len;
  return n;
}

Node* once(Node* (*fn)()
#if IW_DEBUG
           , detail::OnceSite site
#endif
) {
  Ui& ui = active_ui("once");
  if (!fn) return nullptr;
  OnceNode* n = node_new<OnceNode>(ui);
  n->kind = NodeKind::Once;
  n->fn = fn;
#if IW_DEBUG
  n->site = site;
#endif
  return n;
}

Node* clone(const Node* src) {
  Ui& ui = active_ui("clone");
  if (!src) return nullptr;
  check_node(*ui.s_, src);
  Node* n;
  switch (src->kind) {
    case NodeKind::Element: {
      ElementNode* e;
      if (src->flags & NodeColorRuns) {
        auto* t = node_new<RunTextNode>(ui);
        t->runs = static_cast<const RunTextNode*>(src)->runs;
        e = t;
      } else e = node_new<ElementNode>(ui);
      const ElementNode* from = (const ElementNode*)src;
      *e = *from;
      // Own copies of the arrays modifiers append to: the original stays as its creator made it.
      e->attrs = from->attr_count ? detail::alloc_in<Attr>(ui, from->attr_count) : nullptr;
      if (from->attr_count) memcpy((void*)e->attrs, (const void*)from->attrs, sizeof(Attr) * from->attr_count);
      e->attr_cap = from->attr_count;
      e->handlers = from->handler_count ? detail::alloc_in<Handler>(ui, from->handler_count) : nullptr;
      if (from->handler_count)
        memcpy((void*)e->handlers, (const void*)from->handlers, sizeof(Handler) * from->handler_count);
      e->handler_cap = from->handler_count;
      n = e;
      break;
    }
    case NodeKind::Component:
#if IW_DEBUG
      if (src->reserved) {
        auto* located = node_new<LocatedComponentNode>(ui);
        *located = *static_cast<const LocatedComponentNode*>(src);
        n = located;
        break;
      }
#endif
      n = node_new<ComponentNode>(ui), *(ComponentNode*)n = *(const ComponentNode*)src; break;
    case NodeKind::Provider: n = node_new<ProviderNode>(ui), *(ProviderNode*)n = *(const ProviderNode*)src; break;
    case NodeKind::Once: n = node_new<OnceNode>(ui), *(OnceNode*)n = *(const OnceNode*)src; break;
    default: n = node_new<Node>(ui), *n = *src; break;
  }
  n->owner = ui.s_->rendering;  // the copy is this render's
#if IW_DEBUG
  n->serial = ui.s_->region ? ui.s_->region->serial : 0;
#endif
  return n;
}

Str fmt(const char* format, ...) {
  Ui& ui = active_ui("fmt");
  va_list args;
  va_start(args, format);
  if (!ui.bump_) ui.alloc_slow(0, 1);  // outside a render: panics with the reason
  usize avail = ui.bump_ ? (usize)(ui.bump_end_ - ui.bump_) : 0;
  va_list copy;
  va_copy(copy, args);
  int n = vsnprintf(avail ? (char*)ui.bump_ : nullptr, avail, format, copy);
  va_end(copy);
  Str out;
  if (n >= 0) {
    char* p;
    if ((usize)n < avail) {
      p = (char*)ui.bump_;
      ui.bump_ += n + 1;
    } else {
      p = (char*)ui.alloc_bytes((usize)n + 1, 1);
      vsnprintf(p, (usize)n + 1, format, args);
    }
    out = Str(p, (usize)n);
  }
  va_end(args);
  return out;
}

Str str(Str s) { return copy_str_in(active_ui("str"), s); }

Slice<const Node* const> children() {
  Ui& ui = active_ui("children");
#if IW_DEBUG
  if (IW_UNLIKELY(detail::g_in_once)) detail::panic_in_once("children() call");
#endif
  if (IW_UNLIKELY(ui.s_->in_once)) return {};
  Component* c = ui.s_->rendering;
  return c ? Slice<const Node* const>((const Node* const*)c->children, c->child_count) : Slice<const Node* const>();
}

void* Ui::alloc_slow(usize size, usize align) {
  UiState& s = *s_;
  if (!s.region) IW_PANIC("nodes are built while a component renders (inside its render function)");
  usize cur = s.block ? s.block->size : 0;
  region_open_block(s, max<usize>(size + align, cur * 2));
  u8* p = (u8*)align_up((usize)bump_, align);
  bump_ = p + size;
  return p;
}

// Node modifiers.

// Modifiers change nodes of the current render only (others are handed on: clone them).
static void check_modifiable(const Node* n) {
#if IW_DEBUG
  check_ui_thread("Node modifier");
  if (IW_UNLIKELY(!g_build)) panic_outside_render("Node modifier");
  Region* r = g_build->s_->region;
  if (!r || n->serial != r->serial)
    IW_PANIC("ui: a modifier changed a node another render created (from children() or props): clone() it first");
#else
  (void)n;
#endif
}

#if IW_DEBUG
void Node::check_modifiable_debug() const { check_modifiable(this); }
#endif

static Str props_type_name(const PropsType* type) {
  Str sig = cstr(type->name());
  isize p = find(sig, "P = ");
  return p >= 0 && ends_with(sig, "]") ? sub(sig, p + 4, sig.len() - (usize)p - 5) : sig;
}

// An element modifier on another kind of node: the component a library call or component mounts, a
// fragment, a provider or a portal. Debug stops; release logs the first one and writes nothing.
Node* Node::refuse_modifier(const char* modifier, Str name) {
#if !IW_DEBUG
#ifdef IW_TEST_LIBRARY_NODE_MISUSE
  IW_TEST_LIBRARY_NODE_MISUSE();
#endif
  static bool logged = false;
  if (__atomic_exchange_n(&logged, true, __ATOMIC_RELAXED)) return this;
#endif
  static const char* const kinds[] = {"element", "component", "fragment", "provider", "portal", "once"};
  static_assert((u32)NodeKind::Once + 1 == sizeof(kinds) / sizeof(kinds[0]), "kinds[] matches NodeKind");
  const u32 ki = (u32)kind;
  const char* kind_name = ki < sizeof(kinds) / sizeof(kinds[0]) ? kinds[ki] : "unknown";
  String what;
  what.appendf("ui: ->%s(", modifier);
  if (name.len()) what.appendf("\"%.*s\"", (int)name.len(), name.ptr);
  what.appendf(") on a %s node", kind_name);
  Str fn;
  if (kind == NodeKind::Component) {
    const PropsType* t = static_cast<const ComponentNode*>(this)->type;
#if IW_DEBUG
    fn = t->component_name;
#endif
    Str props = props_type_name(t);
    if (fn.len()) what.appendf(" (%.*s)", (int)fn.len(), fn.ptr);
    else what.appendf(" (props %.*s)", (int)props.len(), props.ptr);
    what.append(", not an element: a component call mounts the component and gives its node");
  } else {
    what.append(", not an element");
  }
#if IW_DEBUG
  if (fn.len())
    IW_PANIC("%s; put the modifier on an element of yours, or call %.*s(...) in place to modify the element it renders",
             what.c_str(), (int)fn.len(), fn.ptr);
  IW_PANIC("%s; put the modifier on an element", what.c_str());
#else
  log_info("%s; ignored (later ones are not logged)", what.c_str());
  return this;
#endif
}

Node* Node::key(u64 k) {
  check_modifiable(this);
#if IW_DEBUG
  if (kind == NodeKind::Component) {
    auto* n = static_cast<ComponentNode*>(this);
    if (n->type->check_node_key) n->type->check_node_key(n->props, k);
  }
#endif
  key_value = k;
  flags |= NodeKeyed;
  return this;
}

Node* Node::key(Str k) { return key(hash_bytes(k.ptr, k.len(), 0x6b6579)); }

template<typename T> static T* grow_node_array(T* items, u16 count, u16* cap, u16 first_cap) {
  Ui& ui = active_ui("Node modifier");
  u8* end = (u8*)(items + count);
  if (items && end == ui.bump_ && end + sizeof(T) <= ui.bump_end_) {
    ui.bump_ += sizeof(T);  // the array ends the region: extend it in place
    *cap = count + 1;
    return items;
  }
  u16 n = count ? (u16)(count * 2) : first_cap;
  T* grown = detail::alloc_in<T>(ui, n);
  if (count) memcpy((void*)grown, (const void*)items, sizeof(T) * count);
  *cap = n;
  return grown;
}

Node* Node::attr(Str name, Str value) {
  if (IW_UNLIKELY(kind != NodeKind::Element)) return refuse_modifier("attr", name);
  check_modifiable(this);
  ElementNode* n = (ElementNode*)this;
  for (u16 i = 0; i < n->attr_count; i++) {
    if (n->attrs[i].name == name) {
      n->attrs[i].value = value;
      return this;
    }
  }
  if (n->attr_count == n->attr_cap) n->attrs = grow_node_array(n->attrs, n->attr_count, &n->attr_cap, 2);
  n->attrs[n->attr_count++] = Attr{name, value};
  return this;
}

#if IW_DEBUG
void Node::warn_var_name(Str name, const Site& site) {
  static bool warned_unowned = false;
  if (owner ? (owner->cflags & CompWarnedVarName) != 0 : warned_unowned) return;
  if (owner) owner->cflags |= CompWarnedVarName;
  else warned_unowned = true;
  String who;
  append_component_attribution(who, owner);
  log_info("ui: %s%s%s: var(\"%.*s\") at %s:%u sets an attribute, not a custom property; use var(\"--%.*s\", ...) "
           "(custom property names start with --; later ones in this component are not logged)",
           who.c_str(), owner ? " > " : "", kTagNames[(u32)tag], (int)name.len(), name.ptr ? name.ptr : "",
           site.file ? site.file : "?", site.line, (int)name.len(), name.ptr ? name.ptr : "");
}
#endif

Node* Node::style_num(Str name, f32 value, Unit unit) {
  if (IW_UNLIKELY(kind != NodeKind::Element)) return refuse_modifier("style_num", name);
  check_modifiable(this);
  if (!starts_with(name, "--") || name.len() == 2) {
#if IW_DEBUG
    log_info("Node::style_num: expected a custom property name like --panel-a, got '%.*s'", (int)name.len(),
             name.ptr ? name.ptr : "");
#endif
    return this;
  }
  if (!__builtin_isfinite(value) || unit != Unit::Percent) return this;
  auto* n = (ElementNode*)this;
  auto* b = detail::alloc_in<NumericBinding>(active_ui("Node::style_num"), 1);
  *b = {{value, var_id(name)}, n->numeric};
  n->numeric = b;
  return this;
}

Node* Node::data(Str name, Str value) {
  if (IW_UNLIKELY(kind != NodeKind::Element)) return refuse_modifier("data", name);
  (void)active_ui("Node::data");
  return attr(fmt("data-%.*s", (int)name.len(), name.ptr), value);
}

Node* Node::aria(Str name, Str value) {
  if (IW_UNLIKELY(kind != NodeKind::Element)) return refuse_modifier("aria", name);
  (void)active_ui("Node::aria");
  return attr(fmt("aria-%.*s", (int)name.len(), name.ptr), value);
}

Node* Node::value(Str v) {
  if (IW_UNLIKELY(kind != NodeKind::Element)) return refuse_modifier("value");
  check_modifiable(this);
  ((ElementNode*)this)->text = v;
  flags |= NodeValue;
  return this;
}

Node* Node::default_value(Str v) {
  if (IW_UNLIKELY(kind != NodeKind::Element)) return refuse_modifier("default_value");
  check_modifiable(this);
  if (flags & NodeValue) return this;  // a controlled value wins
  ((ElementNode*)this)->text = v;
  flags |= NodeDefaultValue;
  return this;
}

Node* Node::tab_index(i32 i) {
  if (IW_UNLIKELY(kind != NodeKind::Element)) return refuse_modifier("tab_index");
  check_modifiable(this);
  ((ElementNode*)this)->tab_index_value = i;
  flags |= NodeTabIndex;
  return this;
}

Node* Node::focusable(bool on) {
  if (IW_UNLIKELY(kind != NodeKind::Element)) return refuse_modifier("focusable");
  check_modifiable(this);
  flags = (u8)((flags | NodeFocusable) & ~NodeFocusableOn);
  if (on) flags |= NodeFocusableOn;
  return this;
}

Node* Node::on(EventType type, Fn<void(Event&)> fn, bool capture) {
  if (IW_UNLIKELY(kind != NodeKind::Element)) return refuse_modifier("on");
  check_modifiable(this);
  if (!fn) return this;
  ElementNode* n = (ElementNode*)this;
  if (n->handler_count == n->handler_cap) n->handlers = grow_node_array(n->handlers, n->handler_count, &n->handler_cap, 1);
  n->handlers[n->handler_count++] = Handler{type, capture, fn};
  return this;
}

Node* Node::ref(Ref<Element*> r) {
  if (IW_UNLIKELY(kind != NodeKind::Element)) return refuse_modifier("ref");
  check_modifiable(this);
  ((ElementNode*)this)->ref_handle = r;
  return this;
}

Fn<void(Event&)> Node::wrap_fn(const Fn<void()>& f) {
  if (!f) return {};
  Fn<void()>* copy = detail::alloc_in<Fn<void()>>(active_ui("Node::on"), 1);
  *copy = f;
  return [copy](Event&) { (*copy)(); };
}

// ------------------------------------------------------------------------------------------
// Ui

Ui::Ui() {
#if IW_DEBUG
  detail::bind_ui_thread();
#endif
  s_ = heap_new<UiState>();
  s_->ui = this;
}

Ui::~Ui() {
  unmount();
  if (detail::g_build == this) detail::g_build = nullptr;
#if IW_DEBUG
  if (detail::g_in_once && detail::g_once_owner.ui == this) {
    detail::g_in_once = false;
    detail::g_once_owner = {};
    detail::g_once_site = {};
  }
#endif
  UiState& s = *s_;
  s_ = nullptr;
  s.ui = nullptr;
  if (s.state_pin) s.released = true;  // a callback destroyed it: the outermost pinned frame frees s
  else release_ui_state(s);
}

void Ui::mount_impl(Document* doc, AnyFn fn, const PropsType* type, const void* props
#if IW_DEBUG
                    , Site site
#endif
) {
  IW_TREE_UI_THREAD(Ui::mount);
  UiState& s = *s_;
  IW_CHECK(!s.root && doc && !doc->root);
  s.doc = doc;
  s.root = element_new(s, Tag::Div);
  host_cold(s, s.root)->control = this;  // unlike rendered elements, the root has no component owner
  doc->root = &s.root->el;
  Component* c = component_new(s, fn, type, props, nullptr, &s.root->f, s.root);
  s.root->f.child = &c->f;
  s.root_comp = c;
#if IW_DEBUG
  if (s.trace && site.file) s.trace->sites.set(c->id, site);
#endif
  schedule(s, c);
}

void Ui::mount(Document* doc, Node* (*root)()
#if IW_DEBUG
               , Site site
#endif
) {
  mount_impl(doc, (AnyFn)root, &kNoPropsType, nullptr
#if IW_DEBUG
             , site
#endif
  );
}

void Ui::unmount() {
  IW_TREE_UI_THREAD(Ui::unmount);
  UiState& s = *s_;
  if (!s.root) return;
  IW_CHECK(!s.in_render);
  BuildScope build_scope(nullptr);
  s.generation++;
  // Clear verify replay state while providers, Theme, and Ui are still alive and before
  // unmount_fiber runs effect cleanups that could observe s.rendering or g_in_once.
  s.rendering = nullptr;
  clear_verify_slots(s);
  unmount_fiber(s, &s.root_comp->f, true);
  if (s.overlay) {
    element_notify(s, s.overlay);  // still attached: children before parents
    remove_child(&s.overlay->el);
    for (Element* e = s.overlay->el.first; e;) {  // portal containers left behind (none when portals unmounted)
      Element* next = e->next;
      remove_child(e);
      e = next;
    }
    element_destroy(s, s.overlay);
    s.overlay = nullptr;
  }
  element_notify(s, s.root);
  element_destroy(s, s.root);
  s.doc->root = nullptr;
  s.root = nullptr;
  s.root_comp = nullptr;
  s.dirty.clear();
  s.sync.clear();
  s.ref_queue.clear();
  finish_pass(s);
  s.layout_effects.clear();
  s.effects.clear();
  s.doc = nullptr;
#if IW_DEBUG
  if (s.trace) {
    s.trace->published.clear();
    s.trace->writing.clear();
    s.trace->flashes.clear();
  }
#endif
}

Document* Ui::document() const { return s_->doc; }
u32 Ui::live_elements() const { return s_->elements; }

Element* Ui::overlay_root() {
  IW_TREE_UI_THREAD(Ui::overlay_root);
  return &overlay_element(*s_)->el;
}

#if IW_DEBUG
void Ui::begin_render_frame() {
  if (s_->trace) s_->trace->writing.clear();
}

void Ui::publish_render_frame() {
  if (s_->trace) swap(s_->trace->writing, s_->trace->published);
}

void Ui::render() {
  UiState& s = *s_;
  if (s.verifying) return;
  StatePin pin(s);
  begin_render_frame();
  render_pass(1);
  if (!s.released) publish_render_frame();
}

void Ui::render_pass(u8 frame_pass) {
#else
void Ui::render() {
#endif
  IW_TREE_UI_THREAD(Ui::render);
  IW_ZONE("render");
  UiState& s = *s_;
  IW_CHECK(!s.in_render);
  if (s.verifying) return;
  s.frame_requested = false;
  s.stats = {};
#if IW_DEBUG
  if (s.trace) s.trace->pass = frame_pass;
#endif
  if (!s.dirty.len) return;
  BuildScope build_scope(nullptr);
  StatePin pin(s);
  bool verify_after = options.verify;
  s.in_render = true;
  s.pass++;
  for (u32 round = 0; !s.released && s.dirty.len; round++) {
    if (round == 1000) {
#if IW_DEBUG
      for (Component* c : s.dirty) {
        if (c->cflags & (CompDead | CompLastRenderRetried | CompWarnedRenderRounds)) continue;
        c->cflags |= CompWarnedRenderRounds;
        String owner;
        append_hook_attribution(owner, c, c->dirty_hook);
        log_info("ui: %s is still dirty after 1000 render rounds; check updates scheduled during render", owner.c_str());
      }
#else
      log_info("ui: renders keep scheduling renders (stopped after 1000 rounds)");
#endif
      for (Component* c : s.dirty) c->cflags &= ~(CompQueued | CompDirty);
      s.dirty.clear();
      break;
    }
    swap(s.dirty, s.dirty_work);
    sort_by_depth(s.dirty_work.data, s.dirty_work.len);
    for (u32 i = 0; i < s.dirty_work.len && !s.released; i++) {
      Component* c = s.dirty_work[i];
      c->cflags &= ~CompQueued;
      if ((c->cflags & CompDead) || !(c->cflags & CompDirty)) continue;
      render_tree(s, c);
    }
    s.dirty_work.clear();
    if (!s.released) flush_row_cells(s);
  }
  if (!s.released) finish_pass(s);
  s.in_render = false;
  if (!s.released && verify_after) {
    String report;
    if (!verify(&report)) log_info("ui: impure render detected:\n%s", report.c_str());
  }
}

void Ui::flush_layout_effects() {
  IW_TREE_UI_THREAD(Ui::flush_layout_effects);
  IW_ZONE("layout effects");
  BuildScope build_scope(nullptr);
  flush_queue(*s_, s_->layout_effects);
}

void Ui::flush_effects() {
  IW_TREE_UI_THREAD(Ui::flush_effects);
  IW_ZONE("effects");
  BuildScope build_scope(nullptr);
  flush_queue(*s_, s_->effects);
}

bool Ui::needs_render() const { return s_->dirty.len != 0; }

bool Ui::has_effects() const { return s_->layout_effects.len || s_->effects.len; }

u64 Ui::now() const {
  if (!options.now) return time_ns();
  BuildScope build_scope(nullptr);
  return options.now();
}

const RenderStats& Ui::stats() const { return s_->stats; }

#if IW_DEBUG
Node* Ui::trace_node_site(Node* node, Site site) {
  if (node->reserved) static_cast<LocatedComponentNode*>(node)->site = site;
  return node;
}
void Ui::set_render_logging(bool enabled, RenderLogOptions opts) {
  IW_TREE_UI_THREAD(Ui::set_render_logging);
  UiState& s = *s_;
  IW_CHECK(!s.in_render);
  if (enabled && !s.trace) s.trace = heap_new<RenderTrace>();
  if (!s.trace) return;
  bool repaint = false;
  if (!enabled || !opts.highlight_updates) {
    for (auto flash : s.trace->flashes) {
      paint_damage(s.doc, flash.box);
      repaint = true;
    }
    s.trace->updated.clear();
    s.trace->flashes.clear();
  }
  s.trace->highlight = opts.highlight_updates;
  if (!enabled) {
    heap_delete(s.trace);
    s.trace = nullptr;
  }
  if (repaint) {
    paint_invalidate(s.doc);  // discard any pixel move carrying a previously drawn border
    if (options.request_frame) {
      BuildScope build_scope(nullptr);
      options.request_frame();
    }
  }
}

Slice<const RenderEntry> Ui::render_log() const {
  return s_->trace ? s_->trace->published.slice() : Slice<const RenderEntry>{};
}

namespace trace_format {
struct Key {
  AnyFn fn;
  Str file;
  u32 line;
  RenderReason reason;
  u8 pass;
  i32 hook, prop;
  bool operator==(const Key&) const = default;
};
static u64 hash_of(const Key& k) {
  return hash_combine(hash_combine(iw::hash_of(k.fn), iw::hash_of(k.file)), hash_combine(k.line,
      hash_combine(((u32)k.pass << 8) | (u32)k.reason, hash_combine((u32)k.hook, (u32)k.prop))));
}
struct Group { const RenderEntry* first; u32 count; i32 low, high; };
}
String Ui::format_render_log() const {
  String out;
  HashMap<trace_format::Key, u32> indices;
  Array<trace_format::Group> groups;
  for (const auto& e : render_log()) {
    bool fresh;
    u32& idx = indices.get_or_add({e.function, cstr(e.site.file), e.site.line, e.reason, e.pass, e.hook, e.prop}, &fresh);
    if (fresh) {
      idx = groups.len;
      groups.push({&e, 1, e.first_diff_byte, e.first_diff_byte});
    } else {
      auto& g = groups[idx];
      ++g.count;
      g.low = min(g.low, e.first_diff_byte);
      g.high = max(g.high, e.first_diff_byte);
    }
  }
  for (auto g : groups) {
    const RenderEntry& e = *g.first;
    if (out.len()) out.append('\n');
    if (e.pass > 1) out.appendf("pass %u: ", (u32)e.pass);
    out.append(e.component);
    if (e.site.file) out.appendf(" at %s:%u", e.site.file, e.site.line);
    if (g.count > 1) out.appendf(" x%u", g.count);
    else out.appendf("#%u", e.instance);
    constexpr Str names[] = {"forced", "state", "parent not memoized", "props changed", "context changed"};
    out.append(": ");
    out.append(names[(u32)e.reason]);
    if (e.hook >= 0) out.appendf(" (hook %d)", e.hook);
    if (e.prop >= 0) out.appendf(" (prop %d)", e.prop);
    if (g.low >= 0 && g.low == g.high) out.appendf(" (first byte %d)", g.low);
    else if (g.low >= 0) out.appendf(" (first bytes %d..%d)", g.low, g.high);
  }
  return out;
}

// Keep only rectangles between frames. Components may retire during a later layout pass;
// component_destroy removes them from updated before the pool can reuse their addresses.
u64 detail::prepare_render_highlights(Ui& ui, u64 now, bool& move_pixels) {
  auto* trace = ui.s_->trace;
  if (!trace || !trace->highlight) return 0;
  if (!trace->flashes.empty()) move_pixels = false;
  Document* doc = ui.document();
  for (u32 i = trace->flashes.len; i--;) {
    if (trace->flashes[i].until > now) continue;
    paint_damage(doc, trace->flashes[i].box);
    trace->flashes.remove_swap(i);
  }
  trace->updated.each([&](Component* c, bool) {
    // Transparent fibers can have several output roots, including portal content.
    for (Fiber* f = c->f.child; f;) {
      if (f->kind == FiberKind::Host) {
        const Element* el = &host_of(f)->el;
        if (el->style && el->style->layout.display != Display::None) {
          ElementBox b = element_box(el, doc);
          Rect box = intersect(intersect(b.border, b.clip), rect_xywh(0, 0, doc->viewport.x, doc->viewport.y));
          if (!box.empty()) {
            u64 until = now + 180'000'000;
            bool found = false;
            for (auto& flash : trace->flashes) if (flash.box == box) { flash.until = until; found = true; break; }
            if (!found) trace->flashes.push({box, until});
            paint_damage(doc, box);
          }
        }
      } else if (f->child) { f = f->child; continue; }
      while (f != &c->f && !f->sibling) f = f->parent;
      f = f == &c->f ? nullptr : f->sibling;
    }
  });
  trace->updated.clear();
  u64 due = 0;
  for (auto flash : trace->flashes) if (!due || flash.until < due) due = flash.until;
  return due;
}
void detail::draw_render_highlights(Ui& ui, gpu::DrawList& dl) {
  f32 s = ui.document()->scale;
  u16 saved = dl.clip;
  dl.clip = 0;
  for (auto flash : ui.s_->trace->flashes) {
    Rect b = flash.box;
    dl.bordered({b.x0 * s, b.y0 * s, b.x1 * s, b.y1 * s}, {}, {}, 2 * s, rgb(0x10b981));
  }
  dl.clip = saved;
}
#endif

MemoryStats Ui::memory() const {
  const UiState& s = *s_;
  MemoryStats m;
  m.elements = s.elements;
  m.components = s.components;
  m.hooks = s.hooks;
  m.regions = s.regions;
  m.interned = s.interned.len;
  m.element_size = (u32)Pool::capacity(sizeof(HostElement));
  m.component_size = (u32)sizeof(Component);
  m.region_bytes = s.region_bytes + (u64)s.regions * Pool::capacity(sizeof(Region));
  m.pool_bytes = s.pool.in_use;
  m.pool_reserved = s.pool.reserved;
  // Walk the instance tree for exact per-kind numbers (block capacities, not requested sizes).
  auto element_bytes = [&m](const HostElement* he) {
    u64 b = Pool::capacity(sizeof(HostElement)) + he->text_cap;
    if (const ElementCold* c = he->el.cold) {
      if (he->hflags & HostPooledCold) b += Pool::capacity(sizeof(ElementCold));
      else m.cold_bytes += sizeof(ElementCold);
      if (auto* n = c->numeric)
        m.cold_bytes += sizeof(NumericData) + n->values.cap * sizeof(NumericValue) + n->snapshot_bytes;
      b += c->attr_cap;
      if (TextRuns* r = he->el.text_runs()) b += r->bytes;
      if (c->handler_buf) b += Pool::capacity(sizeof(Handler) * c->handler_cap);
    }
    return b;
  };
  if (s.overlay) m.element_bytes += element_bytes(s.overlay);
  Array<Fiber*>& stack = s_->walk_stack;
  u32 base = stack.len;
  if (s.root) stack.push(&s.root->f);
  while (stack.len > base) {
    Fiber* f = stack.last();
    stack.pop();
    for (Fiber* c = f->child; c; c = c->sibling) stack.push(c);
    switch (f->kind) {
      case FiberKind::Host: m.element_bytes += element_bytes(host_of(f)); break;
      case FiberKind::Component: {
        const Component* c = comp_of(f);
        m.component_bytes += Pool::capacity(sizeof(Component));
        if (c->props) m.component_bytes += Pool::capacity(c->type->size);
        if (c->hooks) m.component_bytes += Pool::capacity(sizeof(HookSlot) * c->hook_cap);
        if (c->cflags & CompKeyedCaptures)
          for (const auto& entry : s.captures.find(comp_of(f))->entries)
            if (entry.slot.value) m.component_bytes += Pool::capacity(entry.slot.size);
        for (u32 i = 0; i < c->hook_count; i++) {
          const HookSlot& h = c->hooks[i];
          if (!h.value) continue;
          m.component_bytes += Pool::capacity(h.size);
          if (h.kind == HookKind::Effect || h.kind == HookKind::LayoutEffect) {
            const EffectData* e = (const EffectData*)h.value;
            if (e->deps) m.component_bytes += Pool::capacity(e->deps_size);
          }
        }
        break;
      }
      case FiberKind::Fragment: m.other_bytes += Pool::capacity(sizeof(FragmentFiber)); break;
      case FiberKind::Provider: {
        const ProviderFiber* p = (const ProviderFiber*)f;
        m.other_bytes += Pool::capacity(sizeof(ProviderFiber)) + Pool::capacity(p->type->size ? p->type->size : 1);
        break;
      }
      case FiberKind::Portal:
        m.other_bytes += Pool::capacity(sizeof(PortalFiber));
        m.element_bytes += element_bytes(((const PortalFiber*)f)->container);
        break;
      case FiberKind::Once: m.other_bytes += Pool::capacity(sizeof(OnceFiber)); break;
    }
  }
  auto count_interned = [&](Str, const Interned* value) {
    m.other_bytes += Pool::capacity(sizeof(Interned) + value->len + 1);
  };
  s.interned.each(count_interned);
#if IW_DEBUG
  s.hook_files.each(count_interned);
#endif
  return m;
}

bool Ui::verify(String* report) {
  IW_TREE_UI_THREAD(Ui::verify);
  UiState& s = *s_;
  if (!s.root_comp || s.in_render || s.verifying) return true;
  BuildScope build_scope(nullptr);
  StatePin pin(s);
  s.verifying = true;
  s.verify_ok = true;
  s.verify_report = report;
  verify_fibers(s, &s.root->f);
  s.verifying = false;
  s.verify_report = nullptr;
  return s.verify_ok;
}

void Ui::focus(Element* el) {
  IW_TREE_UI_THREAD(Ui::focus);
  if (options.focus) {
    BuildScope build_scope(nullptr);
    options.focus(el);
  }
}

void Ui::set_element_text(Element* el, Str text, u16 dirty) {
  IW_TREE_UI_THREAD(Ui::set_element_text);
  text = file_input_detail::shown_value(el, text);
  if (!el || str_eq(text, el->text)) return;
  HostElement* he = (HostElement*)el;
  ArenaScope scope(scratch());
  if (text.len() && text.ptr >= he->text_buf && text.ptr < he->text_buf + he->text_cap) {
    char* copy = arena_array<char>(scratch(), text.len());  // text points into the element's own buffer
    memcpy(copy, text.ptr, text.len());
    text = Str(copy, text.len());
  }
  set_text(*s_, he, text);
  dirty |= tree_text_style_mark(*s_, el);
  if (tree_text_control(el) && tree_placeholder_state(el)) dirty |= DirtyStyle;
  mark_dirty(el, dirty | ax_mark(*s_, el, DirtyAccess));
  // A controlled input shows its state's value: its component renders again, which puts the
  // value back when the handlers did not take the edit into state.
  if ((he->hflags & HostControlled) && el->owner) schedule(*s_, el->owner);
  if (tree_text_control(el) && options.text_changed) {
    BuildScope build_scope(nullptr);
    options.text_changed(el);
  }
}

void detail::replace_root_element_classes(Ui& ui, Classes classes) {
  UiState& s = *ui.s_;
  IW_CHECK(s.root);
  Element* el = &s.root->el;
  if (str_eq(classes, el->classes)) {
    if (classes.hash && !el->classes.hash) {
      unintern(s, s.root->cls);
      s.root->cls = nullptr;
      el->classes = classes;
    }
    return;
  }
  Interned* old = s.root->cls;
  s.root->cls = classes.len() && !classes.hash ? intern(s, classes) : nullptr;
  el->classes = s.root->cls ? Classes(Str(s.root->cls->text(), s.root->cls->len)) : classes.hash ? classes : Classes();
  unintern(s, old);
  mark_dirty(el, DirtyStyle);
}

Str use_id(Site site) {
  Ui& ui = active_ui("use_id");
  UiState& s = *ui.s_;
  HookSlot* h = hook_get(ui, site, HookKind::Id, type_tag<IdData>());
  IdData* d = (IdData*)h->value;
  if (!d) {
    d = hook_construct<IdData>(ui, h);
    int n = snprintf(d->text, sizeof d->text, "iw-%u", s.next_use_id++);
    d->len = n > 0 ? (u32)n : 0;
  }
  return Str(d->text, d->len);
}

HookScope::HookScope(const Site& site) : ui(active_ui("HookScope")), saved(ui.s_->hook_scope) {
  ui.s_->hook_scope =
      hash_combine(saved ^ hash_u64((u64)(uintptr_t)site.file + 0x5c09e), ((u64)site.line << 32) | site.column);
}

HookScope::~HookScope() { ui.s_->hook_scope = saved; }

TimerId Ui::set_timeout(Fn<void()> fn, f64 ms) { return timer_add(*s_, fn, ms, false); }

TimerId Ui::set_interval(Fn<void()> fn, f64 ms) { return timer_add(*s_, fn, ms, true); }

void Ui::clear_timer(TimerId id) {
  UiState& s = *s_;
  if (!id.index || id.index >= s.timers.len) return;
  Timer& t = s.timers[id.index];
  if (t.gen != id.gen || !t.active) return;
  timer_remove(s, id.index);
}

void Ui::run_timers() {
  IW_TREE_UI_THREAD(Ui::run_timers);
  IW_ZONE("timers");
  BuildScope build_scope(nullptr);
  UiState& s = *s_;
  StatePin pin(s);
  u64 t_now = now();
  while (!s.released && s.timer_heap.len) {
    TimerEntry top = s.timer_heap[0];
    if (!timer_live(s, top)) {
      heap_pop(s.timer_heap);
      continue;
    }
    if (top.due > t_now) break;
    heap_pop(s.timer_heap);
    Timer& t = s.timers[top.index];
    Fn<void()> fn = t.fn;
    if (t.period) {
      t.due = top.due + t.period;
      if (t.due <= t_now) t.due = t_now + t.period;  // missed periods are skipped, not replayed
      heap_push(s.timer_heap, TimerEntry{t.due, top.index, t.gen});
    } else {
      timer_remove(s, top.index);
    }
    fn();
  }
}

bool Ui::next_timer(u64* due) const {
  UiState& s = *s_;
  while (s.timer_heap.len && !timer_live(s, s.timer_heap[0])) heap_pop(s.timer_heap);
  if (!s.timer_heap.len) return false;
  *due = s.timer_heap[0].due;
  return true;
}

}  // namespace iw::ui
