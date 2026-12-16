// ui/tree: components, hooks, reconciliation, memo, the purity check and the testing toolkit, plus
// benchmarks (their numbers print with -v).
#include "test.h"
#include "ui/tree.h"
#include "ui/region_data.h"
#include "ui/testing.h"
#include "screen_error_count.h"
#include "ui/diagnostics_internal.h"

#include <stdio.h>

#if IW_OS_WINDOWS
extern "C" __declspec(dllimport) wchar_t* __stdcall GetCommandLineW(void);
#elif IW_OS_MACOS
extern "C" char*** _NSGetArgv(void);
extern "C" int* _NSGetArgc(void);
#endif

namespace iw::test_ui_tree {

using namespace ui;
using platform::Key;
using ui::testing::Match;
using ui::testing::Role;
using ui::testing::Screen;

// The runner prints test times with -v; benchmark details print with -v too.
static bool verbose() {
  static i32 v = -1;
  if (v >= 0) return v != 0;
  v = 0;
#if IW_OS_WINDOWS
  const wchar_t* c = GetCommandLineW();
  for (const wchar_t* p = c; p && *p; p++)
    if (p > c && p[-1] == L' ' && p[0] == L'-' && p[1] == L'v' && (p[2] == 0 || p[2] == L' ')) v = 1;
#elif IW_OS_MACOS
  int argc = *_NSGetArgc();
  char** argv = *_NSGetArgv();
  for (int i = 1; i < argc; i++)
    if (strcmp(argv[i], "-v") == 0) v = 1;
#else
  if (FILE* f = fopen("/proc/self/cmdline", "rb")) {
    char buf[4096];
    usize n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    for (usize i = 0; i < n; i += strlen(buf + i) + 1)
      if (strcmp(buf + i, "-v") == 0) v = 1;
  }
#endif
  return v != 0;
}

static void bench(const char* fmt, ...) IW_PRINTF(1, 2);
static void bench(const char* fmt, ...) {
  if (!verbose()) return;
  va_list args;
  va_start(args, fmt);
  printf("  [bench] ");
  vprintf(fmt, args);
  printf("\n");
  va_end(args);
}

// Mean time of one call in the fastest of `batches` batches of `per_batch` calls, in ms: robust to
// other processes competing for the machine.
template<typename F> static f64 best_of(u32 batches, u32 per_batch, F&& f) {
  f64 best = 1e30;
  for (u32 b = 0; b < batches; b++) {
    u64 t0 = time_ns();
    for (u32 i = 0; i < per_batch; i++) f();
    best = min(best, ms_since(t0) / per_batch);
  }
  return best;
}

static void route_errors(Screen& s) {
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
}

static u32 dirty_bits(const Element* el) {
  u32 bits = el->dirty;
  for (const Element* c = el->first; c; c = c->next) bits |= dirty_bits(c);
  return bits;
}

static Element* nth(Element* parent, u32 i) {
  Element* e = parent ? parent->first : nullptr;
  while (e && i--) e = e->next;
  return e;
}

// ------------------------------------------------------------------------------------------
// Hooks

static u32 g_counter_renders = 0;

#if IW_DEBUG
static Node* RetryCounter() {
  auto n = use_state(0);
  if (n.get() < 79) n.set(n.get() + 1);
  return div("", fmt("%d", n.get()));
}

TEST(ui_tree_render_retry_warning_once_per_instance) {
  Screen s;
  static u32 warnings;
  warnings = 0;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "while rendering")) warnings++;
  };
  s.mount(RetryCounter);
  EXPECT_EQ(warnings, 1);
  EXPECT(s.get_by_text("79"));
  s.ui.unmount();
  s.mount(RetryCounter);
  iw_test_log_observer = nullptr;
  EXPECT_EQ(warnings, 2);
  EXPECT(s.get_by_text("79"));
}

static Node* EndlessRetry() {
  auto n = use_state(0);
  n.set(n.get() + 1);
  return nullptr;
}

TEST(ui_tree_render_retry_warning_explains_runaway_once) {
  Screen s;
  static u32 lines, attributed;
  lines = attributed = 0;
  iw_test_log_observer = [](const char* msg) {
    lines++;
    if (strstr(msg, "hook 0") && strstr(msg, "event handler or effect")) attributed++;
  };
  s.mount(EndlessRetry);
  iw_test_log_observer = nullptr;
  EXPECT_EQ(lines, 1);
  EXPECT_EQ(attributed, 1);
}

struct LoopProps { u32 step; };
static Node* LayoutLoop(const LoopProps& p) {
  auto n = use_state(0u);
  use_layout_effect([n, step = p.step] { n.set(n.get() + step); }, n.get());
  return nullptr;
}

TEST(ui_tree_misuse_act_names_dirty_effect) {
  Screen s;
  static u32 warnings;
  warnings = 0;
  iw_test_log_observer = [](const char* msg) { if (strstr(msg, "act: frames")) warnings++; };
  s.mount(LayoutLoop, LoopProps{1});
  s.act();
  iw_test_log_observer = nullptr;
  EXPECT_EQ(s.errors, 2u);
  EXPECT_EQ(warnings, 1u);
  EXPECT(strstr(s.last_error.c_str(), "LoopProps"));
  EXPECT(strstr(s.last_error.c_str(), "layout effect hook 1"));
  EXPECT(strstr(s.last_error.c_str(), "test_ui_tree.cpp:"));
}

struct TypoProps { u32 id; };
static Node* TypoLeaf(const TypoProps&) {
  Str typo = fmt("%s", "text-forground p-2");
  return div("", div(typo), div(typo));
}

ISOLATED_TEST(ui_tree_misuse_unknown_class_reports_each_owner_once_even_on_cache_hit) {
  Runtime rt;
  rt.resize({400, 300}, 1);
  classes_compile("text-forground p-2");
  static u32 lines, attributed;
  lines = attributed = 0;
  auto previous_observer = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (!strstr(msg, "unknown class")) return;
    lines++;
    if (strstr(msg, "TypoProps") && strstr(msg, " > div[1] > div[1]") && !strstr(msg, ".cpp:") &&
        strstr(msg, "did you mean text-foreground?")) attributed++;
    else if (strstr(msg, "TypoProps") && strstr(msg, " > div[2] > div[1]") && !strstr(msg, ".cpp:") &&
             strstr(msg, "did you mean text-foreground?")) attributed++;
  };
  const bool was_logging = detail::unknown_class_logging();
  classes_set_log_unknown(true);
  rt.mount([]() { return div("", component(TypoLeaf, TypoProps{1}), component(TypoLeaf, TypoProps{2})); });
  rt.frame(nullptr);
  classes_set_log_unknown(was_logging);
  iw_test_log_observer = previous_observer;
  EXPECT_EQ(lines, 2u);
  EXPECT_EQ(attributed, 2u);
}
#endif

struct CounterProps {
  i32 start = 0;
};

#if IW_DEBUG
struct MisuseLogScope {
  decltype(iw_test_log_observer) previous = iw_test_log_observer;
  bool was_logging = detail::unknown_class_logging();
  explicit MisuseLogScope(decltype(previous) observer) {
    iw_test_log_observer = observer;
    classes_set_log_unknown(true);
  }
  ~MisuseLogScope() {
    iw_test_log_observer = previous;
    classes_set_log_unknown(was_logging);
  }
};

TEST(ui_tree_misuse_cached_parser_storage_on_remount) {
  auto render = +[]() { return div(Str("[--probe:abc] test-marker")); };
  Runtime rt;
  rt.resize({80, 80}, 1);
  rt.mount(render);
  rt.frame(nullptr);
  rt.ui.unmount();
  static u32 warnings;
  warnings = 0;
  MisuseLogScope capture([](const char* msg) { if (strstr(msg, "test-marker")) warnings++; });
  ClassMemory outer{};
  ClassMemory* previous = classes_memory_target(&outer);
  for (u32 i = 0; i < 8; i++) {
    rt.mount(render);
    rt.frame(nullptr);
    rt.ui.unmount();
  }
  EXPECT(classes_memory_target(previous) == &outer);
  bench("remounts=8 warnings=%u retained class bytes=%zu", warnings, outer.bytes);
  EXPECT_EQ(warnings, 8u);
  EXPECT_EQ(outer.bytes, 0u);
  classes_memory_free(&outer);
}

static StateHandle<u32> g_owner_phase;
static Node* OwnerWrapper() {
  g_owner_phase = use_state(0u);
  return div("", g_owner_phase.get() ? div(Str("owner-typo")) : children()[0]);
}

ISOLATED_TEST(ui_screen_unknown_class_follows_owner_of_retained_set) {
  Screen s({.fail_on_unknown_classes = false});
  s.mount([]() { return component(OwnerWrapper, div(Str("owner-typo"))); });
  Element* el = s.doc.root->first->first;
  const ClassSet* set = el->class_set;
  REQUIRE_EQ(s.unknown_classes().len, 1u);
  g_owner_phase.set(1);
  s.act();
  REQUIRE(s.doc.root->first->first == el && el->class_set == set);
  auto hits = s.unknown_classes();
  REQUIRE_EQ(hits.len, 2u);
  EXPECT_EQ(hits[0].token, "owner-typo");
  EXPECT_EQ(hits[1].token, hits[0].token);
  EXPECT(hits[0].component != hits[1].component);
  g_owner_phase.set(2);
  s.act();
  EXPECT_EQ(s.unknown_classes().len, 2u);
}

TEST(ui_tree_misuse_owner_transition_keeps_class_set) {
  Runtime rt;
  rt.resize({80, 80}, 1);
  static u32 warnings;
  warnings = 0;
  MisuseLogScope capture([](const char* msg) { if (strstr(msg, "owner-typo")) warnings++; });
  rt.mount([]() { return component(OwnerWrapper, div(Str("owner-typo"))); });
  rt.frame(nullptr);
  Element* el = rt.doc.root->first->first;
  const ClassSet* set = el->class_set;
  Component* owner = el->owner;
  EXPECT_EQ(warnings, 1u);
  g_owner_phase.set(1);
  rt.frame(nullptr);
  REQUIRE(rt.doc.root->first->first == el);
  EXPECT(el->owner != owner);
  EXPECT(el->class_set == set);
  EXPECT_EQ(warnings, 2u);
  g_owner_phase.set(2);
  rt.frame(nullptr);
  EXPECT_EQ(warnings, 2u);
}

static StateHandle<bool> g_enable_second_loop;
static Node* SecondLayoutLoop() {
  g_enable_second_loop = use_state(false);
  auto n = use_state(0u);
  use_layout_effect([n, enabled = g_enable_second_loop] { if (enabled.get()) n.set(n.get() + 1); },
                       n.get(), g_enable_second_loop.get());
  return nullptr;
}

TEST(ui_tree_misuse_act_only_logs_new_loop_owners) {
  Screen s;
  static String latest;
  static u32 lines;
  lines = 0;
  MisuseLogScope capture([](const char* msg) {
    if (strstr(msg, "act: frames")) { latest.clear(); latest.append(cstr(msg)); lines++; }
  });
  s.mount([]() { return div("", component(LayoutLoop, LoopProps{1}), component(SecondLayoutLoop)); });
  EXPECT_EQ(lines, 1u);
  EXPECT(strstr(latest.c_str(), "LoopProps"));
  g_enable_second_loop.set(true);
  s.act();
  EXPECT_EQ(lines, 2u);
  EXPECT(!strstr(latest.c_str(), "LoopProps"));
  EXPECT(strstr(latest.c_str(), "layout effect hook 2"));
  EXPECT(strstr(s.last_error.c_str(), "LoopProps") && strstr(s.last_error.c_str(), "layout effect hook 2"));
  u32 complete = 0;
  s.on_error = [&complete](const char* msg) {
    if (strstr(msg, "LoopProps") && strstr(msg, "layout effect hook 2")) complete++;
  };
  s.act();
  s.act();
  s.on_error = nullptr;
  EXPECT_EQ(complete, 2u);
  EXPECT_EQ(s.errors, 4u);
  EXPECT_EQ(lines, 2u);
}

TEST(ui_tree_misuse_dynamic_class_suppression_probes) {
  Screen s;
  s.mount([]() { return div(""); });
  Component* owner = s.doc.root->first->owner;
  REQUIRE(owner);
  u64 start = iw_test_shown_slots;
  u32 emitted = 0, repeated = 0;
  for (u32 pass = 0; pass < 2; pass++) {
    for (u32 i = 0; i < 10000; i++) {
      char name[32];
      int len = snprintf(name, sizeof name, "dynamic-typo-%u", i);
      if (detail::first_unknown_classes(owner, Str(name, (usize)len))) (pass ? repeated : emitted)++;
    }
  }
  u64 probes = iw_test_shown_slots - start;
  bench("distinct=%u repeated=%u lookup slots=%llu", emitted, repeated, (unsigned long long)probes);
  EXPECT_EQ(emitted, 10000u);
  EXPECT_EQ(repeated, 0u);
  EXPECT(probes >= 10000 && probes < 200000);
  // Distinct strings that collide in the map's folded 32-bit hash.
  constexpr Str a = "typo-176301", b = "typo-067953";
  using ClassKeys = HashMap<Str, String>;
  REQUIRE_EQ(ClassKeys::hash32(a), ClassKeys::hash32(b));
  EXPECT(detail::first_unknown_classes(owner, a));
  EXPECT(detail::first_unknown_classes(owner, b));
  EXPECT(!detail::first_unknown_classes(owner, b));
  EXPECT(!detail::first_unknown_classes(owner, a));
}

static u32 complete_loop_owners(const char* msg) {
  u32 complete = 0;
  for (u32 id = 2; id <= 65; ++id) {
    char name[40];
    snprintf(name, sizeof name, "component #%u (", id);
    const char* owner = strstr(msg, name);
    if (!owner || strstr(owner + 1, name)) continue;
    const char* site = strstr(owner, "layout effect hook 1 at ");
    const char* next = strstr(owner + 1, "component #");
    if (site && (!next || site < next)) complete++;
  }
  return complete;
}

TEST(ui_tree_misuse_act_delivers_all_64_owners) {
  Screen s;
  static String logged;
  logged.clear();
  MisuseLogScope capture([](const char* msg) {
    if (strstr(msg, "act: frames")) { logged.append(cstr(msg)); logged.append('\n'); }
  });
  s.mount([]() {
    return div("", repeat(64, [&](u32 i) { return component(LayoutLoop, LoopProps{1})->key(i); }));
  });
  u32 logged_owners = complete_loop_owners(logged.c_str());
  EXPECT_EQ(logged_owners, 64u);
  EXPECT_EQ(complete_loop_owners(s.last_error.c_str()), 64u);
  usize first_bytes = logged.len();
  s.act();
  EXPECT_EQ(logged.len(), first_bytes);
  u32 callback_owners = 0;
  s.on_error = [&callback_owners](const char* msg) { callback_owners = complete_loop_owners(msg); };
  s.act();
  s.on_error = nullptr;
  EXPECT_EQ(callback_owners, 64u);
  EXPECT_EQ(complete_loop_owners(s.last_error.c_str()), 64u);
  EXPECT_EQ(s.errors, 3u);
  bench("default owners=%u callback owners=%u default bytes=%zu repeat bytes=%zu",
        logged_owners, callback_owners, first_bytes, logged.len() - first_bytes);
}

static StateHandle<u32> g_cleanup_loop_state;
static u32 g_cleanup_effect_line;
static Node* CleanupLoop() {
  auto n = g_cleanup_loop_state = use_state(0u);
  g_cleanup_effect_line = __LINE__ + 1;
  use_layout_effect([n] { return [n] { n.set(n.get() + 1); }; }, n.get());
  return nullptr;
}

TEST(ui_tree_misuse_act_attributes_layout_cleanup_to_effect_site) {
  Screen s;
  s.on_error = [](const char*) {};
  s.mount(CleanupLoop);
  REQUIRE_EQ(s.errors, 0u);
  g_cleanup_loop_state.set(1);
  s.act();
  char site[64];
  snprintf(site, sizeof site, "test_ui_tree.cpp:%u", g_cleanup_effect_line);
  EXPECT_EQ(s.errors, 1u);
  EXPECT(strstr(s.last_error.c_str(), "layout effect hook 1 at "));
  EXPECT(strstr(s.last_error.c_str(), site));
  bench("cleanup: %s", s.last_error.c_str());
}
#endif

Node* Counter(const CounterProps& p) {
  g_counter_renders++;
  auto count = use_state(p.start);
  return div("flex flex-col gap-2", txt("text-sm", fmt("Count: %d", count.get())),
                el(Tag::Button, "h-9 px-4", "Increment")->on_click([count] { count.set(count.get() + 1); }),
                el(Tag::Button, "h-9 px-4", "Same")->on_click([count] { count.set(count.get()); }),
                el(Tag::Button, "h-9 px-4", "Twice")->on_click([count] {
                  count.set(count.get() + 1);
                  count.set(count.get() + 1);
                }));
}

TEST(ui_tree_state_persists_batches_and_skips_equal_sets) {
  Screen s;
  route_errors(s);
  g_counter_renders = 0;
  s.mount(Counter, CounterProps{.start = 1});
  EXPECT_EQ(g_counter_renders, 1);
  Element* label = s.get_by_text("Count: 1");
  REQUIRE(label);
  s.click(s.get_by_role(Role::Button, "Increment"));
  EXPECT_EQ(g_counter_renders, 2);
  EXPECT_EQ(label->text, "Count: 2");  // updated in place
  EXPECT(s.get_by_text("Count: 2") == label);
  s.click(s.get_by_role(Role::Button, "Same"));
  EXPECT_EQ(g_counter_renders, 2);  // an equal value schedules nothing
  u32 frames = s.frames_requested;
  s.click(s.get_by_role(Role::Button, "Twice"));
  EXPECT_EQ(g_counter_renders, 3);  // two sets, one render, one frame request
  EXPECT_EQ(s.frames_requested, frames + 1);
  EXPECT_EQ(label->text, "Count: 4");
}

static Array<u32> g_order;
static StateHandle<i32> g_bump;

struct ItemProps {
  u32 id;
};

Node* Item(const ItemProps& p) {
  auto clicks = use_state(0);
  return el(Tag::Li, "", fmt("%u:%d", p.id, clicks.get()))
      ->test_id(fmt("item-%u", p.id))
      ->on_click([clicks] { clicks.set(clicks.get() + 1); });
}

Node* ItemList() {
  g_bump = use_state(0);
  return el(Tag::Ul, "", map(g_order, [&](const u32& id) { return component(Item, ItemProps{.id = id})->key(id); }));
}

static void set_order(Array<u32>& a, const u32* ids, u32 n) {
  a.clear();
  a.append(ids, n);
}

TEST(ui_tree_keyed_reorder_keeps_state_and_elements) {
  Screen s;
  route_errors(s);
  const u32 first[] = {1, 2, 3, 4};
  set_order(g_order, first, 4);
  s.mount(ItemList);
  Element* e1 = s.get_by_test_id("item-1");
  Element* e3 = s.get_by_test_id("item-3");
  s.click(e3);
  s.click(e3);
  s.click(e1);
  EXPECT_EQ(e3->first->text, "3:2");
  EXPECT_EQ(e1->first->text, "1:1");

  const u32 shuffled[] = {3, 1, 4, 2};
  set_order(g_order, shuffled, 4);
  g_bump.set(g_bump.get() + 1);
  s.act();
  Element* ul = s.doc.root->first;
  REQUIRE_EQ(ul->child_count, 4);
  EXPECT(nth(ul, 0) == e3 && nth(ul, 1) == e1);  // the same elements, moved
  EXPECT_EQ(nth(ul, 0)->first->text, "3:2");     // state followed the keys
  EXPECT_EQ(nth(ul, 1)->first->text, "1:1");
  EXPECT_EQ(nth(ul, 2)->first->text, "4:0");
  EXPECT_EQ(nth(ul, 3)->first->text, "2:0");
  // Old positions in new order: 2 0 3 1, a longest increasing run of 2 stays: 2 moves.
  EXPECT_EQ(s.ui.stats().moved, 2);
  EXPECT_EQ(s.ui.stats().created, 0);
  EXPECT_EQ(s.ui.stats().removed, 0);

  const u32 fewer[] = {4, 3};
  set_order(g_order, fewer, 2);
  g_bump.set(g_bump.get() + 1);
  s.act();
  EXPECT_EQ(ul->child_count, 2);
  EXPECT_EQ(s.ui.stats().removed, 4);  // two items: li and its text each
  EXPECT_EQ(nth(ul, 1)->first->text, "3:2");
}

static StateHandle<i32> g_a, g_b, g_c;
static bool g_flag = true;

Node* Conditional() {
  g_a = use_state(1);
  if (g_flag) g_b = use_state(2);
  g_c = use_state(3);
  return txt("", fmt("%d %d %d", g_a.get(), g_flag ? g_b.get() : -1, g_c.get()));
}

static StateHandle<i32> g_loop[3];

Node* LoopHooks() {
  for (u32 i = 0; i < 3; i++) g_loop[i] = use_state((i32)i * 10);
  return txt("", fmt("%d %d %d", g_loop[0].get(), g_loop[1].get(), g_loop[2].get()));
}

TEST(ui_tree_hooks_by_call_site_conditionals_and_loops) {
  Screen s;
  route_errors(s);
  g_flag = true;
  s.mount(Conditional);
  Element* t = s.doc.root->first;
  g_a.set(10);
  g_b.set(20);
  g_c.set(30);
  s.act();
  EXPECT_EQ(t->text, "10 20 30");
  g_flag = false;  // the middle hook is skipped: the others keep their state
  g_a.set(11);
  s.act();
  EXPECT_EQ(t->text, "11 -1 30");
  g_flag = true;  // and it comes back with its own
  g_a.set(12);
  s.act();
  EXPECT_EQ(t->text, "12 20 30");

  Screen l;
  route_errors(l);
  l.mount(LoopHooks);
  EXPECT_EQ(l.doc.root->first->text, "0 10 20");
  g_loop[1].set(99);
  l.act();
  EXPECT_EQ(l.doc.root->first->text, "0 99 20");
  EXPECT(g_loop[0].index != g_loop[1].index && g_loop[1].index != g_loop[2].index);
}

static String g_log;

TEST(ui_tree_effect_owns_running_and_pending_regions) {
  Screen s;
  static Ui* owner;
  static StateHandle<int> generation;
  static u32 during, bodies, cleanups;
  owner = &s.ui;
  during = bodies = cleanups = 0;
  s.mount(+[]() -> Node* {
    generation = use_state(0);
    use_layout_effect([] {
      if (++bodies == 1) {
        generation.set(1);
        owner->render();  // same live component and hook; schedule the next generation
        during = owner->memory().regions;
      }
      return [] { ++cleanups; };
    }, generation.get());
    return txt("", fmt("Generation %d", generation.get()));
  });
  s.ui.flush_layout_effects();
  EXPECT_EQ(during, 2u);  // the running body's render and the next pending body
  EXPECT_EQ(bodies, 2u);
  EXPECT_EQ(cleanups, 1u);
  EXPECT_EQ(s.ui.memory().regions, 1u);
  s.ui.unmount();
  EXPECT_EQ(cleanups, 2u);
  EXPECT_EQ(s.ui.memory().regions, 0u);
}

