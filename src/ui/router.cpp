// Router (ui/router.h): the compiled route table, the history, navigations with loaders and
// blockers, the provider, outlets with keep-alive and transitions, links and the hooks.
#include "ui/router.h"
#include "ui/editable_target_internal.h"
#include "ui/events.h"

namespace iw::ui {

namespace router_detail {

constexpr u32 kNone = ~0u;
constexpr u32 kRootBoundary = ~0u - 1;  // Snapshot::boundary: the router's error page shows
constexpr u32 kMaxSegments = 64;        // path segments a location may have
constexpr u32 kMaxDepth = 32;           // levels of a route chain
constexpr u32 kMaxScroll = 4;           // scroll containers saved per history entry
constexpr u32 kDataClasses = 9;         // pooled loader data blocks: 16 B to 4 KB
constexpr usize kDataMax = (usize)16 << (kDataClasses - 1);
constexpr u32 kInlinePath = 64;         // history entry paths up to this long are stored inline
constexpr u32 kPathReserve = 64;        // initial capacity of pooled path strings (no growth for typical paths)

// ---------------------------------------------------------------------------------------------
// Types

enum class SegKind : u8 { Static, Param, Splat };

struct PatternSeg {
  SegKind kind = SegKind::Static;
  Str text;  // the static text, or the param name (without the colon; "*" for a splat)
};

struct CompiledRoute {
  const Route* route = nullptr;
  u32 parent = kNone;  // index into RouterState::routes
  u32 depth = 0;
  u32 seg_begin = 0, seg_count = 0;  // own pattern segments in RouterState::segs
  u32 full_segs = 0;    // segments of the full pattern (the ancestors' and its own)
  bool branch = false;  // can end a match: has a path or is an index route
  bool splat = false;   // the full pattern ends with a splat
};

struct TrieNode {
  Str seg;               // the static segment leading here
  u32 parent = 0;
  u32 param = 0;         // the :param child (0: none; the root is nobody's child)
  u32 first_static = 0;  // static children: first, then each child's next_static
  u32 next_static = 0;
  u32 end = kNone;       // route whose full path ends here
  u32 index = kNone;     // index route whose full path ends here
  u32 splat = kNone;     // route whose full path ends with a splat here
};

// One level of a matched chain (RouteMatch plus its bookkeeping). Reference counted: snapshots,
// outlet slots and the keep-alive cache hold them; the level below holds its parent.
struct MatchRec {
  RouteMatch pub;
  u32 refs = 0;
  u32 gen = 1;       // Navigator handles (bumped when released)
  u32 slot = 0;      // index in RouterState::match_table
  u32 compiled = 0;  // index into RouterState::routes
  u32 version = 0;   // bumped when its loader completes
  u32 load = 0;      // pending load (index into RouterState::loads, 0: none)
  MatchRec* parent = nullptr;
  MatchRec* next_free = nullptr;
  String text;  // the pathname: pathname, pathname_base and the param values point into it
  Array<RouteParam> params;
  String error;
  void* data = nullptr;
  u32 data_size = 0;
  void (*data_dtor)(void*) = nullptr;
};

// A location with its matched chain: what a navigation loads and then shows. Reference counted:
// the router (shown, pending) and outlet slots (pages showing or kept) hold them.
struct Snapshot {
  u32 refs = 0;
  u32 version = 0;  // bumped when a level's loader completes while it shows
  String path;
  Location location;  // location.path points into path
  Array<MatchRec*> chain;          // references, root first
  Array<const RouteMatch*> views;  // use_matches
  u32 failed = kNone;    // the shallowest level whose loader failed
  u32 boundary = kNone;  // the level whose error component shows (kRootBoundary: the router's)
  bool not_found = false;
  Snapshot* next_free = nullptr;
};

// A history entry's path, stored inline up to kInlinePath bytes: pushing entries allocates nothing.
struct EntryPath {
  char small[kInlinePath];
  u32 len = 0;
  String big;  // longer paths (keeps its capacity for later ones)
  Str str() const { return len <= kInlinePath ? Str(small, len) : big.str(); }
  void set(Str s) {
    if (s.len() <= kInlinePath) {
      memmove(small, s.ptr, s.len());
    } else {
      big.clear();
      big.append(s);
    }
    len = (u32)s.len();
  }
};

struct HistoryEntry {
  EntryPath path;
  u64 state = 0;
  u32 key = 0;
  u32 scroll_count = 0;
  u64 scroll_id[kMaxScroll] = {};
  V2 scroll[kMaxScroll];
};

struct Request {
  HistoryAction action = HistoryAction::Push;
  String path;      // absolute, normalized
  u64 state = 0;
  u32 pop_key = 0;  // Pop: the target entry (its key: the stack may change before it commits)
  bool preserve_scroll = false;
  bool revalidate = false;
  bool skip_blockers = false;
  bool initial = false;
  bool redirect = false;  // a loader's redirect of the pending navigation (which ends if it is blocked)
  Request() { path.buf.reserve(kPathReserve); }
};

void copy_request(Request& dst, const Request& src) {
  dst.action = src.action;
  dst.path.clear();
  dst.path.append(src.path.str());
  dst.state = src.state;
  dst.pop_key = src.pop_key;
  dst.preserve_scroll = src.preserve_scroll;
  dst.revalidate = src.revalidate;
  dst.skip_blockers = src.skip_blockers;
  dst.initial = src.initial;
  dst.redirect = src.redirect;
}

struct LoadSlot {
  MatchRec* m = nullptr;  // the loading match (null: free)
  u32 gen = 1;
  u32 next_free = 0;
  Fn<void()> on_cancel;
};

struct LinkWatch {
  String target;  // the resolved absolute path
  bool active = false;
  bool end = false;
  bool registered = false;
};
struct LinkEntry {
  Ref<LinkWatch> watch;
  StateHandle<u32> bump;
};

struct BlockerRec {
  bool when = false;
  Fn<bool(const BlockerArgs&)> pred;
  BlockerState state = BlockerState::Unblocked;
  bool registered = false;
  // The match of the page the blocker is in (gen 0: outside routes): it blocks only while that page
  // shows (not hidden by keep_alive, not leaving).
  u32 match_slot = 0, match_gen = 0;
};
struct BlockerEntry {
  Ref<BlockerRec> rec;
  StateHandle<u32> bump;
};

// The page a scroll container is in: its match (gen 0: outside the routes), kept current by its hook.
struct ScrollOwner {
  u32 slot = 0, gen = 0;
  bool registered = false;
};
struct ScrollEntry {
  Ref<Element*> el;
  Ref<ScrollOwner> owner;
  u64 id = 0;  // its key in history entries: the hook's call site and the route it is in
  bool was_showing = false;  // its page showed before the last commit
};

struct RouterState {
  Router* self = nullptr;
  RouterOptions options;
  String initial;
  // The compiled table.
  Array<CompiledRoute> routes;
  Array<PatternSeg> segs;
  Array<TrieNode> nodes;
  HashMap<u64, u32> edges;              // (node, static segment) -> child node
  HashMap<const Route*, u32> by_route;  // route -> index into routes
  // History: a ring of entries, count of them from first, the current one at index.
  Array<HistoryEntry> ring;
  u32 first = 0, count = 0, index = 0;
  u32 next_key = 1;
  // What shows and what loads.
  Snapshot* shown = nullptr;
  Snapshot* pending = nullptr;
  Request pending_req;
  u32 pending_id = 0;
  TimerId pending_timer;
  NavigationState nav_state = NavigationState::Idle;
  u32 nav_serial = 0;
  // Requests: the one being processed, the latest made meanwhile (processed next), a blocked one,
  // and the one a revalidation starts.
  Request work, queued, blocked, reval;
  bool busy = false, has_queued = false, has_blocked = false, starting = false, redirected = false;
  // Router::revalidate: the next navigation that starts runs every loader again (reload_all); one
  // starts when the request being processed is done (revalidate_queued), unless a navigation did.
  bool reload_all = false, revalidate_queued = false;
  bool logged_scroll = false, logged_navigator = false;  // debug logs, once per router
  Ref<BlockerRec> blocked_by;
  // Pools: nothing is freed before the router goes, so steady state allocates nothing.
  Array<MatchRec*> match_table;
  MatchRec* match_free = nullptr;
  Array<Snapshot*> snapshots;
  Snapshot* snap_free = nullptr;
  Array<LoadSlot> loads;
  u32 load_free = 0;
  void* data_free[kDataClasses] = {};
  Array<MatchRec*> kept;  // keep_alive routes: their last match (references)
  // The provider and the subscribers.
  StateHandle<u32> provider;
  Ui* ui = nullptr;
  u8 modal_buttons = 0;  // the back and forward buttons pressed under a modal layer (bit 0: X1, bit 1: X2)
  Array<LinkEntry> links;
  Array<BlockerEntry> blockers;
  Array<ScrollEntry> scrollers;
  // Scroll restoration once the committed page is laid out.
  bool restore = false;
  HistoryAction restore_action = HistoryAction::Push;
  u32 restore_entry = 0;
  bool restore_preserve = false;
  // Scratch.
  Str segv[kMaxSegments];
  u32 nseg = 0;
  String scratch;
  Array<RouteParam> match_params;  // Router::match
  RouterState() { scratch.buf.reserve(kPathReserve); }
};

// ---------------------------------------------------------------------------------------------
// Paths

// Splits a path into its non-empty segments. False when there are too many.
bool split_path(Str path, Str* out, u32* n) {
  *n = 0;
  usize i = 0;
  while (i < path.len()) {
    while (i < path.len() && path[i] == '/') i++;
    usize start = i;
    while (i < path.len() && path[i] != '/') i++;
    if (i == start) continue;
    if (*n == kMaxSegments) return false;
    out[(*n)++] = Str(path.ptr + start, i - start);
  }
  return true;
}

// out = the absolute path of rel (relative) below base (absolute): "." and empty segments are
// dropped, ".." goes up one segment (never above the root). No trailing slash; "/" for the root.
void join_path(Str base, Str rel, String* out) {
  Str parts[2 * kMaxSegments];
  u32 n = 0;
  Str inputs[2] = {base, rel};
  for (Str in : inputs) {
    usize i = 0;
    while (i < in.len()) {
      while (i < in.len() && in[i] == '/') i++;
      usize start = i;
      while (i < in.len() && in[i] != '/') i++;
      Str seg(in.ptr + start, i - start);
      if (seg.empty() || seg == Str(".")) continue;
      if (seg == Str("..")) {
        if (n) n--;
        continue;
      }
      if (n < IW_COUNT(parts)) parts[n++] = seg;
    }
  }
  out->clear();
  for (u32 i = 0; i < n; i++) {
    out->append('/');
    out->append(parts[i]);
  }
  if (!n) out->append('/');
}

bool is_active(Str location, Str target, bool end) {
  if (location == target) return true;
  if (end || target.len() >= location.len() || !starts_with(location, target)) return false;
  return location[target.len()] == '/' && target != Str("/");
}

// ---------------------------------------------------------------------------------------------
// Compiling the table

u64 edge_key(u32 node, Str seg) { return hash_combine(hash_u64((u64)node + 1), hash_bytes(seg.ptr, seg.len())); }

u32 find_static(const RouterState& s, u32 node, Str seg) {
  u32* c = s.edges.find(edge_key(node, seg));
  if (!c) return 0;
  if (s.nodes[*c].parent == node && s.nodes[*c].seg == seg) return *c;
  for (u32 k = s.nodes[node].first_static; k; k = s.nodes[k].next_static)  // a hash collision
    if (s.nodes[k].seg == seg) return k;
  return 0;
}

u32 add_static(RouterState& s, u32 node, Str seg) {
  if (u32 k = find_static(s, node, seg)) return k;
  u32 child = s.nodes.len;
  TrieNode& t = s.nodes.emplace();
  t.seg = seg;
  t.parent = node;
  t.next_static = s.nodes[node].first_static;
  s.nodes[node].first_static = child;
  bool added;
  u32& slot = s.edges.get_or_add(edge_key(node, seg), &added);
  if (added) slot = child;  // else a collision: found through the list
  return child;
}

void report(const Route* r, const char* what) {
  log_info("router: route \"%.*s\" left out: %s", (int)r->path.len(), r->path.ptr, what);
}

void compile(RouterState& s, Slice<const Route* const> table) {
  s.nodes.emplace();  // the root
  for (const Route* r : table) {
    if (!r) continue;
    if (s.by_route.contains(r)) {
      report(r, "listed twice");
      continue;
    }
    CompiledRoute c;
    c.route = r;
    if (r->parent) {
      u32* p = s.by_route.find(r->parent);
      if (!p) {
        report(r, "its parent is not in the table before it");
        continue;
      }
      c.parent = *p;
      if (s.routes[c.parent].route->index) {
        report(r, "an index route has no children");
        continue;
      }
      c.depth = s.routes[c.parent].depth + 1;
      if (c.depth >= kMaxDepth) {
        report(r, "nested too deep");
        continue;
      }
    }
    Str path = r->path;
    if (r->index && path.len()) report(r, "an index route has no path (ignored)");
    if (r->index) path = Str();
    if (r->parent && path.len() && path[0] == '/') {
      report(r, "child paths are relative to their parent's");
      continue;
    }
    // Own segments.
    bool parent_splat = c.parent != kNone && s.routes[c.parent].splat;
    c.seg_begin = s.segs.len;
    bool bad = false;
    Str parts[kMaxSegments];
    u32 n = 0;
    if (!split_path(path, parts, &n)) {
      report(r, "too many segments");
      continue;
    }
    for (u32 i = 0; i < n && !bad; i++) {
      PatternSeg seg;
      if (parts[i][0] == ':') {
        seg.kind = SegKind::Param;
        seg.text = sub(parts[i], 1);
        bad = seg.text.empty();
      } else if (parts[i] == Str("*")) {
        seg.kind = SegKind::Splat;
        seg.text = parts[i];
        bad = i + 1 != n;
      } else {
        seg.text = parts[i];
      }
      s.segs.push(seg);
    }
    if (bad || (parent_splat && n)) {
      s.segs.resize(c.seg_begin);
      report(r, bad ? "bad segment (empty :param, or * not last)" : "nothing can follow a splat");
      continue;
    }
    c.seg_count = n;
    c.full_segs = (c.parent != kNone ? s.routes[c.parent].full_segs : 0) + n;
    if (c.full_segs > kMaxSegments) {
      s.segs.resize(c.seg_begin);
      report(r, "too many segments");
      continue;
    }
    c.splat = parent_splat || (n && s.segs[c.seg_begin + n - 1].kind == SegKind::Splat);
    c.branch = r->index || r->path.len();
    u32 ci = s.routes.len;
    s.by_route.set(r, ci);
    s.routes.push(c);
    if (!c.branch) continue;
    // Insert the full pattern (without a trailing splat) into the trie.
    u32 chain[kMaxDepth];
    u32 depth = 0;
    for (u32 k = ci; k != kNone; k = s.routes[k].parent) chain[depth++] = k;
    u32 node = 0;
    for (u32 d = depth; d-- > 0;) {
      const CompiledRoute& a = s.routes[chain[d]];
      for (u32 k = 0; k < a.seg_count; k++) {
        const PatternSeg& seg = s.segs[a.seg_begin + k];
        if (seg.kind == SegKind::Static) {
          node = add_static(s, node, seg.text);
        } else if (seg.kind == SegKind::Param) {
          if (!s.nodes[node].param) {
            u32 child = s.nodes.len;
            s.nodes.emplace().parent = node;
            s.nodes[node].param = child;
          }
          node = s.nodes[node].param;
        }
      }
    }
    TrieNode& t = s.nodes[node];
    u32& slot = c.splat ? t.splat : r->index ? t.index : t.end;
    // The first of equal routes wins; an index route beats its ancestors (below a splat route, an
    // index route ends where the splat route does).
    bool beats = false;
    if (r->index && slot != kNone)
      for (u32 k = c.parent; k != kNone && !beats; k = s.routes[k].parent) beats = k == slot;
    if (slot == kNone || beats) slot = ci;
  }
}

// The route matching segs[i..n) below node: static before :param before splat, backtracking.
u32 descend(const RouterState& s, u32 node, const Str* segv, u32 i, u32 n, u32* splat_at) {
  const TrieNode& t = s.nodes[node];
  if (i == n) {
    if (t.index != kNone) return t.index;
    if (t.end != kNone) return t.end;
    if (t.splat != kNone) *splat_at = i;
    return t.splat;
  }
  if (u32 child = find_static(s, node, segv[i])) {
    u32 r = descend(s, child, segv, i + 1, n, splat_at);
    if (r != kNone) return r;
  }
  if (t.param) {
    u32 r = descend(s, t.param, segv, i + 1, n, splat_at);
    if (r != kNone) return r;
  }
  if (t.splat != kNone) *splat_at = i;
  return t.splat;
}

// Matches path (split into s.segv): the deepest route's index, or kNone.
u32 match_route(RouterState& s, Str path, u32* splat_at) {
  *splat_at = 0;
  if (!split_path(path, s.segv, &s.nseg)) return kNone;
  return descend(s, 0, s.segv, 0, s.nseg, splat_at);
}

// ---------------------------------------------------------------------------------------------
// Pools

u32 data_class(usize n) {
  u32 c = 0;
  for (usize cap = 16; cap < n; cap *= 2) c++;
  return c;
}

void* data_alloc(RouterState& s, usize size) {
  if (size > kDataMax) return heap_alloc(size);  // big values allocate (rare)
  u32 c = data_class(size);
  if (void* p = s.data_free[c]) {
    s.data_free[c] = *(void**)p;
    return p;
  }
  return heap_alloc((usize)16 << c);
}

void data_release(RouterState& s, MatchRec* m) {
  if (!m->data) return;
  if (m->data_dtor) m->data_dtor(m->data);
  if (m->data_size > kDataMax) {
    heap_free(m->data);
  } else {
    u32 c = data_class(m->data_size);
    *(void**)m->data = s.data_free[c];
    s.data_free[c] = m->data;
  }
  m->data = nullptr;
  m->data_size = 0;
  m->data_dtor = nullptr;
  m->pub.data = nullptr;
  m->pub.data_type = nullptr;
}

u32 load_alloc(RouterState& s) {
  if (s.loads.len == 0) s.loads.emplace();  // index 0 is never a load
  u32 i = s.load_free;
  if (i) {
    s.load_free = s.loads[i].next_free;
  } else {
    i = s.loads.len;
    s.loads.emplace();
  }
  s.loads[i].next_free = 0;
  return i;
}

void load_free_slot(RouterState& s, u32 i) {
  LoadSlot& l = s.loads[i];
  l.m = nullptr;
  l.on_cancel = nullptr;
  l.gen = l.gen + 1 ? l.gen + 1 : 1;
  l.next_free = s.load_free;
  s.load_free = i;
}

MatchRec* load_live(RouterState& s, u32 index, u32 gen) {
  if (!index || index >= s.loads.len) return nullptr;
  const LoadSlot& l = s.loads[index];
  return l.gen == gen ? l.m : nullptr;
}

// The match goes while loading: its load is cancelled (later results are ignored).
void load_cancel(RouterState& s, MatchRec* m) {
  u32 i = m->load;
  m->load = 0;
  Fn<void()> cancel = s.loads[i].on_cancel;
  load_free_slot(s, i);
  if (cancel) cancel();
}

MatchRec* match_alloc(RouterState& s) {
  MatchRec* m = s.match_free;
  if (m) {
    s.match_free = m->next_free;
  } else {
    m = heap_new<MatchRec>();
    m->slot = s.match_table.len;
    m->text.buf.reserve(kPathReserve);
    s.match_table.push(m);
  }
  m->refs = 1;
  m->version = 0;
  m->load = 0;
  m->parent = nullptr;
  m->next_free = nullptr;
  m->text.clear();
  m->params.clear();
  m->error.clear();
  m->pub = RouteMatch();
  return m;
}

void match_release(RouterState& s, MatchRec* m) {
  while (m && --m->refs == 0) {
    MatchRec* up = m->parent;
    if (m->load) load_cancel(s, m);
    data_release(s, m);
    m->gen = m->gen + 1 ? m->gen + 1 : 1;
    m->parent = nullptr;
    m->next_free = s.match_free;
    s.match_free = m;
    m = up;
  }
}

MatchRec* match_from_handle(RouterState& s, u32 index, u32 gen) {
  if (index >= s.match_table.len) return nullptr;
  MatchRec* m = s.match_table[index];
  return m->gen == gen && m->refs ? m : nullptr;
}

Snapshot* snap_alloc(RouterState& s) {
  Snapshot* p = s.snap_free;
  if (p) {
    s.snap_free = p->next_free;
  } else {
    p = heap_new<Snapshot>();
    p->path.buf.reserve(kPathReserve);
    s.snapshots.push(p);
  }
  p->refs = 1;
  p->version = 0;
  p->path.clear();
  p->location = Location();
  p->chain.clear();
  p->views.clear();
  p->failed = p->boundary = kNone;
  p->not_found = false;
  p->next_free = nullptr;
  return p;
}

void snap_ref(Snapshot* p) {
  if (p) p->refs++;
}

void snap_release(RouterState& s, Snapshot* p) {
  if (!p || --p->refs) return;
  for (MatchRec* m : p->chain) match_release(s, m);
  p->chain.clear();
  p->views.clear();
  p->next_free = s.snap_free;
  s.snap_free = p;
}

bool chain_has(const Snapshot* p, const MatchRec* m) {
  for (const MatchRec* x : p->chain)
    if (x == m) return true;
  return false;
}

bool chain_loading(const Snapshot* p) {
  for (const MatchRec* m : p->chain)
    if (m->pub.status == LoadStatus::Pending) return true;
  return false;
}

// The error boundary of a snapshot: the deepest level at or above the first failure whose route
// has an error component.
void compute_boundary(Snapshot* p) {
  p->failed = p->boundary = kNone;
  if (p->not_found) return;
  for (u32 i = 0; i < p->chain.len && p->failed == kNone; i++)
    if (p->chain[i]->pub.status == LoadStatus::Failed) p->failed = i;
  if (p->failed == kNone) return;
  p->boundary = kRootBoundary;
  for (u32 b = p->failed + 1; b-- > 0;) {
    if (p->chain[b]->pub.route->error) {
      p->boundary = b;
      break;
    }
  }
}

// ---------------------------------------------------------------------------------------------
// History

HistoryEntry& entry_at(RouterState& s, u32 i) { return s.ring[(s.first + i) % s.ring.len]; }

// The position of the entry with this key (kNone: it went, dropped by a push or as the oldest).
u32 find_entry(RouterState& s, u32 key) {
  for (u32 i = s.count; i-- > 0;)
    if (entry_at(s, i).key == key) return i;
  return kNone;
}

HistoryEntry& entry_push(RouterState& s) {
  if (s.count) s.count = s.index + 1;  // the entries ahead go
  if (s.count == s.ring.len) {         // full: the oldest goes
    s.first = (s.first + 1) % s.ring.len;
    s.count--;
  }
  s.index = s.count++;
  return entry_at(s, s.index);
}

// The page instance a match shows in its Outlet: its route, and its path for remount_on_params.
u64 match_key(const MatchRec* m) {
  const Route* r = m->pub.route;
  u64 key = hash_u64((u64)(uintptr_t)r);
  if (r->remount_on_params && !r->keep_alive) key = hash_combine(key, hash_bytes(m->text.buf.data, m->text.len()));
  return key;
}

// Whether the page of match m (and every layout around it) is the one snapshot p shows: not hidden
// (keep_alive), not leaving (transitions), not replaced by an error boundary.
bool match_showing(const Snapshot* p, const MatchRec* m) {
  if (!p || p->not_found || m->pub.depth >= p->chain.len) return false;
  if (p->boundary != kNone && (p->boundary == kRootBoundary || p->boundary <= m->pub.depth)) return false;
  for (; m; m = m->parent)
    if (match_key(p->chain[m->pub.depth]) != match_key(m)) return false;
  return true;
}

// Whether a scroll container is in a page snapshot p shows (outside the routes: always).
bool scroller_showing(RouterState& s, const Snapshot* p, const ScrollEntry& c) {
  const ScrollOwner* o = c.owner.ptr();
  if (!o || !o->gen) return true;
  const MatchRec* m = match_from_handle(s, o->slot, o->gen);
  return m && match_showing(p, m);
}

// At a commit, before the new location shows: saves the offsets of the containers in pages that
// show into the current entry (hidden kept-alive pages and the pages left keep theirs), and notes
// which containers showed (restore_scroll).
void save_scroll(RouterState& s) {
  HistoryEntry* e = s.count ? &entry_at(s, s.index) : nullptr;
  for (u32 i = 0; i < s.scrollers.len;) {
    ScrollEntry& c = s.scrollers[i];
    Element** el = c.el.ptr();
    if (!el) {
      s.scrollers.remove(i);  // its component unmounted
      continue;
    }
    i++;
    c.was_showing = *el && scroller_showing(s, s.shown, c);
    if (!c.was_showing || !e) continue;
    u32 k = 0;
    while (k < e->scroll_count && e->scroll_id[k] != c.id) k++;
    if (k == e->scroll_count) {
      if (k == kMaxScroll) {
        if (IW_DEBUG && !s.logged_scroll)
          log_info("router: more than %u scroll containers show (use_scroll_restoration): the offsets of the others are "
                   "not saved (logged once)",
                   kMaxScroll);
        s.logged_scroll = true;
        continue;
      }
      e->scroll_id[e->scroll_count++] = c.id;
    }
    e->scroll[k] = (*el)->scroll();
  }
}

// After a commit, once its page is laid out (the provider's layout effect), for the containers in
// pages that show: back and forward restore the entry's offsets; a new entry starts at the top,
// except in pages keep_alive shows again (as they were).
void restore_scroll(RouterState& s) {
  if (!s.restore || !s.shown || chain_loading(s.shown)) return;  // wait for the page's content
  s.restore = false;
  bool pop = s.restore_action == HistoryAction::Pop;
  if (!pop && s.restore_preserve) return;
  HistoryEntry* e = pop && s.restore_entry < s.count ? &entry_at(s, s.restore_entry) : nullptr;
  for (ScrollEntry& c : s.scrollers) {
    Element** el = c.el.ptr();
    if (!el || !*el || (!pop && !c.was_showing) || !scroller_showing(s, s.shown, c)) continue;
    V2 to;
    if (e)
      for (u32 k = 0; k < e->scroll_count; k++)
        if (e->scroll_id[k] == c.id) to = e->scroll[k];
    if (!((*el)->scroll() == to)) scroll_to(*el, to);
  }
}

// ---------------------------------------------------------------------------------------------
// Subscribers

void notify(RouterState& s) {
  if (s.provider.alive()) s.provider.set(s.provider.get() + 1);
}

// Links whose active state changed render again (the others do not).
void update_links(RouterState& s) {
  Str path = s.shown ? s.shown->location.path : Str();
  for (u32 i = 0; i < s.links.len;) {
    LinkEntry& l = s.links[i];
    LinkWatch* w = l.watch.ptr();
    if (!w) {
      s.links.remove_swap(i);
      continue;
    }
    i++;
    bool active = is_active(path, w->target.str(), w->end);
    if (active == w->active) continue;
    w->active = active;
    l.bump.set(l.bump.get() + 1);
  }
}

void keep_match(RouterState& s, MatchRec* m) {
  for (MatchRec*& k : s.kept) {
    if (k->compiled != m->compiled) continue;
    if (k == m) return;
    m->refs++;
    match_release(s, k);
    k = m;
    return;
  }
  m->refs++;
  s.kept.push(m);
}


// The blocked navigation is dropped: its blocker reports Unblocked again (they all render again).
void unblock(RouterState& s) {
  if (!s.has_blocked) return;
  s.has_blocked = false;
  if (BlockerRec* rec = s.blocked_by.ptr()) rec->state = BlockerState::Unblocked;
  for (BlockerEntry& e : s.blockers) e.bump.set(e.bump.get() + 1);
}

// ---------------------------------------------------------------------------------------------
// Relative paths

// out = the absolute path of `to` relative to the route of match `from` (null: outside the routes,
// relative to the root, like React Router).
void resolve_to(Str to, const MatchRec* from, Relative rel, String* out) {
  if (!from || (to.len() && to[0] == '/')) {
    join_path(Str("/"), to, out);
    return;
  }
  if (rel == Relative::Path) {
    join_path(from->pub.pathname, to, out);
    return;
  }
  // Route-relative: leading ".." go up the routes that contribute a path (and the root), from the
  // deepest; the rest resolves below the route reached.
  const MatchRec* lv[kMaxDepth];
  u32 n = 0;
  for (const MatchRec* m = from; m && n < kMaxDepth; m = m->parent)
    if (m->pub.depth == 0 || m->pub.route->path.len()) lv[n++] = m;
  u32 ups = 0;
  while (to.len() >= 2 && to[0] == '.' && to[1] == '.' && (to.len() == 2 || to[2] == '/')) {
    ups++;
    to = sub(to, to.len() == 2 ? 2 : 3);
  }
  Str base = ups >= n ? Str("/") : ups == 0 ? lv[0]->pub.pathname : lv[ups]->pub.pathname_base;
  join_path(base, to, out);
}

// The same from the current location (Router::navigate): its deepest route, or its path when no
// route matched it.
void resolve_from_location(const RouterState& s, Str to, Relative rel, String* out) {
  const Snapshot* p = s.shown;
  if (p && p->chain.len) resolve_to(to, p->chain.last(), rel, out);
  else join_path(p && !(to.len() && to[0] == '/') ? p->path.str() : Str("/"), to, out);
}

// For a Navigator whose match went: the match its route has in the location that shows (its page
// renders with that one now, after other params), or null when the route does not show (its page
// left). Debug builds log the first stale Navigator.
const MatchRec* current_match(RouterState& s, u32 route, Str to) {
  const MatchRec* m = nullptr;
  if (s.shown)
    for (const MatchRec* x : s.shown->chain)
      if (x->compiled == route) m = x;
  if (IW_DEBUG && !s.logged_navigator) {
    s.logged_navigator = true;
    const Route* r = s.routes[route].route;
    log_info("router: a Navigator of \"%.*s\" outlived its match (to \"%.*s\"): %s (logged once)", (int)r->path.len(),
             r->path.ptr, (int)to.len(), to.ptr,
             m ? "relative paths resolve from the route's current match"
               : "its page left, relative paths are ignored");
  }
  return m;
}

// ---------------------------------------------------------------------------------------------
// Navigations

// The match of level `i` (route index ci) of the path in s.segv: a new record whose pathname is a
// copy and whose params point into it.
MatchRec* match_new(RouterState& s, u32 ci, u32 depth, u32 end, u32 base_end, MatchRec* parent) {
  MatchRec* m = match_alloc(s);
  const CompiledRoute& c = s.routes[ci];
  m->compiled = ci;
  m->parent = parent;
  if (parent) parent->refs++;
  u32 off[kMaxSegments + 1];
  for (u32 k = 0; k < end; k++) {
    m->text.append('/');
    off[k] = (u32)m->text.len();
    m->text.append(s.segv[k]);
  }
  off[end] = (u32)m->text.len() + 1;
  if (!end) m->text.append('/');
  const char* base = m->text.buf.data;
  Str text = m->text.str();
  // Cumulative params: each level's own pattern segments, at their positions in the path.
  u32 chain[kMaxDepth];
  u32 n = 0;
  for (u32 k = ci; k != kNone; k = s.routes[k].parent) chain[n++] = k;
  u32 pos = 0;
  for (u32 d = n; d-- > 0;) {
    const CompiledRoute& a = s.routes[chain[d]];
    for (u32 k = 0; k < a.seg_count; k++) {
      const PatternSeg& seg = s.segs[a.seg_begin + k];
      if (seg.kind == SegKind::Param) {
        m->params.push(RouteParam{seg.text, Str(base + off[pos], s.segv[pos].len())});
        pos++;
      } else if (seg.kind == SegKind::Splat) {
        Str rest = pos < end ? Str(base + off[pos], text.len() - off[pos]) : Str();
        m->params.push(RouteParam{Str("*"), rest});
        pos = end;
      } else {
        pos++;
      }
    }
  }
  RouteMatch& p = m->pub;
  p.route = c.route;
  p.pathname = text;
  p.pathname_base = base_end == end ? text : base_end ? Str(base, off[base_end - 1] + s.segv[base_end - 1].len()) : Str("/");
  p.params = Params{m->params.slice()};
  p.depth = depth;
  p.status = c.route->loader ? LoadStatus::Pending : LoadStatus::None;
  return m;
}

// A match of an earlier navigation for the same route, path and parent (its data stays).
MatchRec* reusable(MatchRec* m, u32 ci, Str pathname, const MatchRec* parent, bool fresh) {
  if (!m || m->compiled != ci || m->parent != parent || m->pub.pathname != pathname) return nullptr;
  if (m->pub.status == LoadStatus::Failed || (fresh && m->pub.route->loader)) return nullptr;
  return m;
}

// Matches snap->path and builds its chain, reusing the matches the shown and pending navigations
// and the keep-alive cache have for the same routes and paths (fresh: not those with a loader, so
// every loader runs again).
void build_chain(RouterState& s, Snapshot* snap, bool fresh) {
  u32 splat_at;
  u32 leaf = match_route(s, snap->path.str(), &splat_at);
  if (leaf == kNone) {
    snap->not_found = true;
    return;
  }
  u32 chain[kMaxDepth];
  u32 depth = s.routes[leaf].depth + 1;
  for (u32 k = leaf, i = depth; i-- > 0; k = s.routes[k].parent) chain[i] = k;
  MatchRec* parent = nullptr;
  for (u32 i = 0; i < depth; i++) {
    const CompiledRoute& c = s.routes[chain[i]];
    // A splat level matches the rest of the path; its base is the path before the splat (the
    // route whose own pattern ends with *: it or an ancestor).
    u32 end = c.splat ? s.nseg : c.full_segs;
    u32 base_end = c.full_segs;
    if (c.splat) {
      u32 k = chain[i];
      while (!s.routes[k].seg_count || s.segs[s.routes[k].seg_begin + s.routes[k].seg_count - 1].kind != SegKind::Splat)
        k = s.routes[k].parent;
      base_end = s.routes[k].full_segs - 1;
    }
    String& path = s.scratch;
    path.clear();
    for (u32 k = 0; k < end; k++) {
      path.append('/');
      path.append(s.segv[k]);
    }
    if (!end) path.append('/');
    MatchRec* m = nullptr;
    if (s.shown && i < s.shown->chain.len) m = reusable(s.shown->chain[i], chain[i], path.str(), parent, fresh);
    if (!m && s.pending && i < s.pending->chain.len)
      m = reusable(s.pending->chain[i], chain[i], path.str(), parent, fresh);
    if (!m && c.route->keep_alive)
      for (MatchRec* k : s.kept)
        if (!m) m = reusable(k, chain[i], path.str(), parent, fresh);
    if (m) m->refs++;
    else m = match_new(s, chain[i], i, end, base_end, parent);
    snap->chain.push(m);
    snap->views.push(&m->pub);
    parent = m;
  }
}

void start_load(RouterState& s, MatchRec* m, const Snapshot* snap, u64 state) {
  u32 i = load_alloc(s);
  s.loads[i].m = m;
  m->load = i;
  LoaderArgs args{s.self, m->pub.route, m->pub.params, snap->path.str(), state};
  m->pub.route->loader(args, Load{s.self, i, s.loads[i].gen});
}

// The pending navigation shows: history, the shown snapshot, scroll restoration, links.
void commit(RouterState& s) {
  Snapshot* snap = s.pending;
  if (!snap) return;
  s.pending = nullptr;
  if (s.ui && s.pending_timer.index) s.ui->clear_timer(s.pending_timer);
  s.pending_timer = {};
  Request& r = s.pending_req;
  save_scroll(s);
  HistoryAction action = r.action;
  u32 target = action == HistoryAction::Pop ? find_entry(s, r.pop_key) : kNone;
  if (action == HistoryAction::Pop && target == kNone) action = HistoryAction::Push;  // the entry went meanwhile
  if (action == HistoryAction::Replace && !s.count) action = HistoryAction::Push;
  HistoryEntry* e;
  if (action == HistoryAction::Pop) {
    s.index = target;
    e = &entry_at(s, s.index);
    if (e->path.str() != snap->path.str()) {  // a loader redirected: the entry becomes where it went
      e->path.set(snap->path.str());
      e->state = r.state;
      e->key = s.next_key++;
      e->scroll_count = 0;
    }
  } else {
    e = action == HistoryAction::Push ? &entry_push(s) : &entry_at(s, s.index);
    e->path.set(snap->path.str());
    e->state = r.state;
    if (!(r.revalidate && action == HistoryAction::Replace)) {
      e->key = s.next_key++;
      e->scroll_count = 0;
    }
  }
  snap->location = Location{snap->path.str(), e->state, e->key, s.index, action};
  compute_boundary(snap);
  Snapshot* old = s.shown;
  s.shown = snap;
  for (MatchRec* m : snap->chain)
    if (m->pub.route->keep_alive) keep_match(s, m);
  s.restore = true;
  s.restore_action = action;
  s.restore_entry = s.index;
  s.restore_preserve = r.preserve_scroll;
  if (s.nav_state != NavigationState::Idle) {
    s.nav_state = NavigationState::Idle;
    s.nav_serial++;
  }
  if (!r.revalidate) unblock(s);  // a navigation that was blocked is moot now
  update_links(s);
  notify(s);
  snap_release(s, old);
}

void process(RouterState& s, const Request& r);
void revalidate_now(RouterState& s);

// Processes what was requested meanwhile (the latest request wins), then a revalidation asked for
// meanwhile, and commits a pending navigation whose loads completed meanwhile (an on_cancel
// callback, a blocker's predicate).
void drain(RouterState& s) {
  for (;;) {
    if (s.has_queued) {
      s.has_queued = false;
      swap(s.work, s.queued);
      process(s, s.work);
    } else if (s.revalidate_queued) {
      s.revalidate_queued = false;
      revalidate_now(s);
    } else if (s.pending && !chain_loading(s.pending)) {
      commit(s);
    } else {
      return;
    }
  }
}

// Processes s.work, then the rest (drain).
void run(RouterState& s) {
  s.busy = true;
  process(s, s.work);
  drain(s);
  s.busy = false;
}

// A commit outside request processing (a load completed, the pending timer fired).
void commit_now(RouterState& s) {
  if (s.busy) return;  // run() commits it once the request it processes is done
  s.busy = true;
  commit(s);
  drain(s);
  s.busy = false;
}

// Whether showing m's level before its load completes (its pending component) would unmount a page
// instance that is mounted: the one the location that shows has there (the same route instance at
// every level down to it, each showing its page, like other params of the route), or a kept-alive
// one (hidden, or showing) that rendered its page.
bool keeps_page(const RouterState& s, const MatchRec* m) {
  if (m->pub.route->keep_alive)
    for (const MatchRec* k : s.kept)
      if (k->compiled == m->compiled) return k->pub.status != LoadStatus::Pending;
  const Snapshot* p = s.shown;
  if (!match_showing(p, m)) return false;
  for (const MatchRec* x = m; x; x = x->parent)
    if (p->chain[x->pub.depth]->pub.status == LoadStatus::Pending) return false;  // its pending component shows
  return true;
}

// Whether a navigation still loading may show before its loads complete, with the pending
// components at the levels that load: each of them has one, and none would unmount a page
// (keeps_page; such a navigation waits). ms: the smallest pending_ms of those levels.
bool fallback_ready(const RouterState& s, const Snapshot* p, f32* ms) {
  *ms = 1e30f;
  for (const MatchRec* m : p->chain) {
    if (m->pub.status != LoadStatus::Pending) continue;
    if (!m->pub.route->pending || keeps_page(s, m)) return false;
    *ms = min(*ms, m->pub.route->pending_ms);
  }
  return true;
}

void start(RouterState& s, const Request& r) {
  Snapshot* old = s.pending;
  Snapshot* snap = snap_alloc(s);
  snap->path.append(r.path.str());
  snap->location.path = snap->path.str();
  snap->location.state = r.state;
  snap->location.action = r.action;
  build_chain(s, snap, r.revalidate || s.reload_all);
  s.reload_all = s.revalidate_queued = false;  // this navigation runs every loader: the revalidation is done
  s.pending = snap;
  copy_request(s.pending_req, r);
  u32 id = ++s.pending_id;
  if (s.ui && s.pending_timer.index) s.ui->clear_timer(s.pending_timer);
  s.pending_timer = {};
  snap_release(s, old);  // cancels the loads the new navigation does not need
  s.starting = true;
  s.redirected = false;
  for (MatchRec* m : snap->chain)
    if (m->pub.status == LoadStatus::Pending && !m->load) start_load(s, m, snap, r.state);
  s.starting = false;
  if (s.pending != snap) return;
  if (s.redirected) {  // a loader went elsewhere: that navigation (queued) follows at once
    s.redirected = false;
    return;
  }
  // The first navigation shows at once (pending levels show their pending component, or nothing).
  // A revalidation keeps the page until its loads complete.
  f32 ms;
  bool fallback = !r.revalidate && fallback_ready(s, snap, &ms);
  if (!chain_loading(snap) || r.initial || !s.shown || (fallback && ms <= 0)) {
    commit(s);
    return;
  }
  if (fallback && s.ui) {
    RouterState* sp = &s;
    s.pending_timer = s.ui->set_timeout(
        [sp, id] {
          if (!sp->pending || sp->pending_id != id || sp->busy) return;
          sp->pending_timer = {};
          f32 unused;
          if (!fallback_ready(*sp, sp->pending, &unused)) return;  // a page mounted meanwhile: wait for the loads
          commit_now(*sp);
        },
        ms);
  }
  // A new target: use_navigation renders again even when a navigation was loading already.
  s.nav_state = NavigationState::Loading;
  s.nav_serial++;
  notify(s);
}

// A revalidation (Router::revalidate), when it runs: a navigation that loads starts again (its
// loaders run again, like React Router's), else the shown location loads again in place.
void revalidate_now(RouterState& s) {
  Request& q = s.reval;
  if (s.pending && !s.pending_req.revalidate) {
    copy_request(q, s.pending_req);
    q.skip_blockers = true;  // it went through them
  } else if (s.shown) {
    q.action = HistoryAction::Replace;
    q.path.clear();
    q.path.append(s.shown->path.str());
    q.state = s.shown->location.state;
    q.pop_key = 0;
    q.preserve_scroll = q.revalidate = true;
    q.skip_blockers = q.initial = false;
  } else {
    return;
  }
  start(s, q);
}
// Whether a blocker stops r (it then reports Blocked and keeps r for proceed). Blockers in pages
// that do not show (hidden by keep_alive, leaving) do not block.
bool blocked(RouterState& s, const Request& r) {
  if (!s.shown) return false;
  if (s.has_blocked && !s.blocked_by.ptr()) s.has_blocked = false;  // its blocker unmounted
  BlockerArgs args{s.shown->location, r.path.str(), r.action};
  for (u32 i = 0; i < s.blockers.len;) {
    BlockerEntry b = s.blockers[i];
    BlockerRec* rec = b.rec.ptr();
    if (!rec) {
      s.blockers.remove(i);
      continue;
    }
    i++;
    if (rec->match_gen) {
      const MatchRec* m = match_from_handle(s, rec->match_slot, rec->match_gen);
      if (!m || !match_showing(s.shown, m)) continue;
    }
    if (!(rec->pred ? rec->pred(args) : rec->when)) continue;
    if (BlockerRec* prev = s.has_blocked ? s.blocked_by.ptr() : nullptr) prev->state = BlockerState::Unblocked;
    copy_request(s.blocked, r);
    s.has_blocked = true;
    s.blocked_by = b.rec;
    rec->state = BlockerState::Blocked;
    // The blockers render again (this one is Blocked, one that was may not be anymore).
    for (BlockerEntry& o : s.blockers) o.bump.set(o.bump.get() + 1);
    return true;
  }
  return false;
}

// The pending navigation stops (its loads are cancelled); what shows stays.
void abandon_pending(RouterState& s) {
  Snapshot* p = s.pending;
  if (!p) return;
  s.pending = nullptr;
  if (s.ui && s.pending_timer.index) s.ui->clear_timer(s.pending_timer);
  s.pending_timer = {};
  snap_release(s, p);
  if (s.nav_state != NavigationState::Idle) {
    s.nav_state = NavigationState::Idle;
    s.nav_serial++;
    notify(s);
  }
}

void process(RouterState& s, const Request& r) {
  if (!r.skip_blockers && !r.revalidate && !r.initial && blocked(s, r)) {
    if (r.redirect) abandon_pending(s);  // a blocked redirect: the navigation it moved is over (its load went)
    return;
  }
  start(s, r);
}

// The request buffer to fill: work when idle, queued while a navigation is being processed.
Request& next_request(RouterState& s) {
  Request& q = s.busy ? s.queued : s.work;
  q.path.clear();
  q.action = HistoryAction::Push;
  q.state = 0;
  q.pop_key = 0;
  q.preserve_scroll = q.revalidate = q.skip_blockers = q.initial = q.redirect = false;
  return q;
}

void submit(RouterState& s, Request& q) {
  if (q.action == HistoryAction::Push && s.shown && q.path.str() == s.shown->location.path)
    q.action = HistoryAction::Replace;  // the same location again replaces it
  if (s.busy) {
    s.has_queued = true;
    return;
  }
  run(s);
}

// Submits q (its path set) with the options.
void submit_with(RouterState& s, Request& q, const NavigateOptions& o) {
  q.action = o.replace ? HistoryAction::Replace : HistoryAction::Push;
  q.state = o.state;
  q.preserve_scroll = o.preserve_scroll;
  submit(s, q);
}

// Navigates to `to` relative to the route of match `from` (null: the root).
void navigate_path(RouterState& s, Str to, const MatchRec* from, const NavigateOptions& o) {
  Request& q = next_request(s);
  resolve_to(to, from, o.relative, &q.path);
  submit_with(s, q, o);
}

void go(RouterState& s, i32 delta) {
  if (!delta || !s.count) return;
  u32 base = s.index;  // consecutive back presses while one loads go further back
  if (s.pending && s.pending_req.action == HistoryAction::Pop) {
    u32 k = find_entry(s, s.pending_req.pop_key);
    if (k != kNone) base = k;
  }
  i64 t = (i64)base + delta;
  if (t < 0 || t >= (i64)s.count) return;
  Request& q = next_request(s);
  HistoryEntry& e = entry_at(s, (u32)t);
  q.action = HistoryAction::Pop;
  q.pop_key = e.key;
  q.path.append(e.path.str());
  q.state = e.state;
  submit(s, q);
}

// A load completed (or failed): a showing level updates, the pending navigation may be ready.
void load_done(RouterState& s, MatchRec* m, LoadStatus status) {
  load_free_slot(s, m->load);
  m->load = 0;
  m->pub.status = status;
  m->version++;
  if (s.shown && chain_has(s.shown, m)) {
    s.shown->version++;
    compute_boundary(s.shown);
    notify(s);
  }
  // While starting, start() decides once every loader was called.
  if (!s.starting && s.pending && chain_has(s.pending, m) && !chain_loading(s.pending)) commit_now(s);
}

// ---------------------------------------------------------------------------------------------
// Keys and mouse buttons (document listeners of the provider)

// A modal layer open (Document::modal: a dialog) holds both: what is below it is inert.
void on_key(RouterState& s, const Document* doc, Event& e) {
  if (e.prevented || doc->modal || e.mods != platform::ModAlt) return;
  if (e.key != platform::Key::Left && e.key != platform::Key::Right) return;
  if (editable_detail::editable_target(e.target)) return;  // the text input's (word movement on macOS)
  e.prevent_default();
  go(s, e.key == platform::Key::Left ? -1 : 1);
}

// The back (X1) and forward (X2) buttons' bits in RouterState::modal_buttons, 0 for other buttons.
u8 back_forward_bit(const Event& e) {
  return e.button == platform::MouseButton::X1 ? 1 : e.button == platform::MouseButton::X2 ? 2 : 0;
}

// A back or forward button pressed while a modal layer is open does nothing on its release, even
// when the press closed the layer (a press on a dialog's backdrop dismisses it; the layer goes in
// the next frame). A capture listener: it hears the press before any handler can stop it.
void on_press(RouterState& s, const Document* doc, Event& e) {
  u8 bit = back_forward_bit(e);
  s.modal_buttons = (u8)(doc->modal ? s.modal_buttons | bit : s.modal_buttons & ~bit);
}

void on_button(RouterState& s, const Document* doc, Event& e) {
  u8 bit = back_forward_bit(e);
  if (!bit) return;
  bool pressed_under_modal = s.modal_buttons & bit;
  s.modal_buttons &= (u8)~bit;
  if (pressed_under_modal || e.prevented || doc->modal) return;
  e.prevent_default();
  go(s, bit == 1 ? -1 : 1);
}

// ---------------------------------------------------------------------------------------------
// Contexts

struct RouterCtx {
  RouterState* s = nullptr;
  bool operator==(const RouterCtx&) const = default;
};
// The snapshot a subtree shows and the level its Outlet renders.
struct RouteCtx {
  Snapshot* snap = nullptr;
  u32 version = 0;
  u32 level = 0;
  bool operator==(const RouteCtx&) const = default;
};
// The match of the route a page belongs to.
struct MatchCtx {
  MatchRec* m = nullptr;
  u32 version = 0;
  bool operator==(const MatchCtx&) const = default;
};
struct NavCtx {
  u32 serial = 0;
  bool operator==(const NavCtx&) const = default;
};

const Context<RouterCtx> kRouterContext{};
const Context<RouteCtx> kRouteContext{};
const Context<MatchCtx> kMatchContext{};
const Context<NavCtx> kNavContext{};

const Location& empty_location() {
  static const Location l = {Str("/")};
  return l;
}

// ---------------------------------------------------------------------------------------------
// Outlets

struct OutletSlot {
  u64 key = 0;
  Snapshot* snap = nullptr;  // a reference: what the page shows (frozen once it leaves)
  u32 level = 0;
  bool active = false;   // the current page
  bool exiting = false;  // transitions: leaving until its exit animation ends
  bool kept = false;     // keep_alive: stays mounted (hidden) when inactive
};

struct OutletState {
  RouterState* s = nullptr;
  Array<OutletSlot> slots;
  // References the slots stopped holding, dropped once the render pass that stopped using them
  // committed (the pages that left unmounted with their views valid): the Outlet's effect.
  Array<Snapshot*> dead;
  u32 dead_serial = 0;
  OutletState() = default;
  OutletState(OutletState&&) = default;
  ~OutletState() {
    for (OutletSlot& x : slots) snap_release(*s, x.snap);
    for (Snapshot* p : dead) snap_release(*s, p);
  }
  void drop_later(Snapshot* p) {
    dead.push(p);
    dead_serial++;
  }
};

void drop_dead(Ref<OutletState> outlet) {
  OutletState* o = outlet.ptr();
  if (!o) return;
  for (Snapshot* p : o->dead) snap_release(*o->s, p);
  o->dead.clear();
}

constexpr u64 kNotFoundKey = 0x6e6f74666f756e64ull;
constexpr u64 kErrorKey = 0x726f75746572726full;

// What level d of snap shows: its slot key. False when nothing shows there.
bool slot_key(const Snapshot* snap, u32 d, u64* key) {
  if (d == 0 && snap->not_found) {
    *key = kNotFoundKey;
    return true;
  }
  if (d == 0 && snap->boundary == kRootBoundary) {
    *key = kErrorKey;
    return true;
  }
  if (d >= snap->chain.len) return false;
  *key = match_key(snap->chain[d]);
  return true;
}

// Brings an Outlet's slots up to date with the snapshot its level shows (a frozen snapshot shows
// the same as before: nothing changes).
void outlet_sync(OutletState& o, Snapshot* snap, u32 d, bool transitions) {
  u64 key = 0;
  bool has = slot_key(snap, d, &key);
  for (u32 i = 0; i < o.slots.len;) {
    OutletSlot& x = o.slots[i];
    if (x.active && !(has && x.key == key)) {
      x.active = false;
      x.exiting = transitions;
      if (!x.kept && !transitions) {
        o.drop_later(x.snap);
        o.slots.remove(i);
        continue;
      }
    }
    i++;
  }
  if (!has) return;
  for (OutletSlot& x : o.slots) {
    if (x.key != key) continue;
    if (x.snap != snap) {
      snap_ref(snap);
      o.drop_later(x.snap);
      x.snap = snap;
    }
    x.active = true;
    x.exiting = false;
    return;
  }
  OutletSlot& x = o.slots.emplace();
  x.key = key;
  x.snap = snap;
  snap_ref(snap);
  x.level = d;
  x.active = true;
  x.kept = d < snap->chain.len && !snap->not_found && snap->chain[d]->pub.route->keep_alive;
}

// A slot's exit ended: it goes, or hides (keep_alive).
void slot_exited(Ref<OutletState> outlet, StateHandle<u32> bump, u64 key) {
  OutletState* o = outlet.ptr();
  if (!o) return;
  for (u32 i = 0; i < o->slots.len; i++) {
    OutletSlot& x = o->slots[i];
    if (x.key != key || x.active) continue;
    if (x.kept) {
      x.exiting = false;
    } else {
      o->drop_later(x.snap);
      o->slots.remove(i);
    }
    break;
  }
  bump.set(bump.get() + 1);
}

Node* DefaultError() {
  RouteError e = use_route_error();
  return div("flex flex-col gap-1 p-6 text-sm",
                txt("font-medium", e.not_found ? Str("Not found") : Str("Something went wrong")),
                txt("text-muted-foreground", e.not_found ? e.path : e.message));
}

// The page of level d: the route's component, its pending or error component, an Outlet for a
// route without component, the router's not-found or error page at the top.
Node* page_node(RouterState& s, const Snapshot* snap, u32 d, const MatchRec* m) {
  if (d == 0 && snap->not_found) {
    PageFn f = s.options.not_found ? s.options.not_found : s.options.error ? s.options.error : DefaultError;
    return component(f);
  }
  if (d == 0 && snap->boundary == kRootBoundary) return component(s.options.error ? s.options.error : DefaultError);
  if (!m) return nullptr;
  const Route* r = m->pub.route;
  if (snap->boundary == d) return component(r->error);
  if (m->pub.status == LoadStatus::Pending) return r->pending ? component(r->pending) : nullptr;
  return r->component ? component(r->component) : Outlet();
}

// The element wrapping a page, with what its hooks read. A page that is not open (leaving with its
// exit animation, or hidden by keep_alive) is inert: it paints above the entering page while it
// fades (opacity makes it a stacking context), but the pointer, the focus and assistive technology
// reach the entering page.
Node* slot_node(RouterState& s, Snapshot* snap, u32 d, Str classes, bool open) {
  MatchRec* m = d < snap->chain.len && !snap->not_found ? snap->chain[d] : nullptr;
  Node* page = page_node(s, snap, d, m);
  Node* n = div(classes, provide(kMatchContext, MatchCtx{m, m ? m->version : 0},
                                       provide(kRouteContext, RouteCtx{snap, snap->version, d + 1}, page)))
                ->data("slot", "route")
                ->data("state", open ? Str("open") : Str("closed"));
  if (!open) n->attr("inert", "");
  return n;
}

struct SlotProps {
  RouterState* s = nullptr;
  Snapshot* snap = nullptr;
  u32 version = 0;
  u32 level = 0;
  u64 key = 0;
  Str classes;
  Ref<OutletState> outlet;
  StateHandle<u32> bump;
  bool present = false;
  bool kept = false;
  bool operator==(const SlotProps& o) const {
    return s == o.s && snap == o.snap && version == o.version && level == o.level && key == o.key &&
           detail::same_view(classes, o.classes) && present == o.present && kept == o.kept &&
           outlet.index == o.outlet.index && outlet.gen == o.outlet.gen && bump.index == o.bump.index &&
           bump.gen == o.bump.gen;
  }
};

// A page of an Outlet with transitions: present while it is the current page, kept mounted while
// its exit animation runs (then hidden when kept alive).
Node* SlotView(const SlotProps& p) {
  Ref<OutletState> outlet = p.outlet;
  StateHandle<u32> bump = p.bump;
  u64 key = p.key;
  PresenceState ps = use_presence(p.present, [outlet, bump, key] { slot_exited(outlet, bump, key); });
  if (!ps.mounted && !p.kept) return nullptr;
  Node* n = slot_node(*p.s, p.snap, p.level, p.classes, ps.open)->ref(ps.ref);
  if (!ps.mounted) n->attr("hidden", "");
  return n;
}

// A held reference to the snapshot a provider shows (released when it changes or unmounts).
struct SnapshotHold {
  RouterState* s = nullptr;
  Snapshot* snap = nullptr;
  SnapshotHold() = default;
  SnapshotHold(SnapshotHold&&) = default;
  ~SnapshotHold() {
    if (s) snap_release(*s, snap);
  }
  void set(RouterState* state, Snapshot* p) {
    if (p == snap && state == s) return;
    snap_ref(p);
    if (s) snap_release(*s, snap);
    s = state;
    snap = p;
  }
};

// The provider's effect: the window-level keys and mouse buttons, and what the router keeps of
// the provider until it unmounts.
void provider_mounted(RouterState* s, Document* doc, u32* keys, u32* buttons) {
  *keys = add_document_listener(doc, EventType::KeyDown, [s, doc](Event& e) { on_key(*s, doc, e); });
  *buttons = add_document_listener(doc, EventType::PointerUp, [s, doc](Event& e) { on_button(*s, doc, e); });
}

// The presses of the back and forward buttons (on_press), from an effect of their own: the cleanup
// of provider_mounted's holds no more captures.
u32 provider_presses(RouterState* s, Document* doc) {
  return add_document_listener(doc, EventType::PointerDown, [s, doc](Event& e) { on_press(*s, doc, e); }, true);
}

void provider_unmounted(RouterState* s, Document* doc, u32 keys, u32 buttons, StateHandle<u32> version) {
  remove_document_listener(doc, keys);
  remove_document_listener(doc, buttons);
  if (s->provider.index == version.index && s->provider.gen == version.gen) {
    if (s->ui && s->pending_timer.index) s->ui->clear_timer(s->pending_timer);
    s->pending_timer = {};
    s->provider = {};
    s->ui = nullptr;
  }
}

}  // namespace router_detail

using namespace router_detail;

// ---------------------------------------------------------------------------------------------
// Components

Node* router_detail::ProviderView(const ProviderProps& p) {
  StateHandle<u32> version = use_state(0u);
  Ref<SnapshotHold> hold = use_ref(SnapshotHold{});
  RouterState* s = p.router ? p.router->s_ : nullptr;
  Document* doc = document();
  use_effect(
      [s, doc, version] {
        u32 keys = 0, buttons = 0;
        if (s && doc) provider_mounted(s, doc, &keys, &buttons);
        return [s, doc, keys, buttons, version] {
          if (s && doc) provider_unmounted(s, doc, keys, buttons, version);
        };
      },
      s);
  use_effect(
      [s, doc] {
        u32 presses = s && doc ? provider_presses(s, doc) : 0;
        return [doc, presses] {
          if (presses) remove_document_listener(doc, presses);
        };
      },
      s);
  use_layout_effect(
      [s] {
        if (s) restore_scroll(*s);
      },
      version.get());
  if (!s) return nullptr;
  s->provider = version;
  s->ui = &current_ui();
  hold.get().set(s, s->shown);
  Slice<const Node* const> kids = children();
  Node* content = kids.len ? fragment(kids) : Outlet();
  Snapshot* shown = s->shown;
  return provide(kRouterContext, RouterCtx{s},
                    provide(kNavContext, NavCtx{s->nav_serial},
                               provide(kRouteContext, RouteCtx{shown, shown ? shown->version : 0, 0}, content)));
}

Node* router_detail::OutletView(const OutletProps& p) {
  const RouteCtx& ctx = use_context(kRouteContext);
  RouterState* s = use_context(kRouterContext).s;
  Ref<OutletState> st = use_ref(OutletState{});
  StateHandle<u32> bump = use_state(0u);
  (void)bump.get();
  OutletState& o = st.get();
  if (s && ctx.snap) {
    o.s = s;
    outlet_sync(o, ctx.snap, ctx.level, p.transitions);
  }
  use_effect([st] { drop_dead(st); }, o.dead_serial);
  if (!s || !ctx.snap) return nullptr;
  Str classes = p.classes.len() ? p.classes : Str("contents");
  RouterState& rs = *s;
  if (p.transitions) {
    return map(o.slots, [&](const OutletSlot& x) -> Node* {
      return component(SlotView, SlotProps{.s = s,
                                      .snap = x.snap,
                                      .version = x.snap->version,
                                      .level = x.level,
                                      .key = x.key,
                                      .classes = classes,
                                      .outlet = st,
                                      .bump = bump,
                                      .present = x.active,
                                      .kept = x.kept})
          ->key(x.key);
    });
  }
  return map(o.slots, [&](const OutletSlot& x) -> Node* {
    Node* n = slot_node(rs, x.snap, x.level, classes, x.active)->key(x.key);
    if (!x.active) n->attr("hidden", "");
    return n;
  });
}

Node* router_detail::LinkView(const LinkProps& p) {
  return link_anchor(el(Tag::A, p.classes, children()), use_link(p));
}

LinkBehavior use_link(const LinkProps& p, Site site) {
  HookScope scope(site);
  RouterState* s = use_context(kRouterContext).s;
  const MatchCtx& mc = use_context(kMatchContext);
  Ref<LinkWatch> watch = use_ref(LinkWatch{});
  StateHandle<u32> bump = use_state(0u);
  (void)bump.get();
  LinkWatch& w = watch.get();
  if (s) {
    if (p.route) route_path(*p.route, {}, &w.target);
    else resolve_to(p.to, mc.m, p.relative, &w.target);
    w.end = p.end;
    w.active = s->shown && is_active(s->shown->location.path, w.target.str(), p.end);
    if (!w.registered) {
      w.registered = true;
      s->links.push(LinkEntry{watch, bump});
    }
  }
  LinkBehavior b;
  b.href = str(w.target.str());
  b.active = w.active;
  bool replace = p.replace, preserve = p.preserve_scroll;
  u64 state = p.state;
  b.on_click = [s, watch, state, replace, preserve](Event& e) {
    LinkWatch* lw = watch.ptr();
    if (!s || !lw || e.prevented) return;  // a handler inside the link took the click
    e.prevent_default();
    navigate_path(*s, lw->target.str(), nullptr, {.replace = replace, .state = state, .preserve_scroll = preserve});
  };
  return b;
}

Node* link_anchor(Node* a, const LinkBehavior& b) {
  a->attr("href", b.href)->data("active", b.active ? Str("true") : Str("false"));
  if (b.active) a->aria("current", "page");
  return a->on(EventType::Click, b.on_click);
}

// ---------------------------------------------------------------------------------------------
// Hooks

Router* use_router(Site site) {
  HookScope scope(site);
  RouterState* s = use_context(kRouterContext).s;
  return s ? s->self : nullptr;
}

const Location& use_location(Site site) {
  HookScope scope(site);
  const RouteCtx& c = use_context(kRouteContext);
  return c.snap ? c.snap->location : empty_location();
}

Params use_params(Site site) {
  HookScope scope(site);
  const MatchCtx& c = use_context(kMatchContext);
  return c.m ? c.m->pub.params : Params{};
}

const RouteMatch* use_route(Site site) {
  HookScope scope(site);
  const MatchCtx& c = use_context(kMatchContext);
  return c.m ? &c.m->pub : nullptr;
}

Slice<const RouteMatch* const> use_matches(Site site) {
  HookScope scope(site);
  const RouteCtx& c = use_context(kRouteContext);
  return c.snap ? c.snap->views.slice() : Slice<const RouteMatch* const>();
}

Navigator use_navigate(Site site) {
  HookScope scope(site);
  RouterState* s = use_context(kRouterContext).s;
  const MatchCtx& c = use_context(kMatchContext);
  Navigator n;
  if (!s) return n;
  n.router = s->self;
  if (c.m) {
    n.from_index = c.m->slot;
    n.from_gen = c.m->gen;
    n.from_route = c.m->compiled + 1;
  }
  return n;
}

Navigation use_navigation(Site site) {
  HookScope scope(site);
  RouterState* s = use_context(kRouterContext).s;
  (void)use_context(kNavContext);  // renders again when the navigation state changes
  return s ? s->self->navigation() : Navigation{};
}

RouteError use_route_error(Site site) {
  HookScope scope(site);
  const RouteCtx& c = use_context(kRouteContext);
  RouteError e;
  const Snapshot* snap = c.snap;
  if (!snap) return e;
  e.path = snap->path.str();
  if (snap->not_found) {
    e.not_found = true;
    e.message = "not found";
  } else if (snap->failed != kNone) {
    const MatchRec* m = snap->chain[snap->failed];
    e.message = m->pub.error;
    e.route = m->pub.route;
  }
  return e;
}

namespace router_detail {
Blocker blocker_hook(bool when, Fn<bool(const BlockerArgs&)> pred) {
  RouterState* s = use_context(kRouterContext).s;
  const MatchCtx& mc = use_context(kMatchContext);
  Ref<BlockerRec> rec = use_ref(BlockerRec{});
  StateHandle<u32> bump = use_state(0u);
  (void)bump.get();
  BlockerRec& r = rec.get();
  r.when = when;
  r.pred = pred;
  r.match_slot = mc.m ? mc.m->slot : 0;
  r.match_gen = mc.m ? mc.m->gen : 0;
  Blocker b;
  if (!s) return b;
  if (!r.registered) {
    r.registered = true;
    s->blockers.push(BlockerEntry{rec, bump});
  }
  b.router = s->self;
  b.index = rec.index;
  b.gen = rec.gen;
  b.state = r.state;
  if (r.state == BlockerState::Blocked && s->has_blocked) b.action = s->blocked.action;
  return b;
}
}  // namespace router_detail

Blocker use_blocker(bool when, Site site) {
  HookScope scope(site);
  return blocker_hook(when, nullptr);
}

Blocker use_blocker_if(Fn<bool(const BlockerArgs&)> should_block, Site site) {
  HookScope scope(site);
  return blocker_hook(false, should_block);
}

Ref<Element*> use_scroll_restoration(Site site) {
  HookScope scope(site);
  RouterState* s = use_context(kRouterContext).s;
  const MatchCtx& mc = use_context(kMatchContext);
  Ref<Element*> el = use_ref<Element*>(nullptr);
  Ref<ScrollOwner> owner = use_ref(ScrollOwner{});
  ScrollOwner& o = owner.get();
  o.slot = mc.m ? mc.m->slot : 0;  // the page it is in (the match changes with params)
  o.gen = mc.m ? mc.m->gen : 0;
  if (s && !o.registered) {
    o.registered = true;
    u64 id = hash_combine(hash_bytes(site.file, strlen(site.file)), ((u64)site.line << 32) | site.column);
    id = hash_combine(id, mc.m ? mc.m->compiled + 1 : 0);
    s->scrollers.push(ScrollEntry{.el = el, .owner = owner, .id = id});
  }
  return el;
}

const RouteMatch* router_detail::loader_match(const Route* route, Site site) {
  HookScope scope(site);
  const MatchCtx& c = use_context(kMatchContext);
  const MatchRec* m = c.m;
  if (route)
    while (m && m->pub.route != route) m = m->parent;
  return m ? &m->pub : nullptr;
}

void router_detail::wrong_loader_data(const RouteMatch* m) {
  static bool logged = false;
  if (logged || !IW_DEBUG) return;
  logged = true;
  if (!m) log_info("router: use_loader_data outside a route (a default value; later ones are not logged)");
  else
    log_info("router: use_loader_data: route \"%.*s\" has no loader value of that type (a default value; later ones are not "
             "logged)",
             (int)m->route->path.len(), m->route->path.ptr);
}

// ---------------------------------------------------------------------------------------------
// Params, loads, navigators, blockers

Str Params::get(Str name) const {
  for (const RouteParam& p : list)
    if (p.name == name) return p.value;
  return {};
}

bool Load::active() const { return router && load_live(*router->s_, index, gen) != nullptr; }

void* Load::begin_resolve(usize size, usize align) const {
  if (!router) return nullptr;
  RouterState& s = *router->s_;
  MatchRec* m = load_live(s, index, gen);
  if (!m) return nullptr;
  if (align > 16) {
    log_info("router: loader values are aligned to 16 bytes at most (value dropped)");
    return nullptr;
  }
  data_release(s, m);
  m->data = data_alloc(s, size);
  m->data_size = (u32)size;
  return m->data;
}

void Load::end_resolve(const void* type, void (*dtor)(void*)) const {
  RouterState& s = *router->s_;
  MatchRec* m = load_live(s, index, gen);
  if (!m) return;
  m->data_dtor = dtor;
  m->pub.data = m->data;
  m->pub.data_type = type;
  load_done(s, m, LoadStatus::Done);
}

void Load::resolve() const {
  if (!router) return;
  if (MatchRec* m = load_live(*router->s_, index, gen)) load_done(*router->s_, m, LoadStatus::Done);
}

void Load::reject(Str message) const {
  if (!router) return;
  MatchRec* m = load_live(*router->s_, index, gen);
  if (!m) return;
  m->error.clear();
  m->error.append(message);
  m->pub.error = m->error.str();
  load_done(*router->s_, m, LoadStatus::Failed);
}

void Load::redirect(Str to) const {
  if (!router) return;
  RouterState& s = *router->s_;
  MatchRec* m = load_live(s, index, gen);
  if (!m) return;
  load_free_slot(s, m->load);  // this load is over
  m->load = 0;
  bool navigating = s.pending && chain_has(s.pending, m);
  if (!navigating && !(!s.pending && s.shown && chain_has(s.shown, m))) {
    // A load of a page that does not show (kept alive, leaving), or of a location a navigation
    // leaves: stale. The match loads again if a navigation needs it.
    if (IW_DEBUG)
      log_info("router: a loader of \"%.*s\" redirected after its location stopped loading or showing (ignored)",
               (int)m->pub.pathname.len(), m->pub.pathname.ptr);
    return;
  }
  if (navigating && s.starting) s.redirected = true;
  Request& q = next_request(s);
  resolve_to(to, m, Relative::Route, &q.path);
  if (navigating) {
    // The navigation goes there instead: a push pushes the redirect's location, back and forward
    // land on their entry, which becomes the redirect's location. Blockers passed it already, but
    // not a revalidation, which does not ask them.
    q.action = s.pending_req.action;
    q.pop_key = s.pending_req.pop_key;
    q.preserve_scroll = s.pending_req.preserve_scroll && !s.pending_req.revalidate;  // another page
    q.skip_blockers = !s.pending_req.revalidate;
    q.redirect = true;
  } else {
    q.action = HistoryAction::Replace;  // the location that shows redirects (its blockers decide)
  }
  submit(s, q);
}

void Load::on_cancel(Fn<void()> fn) const {
  if (!router || !load_live(*router->s_, index, gen)) return;
  router->s_->loads[index].on_cancel = fn;
}

void Navigator::operator()(Str to, const NavigateOptions& o) const {
  if (!router) return;
  RouterState& s = *router->s_;
  const MatchRec* from = nullptr;
  if (from_route) {
    from = match_from_handle(s, from_index, from_gen);
    // Its match went: the page renders with another one now (other params), or it left.
    if (!from) from = current_match(s, from_route - 1, to);
    if (!from && !(to.len() && to[0] == '/')) return;
  }
  navigate_path(s, to, from, o);
}

void Navigator::operator()(const Route& r, const NavigateOptions& o) const {
  if (router) router->navigate(r, o);
}

void Navigator::go(i32 delta) const {
  if (router) router->go(delta);
}

namespace router_detail {
void blocker_resolve(const Blocker& b, bool proceed) {
  if (!b.router) return;
  RouterState& s = *b.router->s_;
  if (!s.has_blocked || s.blocked_by.index != b.index || s.blocked_by.gen != b.gen) return;
  unblock(s);
  if (!proceed) return;
  Request& q = next_request(s);
  copy_request(q, s.blocked);
  q.skip_blockers = true;  // back and forward find their entry by key when they commit
  submit(s, q);
}
}  // namespace router_detail

void Blocker::proceed() const { blocker_resolve(*this, true); }
void Blocker::reset() const { blocker_resolve(*this, false); }

Str Blocker::next_path() const {
  if (!router) return {};
  const RouterState& s = *router->s_;
  bool mine = s.has_blocked && s.blocked_by.index == index && s.blocked_by.gen == gen;
  return mine ? s.blocked.path.str() : Str();
}

// ---------------------------------------------------------------------------------------------
// Paths of routes

bool route_path(const Route& r, Slice<const Str> values, String* out) {
  const Route* chain[kMaxDepth];
  u32 n = 0;
  for (const Route* p = &r; p && n < kMaxDepth; p = p->parent) chain[n++] = p;
  out->clear();
  bool ok = true;
  u32 v = 0;
  for (u32 i = n; i-- > 0;) {
    Str path = chain[i]->index ? Str() : chain[i]->path;
    Str parts[kMaxSegments];
    u32 count = 0;
    split_path(path, parts, &count);
    for (u32 k = 0; k < count; k++) {
      Str seg = parts[k];
      bool param = seg[0] == ':', splat = seg == Str("*");
      if (!param && !splat) {
        out->append('/');
        out->append(seg);
        continue;
      }
      Str value = v < values.len ? values[v] : Str();
      v++;
      if (value.len()) {
        out->append('/');
        out->append(value[0] == '/' ? sub(value, 1) : value);
      } else if (param) {
        ok = false;
        out->append('/');
        out->append(seg);
      }
    }
  }
  if (!out->len()) out->append('/');
  return ok;
}

namespace router_detail {
String& href_buffer() {
  static String buffer;  // reused: hrefs allocate nothing in steady state
  return buffer;
}
}  // namespace router_detail

Str router_detail::format_href(const Route& r, Slice<const Str> values) {
  String& b = href_buffer();
  route_path(r, values, &b);
  return str(b.str());
}

Str href(const Route& r) { return format_href(r, {}); }

// ---------------------------------------------------------------------------------------------
// Router

Router::Router(Slice<const Route* const> routes, const RouterOptions& o) {
  s_ = heap_new<RouterState>();
  RouterState& s = *s_;
  s.self = this;
  s.options = o;
  s.initial.append(o.initial);
  s.options.initial = s.initial.str();
  s.ring.resize(max<u32>(o.max_history, 1));
  compile(s, routes);
  Request& q = next_request(s);
  join_path(Str("/"), s.initial.str(), &q.path);
  q.state = o.initial_state;
  q.initial = true;
  submit(s, q);
}

Router::~Router() {
  RouterState& s = *s_;
  if (IW_DEBUG && s.provider.alive()) log_info("router: destroyed while its RouterProvider is mounted (unmount the UI first)");
  if (s.ui && s.pending_timer.index && s.provider.alive()) s.ui->clear_timer(s.pending_timer);
  snap_release(s, s.pending);
  s.pending = nullptr;
  snap_release(s, s.shown);
  s.shown = nullptr;
  for (MatchRec* m : s.kept) match_release(s, m);
  s.kept.clear();
  for (MatchRec* m : s.match_table) {
    if (m->load) load_cancel(s, m);
    data_release(s, m);
    heap_delete(m);
  }
  for (Snapshot* p : s.snapshots) heap_delete(p);
  for (void*& head : s.data_free) {
    while (head) {
      void* next = *(void**)head;
      heap_free(head);
      head = next;
    }
  }
  heap_delete(s_);
  s_ = nullptr;
}

void Router::navigate(Str to, const NavigateOptions& o) {
  RouterState& s = *s_;
  Request& q = next_request(s);
  resolve_from_location(s, to, o.relative, &q.path);
  submit_with(s, q, o);
}

void Router::navigate(const Route& r, const NavigateOptions& o) { navigate_route(r, {}, o); }

void Router::navigate_route(const Route& r, Slice<const Str> values, const NavigateOptions& o) {
  RouterState& s = *s_;
  Request& q = next_request(s);
  if (!route_path(r, values, &q.path)) log_info("router: navigate to \"%s\" without a value for each param", q.path.c_str());
  submit_with(s, q, o);
}

void Router::go(i32 delta) { router_detail::go(*s_, delta); }

bool Router::can_go(i32 delta) const {
  i64 t = (i64)s_->index + delta;
  return s_->count && t >= 0 && t < (i64)s_->count;
}

void Router::revalidate() {
  RouterState& s = *s_;
  s.reload_all = s.revalidate_queued = true;
  if (s.busy) return;  // runs once the request being processed is done (drain)
  s.busy = true;
  drain(s);
  s.busy = false;
}

const Location& Router::location() const { return s_->shown ? s_->shown->location : empty_location(); }

Slice<const RouteMatch* const> Router::matches() const {
  return s_->shown ? s_->shown->views.slice() : Slice<const RouteMatch* const>();
}

Navigation Router::navigation() const {
  Navigation n;
  const RouterState& s = *s_;
  n.state = s.nav_state;
  if (s.nav_state == NavigationState::Loading && s.pending) {
    n.path = s.pending->path.str();
    n.action = s.pending_req.action;
  }
  return n;
}

u32 Router::history_length() const { return s_->count; }

const Route* Router::match(Str path, Params* params) {
  RouterState& s = *s_;
  u32 splat_at;
  u32 leaf = match_route(s, path, &splat_at);
  if (leaf == kNone) return nullptr;
  if (params) {
    s.match_params.clear();
    u32 chain[kMaxDepth];
    u32 n = 0;
    for (u32 k = leaf; k != kNone; k = s.routes[k].parent) chain[n++] = k;
    u32 pos = 0;
    for (u32 d = n; d-- > 0;) {
      const CompiledRoute& a = s.routes[chain[d]];
      for (u32 k = 0; k < a.seg_count; k++) {
        const PatternSeg& seg = s.segs[a.seg_begin + k];
        if (seg.kind == SegKind::Param) {
          s.match_params.push(RouteParam{seg.text, s.segv[pos++]});
        } else if (seg.kind == SegKind::Splat) {
          Str rest;
          if (pos < s.nseg) {
            const char* from = s.segv[pos].ptr;
            rest = Str(from, (usize)(s.segv[s.nseg - 1].ptr + s.segv[s.nseg - 1].len() - from));
          }
          s.match_params.push(RouteParam{Str("*"), rest});
          pos = s.nseg;
        } else {
          pos++;
        }
      }
    }
    *params = Params{s.match_params.slice()};
  }
  return s.routes[leaf].route;
}

}  // namespace iw::ui