TEST(ui_tree_effect_unmount_stops_delivery) {
  // An effect unmounts its own Ui (during a body, then during a cleanup) and mounts a
  // replacement. The old batch gets nothing more; the replacement's effect waits for its flush.
  struct Counts { u32 bodies, cleanups, other_bodies, other_cleanups, next_bodies; bool in_cleanup; };
  static Counts counts;
  static Ui* owner;
  static Document* page;
  static StateHandle<int> tick;
  static auto replace = [] {
    owner->unmount();
    owner->mount(page, +[]() -> Node* {
      use_layout_effect([] { ++counts.next_bodies; });
      return nullptr;
    });
  };
  const bool phases[] = {false, true};
  for (bool in_cleanup : phases) {
    Document doc;
    Ui ui;
    counts = {.in_cleanup = in_cleanup};
    owner = &ui;
    page = &doc;
    ui.mount(&doc, +[]() -> Node* {
      tick = use_state(0);
      use_layout_effect([] {
        ++counts.bodies;
        if (!counts.in_cleanup) replace();
        return [] {
          ++counts.cleanups;
          if (counts.in_cleanup) replace();
        };
      }, tick.get());
      use_layout_effect([] {
        ++counts.other_bodies;
        return [] { ++counts.other_cleanups; };
      }, tick.get());
      return nullptr;
    });
    ui.render();
    ui.flush_layout_effects();
    if (in_cleanup) {
      tick.set(1);
      ui.render();
      ui.flush_layout_effects();
    }
    EXPECT_EQ(counts.bodies, 1u);
    EXPECT_EQ(counts.cleanups, in_cleanup ? 1u : 0u);  // a body's cleanup is not delivered after its unmount
    EXPECT_EQ(counts.other_bodies, in_cleanup ? 1u : 0u);
    EXPECT_EQ(counts.other_cleanups, in_cleanup ? 1u : 0u);  // the unmount's own cleanup, not the batch's
    EXPECT_EQ(counts.next_bodies, 0u);
    ui.render();
    ui.flush_layout_effects();
    EXPECT_EQ(counts.next_bodies, 1u);
    ui.unmount();
    EXPECT_EQ(counts.bodies, 1u);
    EXPECT_EQ(ui.memory().regions, 0u);
  }
}

TEST(ui_tree_effect_destroys_its_ui) {
  // A heap-owned Ui is destroyed by its own effect body or cleanup. Nothing of the batch runs
  // afterwards and the state is freed once the flush unwinds (ASan reports any later access).
  struct Counts { u32 bodies, cleanups, other_bodies; bool in_cleanup; };
  static Counts counts;
  static Ui* owner;
  static StateHandle<int> tick;
  static auto destroy = [] {
    Ui* ui = owner;
    owner = nullptr;
    heap_delete(ui);
  };
  const bool phases[] = {false, true};
  for (bool in_cleanup : phases) {
    Document doc;
    Ui* ui = heap_new<Ui>();
    counts = {.in_cleanup = in_cleanup};
    owner = ui;
    ui->mount(&doc, +[]() -> Node* {
      tick = use_state(0);
      use_layout_effect([] {
        ++counts.bodies;
        if (!counts.in_cleanup) destroy();
        return [] {
          ++counts.cleanups;
          if (counts.in_cleanup) destroy();
        };
      }, tick.get());
      use_layout_effect([] { ++counts.other_bodies; }, tick.get());
      return nullptr;
    });
    ui->render();
    ui->flush_layout_effects();
    if (in_cleanup) {
      tick.set(1);
      ui->render();
      ui->flush_layout_effects();
    }
    EXPECT(!owner);
    EXPECT_EQ(counts.bodies, 1u);
    EXPECT_EQ(counts.cleanups, in_cleanup ? 1u : 0u);
    EXPECT_EQ(counts.other_bodies, in_cleanup ? 1u : 0u);
  }
}

struct LogProps {
  const char* name;
  i32 dep;
};

Node* EffectChild(const LogProps& p) {
  const char* name = p.name;
  use_layout_effect(
      [name] {
        g_log.appendf("layout %s;", name);
        return [name] { g_log.appendf("layout cleanup %s;", name); };
      },
      p.dep);
  use_effect(
      [name] {
        g_log.appendf("effect %s;", name);
        return [name] { g_log.appendf("cleanup %s;", name); };
      },
      p.dep);
  return txt("", cstr(p.name));
}

static StateHandle<i32> g_dep;
static StateHandle<bool> g_show;

Node* EffectParent() {
  g_dep = use_state(0);
  g_show = use_state(true);
  use_effect(
      [] {
        g_log.append("effect parent;");
        return [] { g_log.append("cleanup parent;"); };
      },
      g_dep.get());
  use_layout_effect([] { g_log.append("layout parent;"); }, g_dep.get());
  return div("", g_show.get() ? component(EffectChild, LogProps{"a", g_dep.get()}) : nullptr,
                component(EffectChild, LogProps{"b", 0}));
}

TEST(ui_tree_effects_order_cleanups_and_unmount) {
  g_log.clear();
  {
    Screen s;
    route_errors(s);
    s.mount(EffectParent);
    // Children before parents, layout effects before effects.
    EXPECT_EQ(g_log.str(), "layout a;layout b;layout parent;effect a;effect b;effect parent;");
    g_log.clear();
    g_dep.set(1);
    s.act();
    // Every cleanup of a phase before any new run; b's dependency did not change.
    EXPECT_EQ(g_log.str(), "layout cleanup a;layout a;layout parent;cleanup a;cleanup parent;effect a;effect parent;");
    g_log.clear();
    g_show.set(false);
    s.act();
    EXPECT_EQ(g_log.str(), "layout cleanup a;cleanup a;");  // unmounted
    g_log.clear();
  }
  EXPECT_EQ(g_log.str(), "layout cleanup b;cleanup b;cleanup parent;");  // children before parents
}

inline const Context<i32> kTheme{0};

static u32 g_consumer_renders = 0, g_memo_renders = 0;

Node* Consumer() {
  g_consumer_renders++;
  return txt(Str("theme"), fmt("theme %d", use_context(kTheme)));
}

struct MemoProps {
  i32 x;
  bool operator==(const MemoProps&) const = default;
};

Node* Memoized(const MemoProps& p) {
  g_memo_renders++;
  return div("", fmt("x %d", p.x), component(Consumer));
}

static StateHandle<i32> g_theme;

Node* ThemeRoot() {
  g_theme = use_state(1);
  return div("", provide(kTheme, g_theme.get(), component(Memoized, MemoProps{.x = 5})), component(Consumer));
}

TEST(ui_tree_context_reaches_consumers_below_memoized_components) {
  Screen s({.fail_on_unknown_classes = false});
  route_errors(s);
  g_consumer_renders = g_memo_renders = 0;
  s.mount(ThemeRoot);
  EXPECT(s.get_by_text("theme 1"));
  EXPECT(s.get_by_text("theme 0"));  // no provider above: the fallback
  EXPECT_EQ(g_memo_renders, 1);
  EXPECT_EQ(g_consumer_renders, 2);
  g_theme.set(2);
  s.act();
  EXPECT(s.get_by_text("theme 2"));
  EXPECT_EQ(g_memo_renders, 1);      // memoized: skipped
  EXPECT_EQ(g_consumer_renders, 3);  // the consumer below it re-rendered; the one outside did not
  g_theme.set(2);
  s.act();
  EXPECT_EQ(g_consumer_renders, 3);
}

struct Tracked {
  static inline i32 alive = 0;
  i32 v = 0;
  Tracked() { alive++; }
  Tracked(const Tracked& o) : v(o.v) { alive++; }
  ~Tracked() { alive--; }
  Tracked& operator=(const Tracked& o) {
    v = o.v;
    return *this;
  }
  bool operator==(const Tracked& o) const { return v == o.v; }
};

static StateHandle<String> g_name;
static StateHandle<Array<String>> g_list;
static StateHandle<bool> g_owner_visible;

Node* Owner() {
  g_name = use_state_with([] { return String(Str("hello")); });
  g_list = use_state_with([] {
    Array<String> a;
    a.push(String(Str("x")));
    return a;
  });
  auto tracked = use_state_with([] { return Tracked(); });
  return txt("", fmt("%s %u %d", g_name.get().c_str(), g_list.get().len, tracked.get().v));
}

Node* OwnerHost() {
  g_owner_visible = use_state(true);
  return div("", g_owner_visible.get() ? component(Owner) : nullptr);
}

TEST(ui_tree_unmount_destroys_state_and_handles_stay_safe) {
  Screen s;
  route_errors(s);
  s.mount(OwnerHost);
  EXPECT(s.get_by_text("hello 1 0"));
  EXPECT_EQ(Tracked::alive, 1);
  StateHandle<String> name = g_name;
  name.set(String(Str("world")));
  g_list.update([](Array<String>& a) { a.push(String(Str("y"))); });
  s.act();
  EXPECT(s.get_by_text("world 2 0"));
  g_owner_visible.set(false);
  s.act();
  EXPECT_EQ(Tracked::alive, 0);  // destroyed on unmount
  EXPECT(!name.alive());
  u32 dead_uses = ++detail::g_dead_handle_uses;  // nonzero: the debug log stays quiet
  name.set(String(Str("ignored")));              // a no-op, not a crash
  EXPECT_EQ(detail::g_dead_handle_uses, dead_uses + 1);
  EXPECT_EQ(name.get().len(), 0);
  EXPECT(!s.ui.needs_render());
}

// ------------------------------------------------------------------------------------------
// Reconciliation

static Array<u32> g_rows;
static StateHandle<i32> g_rows_bump;

Node* KeyedRows() {
  g_rows_bump = use_state(0);
  return div(Str("rows"), map(g_rows, [&](const u32& id) { return div("row", fmt("%u", id))->key(id); }));
}

// Moves the minimum solution needs: n minus the longest increasing subsequence of old positions.
static u32 minimal_moves(const u32* old_pos, u32 n) {
  Array<u32> tails;
  for (u32 i = 0; i < n; i++) {
    u32 lo = 0, hi = tails.len;
    while (lo < hi) {
      u32 mid = (lo + hi) / 2;
      if (tails[mid] < old_pos[i]) lo = mid + 1;
      else hi = mid;
    }
    if (lo == tails.len) tails.push(old_pos[i]);
    else tails[lo] = old_pos[i];
  }
  return n - tails.len;
}

TEST(ui_tree_keyed_shuffle_moves_the_minimum) {
  Screen s({.fail_on_unknown_classes = false});
  route_errors(s);
  constexpr u32 n = 1000;
  g_rows.clear();
  for (u32 i = 0; i < n; i++) g_rows.push(i);
  s.mount(KeyedRows);
  Element* list = s.doc.root->first;
  REQUIRE_EQ(list->child_count, n);
  Array<Element*> by_id;
  for (Element* e = list->first; e; e = e->next) by_id.push(e);

  Rng rng;
  for (u32 i = n - 1; i > 0; i--) swap(g_rows[i], g_rows[rng.below(i + 1)]);
  g_rows_bump.set(g_rows_bump.get() + 1);
  s.act();
  u32 expected = minimal_moves(g_rows.data, n);
  EXPECT_EQ(s.ui.stats().moved, expected);
  EXPECT_EQ(s.ui.stats().created, 0);
  u32 wrong = 0, i = 0;
  for (Element* e = list->first; e; e = e->next, i++) wrong += e != by_id[g_rows[i]];
  EXPECT_EQ(wrong, 0);  // every element kept, in the new order

  // Move one row from the end to the front: one move.
  u32 last = g_rows.last();
  g_rows.pop();
  g_rows.insert(0, last);
  g_rows_bump.set(g_rows_bump.get() + 1);
  s.act();
  EXPECT_EQ(s.ui.stats().moved, 1);
  EXPECT(list->first == by_id[last]);

  // Remove ten, insert five.
  g_rows.remove_range(100, 110);
  for (u32 k = 0; k < 5; k++) g_rows.insert(500, n + k);
  g_rows_bump.set(g_rows_bump.get() + 1);
  s.act();
  EXPECT_EQ(s.ui.stats().moved, 0);
  EXPECT_EQ(s.ui.stats().created, 10);  // five rows with their text
  EXPECT_EQ(s.ui.stats().removed, 20);
  EXPECT_EQ(list->child_count, n - 5);
  i = 0;
  wrong = 0;
  for (Element* e = list->first; e; e = e->next, i++) {
    char want[16];
    snprintf(want, sizeof want, "%u", g_rows[i]);
    wrong += e->first->text != cstr(want);
  }
  EXPECT_EQ(wrong, 0);
}

static u32 g_variant = 0;
static StateHandle<i32> g_variant_bump;
static u32 g_clicks_seen = 0;

Node* Variants() {
  g_variant_bump = use_state(0);
  u32 v = g_variant;
  Node* label = v == 4 ? el(Tag::Span, Str("label"), "x") : div(v >= 1 ? Str("label active") : Str("label"), v >= 2 ? Str("y") : Str("x"));
  Node* list = el(Tag::Ul, "", el(Tag::Li, "", "one"), v >= 3 ? el(Tag::Li, "", "two") : nullptr);
  u32 capture = v;
  Node* button = el(Tag::Button, Str("btn"), "Go")->on_click([capture] { g_clicks_seen = capture; });
  if (v >= 5) button->data("state", "open")->disabled();
  return div(Str("root"), label, list, button);
}

TEST(ui_tree_updates_set_precise_dirty_bits) {
  Screen s({.fail_on_unknown_classes = false});
  route_errors(s);
  g_variant = 0;
  // The tree's marks are inspected after rendering only, before style, layout and paint consume
  // them (act() then runs the rest of the frame, which leaves every bit clear).
  s.ui.mount(&s.doc, Variants);
  s.ui.render();
  Element* root = s.doc.root;
  Element* top = root->first;
  Element* label = top->first;
  Element* label_text = label->first;
  Element* list = label->next;
  Element* button = list->next;
  EXPECT((label->dirty & (DirtyStyle | DirtyLayout | DirtyPaint)) == (DirtyStyle | DirtyLayout | DirtyPaint));
  auto settle = [&] {
    s.act();
    EXPECT_EQ(dirty_bits(root), 0);
  };
  settle();
  auto rerender = [&](u32 v) {
    g_variant = v;
    g_variant_bump.set(g_variant_bump.get() + 1);
    s.ui.render();
  };
  rerender(1);  // classes
  EXPECT_EQ(label->classes, "label active");
  EXPECT_EQ(label->dirty, DirtyStyle);
  EXPECT_EQ(top->dirty, DirtyStyleBelow);
  EXPECT_EQ(root->dirty, DirtyStyleBelow);
  EXPECT_EQ(label_text->dirty, 0);
  EXPECT_EQ(list->dirty, 0);
  settle();
  rerender(2);  // text
  EXPECT(label_text == label->first);
  EXPECT_EQ(label_text->text, "y");
  EXPECT_EQ(label_text->dirty, DirtyLayout | DirtyPaint | detail::kPaintInk);
  EXPECT_EQ(label->dirty, DirtyLayoutBelow | DirtyPaintBelow | detail::kPaintGeometryBelow);
  settle();
  rerender(3);  // a child added
  EXPECT_EQ(list->child_count, 2);
  EXPECT((list->dirty & DirtyLayout) != 0);
  EXPECT((list->last->dirty & (DirtyStyle | DirtyLayout | DirtyPaint)) == (DirtyStyle | DirtyLayout | DirtyPaint));
  EXPECT((top->dirty & DirtyLayoutBelow) != 0);
  settle();
  rerender(3);  // nothing changed (handlers are replaced without dirty bits)
  EXPECT_EQ(dirty_bits(root), 0);
  s.click(button);
  EXPECT_EQ(g_clicks_seen, 3);
  settle();
  rerender(4);  // div -> span at the same place: a new element
  EXPECT(top->first != label);
  EXPECT(top->first->tag == Tag::Span);
  EXPECT((top->dirty & DirtyLayout) != 0);
  settle();
  rerender(5);  // attributes and the state bits they derive
  EXPECT_EQ(find_attr(button, "data-state")->value, "open");
  EXPECT((button->state & StateDisabled) != 0);
  EXPECT_EQ(button->dirty, DirtyStyle);
  g_clicks_seen = 0;
  s.click(button);
  EXPECT_EQ(g_clicks_seen, 0);  // disabled buttons get no click
  rerender(3);
  EXPECT((button->state & StateDisabled) == 0);
  EXPECT(!find_attr(button, "data-state"));
}

static StateHandle<i32> g_unkeyed_bump;
static u32 g_unkeyed_count = 3;

Node* Unkeyed() {
  g_unkeyed_bump = use_state(0);
  i32 b = g_unkeyed_bump.get();
  return el(Tag::Ul, "", repeat(g_unkeyed_count, [&](u32 i) { return el(Tag::Li, "", fmt("%u-%d", i, b)); }));
}

TEST(ui_tree_unkeyed_children_match_by_position_and_update_in_place) {
  Screen s;
  route_errors(s);
  g_unkeyed_count = 3;
  s.mount(Unkeyed);
  Element* ul = s.doc.root->first;
  Element* first = ul->first;
  Element* first_text = first->first;
  g_unkeyed_bump.set(1);
  s.act();
  EXPECT(ul->first == first && first->first == first_text);
  EXPECT_EQ(first_text->text, "0-1");
  EXPECT_EQ(s.ui.stats().created, 0);
  EXPECT_EQ(s.ui.stats().changed, 3);  // three texts
  g_unkeyed_count = 2;
  g_unkeyed_bump.set(2);
  s.act();
  EXPECT_EQ(ul->child_count, 2);
  EXPECT_EQ(s.ui.stats().removed, 2);
  EXPECT(ul->first == first);
}

static StateHandle<bool> g_static_list_bump;

Node* MixedChildren() {
  g_static_list_bump = use_state(false);
  bool more = g_static_list_bump.get();
  const char* const names[] = {"b", "c", "d"};
  Slice<const char* const> items(names, more ? 3 : 2);
  return div("", "a", nullptr,
                map(items, [&](const char* const& n) { return el(Tag::Span, "", cstr(n))->key(cstr(n)); }),
                fragment(el(Tag::Em, "", "e"), fragment(el(Tag::Strong, "", "f"))), Str(), "g");
}

TEST(ui_tree_fragments_lists_and_skipped_children) {
  Screen s;
  route_errors(s);
  s.mount(MixedChildren);
  EXPECT_EQ(s.debug().str(),
            "<div>\n"
            "  \"a\"\n"
            "  <span>\n    \"b\"\n  </span>\n"
            "  <span>\n    \"c\"\n  </span>\n"
            "  <em>\n    \"e\"\n  </em>\n"
            "  <strong>\n    \"f\"\n  </strong>\n"
            "  \"g\"\n"
            "</div>\n");
  Element* div = s.doc.root->first;
  Element* em = nth(div, 3);
  g_static_list_bump.set(true);  // the list grows: the fragment keeps the rest in place
  s.act();
  EXPECT_EQ(div->child_count, 7);
  EXPECT(nth(div, 4) == em);
  EXPECT_EQ(nth(div, 3)->first->text, "d");
  EXPECT_EQ(s.ui.stats().moved, 0);
  EXPECT_EQ(s.ui.stats().created, 2);   // the span and its text
  EXPECT_EQ(s.ui.stats().inserted, 2);
}

static StateHandle<bool> g_card_open;
static u32 g_card_app_renders = 0;

struct CardProps {
  Str title;
};

Node* Card(const CardProps& p) {
  g_card_open = use_state(true);
  return el(Tag::Section, Str("card"), el(Tag::H2, "", p.title), g_card_open.get() ? div(Str("body"), children()) : nullptr);
}

Node* CardApp() {
  g_card_app_renders++;
  return component(Card, CardProps{.title = "Hello"}, txt("", "child one"), component(Counter, CounterProps{.start = 5}));
}

TEST(ui_tree_children_passed_to_components) {
  Screen s({.fail_on_unknown_classes = false});
  route_errors(s);
  g_card_app_renders = 0;
  s.mount(CardApp);
  EXPECT(s.get_by_text("child one"));
  s.click(s.get_by_role(Role::Button, "Increment"));
  EXPECT(s.get_by_text("Count: 6"));
  g_card_open.set(false);  // the card's own state: CardApp does not render
  s.act();
  EXPECT(!s.query_by_text("child one"));
  g_card_open.set(true);
  s.act();
  EXPECT(s.get_by_text("child one"));
  EXPECT(s.get_by_text("Count: 5"));  // remounted: fresh state
  EXPECT_EQ(g_card_app_renders, 1);
}

static Ref<Element*> g_input_ref;
static StateHandle<bool> g_input_shown;
static Element* g_seen_in_layout_effect = nullptr;

Node* RefOwner() {
  g_input_ref = use_ref<Element*>(nullptr);
  g_input_shown = use_state(true);
  Ref<Element*> ref = g_input_ref;
  use_layout_effect([ref] { g_seen_in_layout_effect = ref.get(); });
  return div("", g_input_shown.get() ? el(Tag::Input, "border")->ref(ref) : nullptr);
}

TEST(ui_tree_refs_fill_after_commit_and_clear_on_destroy) {
  Screen s;
  route_errors(s);
  s.mount(RefOwner);
  Element* input = s.doc.root->first->first;
  REQUIRE(input);
  EXPECT(g_input_ref.get() == input);
  EXPECT(g_seen_in_layout_effect == input);
  g_input_shown.set(false);
  s.act();
  EXPECT(g_input_ref.get() == nullptr);
}

static u32 g_memo_computes = 0;
static StateHandle<i32> g_memo_a, g_memo_b;
static Str g_id1, g_id2;

Node* MemoUser() {
  g_memo_a = use_state(1);
  g_memo_b = use_state(1);
  i32 a = g_memo_a.get();
  const String& label = use_memo([&] {
    g_memo_computes++;
    String s;
    s.appendf("a=%d", a);
    return s;
  }, a);
  const i64& sum = use_memo([&] { return (i64)a + g_memo_b.get(); }, deps(a, g_memo_b.get()));
  g_id1 = use_id();
  g_id2 = use_id();
  return txt("", fmt("%s sum=%lld", label.c_str(), (long long)sum));
}

TEST(ui_tree_use_memo_and_use_id) {
  Screen s;
  route_errors(s);
  g_memo_computes = 0;
  s.mount(MemoUser);
  Str id1 = g_id1, id2 = g_id2;
  EXPECT(id1 != id2);
  EXPECT(starts_with(id1, "iw-"));
  g_memo_b.set(5);
  s.act();
  EXPECT(s.get_by_text("a=1 sum=6"));
  EXPECT_EQ(g_memo_computes, 1);  // its dependency did not change
  g_memo_a.set(2);
  s.act();
  EXPECT(s.get_by_text("a=2 sum=7"));
  EXPECT_EQ(g_memo_computes, 2);
  EXPECT(g_id1.ptr == id1.ptr && g_id1 == id1 && g_id2 == id2);  // stable
}

Node* Clock() {
  auto ticks = use_state(0);
  auto fired = use_state(false);
  use_interval([ticks] { ticks.set(ticks.get() + 1); }, 100);
  use_timeout([fired] { fired.set(true); }, 250);
  return txt("", fmt("%d %s", ticks.get(), fired.get() ? "fired" : "waiting"));
}

static StateHandle<bool> g_clock_shown;

Node* ClockHost() {
  g_clock_shown = use_state(true);
  return div("", g_clock_shown.get() ? component(Clock) : nullptr);
}

TEST(ui_tree_timers_with_fake_time) {
  Screen s;
  route_errors(s);
  s.mount(ClockHost);
  Element* t = s.doc.root->first->first;
  s.advance(99);
  EXPECT_EQ(t->text, "0 waiting");
  s.advance(1);
  EXPECT_EQ(t->text, "1 waiting");
  s.advance(150);
  EXPECT_EQ(t->text, "2 fired");
  s.advance(1000);
  EXPECT_EQ(t->text, "12 fired");
  u64 due = 0;
  EXPECT(s.ui.next_timer(&due));
  g_clock_shown.set(false);
  s.act();
  EXPECT(!s.ui.next_timer(&due));  // cancelled on unmount

  // The timer API: timeouts, intervals, clearing.
  i32 hits = 0;
  i32* hp = &hits;
  TimerId once = s.ui.set_timeout([hp] { *hp += 1; }, 10);
  TimerId every = s.ui.set_interval([hp] { *hp += 100; }, 30);
  TimerId cleared = s.ui.set_timeout([hp] { *hp += 10000; }, 5);
  s.ui.clear_timer(cleared);
  s.advance(100);
  EXPECT_EQ(hits, 301);
  s.ui.clear_timer(every);
  s.advance(100);
  EXPECT_EQ(hits, 301);
  (void)once;
}

// ------------------------------------------------------------------------------------------
// Memo

struct BytesProps {
  u64 id;
  const char* label;
};
struct EqProps {
  Str label;
  i64 n;
  bool operator==(const EqProps&) const = default;
};
struct PaddedProps {
  u64 id;
  bool flag;
};

static u32 g_bytes_renders = 0, g_eq_renders = 0, g_padded_renders = 0, g_children_renders = 0;
static StateHandle<i32> g_memo_parent, g_eq_own;

Node* BytesChild(const BytesProps& p) {
  g_bytes_renders++;
  return txt("", cstr(p.label));
}
Node* EqChild(const EqProps& p) {
  g_eq_renders++;
  g_eq_own = use_state(0);
  return txt(Str("eq"), fmt("%.*s/%d", (int)p.label.len(), p.label.ptr, g_eq_own.get()));
}
Node* PaddedChild(const PaddedProps& p) {
  g_padded_renders++;
  return txt("", p.flag ? Str("on") : Str("off"));
}
Node* WithChildren() {
  g_children_renders++;
  return div("", children());
}

Node* MemoParent() {
  g_memo_parent = use_state(0);
  i32 v = g_memo_parent.get();
  StateHandle<i32> h = g_memo_parent;
  return div("", component(BytesChild, BytesProps{.id = 1, .label = "bytes"}),
                component(EqChild, EqProps{.label = fmt("label %d", v / 1000), .n = 7}),  // same text, new pointer
                component(PaddedChild, PaddedProps{.id = 1, .flag = true}), component(WithChildren, txt("", "kid")),
                el(Tag::Button, "", "bump")->on_click([h] { h.set(h.get() + 1); }));
}

TEST(ui_tree_padded_root_props_do_not_need_a_memo_opt_out) {
  struct RootProps {
    u64 id;
    bool selected;
    bool operator==(const RootProps&) const = default;
  };
  Screen s;
  route_errors(s);
  s.mount(+[](const RootProps& p) { return txt("", p.selected ? fmt("Row %llu", (unsigned long long)p.id) : Str()); },
          RootProps{42, true});
  EXPECT(s.get_by_text("Row 42"));
}

TEST(ui_tree_float_child_props_keep_numeric_memo_equality) {
  Screen s;
  route_errors(s);
  s.mount([]() {
    g_memo_parent = use_state(0);
    f32 alpha = g_memo_parent.get() == 0 ? 0.0f : g_memo_parent.get() == 1 ? -0.0f : 1.0f;
    return component(+[](const f32& v) { return txt("", v == 0.0f ? Str("clear") : Str("opaque")); }, alpha);
  });
  g_memo_parent.set(1);
  s.act();
  EXPECT_EQ(s.rt.stats.render.rendered, 1);  // +0 and -0 differ in bytes but compare equal
  g_memo_parent.set(2);
  s.act();
  EXPECT_EQ(s.rt.stats.render.rendered, 2);
  EXPECT(s.get_by_text("opaque"));
}

TEST(ui_tree_memo_rules_and_bounded_pinning) {
  Screen s({.fail_on_unknown_classes = false});
  route_errors(s);
  g_bytes_renders = g_eq_renders = g_padded_renders = g_children_renders = 0;
  s.mount(MemoParent);
  u32 regions_after_mount = s.ui.memory().regions;
  for (i32 i = 1; i <= 20; i++) {
    g_memo_parent.set(i);
    s.act();
  }
  EXPECT_EQ(g_bytes_renders, 1);      // equal bytes: skipped
  EXPECT_EQ(g_padded_renders, 1);     // padding, no operator==: bytes with the padding cleared
  EXPECT_EQ(g_children_renders, 21);  // new children every time
  // operator== equal while the label points into a new region each time: the child keeps its
  // props (and their region) for at most 8 of the parent's renders, then renders again.
  EXPECT_EQ(g_eq_renders, 3);
  EXPECT(s.ui.memory().regions <= regions_after_mount + 10);
  // The kept props are still valid: the child renders with them on its own state change.
  g_eq_own.set(1);
  s.act();
  EXPECT(s.get_by_text("label 0/1"));
  EXPECT_EQ(g_eq_renders, 4);
  // The same handler value (same function, same captures) keeps a memoized child equal.
  EXPECT(s.ui.verify());
}

// Padding and floating point: props without operator== compare by bytes and Fn compares captures by
// bytes. Every copy clears its padding, so equal values have equal bytes. Floats compare by bits.
struct GapProps {
  u8 a;  // 3 padding bytes follow
  u32 b;
};
struct GapEqProps {
  u8 a;  // 3 padding bytes follow
  u32 b;
  bool operator==(const GapEqProps&) const = default;
};
struct OpacityProps {
  f32 opacity;
  bool on;  // 3 padding bytes follow
};
struct CaptureProps {
  Fn<void()> on_fade;  // captures [opacity]
  Fn<void()> on_pick;  // captures [p, flag]: 7 padding bytes
};

static StateHandle<i32> g_pad_parent;
static u32 g_pad_parent_renders = 0, g_gap_renders = 0, g_gap_eq_renders = 0, g_opacity_renders = 0,
           g_capture_renders = 0;
static f32 g_pad_opacity = 0, g_pad_seen = 0;
static i32 g_pad_hits = 0;

// A T default-initialized over bytes filled with `fill`: its padding keeps the fill.
template<typename T> static T* built_over(u8* bytes, u8 fill) {
  memset(bytes, fill, sizeof(T));
  return IW_NEW(bytes) T;
}

Node* GapChild(const GapProps& p) {
  g_gap_renders++;
  return div("", fmt("%u %u", (u32)p.a, p.b));
}
Node* GapEqChild(const GapEqProps& p) {
  g_gap_eq_renders++;
  return div("", fmt("eq %u %u", (u32)p.a, p.b));
}
Node* GapParent() {
  g_pad_parent = use_state(0);
  g_pad_parent_renders++;
  u8 fill = (u8)(0xAB ^ g_pad_parent.get());  // other padding bytes on every render
  alignas(8) u8 gap_bytes[sizeof(GapProps)], eq_bytes[sizeof(GapEqProps)];
  GapProps* gap = built_over<GapProps>(gap_bytes, fill);
  GapEqProps* eq = built_over<GapEqProps>(eq_bytes, fill);
  gap->a = eq->a = 1;
  gap->b = eq->b = 2;
  return div("", component(GapChild, *gap), component(GapEqChild, *eq));
}

TEST(ui_tree_padded_props_built_over_garbage_memo_hit) {
  Screen s;
  route_errors(s);
  g_pad_parent_renders = g_gap_renders = g_gap_eq_renders = 0;
  s.mount(GapParent);
  for (i32 i = 1; i < 10; i++) {
    g_pad_parent.set(i);
    s.act();
  }
  EXPECT_EQ(g_pad_parent_renders, 10);
  EXPECT_EQ(g_gap_renders, 1);     // equal values over other padding bytes: memo hits
  EXPECT_EQ(g_gap_eq_renders, 1);  // with operator==: equal bytes too, no pinned re-render at the 9th render
  EXPECT(s.get_by_text("1 2") && s.get_by_text("eq 1 2"));
  EXPECT(s.ui.verify());
}

Node* OpacityChild(const OpacityProps& p) {
  g_opacity_renders++;
  return txt("", fmt("%g %s", (f64)p.opacity, p.on ? "on" : "off"));
}
Node* OpacityParent() {
  g_pad_parent = use_state(0);
  return div("", component(OpacityChild, OpacityProps{.opacity = g_pad_opacity, .on = true}));
}

TEST(ui_tree_float_props_compare_bits) {
  Screen s;
  route_errors(s);
  g_opacity_renders = 0;
  g_pad_opacity = 0.5f;
  s.mount(OpacityParent);
  auto render = [&s](f32 opacity) {
    g_pad_opacity = opacity;
    g_pad_parent.set(g_pad_parent.get() + 1);
    s.act();
  };
  for (i32 i = 1; i < 10; i++) render(0.5f);
  EXPECT_EQ(g_opacity_renders, 1);  // 10 parent renders with an equal value
  render(0.25f);
  EXPECT_EQ(g_opacity_renders, 2);  // different values compare different
  EXPECT(s.get_by_text("0.25 on"));
  render(0.0f);
  EXPECT_EQ(g_opacity_renders, 3);
  render(-0.0f);
  EXPECT_EQ(g_opacity_renders, 4);  // +0 and -0 differ in bits: exactly one extra render (documented)
  render(-0.0f);
  EXPECT_EQ(g_opacity_renders, 4);
}

Node* CaptureChild(const CaptureProps& p) {
  g_capture_renders++;
  return div("", el(Tag::Button, "", "fade")->on_click(p.on_fade),
                el(Tag::Button, "", "pick")->on_click(p.on_pick));
}
Node* CaptureParent() {
  g_pad_parent = use_state(0);
  f32 opacity = g_pad_opacity;
  i32* p = &g_pad_hits;
  bool flag = g_pad_parent.get() >= 0;
  use_effect([opacity] { g_pad_seen = opacity; }, opacity);
  use_effect([p, flag] { *p += flag ? 1 : 0; });  // no dependencies: at mount only
  use_timeout([p, flag] { *p += flag ? 100 : 0; }, 5);
  return component(CaptureChild, CaptureProps{.on_fade = [opacity] { g_pad_seen = -opacity; },
                                         .on_pick = [p, flag] { *p += flag ? 10000 : 0; }});
}

TEST(ui_tree_float_and_padded_captures_in_hooks_timers_and_props) {
  Screen s;
  route_errors(s);
  g_capture_renders = 0;
  g_pad_hits = 0;
  g_pad_seen = 0;
  g_pad_opacity = 0.5f;
  s.mount(CaptureParent);
  EXPECT_EQ(g_pad_seen, 0.5f);  // the [opacity] effect ran
  EXPECT_EQ(g_pad_hits, 1);     // the [p, flag] effect ran
  s.advance(5);
  EXPECT_EQ(g_pad_hits, 101);  // the [p, flag] timeout fired
  auto render = [&s](f32 opacity) {
    g_pad_opacity = opacity;
    g_pad_parent.set(g_pad_parent.get() + 1);
    s.act();
  };
  for (i32 i = 1; i < 10; i++) render(0.5f);
  EXPECT_EQ(g_capture_renders, 1);  // 10 parent renders: both callbacks keep their bytes
  EXPECT_EQ(g_pad_hits, 101);
  s.click(s.get_by_role(Role::Button, "pick"));
  EXPECT_EQ(g_pad_hits, 10101);
  render(0.25f);
  EXPECT_EQ(g_capture_renders, 2);  // another captured float: other bytes
  EXPECT_EQ(g_pad_seen, 0.25f);     // the effect ran again for its changed dependency
  s.click(s.get_by_role(Role::Button, "fade"));
  EXPECT_EQ(g_pad_seen, -0.25f);  // the child's callback captured the new value
  render(0.0f);
  EXPECT_EQ(g_capture_renders, 3);
  render(-0.0f);
  EXPECT_EQ(g_capture_renders, 4);  // +0 and -0 differ in bits: exactly one extra render
  render(-0.0f);
  EXPECT_EQ(g_capture_renders, 4);
  f32 later = 0.75f;
  s.ui.set_timeout([later] { g_pad_seen = later; }, 5);
  s.advance(5);
  EXPECT_EQ(g_pad_seen, 0.75f);  // a [later] timer fired
  EXPECT(s.ui.verify());
}

// ------------------------------------------------------------------------------------------
// Callback safety, render-phase updates, the purity check, portals

static Fn<void(Event&)> g_saved_handler;
static StateHandle<i32> g_saver_state;
static StateHandle<bool> g_saver_shown;

Node* Saver() {
  auto n = use_state(0);
  g_saver_state = n;
  return el(Tag::Button, "", fmt("%d", n.get()))->on_click([n] { n.set(n.get() + 1); });
}

Node* SaverHost() {
  g_saver_shown = use_state(true);
  return div("", g_saver_shown.get() ? component(Saver) : nullptr);
}

TEST(ui_tree_callbacks_outlive_renders_and_unmounts) {
  Screen s;
  route_errors(s);
  s.mount(SaverHost);
  Element* button = s.doc.root->first->first;
  g_saved_handler = button->handlers()[0].fn;  // captured during the first render
  s.click(button);
  s.click(button);
  EXPECT_EQ(g_saver_state.get(), 2);
  Event e;
  g_saved_handler(e);  // a handler from an older render still works
  s.act();
  EXPECT_EQ(g_saver_state.get(), 3);
  EXPECT_EQ(button->first->text, "3");
  g_saver_shown.set(false);
  s.act();
  g_saved_handler(e);  // after unmount: ignored
  EXPECT(!s.ui.needs_render());
  EXPECT_EQ(g_saver_state.get(), 0);
}

struct DerivedProps {
  i32 value;
};

Node* Derived(const DerivedProps& p) {
  auto prev = use_state(p.value);
  auto changes = use_state(0);
  if (prev.get() != p.value) {  // derived state: set during render, rendered again right away
    prev.set(p.value);
    changes.set(changes.get() + 1);
  }
  return txt("", fmt("%d changes", changes.get()));
}

static StateHandle<i32> g_derived_value;

Node* DerivedHost() {
  g_derived_value = use_state(0);
  return component(Derived, DerivedProps{g_derived_value.get()});
}

TEST(ui_tree_render_phase_updates) {
  Screen s;
  route_errors(s);
  s.mount(DerivedHost);
  EXPECT(s.get_by_text("0 changes"));
  g_derived_value.set(4);
  s.act();
  EXPECT(s.get_by_text("1 changes"));
  EXPECT_EQ(s.ui.stats().rendered, 3);  // host, derived, derived again
}

static i32 g_impure_global = 0;

Node* Impure() { return txt("", fmt("%d", g_impure_global)); }

Node* PureAndImpure() {
  auto count = use_state(3);
  use_effect([] {}, count.get());
  return div("", component(Counter, CounterProps{.start = 2}), component(Impure), fmt("%d", count.get()));
}

TEST(ui_tree_verify_finds_impure_components) {
  Screen s;
  route_errors(s);
  g_impure_global = 0;
  s.mount(PureAndImpure);
  String report;
  EXPECT(s.ui.verify(&report));
  EXPECT_EQ(report.len(), 0);
  u32 renders = g_counter_renders;
  g_impure_global = 7;  // read during render without being state: memoized output is stale
  EXPECT(!s.ui.verify(&report));
  EXPECT(find(report.str(), "text differs") >= 0);
  EXPECT(find(report.str(), "NoProps") >= 0);
  EXPECT_EQ(g_counter_renders, renders + 1);  // verify renders, without effects or commits
  EXPECT(!s.ui.has_effects());
  EXPECT(!s.ui.needs_render());
}

static StateHandle<bool> g_dialog_open;

Node* DialogPage() {
  g_dialog_open = use_state(false);
  return provide(kTheme, 9,
                    div(Str("page"), "content",
                           g_dialog_open.get()
                               ? portal(el(Tag::Dialog, "fixed inset-0", component(Consumer))->aria("label", "Settings"))
                               : nullptr));
}

TEST(ui_tree_portals_render_into_the_overlay_root) {
  Screen s({.fail_on_unknown_classes = false});
  route_errors(s);
  s.mount(DialogPage);
  EXPECT(!s.query_by_role(Role::Dialog));
  g_dialog_open.set(true);
  s.act();
  Element* dialog = s.get_by_role(Role::Dialog, "Settings");
  REQUIRE(dialog);
  Element* overlay = s.ui.overlay_root();
  EXPECT(s.doc.root->last == overlay);  // above the page
  EXPECT(dialog->parent && dialog->parent->parent == overlay);
  EXPECT(s.within(dialog).get_by_text("theme 9"));  // context flows into the portal
  g_dialog_open.set(false);
  s.act();
  EXPECT_EQ(overlay->child_count, 0);
  EXPECT(!s.query_by_role(Role::Dialog));
}

// ------------------------------------------------------------------------------------------
// Testing toolkit

struct Todo {
  u32 id;
  String text;
  bool done;
};

struct TodoItemProps {
  u32 id;
  Str text;
  bool done;
  StateHandle<Array<Todo>> todos;
};

Node* TodoItem(const TodoItemProps& p) {
  StateHandle<Array<Todo>> todos = p.todos;
  u32 id = p.id;
  return el(Tag::Li, p.done ? Str("flex gap-2 line-through") : Str("flex gap-2"),
               el(Tag::Input)
                   ->attr("type", "checkbox")
                   ->aria("label", p.text)
                   ->checked(p.done)
                   ->on_click([todos, id] {
                     todos.update([&](Array<Todo>& a) {
                       for (Todo& t : a)
                         if (t.id == id) t.done = !t.done;
                     });
                   }),
               txt("", p.text),
               el(Tag::Button, "", "Delete")
                   ->aria("label", fmt("Delete %.*s", (int)p.text.len(), p.text.ptr))
                   ->on_click([todos, id] {
                     todos.update([&](Array<Todo>& a) {
                       for (u32 i = 0; i < a.len; i++)
                         if (a[i].id == id) a.remove(i);
                     });
                   }));
}

Node* TodoApp() {
  auto todos = use_state_with([] { return Array<Todo>(); });
  auto draft = use_state(String());
  auto next_id = use_state(1u);
  return div("flex flex-col gap-2",
                el(Tag::Input, "border")
                    ->placeholder("What needs doing?")
                    ->value(draft.get().str())
                    ->on_text([draft](Event& e) { draft.update([&](String& s) { s.append(e.text); }); }),
                el(Tag::Button, "", "Add")->on_click([todos, draft, next_id] {
                  if (!draft.get().len()) return;
                  todos.update([&](Array<Todo>& a) { a.push(Todo{next_id.get(), String(draft.get().str()), false}); });
                  next_id.set(next_id.get() + 1);
                  draft.set(String());
                }),
                el(Tag::Ul, "", map(todos.get(), [&](const Todo& t) {
                        return component(TodoItem, TodoItemProps{.id = t.id, .text = t.text.str(), .done = t.done, .todos = todos})
                            ->key(t.id);
                      })),
                txt("text-sm", fmt("%u left", [&] {
                          u32 n = 0;
                          for (const Todo& t : todos.get()) n += !t.done;
                          return n;
                        }())));
}

TEST(ui_testing_todo_list) {
  Screen s;
  route_errors(s);
  s.mount(TodoApp);
  Element* input = s.get_by_placeholder("What needs doing?");
  Element* add = s.get_by_role(Role::Button, "Add");
  s.type(input, "Buy milk");
  EXPECT_EQ(input->text, "Buy milk");
  s.click(add);
  EXPECT_EQ(input->text, "");  // controlled: cleared with the draft
  s.type(input, "Walk dog");
  s.click(add);
  EXPECT_EQ(s.get_all_by_role(Role::ListItem).len, 2);
  EXPECT(s.get_by_text("2 left"));
  Element* walk = s.get_by_text("Walk dog");
  Element* milk_box = s.get_by_role(Role::Checkbox, "Buy milk");
  s.click(milk_box);
  EXPECT((milk_box->state & StateChecked) != 0);
  EXPECT_EQ(milk_box->parent->classes, "flex gap-2 line-through");
  EXPECT(s.get_by_text("1 left"));
  s.click(s.get_by_role(Role::Button, "Delete Buy milk"));
  EXPECT_EQ(s.get_all_by_role(Role::ListItem).len, 1);
  EXPECT(s.get_by_text("Walk dog") == walk);  // keyed: the remaining item kept its element
  EXPECT(!s.query_by_role(Role::Checkbox, "Buy milk"));
}

Node* SignupForm() {
  auto email = use_state(String());
  auto password = use_state(String());
  auto submitted = use_state(false);
  bool valid = find(email.get().str(), '@') > 0 && password.get().len() >= 8;
  Str email_id = use_id();
  Str password_id = use_id();
  return el(Tag::Form, "grid gap-4",
               el(Tag::Label, "", "Email")->attr("for", email_id),
               el(Tag::Input, "")
                   ->attr("id", email_id)
                   ->attr("type", "email")
                   ->value(email.get().str())
                   ->on_text([email](Event& e) { email.update([&](String& v) { v.append(e.text); }); }),
               el(Tag::Label, "", "Password",
                     el(Tag::Input, "")
                         ->attr("id", password_id)
                         ->attr("type", "password")
                         ->value(password.get().str())
                         ->on_text([password](Event& e) { password.update([&](String& v) { v.append(e.text); }); })),
               el(Tag::Button, "", "Sign up")
                   ->attr("type", "submit")
                   ->disabled(!valid)
                   ->on_click([submitted] { submitted.set(true); }),
               submitted.get() ? txt("", "Welcome!") : nullptr);
}

TEST(ui_testing_form_submit_enabled_when_valid) {
  Screen s;
  route_errors(s);
  s.mount(SignupForm);
  Element* submit = s.get_by_role(Role::Button, "Sign up");
  EXPECT((submit->state & StateDisabled) != 0);
  s.click(submit);
  EXPECT(!s.query_by_text("Welcome!"));
  s.type(s.get_by_label_text("Email"), "me@example.com");
  EXPECT((submit->state & StateDisabled) != 0);
  s.type(s.get_by_label_text("Password"), "hunter2");
  EXPECT((submit->state & StateDisabled) != 0);  // 7 characters
  s.type(s.get_by_label_text("Password"), "!");
  EXPECT((submit->state & StateDisabled) == 0);
  EXPECT_EQ(s.get_by_role(Role::Textbox, "Email")->text, "me@example.com");
  s.click(submit);
  EXPECT(s.get_by_text("Welcome!"));
}

static const char* const kTabNames[] = {"Account", "Password", "Billing"};

Node* Tabs() {
  auto active = use_state(0u);
  Ui* uip = &current_ui();
  return div("",
                div("flex gap-1", repeat(3, [&](u32 i) {
                         bool selected = active.get() == i;
                         return el(Tag::Button, "px-3", cstr(kTabNames[i]))
                             ->role("tab")
                             ->attr("aria-selected", selected ? Str("true") : Str("false"))
                             ->tab_index(selected ? 0 : -1)
                             ->on_click([active, i] { active.set(i); })
                             ->on_key_down([active, uip, i](Event& e) {
                               u32 n;
                               if (e.key == Key::Right) n = (i + 1) % 3;
                               else if (e.key == Key::Left) n = (i + 2) % 3;
                               else return;
                               e.prevent_default();
                               active.set(n);
                               uip->focus(nth(e.current->parent, n));
                             });
                       }))
                    ->role("tablist"),
                div("p-4", fmt("%s settings", kTabNames[active.get()]))->role("tabpanel")->tab_index(0),
                el(Tag::Button, "", "Save"));
}

TEST(ui_testing_tabs_with_roving_focus) {
  Screen s;
  route_errors(s);
  s.mount(Tabs);
  s.tab();
  Element* account = s.get_by_role(Role::Tab, "Account");
  EXPECT(s.doc.focus == account);
  EXPECT(s.doc.focus_visible && (account->state & StateFocusVisible));
  s.key(Key::Right);
  Element* password = s.get_by_role(Role::Tab, "Password");
  EXPECT(s.doc.focus == password);
  EXPECT_EQ(find_attr(password, "aria-selected")->value, "true");
  EXPECT_EQ(find_attr(account, "aria-selected")->value, "false");
  EXPECT_EQ(password->tab_index, 0);
  EXPECT_EQ(account->tab_index, -2);  // tab_index(-1): HTML tabindex="-1" (ui/dom.h)
  EXPECT(s.get_by_text("Password settings"));
  s.key(Key::Right);
  s.key(Key::Right);
  EXPECT(s.doc.focus == account);  // wraps
  s.key(Key::Left);
  Element* billing = s.get_by_role(Role::Tab, "Billing");
  EXPECT(s.doc.focus == billing);
  s.tab();  // out of the tab list: one stop per list
  EXPECT(s.doc.focus == s.get_by_role(Role::TabPanel));
  s.tab();
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Save"));
  s.tab(true);
  s.tab(true);
  EXPECT(s.doc.focus == billing);
  EXPECT((s.get_by_role(Role::TabList)->state & StateFocusWithin) != 0);
}

Node* QueryPage() {
  return el(
      Tag::Main, "", el(Tag::H1, "", "Settings"),
      el(Tag::Nav, "", el(Tag::A, "", "Home")->attr("href", "/"), el(Tag::A, "", "Docs")->attr("href", "/docs"),
            el(Tag::A, "", "No href")),
      el(Tag::Label, "", "Name ", el(Tag::Input)->placeholder("Jane Doe")),
      el(Tag::Button, "", icon("size-4", 7), "Save")->test_id("save"),
      el(Tag::Button)->aria("label", "Close")->test_id("close"),
      el(Tag::Section, "", el(Tag::H2, "", "Danger zone")->attr("id", "dz"), el(Tag::Button, "", "Delete account"))
          ->aria("labelledby", "dz"),
      div("", "Ghost text", el(Tag::Button, "", "Ghost"))->aria("hidden", "true"),
      el(Tag::Ul, "", el(Tag::Li, "", "one"), el(Tag::Li, "", "two")));
}

TEST(ui_testing_queries) {
  Screen s;
  route_errors(s);
  s.mount(QueryPage);
  EXPECT(s.get_by_role(Role::Heading, "Settings")->tag == Tag::H1);
  EXPECT_EQ(s.get_all_by_role(Role::Link).len, 2);  // an anchor without href is not a link
  EXPECT_EQ(find_attr(s.get_by_role(Role::Link, "Docs"), "href")->value, "/docs");
  Element* name = s.get_by_label_text("Name");
  EXPECT(name && name->tag == Tag::Input);
  EXPECT(s.get_by_placeholder("Jane Doe") == name);
  EXPECT(s.get_by_role(Role::Textbox, "Name") == name);
  EXPECT(s.get_by_role(Role::Button, "Save") == s.get_by_test_id("save"));
  EXPECT(s.get_by_role(Role::Button, "Close") == s.get_by_test_id("close"));
  Element* danger = s.get_by_role(Role::Region, "Danger zone");
  REQUIRE(danger);
  EXPECT_EQ(testing::text_content(s.within(danger).get_by_role(Role::Button)).str(), "Delete account");
  EXPECT(!s.query_by_role(Role::Button, "Ghost"));  // inside aria-hidden
  EXPECT(s.get_by_text("Ghost"));                   // text queries still see it
  EXPECT_EQ(s.get_all_by_role(Role::ListItem).len, 2);
  EXPECT(s.get_by_text("Danger", Match::Substring)->tag == Tag::H2);
  EXPECT(s.get_by_text("  Danger   zone ") != nullptr);  // whitespace is normalized
  EXPECT_EQ(testing::role_of(s.get_by_text("one")), Role::ListItem);
  EXPECT_EQ(testing::role_name(Role::ColumnHeader), "columnheader");

  // Errors: none or several where one was expected.
  test::ScreenErrorCount reported(s);
  EXPECT(!s.get_by_role(Role::Button));  // several buttons
  EXPECT(!s.get_by_text("nothing like this"));
  EXPECT_EQ(reported.count, 2);
  EXPECT(find(s.last_error.str(), "unable to find an element by text \"nothing like this\"") >= 0);
  EXPECT(!s.query_by_text("nothing like this"));
  EXPECT_EQ(reported.count, 2);  // query_by: none is fine
  EXPECT(s.query_all_by_text("nothing").len == 0);
  EXPECT_EQ(reported.count, 2);
}

Node* Snapshot() {
  return div(Str("card p-4"), el(Tag::H2, "text-lg", "Title"), txt("text-sm text-muted", "Body \"quoted\""),
                el(Tag::Button, Str("btn"), icon("size-4", 3), "OK")->data("slot", "button")->disabled(),
                el(Tag::Input)->attr("type", "text")->value("hi"), div(Str("empty"))->var("--w", "16rem"));
}

TEST(ui_testing_debug_dump) {
  Screen s({.fail_on_unknown_classes = false});
  route_errors(s);
  s.mount(Snapshot);
  EXPECT_EQ(s.debug().str(),
            "<div class=\"card p-4\">\n"
            "  <h2 class=\"text-lg\">\n"
            "    \"Title\"\n"
            "  </h2>\n"
            "  <text class=\"text-sm text-muted\">Body \\\"quoted\\\"</text>\n"
            "  <button class=\"btn\" data-slot=\"button\" disabled>\n"
            "    <icon class=\"size-4\" icon=3 />\n"
            "    \"OK\"\n"
            "  </button>\n"
            "  <input type=\"text\" value=\"hi\" />\n"
            "  <div class=\"empty\" --w=\"16rem\" />\n"
            "</div>\n");
}

static u32 g_focus = 0, g_blur = 0;
static String g_events;

Node* HoverPanel() {
  return div(Str("panel"),
                el(Tag::Button, "", "First")
                    ->on_pointer_enter([](Event&) { g_events.append("enter first;"); })
                    ->on_pointer_leave([](Event&) { g_events.append("leave first;"); })
                    ->on_focus([](Event&) { g_focus++; })
                    ->on_blur([](Event&) { g_blur++; }),
                el(Tag::Button, "", "Disabled")->disabled(), el(Tag::Button, "", "Last"))
      ->on_pointer_enter([](Event&) { g_events.append("enter panel;"); })
      ->on_pointer_leave([](Event&) { g_events.append("leave panel;"); })
      ->on(EventType::Click, [](Event& e) { g_events.appendf("capture %s;", e.target->first ? e.target->first->text.ptr : "?"); }, true);
}

TEST(ui_testing_hover_focus_and_tab_order) {
  Screen s({.fail_on_unknown_classes = false});
  route_errors(s);
  g_events.clear();
  g_focus = g_blur = 0;
  s.mount(HoverPanel);
  Element* first = s.get_by_role(Role::Button, "First");
  Element* panel = first->parent;
  s.hover(first);
  EXPECT_EQ(g_events.str(), "enter panel;enter first;");  // outermost first
  EXPECT((first->state & StateHover) && (panel->state & StateHover));
  s.unhover();
  EXPECT_EQ(g_events.str(), "enter panel;enter first;leave first;leave panel;");
  EXPECT(!(first->state & StateHover) && !(panel->state & StateHover));
  g_events.clear();
  s.click(first);
  EXPECT(find(g_events.str(), "capture First;") >= 0);  // the panel's capture handler saw the click
  EXPECT(s.doc.focus == first && g_focus == 1);
  EXPECT(!s.doc.focus_visible);  // pointer focus
  s.tab();  // skips the disabled button
  EXPECT(s.doc.focus == s.get_by_role(Role::Button, "Last"));
  EXPECT_EQ(g_blur, 1);
  s.blur();
  EXPECT(!s.doc.focus);
  EXPECT(!(panel->state & StateFocusWithin));
}

// ------------------------------------------------------------------------------------------
// More semantics

// The target API: props with defaults and a callback, an icon, data attributes, use_effect with
// dependencies after the callback, keyed rows from app data.
struct ButtonProps {
  Str label;
  bool disabled = false;
  Fn<void()> on_click;
};

Node* Button(const ButtonProps& p) {
  return el(Tag::Button, "inline-flex items-center gap-2 rounded-md px-4 h-9 bg-primary text-primary-foreground",
               icon("size-4", 42 /* icon id */), p.label)
      ->attr("data-slot", "button")
      ->disabled(p.disabled)
      ->on_click(p.on_click);
}

struct Entry {
  u32 id;
  Str name;
};
struct RowProps {
  const Entry* item;
};

Node* RowView(const RowProps& p) { return el(Tag::Li, "py-1", p.item->name); }

static Array<Entry> g_entries;
static String g_effect_log;

struct SpecCounterProps {
  i32 start = 0;
};

Node* SpecCounter(const SpecCounterProps& p) {
  StateHandle<i32> count = use_state(p.start);  // persists across renders, keyed by call site
  use_effect([=] { g_effect_log.appendf("count %d;", count.get()); }, count.get());  // deps after the callback
  return div("flex flex-col gap-2", txt("text-sm text-muted-foreground", fmt("Count: %d", count.get())),
                component(Button, {.label = "Increment", .on_click = [count] { count.set(count.get() + 1); }}),
                el(Tag::Ul, "", map(g_entries, [&](const Entry& it) { return component(RowView, {.item = &it})->key(it.id); })));
}

TEST(ui_tree_target_api_example) {
  g_entries.clear();
  g_entries.push(Entry{1, "alpha"});
  g_entries.push(Entry{2, "beta"});
  g_effect_log.clear();
  Document doc;
  Ui ui;
  u32 frames = 0;
  u32* fp = &frames;
  ui.options.request_frame = [fp] { (*fp)++; };
  ui.mount(&doc, SpecCounter, SpecCounterProps{.start = 1});
  EXPECT_EQ(frames, 1);
  ui.render();
  ui.flush_layout_effects();
  ui.flush_effects();
  EXPECT_EQ(g_effect_log.str(), "count 1;");
  Element* col = doc.root->first;
  REQUIRE_EQ(col->child_count, 3);
  Element* button = nth(col, 1);
  EXPECT(button->tag == Tag::Button);
  EXPECT_EQ(find_attr(button, "data-slot")->value, "button");
  EXPECT(button->first->tag == Tag::Icon && button->first->icon == 42);
  EXPECT_EQ(button->last->text, "Increment");
  EXPECT(button->focusable && button->tab_index == 0);
  Element* ul = col->last;
  EXPECT_EQ(ul->child_count, 2);
  EXPECT_EQ(ul->first->first->text, "alpha");
  Event e;
  e.type = EventType::Click;
  e.target = button;
  button->handlers()[0].fn(e);
  EXPECT_EQ(frames, 2);
  EXPECT(ui.needs_render());
  ui.render();
  ui.flush_layout_effects();
  ui.flush_effects();
  EXPECT_EQ(col->first->text, "Count: 2");
  EXPECT_EQ(g_effect_log.str(), "count 1;count 2;");
  // The counter only: the button's props are equal (the same label and state handle, padding
  // cleared) and the rows' props point to the same entries.
  EXPECT_EQ(ui.stats().rendered, 1);
  EXPECT_EQ(ui.stats().skipped, 3);
}

struct CountState {
  i32 n;
  bool operator==(const CountState&) const = default;
};
enum class Op : u8 { Inc, Dec, Reset };

static CountState reduce(const CountState& s, const Op& op) {
  switch (op) {
    case Op::Inc: return {s.n + 1};
    case Op::Dec: return {s.n - 1};
    case Op::Reset: return {0};
  }
  return s;
}

static Reducer<CountState, Op> g_reducer;

Node* ReducerView() {
  g_reducer = use_reducer(reduce, CountState{5});
  return txt("", fmt("%d", g_reducer.get().n));
}

inline const Context<i32> kLevel{0};

Node* LevelReader() { return txt(Str("level"), fmt("level %d", use_context(kLevel))); }

Node* NestedProviders() {
  return div("", component(LevelReader), provide(kLevel, 1, component(LevelReader), provide(kLevel, 2, component(LevelReader))));
}

TEST(ui_tree_reducer_and_nested_providers) {
  Screen s;
  route_errors(s);
  s.mount(ReducerView);
  g_reducer.dispatch(Op::Inc);
  g_reducer.dispatch(Op::Inc);
  g_reducer.dispatch(Op::Dec);
  s.act();
  EXPECT_EQ(s.doc.root->first->text, "6");
  g_reducer.dispatch(Op::Reset);
  s.act();
  EXPECT_EQ(s.doc.root->first->text, "0");

  Screen n({.fail_on_unknown_classes = false});
  route_errors(n);
  n.mount(NestedProviders);
  EXPECT(n.get_by_text("level 0") && n.get_by_text("level 1") && n.get_by_text("level 2"));  // the nearest provider wins
}

static bool g_effect_on = true;
static StateHandle<i32> g_cond_bump;

Node* ConditionalEffect() {
  g_cond_bump = use_state(0);
  if (g_effect_on) {
    use_effect([] {
      g_log.append("on;");
      return [] { g_log.append("off;"); };
    });
  }
  return txt("", "x");
}

TEST(ui_tree_effect_not_called_is_cleaned_up) {
  Screen s;
  route_errors(s);
  g_log.clear();
  g_effect_on = true;
  s.mount(ConditionalEffect);
  EXPECT_EQ(g_log.str(), "on;");
  g_effect_on = false;
  g_cond_bump.set(1);
  s.act();
  EXPECT_EQ(g_log.str(), "on;off;");
  g_cond_bump.set(2);
  s.act();
  EXPECT_EQ(g_log.str(), "on;off;");
  g_effect_on = true;  // called again: runs again
  g_cond_bump.set(3);
  s.act();
  EXPECT_EQ(g_log.str(), "on;off;on;");
}

static StateHandle<i32> g_switch_bump, g_kind_state;
static u32 g_kind = 0;

Node* KindA() {
  g_kind_state = use_state(1);
  return txt("", fmt("A %d", g_kind_state.get()));
}
Node* KindB() {
  g_kind_state = use_state(100);
  return txt("", fmt("B %d", g_kind_state.get()));
}

// A call site inside a template: every instantiation shares it.
template<typename T> StateHandle<T> use_value(T init) { return use_state(init); }

static f64 g_seen_f64 = 0;
static i32 g_seen_i32 = 0;

Node* Switcher() {
  g_switch_bump = use_state(0);
  if (g_kind == 2) g_seen_f64 = use_value<f64>(2.5).get();
  else g_seen_i32 = use_value<i32>(7).get();
  return div("", g_kind == 1 ? component(KindB)->key(9) : component(KindA)->key(9));
}

TEST(ui_tree_type_changes_remount_and_reset_hooks) {
  Screen s;
  route_errors(s);
  g_kind = 0;
  s.mount(Switcher);
  g_kind_state.set(5);
  s.act();
  EXPECT(s.get_by_text("A 5"));
  g_kind = 1;  // same key, another component: a new instance
  g_switch_bump.set(1);
  s.act();
  EXPECT(s.get_by_text("B 100"));
  g_kind = 0;
  g_switch_bump.set(2);
  s.act();
  EXPECT(s.get_by_text("A 1"));  // fresh state
  EXPECT_EQ(g_seen_i32, 7);
  g_kind = 2;  // the template's call site now holds an f64: a fresh value, not the i32's bits
  g_switch_bump.set(3);
  s.act();
  EXPECT_EQ(g_seen_f64, 2.5);
}

static u32 g_output_mode = 1;
static StateHandle<i32> g_output_bump;

Node* MultiRoot() {
  g_output_bump = use_state(0);
  if (g_output_mode == 0) return nullptr;
  if (g_output_mode == 1) return fragment(el(Tag::P, "", "a"), el(Tag::P, "", "b"));
  return el(Tag::P, "", "c");
}

Node* MultiHost() { return div("", el(Tag::H1, "", "head"), component(MultiRoot), el(Tag::Footer, "", "foot")); }

TEST(ui_tree_components_render_nothing_one_or_many_roots) {
  Screen s;
  route_errors(s);
  g_output_mode = 1;
  s.mount(MultiHost);
  Element* div = s.doc.root->first;
  EXPECT_EQ(s.debug().str(),
            "<div>\n  <h1>\n    \"head\"\n  </h1>\n  <p>\n    \"a\"\n  </p>\n  <p>\n    \"b\"\n  </p>\n  <footer>\n    \"foot\"\n  "
            "</footer>\n</div>\n");
  g_output_mode = 0;
  g_output_bump.set(1);
  s.act();
  EXPECT_EQ(div->child_count, 2);
  g_output_mode = 2;
  g_output_bump.set(2);
  s.act();
  EXPECT_EQ(div->child_count, 3);
  EXPECT_EQ(nth(div, 1)->first->text, "c");
  EXPECT(div->last->tag == Tag::Footer);
}

static u32 g_dupes = 3;

Node* DuplicateKeys() {
  auto bump = use_state(0);
  g_switch_bump = bump;
  return el(Tag::Ul, "", repeat(g_dupes, [&](u32 i) { return el(Tag::Li, "", fmt("%u", i))->key(7); }));
}

TEST(ui_tree_duplicate_keys_do_not_break) {
  Screen s;
  route_errors(s);
  g_dupes = 3;
  s.mount(DuplicateKeys);
  EXPECT_EQ(s.doc.root->first->child_count, 3);
  g_dupes = 2;
  g_switch_bump.set(1);
  s.act();
  EXPECT_EQ(s.doc.root->first->child_count, 2);
  EXPECT_EQ(s.doc.root->first->last->first->text, "1");
}

struct DepthProps {
  u32 left;
};

Node* Nest(const DepthProps& p) {
  if (!p.left) return txt(Str("leaf"), "bottom");
  return div(Str("nest"), component(Nest, DepthProps{p.left - 1}));
}

Node* DeepTree() { return component(Nest, DepthProps{5000}); }

TEST(ui_tree_deep_trees_and_interned_classes) {
  // The tree module alone (style, layout and paint recurse per level: the frame pipeline is not
  // meant for 5000 levels).
  Document doc;
  Ui ui;
  ui.mount(&doc, DeepTree);
  ui.render();
  u32 depth = 0;
  Element* e = doc.root;
  while (e->first) {
    e = e->first;
    depth++;
  }
  EXPECT_EQ(depth, 5001);  // component nesting costs no machine stack (an explicit work stack)
  EXPECT_EQ(e->text, "bottom");
  // Class strings are interned: equal strings share storage, and outlive the render that made them.
  Element* a = doc.root->first;
  EXPECT(a->classes.ptr == a->first->classes.ptr);
  EXPECT_EQ(ui.memory().interned, 2);
  ui.unmount();
  EXPECT_EQ(ui.memory().elements, 0);
  EXPECT_EQ(ui.memory().pool_bytes, 0);  // everything returned to the pool
}

Node* AttrsAndHandlers() { return div(Str("x"))->attr("data-a", "1")->on_click([] {}); }

TEST(ui_tree_caller_owned_attrs_and_handlers_survive_unmount) {
  // An element's attrs and handlers may be pointed at the caller's arrays: the tree frees its own
  // buffers, never the arrays the slices show.
  Document doc;
  Ui ui;
  ui.mount(&doc, AttrsAndHandlers);
  ui.render();
  Element* el = doc.root->first;
  REQUIRE(el && el->attrs().len == 1 && el->handlers().len == 1);
  Attr mine[1] = {{Str("id"), Str("mine")}};
  Handler hs[1];
  hs[0].type = EventType::Click;
  hs[0].capture = true;
  u8 attr_bytes[sizeof mine], handler_bytes[sizeof hs];
  memcpy(attr_bytes, (const void*)mine, sizeof mine);
  memcpy(handler_bytes, (const void*)hs, sizeof hs);
  el->set_attrs(Slice<const Attr>(mine, 1));
  el->set_handlers(Slice<const Handler>(hs, 1));
  ui.unmount();
  EXPECT(memcmp(attr_bytes, (const void*)mine, sizeof mine) == 0);
  EXPECT(memcmp(handler_bytes, (const void*)hs, sizeof hs) == 0);
  EXPECT_EQ(ui.memory().pool_bytes, 0);  // the tree's own buffers went back to the pool
}

static StateHandle<i32> g_restart_dep;
static i32 g_timeouts = 0;

Node* RestartingTimeout() {
  g_restart_dep = use_state(0);
  use_timeout([] { g_timeouts++; }, 100, g_restart_dep.get());
  return txt("", "t");
}

TEST(ui_tree_timeout_restarts_when_dependencies_change) {
  Screen s;
  route_errors(s);
  g_timeouts = 0;
  s.mount(RestartingTimeout);
  s.advance(60);
  g_restart_dep.set(1);  // restarts the countdown
  s.act();
  s.advance(60);
  EXPECT_EQ(g_timeouts, 0);
  s.advance(40);
  EXPECT_EQ(g_timeouts, 1);
  s.advance(500);
  EXPECT_EQ(g_timeouts, 1);  // once
}
static StateHandle<i32> g_cap_dep, g_cap_other;
static String g_cap_log;

Node* CapturingEffect() {
  g_cap_dep = use_state(0);
  g_cap_other = use_state(0);
  Str label = fmt("label-%d", g_cap_dep.get());  // render memory, captured by the effect and its cleanup
  use_effect(
      [label] {
        g_cap_log.appendf("run %.*s;", (int)label.len(), label.ptr);
        return [label] { g_cap_log.appendf("cleanup %.*s;", (int)label.len(), label.ptr); };
      },
      g_cap_dep.get());
  return txt("", fmt("%d", g_cap_other.get()));
}

TEST(ui_tree_effects_keep_the_render_they_captured) {
  g_cap_log.clear();
  {
    Screen s;
    route_errors(s);
    s.mount(CapturingEffect);
    EXPECT_EQ(g_cap_log.str(), "run label-0;");
    for (i32 i = 1; i <= 5; i++) {  // renders that keep the effect: the first render's region stays pinned
      g_cap_other.set(i);
      s.act();
    }
    g_cap_dep.set(1);
    s.act();
    EXPECT_EQ(g_cap_log.str(), "run label-0;cleanup label-0;run label-1;");
  }
  EXPECT_EQ(g_cap_log.str(), "run label-0;cleanup label-0;run label-1;cleanup label-1;");
}
static StateHandle<i32> g_memo_key, g_memo_noise;

Node* MemoizedLabel() {
  g_memo_key = use_state(1);
  g_memo_noise = use_state(0);
  // A memoized view into render memory: later renders reuse it after its render ended.
  const Str& label = use_memo([&] { return fmt("memo-%d", g_memo_key.get()); }, g_memo_key.get());
  // Different bytes where a reused block would put the first render's string.
  Str pad = fmt("%.*s", 1 + g_memo_noise.get() % 7, "#######");
  return txt("", fmt("%.*s/%d%.0s", (int)label.len(), label.ptr, g_memo_noise.get(), pad.ptr));
}

struct Theme {
  Str name;  // points into the provider's render memory
  i32 size;
};
inline const Context<Theme> kThemeName{Theme{"none", 0}};

struct ThemedProps {
  Str name;
  bool operator==(const ThemedProps& o) const { return name == o.name; }  // compares text
};

static StateHandle<i32> g_leaf_noise;
static String g_leaf_name;
static u32 g_leaf_renders = 0;

Node* ThemedLeaf(const ThemedProps& p) {
  g_leaf_renders++;
  g_leaf_name.clear();
  g_leaf_name.append(p.name);  // read the props before this render allocates anything
  g_leaf_noise = use_state(0);
  return txt(Str("leaf"), fmt("%.*s#%d", (int)p.name.len(), p.name.ptr, g_leaf_noise.get()));
}

Node* ThemeConsumer() {
  const Theme& t = use_context(kThemeName);
  return div("", component(ThemedLeaf, ThemedProps{t.name}));  // passes the provider's memory down
}

// Memoized (no props): the consumer it creates is not created by the provider's owner, so the
// consumer's own region chain does not reach the provider's render memory; its context read does.
Node* ThemeMiddle() { return component(ThemeConsumer); }

static StateHandle<i32> g_theme_size, g_theme_word;

Node* ThemeProvider() {
  g_theme_size = use_state(0);
  g_theme_word = use_state(0);
  // A new string each render (same text) at a moving offset, so stale views read other bytes.
  Str pad = fmt("%.*s", 1 + g_theme_size.get() % 7, "#######");
  Theme t{fmt(g_theme_word.get() ? "dim" : "dark"), g_theme_size.get() + (i32)(pad.len() - pad.len())};
  return provide(kThemeName, t, component(ThemeMiddle));
}

TEST(ui_tree_memo_and_context_values_may_point_into_render_memory) {
  Screen s;
  route_errors(s);
  s.mount(MemoizedLabel);
  for (i32 i = 1; i <= 4; i++) {
    g_memo_noise.set(i);
    s.act();
  }
  EXPECT_EQ(s.doc.root->first->text, "memo-1/4");  // the memo's render is still alive
  g_memo_key.set(2);
  s.act();
  EXPECT_EQ(s.doc.root->first->text, "memo-2/4");

  Screen t({.fail_on_unknown_classes = false});
  route_errors(t);
  t.mount(ThemeProvider);
  g_theme_word.set(1);  // the leaf takes props pointing into this provider render
  t.act();
  u32 leaf_renders = g_leaf_renders;
  for (i32 i = 1; i <= 4; i++) {  // the consumer renders (new value), the leaf keeps its equal props
    g_theme_size.set(i);
    t.act();
  }
  // Kept: its memo comparison read the kept text each time (it must still be there, or the
  // comparison reads reused memory and the leaf re-renders).
  EXPECT_EQ(g_leaf_renders, leaf_renders);
  g_leaf_noise.set(1);  // the leaf renders with the props it kept: their text must still be there
  t.act();
  EXPECT_EQ(g_leaf_name.str(), "dim");
  EXPECT(t.get_by_text("dim#1"));
}
static String g_keys;

Node* KeyPanel() {
  auto value = use_state(String());
  return div("",
                el(Tag::Button, "", "Open")
                    ->on_double_click([](Event& e) { g_keys.appendf("dbl %u;", e.clicks); })
                    ->on_click([](Event& e) { g_keys.appendf("click %u;", e.clicks); }),
                el(Tag::TextArea, "")
                    ->aria("label", "Notes")
                    ->value(value.get().str())
                    ->on_text([value](Event& e) { value.update([&](String& v) { v.append(e.text); }); })
                    ->on_key_down([value](Event& e) {
                      if (e.key == Key::Enter && (e.mods & platform::ModCtrl)) {
                        g_keys.append("submit;");
                        e.prevent_default();
                      } else if (e.key == Key::Backspace) {
                        value.update([](String& v) {
                          usize n = v.len();
                          while (n > 0 && ((u8)v.str()[n - 1] & 0xC0) == 0x80) n--;  // a whole code point
                          if (n > 0) n--;
                          String t;
                          t.append(sub(v.str(), 0, n));
                          v = move(t);
                        });
                      }
                    }));
}

TEST(ui_testing_double_click_keys_and_text) {
  Screen s;
  route_errors(s);
  g_keys.clear();
  s.mount(KeyPanel);
  s.double_click(s.get_by_role(Role::Button, "Open"));
  EXPECT_EQ(g_keys.str(), "click 1;click 2;dbl 2;");
  g_keys.clear();
  Element* notes = s.get_by_role(Role::Textbox, "Notes");
  s.type(notes, "hi\u00e9");  // multi-byte code points arrive whole
  EXPECT_EQ(notes->text, "hi\u00e9");
  s.key(Key::Backspace);  // the default action and the controlled value agree
  EXPECT_EQ(notes->text, "hi");
  s.key(Key::Enter, platform::ModCtrl);
  EXPECT_EQ(g_keys.str(), "submit;");
  // Enter and Space activate a focused button.
  Element* open = s.get_by_role(Role::Button, "Open");
  s.focus(open);
  g_keys.clear();
  s.key(Key::Enter);
  s.key(Key::Space);
  EXPECT_EQ(g_keys.str(), "click 0;click 0;");
}

TEST(ui_testing_on_context_menu) {
  Screen s;
  route_errors(s);
  g_keys.clear();
  s.mount(+[]() {
    return el(Tag::Button, "", "Open")
        ->on_click([] { g_keys.append("click;"); })
        ->on_context_menu(nullptr)
        ->on_context_menu([](Event& e) {
          EXPECT_EQ(e.type, EventType::ContextMenu);
          EXPECT_EQ(e.button, platform::MouseButton::Right);
          g_keys.append("menu;");
        });
  });
  Element* open = s.get_by_role(Role::Button, "Open");
  s.click(open);
  s.press(open, platform::MouseButton::Right);
  EXPECT_EQ(g_keys.str(), "click;menu;");
}

// ------------------------------------------------------------------------------------------
// Node lifetimes, asChild, memo pins, timers, structure, custom hooks, controlled inputs and
// removed elements

// A different amount of render memory each time, so stale views land on other bytes.
static Str filler(i32 n) { return fmt("%.*s", 1 + (int)((u32)n % 7), "#######"); }

struct SlotProps {
  const Node* header = nullptr;
  const Node* footer = nullptr;
};

static StateHandle<i32> g_slot_own, g_slot_app;

Node* SlotCard(const SlotProps& p) {
  g_slot_own = use_state(0);
  i32 n = g_slot_own.get();
  return div(Str("card"), p.header, txt("", fmt("body %d%.0s", n, filler(n).ptr)), p.footer);
}

Node* SlotApp() {
  g_slot_app = use_state(0);
  i32 n = g_slot_app.get();
  return component(SlotCard, SlotProps{.header = txt(Str("title"), "Hello"),
                                  .footer = el(Tag::Button, "", fmt("Save %d%.0s", n, filler(n).ptr))});
}

static StateHandle<i32> g_slot_memo_dep, g_slot_memo_noise;

Node* SlotMemoApp() {
  g_slot_memo_dep = use_state(0);
  g_slot_memo_noise = use_state(0);
  i32 dep = g_slot_memo_dep.get();
  Str title = use_memo([&] { return fmt("memo %d", dep); }, dep);
  filler(g_slot_memo_noise.get());
  return div(Str("app"), component(SlotCard, SlotProps{.header = txt(Str("title"), title)}));
}

inline const Context<const Node*> kSlotNode{nullptr};
static StateHandle<i32> g_slot_ctx_app, g_slot_ctx_reader;

Node* SlotNodeReader() {
  const Node* n = use_context(kSlotNode);
  g_slot_ctx_reader = use_state(0);
  i32 k = g_slot_ctx_reader.get();
  return div(Str("reader"), n, txt("", fmt("%d%.0s", k, filler(k).ptr)));
}

Node* SlotNodeMiddle() { return component(SlotNodeReader); }

Node* SlotNodeApp() {
  g_slot_ctx_app = use_state(0);
  i32 n = g_slot_ctx_app.get();
  return provide(kSlotNode, (const Node*)txt(Str("ctx"), fmt("ctx %d", n)), component(SlotNodeMiddle));
}

TEST(ui_tree_nodes_in_props_memo_and_context_live_while_used) {
  Screen s({.fail_on_unknown_classes = false});
  route_errors(s);
  s.mount(SlotApp);
  Element* title = s.get_by_text("Hello");
  REQUIRE(title);
  Element* card = title->parent;
  EXPECT_EQ(nth(card, 1)->text, "body 0");
  EXPECT(s.get_by_role(Role::Button, "Save 0"));
  for (i32 i = 1; i <= 4; i++) {  // the card renders alone, placing nodes the app's render made
    g_slot_own.set(i);
    s.act();
  }
  EXPECT(nth(card, 0) == title);
  EXPECT_EQ(title->text, "Hello");
  EXPECT_EQ(nth(card, 1)->text, "body 4");
  EXPECT(s.get_by_role(Role::Button, "Save 0"));
  g_slot_app.set(1);
  s.act();
  EXPECT(s.get_by_role(Role::Button, "Save 1"));
  EXPECT_EQ(title->text, "Hello");

  Screen m({.fail_on_unknown_classes = false});  // a memoized node placed by the card
  route_errors(m);
  m.mount(SlotMemoApp);
  for (i32 i = 1; i <= 3; i++) {
    g_slot_memo_noise.set(i);
    m.act();
    g_slot_own.set(i);
    m.act();
  }
  EXPECT(m.get_by_text("memo 0"));
  g_slot_memo_dep.set(1);
  m.act();
  EXPECT(m.get_by_text("memo 1"));
  EXPECT(!m.query_by_text("memo 0"));

  Screen c({.fail_on_unknown_classes = false});  // a node in a context value, placed by a consumer
  route_errors(c);
  c.mount(SlotNodeApp);
  for (i32 i = 1; i <= 3; i++) {
    g_slot_ctx_reader.set(i);
    c.act();
  }
  EXPECT(c.get_by_text("ctx 0"));
  g_slot_ctx_app.set(1);
  c.act();
  EXPECT(c.get_by_text("ctx 1"));
}

static u32 g_trigger_clicks = 0, g_child_clicks = 0, g_child_handlers = 0, g_trigger_app_renders = 0;

// asChild: merges its behavior into the element it is given instead of wrapping it.
Node* AsChildTrigger() {
  auto open = use_state(0);
  const Node* child = children()[0];
  g_child_handlers = ((const ElementNode*)child)->handler_count;  // the original stays as made
  return clone(child)
      ->on_click([open] {
        g_trigger_clicks++;
        open.set(open.get() + 1);
      })
      ->attr("data-state", open.get() % 2 ? Str("open") : Str("closed"));
}

Node* AsChildApp() {
  g_trigger_app_renders++;
  return div("", component(AsChildTrigger, el(Tag::Button, Str("btn"), "Trigger")->attr("data-slot", "button")->on_click([] {
    g_child_clicks++;
  })));
}

TEST(ui_tree_as_child_clones_the_child_it_changes) {
  Screen s({.fail_on_unknown_classes = false});
  route_errors(s);
  g_trigger_clicks = g_child_clicks = g_trigger_app_renders = 0;
  s.mount(AsChildApp);
  Element* b = s.get_by_role(Role::Button, "Trigger");
  REQUIRE(b);
  EXPECT_EQ(b->handlers().len, 2);
  EXPECT_EQ(find_attr(b, "data-slot")->value, "button");
  EXPECT_EQ(find_attr(b, "data-state")->value, "closed");
  for (u32 i = 1; i <= 3; i++) {  // each click renders the trigger alone, cloning the same child again
    s.click(b);
    EXPECT_EQ(g_trigger_clicks, i);  // one call per click: handlers do not pile up
    EXPECT_EQ(g_child_clicks, i);
    EXPECT_EQ(b->handlers().len, 2);
    EXPECT_EQ(g_child_handlers, 1);
    EXPECT(s.get_by_role(Role::Button, "Trigger") == b);
  }
  EXPECT_EQ(find_attr(b, "data-state")->value, "open");
  EXPECT_EQ(g_trigger_app_renders, 1);
}

struct MemoLabelProps {
  Str label;
  bool operator==(const MemoLabelProps& o) const { return label == o.label; }  // reads both texts
};

static StateHandle<i32> g_ml_own, g_ml_dep, g_ml_noise;
static u32 g_ml_renders = 0;

Node* MemoLabelChild(const MemoLabelProps& p) {
  g_ml_renders++;
  g_ml_own = use_state(0);
  return txt(Str("label"), fmt("%.*s#%d", (int)p.label.len(), p.label.ptr, g_ml_own.get()));
}

Node* MemoLabelParent() {
  g_ml_dep = use_state(1);
  g_ml_noise = use_state(0);
  i32 dep = g_ml_dep.get();
  const Str& label = use_memo([&] { return fmt("memo-%d", dep); }, dep);
  filler(g_ml_noise.get());
  return div("", component(MemoLabelChild, MemoLabelProps{label}));
}

static StateHandle<i32> g_me_a, g_me_b;
static String g_me_log;

Node* MemoViewEffect() {
  g_me_a = use_state(1);
  g_me_b = use_state(0);
  i32 a = g_me_a.get();
  const Str& label = use_memo([&] { return fmt("memo-%d", a); }, a);
  Str l = label;  // a view into the render that computed the memo, captured by this render's effect
  use_effect([l] { return [l] { g_me_log.appendf("cleanup %.*s;", (int)l.len(), l.ptr); }; }, g_me_b.get());
  return txt("", filler(a * 3 + g_me_b.get()));
}

TEST(ui_tree_renders_reusing_a_memo_keep_its_render) {
  Screen s({.fail_on_unknown_classes = false});
  route_errors(s);
  g_ml_renders = 0;
  s.mount(MemoLabelParent);
  g_ml_noise.set(1);  // the parent renders and reuses the memo: the child is skipped
  s.act();
  EXPECT_EQ(g_ml_renders, 1);
  g_ml_own.set(1);  // the child renders with the props it kept
  s.act();
  EXPECT_EQ(g_ml_renders, 2);
  EXPECT(s.get_by_text("memo-1#1"));
  g_ml_dep.set(2);  // the memo recomputes; the comparison reads the props the child kept
  s.act();
  EXPECT_EQ(g_ml_renders, 3);
  EXPECT(s.get_by_text("memo-2#1"));

  g_me_log.clear();
  {
    Screen e;
    route_errors(e);
    e.mount(MemoViewEffect);
    g_me_b.set(1);  // the effect runs again, capturing the reused memo view
    e.act();
    g_me_a.set(2);  // the memo recomputes
    e.act();
    g_me_b.set(2);  // the cleanup reads the view it captured
    e.act();
    EXPECT_EQ(g_me_log.str(), "cleanup memo-1;cleanup memo-1;");
  }
  EXPECT_EQ(g_me_log.str(), "cleanup memo-1;cleanup memo-1;cleanup memo-2;");
}

static StateHandle<bool> g_autoplay;
static StateHandle<i32> g_slide;
static String g_tick_log;

Node* Carousel() {
  g_autoplay = use_state(true);
  auto slide = use_state(0);
  g_slide = slide;
  Str tag = fmt("slide-%d", slide.get());  // render memory, captured by the interval's callback
  if (g_autoplay.get()) {
    use_interval(
        [slide, tag] {
          g_tick_log.appendf("%.*s;", (int)tag.len(), tag.ptr);
          slide.set(slide.get() + 1);
        },
        100);
  }
  return txt("", fmt("%d%.0s", slide.get(), filler(slide.get()).ptr));
}

TEST(ui_tree_timers_stop_when_a_render_skips_their_hook) {
  Screen s;
  route_errors(s);
  g_tick_log.clear();
  s.mount(Carousel);
  s.advance(250);
  EXPECT_EQ(g_slide.get(), 2);
  g_autoplay.set(false);  // the render does not call use_interval: it stops
  s.act();
  s.advance(1000);
  EXPECT_EQ(g_slide.get(), 2);
  EXPECT_EQ(g_tick_log.str(), "slide-0;slide-1;");
  g_autoplay.set(true);  // called again: starts over
  s.act();
  s.advance(99);
  EXPECT_EQ(g_slide.get(), 2);
  s.advance(1);
  EXPECT_EQ(g_slide.get(), 3);
  EXPECT_EQ(g_tick_log.str(), "slide-0;slide-1;slide-2;");
}

static StateHandle<bool> g_struct_icon;
static StateHandle<i32> g_struct_order;

Node* StructApp() {
  g_struct_icon = use_state(false);
  g_struct_order = use_state(0);
  static const u32 kOrders[2][3] = {{1, 2, 3}, {3, 1, 2}};
  const u32* order = kOrders[g_struct_order.get() & 1];
  return div("", el(Tag::Button, "px-4 has-[>svg]:px-3", g_struct_icon.get() ? icon("size-4", 7) : nullptr, "Save"),
                el(Tag::Ul, "", repeat(3, [&](u32 i) {
                        return el(Tag::Li, "odd:bg-muted last:border-0", fmt("row %u", order[i]))->key(order[i]);
                      })));
}

TEST(ui_tree_structure_changes_restyle_the_parent) {
  Screen s;
  route_errors(s);
  s.mount(StructApp);
  Element* button = s.get_by_role(Role::Button, "Save");
  Element* list = s.get_by_role(Role::List);
  REQUIRE(button && list);
  EXPECT_EQ(dirty_bits(s.doc.root), 0);  // a settled frame consumed every bit
  // The tree's marks, before style, layout and paint consume them (render only).
  g_struct_icon.set(true);  // a child inserted: has-[>svg]:, first:, empty: depend on the children
  s.ui.render();
  EXPECT(button->dirty & DirtyStyle);
  EXPECT(!(list->dirty & DirtyStyle));
  s.act();
  g_struct_icon.set(false);  // removed
  s.ui.render();
  EXPECT(button->dirty & DirtyStyle);
  s.act();
  g_struct_order.set(1);  // moved: odd:, last: depend on positions
  s.ui.render();
  EXPECT(list->dirty & DirtyStyle);
  EXPECT(!(button->dirty & DirtyStyle));
  s.act();
  EXPECT_EQ(dirty_bits(s.doc.root), 0);
}

struct OwnRowProps {
  u32 id;
};

static StateHandle<i32> g_own_rows[200];
static StateHandle<i32> g_own_rows_root;

Node* OwnRow(const OwnRowProps& p) {
  auto hits = use_state(0);
  g_own_rows[p.id] = hits;
  return txt("", fmt("%u:%d", p.id, hits.get()));
}

Node* OwnRows() {
  g_own_rows_root = use_state(0);
  return div("", repeat(200, [&](u32 i) { return component(OwnRow, OwnRowProps{i})->key(i); }));
}

TEST(ui_tree_memoized_rows_do_not_keep_old_parent_renders) {
  Document doc;
  Ui ui;
  ui.mount(&doc, OwnRows);
  ui.render();
  MemoryStats before = ui.memory();
  EXPECT_EQ(before.regions, 201);  // each component's latest render
  for (u32 r = 0; r < 200; r++) {
    g_own_rows_root.set(g_own_rows_root.get() + 1);
    ui.render();  // every row is skipped
    g_own_rows[r].set(1);
    ui.render();  // one row renders on its own
  }
  MemoryStats after = ui.memory();
  EXPECT_EQ(after.regions, before.regions);
  EXPECT(after.region_bytes <= before.region_bytes + before.region_bytes / 8);
  ui.unmount();
}

static StateHandle<bool> use_flag(bool init, Site site = Site()) {
  HookScope scope(site);
  return use_state(init);
}

static StateHandle<bool> g_hs_cond, g_hs_loop[3];
static bool g_hs_b = true;

Node* CustomHookUser() {
  g_hs_cond = use_state(true);
  if (g_hs_cond.get()) use_flag(true);
  g_hs_b = use_flag(false).get();
  for (u32 i = 0; i < 3; i++) g_hs_loop[i] = use_flag(i == 1);
  return nullptr;
}

TEST(ui_tree_custom_hooks_get_their_own_hooks) {
  Screen s;
  route_errors(s);
  s.mount(CustomHookUser);
  EXPECT(!g_hs_b);
  g_hs_cond.set(false);  // the conditional custom hook call goes away: later calls keep their state
  s.act();
  EXPECT(!g_hs_b);
  EXPECT(!g_hs_loop[0].get() && g_hs_loop[1].get() && !g_hs_loop[2].get());
  g_hs_loop[0].set(true);
  g_hs_cond.set(true);
  s.act();
  EXPECT(!g_hs_b);
  EXPECT(g_hs_loop[0].get() && g_hs_loop[1].get() && !g_hs_loop[2].get());
}

Node* DigitsField() {
  auto value = use_state(String());
  return el(Tag::Input, "")->aria("label", "Code")->value(value.get().str())->on_text([value](Event& e) {
    for (usize i = 0; i < e.text.len(); i++)
      if (e.text.ptr[i] < '0' || e.text.ptr[i] > '9') return;  // rejected: the state keeps its value
    value.update([&](String& v) { v.append(e.text); });
  });
}

TEST(ui_testing_controlled_input_reverts_rejected_edits) {
  Screen s;
  route_errors(s);
  s.mount(DigitsField);
  Element* input = s.get_by_role(Role::Textbox, "Code");
  REQUIRE(input);
  s.type(input, "12a");
  EXPECT_EQ(input->text, "12");
  s.type(input, "x3");
  EXPECT_EQ(input->text, "123");
}

static u32 g_dismiss_leaves = 0;

Node* DismissCard() {
  auto shown = use_state(true);
  return div(Str("card"), txt(Str("title"), "Card"),
                shown.get() ? el(Tag::Button, "", "Dismiss")
                                  ->on_click([shown] { shown.set(false); })
                                  ->on_pointer_leave([] { g_dismiss_leaves++; })
                            : nullptr);
}

static StateHandle<bool> g_removable_shown;
static String g_destroy_log;
static Screen* g_destroy_screen = nullptr;

Node* Removable() {
  g_removable_shown = use_state(true);
  return div(Str("top"), g_removable_shown.get() ? div(Str("outer"), div(Str("inner"), txt("", "leaf")),
                                                        portal(txt("", "floating")))
                                               : nullptr);
}

TEST(ui_testing_removed_hover_and_focus_move_to_surviving_ancestors) {
  Screen s({.fail_on_unknown_classes = false});
  route_errors(s);
  g_dismiss_leaves = 0;
  s.mount(DismissCard);
  Element* card = s.get_by_text("Card")->parent;
  s.click(s.get_by_role(Role::Button, "Dismiss"));  // hovers, focuses and clicks it: it removes itself
  EXPECT(!s.query_by_role(Role::Button, "Dismiss"));
  EXPECT(s.doc.hover == card);
  EXPECT(card->state & StateHover);
  EXPECT_EQ(g_dismiss_leaves, 1);
  EXPECT(s.doc.focus == nullptr);
  EXPECT(!(card->state & StateFocusWithin));
  EXPECT(!(s.doc.root->state & StateFocusWithin));
  s.unhover();
  EXPECT(!(card->state & StateHover));
  EXPECT(!(s.doc.root->state & StateHover));

  // The hook hears about each removed element while it is attached, children before parents
  // (a portal's content before its container).
  Screen t({.fail_on_unknown_classes = false});
  route_errors(t);
  t.mount(Removable);
  g_destroy_log.clear();
  g_destroy_screen = &t;
  t.doc.on_destroy = [](Element* el) {
    Str name = el->tag == Tag::Text ? el->text : el->classes.len() ? el->classes.str() : Str("box");
    g_destroy_log.appendf("%.*s%s;", (int)name.len(), name.ptr, el->parent ? "" : " (detached)");
    g_destroy_screen->element_removed(el);
  };
  g_removable_shown.set(false);
  t.act();
  EXPECT_EQ(g_destroy_log.str(), "leaf;inner;floating;box;outer;");

  // Without a hook the tree only forgets its pointers to removed elements.
  Document doc;
  Ui ui;
  ui.mount(&doc, Removable);
  ui.render();
  Element* leaf = doc.root->first->first->first->first;
  REQUIRE(leaf && leaf->tag == Tag::Text);
  doc.hover = doc.active = doc.focus = leaf;
  doc.focus_visible = true;
  g_removable_shown.set(false);
  ui.render();
  EXPECT(!doc.hover && !doc.active && !doc.focus && !doc.focus_visible);
  ui.unmount();
}
// ------------------------------------------------------------------------------------------
// Benchmarks

struct BenchRowProps {
  u32 id;
  u32 value;
};

static StateHandle<u32> g_bench_leaf;
static u32 g_bench_leaf_id = 0;
static u32 g_bench_row_renders = 0;

Node* BenchRow(const BenchRowProps& p) {
  g_bench_row_renders++;
  auto hits = use_state(0u);
  if (p.id == g_bench_leaf_id) g_bench_leaf = hits;
  return div("flex items-center gap-2 px-4 h-9 border-b",
                txt("text-sm font-medium", fmt("Row %u", p.id)),
                txt("text-xs text-muted-foreground", fmt("%u / %u", p.value, hits.get())), icon("size-4", 1),
                el(Tag::Button, "ml-auto h-8 px-3 rounded-md", "Edit")->on_click([hits] { hits.set(hits.get() + 1); }));
}

static StateHandle<u32> g_bench_root;
static Array<u32> g_bench_order;
static u32 g_bench_value_scale = 7;

Node* BenchApp() {
  g_bench_root = use_state(0u);
  return div("flex flex-col", map(g_bench_order, [&](const u32& id) {
                  return component(BenchRow, BenchRowProps{.id = id, .value = id * g_bench_value_scale})->key(id);
                }));
}

TEST(ui_tree_bench_mount_update_and_memory) {
  constexpr u32 kRows = 1667;  // 6 elements per row: 10k elements
  g_bench_order.clear();
  for (u32 i = 0; i < kRows; i++) g_bench_order.push(i);
  g_bench_leaf_id = kRows / 2;
  g_bench_value_scale = 7;
  Document doc;
  Ui ui;
  u64 a0 = heap_alloc_count();
  u64 t0 = time_ns();
  ui.mount(&doc, BenchApp);
  ui.render();
  f64 mount_ms = ms_since(t0);
  u64 mount_allocs = heap_alloc_count() - a0;
  MemoryStats m = ui.memory();
  EXPECT_EQ(m.elements, kRows * 6 + 2);
  EXPECT_EQ(m.components, kRows + 1);
  EXPECT_EQ(m.element_bytes + m.component_bytes + m.region_bytes + m.other_bytes, m.pool_bytes);  // all accounted
  bench("mount %u elements, %u components (cold pools): %.2f ms (%.0f ns/element), %llu heap allocations", m.elements,
        m.components, mount_ms, mount_ms * 1e6 / m.elements, (unsigned long long)mount_allocs);
  bench("memory: %.0f B per element (sizeof %u, text/attrs/handlers included), %.0f B per component (sizeof %u, props "
        "and hooks included) + %.0f B of render region; %.2f MB in use, %.2f MB reserved, %u interned class strings",
        (f64)m.element_bytes / m.elements, m.element_size, (f64)m.component_bytes / m.components, m.component_size,
        (f64)m.region_bytes / m.components, m.pool_bytes / 1048576.0, m.pool_reserved / 1048576.0, m.interned);

  // One leaf re-renders: only it, only its elements are touched.
  for (u32 i = 0; i < 8; i++) {  // warm up the pools
    g_bench_leaf.set(g_bench_leaf.get() + 1);
    ui.render();
  }
  constexpr u32 kIterations = 400;
  u64 a1 = heap_alloc_count();
  f64 leaf_us = best_of(8, kIterations / 8, [&] {
    g_bench_leaf.set(g_bench_leaf.get() + 1);
    ui.render();
  }) * 1000;
  u64 leaf_allocs = heap_alloc_count() - a1;
  EXPECT_EQ(ui.stats().rendered, 1);
  EXPECT_EQ(ui.stats().touched, 6);
  EXPECT_EQ(ui.stats().changed, 1);
  EXPECT_EQ(leaf_allocs, 0);
  bench("re-render one leaf in a %u element tree: %.2f us, %u component rendered, %u elements touched, %llu heap "
        "allocations in %u renders",
        m.elements, leaf_us, ui.stats().rendered, ui.stats().touched, (unsigned long long)leaf_allocs, kIterations);

  // The root re-renders: every row is a memo hit.
  for (u32 i = 0; i < 4; i++) {
    g_bench_root.set(g_bench_root.get() + 1);
    ui.render();
  }
  u64 a2 = heap_alloc_count();
  constexpr u32 kRootIterations = 40;
  f64 root_ms = best_of(8, kRootIterations / 8, [&] {
    g_bench_root.set(g_bench_root.get() + 1);
    ui.render();
  });
  u64 root_allocs = heap_alloc_count() - a2;
  EXPECT_EQ(ui.stats().rendered, 1);
  EXPECT_EQ(ui.stats().skipped, kRows);
  EXPECT_EQ(root_allocs, 0);
  bench("re-render the root over %u memoized rows: %.3f ms, %llu heap allocations in %u renders", kRows, root_ms,
        (unsigned long long)root_allocs, kRootIterations);

  // Every row gets new props: everything renders and every value text changes.
  for (u32 i = 0; i < 2; i++) {
    g_bench_value_scale++;
    g_bench_root.set(g_bench_root.get() + 1);
    ui.render();
  }
  u64 a3 = heap_alloc_count();
  constexpr u32 kAllIterations = 16;
  f64 all_ms = best_of(8, kAllIterations / 8, [&] {
    g_bench_value_scale++;
    g_bench_root.set(g_bench_root.get() + 1);
    ui.render();
  });
  u64 all_allocs = heap_alloc_count() - a3;
  EXPECT_EQ(ui.stats().rendered, kRows);  // the root and every row but row 0 (its value stays 0)
  EXPECT_EQ(ui.stats().touched, (kRows - 1) * 6 + 1);
  EXPECT_EQ(all_allocs, 0);
  bench("update all %u rows (every value text changes): %.2f ms (%.0f ns/element), %llu heap allocations in %u renders",
        kRows, all_ms, all_ms * 1e6 / m.elements, (unsigned long long)all_allocs, kAllIterations);
  MemoryStats steady = ui.memory();
  EXPECT_EQ(steady.element_bytes + steady.component_bytes + steady.region_bytes + steady.other_bytes, steady.pool_bytes);
  bench("memory after updates: %.0f B per element, %.0f B per component + %.0f B of render region; %.2f MB in use, "
        "%.2f MB reserved",
        (f64)steady.element_bytes / steady.elements, (f64)steady.component_bytes / steady.components,
        (f64)steady.region_bytes / steady.components, steady.pool_bytes / 1048576.0, steady.pool_reserved / 1048576.0);

  t0 = time_ns();
  ui.unmount();
  f64 unmount_ms = ms_since(t0);
  bench("unmount %u elements: %.2f ms", m.elements, unmount_ms);

  // Mount again: the pools are warm, so this is the tree's own cost (best of a few).
  u64 a4 = heap_alloc_count();
  f64 warm_ms = 1e9;
  for (u32 i = 0; i < 4; i++) {
    t0 = time_ns();
    ui.mount(&doc, BenchApp);
    ui.render();
    warm_ms = min(warm_ms, ms_since(t0));
    if (i < 3) ui.unmount();
  }
  u64 warm_allocs = heap_alloc_count() - a4;
  EXPECT_EQ(ui.memory().elements, kRows * 6 + 2);
  bench("mount %u elements again (warm pools): %.2f ms (%.0f ns/element), %llu heap allocations", m.elements, warm_ms,
        warm_ms * 1e6 / m.elements, (unsigned long long)warm_allocs);
}
struct ShuffleRowProps {
  u32 id;
};

Node* ShuffleRow(const ShuffleRowProps& p) {
  return el(Tag::Li, "flex h-8 items-center", txt("text-sm", fmt("Item %u", p.id)));
}

static Array<u32> g_shuffle;
static StateHandle<u32> g_shuffle_root;

Node* ShuffleList() {
  g_shuffle_root = use_state(0u);
  return el(Tag::Ul, "", map(g_shuffle, [&](const u32& id) { return component(ShuffleRow, ShuffleRowProps{id})->key(id); }));
}

TEST(ui_tree_bench_keyed_shuffle_1k) {
  constexpr u32 n = 1000;
  g_shuffle.clear();
  for (u32 i = 0; i < n; i++) g_shuffle.push(i);
  Document doc;
  Ui ui;
  ui.mount(&doc, ShuffleList);
  ui.render();
  Rng rng;
  f64 best = 1e9, total = 0;
  u32 moved = 0, expected = 0;
  constexpr u32 kRounds = 10;
  u64 a0 = 0;
  for (u32 r = 0; r < kRounds; r++) {
    for (u32 i = n - 1; i > 0; i--) swap(g_shuffle[i], g_shuffle[rng.below(i + 1)]);
    // Old positions of the new order (rows remember their previous index through the DOM).
    Array<u32> old_pos;
    {
      Array<u32> pos_of;
      pos_of.resize(n);
      u32 k = 0;
      for (Element* e = doc.root->first->first; e; e = e->next, k++) {
        u32 id = 0;
        sscanf(e->first->text.ptr, "Item %u", &id);
        pos_of[id] = k;
      }
      for (u32 i = 0; i < n; i++) old_pos.push(pos_of[g_shuffle[i]]);
    }
    if (r == kRounds - 1) a0 = heap_alloc_count();
    g_shuffle_root.set(g_shuffle_root.get() + 1);
    u64 t0 = time_ns();
    ui.render();
    f64 ms = ms_since(t0);
    if (r == kRounds - 1) a0 = heap_alloc_count() - a0;
    total += ms;
    best = min(best, ms);
    moved = ui.stats().moved;
    expected = minimal_moves(old_pos.data, n);
    EXPECT_EQ(moved, expected);
    EXPECT_EQ(ui.stats().rendered, 1);
    EXPECT_EQ(ui.stats().skipped, n);
  }
  u64 allocs = a0;  // during the last render
  EXPECT_EQ(allocs, 0);
  u32 k = 0, wrong = 0;
  for (Element* e = doc.root->first->first; e; e = e->next, k++) {
    char want[32];
    snprintf(want, sizeof want, "Item %u", g_shuffle[k]);
    wrong += e->first->text != cstr(want);
  }
  EXPECT_EQ(wrong, 0);
  bench("keyed shuffle of %u rows: best %.3f ms, mean %.3f ms, %u moves (minimum %u), %llu heap allocations", n, best,
        total / kRounds, moved, expected, (unsigned long long)allocs);
}

struct KeyMapAppProps {
  u32 which;
};

static StateHandle<u32> g_km_root[2];
static u32 g_km_icon[2], g_km_big[2];
static bool g_km_reversed[2];

Node* KeyMapApp(const KeyMapAppProps& p) {
  u32 w = p.which, big = g_km_big[w], icon = g_km_icon[w];
  bool reversed = g_km_reversed[w];
  g_km_root[w] = use_state(0u);
  return div("", div("", repeat(big, [&](u32 i) { return el(Tag::Div)->key(reversed ? big - 1 - i : i); })),
                div("", repeat(1000, [&](u32 i) {
                  return div("flex items-center gap-2", icon ? iw::ui::icon("size-4", 3) : nullptr, txt("", "row"))->key(i);
                })));
}

// Short child lists that change shape (a conditional icon) take the general reconcile path: its
// cost must not depend on the largest keyed list the Ui ever reconciled. (Clearing the grown key
// maps per reconcile used to write their entire capacity for each short list.)
TEST(ui_tree_bench_reconcile_after_a_huge_keyed_list) {
  Document doc[2];
  Ui ui[2];
  for (u32 w = 0; w < 2; w++) {
    g_km_big[w] = g_km_icon[w] = 0;
    g_km_reversed[w] = false;
    ui[w].mount(&doc[w], KeyMapApp, KeyMapAppProps{w});
    ui[w].render();
  }
  g_km_big[1] = 20000;  // the second Ui reorders a 20k keyed list once, then drops it
  g_km_root[1].set(1);
  ui[1].render();
  g_km_reversed[1] = true;
  g_km_root[1].set(2);
  ui[1].render();
  EXPECT_EQ(ui[1].stats().moved, 19999);
  g_km_big[1] = 0;
  g_km_root[1].set(3);
  ui[1].render();
  f64 best[2] = {1e30, 1e30};
  for (u32 round = 0; round < 6; round++) {  // interleaved: machine load hits both alike
    u64 cleared[2];
    for (u32 w = 0; w < 2; w++) {
      u64 before = iw_test_clear_slots;
      best[w] = min(best[w], best_of(1, 4, [&] {
                      g_km_icon[w] ^= 1;
                      g_km_root[w].set(g_km_root[w].get() + 1);
                      ui[w].render();
                    }));
      EXPECT_EQ(ui[w].stats().rendered, 1);
      cleared[w] = iw_test_clear_slots - before;
    }
    EXPECT_EQ(cleared[1], cleared[0]);
  }
  bench("toggle an icon in 1000 rows: %.3f ms, %.3f ms after a 20k keyed reorder (%.2fx)", best[0], best[1],
        best[1] / best[0]);
  for (u32 w = 0; w < 2; w++) ui[w].unmount();
}

namespace render_trace_fixture {
struct Controls { StateHandle<i32> child, parent; };
static const Context<i32> theme{0};
static Node* Child(Controls* const& controls) {
  use_ref(false);
  controls->child = use_state(0);
  return div("size-8 bg-white", fmt("%d", controls->child.get()));
}
static Node* Wrapper() { return div("", children()); }
static Node* Reader() { return txt("", fmt("%d", use_context(theme))); }
struct ChipProps { u64 color; Str label; };
static Node* Chip(const ChipProps& p) { return txt("", p.label); }
static Node* Page(Controls* const& controls) {
  controls->parent = use_state(0);
  Node** chips = alloc<Node*>(10);
  for (u32 i = 0; i < 10; ++i) chips[i] = component<Chip>({42, fmt("item %u", i)})->key(i);
  return div("", component<Child>(controls), component<Wrapper>(div("")),
                provide(theme, controls->parent.get(), component<Reader>()), Slice<Node*>{chips, 10});
}
#if IW_DEBUG
static Node* Tile() { return div("size-8 bg-white"); }
#endif
}

TEST(ui_render_trace_named_components_keep_memo_behavior) {
  using namespace render_trace_fixture;
  Controls controls;
  Screen screen;
  screen.mount<Page>(&controls);
  controls.child.set(1);
  screen.act();
  EXPECT_EQ(screen.ui.stats().rendered, 1u);
#if IW_DEBUG
  EXPECT(screen.ui.render_log().empty());
  screen.ui.set_render_logging(true);
  controls.child.set(2);
  screen.act();
  REQUIRE(screen.expect_rendered({"Child"}));
  auto entry = screen.ui.render_log()[0];
  EXPECT(entry.reason == RenderReason::State && entry.hook == 1);
  controls.parent.set(1);
  screen.act();
  auto entries = screen.ui.render_log();
  REQUIRE_EQ(entries.len, 13u);
  EXPECT(entries[0].reason == RenderReason::State);
  EXPECT(ends_with(entries[1].component, "::Wrapper") && entries[1].reason == RenderReason::Parent);
  EXPECT(ends_with(entries[2].component, "::Reader") && entries[2].reason == RenderReason::Context);
  for (usize i = 3; i < entries.len; ++i) {
    EXPECT(ends_with(entries[i].component, "::Chip") && entries[i].reason == RenderReason::Props);
    EXPECT_EQ(entries[i].prop, 1);
    EXPECT(entries[i].first_diff_byte >= (i32)offsetof(ChipProps, label));
    EXPECT(entries[i].first_diff_byte < (i32)(offsetof(ChipProps, label) + sizeof(void*)));
  }
  EXPECT(find(screen.ui.format_render_log().str(), "Chip x10: props changed (prop 1)") >= 0);
  EXPECT(!screen.expect_rendered({"Child"}));
  EXPECT(find(screen.last_error.str(), "expected Child, got iw::test_ui_tree::render_trace_fixture::Page") >= 0);
  screen.ui.render();
  EXPECT(screen.ui.render_log().empty());
  screen.ui.set_render_logging(false);
  u64 allocs = heap_alloc_count();
  screen.ui.set_render_logging(false);
  screen.ui.render();
  EXPECT(screen.ui.format_render_log().str().empty());
  EXPECT_EQ(heap_alloc_count(), allocs);
#endif
}

#if IW_DEBUG
namespace frame_trace_fixture {
static Node* Measure() {
  auto width = use_state(0);
  auto box = use_ref<Element*>(nullptr);
  use_layout_effect([width, box] { width.set((i32)box.get()->rect.w()); }, children()[0]);
  return div("w-fit", children())->ref(box);
}
static Node* Page() {
  auto wide = use_state(false);
  return div("", el(Tag::Button, "", "Resize")->on_click([wide] { wide.set(true); }),
                component<Measure>(div(wide.get() ? Str("w-16 h-4") : Str("w-8 h-4"))));
}
}

TEST(ui_render_trace_includes_layout_effect_passes) {
  Screen s;
  s.ui.set_render_logging(true);
  s.mount<frame_trace_fixture::Page>();
  s.click(s.get_by_role(Role::Button, "Resize"));
  REQUIRE_EQ(s.rt.stats.render.rendered, 3u);
  REQUIRE(s.expect_rendered({"Page", "Measure", "Measure"}));
  auto entries = s.ui.render_log();
  EXPECT(entries[0].pass == 1 && entries[1].pass == 1 && entries[2].pass == 2);
  EXPECT(entries[0].reason == RenderReason::State && entries[0].hook == 0);
  EXPECT(entries[1].reason == RenderReason::Parent);
  EXPECT(entries[2].reason == RenderReason::State && entries[2].hook == 0);
  EXPECT_EQ(entries[1].instance, entries[2].instance);
  EXPECT(find(s.ui.format_render_log().str(), "pass 2") >= 0);
  s.rt.frame(s.canvas);
  EXPECT(s.ui.render_log().empty());
}

TEST(ui_render_trace_highlight_expires_without_a_component_render) {
  using namespace render_trace_fixture;
  Screen screen({.viewport = {64, 64}, .pixels = true});
  screen.ui.set_render_logging(true, {.highlight_updates = true});
  screen.mount(Tile);
  auto entry = screen.ui.render_log()[0];
  EXPECT(entry.component == "<dynamic>" && entry.site.line == __LINE__ - 2);
  EXPECT_EQ(screen.pixel(1, 16), rgb(0x10b981));
  EXPECT_EQ(screen.pixel(16, 16), rgb(0xffffff));
  screen.advance(200);
  EXPECT_EQ(screen.pixel(1, 16), rgb(0xffffff));
  EXPECT_EQ(screen.rt.stats.render.rendered, 0u);
  u64 frame = screen.rt.stats.frame;
  screen.advance(200);
  EXPECT_EQ(screen.rt.stats.frame, frame);
}
#endif

// ---- once: static subtrees (#203)

namespace once_fixture {

static u32 g_once_builds = 0;
static u32 g_once_a_builds = 0;
static u32 g_once_b_builds = 0;
static u32 g_once_nested_builds = 0;
static u32 g_once_clicks = 0;
static StateHandle<i32> g_once_count;
static StateHandle<i32> g_once_mode;
static StateHandle<bool> g_once_swap;

static Node* build_static_200() {
  g_once_builds++;
  return div("flex flex-col gap-1",
                repeat(50, [&](u32 i) {
                  return div("flex items-center gap-2",
                                div("w-2 h-2"),
                                txt("text-sm", fmt("Item %u", i)),
                                txt("text-xs", "static"))
                      ->key(i);
                }));
}

static Node* OncePage() {
  g_once_count = use_state(0);
  return div("flex flex-col",
                txt("text-sm", fmt("Count %d", g_once_count.get())),
                once([]() { return build_static_200(); }));
}

static Node* OnceLifecycle() {
  g_once_mode = use_state(0);
  g_once_swap = use_state(false);
  i32 mode = g_once_mode.get();
  bool swapped = g_once_swap.get();
  Node* branch = nullptr;
  if (mode == 0) {
    branch = once([]() {
      g_once_a_builds++;
      return div("flex",
                    el(Tag::Button, "", "Tap")->on_click([] {
                      g_once_clicks++;
                      g_once_mode.set(g_once_mode.get());  // reading/writing state in a handler is fine
                    }),
                    once([]() {
                      g_once_nested_builds++;
                      return txt("text-sm", "nested-once");
                    }));
    });
  } else if (mode == 1) {
    branch = once([]() {
      g_once_b_builds++;
      return txt("text-sm", "branch-b");
    });
  }
  Node* first = once([]() {
    g_once_a_builds++;
    return txt("text-sm", "key-a");
  })->key(1);
  Node* second = once([]() {
    g_once_b_builds++;
    return txt("text-sm", "key-b");
  })->key(2);
  Node* hole = once(nullptr);
  Node* cloned = clone(once([]() { return txt("text-sm", "cloned-once"); }));
  return div("flex flex-col", branch, swapped ? second : first, swapped ? first : second, hole, cloned);
}

static StateHandle<i32> g_children_tick;
static usize g_children_in_once_len = 999;

static Node* ChildrenInOnceChild() {
  return div("flex",
                once([]() {
                  Slice<const Node* const> kids = children();
                  g_children_in_once_len = kids.len;
                  return div("flex", kids);
                }));
}

static Node* ChildrenInOnceParent() {
  g_children_tick = use_state(0);
  return component(ChildrenInOnceChild, txt("text-sm", fmt("parent-child-%d", g_children_tick.get())));
}

static Node* ChildWrapper() { return div("flex", children()); }

static Node* ChildComponentInsideOnce() {
  return once([]() { return component(ChildWrapper, txt("text-sm", "inner-child")); });
}

static u32 g_once_verify_calls = 0;
static bool g_once_verify_cleanup_ran = false;
static u32 g_once_verify_slot_dtors = 0;
static u32 g_once_verify_slot_dtors_before_cleanup = 0;
static u32 g_once_verify_capture_dtors = 0;
static bool g_once_verify_arm_teardown = true;
static Document* g_once_verify_doc = nullptr;
static Ui* g_once_verify_dead_ui = nullptr;
static Ui* g_once_verify_peer_ui = nullptr;
static StateHandle<i32> g_once_verify_state;
static StateHandle<i32> g_once_verify_rerender_state;

struct VerifySlotTracker {
  bool live = true;
  VerifySlotTracker() = default;
  VerifySlotTracker(VerifySlotTracker&& o) noexcept : live(o.live) { o.live = false; }
  VerifySlotTracker& operator=(VerifySlotTracker&& o) noexcept {
    live = o.live;
    o.live = false;
    return *this;
  }
  ~VerifySlotTracker() {
    if (live) g_once_verify_slot_dtors++;
  }
};

struct KeyedCaptureTracker {
  ~KeyedCaptureTracker() { g_once_verify_capture_dtors++; }
};

static Node* OnceVerifyFreshRoot() {
  return div("flex", once([]() { return txt("text-sm", "fresh-once"); }));
}

static Node* OnceVerifyDestroyRoot() {
  // Runs only during verify replay so hook_get appends to s.verify_slots.
  if (g_once_verify_calls >= 1) (void)use_memo([] { return VerifySlotTracker{}; });
  return div(
      "flex",
      once([]() -> Node* {
        g_once_verify_calls++;
        if (g_once_verify_calls == 2 && g_once_verify_dead_ui) {
          Ui* dead = g_once_verify_dead_ui;
          g_once_verify_dead_ui = nullptr;
          heap_delete(dead);
          return nullptr;
        }
        return txt("text-sm", "live");
      }),
      txt("text-sm", "trailing"));
}

static Node* OnceVerifyStateSibling() {
  g_once_verify_state = use_state(0);
  return txt("text-sm", fmt("%d", g_once_verify_state.get()));
}

static Node* OnceVerifyCleanupSibling() {
  use_effect([] {
    return [] {
      g_once_verify_cleanup_ran = true;
      g_once_verify_slot_dtors_before_cleanup = g_once_verify_slot_dtors;
      g_once_verify_state.set(1);
    };
  });
  return txt("text-sm", "cleanup-sib");
}

static Node* OnceVerifyTeardownRoot() {
  if (g_once_verify_calls >= 1) (void)use_memo([] { return VerifySlotTracker{}; });
  return div(
      "flex",
      once([]() -> Node* {
        g_once_verify_calls++;
        if (g_once_verify_calls == 2) {
          current_ui().unmount();
          return txt("text-sm", "transient");
        }
        return txt("text-sm", "stable");
      }),
      txt("text-sm", "after"), component(OnceVerifyCleanupSibling), component(OnceVerifyStateSibling));
}

static Node* OnceVerifyNestedRemountRoot() {
  Ui& ui = current_ui();
  g_once_verify_rerender_state = use_state(0);
  bool fresh = false;
  if (detail::HookSlot* slot = detail::keyed_capture_slot(ui, Site{__FILE__, __LINE__, 1}, 1, fresh)) {
    if (!slot->value) (void)detail::hook_construct<KeyedCaptureTracker>(ui, slot);
  }
  return div(
      "flex",
      once([]() -> Node* {
        return div(
            "flex",
            once([]() -> Node* {
              g_once_verify_calls++;
              if (g_once_verify_arm_teardown && g_once_verify_calls == 2) {
                Ui& u = current_ui();
                u.unmount();
                u.mount(g_once_verify_doc, OnceVerifyFreshRoot);
                u.render();
                (void)u.verify();
                return txt("text-sm", "transient");
              }
              return txt("text-sm", "nested-stable");
            }),
            txt("text-sm", "outer-sib"));
      }),
      txt("text-sm", fmt("%d", g_once_verify_rerender_state.get())));
}

static Node* OnceVerifyPeerCleanupRoot() {
  use_effect([] {
    return [] {
      if (g_once_verify_peer_ui) {
        Ui* peer = g_once_verify_peer_ui;
        g_once_verify_peer_ui = nullptr;
        peer->unmount();
      }
    };
  });
  return txt("text-sm", "peer");
}

static Node* OnceVerifyCrossUiRoot() {
  return div(
      "flex",
      once([]() -> Node* {
        g_once_verify_calls++;
        if (g_once_verify_calls == 2 && g_once_verify_dead_ui) {
          g_once_verify_dead_ui->unmount();
          return txt("text-sm", "transient");
        }
        return txt("text-sm", "cross-stable");
      }));
}

#if IW_DEBUG
static StateHandle<i32> g_bad_state;
static Node* BadHookOnce() {
  return once([]() {
    auto x = use_state(1);
    return txt("text-sm", fmt("%d", x.get()));
  });
}
static Node* BadStateReadOnce() {
  g_bad_state = use_state(42);
  return once([]() { return txt("text-sm", fmt("%d", g_bad_state.get())); });
}

static StateHandle<i32> g_hint_tick;
static StateHandle<i32> g_hint_inner;

static Node* make_rows(u32 count, const char* tag) {
  return div("flex flex-col",
                repeat(count, [&](u32 i) { return txt("text-sm", fmt("%s-%u", tag, i)); }));
}

// 99 elements inside the static subtree (1 div + 98 texts = 99).
static Node* HintUnderThreshold() {
  g_hint_tick = use_state(0);
  return div("flex flex-col", txt("text-sm", fmt("tick %d", g_hint_tick.get())), make_rows(98, "u"));
}

// 100 elements inside the static subtree (1 div + 99 texts = 100).
static Node* HintAtThreshold() {
  g_hint_tick = use_state(0);
  return div("flex flex-col", txt("text-sm", fmt("tick %d", g_hint_tick.get())), make_rows(99, "s"));
}

// 120 elements where one element changes when g_hint_inner changes.
static Node* HintResetting() {
  g_hint_tick = use_state(0);
  g_hint_inner = use_state(0);
  return div("flex flex-col", txt("text-sm", fmt("tick %d", g_hint_tick.get())),
                div("flex flex-col",
                       repeat(119, [&](u32 i) {
                         return i == 0 ? txt("text-sm", fmt("inner %d", g_hint_inner.get()))
                                       : txt("text-sm", fmt("r-%u", i));
                       })));
}

// 120 elements wrapped in once: must never log the hint.
static Node* HintWrappedInOnce() {
  g_hint_tick = use_state(0);
  return div("flex flex-col", txt("text-sm", fmt("tick %d", g_hint_tick.get())),
                once([]() { return make_rows(119, "w"); }));
}
#endif

}  // namespace once_fixture

TEST(ui_tree_once_skips_rebuild_and_reconcile) {
  using namespace once_fixture;
  g_once_builds = 0;
  Document doc;
  Ui ui;
  ui.mount<OncePage>(&doc);
  ui.render();
  EXPECT_EQ(g_once_builds, 1u);
  MemoryStats m = ui.memory();
  EXPECT_EQ(m.elements, 204u);  // root + outer div + counter text + card div + 50*4
  EXPECT_EQ(m.element_bytes + m.component_bytes + m.region_bytes + m.other_bytes, m.pool_bytes);
  u64 mount_node_bytes = ui.stats().node_bytes;
  EXPECT(mount_node_bytes > 4096u);

  for (i32 i = 1; i <= 4; i++) {
    g_once_count.set(i);
    ui.render();
    EXPECT_EQ(g_once_builds, 1u);
    EXPECT_EQ(ui.stats().skipped, 1u);
    EXPECT_EQ(ui.stats().touched, 2u);  // only outer div + counter text, never the 201 static elements
    EXPECT_EQ(ui.stats().changed, 1u);  // only the counter text changed
    EXPECT(ui.stats().node_bytes < mount_node_bytes / 4);
  }
  String report;
  EXPECT(ui.verify(&report));
  EXPECT(report.str().empty());

  MemoryStats steady = ui.memory();
  EXPECT_EQ(steady.element_bytes + steady.component_bytes + steady.region_bytes + steady.other_bytes, steady.pool_bytes);
  ui.unmount();
  EXPECT_EQ(ui.memory().elements, 0u);
  EXPECT_EQ(ui.memory().pool_bytes, 0u);
}

TEST(ui_tree_once_lifecycle_switch_keyed_nested_and_handlers) {
  using namespace once_fixture;
  g_once_a_builds = g_once_b_builds = g_once_nested_builds = g_once_clicks = 0;
  Screen s;
  s.mount<OnceLifecycle>();
  EXPECT_EQ(g_once_a_builds, 2u);  // branch A + keyed first
  EXPECT_EQ(g_once_b_builds, 1u);  // keyed second
  EXPECT_EQ(g_once_nested_builds, 1u);
  EXPECT(s.get_by_text("nested-once"));
  EXPECT(s.get_by_text("cloned-once"));
  Element* key_a = s.get_by_text("key-a");
  Element* key_b = s.get_by_text("key-b");
  REQUIRE(key_a && key_b);

  // Handler inside once() executes after render (reading/writing state does not panic).
  s.click(s.get_by_role(Role::Button, "Tap"));
  EXPECT_EQ(g_once_clicks, 1u);

  // Keyed reorder preserves both once fibers and DOM elements without rebuilding.
  g_once_swap.set(true);
  s.act();
  EXPECT_EQ(g_once_a_builds, 2u);
  EXPECT_EQ(g_once_b_builds, 1u);
  EXPECT_EQ(g_once_nested_builds, 1u);
  EXPECT(s.get_by_text("key-a") == key_a);
  EXPECT(s.get_by_text("key-b") == key_b);

  // Switch from branch A (lambda 1) to branch B (lambda 2): unmounts A, mounts B.
  g_once_mode.set(1);
  s.act();
  EXPECT(!s.query_by_text("nested-once"));
  EXPECT(s.get_by_text("branch-b"));
  EXPECT_EQ(g_once_b_builds, 2u);

  // Unmount branch (hole), then remount branch A: rebuilds A + nested once.
  g_once_mode.set(2);
  s.act();
  EXPECT(!s.query_by_text("branch-b"));
  g_once_mode.set(0);
  s.act();
  EXPECT(s.get_by_text("nested-once"));
  EXPECT_EQ(g_once_a_builds, 3u);
  EXPECT_EQ(g_once_nested_builds, 2u);

  s.ui.unmount();
  EXPECT_EQ(s.ui.memory().pool_bytes, 0u);
}

#if IW_DEBUG
ISOLATED_TEST(ui_tree_once_debug_panics_on_hook) {
  using namespace once_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "once:") && strstr(msg, "hook call") && strstr(msg, "BadHookOnce") &&
              strstr(msg, "test_ui_tree.cpp:");
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  Ui ui;
  ui.mount<BadHookOnce>(&doc);
  ui.render();
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_once_debug_panics_on_state_read) {
  using namespace once_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "once:") && strstr(msg, "state read") && strstr(msg, "BadStateReadOnce") &&
              strstr(msg, "test_ui_tree.cpp:");
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  Ui ui;
  ui.mount<BadStateReadOnce>(&doc);
  ui.render();
  EXPECT(false);
}

ISOLATED_TEST(ui_once_debug_panics_on_children) {
  using namespace once_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "once:") && strstr(msg, "children() call") &&
              strstr(msg, "ChildrenInOnceChild") && strstr(msg, "test_ui_tree.cpp:");
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  Ui ui;
  ui.mount<ChildrenInOnceParent>(&doc);
  ui.render();
  EXPECT(false);
}
#else
TEST(ui_once_release_children_returns_empty) {
  using namespace once_fixture;
  g_children_in_once_len = 999;
  Screen s;
  s.mount<ChildrenInOnceParent>();
  EXPECT_EQ(g_children_in_once_len, 0u);
  EXPECT(!s.query_by_text("parent-child-0"));
  g_children_tick.set(1);
  s.act();
  EXPECT(!s.query_by_text("parent-child-0"));
  EXPECT(!s.query_by_text("parent-child-1"));
  s.ui.unmount();
}
#endif

TEST(ui_once_child_component_reads_own_children) {
  using namespace once_fixture;
  Screen s;
  s.mount<ChildComponentInsideOnce>();
  EXPECT(s.get_by_text("inner-child") != nullptr);
  s.ui.unmount();
}

TEST(ui_tree_once_verify_teardown_and_reverify) {
  using namespace once_fixture;
  // Unmount inside once() during verify with populated s.verify_slots, sibling hosts, and an
  // effect cleanup that writes state during unmount.
  {
    g_once_verify_calls = 0;
    g_once_verify_cleanup_ran = false;
    g_once_verify_slot_dtors = 0;
    g_once_verify_slot_dtors_before_cleanup = 0;
    Document doc;
    Ui ui;
    ui.mount(&doc, OnceVerifyTeardownRoot);
    ui.render();
    ui.flush_effects();
    EXPECT_EQ(g_once_verify_calls, 1u);
    String report;
    (void)ui.verify(&report);
    EXPECT_EQ(g_once_verify_calls, 2u);
    EXPECT(g_once_verify_cleanup_ran);
    EXPECT_EQ(g_once_verify_slot_dtors, 1u);
    EXPECT_EQ(g_once_verify_slot_dtors_before_cleanup, 1u);
    EXPECT(!doc.root);

    // Re-mounting and re-verifying after teardown must succeed cleanly.
    ui.mount(&doc, OnceVerifyFreshRoot);
    ui.render();
    String report2;
    EXPECT(ui.verify(&report2));
    EXPECT_EQ(report2.len(), 0u);
    ui.unmount();
  }

  // Nested once() with CompKeyedCaptures unmounts, immediately remounts, and attempts re-entrant
  // ui.render() + ui.verify() inside verify; keyed capture must be destroyed with zero leaked hooks
  // and remounting the same root onto the recycled Component* must re-render cleanly.
  {
    g_once_verify_calls = 0;
    g_once_verify_capture_dtors = 0;
    g_once_verify_arm_teardown = true;
    Document doc;
    g_once_verify_doc = &doc;
    Ui ui;
    ui.mount(&doc, OnceVerifyNestedRemountRoot);
    ui.render();
    EXPECT_EQ(g_once_verify_calls, 1u);
    EXPECT_EQ(ui.memory().hooks, 2u);
    String report;
    EXPECT(ui.verify(&report));
    EXPECT_EQ(report.len(), 0u);
    EXPECT_EQ(g_once_verify_calls, 2u);
    EXPECT_EQ(g_once_verify_capture_dtors, 1u);
    EXPECT_EQ(ui.memory().hooks, 0u);
    EXPECT(ui.needs_render());
    EXPECT(doc.root != nullptr);

    ui.render();
    String report2;
    EXPECT(ui.verify(&report2));
    EXPECT_EQ(report2.len(), 0u);
    ui.unmount();

    // Recycle the freed Component* address and re-render twice to ensure no orphaned s.captures entry.
    g_once_verify_calls = 0;
    g_once_verify_arm_teardown = false;
    ui.mount(&doc, OnceVerifyNestedRemountRoot);
    ui.render();
    g_once_verify_rerender_state.set(1);
    ui.render();
    String report3;
    EXPECT(ui.verify(&report3));
    EXPECT_EQ(report3.len(), 0u);
    ui.unmount();
    EXPECT_EQ(g_once_verify_capture_dtors, 2u);
    EXPECT_EQ(ui.memory().hooks, 0u);
    g_once_verify_doc = nullptr;
  }

  // Destroying Ui directly inside once() during ui.verify() and during options.verify render
  // must keep UiState pinned through unwind, drain verify_slots, and free UiState cleanly.
  {
    g_once_verify_calls = 0;
    g_once_verify_slot_dtors = 0;
    Document doc;
    Ui* ui = heap_new<Ui>();
    g_once_verify_dead_ui = ui;
    ui->mount(&doc, OnceVerifyDestroyRoot);
    ui->render();
    EXPECT_EQ(g_once_verify_calls, 1u);
    String report;
    (void)ui->verify(&report);
    EXPECT_EQ(g_once_verify_calls, 2u);
    EXPECT_EQ(g_once_verify_slot_dtors, 1u);
    EXPECT(g_once_verify_dead_ui == nullptr);
    EXPECT(!doc.root);
  }
  {
    g_once_verify_calls = 0;
    g_once_verify_slot_dtors = 0;
    Document doc;
    Ui* ui = heap_new<Ui>();
    g_once_verify_dead_ui = ui;
    ui->options.verify = true;
    ui->mount(&doc, OnceVerifyDestroyRoot);
    ui->render();
    EXPECT_EQ(g_once_verify_calls, 2u);
    EXPECT_EQ(g_once_verify_slot_dtors, 1u);
    EXPECT(g_once_verify_dead_ui == nullptr);
    EXPECT(!doc.root);
  }

  // Two-Ui cross-teardown: ui1's once unmounts ui2, whose effect cleanup unmounts ui1.
  // OnceOwner value metadata must never retain a dangling Component* across Ui instances.
  {
    g_once_verify_calls = 0;
    Document doc1;
    Document doc2;
    Ui ui1;
    Ui ui2;
    g_once_verify_dead_ui = &ui2;
    g_once_verify_peer_ui = &ui1;
    ui2.mount(&doc2, OnceVerifyPeerCleanupRoot);
    ui2.render();
    ui2.flush_effects();
    ui1.mount(&doc1, OnceVerifyCrossUiRoot);
    ui1.render();
    EXPECT_EQ(g_once_verify_calls, 1u);
    String report;
    (void)ui1.verify(&report);
    EXPECT_EQ(g_once_verify_calls, 2u);
    EXPECT(!doc1.root);
    EXPECT(!doc2.root);
    EXPECT(g_once_verify_peer_ui == nullptr);
    g_once_verify_dead_ui = nullptr;

    ui1.mount(&doc1, OnceVerifyFreshRoot);
    ui1.render();
    String report2;
    EXPECT(ui1.verify(&report2));
    EXPECT_EQ(report2.len(), 0u);
    ui1.unmount();
  }
}

#if IW_DEBUG

TEST(ui_tree_once_debug_static_subtree_hint) {
  using namespace once_fixture;
  static u32 hints;
  static String last_hint;
  auto prev = iw_test_log_observer;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "static subtree in ")) {
      hints++;
      last_hint.clear();
      last_hint.append(cstr(msg));
    }
  };

  // 99 elements: never triggers even after 5 unchanged diffs.
  {
    hints = 0;
    Document doc;
    Ui ui;
    ui.mount<HintUnderThreshold>(&doc);
    ui.render();
    for (i32 i = 1; i <= 5; i++) {
      g_hint_tick.set(i);
      ui.render();
    }
    EXPECT_EQ(hints, 0u);
  }

  // 100 elements: no hint on mount, 1st, or 2nd unchanged diff; exactly 1 hint on 3rd; no spam on 4th/5th.
  {
    hints = 0;
    last_hint.clear();
    Document doc;
    Ui ui;
    ui.mount<HintAtThreshold>(&doc);
    ui.render();
    EXPECT_EQ(hints, 0u);
    g_hint_tick.set(1);
    ui.render();
    EXPECT_EQ(hints, 0u);
    g_hint_tick.set(2);
    ui.render();
    EXPECT_EQ(hints, 0u);
    g_hint_tick.set(3);
    ui.render();
    EXPECT_EQ(hints, 1u);
    EXPECT(strstr(last_hint.c_str(), "static subtree in ") &&
           strstr(last_hint.c_str(), "HintAtThreshold: use once (100 elements unchanged across 3 renders)"));
    g_hint_tick.set(4);
    ui.render();
    g_hint_tick.set(5);
    ui.render();
    EXPECT_EQ(hints, 1u);
  }

  // Changing inside the 120-element subtree resets the unchanged streak.
  {
    hints = 0;
    Document doc;
    Ui ui;
    ui.mount<HintResetting>(&doc);
    ui.render();
    g_hint_tick.set(1);
    ui.render();
    g_hint_tick.set(2);
    ui.render();
    EXPECT_EQ(hints, 0u);
    g_hint_tick.set(3);
    g_hint_inner.set(1);  // breaks streak on 3rd diff
    ui.render();
    EXPECT_EQ(hints, 0u);
    g_hint_tick.set(4);
    ui.render();
    g_hint_tick.set(5);
    ui.render();
    EXPECT_EQ(hints, 0u);  // only 2 consecutive unchanged diffs since reset
    g_hint_tick.set(6);
    ui.render();
    EXPECT_EQ(hints, 1u);  // 3rd consecutive unchanged diff triggers
    EXPECT(strstr(last_hint.c_str(), "static subtree in ") &&
           strstr(last_hint.c_str(), "HintResetting: use once (120 elements unchanged across 3 renders)"));
  }

  // Wrapped in once(): never hints across 5 renders.
  {
    hints = 0;
    Document doc;
    Ui ui;
    ui.mount<HintWrappedInOnce>(&doc);
    ui.render();
    for (i32 i = 1; i <= 5; i++) {
      g_hint_tick.set(i);
      ui.render();
    }
    EXPECT_EQ(hints, 0u);
  }

  iw_test_log_observer = prev;
}
#endif

// ------------------------------------------------------------------------------------------
// Hidden-global ui free functions, BuildScope, and out-of-render checks (#413)

namespace hidden_ui_fixture {
using namespace iw;
using namespace iw::ui;

static_assert(is_same<decltype(&iw::ui::fmt), Str (*)(const char*, ...)>);

static const Context<i32> kFreeCtx{0};
static Ui* g_expected_ui = nullptr;
static Document* g_expected_doc = nullptr;
static i32 g_effect_runs = 0;
static i32 g_effect2_runs = 0;
static i32 g_effect_cleanups = 0;
static i32 g_layout_effect_runs = 0;
static i32 g_free_memo_computes = 0;
static i32 g_timeout_fires = 0;
static i32 g_interval_fires = 0;

static Element* find_by_test_id(Element* root, Str id) {
  if (!root) return nullptr;
  if (const Attr* a = find_attr(root, "data-testid"); a && a->value == id) return root;
  for (Element* c = root->first; c; c = c->next)
    if (Element* hit = find_by_test_id(c, id)) return hit;
  return nullptr;
}

static Str elem_text(const Element* e) {
  if (!e) return {};
  if (e->text.len()) return e->text;
  if (e->first && e->first->text.len()) return e->first->text;
  return {};
}
static StateHandle<i32> g_free_count;
static Reducer<i32, i32> g_free_reducer;
static StateHandle<i32> g_hook_a;
static StateHandle<i32> g_hook_b;
static Str g_seen_id;
static Element* g_seen_ref_el = nullptr;

struct FreeChildProps {
  i32 n = 0;
};

static StateHandle<i32> use_custom_counter(i32 initial, Site site = Site()) {
  HookScope scope(site);
  return use_state(initial);
}

static i32 add_reducer(const i32& s, const i32& delta) { return s + delta; }

static Node* FreeNoProps() {
  return div("flex", txt("text-sm", "noprops"), children());
}

static Node* FreeWithProps(const FreeChildProps& p) {
  auto kids = children();
  Node* cloned = kids.len ? clone(kids[0])->data("cloned", "1") : nullptr;
  return div("flex", txt("text-sm", fmt("prop=%d", p.n)), cloned);
}

static Node* FreeCtxReader() {
  i32 v = use_context(kFreeCtx);
  return txt("text-sm", fmt("ctx=%d", v))->test_id("free-ctx");
}

static Node* FreeAllBuildersAndHooks() {
  EXPECT(&current_ui() == g_expected_ui);
  EXPECT(document() == g_expected_doc);

  auto count = use_state(10);
  auto wide = use_state<i64>(20);
  auto lazy = use_state_with([] { return 30; });
  auto red = use_reducer(add_reducer, 100);
  g_free_count = count;
  g_free_reducer = red;

  auto ha = use_custom_counter(1);
  auto hb = use_custom_counter(2);
  g_hook_a = ha;
  g_hook_b = hb;

  // Unified use_ref overloads (paint ref and value ref).
  auto paint_ref = use_ref();
  auto el_ref = use_ref<Element*>(nullptr);
  auto int_ref = use_ref(77);
  *int_ref.ptr() += 1;

  Str id = use_id();
  g_seen_id = id;

  const i32& memo1 = use_memo([] { return 55; });
  const i32& memo2 = use_memo([&] {
    g_free_memo_computes++;
    return count.get() * 2;
  }, count.get());

  use_layout_effect([el_ref] {
    g_layout_effect_runs++;
    g_seen_ref_el = el_ref.get();
  });
  use_effect([] {
    g_effect_runs++;
    return [] { g_effect_cleanups++; };
  });
  use_effect([] { g_effect2_runs++; }, count.get());
  use_timeout([] { g_timeout_fires++; }, 10.0);
  use_interval([] { g_interval_fires++; }, 25.0);

  // Coexistence of iw::text::ColorRun with iw::ui::txt under using namespace iw; using namespace iw::ui;
  text::ColorRun run{0, 3, {255, 0, 0, 255}};
  String owned_src("copied");
  Str region_str = str(owned_src.str());
  i32* scratch_nums = alloc<i32>(2);
  scratch_nums[0] = 3;
  scratch_nums[1] = 4;

  Array<i32> arr;
  arr.push(1);
  arr.push(2);
  const i32 raw[] = {8, 9};
  Slice<const i32> sl{raw, 2};

  return div(
      "flex flex-col",
      el(Tag::Span, "text-sm", fmt("vals=%d,%lld,%d,%d,%d,%d,%d,%d", count.get(), (long long)wide.get(), lazy.get(),
                                   red.get(), memo1, memo2, ha.get(), hb.get()))
          ->test_id("free-summary")
          ->ref(el_ref),
      el(Tag::Hr)->test_id("free-hr"),
      txt("text-sm", region_str)->test_id("free-txt"),
      txt("text-sm", "red", {&run, 1})->test_id("free-txt-runs"),
      txt_region_runs("text-sm", "reg", 1, [&](Slice<text::ColorRun> out) { out[0] = run; })->test_id("free-reg-runs"),
      icon("size-4", 7u)->test_id("free-icon")->ref(paint_ref),
      fragment(txt("text-sm", fmt("alloc=%d", scratch_nums[0] + scratch_nums[1]))->test_id("free-frag")),
      component<FreeWithProps>({.n = 11}, txt("text-sm", "k1"))->key(1),
      component(FreeWithProps, FreeChildProps{.n = 12}, txt("text-sm", "k2"))->key(2),
      component(FreeWithProps, FreeChildProps{.n = 13})->key(3),
      component<FreeNoProps>(txt("text-sm", "np1"))->key(4),
      component(FreeNoProps)->key(5),
      component(FreeNoProps, txt("text-sm", "np2"))->key(6),
      provide(kFreeCtx, 42, component<FreeCtxReader>()),
      portal(txt("text-sm", "in-portal")->test_id("free-portal")),
      map(arr, [](i32 v) { return txt("text-sm", fmt("a%d", v))->key((u64)v); }),
      map(sl, [](i32 v, u32 i) { return txt("text-sm", fmt("s%u:%d", i, v))->key((u64)v); }),
      repeat(2, [](u32 i) { return txt("text-sm", fmt("r%u", i))->key((u64)i); }),
      once([]() { return txt("text-sm", "once-free")->test_id("free-once"); }));
}

static Node* ClickPanicRoot() {
  return el(Tag::Button, "h-8", "Boom")->test_id("panic-btn")->on_click([] { (void)div(""); });
}

static Node* EffectPanicRoot() {
  use_effect([] { (void)use_state(1); });
  return div("");
}

static Node* UnmountPanicRoot() {
  use_effect([] {
    return [] { (void)document(); };
  });
  return div("");
}

static Ui* g_nested_a = nullptr;
static Ui* g_nested_b = nullptr;
static Document* g_nested_doc_b = nullptr;
static bool g_nested_b_rendered = false;
static bool g_nested_b_cleanup_saw_null = false;
static StateHandle<bool> g_nested_b_show;

static Node* NestedBChild() {
  use_effect([] {
    return [] { g_nested_b_cleanup_saw_null = (detail::g_build == nullptr); };
  });
  return txt("text-sm", "nested-b-child");
}

static Node* NestedBRoot() {
  EXPECT(&current_ui() == g_nested_b);
  EXPECT(detail::g_build == g_nested_b);
  auto show = use_state(true);
  g_nested_b_show = show;
  g_nested_b_rendered = true;
  return div("", show.get() ? component<NestedBChild>() : nullptr);
}

static Node* NestedARoot() {
  EXPECT(&current_ui() == g_nested_a);
  EXPECT(detail::g_build == g_nested_a);
  // Render a second Ui while Ui A is actively rendering, including an unmount cleanup in Ui B.
  g_nested_b->mount<NestedBRoot>(g_nested_doc_b);
  g_nested_b->render();
  g_nested_b->flush_effects();
  g_nested_b_show.set(false);
  g_nested_b->render();
  // BuildScope must have restored Ui A as the active build target.
  EXPECT(detail::g_build == g_nested_a);
  EXPECT(&current_ui() == g_nested_a);
  return div("", txt("text-sm", fmt("after-nested=%d", g_nested_b_rendered ? 1 : 0)))->test_id("nested-a-out");
}

static Ui* g_verify_unmount_ui = nullptr;
static bool g_verify_unmount_trigger = false;
static bool g_verify_cleanup_saw_null = false;
static bool g_verify_cleanup_ran = false;
static bool g_verify_cleanup_panics = false;
static bool g_verify_after_unmount_restored = false;

static Node* VerifyUnmountRoot() {
  use_effect([] {
    return [] {
      g_verify_cleanup_ran = true;
      g_verify_cleanup_saw_null = (detail::g_build == nullptr);
      if (g_verify_cleanup_panics) (void)txt("", "bad");
    };
  });
  if (g_verify_unmount_trigger) {
    g_verify_unmount_trigger = false;
    g_verify_unmount_ui->unmount();
    g_verify_after_unmount_restored = (detail::g_build == g_verify_unmount_ui);
    return nullptr;
  }
  return div("", txt("text-sm", "alive"));
}

}  // namespace hidden_ui_fixture

TEST(ui_tree_free_functions_builders_and_hooks) {
  using namespace hidden_ui_fixture;
  g_effect_runs = g_effect2_runs = g_effect_cleanups = g_layout_effect_runs = 0;
  g_free_memo_computes = g_timeout_fires = g_interval_fires = 0;
  g_seen_ref_el = nullptr;

  u64 fake_now = 0;
  Document doc;
  Ui ui;
  ui.options.now = [&] { return fake_now; };
  g_expected_ui = &ui;
  g_expected_doc = &doc;

  ui.mount<FreeAllBuildersAndHooks>(&doc);
  ui.render();
  ui.flush_layout_effects();
  ui.flush_effects();

  EXPECT(detail::g_build == nullptr);
  EXPECT_EQ(g_effect_runs, 1);
  EXPECT_EQ(g_effect2_runs, 1);
  EXPECT_EQ(g_layout_effect_runs, 1);
  EXPECT_EQ(g_free_memo_computes, 1);
  EXPECT(g_seen_ref_el != nullptr);
  EXPECT(g_seen_id.len() > 0u);
  String first_id(g_seen_id);

  Element* summary = find_by_test_id(doc.root, "free-summary");
  REQUIRE(summary != nullptr);
  EXPECT(summary == g_seen_ref_el);
  EXPECT_EQ(elem_text(summary), "vals=10,20,30,100,55,20,1,2");
  EXPECT(find_by_test_id(doc.root, "free-hr") != nullptr);
  EXPECT_EQ(elem_text(find_by_test_id(doc.root, "free-txt")), "copied");
  Element* txt_runs_el = find_by_test_id(doc.root, "free-txt-runs");
  REQUIRE(txt_runs_el != nullptr);
  REQUIRE(txt_runs_el->text_runs() != nullptr);
  EXPECT_EQ(txt_runs_el->text_runs()->len, 1u);
  Element* reg_runs_el = find_by_test_id(doc.root, "free-reg-runs");
  REQUIRE(reg_runs_el != nullptr);
  REQUIRE(reg_runs_el->text_runs() != nullptr);
  EXPECT_EQ(reg_runs_el->text_runs()->len, 1u);
  EXPECT(find_by_test_id(doc.root, "free-icon") != nullptr);
  EXPECT_EQ(elem_text(find_by_test_id(doc.root, "free-frag")), "alloc=7");
  EXPECT_EQ(elem_text(find_by_test_id(doc.root, "free-ctx")), "ctx=42");
  EXPECT_EQ(elem_text(find_by_test_id(doc.root, "free-once")), "once-free");
  Element* portal_el = find_by_test_id(ui.overlay_root(), "free-portal");
  REQUIRE(portal_el != nullptr);
  EXPECT_EQ(elem_text(portal_el), "in-portal");
  // Check cloned child received data-cloned="1".
  bool found_cloned = false;
  auto walk = [&](auto& self, Element* e) -> void {
    if (!e) return;
    if (const Attr* a = find_attr(e, "data-cloned"); a && a->value == "1") found_cloned = true;
    for (Element* c = e->first; c; c = c->next) self(self, c);
  };
  walk(walk, doc.root);
  EXPECT(found_cloned);

  // Update state, reducer, and custom HookScope counters independently.
  g_free_count.set(15);
  g_free_reducer.dispatch(5);
  g_hook_a.set(7);
  ui.render();
  ui.flush_layout_effects();
  ui.flush_effects();

  EXPECT_EQ(elem_text(find_by_test_id(doc.root, "free-summary")), "vals=15,20,30,105,55,30,7,2");
  EXPECT_EQ(g_seen_id, first_id.str());
  EXPECT_EQ(g_free_memo_computes, 2);
  EXPECT_EQ(g_effect_runs, 1);
  EXPECT_EQ(g_effect2_runs, 2);

  // Timers registered via use_timeout and use_interval fire under run_timers().
  fake_now = 30'000'000ull;  // 30 ms
  ui.run_timers();
  EXPECT_EQ(g_timeout_fires, 1);
  EXPECT_EQ(g_interval_fires, 1);
  EXPECT(detail::g_build == nullptr);

  // Pure render passes verify().
  String report;
  EXPECT(ui.verify(&report));
  EXPECT_EQ(report.len(), 0u);
  EXPECT(detail::g_build == nullptr);

  ui.unmount();
  EXPECT_EQ(g_effect_cleanups, 1);
  EXPECT(detail::g_build == nullptr);
}

ISOLATED_TEST(ui_tree_free_panic_outside_render) {
  using namespace hidden_ui_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "div()") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  (void)div("");
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_free_panic_in_on_click) {
  using namespace hidden_ui_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "div()") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  Screen s;
  s.mount<ClickPanicRoot>();
  s.click(s.get_by_test_id("panic-btn"));
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_free_panic_in_use_effect) {
  using namespace hidden_ui_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "use_state()") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  Ui ui;
  ui.mount<EffectPanicRoot>(&doc);
  ui.render();
  ui.flush_effects();
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_free_panic_in_set_timeout) {
  using namespace hidden_ui_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "fmt()") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  u64 fake_now = 0;
  Ui ui;
  ui.options.now = [&] { return fake_now; };
  ui.set_timeout([] { (void)fmt("%d", 1); }, 0.0);
  fake_now = 1'000'000ull;
  ui.run_timers();
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_free_panic_in_unmount_cleanup) {
  using namespace hidden_ui_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "document()") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  Ui ui;
  ui.mount<UnmountPanicRoot>(&doc);
  ui.render();
  ui.flush_effects();
  ui.unmount();
  EXPECT(false);
}

TEST(ui_tree_build_scope_nested_multi_ui) {
  using namespace hidden_ui_fixture;
  // Case 1: Ui B renders inside Ui A's render function and unmounts a child; Ui A's g_build is restored.
  {
    Document doc_a, doc_b;
    Ui ui_a, ui_b;
    g_nested_a = &ui_a;
    g_nested_b = &ui_b;
    g_nested_doc_b = &doc_b;
    g_nested_b_rendered = false;
    g_nested_b_cleanup_saw_null = false;

    ui_a.mount<NestedARoot>(&doc_a);
    ui_a.render();

    EXPECT(detail::g_build == nullptr);
    EXPECT(g_nested_b_rendered);
    EXPECT(g_nested_b_cleanup_saw_null);
    EXPECT_EQ(elem_text(find_by_test_id(doc_a.root, "nested-a-out")), "after-nested=1");
    ui_b.unmount();
    ui_a.unmount();
    EXPECT(detail::g_build == nullptr);
  }

  // Case 2: Ui B renders inside Ui A's effect callback; g_build stays null before and after.
  {
    Document doc_a, doc_b;
    Ui ui_a, ui_b;
    static Ui* effect_b = nullptr;
    static Document* effect_doc_b = nullptr;
    static bool saw_null_before = false;
    static bool saw_null_after = false;
    effect_b = &ui_b;
    effect_doc_b = &doc_b;
    g_nested_b = &ui_b;
    g_nested_b_rendered = false;
    saw_null_before = saw_null_after = false;

    ui_a.mount(&doc_a, +[]() -> Node* {
      use_effect([] {
        saw_null_before = (detail::g_build == nullptr);
        effect_b->mount<NestedBRoot>(effect_doc_b);
        effect_b->render();
        saw_null_after = (detail::g_build == nullptr);
      });
      return div("");
    });
    ui_a.render();
    ui_a.flush_effects();

    EXPECT(saw_null_before);
    EXPECT(g_nested_b_rendered);
    EXPECT(saw_null_after);
    EXPECT(detail::g_build == nullptr);
    ui_b.unmount();
    ui_a.unmount();
  }
}

TEST(ui_tree_build_scope_reentrant_verify_unmount) {
  using namespace hidden_ui_fixture;
  Document doc;
  Ui ui;
  g_verify_unmount_ui = &ui;
  g_verify_unmount_trigger = false;
  g_verify_cleanup_saw_null = false;
  g_verify_cleanup_ran = false;
  g_verify_cleanup_panics = false;
  g_verify_after_unmount_restored = false;

  ui.mount<VerifyUnmountRoot>(&doc);
  ui.render();
  ui.flush_effects();
  EXPECT(detail::g_build == nullptr);

  g_verify_unmount_trigger = true;
  String report;
  (void)ui.verify(&report);
  EXPECT(g_verify_cleanup_ran);
  EXPECT(g_verify_cleanup_saw_null);
  EXPECT(g_verify_after_unmount_restored);
  EXPECT(!doc.root);
  EXPECT(detail::g_build == nullptr);
}

ISOLATED_TEST(ui_tree_free_panic_in_reentrant_verify_unmount_cleanup) {
  using namespace hidden_ui_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "txt()") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  Ui ui;
  g_verify_unmount_ui = &ui;
  g_verify_unmount_trigger = false;
  g_verify_cleanup_panics = true;

  ui.mount<VerifyUnmountRoot>(&doc);
  ui.render();
  ui.flush_effects();

  g_verify_unmount_trigger = true;
  String report;
  (void)ui.verify(&report);
  EXPECT(false);
}

// Compile-time guard: Group A render-time methods and legacy Ui& shims are removed from Ui.
template<typename U> concept UiHasDiv = requires(U& u) { u.div(""); };
template<typename U> concept UiHasEl = requires(U& u) { u.el(Tag::Div); };
template<typename U> concept UiHasText = requires(U& u) { u.text("", "a"); };
template<typename U> concept UiHasIcon = requires(U& u) { u.icon("", 1u); };
template<typename U> concept UiHasFragment = requires(U& u) { u.fragment(); };
template<typename U> concept UiHasComponent = requires(U& u, Node* (*fn)()) { u.c(fn); };
template<typename U> concept UiHasProvide = requires(U& u, const Context<i32>& c) { u.provide(c, 1); };
template<typename U> concept UiHasPortal = requires(U& u) { u.portal(); };
template<typename U> concept UiHasMap = requires(U& u, Slice<const i32> s) { u.map(s, [](i32) -> Node* { return nullptr; }); };
template<typename U> concept UiHasRepeat = requires(U& u) { u.repeat(1, [](u32) -> Node* { return nullptr; }); };
template<typename U> concept UiHasOnce = requires(U& u, Node* (*fn)()) { u.once(fn); };
template<typename U> concept UiHasFmt = requires(U& u) { u.fmt("%d", 1); };
template<typename U> concept UiHasStr = requires(U& u) { u.str("a"); };
template<typename U> concept UiHasAlloc = requires(U& u) { u.template alloc<i32>(1); };
template<typename U> concept UiHasChildren = requires(U& u) { u.children(); };
template<typename U> concept UiHasClone = requires(U& u, const Node* n) { u.clone(n); };
template<typename U> concept UiHasUseState = requires(U& u) { u.use_state(1); };
template<typename U> concept UiHasUseRef = requires(U& u) { u.use_ref(1); };
template<typename U> concept UiHasUseEffect = requires(U& u) { u.use_effect([] {}); };
template<typename U> concept UiHasUseMemo = requires(U& u) { u.use_memo([] { return 1; }); };
template<typename U> concept UiHasUseContext = requires(U& u, const Context<i32>& c) { u.use_context(c); };
template<typename U> concept UiHasUseId = requires(U& u) { u.use_id(); };
template<typename U> concept UiHasUseTimeout = requires(U& u) { u.use_timeout([] {}, 10.0); };
template<typename U> concept UiHasUseInterval = requires(U& u) { u.use_interval([] {}, 10.0); };
template<typename U> concept FreeUseRefTakesUi = requires(U& u) { use_ref(u); };
template<typename U> concept HookScopeTakesUi = requires(U& u, Site s) { HookScope(u, s); };

static_assert(!UiHasDiv<Ui>);
static_assert(!UiHasEl<Ui>);
static_assert(!UiHasText<Ui>);
static_assert(!UiHasIcon<Ui>);
static_assert(!UiHasFragment<Ui>);
static_assert(!UiHasComponent<Ui>);
static_assert(!UiHasProvide<Ui>);
static_assert(!UiHasPortal<Ui>);
static_assert(!UiHasMap<Ui>);
static_assert(!UiHasRepeat<Ui>);
static_assert(!UiHasOnce<Ui>);
static_assert(!UiHasFmt<Ui>);
static_assert(!UiHasStr<Ui>);
static_assert(!UiHasAlloc<Ui>);
static_assert(!UiHasChildren<Ui>);
static_assert(!UiHasClone<Ui>);
static_assert(!UiHasUseState<Ui>);
static_assert(!UiHasUseRef<Ui>);
static_assert(!UiHasUseEffect<Ui>);
static_assert(!UiHasUseMemo<Ui>);
static_assert(!UiHasUseContext<Ui>);
static_assert(!UiHasUseId<Ui>);
static_assert(!UiHasUseTimeout<Ui>);
static_assert(!UiHasUseInterval<Ui>);
static_assert(!FreeUseRefTakesUi<Ui>);
static_assert(!HookScopeTakesUi<Ui>);

// ------------------------------------------------------------------------------------------
// Review regression tests for #413 (hook dtors, sync events/options, ~Ui in verify, use_memo
// Site forwarding, multi-Ui once/serial isolation, Node modifiers out of render, OnceNode refusal)

namespace review_413_fixture {
using namespace iw;
using namespace iw::ui;

struct PanicDtor {
  bool armed = false;
  PanicDtor() = default;
  explicit PanicDtor(bool a) : armed(a) {}
  PanicDtor(const PanicDtor&) = delete;
  PanicDtor(PanicDtor&& o) noexcept : armed(o.armed) { o.armed = false; }
  PanicDtor& operator=(PanicDtor&& o) noexcept {
    armed = o.armed;
    o.armed = false;
    return *this;
  }
  ~PanicDtor() {
    if (armed) (void)current_ui();
  }
};

static StateHandle<i32> g_switch_mode;

static void hook_kind_switch(bool as_effect, Site site = Site()) {
  if (as_effect) {
    use_effect(EffectFn([] { return Fn<void()>([] { (void)div(""); }); }, site));
  } else {
    (void)use_state(1, site);
  }
}

static Node* KindChangeCleanupRoot() {
  g_switch_mode = use_state(0);
  hook_kind_switch(g_switch_mode.get() == 0);
  return div("");
}

static void hook_type_switch(bool as_dtor, Site site = Site()) {
  if (as_dtor) {
    (void)use_state(PanicDtor(true), site);
  } else {
    (void)use_state(123, site);
  }
}

static Node* TypeChangeDtorRoot() {
  g_switch_mode = use_state(0);
  hook_type_switch(g_switch_mode.get() == 0);
  return div("");
}

static Ui* g_destroy_verify_ui = nullptr;
static bool g_destroy_verify_arm = false;

static Node* DestroyInVerifyRoot() {
  if (g_destroy_verify_arm) {
    g_destroy_verify_arm = false;
    heap_delete(g_destroy_verify_ui);
    g_destroy_verify_ui = nullptr;
    (void)current_ui();
  }
  return div("");
}

template<typename F> static auto custom_memo(F&& f, Site site = Site()) -> const detail::Plain<decltype(f())>& {
  return use_memo(f, site);
}

static i32 g_custom_memo_a = 0;
static i32 g_custom_memo_b = 0;

static Node* ForwardedMemoRoot() {
  i32 a = custom_memo([] { return 11; });
  i32 b = custom_memo([] { return 22; });
  g_custom_memo_a = a;
  g_custom_memo_b = b;
  return div("", txt("", fmt("%d,%d", a, b)));
}

static Ui* g_once_ui2 = nullptr;
static Document* g_once_doc2 = nullptr;
static bool g_once_ui2_ran = false;
static bool g_once_restored_in_once = false;
static bool g_once_same_ui_reenter_panic = false;

static Node* OnceUi2Root() {
  auto st = use_state(7);
  i32 m = use_memo([&] { return st.get() * 3; }, st.get());
  g_once_ui2_ran = (m == 21);
  return div("", txt("", fmt("%d", m)));
}

static Node* OnceUi1Root() {
  return once([]() -> Node* {
    g_once_ui2->mount<OnceUi2Root>(g_once_doc2);
    g_once_ui2->render();
    g_once_ui2->flush_effects();
#if IW_DEBUG
    g_once_restored_in_once = detail::g_in_once;
#else
    g_once_restored_in_once = true;
#endif
    if (g_once_same_ui_reenter_panic) {
      detail::BuildScope reenter(&current_ui());
      (void)use_state(1);
    }
    return div("", txt("", "outer-once"));
  });
}

}  // namespace review_413_fixture

ISOLATED_TEST(ui_tree_free_panic_in_hook_kind_change_cleanup) {
  using namespace review_413_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "div()") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  Ui ui;
  ui.mount<KindChangeCleanupRoot>(&doc);
  ui.render();
  ui.flush_effects();
  g_switch_mode.set(1);
  ui.render();
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_free_panic_in_hook_type_change_dtor) {
  using namespace review_413_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "current_ui()") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  Ui ui;
  ui.mount<TypeChangeDtorRoot>(&doc);
  ui.render();
  g_switch_mode.set(1);
  ui.render();
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_free_panic_in_sync_focus_during_render) {
  using namespace review_413_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "div()") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  Screen s;
  static StateHandle<i32> step;
  static Element* btn_el = nullptr;
  s.mount(+[]() -> Node* {
    step = use_state(0);
    if (step.get() == 1) current_ui().focus(btn_el);
    return el(Tag::Button, "px-2 py-1")->test_id("focus-btn")->on_focus([] { (void)div(""); });
  });
  btn_el = s.get_by_test_id("focus-btn");
  REQUIRE(btn_el != nullptr);
  step.set(1);
  s.act();
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_free_panic_in_sync_event_dispatch_during_render) {
  using namespace review_413_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "use_state()") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  Ui ui;
  static StateHandle<i32> step;
  static Element* btn_el = nullptr;
  ui.mount(&doc, +[]() -> Node* {
    step = use_state(0);
    if (step.get() == 1) {
      Event ev;
      ev.type = EventType::Click;
      ev.target = btn_el;
      dispatch(document(), ev);
    }
    return el(Tag::Button, "")->test_id("ev-btn")->on_click([] { (void)use_state(1); });
  });
  ui.render();
  btn_el = hidden_ui_fixture::find_by_test_id(doc.root, "ev-btn");
  REQUIRE(btn_el != nullptr);
  step.set(1);
  ui.render();
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_free_panic_after_destroy_during_verify) {
  using namespace review_413_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "current_ui()") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  g_destroy_verify_ui = heap_new<Ui>();
  g_destroy_verify_arm = false;
  g_destroy_verify_ui->mount<DestroyInVerifyRoot>(&doc);
  g_destroy_verify_ui->render();
  g_destroy_verify_arm = true;
  String report;
  (void)g_destroy_verify_ui->verify(&report);
  EXPECT(false);
}

TEST(ui_tree_use_memo_forwarded_site) {
  using namespace review_413_fixture;
  g_custom_memo_a = g_custom_memo_b = 0;
  Document doc;
  Ui ui;
  ui.mount<ForwardedMemoRoot>(&doc);
  ui.render();
  EXPECT_EQ(g_custom_memo_a, 11);
  EXPECT_EQ(g_custom_memo_b, 22);
  ui.unmount();
}

TEST(ui_tree_once_nested_multi_ui) {
  using namespace review_413_fixture;
  Document doc1, doc2;
  Ui ui1, ui2;
  g_once_ui2 = &ui2;
  g_once_doc2 = &doc2;
  g_once_ui2_ran = false;
  g_once_restored_in_once = false;
  g_once_same_ui_reenter_panic = false;
  ui1.mount<OnceUi1Root>(&doc1);
  ui1.render();
  EXPECT(g_once_ui2_ran);
  EXPECT(g_once_restored_in_once);
  EXPECT(detail::g_build == nullptr);
  ui2.unmount();
  ui1.unmount();
}

#if IW_DEBUG
ISOLATED_TEST(ui_tree_once_same_ui_build_scope_still_panics) {
  using namespace review_413_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "once") != nullptr;
    _Exit(ok ? 0 : 73);
  });
  Document doc1, doc2;
  Ui ui1, ui2;
  g_once_ui2 = &ui2;
  g_once_doc2 = &doc2;
  g_once_same_ui_reenter_panic = true;
  ui1.mount<OnceUi1Root>(&doc1);
  ui1.render();
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_nested_multi_ui_serial_collision_panics) {
  using namespace review_413_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "another render created") != nullptr;
    _Exit(ok ? 0 : 73);
  });
  Document doc1, doc2;
  Ui ui1, ui2;
  static Node* outer_node = nullptr;
  static Ui* inner_ui = nullptr;
  static Document* inner_doc = nullptr;
  inner_ui = &ui2;
  inner_doc = &doc2;
  ui1.mount(&doc1, +[]() -> Node* {
    outer_node = div("");
    inner_ui->mount(inner_doc, +[]() -> Node* {
      outer_node->key(1);
      return div("");
    });
    inner_ui->render();
    return outer_node;
  });
  ui1.render();
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_node_modifier_outside_render_panics) {
  using namespace review_413_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "Node modifier") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  Ui ui;
  static Node* live_node = nullptr;
  ui.options.focus = [](Element*) { live_node->key(1); };
  ui.mount(&doc, +[]() -> Node* {
    live_node = div("");
    current_ui().focus(nullptr);
    return live_node;
  });
  ui.render();
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_node_flag_attr_false_outside_render_panics) {
  using namespace review_413_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "Node modifier") && strstr(msg, "outside a component render");
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  Ui ui;
  static Node* live_node = nullptr;
  ui.options.focus = [](Element*) { live_node->disabled(false); };
  ui.mount(&doc, +[]() -> Node* {
    live_node = el(Tag::Button, "");
    current_ui().focus(nullptr);
    return live_node;
  });
  ui.render();
  EXPECT(false);
}

ISOLATED_TEST(ui_tree_once_node_refuse_modifier_no_oob) {
  using namespace review_413_fixture;
  set_panic_hook([](const char* msg) {
    bool ok = strstr(msg, "on a once node, not an element") != nullptr;
    _Exit(ok ? 0 : 73);
  });
  Document doc;
  Ui ui;
  ui.mount(&doc, +[]() -> Node* {
    return once([]() -> Node* { return div(""); })->attr("data-x", "1");
  });
  ui.render();
  EXPECT(false);
}
#endif

}  // namespace iw::test_ui_tree
