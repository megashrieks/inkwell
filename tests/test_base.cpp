// base: containers, strings, UTF-8, callables, arenas.
#include "test.h"
#include "base/parked_pool.h"
#include "base/size_pool_internal.h"
#include "platform/platform.h"
#include "../bench/heap_probe.h"
#include <stdio.h>

#if IW_OS_WINDOWS
// The Win32 calls of wake_event_timed_waits_end_at_their_deadline, declared as windows.h declares
// them: windows.h itself would bring its macros (near, far) into this file and the tests after it.
struct _SECURITY_ATTRIBUTES;
extern "C" {
__declspec(dllimport) unsigned long __stdcall GetCurrentProcessId();
__declspec(dllimport) void* __stdcall GetCurrentThread();
__declspec(dllimport) int __stdcall GetThreadPriority(void* thread);
__declspec(dllimport) int __stdcall SetThreadPriority(void* thread, int priority);
__declspec(dllimport) void* __stdcall CreateWaitableTimerExW(_SECURITY_ATTRIBUTES* attributes, const wchar_t* name,
                                                             unsigned long flags, unsigned long access);
__declspec(dllimport) int __stdcall CloseHandle(void* handle);
}
#else
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif

namespace iw {
struct HashMapTestAccess {
  template<typename K, typename V> static bool occupied(const HashMap<K, V>& m, u32 i) { return m.at(i).tag != 0; }
  template<typename K, typename V> static u32 home_of_key(const HashMap<K, V>& m, u32 i) {
    return m.home(m.hash32(*m.at(i).key));
  }
  template<typename K, typename V> static u32 find_index(const HashMap<K, V>& m, const K& k) {
    return m.find_index(k);
  }
  template<typename K, typename V> static u32 find_index_with_hash(const HashMap<K, V>& m, const K& k, u32 h) {
    return m.find_index(k, h);
  }
  template<typename K, typename V> static u32 capacity_for(u32 n) { return HashMap<K, V>::capacity_for(n); }
  template<typename K, typename V> static bool needs_grow(u32 count, u32 capacity) {
    return HashMap<K, V>::needs_grow(count, capacity);
  }
  template<typename K, typename V> static u32 next_capacity(u32 capacity) { return HashMap<K, V>::next_capacity(capacity); }
};
}  // namespace iw

namespace iw::test_base {

TEST(bench_heap_probe_counts_live_requests_not_traffic_or_setup) {
  void* setup = heap_alloc(1000);
  auto sample = bench::HeapProbe::sample([&] {
    void* a = heap_alloc(50);
    void* b = heap_alloc_zero(20);
    heap_free(setup);
    a = heap_realloc(a, 100);
    heap_free(b);
    a = heap_realloc(a, 10);
    heap_free(a);
  });
  EXPECT_EQ(sample.allocs, 4u);
  EXPECT_EQ(sample.peak, 120u);
}

TEST(thread_join_reclaims_scratch_commits) {
  u64 before = arena_committed_bytes();
  Thread* worker = thread_start([] { arena_alloc(scratch(), 128 << 10); }, "scratch test");
  thread_join(worker);
  EXPECT_EQ(arena_committed_bytes(), before);
}

TEST(thread_try_start_leaves_optional_work_to_the_caller_on_refusal) {
  bool ran = false;
  auto work = [&ran] { ran = true; };
  iw_test_refuse_thread = true;
  Thread* refused = thread_try_start(work, "refused");
  iw_test_refuse_thread = false;
  if (refused) thread_join(refused);
  EXPECT(!refused && !ran);
  Thread* worker = thread_try_start(work, "available");
  REQUIRE(worker);
  thread_join(worker);
  EXPECT(ran);
}

// A wait with no time left (a deadline already reached) returns at once: false with nothing set, a
// set event once (it resets as it lets the wait through).
TEST(timed_waits_with_no_time_left_return_at_once) {
  u64 t0 = time_ns();
  Mutex m;
  CondVar c;
  {
    MutexLock l(m);
    EXPECT(!cond_wait_for(&c, &m, 0));
  }
  WakeEvent e;
  EXPECT(!wake_event_wait(&e, 0));
  wake_event_set(&e);
  EXPECT(wake_event_wait(&e, 0));
  EXPECT(!wake_event_wait(&e, 0));
  EXPECT(!wake_event_wait(&e, 1'000'000));
  EXPECT(time_ns() - t0 < 5'000'000'000ull);  // nothing waited for long (a hang fails here, not in the watchdog)
}

#if IW_OS_WINDOWS
// A timed wait ends at its deadline, not on the scheduler's tick: a millisecond timeout ends on
// the next 15.6 ms tick by default, which made the 2 ms a resized frame waits for its present last
// up to 17 ms. Neither does the timer of a wait that ended early (set) cut a later wait short.
// The waits run time-critical: a timer that runs out readies its waiter without the priority
// boost a set event gives, so while a build keeps every core busy, a waiter of normal priority can
// wait for a compiler's time slice to end (31 ms or more on a desktop) and miss the 8 ms below. At
// time-critical priority it preempts a compiler as its timer runs out.
TEST(wake_event_timed_waits_end_at_their_deadline) {
  // Before Windows 10 1803 no timer is high resolution: wake_event_wait then falls back to one
  // that ends on the tick, and only the lower bound holds.
  void* probe =
      CreateWaitableTimerExW(nullptr, nullptr, 0x2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, 0x1F0003 /* TIMER_ALL_ACCESS */);
  if (probe) CloseHandle(probe);
  WakeEvent e;
  wake_event_set(&e);
  EXPECT(wake_event_wait(&e, 1'000'000));  // at once; its timer runs out later, with nobody waiting
  for (u64 until = time_ns() + 3'000'000; time_ns() < until;) {
  }
  struct TimeCritical {  // for the waits only: the tests after this one run on this thread
    void* thread = GetCurrentThread();
    int old = GetThreadPriority(thread);
    bool raised =
        old != 0x7FFFFFFF /* THREAD_PRIORITY_ERROR_RETURN */ && SetThreadPriority(thread, 15 /* THREAD_PRIORITY_TIME_CRITICAL */);
    ~TimeCritical() {
      if (raised) SetThreadPriority(thread, old);
    }
  };
  u32 near = 0;
  {
    TimeCritical priority;
    for (u32 i = 0; i < 5; i++) {
      u64 t0 = time_ns();
      bool set = wake_event_wait(&e, 2'000'000);
      u64 ns = time_ns() - t0;
      EXPECTF(!set, "wait %u: woken", i);
      EXPECTF(ns >= 2'000'000, "wait %u: returned after %llu us", i, (unsigned long long)(ns / 1000));
      if (ns < 8'000'000) near++;
    }
  }
  if (!probe)
    return test::skip("no high-resolution timer before Windows 10 1803: the waits end on the 15.6 ms tick, so only "
                      "their 2 ms lower bound was checked");
  EXPECTF(near >= 3, "%u of 5 waits of 2 ms ended within 8 ms", near);
}
#endif

// A timed wait returns false once the time ran out, and true when woken before (the waker sets its
// flag under the lock, so the wake cannot come before the wait).
TEST(cond_wait_for_times_out_or_wakes) {
  Mutex m;
  CondVar c;
  {
    MutexLock l(m);
    bool woken = true;
    for (u32 i = 0; i < 4 && woken; i++) woken = cond_wait_for(&c, &m, 2'000'000);  // spurious wakes: retry
    EXPECT(!woken);
  }
  struct Shared {
    Mutex* m;
    CondVar* c;
    bool flag = false;
  } sh{&m, &c};
  Thread* waker = thread_start([p = &sh] {
    {
      MutexLock l(*p->m);
      p->flag = true;
    }
    cond_wake_all(p->c);
  }, "cond waker");
  {
    MutexLock l(m);
    u64 end = time_ns() + 30'000'000'000ull;
    while (!sh.flag) {
      u64 now = time_ns();  // one sample: checked and subtracted (no underflow after a preemption)
      if (now >= end) break;
      cond_wait_for(&c, &m, end - now);
    }
    EXPECT(sh.flag);
  }
  thread_join(waker);
}

TEST(parked_pool_caller_counts_as_one_thread) {
  EXPECT_EQ(cstr(ParkedPool::Options{.threads = 0}.diagnostic()),
            "ParkedPool: threads includes the caller; use 1 for serial work");
  ParkedPool single({});
  u32 calls = 0;
  single.run(0, [&](u32) { calls++; });
  single.run(1, [&](u32 i) { calls += i + 1; });
  EXPECT_EQ(calls, 1u);
}

TEST(parked_pool_reuses_workers_and_finishes_each_batch) {
  static u32 started;
  started = 0;
  ParkedPool pool({.threads = 4, .name = "pool test",
                   .init_worker = [] { __atomic_add_fetch(&started, 1u, __ATOMIC_RELAXED); }});
  u32 visits[29]{};
  pool.run(1, [](u32) {});
  EXPECT_EQ(started, 0u);
  pool.run(2, [](u32) {});
  EXPECT_EQ(started, 1u);
  pool.run(4, [](u32) {});
  EXPECT_EQ(started, 3u);
  u64 before = heap_alloc_count();
  for (u32 round = 0; round < 100; ++round) {
    u32 n = round % (IW_COUNT(visits) + 1);
    pool.run(n, [&](u32 i) { __atomic_add_fetch(&visits[i], 1u, __ATOMIC_RELAXED); });
    for (u32 i = 0; i < IW_COUNT(visits); ++i) {
      EXPECT_EQ(visits[i], (u32)(i < n));
      visits[i] = 0;
    }
  }
  EXPECT_EQ(heap_alloc_count(), before);
}

TEST(parked_pool_optional_thread_failure_keeps_caller_and_does_not_retry) {
  ParkedPool pool({.threads = 4, .stack_reserve = SIZE_MAX});  // no such virtual stack can exist
  static thread_local bool on_caller;
  on_caller = true;
  u32 indices = 0;
  pool.run(8, [&](u32 i) { if (on_caller) __atomic_fetch_or(&indices, 1u << i, __ATOMIC_RELAXED); });
  EXPECT_EQ(indices, 255u);
  u64 before = heap_alloc_count();
  pool.run(8, [&](u32 i) { if (on_caller) __atomic_fetch_and(&indices, ~(1u << i), __ATOMIC_RELAXED); });
  EXPECT_EQ(indices, 0u);
  EXPECT_EQ(heap_alloc_count(), before);
}

static thread_local u32* pool_gate_word;
// IW_TEST_POOL_WAITING (test_hooks.h): base.cpp calls it while the caller waits for a helper.
void pool_waiting_for_helper() {
  if (pool_gate_word) __atomic_store_n(pool_gate_word, 1u, __ATOMIC_RELEASE);
}

// The watchdog bounds a broken completion barrier. Kept in a child so a timeout cannot
// strand threads in the test runner or leave dangling references into the test stack.
static int pool_gate_probe() {
  static thread_local bool caller = false;
  caller = true;
  struct Gate {
    u32 entered = 0, left = 0;
  } g;
  auto wait = [](u32* word) {
    while (!__atomic_load_n(word, __ATOMIC_ACQUIRE)) {}
  };
  u32 caller_waiting = 0;
  pool_gate_word = &caller_waiting;
  ParkedPool pool({.threads = 2});
  pool.run(2, [&](u32 i) {
    if (!i) {
      if (!caller) _Exit(4);
      wait(&g.entered);
    } else {
      if (caller) _Exit(5);
      __atomic_store_n(&g.entered, 1u, __ATOMIC_RELEASE);
      wait(&caller_waiting);
      __atomic_store_n(&g.left, 1u, __ATOMIC_RELEASE);
    }
  });
  if (!__atomic_load_n(&g.left, __ATOMIC_ACQUIRE)) _Exit(6);
  pool_gate_word = nullptr;
  return 0;
}

TEST(array_remove_empty_range) {
  Array<i32> a;
  a.remove_range(0, 0);
  EXPECT_EQ(a.len, 0);
  EXPECT(a.data == nullptr);
}

TEST(array_push_insert_remove) {
  Array<i32> a;
  for (i32 i = 0; i < 100; i++) a.push(i);
  REQUIRE_EQ(a.len, 100);
  a.insert(0, -1);
  EXPECT_EQ(a[0], -1);
  EXPECT_EQ(a[1], 0);
  EXPECT_EQ(a.last(), 99);
  a.remove(0);
  a.remove_range(10, 20);
  EXPECT_EQ(a.len, 90);
  EXPECT_EQ(a[9], 9);
  EXPECT_EQ(a[10], 20);
  a.remove_swap(0);
  EXPECT_EQ(a[0], 99);
  EXPECT_EQ(a.last(), 98);
  for (u32 i = 0; i < 1000; i++) a.push(a[0]);  // push copies its argument before the buffer moves
  EXPECT_EQ(a.last(), 99);
  u32 cap = a.cap;
  a.clear();
  EXPECT_EQ(a.len, 0);
  EXPECT_EQ(a.cap, cap);  // reused every frame without allocating
  a.resize(4);
  EXPECT(a[0] == 0 && a[3] == 0);
}

TEST(array_owning_elements) {
  Array<String> a;
  for (u32 i = 0; i < 40; i++) {
    String s;
    s.appendf("item %u", i);
    a.push(move(s));
  }
  a.remove(10);
  EXPECT_EQ(a[10].str(), "item 11");
  a.insert(0, String(Str("first")));
  EXPECT_EQ(a[0].str(), "first");
  EXPECT_EQ(a[1].str(), "item 0");
  Array<String> b = move(a);
  EXPECT_EQ(a.len, 0);
  EXPECT(a.data == nullptr);
  EXPECT_EQ(b.len, 40);
  b.resize(3);
  EXPECT_EQ(b[2].str(), "item 1");
  b.remove_swap(0);
  EXPECT_EQ(b[0].str(), "item 1");
  EXPECT_EQ(b.len, 2);
}

TEST(array_push_and_emplace_commit_len_after_construction) {
  static u32 live_probes = 0;
  live_probes = 0;
  struct Probe {
    const Array<Probe>* owner = nullptr;
    u32* box = nullptr;
    u32 observed_len = UINT32_MAX;
    u32 tag = 0;

    Probe(const Array<Probe>* o, u32 t) : owner(o), box((u32*)heap_alloc(sizeof(u32))), observed_len(o->len), tag(t) {
      *box = t;
      live_probes++;
    }
    Probe(const Probe&) = delete;
    Probe& operator=(const Probe&) = delete;
    Probe(Probe&& o) : owner(o.owner), box(o.box), observed_len(o.owner ? o.owner->len : UINT32_MAX), tag(o.tag) {
      o.owner = nullptr;
      o.box = nullptr;
      live_probes++;
    }
    ~Probe() {
      if (box) heap_free(box);
      live_probes--;
    }
  };

  {
    Array<Probe> a;
    for (u32 i = 0; i < 40; i++) {
      Probe& ref = a.emplace(&a, i);
      EXPECT_EQ(a.len, i + 1);
      EXPECT_EQ(&ref, &a[i]);
      EXPECT_EQ(ref.observed_len, i);
      EXPECT_EQ(*ref.box, i);
      EXPECT_EQ(live_probes, i + 1);
    }
    for (u32 i = 40; i < 80; i++) {
      Probe& ref = a.push(Probe(&a, i));
      EXPECT_EQ(a.len, i + 1);
      EXPECT_EQ(&ref, &a[i]);
      EXPECT_EQ(ref.observed_len, i);
      EXPECT_EQ(*ref.box, i);
      EXPECT_EQ(live_probes, i + 1);
    }
    a.clear();
    EXPECT_EQ(live_probes, 0u);
    for (u32 i = 0; i < 40; i++) {
      Probe& ref = a.emplace(&a, i + 100);
      EXPECT_EQ(ref.observed_len, i);
      EXPECT_EQ(*ref.box, i + 100);
    }
  }
  EXPECT_EQ(live_probes, 0u);

  // Self-aliasing push with a heap-backed type across repeated reallocations.
  static u32 live_owned = 0;
  live_owned = 0;
  struct Owned {
    u32* box = nullptr;
    Owned(u32 v) : box((u32*)heap_alloc(sizeof(u32))) {
      *box = v;
      live_owned++;
    }
    Owned(const Owned& o) : box((u32*)heap_alloc(sizeof(u32))) {
      *box = *o.box;
      live_owned++;
    }
    Owned(Owned&& o) : box(o.box) {
      o.box = nullptr;
      live_owned++;
    }
    Owned& operator=(const Owned&) = delete;
    ~Owned() {
      if (box) heap_free(box);
      live_owned--;
    }
  };
  {
    Array<Owned> a;
    a.push(Owned(42));
    u32 initial_cap = a.cap;
    for (u32 i = 1; i < 64; i++) {
      Owned& ref = a.push(a[0]);
      EXPECT_EQ(&ref, &a[i]);
      EXPECT_EQ(*ref.box, 42u);
      EXPECT_EQ(*a[0].box, 42u);
      EXPECT_EQ(live_owned, i + 1);
    }
    EXPECT(a.cap > initial_cap);
  }
  EXPECT_EQ(live_owned, 0u);
}

// Robin Hood invariant: along a run, probe distances grow by at most one per slot, and a run
// starts at distance 0.
template<typename K, typename V> bool robin_hood_ok(const HashMap<K, V>& m) {
  for (u32 i = 0; i < m.cap; i++) {
    if (!HashMapTestAccess::occupied(m, i)) continue;
    if (m.dist(i) != ((i - HashMapTestAccess::home_of_key(m, i)) & (m.cap - 1))) return false;
    u32 prev = (i - 1) & (m.cap - 1);
    u32 limit = HashMapTestAccess::occupied(m, prev) ? m.dist(prev) + 1 : 0;
    if (m.dist(i) > limit) return false;
  }
  return true;
}

TEST(hashmap_matches_model) {
  HashMap<u32, u32> m;
  Array<u32> keys, vals;  // the model: unordered pairs, linear search
  Rng rng;
  rng.state = 1;
  for (u32 step = 0; step < 20000; step++) {
    u32 k = rng.below(700);
    u32 at = 0;
    while (at < keys.len && keys[at] != k) at++;
    bool present = at < keys.len;
    switch (rng.below(3)) {
      case 0:
        m.set(k, step);
        if (present) {
          vals[at] = step;
        } else {
          keys.push(k);
          vals.push(step);
        }
        break;
      case 1:
        EXPECT_EQ(m.remove(k), present);
        if (present) {
          keys.remove_swap(at);
          vals.remove_swap(at);
        }
        break;
      default: {
        u32* v = m.find(k);
        EXPECT_EQ(v != nullptr, present);
        if (v && present) EXPECT_EQ(*v, vals[at]);
        break;
      }
    }
    REQUIRE_EQ(m.len, keys.len);
    if (step % 256 == 0) REQUIRE(robin_hood_ok(m));
  }
  for (u32 i = 0; i < keys.len; i++) {
    u32* v = m.find(keys[i]);
    REQUIRE(v);
    EXPECT_EQ(*v, vals[i]);
  }
  u32 visited = 0;
  const auto& view = m;
  view.each([&](auto& key, auto& value) {
    static_assert(is_same<decltype(key), const u32&> && is_same<decltype(value), const u32&>,
                  "a const map must not expose writable keys or values");
    EXPECT(m.find(key) == &value);
    visited++;
  });
  EXPECT_EQ(visited, keys.len);
  m.clear();
  EXPECT_EQ(m.len, 0);
  EXPECT(m.find(7) == nullptr);
}

// All homes collide at the last slot, forcing shifts across the wrap and across storage groups.
struct EndKey { u64 id; bool operator==(const EndKey&) const = default; };
inline u64 hash_of(const EndKey&) { return 0xffffffffu; }

TEST(hashmap_wrapped_run_keeps_wide_keys_and_byte_values_paired) {
  HashMap<EndKey, u8> m;
  for (u32 i = 0; i < 80; i++) m.set({i}, (u8)(i + 1));
  for (u32 i = 0; i < 80; i += 3) REQUIRE(m.remove({i}));
  HashMap<EndKey, u8> moved = move(m);
  REQUIRE_EQ(m.len, 0);
  for (u32 i = 0; i < 80; i++) {
    const u8* value = moved.find({i});
    if (i % 3 == 0) EXPECT(!value);
    else {
      REQUIRE(value);
      EXPECT_EQ(*value, i + 1);
    }
  }
}

TEST(hashmap_recursive_values_destroy_children) {
  struct Node {
    HashMap<u32, Node> children;
    u32* destroyed = nullptr;
    ~Node() { if (destroyed) ++*destroyed; }
  };
  u32 destroyed = 0;
  {
    Node root;
    Node& child = root.children.get_or_add(1);
    child.destroyed = &destroyed;
    child.children.get_or_add(2).destroyed = &destroyed;
    REQUIRE(root.children.find(1) == &child);
    EXPECT_EQ(destroyed, 0);
  }
  EXPECT_EQ(destroyed, 2);
}

TEST(hashmap_string_keys_owning_values) {
  Array<String> names;  // key storage: Str keys point into these buffers, which never move
  HashMap<Str, String> m;
  for (u32 i = 0; i < 300; i++) {
    String& n = names.emplace();
    n.appendf("key-%u", i * 7919);
    m.get_or_add(n.str()).appendf("value %u", i);  // grows through several rehashes
  }
  EXPECT_EQ(m.len, 300);
  u32 wrong = 0;
  for (u32 i = 0; i < names.len; i++) {
    String expected;
    expected.appendf("value %u", i);
    String* v = m.find(names[i].str());
    if (!v || v->str() != expected.str()) wrong++;
  }
  EXPECT_EQ(wrong, 0);
  bool added = true;
  m.get_or_add(names[5].str(), &added);
  EXPECT(!added);
  EXPECT(m.remove(names[5].str()));
  EXPECT(!m.remove(names[5].str()));
  EXPECT(m.find(names[5].str()) == nullptr);
  EXPECT(m.find(Str("key-x")) == nullptr);
  EXPECT_EQ(m.len, 299);
}

static Str make_map_with_empty_slot_zero(HashMap<Str, int>& m) {
  const Str candidates[] = {"alpha", "beta", "gamma"};
  for (Str k : candidates) {
    m.clear();
    m.set(k, 7);
    if (!HashMapTestAccess::occupied(m, 0)) return k;
  }
  return {};
}

TEST(hashmap_find_index_one_arg) {
  HashMap<Str, int> empty;
  EXPECT_EQ(HashMapTestAccess::find_index(empty, Str("a")), empty.cap);
  HashMap<Str, int> m;
  m.set("alpha", 11);
  m.set("beta", 22);
  u32 idx = HashMapTestAccess::find_index(m, Str("alpha"));
  EXPECT(idx < m.cap);
  EXPECT_EQ(HashMapTestAccess::find_index(m, Str("missing")), m.cap);
}

TEST(hashmap_find_zero_hash_never_matches_empty_slot) {
  HashMap<Str, int> m;
  Str k = make_map_with_empty_slot_zero(m);
  REQUIRE(!k.empty() && !HashMapTestAccess::occupied(m, 0));
  EXPECT_EQ(HashMapTestAccess::find_index_with_hash(m, Str(""), 0), m.cap);
  int* hit = m.find(k, m.hash32(k));
  REQUIRE(hit);
  EXPECT_EQ(*hit, 7);
#if !IW_DEBUG
  EXPECT(m.find(Str(""), 0) == nullptr);
#endif
}

#if IW_DEBUG
ISOLATED_TEST(hashmap_find_zero_hash_panics_in_debug) {
  HashMap<Str, int> m;
  Str k = make_map_with_empty_slot_zero(m);
  REQUIRE(!k.empty() && !HashMapTestAccess::occupied(m, 0));
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "h != 0") ? 0 : 73); });
  (void)m.find(Str(""), 0);
  EXPECT(false);
}
#endif

TEST(hashmap_reserve_capacity_boundaries) {
  EXPECT_EQ((HashMapTestAccess::capacity_for<u32, u32>(0)), 16u);
  EXPECT_EQ((HashMapTestAccess::capacity_for<u32, u32>(12)), 16u);
  EXPECT_EQ((HashMapTestAccess::capacity_for<u32, u32>(13)), 32u);
  EXPECT_EQ((HashMapTestAccess::capacity_for<u32, u32>(0x19999999u)), 0x20000000u);
  EXPECT_EQ((HashMapTestAccess::capacity_for<u32, u32>(0x1999999Au)), 0x40000000u);
  EXPECT_EQ((HashMapTestAccess::capacity_for<u32, u32>(0x33333333u)), 0x40000000u);
  EXPECT_EQ((HashMapTestAccess::capacity_for<u32, u32>(0x33333334u)), 0x80000000u);
  EXPECT_EQ((HashMapTestAccess::capacity_for<u32, u32>(0x66666666u)), 0x80000000u);

  EXPECT((HashMapTestAccess::needs_grow<u32, u32>(0, 0)));
  EXPECT(!(HashMapTestAccess::needs_grow<u32, u32>(11, 16)));
  EXPECT((HashMapTestAccess::needs_grow<u32, u32>(12, 16)));
  EXPECT(!(HashMapTestAccess::needs_grow<u32, u32>(0, 0x40000000u)));
  EXPECT(!(HashMapTestAccess::needs_grow<u32, u32>(0x33333332u, 0x40000000u)));
  EXPECT((HashMapTestAccess::needs_grow<u32, u32>(0x33333333u, 0x40000000u)));
  EXPECT(!(HashMapTestAccess::needs_grow<u32, u32>(0, 0x80000000u)));
  EXPECT(!(HashMapTestAccess::needs_grow<u32, u32>(0x66666665u, 0x80000000u)));
  EXPECT((HashMapTestAccess::needs_grow<u32, u32>(0x66666666u, 0x80000000u)));
  EXPECT((HashMapTestAccess::needs_grow<u32, u32>(0xFFFFFFFFu, 0x80000000u)));

  EXPECT_EQ((HashMapTestAccess::next_capacity<u32, u32>(0)), 16u);
  EXPECT_EQ((HashMapTestAccess::next_capacity<u32, u32>(16)), 32u);
  EXPECT_EQ((HashMapTestAccess::next_capacity<u32, u32>(0x40000000u)), 0x80000000u);

  HashMap<u32, u32> m;
  m.reserve(0);
  EXPECT_EQ(m.cap, 16u);
  m.reserve(12);
  EXPECT_EQ(m.cap, 16u);
  m.reserve(13);
  EXPECT_EQ(m.cap, 32u);
  m.reserve(100);
  u32 reserved_cap = m.cap;
  EXPECT_EQ(reserved_cap, 128u);
  for (u32 i = 0; i < 100; i++) m.set(i, i * 3);
  EXPECT_EQ(m.cap, reserved_cap);
  EXPECT_EQ(m.len, 100u);
}

TEST(hashmap_existing_key_at_load_boundary_does_not_grow) {
  HashMap<u32, u32> m;
  m.reserve(12);
  REQUIRE_EQ(m.cap, 16u);
  for (u32 i = 0; i < 12; i++) m.set(i, i * 10);
  REQUIRE_EQ(m.cap, 16u);
  REQUIRE_EQ(m.len, 12u);

  bool added = true;
  EXPECT_EQ(m.get_or_add(5, &added), 50u);
  EXPECT(!added);
  EXPECT_EQ(m.cap, 16u);
  EXPECT_EQ(m.len, 12u);

  m.set(5, 99);
  EXPECT_EQ(m.cap, 16u);
  EXPECT_EQ(m.len, 12u);
  REQUIRE(m.find(5));
  EXPECT_EQ(*m.find(5), 99u);

  m.set(12, 120);
  EXPECT_EQ(m.cap, 32u);
  EXPECT_EQ(m.len, 13u);
  REQUIRE(m.find(5) && m.find(12));
  EXPECT_EQ(*m.find(5), 99u);
  EXPECT_EQ(*m.find(12), 120u);

  static const char* const names[13] = {"k0", "k1", "k2", "k3", "k4", "k5", "k6", "k7", "k8", "k9", "k10", "k11", "k12"};
  HashMap<Str, u32> s;
  s.reserve(12);
  REQUIRE_EQ(s.cap, 16u);
  for (u32 i = 0; i < 12; i++) s.set(cstr(names[i]), i + 1);
  REQUIRE_EQ(s.cap, 16u);
  added = true;
  EXPECT_EQ(s.get_or_add(Str("k7"), &added), 8u);
  EXPECT(!added);
  EXPECT_EQ(s.cap, 16u);
  s.set(Str("k7"), 99);
  EXPECT_EQ(s.cap, 16u);
  EXPECT_EQ(s.len, 12u);
  REQUIRE(s.find(Str("k7")));
  EXPECT_EQ(*s.find(Str("k7")), 99u);
  s.set(Str("k12"), 13);
  EXPECT_EQ(s.cap, 32u);
  EXPECT_EQ(s.len, 13u);
}

ISOLATED_TEST(hashmap_reserve_overflow_panics) {
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "HashMap::reserve") ? 0 : 73); });
  HashMap<u32, u32> m;
  m.reserve(0x66666667u);
  EXPECT(false);
}

ISOLATED_TEST(hashmap_reserve_max_u32_panics) {
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "HashMap::reserve") ? 0 : 73); });
  HashMap<u32, u32> m;
  m.reserve(0xFFFFFFFFu);
  EXPECT(false);
}

ISOLATED_TEST(hashmap_reserve_high_bit_no_loop) {
  HashMap<u32, u32> m;
  m.cap = 0x40000000u;
  m.reserve(0x1999999Au);
  m.reserve(0x33333333u);
  EXPECT_EQ(m.cap, 0x40000000u);
  m.cap = 0x80000000u;
  m.reserve(0x33333334u);
  m.reserve(0x66666666u);
  EXPECT_EQ(m.cap, 0x80000000u);
}

ISOLATED_TEST(hashmap_get_or_add_max_cap_panics) {
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "HashMap: capacity") ? 0 : 73); });
  HashMap<u32, u32> m;
  // Synthetic full table (blocks == nullptr skips existing-key probing without allocating 24+ GiB).
  m.cap = 0x80000000u;
  m.len = 0x66666666u;
  bool added = false;
  m.get_or_add(1, &added);
  EXPECT(false);
}

TEST(string_clone_owns_all_bytes) {
  static_assert(!__is_constructible(String, const String&) && !__is_assignable(String&, const String&));
  String copy;
  {
    String source("a\0b");
    copy = source.clone();
    source.clear();
    source.append("xyz");
  }
  REQUIRE_EQ(copy.str(), Str("a\0b"));
  EXPECT_EQ(copy.len(), copy.str().len());
  EXPECT_EQ(copy.c_str()[3], '\0');
}

TEST(str_empty_prefix_and_suffix) {
  const Str inputs[] = {Str{}, "abc"};
  for (Str s : inputs) {
    EXPECT(starts_with(s, Str{}));
    EXPECT(ends_with(s, Str{}));
  }
}

#if !IW_OS_WINDOWS
TEST(posix_files_reject_empty_paths) {
  const Str paths[] = {Str{}, ""};
  const u8 byte = 1;
  for (Str path : paths) {
    FileMap map{&byte, 1};
    EXPECT(!file_map(path, &map));
    EXPECT(map.data == nullptr && map.size == 0);
    EXPECT(!file_write(path, &byte, 1));
    EXPECT(!dir_create(path));
    EXPECT(!profile_write_chrome(path));
  }
}

static volatile sig_atomic_t g_eintr_signals;
static void on_eintr_signal(int) {
  sig_atomic_t n = g_eintr_signals;
  g_eintr_signals = n + 1;
}

static void run_eintr_file_write_case(bool interrupt_open, bool interrupt_write) {
  REQUIRE(dir_create("build"));
  String path;
  path.appendf("build/eintr_test_%ld_%d_%d.fifo", (long)getpid(), (int)interrupt_open, (int)interrupt_write);
  unlink(path.c_str());
  if (mkfifo(path.c_str(), 0600) != 0) return test::skip("mkfifo unavailable in build/");
  struct Cleanup {
    const char* p;
    struct sigaction old_sa;
    bool sa_set = false;
    ~Cleanup() {
      if (sa_set) sigaction(SIGUSR1, &old_sa, nullptr);
      unlink(p);
    }
  } cleanup{path.c_str(), {}, false};

  struct sigaction sa{};
  sa.sa_handler = on_eintr_signal;  // omit SA_RESTART so open() and write() return EINTR
  sigemptyset(&sa.sa_mask);
  REQUIRE(sigaction(SIGUSR1, &sa, &cleanup.old_sa) == 0);
  cleanup.sa_set = true;

  constexpr usize kSize = 512 * 1024;  // larger than the kernel pipe buffer so write() blocks
  Array<u8> payload;
  payload.resize((u32)kSize);
  for (usize i = 0; i < kSize; i++) payload[(u32)i] = (u8)((i * 31 + 7) & 0xFF);

  int pre_rfd = -1;
  if (!interrupt_open) {
    pre_rfd = open(path.c_str(), O_RDONLY | O_NONBLOCK);
    REQUIRE(pre_rfd >= 0);
  }

  struct Shared {
    const char* path;
    pthread_t target;
    int rfd;
    bool interrupt_open;
    bool interrupt_write;
    test::ThreadFlag entered;
    test::ThreadFlag writer_done;
    Array<u8> got;
    bool open_ok = false;
  } sh{path.c_str(), pthread_self(), pre_rfd, interrupt_open, interrupt_write, {}, {}, {}, pre_rfd >= 0};

  g_eintr_signals = 0;
  Thread* reader = thread_start(
      [&sh] {
        while (!sh.entered && !sh.writer_done) {
          struct timespec ts{0, 500'000};
          nanosleep(&ts, nullptr);
        }
        if (sh.interrupt_open) {
          // Wait briefly for the writer to block in open(), then interrupt it with SIGUSR1 before opening read end.
          for (u32 i = 0; i < 6 && !sh.writer_done; i++) {
            struct timespec ts{0, 3'000'000};
            nanosleep(&ts, nullptr);
            if (sh.writer_done) break;
            pthread_kill(sh.target, SIGUSR1);
          }
          sh.rfd = open(sh.path, O_RDONLY | O_NONBLOCK);
          if (sh.rfd < 0) return;
          sh.open_ok = true;
        }
        // Wait until the writer has written at least one byte (or exited early on failure).
        u64 deadline = time_ns() + 5'000'000'000ull;
        while (!sh.writer_done && time_ns() < deadline) {
          struct pollfd p{sh.rfd, POLLIN, 0};
          int pr = poll(&p, 1, 5);
          if (pr > 0 && (p.revents & POLLIN)) break;
        }
        if (sh.interrupt_write && !sh.writer_done) {
          // Give the writer time to fill the pipe buffer and block in write(), then send SIGUSR1.
          for (u32 i = 0; i < 6 && !sh.writer_done; i++) {
            struct timespec ts{0, 3'000'000};
            nanosleep(&ts, nullptr);
            if (sh.writer_done) break;
            pthread_kill(sh.target, SIGUSR1);
          }
        }
        // Drain until EOF (or writer exited without opening).
        u8 buf[16384];
        while (time_ns() < deadline) {
          struct pollfd p{sh.rfd, POLLIN, 0};
          int pr = poll(&p, 1, 10);
          if (pr < 0) {
            if (errno == EINTR) continue;
            break;
          }
          if (pr == 0) {
            if (sh.writer_done) break;
            continue;
          }
          ssize_t n = read(sh.rfd, buf, sizeof buf);
          if (n > 0) {
            sh.got.append(buf, (u32)n);
          } else if (n == 0) {
            break;
          } else if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
            break;
          }
        }
        close(sh.rfd);
      },
      "eintr reader");

  sh.entered = true;
  bool ok = file_write(path.str(), payload.data, payload.len);
  sh.writer_done = true;
  thread_join(reader);

  EXPECT(sh.open_ok);
  EXPECT(g_eintr_signals > 0);
  EXPECT(ok);
  REQUIRE_EQ(sh.got.len, payload.len);
  EXPECT(memcmp(sh.got.data, payload.data, payload.len) == 0);
}

TEST(base_posix_file_write_retries_eintr_on_open) { run_eintr_file_write_case(true, false); }
TEST(base_posix_file_write_retries_eintr_on_write) { run_eintr_file_write_case(false, true); }
#endif

// Ended threads give their profiler slots back (a render thread per window opened would use them
// up): after more threads than there are slots came and went, a new thread still records. A thread
// that recorded into the profile keeps its events after it ends, until the next profile.
TEST(profile_reuses_the_slots_of_ended_threads) {
  auto named = [] { profile_thread_name("short-lived"); };
  for (u32 i = 0; i < 80; i++) thread_join(thread_start(named, "profile slot"));
  REQUIRE(profile_begin());
  thread_join(thread_start([] {
    profile_zone_begin("ended");
    profile_zone_end();
  }, "profile ended"));
  for (u32 i = 0; i < 80; i++) thread_join(thread_start(named, "profile slot"));
  thread_join(thread_start([] {
    profile_zone_begin("late");
    profile_zone_end();
  }, "profile late"));
  profile_end();
  ProfileStats s = profile_stats();
  EXPECT_EQ(s.threads, 2u);
  EXPECT_EQ(s.events, 4u);
  profile_reset();
}

// A trace is exported after profile_end while other threads keep running zones: once profile_end
// returns, no thread appends to the profile (the export and the stats are a stable snapshot).
TEST(profile_end_waits_for_threads_recording) {
  static u32 stop;
  stop = 0;
  Thread* workers[4];
  for (Thread*& w : workers) {
    w = thread_start([] {
      while (!__atomic_load_n(&stop, __ATOMIC_ACQUIRE)) {
        IW_ZONE("spin");
        IW_ZONE("inner");
      }
    }, "profile spin");
  }
  u32 late = 0;
  for (u32 round = 0; round < 400; round++) {
    REQUIRE(profile_begin());
    for (u64 end = time_ns() + 200000; time_ns() < end;) {
    }
    profile_end();
    ProfileStats a = profile_stats();
    for (u64 end = time_ns() + 200000; time_ns() < end;) {
    }
    ProfileStats b = profile_stats();
    late += b.events != a.events;
  }
  __atomic_store_n(&stop, 1u, __ATOMIC_RELEASE);
  for (Thread* w : workers) thread_join(w);
  profile_reset();
  EXPECTF(late == 0, "%u of 400 profiles grew after profile_end", late);
}

TEST(string_append_and_format) {
  String s;
  EXPECT_EQ(s.len(), 0);
  EXPECT_EQ(s.c_str()[0], '\0');
  s.append("abc");
  s.append('d');
  s.appendf("%d-%s", 42, "x");
  EXPECT_EQ(s.str(), "abcd42-x");
  EXPECT_EQ(s.c_str()[s.len()], '\0');
  for (u32 i = 0; i < 6; i++) s.append(s.str());  // the source lives in the buffer that grows
  EXPECT_EQ(s.len(), 8 * 64);
  bool same = true;
  for (usize i = 0; i < s.len(); i += 8) same = same && sub(s.str(), i, 8) == Str("abcd42-x");
  EXPECT(same);

  // Output longer than appendf's stack buffer, with an argument pointing into the string.
  String t;
  t.append("0123456789");
  for (u32 i = 0; i < 6; i++) t.appendf("%s", t.c_str());
  EXPECT_EQ(t.len(), 640);
  same = true;
  for (usize i = 0; i < t.len(); i += 10) same = same && sub(t.str(), i, 10) == Str("0123456789");
  EXPECT(same);
  EXPECT_EQ(t.c_str()[640], '\0');
}

TEST(utf8_decode_edge_cases) {
  struct Row {
    const char* s;
    u32 cp, used;
  };
  const Row rows[] = {
      {"A", 0x41, 1},
      {"\xC3\xA9", 0xE9, 2},
      {"\xE2\x82\xAC", 0x20AC, 3},
      {"\xF0\x9F\x98\x80", 0x1F600, 4},
      {"\xF4\x8F\xBF\xBF", 0x10FFFF, 4},
      {"\xC0\x80", 0xFFFD, 1},              // overlong
      {"\xE0\x80\x80", 0xFFFD, 1},          // overlong
      {"\xF0\x80\x80\x80", 0xFFFD, 1},      // overlong
      {"\xED\xA0\x80", 0xFFFD, 1},          // UTF-16 surrogate
      {"\xF4\x90\x80\x80", 0xFFFD, 1},      // above U+10FFFF
      {"\x80", 0xFFFD, 1},                  // lone continuation byte
      {"\xE2\x28\xA1", 0xFFFD, 1},          // bad continuation byte
      {"\xF8\x88\x80\x80\x80", 0xFFFD, 1},  // 5 byte form
      {"\xFF", 0xFFFD, 1},
  };
  for (const Row& r : rows) {
    u32 cp = 0;
    u32 used = utf8_decode(r.s, strlen(r.s), &cp);
    EXPECTF(cp == r.cp && used == r.used, "decoding %u bytes starting 0x%02X: U+%04X (%u bytes), expected U+%04X (%u)",
            (u32)strlen(r.s), (u32)(u8)r.s[0], cp, used, r.cp, r.used);
  }
  u32 cp = 0;
  EXPECT_EQ(utf8_decode("\xE2\x82\xAC", 2, &cp), 1);  // truncated by n
  EXPECT_EQ(cp, 0xFFFD);
}

TEST(utf8_round_trip_every_code_point) {
  u32 bad = 0;
  for (u32 cp = 0; cp <= 0x10FFFF; cp++) {
    char buf[4];
    u32 n = utf8_encode(cp, buf);
    u32 back = 0;
    u32 used = utf8_decode(buf, n, &back);
    u32 want = cp >= 0xD800 && cp <= 0xDFFF ? 0xFFFD : cp;
    if (back != want || used != n) bad++;
  }
  EXPECT_EQ(bad, 0);
  char buf[4];
  EXPECT_EQ(utf8_encode(0x110000, buf), 3);  // invalid code points encode U+FFFD
  EXPECT(memcmp(buf, "\xEF\xBF\xBD", 3) == 0);
}

TEST(find_matches_naive_search) {
  Str s = "abcabcab";
  EXPECT_EQ(find(s, 'c'), 2);
  EXPECT_EQ(find(s, 'c', 3), 5);
  EXPECT_EQ(find(s, 'z'), -1);
  EXPECT_EQ(find(s, 'a', 100), -1);
  EXPECT_EQ(find(s, "cab"), 2);
  EXPECT_EQ(find(s, "cab", 3), 5);
  EXPECT_EQ(find(s, "ab", 6), 6);
  EXPECT_EQ(find(s, ""), 0);
  EXPECT_EQ(find(s, "", 8), 8);
  EXPECT_EQ(find(s, "", 9), -1);
  EXPECT_EQ(find(s, "abcabcabc"), -1);

  // Random haystacks and needles over two letters: lots of partial matches.
  Rng rng;
  char hay[40], needle[6];
  u32 bad = 0;
  for (u32 t = 0; t < 5000; t++) {
    u32 hn = rng.below(40), nn = rng.below(6);
    for (u32 i = 0; i < hn; i++) hay[i] = (char)('a' + rng.below(2));
    for (u32 i = 0; i < nn; i++) needle[i] = (char)('a' + rng.below(2));
    usize from = rng.below(hn + 2);
    isize want = -1;
    for (usize i = from; i + nn <= hn; i++) {
      if (memcmp(hay + i, needle, nn) == 0) {
        want = (isize)i;
        break;
      }
    }
    if (find(Str(hay, hn), Str(needle, nn), from) != want) bad++;
  }
  EXPECT_EQ(bad, 0);
}

TEST(fn_calls_inline_captures) {
  i32 base = 10;
  Fn<i32(i32)> add = [base](i32 x) { return base + x; };
  EXPECT(add);
  EXPECT_EQ(add(5), 15);
  Fn<i32(i32)> copy = add;
  base = 100;  // captured by value
  EXPECT_EQ(copy(1), 11);
  i32 counter = 0;
  i32* p = &counter;
  Fn<void()> inc = [p] { (*p)++; };
  inc();
  inc();
  EXPECT_EQ(counter, 2);
  Fn<void()> none;
  EXPECT(!none);
}

struct PaddedCapture {
  i32* p;
  bool flag;  // 7 padding bytes follow
};

// A capture default-initialized over bytes filled with `fill`: its padding keeps the fill.
static Fn<void()> padded_capture_fn(i32* p, u8 fill) {
  alignas(PaddedCapture) u8 bytes[sizeof(PaddedCapture)];
  memset(bytes, fill, sizeof bytes);
  PaddedCapture* c = IW_NEW(bytes) PaddedCapture;
  c->p = p;
  c->flag = true;
  return [c = *c] { *c.p += c.flag ? 1 : 0; };
}

TEST(fn_float_and_padded_captures_compare_by_value) {
  i32 counter = 0;
  i32* p = &counter;
  bool flag = true;
  f32 opacity = 0.5f;
  Fn<void()> pick = [p, flag] { *p += flag ? 1 : 0; };  // 7 padding bytes
  Fn<void()> fade = [opacity] { (void)opacity; };
  Fn<void()> scale = [p, opacity] { *p += (i32)(opacity * 10); };
  pick();
  fade();
  scale();
  EXPECT_EQ(counter, 6);
  // Equal captures over other padding bytes: equal Fn bytes, so memoized props holding them stay equal.
  Fn<void()> a = padded_capture_fn(p, 0xAB), b = padded_capture_fn(p, 0xCD);
  EXPECT_EQ(memcmp(&a, &b, sizeof a), 0);
  a();
  EXPECT_EQ(counter, 7);
}

TEST(arena_zero_bytes_on_fresh_arena) {
  Arena a{};
  void* p = arena_alloc_zero(a, 0);
  EXPECT(p == a.base);
  EXPECT_EQ(a.pos, 0);
  arena_destroy(a);
}

TEST(arena_alignment_commit_and_reset) {
  Arena a{};
  arena_init(a, 1 << 24);
  u8* p1 = (u8*)arena_alloc(a, 3, 1);
  u8* p2 = (u8*)arena_alloc(a, 8, 64);
  EXPECT_EQ((uintptr_t)p2 % 64, 0);
  EXPECT(p2 >= p1 + 3);
  usize mark = a.pos;
  constexpr usize kBig = 5 << 20;
  {
    ArenaScope scope(a);
    u8* big = (u8*)arena_alloc(a, kBig);  // commits pages on demand
    memset(big, 1, kBig);
    EXPECT(a.committed >= mark + kBig);
  }
  EXPECT_EQ(a.pos, mark);
  EXPECT(a.peak >= mark + kBig);
  u32* z = (u32*)arena_alloc_zero(a, 1024);  // reuses the released (dirty) memory
  bool zero = true;
  for (u32 i = 0; i < 256; i++) zero = zero && z[i] == 0;
  EXPECT(zero);
  arena_destroy(a);
  EXPECT(a.base == nullptr);

  Arena lazy{};  // zero-initialized arenas reserve on first use
  EXPECT(arena_alloc(lazy, 16) != nullptr);
  EXPECT(lazy.base != nullptr);
  arena_destroy(lazy);
}

TEST(arena_trim_gives_pages_back_and_commits_again) {
  Arena a{};
  arena_init(a, 1 << 24);
  constexpr usize kBig = 3 << 20;
  usize before = arena_committed_bytes();
  {
    ArenaScope scope(a);
    memset(arena_alloc(a, kBig), 1, kBig);
  }
  usize big = a.committed;
  EXPECT(big >= kBig);
  arena_trim(a, 1 << 20);  // keeps 1 MB (granule aligned)
  EXPECT_EQ(a.committed, (usize)1 << 20);
  EXPECT_EQ(arena_committed_bytes(), before + ((usize)1 << 20));
  arena_trim(a, (usize)8 << 20);  // more than committed: nothing to do
  EXPECT_EQ(a.committed, (usize)1 << 20);
  u8* p = (u8*)arena_alloc(a, kBig);  // the trimmed pages commit again
  memset(p, 2, kBig);
  EXPECT_EQ(p[kBig - 1], 2);
  EXPECT(a.committed >= kBig);
  arena_destroy(a);
  EXPECT_EQ(arena_committed_bytes(), before);
}

TEST(arena_large_alignment_and_trim_overflow) {
  Arena a{};
  arena_init(a, 1 << 20);
  u8* first = (u8*)arena_alloc(a, 16, 8);
  memset(first, 0x5A, 16);
  // Runtime alignment larger than the 64 KiB commit granule puts start past a.committed; must commit cleanly.
  volatile usize runtime_align = (usize)1 << 17;
  usize align = runtime_align;
  u8* aligned = (u8*)arena_alloc(a, 64, align);
  EXPECT_EQ((usize)(aligned - a.base) % align, 0u);
  EXPECT(a.committed >= (usize)(aligned - a.base) + 64);
  memset(aligned, 0xA5, 64);
  usize committed = a.committed;
  // Huge keep value must not wrap align_up to 0 and decommit live pages.
  arena_trim(a, ~(usize)0);
  EXPECT_EQ(a.committed, committed);
  EXPECT_EQ(first[0], 0x5A);
  EXPECT_EQ(aligned[63], 0xA5);
  arena_destroy(a);
}

ISOLATED_TEST(arena_alloc_fast_path_zero_align_panics) {
  Arena a{};
  arena_init(a, 1 << 20);
  // Seed one allocation so a.committed has plenty of free space and hits the Release fast path.
  u8* live = (u8*)arena_alloc(a, 64, 8);
  memset(live, 0x5A, 64);
  volatile usize bad_align = 0;
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "check failed:") ? 0 : 1); });
  (void)arena_alloc(a, 16, bad_align);
  _Exit(2);
}

ISOLATED_TEST(arena_alloc_fast_path_non_pow2_align_panics) {
  Arena a{};
  arena_init(a, 1 << 20);
  // Seed one allocation so a.committed has plenty of free space and hits the Release fast path.
  (void)arena_alloc(a, 64, 8);
  volatile usize bad_align = 3;
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "check failed:") ? 0 : 1); });
  (void)arena_alloc(a, 16, bad_align);
  _Exit(2);
}

ISOLATED_TEST(arena_alloc_fast_path_large_align_exhausted_panics) {
  Arena a{};
  // Reserve one 64 KiB commit granule and commit it with plenty of free bytes left.
  // A runtime 128 KiB alignment places start past a.committed and a.reserved; it must route to
  // arena_alloc_slow and panic cleanly instead of underflowing a.committed - start.
  arena_init(a, 64u << 10);
  (void)arena_alloc(a, 64, 8);
  volatile usize large_align = (usize)131072;
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "arena exhausted:") ? 0 : 1); });
  (void)arena_alloc(a, 16, large_align);
  _Exit(2);
}

ISOLATED_TEST(arena_alloc_overflow_panics) {
  Arena a{};
  arena_init(a, 1 << 20);
  (void)arena_alloc(a, 64, 8);
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "check failed:") ? 0 : 1); });
  (void)arena_alloc(a, ~(usize)0 - 32, 8);
  _Exit(2);
}

ISOLATED_TEST(arena_array_overflow_panics) {
  Arena a{};
  arena_init(a, 1 << 20);
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "check failed:") ? 0 : 1); });
  (void)arena_array<u64>(a, ((usize)1 << 61) + 1);
  _Exit(2);
}

ISOLATED_TEST(array_push_uninit_overflow_panics) {
  Array<u8> a;
  a.push(1);
  a.push(2);
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "check failed:") ? 0 : 1); });
  (void)a.push_uninit(UINT32_MAX - 1);
  _Exit(2);
}

ISOLATED_TEST(array_append_overflow_panics) {
  Array<u8> a;
  a.push(1);
  a.push(2);
  const u8 src[4] = {3, 4, 5, 6};
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "check failed:") ? 0 : 1); });
  a.append(src, UINT32_MAX - 1);
  _Exit(2);
}

ISOLATED_TEST(array_push_at_max_len_panics) {
  Array<u8> a;
  u8 slot = 0;
  a.data = &slot;
  a.len = UINT32_MAX;
  a.cap = UINT32_MAX;
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "check failed:") ? 0 : 1); });
  a.push(1);
  a.data = nullptr;
  a.len = a.cap = 0;
  _Exit(2);
}

ISOLATED_TEST(array_emplace_at_max_len_panics) {
  Array<u8> a;
  u8 slot = 0;
  a.data = &slot;
  a.len = UINT32_MAX;
  a.cap = UINT32_MAX;
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "check failed:") ? 0 : 1); });
  a.emplace((u8)1);
  a.data = nullptr;
  a.len = a.cap = 0;
  _Exit(2);
}

ISOLATED_TEST(array_insert_at_max_len_panics) {
  Array<u8> a;
  u8 slot = 0;
  a.data = &slot;
  a.len = UINT32_MAX;
  a.cap = UINT32_MAX;
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "check failed:") ? 0 : 1); });
  a.insert(UINT32_MAX, 1);
  a.data = nullptr;
  a.len = a.cap = 0;
  _Exit(2);
}

TEST(math_with_alpha_non_finite) {
  const Color c{10, 20, 30, 200};
  EXPECT_EQ(with_alpha(c, 0.0f).a, 0u);
  EXPECT_EQ(with_alpha(c, 0.5f).a, 128u);
  EXPECT_EQ(with_alpha(c, 1.0f).a, 255u);
  EXPECT_EQ(with_alpha(c, -0.5f).a, 0u);
  EXPECT_EQ(with_alpha(c, 2.0f).a, 255u);
  EXPECT_EQ(with_alpha(c, NAN).a, 0u);
  EXPECT_EQ(with_alpha(c, -INFINITY).a, 0u);
  EXPECT_EQ(with_alpha(c, INFINITY).a, 255u);
}

TEST(math_rect_cover_non_finite) {
  EXPECT_EQ(rect_cover({1.2f, 2.8f, 3.1f, 4.0f}), (RectI{1, 2, 4, 4}));
  EXPECT_EQ(rect_cover({-1.2f, -2.0f, -0.1f, 0.0f}), (RectI{-2, -2, 0, 0}));
  EXPECT_EQ(rect_cover({1.5f, 2.5f, 1.5f, 2.5f}), (RectI{1, 2, 2, 3}));
  EXPECT_EQ(rect_cover({0.0f, 0.0f, 0.0f, 0.0f}), (RectI{0, 0, 0, 0}));
  EXPECT_EQ(rect_cover({-2147483648.0f, -2147483648.0f, 2147483520.0f, 2147483520.0f}),
            (RectI{INT32_MIN, INT32_MIN, 2147483520, 2147483520}));
  EXPECT_EQ(rect_cover({0.0f, 0.0f, 2147483648.0f, 2147483648.0f}), (RectI{0, 0, INT32_MAX, INT32_MAX}));
  EXPECT_EQ(rect_cover({NAN, 0.0f, 10.0f, 10.0f}), (RectI{0, 0, 0, 0}));
  EXPECT_EQ(rect_cover({0.0f, 0.0f, 10.0f, NAN}), (RectI{0, 0, 0, 0}));
  EXPECT_EQ(rect_cover({-1e20f, -INFINITY, 1e20f, INFINITY}), (RectI{INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX}));
}

ISOLATED_TEST(base_size_pool_release_oob_panics) {
  pool_internal::SizePool<16, 16> pool;
  u8 dummy[64]{};
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "check failed:") ? 0 : 1); });
  pool.release(dummy, 256 + 16);
  _Exit(2);
}

ISOLATED_TEST(base_size_pool_release_huge_size_panics) {
  pool_internal::SizePool<16, 16> pool;
  u8 dummy[64]{};
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "check failed:") ? 0 : 1); });
  pool.release(dummy, ((usize)1 << 36) + 1);
  _Exit(2);
}

namespace {

struct ProfileTempFile {
  String path;
  bool removed = false;
  explicit ProfileTempFile(const char* tag) {
    ArenaScope scope(scratch());
    Str tmp = platform::known_folder(scratch(), platform::Folder::Temp);
    if (!tmp.len()) return;
    path.append(tmp);
#if IW_OS_WINDOWS
    u32 pid = GetCurrentProcessId();
#else
    u32 pid = (u32)getpid();
#endif
    path.appendf("/inkwell-%s-%u-%llu.json", tag, pid, (unsigned long long)time_ns());
  }
  int remove_now() {
    if (removed || !path.len()) return 0;
    removed = true;
#if IW_OS_WINDOWS
    ArenaScope scope(scratch());
    return _wremove(utf8_to_wide(scratch(), path.str()));
#else
    return remove(path.c_str());
#endif
  }
  ~ProfileTempFile() { (void)remove_now(); }
};

u32 count_substr(Str hay, Str needle) {
  u32 n = 0;
  for (usize at = 0; at <= hay.len();) {
    isize hit = find(hay, needle, at);
    if (hit < 0) break;
    n++;
    at = (usize)hit + needle.len();
  }
  return n;
}

struct ProfileEpochRaceGate {
  static constexpr u64 kStaleEvents = 64;
  u32 stage = 0;  // 1: record stale round, 2: record fresh round, 3: exit
  u32 stale_done = 0;
  u32 hook_fired = 0;
  u32 worker_entering = 0;
  u32 worker_recorded = 0;
  WakeEvent wake_worker;
  WakeEvent stale_event;
  WakeEvent entered_event;
  WakeEvent recorded_event;
};

ProfileEpochRaceGate* g_profile_epoch_gate = nullptr;

void profile_after_count_hook(unsigned long long count) {
  ProfileEpochRaceGate* g = g_profile_epoch_gate;
  if (!g || count != ProfileEpochRaceGate::kStaleEvents) return;
  if (__atomic_exchange_n(&g->hook_fired, 1u, __ATOMIC_ACQ_REL) != 0) return;
  __atomic_store_n(&g->stage, 2u, __ATOMIC_RELEASE);
  wake_event_set(&g->wake_worker);
  u64 enter_deadline = time_ns() + 5'000'000'000ull;
  while (!__atomic_load_n(&g->worker_entering, __ATOMIC_ACQUIRE)) {
    u64 now = time_ns();
    if (now >= enter_deadline) return;
    wake_event_wait(&g->entered_event, enter_deadline - now);
  }
  // Bounded wait: unfixed code resets the arena and records in microseconds; fixed code holds
  // ThreadLog::lock until this hook returns, so the wait ends cleanly without deadlocking.
  u64 record_deadline = time_ns() + 30'000'000ull;
  while (!__atomic_load_n(&g->worker_recorded, __ATOMIC_ACQUIRE)) {
    u64 now = time_ns();
    if (now >= record_deadline) break;
    wake_event_wait(&g->recorded_event, record_deadline - now);
  }
}

struct ProfileEpochRaceGuard {
  ProfileEpochRaceGate& gate;
  Thread* worker;
  bool done = false;
  void finish() {
    if (done) return;
    done = true;
    iw_test_profile_after_count = nullptr;
    g_profile_epoch_gate = nullptr;
    __atomic_store_n(&gate.stage, 3u, __ATOMIC_RELEASE);
    wake_event_set(&gate.wake_worker);
    thread_join(worker);
    profile_reset();
  }
  ~ProfileEpochRaceGuard() { finish(); }
};

struct ProfileWriteGate {
  static constexpr u64 kBeforeEvents = 64;
  static constexpr u64 kDuringEvents = 2500;  // > 64 KiB so concurrent record() commits new pages
  u32 stage = 0;  // 1: record before export, 2: record during export, 3: exit
  u32 before_done = 0;
  u32 hook_fired = 0;
  u32 worker_entering = 0;
  u32 worker_recorded = 0;
  u32 recorded_during_write = 0;
  WakeEvent wake_worker;
  WakeEvent before_event;
  WakeEvent entered_event;
  WakeEvent recorded_event;
};

ProfileWriteGate* g_profile_write_gate = nullptr;

void profile_writing_hook() {
  ProfileWriteGate* g = g_profile_write_gate;
  if (!g) return;
  if (__atomic_exchange_n(&g->hook_fired, 1u, __ATOMIC_ACQ_REL) != 0) return;
  __atomic_store_n(&g->stage, 2u, __ATOMIC_RELEASE);
  wake_event_set(&g->wake_worker);
  u64 enter_deadline = time_ns() + 5'000'000'000ull;
  while (!__atomic_load_n(&g->worker_entering, __ATOMIC_ACQUIRE)) {
    u64 now = time_ns();
    if (now >= enter_deadline) return;
    wake_event_wait(&g->entered_event, enter_deadline - now);
  }
  u64 record_deadline = time_ns() + 10'000'000'000ull;
  while (!__atomic_load_n(&g->worker_recorded, __ATOMIC_ACQUIRE)) {
    u64 now = time_ns();
    if (now >= record_deadline) break;
    wake_event_wait(&g->recorded_event, record_deadline - now);
  }
  __atomic_store_n(&g->recorded_during_write, __atomic_load_n(&g->worker_recorded, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
}

struct ProfileWriteGuard {
  ProfileWriteGate& gate;
  Thread* worker;
  bool done = false;
  void finish() {
    if (done) return;
    done = true;
    iw_test_profile_writing = nullptr;
    g_profile_write_gate = nullptr;
    __atomic_store_n(&gate.stage, 3u, __ATOMIC_RELEASE);
    wake_event_set(&gate.wake_worker);
    thread_join(worker);
    profile_reset();
  }
  ~ProfileWriteGuard() { finish(); }
};

}  // namespace

// Deterministic regression for the count/epoch race in profile_stats(): pauses the reader between
// reading ThreadLog::count and ThreadLog::epoch while a worker starts the next profile round.
ISOLATED_TEST(profile_stats_epoch_reset_race) {
  ProfileEpochRaceGate gate;
  Thread* worker = thread_start(
      [&] {
        while (__atomic_load_n(&gate.stage, __ATOMIC_ACQUIRE) < 1u) {
          wake_event_wait(&gate.wake_worker, 50'000'000ull);
        }
        if (__atomic_load_n(&gate.stage, __ATOMIC_ACQUIRE) == 1u) {
          for (u64 i = 0; i < ProfileEpochRaceGate::kStaleEvents; i++) {
            profile_counter("stale-stats", (f64)i);
          }
          __atomic_store_n(&gate.stale_done, 1u, __ATOMIC_RELEASE);
          wake_event_set(&gate.stale_event);
        }
        while (__atomic_load_n(&gate.stage, __ATOMIC_ACQUIRE) < 2u) {
          wake_event_wait(&gate.wake_worker, 50'000'000ull);
        }
        if (__atomic_load_n(&gate.stage, __ATOMIC_ACQUIRE) == 2u) {
          __atomic_store_n(&gate.worker_entering, 1u, __ATOMIC_RELEASE);
          wake_event_set(&gate.entered_event);
          profile_counter("fresh-stats", 1.0);
          __atomic_store_n(&gate.worker_recorded, 1u, __ATOMIC_RELEASE);
          wake_event_set(&gate.recorded_event);
        }
      },
      "prof-stats-race");
  ProfileEpochRaceGuard guard{gate, worker};

  REQUIRE(profile_begin());
  __atomic_store_n(&gate.stage, 1u, __ATOMIC_RELEASE);
  wake_event_set(&gate.wake_worker);
  while (!__atomic_load_n(&gate.stale_done, __ATOMIC_ACQUIRE)) {
    wake_event_wait(&gate.stale_event, 50'000'000ull);
  }
  profile_end();
  REQUIRE_EQ(profile_stats().events, ProfileEpochRaceGate::kStaleEvents);

  REQUIRE(profile_begin());
  g_profile_epoch_gate = &gate;
  iw_test_profile_after_count = profile_after_count_hook;
  ProfileStats during = profile_stats();
  iw_test_profile_after_count = nullptr;
  g_profile_epoch_gate = nullptr;

  REQUIRE_EQ(__atomic_load_n(&gate.hook_fired, __ATOMIC_ACQUIRE), 1u);
  while (!__atomic_load_n(&gate.worker_recorded, __ATOMIC_ACQUIRE)) {
    wake_event_wait(&gate.recorded_event, 50'000'000ull);
  }
  EXPECTF(during.events <= 1u, "stale count paired with new epoch: got %llu events", (unsigned long long)during.events);
  profile_end();
  ProfileStats after = profile_stats();
  EXPECT_EQ(after.events, 1u);
  EXPECT_EQ(after.threads, 1u);
  guard.finish();
}

// Deterministic regression for the count/epoch race in profile_write_chrome(): pauses the exporter
// between reading ThreadLog::count and ThreadLog::epoch while a worker resets the arena for the
// next round (use-after-poison under ASan, stale event export in Release without the lock fix).
ISOLATED_TEST(profile_write_chrome_epoch_reset_race) {
  ProfileTempFile trace("profile-epoch-race");
  REQUIRE(trace.path.len());
  ProfileEpochRaceGate gate;
  Thread* worker = thread_start(
      [&] {
        while (__atomic_load_n(&gate.stage, __ATOMIC_ACQUIRE) < 1u) {
          wake_event_wait(&gate.wake_worker, 50'000'000ull);
        }
        if (__atomic_load_n(&gate.stage, __ATOMIC_ACQUIRE) == 1u) {
          for (u64 i = 0; i < ProfileEpochRaceGate::kStaleEvents; i++) {
            profile_counter("stale-write", (f64)i);
          }
          __atomic_store_n(&gate.stale_done, 1u, __ATOMIC_RELEASE);
          wake_event_set(&gate.stale_event);
        }
        while (__atomic_load_n(&gate.stage, __ATOMIC_ACQUIRE) < 2u) {
          wake_event_wait(&gate.wake_worker, 50'000'000ull);
        }
        if (__atomic_load_n(&gate.stage, __ATOMIC_ACQUIRE) == 2u) {
          __atomic_store_n(&gate.worker_entering, 1u, __ATOMIC_RELEASE);
          wake_event_set(&gate.entered_event);
          profile_counter("fresh-write", 1.0);
          __atomic_store_n(&gate.worker_recorded, 1u, __ATOMIC_RELEASE);
          wake_event_set(&gate.recorded_event);
        }
      },
      "prof-write-race");
  ProfileEpochRaceGuard guard{gate, worker};

  REQUIRE(profile_begin());
  __atomic_store_n(&gate.stage, 1u, __ATOMIC_RELEASE);
  wake_event_set(&gate.wake_worker);
  while (!__atomic_load_n(&gate.stale_done, __ATOMIC_ACQUIRE)) {
    wake_event_wait(&gate.stale_event, 50'000'000ull);
  }
  profile_end();
  REQUIRE_EQ(profile_stats().events, ProfileEpochRaceGate::kStaleEvents);

  REQUIRE(profile_begin());
  g_profile_epoch_gate = &gate;
  iw_test_profile_after_count = profile_after_count_hook;
  bool wrote = profile_write_chrome(trace.path.str());
  iw_test_profile_after_count = nullptr;
  g_profile_epoch_gate = nullptr;

  REQUIRE(wrote);
  REQUIRE_EQ(__atomic_load_n(&gate.hook_fired, __ATOMIC_ACQUIRE), 1u);
  while (!__atomic_load_n(&gate.worker_recorded, __ATOMIC_ACQUIRE)) {
    wake_event_wait(&gate.recorded_event, 50'000'000ull);
  }
  Array<u8> raw;
  REQUIRE(file_read(trace.path.str(), &raw));
  Str json((const char*)raw.data, raw.len);
  EXPECT(find(json, Str("\"stale-write\"")) < 0);
  u32 counters = count_substr(json, Str("\"ph\":\"C\""));
  EXPECTF(counters <= 1u, "exported %u counter events across epoch reset", counters);

  profile_end();
  REQUIRE(profile_write_chrome(trace.path.str()));
  raw.clear();
  REQUIRE(file_read(trace.path.str(), &raw));
  Str after_json((const char*)raw.data, raw.len);
  EXPECT(find(after_json, Str("\"fresh-write\"")) >= 0);
  EXPECT(find(after_json, Str("\"stale-write\"")) < 0);
  EXPECT_EQ(count_substr(after_json, Str("\"ph\":\"C\"")), 1u);
  guard.finish();
  EXPECT_EQ(trace.remove_now(), 0);
}

// Exporting a trace must release ThreadLog::lock before formatting and writing [0, count), so a
// thread still recording can append (including committing new arena pages) and rename without
// stalling or mutating the snapshotted export.
ISOLATED_TEST(profile_write_chrome_does_not_block_recording) {
  ProfileTempFile trace("profile-write-nonblock");
  REQUIRE(trace.path.len());
  ProfileWriteGate gate;
  Thread* worker = thread_start(
      [&] {
        while (__atomic_load_n(&gate.stage, __ATOMIC_ACQUIRE) < 1u) {
          wake_event_wait(&gate.wake_worker, 50'000'000ull);
        }
        if (__atomic_load_n(&gate.stage, __ATOMIC_ACQUIRE) == 1u) {
          profile_thread_name("worker-before-write");
          for (u64 i = 0; i < ProfileWriteGate::kBeforeEvents; i++) {
            profile_counter("before-write", (f64)i);
          }
          __atomic_store_n(&gate.before_done, 1u, __ATOMIC_RELEASE);
          wake_event_set(&gate.before_event);
        }
        while (__atomic_load_n(&gate.stage, __ATOMIC_ACQUIRE) < 2u) {
          wake_event_wait(&gate.wake_worker, 50'000'000ull);
        }
        if (__atomic_load_n(&gate.stage, __ATOMIC_ACQUIRE) == 2u) {
          __atomic_store_n(&gate.worker_entering, 1u, __ATOMIC_RELEASE);
          wake_event_set(&gate.entered_event);
          for (u64 i = 0; i < ProfileWriteGate::kDuringEvents; i++) {
            profile_counter("during-write", (f64)i);
          }
          profile_thread_name("renamed-during-write");
          __atomic_store_n(&gate.worker_recorded, 1u, __ATOMIC_RELEASE);
          wake_event_set(&gate.recorded_event);
        }
      },
      "prof-nonblock");
  ProfileWriteGuard guard{gate, worker};

  REQUIRE(profile_begin());
  __atomic_store_n(&gate.stage, 1u, __ATOMIC_RELEASE);
  wake_event_set(&gate.wake_worker);
  while (!__atomic_load_n(&gate.before_done, __ATOMIC_ACQUIRE)) {
    wake_event_wait(&gate.before_event, 50'000'000ull);
  }
  REQUIRE_EQ(profile_stats().events, ProfileWriteGate::kBeforeEvents);

  g_profile_write_gate = &gate;
  iw_test_profile_writing = profile_writing_hook;
  bool wrote = profile_write_chrome(trace.path.str());
  iw_test_profile_writing = nullptr;
  g_profile_write_gate = nullptr;

  REQUIRE(wrote);
  REQUIRE_EQ(__atomic_load_n(&gate.hook_fired, __ATOMIC_ACQUIRE), 1u);
  while (!__atomic_load_n(&gate.worker_recorded, __ATOMIC_ACQUIRE)) {
    wake_event_wait(&gate.recorded_event, 50'000'000ull);
  }
  EXPECT_EQ(__atomic_load_n(&gate.recorded_during_write, __ATOMIC_ACQUIRE), 1u);

  Array<u8> raw;
  REQUIRE(file_read(trace.path.str(), &raw));
  Str json((const char*)raw.data, raw.len);
  EXPECT(find(json, Str("\"worker-before-write\"")) >= 0);
  EXPECT(find(json, Str("\"renamed-during-write\"")) < 0);
  EXPECT(find(json, Str("\"before-write\"")) >= 0);
  EXPECT(find(json, Str("\"during-write\"")) < 0);
  EXPECT_EQ(count_substr(json, Str("\"ph\":\"C\"")), ProfileWriteGate::kBeforeEvents);

  profile_end();
  ProfileStats after = profile_stats();
  EXPECT_EQ(after.events, ProfileWriteGate::kBeforeEvents + ProfileWriteGate::kDuringEvents);
  EXPECT_EQ(after.threads, 1u);
  guard.finish();
  EXPECT_EQ(trace.remove_now(), 0);
}

ISOLATED_TEST(profile_concurrent_record_stats_and_write) {
  ProfileTempFile trace("profile-concurrent");
  REQUIRE(trace.path.len());

  test::ThreadFlag stop;
  u32 ready = 0;
  u32 round_id = 0;
  auto worker = [&] {
    __atomic_add_fetch(&ready, 1u, __ATOMIC_RELEASE);
    u32 seen = 0;
    while (!stop) {
      u32 cur = __atomic_load_n(&round_id, __ATOMIC_ACQUIRE);
      if (cur == seen) continue;
      seen = cur;
      for (u32 i = 0; i < 64 && !stop; i++) {
        IW_ZONE("worker");
        profile_counter("step", (f64)i);
      }
      profile_thread_name((cur & 1u) ? "worker-a" : "worker-b");
    }
  };
  Thread* t0 = thread_start(worker, "prof-0");
  Thread* t1 = thread_start(worker, "prof-1");
  struct WorkerGuard {
    test::ThreadFlag& stop;
    Thread* t0;
    Thread* t1;
    bool joined = false;
    void join() {
      if (joined) return;
      joined = true;
      stop = true;
      thread_join(t0);
      thread_join(t1);
    }
    ~WorkerGuard() { join(); }
  } workers{stop, t0, t1};

  while (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) < 2) {
  }
  for (u32 round = 1; round <= 40; round++) {
    EXPECT(profile_begin());
    __atomic_store_n(&round_id, round, __ATOMIC_RELEASE);
    u64 prev_events = 0;
    for (u32 probe = 0; probe < 16; probe++) {
      IW_ZONE("main");
      ProfileStats s = profile_stats();
      // Main itself emits 1 event on probe 0 and 2 events (end + begin) before each later probe;
      // within an active epoch no thread's event count may drop.
      u64 min_events = probe == 0 ? 1u : prev_events + 2u;
      EXPECTF(s.events >= min_events, "round %u probe %u: events %llu < %llu", round, probe, (unsigned long long)s.events,
              (unsigned long long)min_events);
      EXPECTF(s.threads >= 1u && s.threads <= 3u, "round %u probe %u: threads %u", round, probe, s.threads);
      prev_events = s.events;
    }
    EXPECT(profile_write_chrome(trace.path.str()));
    profile_end();
    ProfileStats at_end = profile_stats();
    EXPECTF(at_end.events >= prev_events + 1u, "round %u: end events %llu < %llu", round, (unsigned long long)at_end.events,
            (unsigned long long)(prev_events + 1u));
    if (round == 40) {
      Array<u8> raw;
      REQUIRE(file_read(trace.path.str(), &raw));
      Str json((const char*)raw.data, raw.len);
      EXPECT(starts_with(json, Str("{\"displayTimeUnit\":\"ns\",\"traceEvents\":[\n")));
      EXPECT(ends_with(json, Str("\n]}\n")));
      EXPECT(find(json, Str("\"name\":\"main\"")) >= 0);
    }
    profile_reset();
    ProfileStats after_reset = profile_stats();
    EXPECT_EQ(after_reset.events, 0u);
    EXPECT_EQ(after_reset.threads, 0u);
  }
  workers.join();
  EXPECT_EQ(trace.remove_now(), 0);
  // Direct zone begin while profiling is off must not pollute a reset epoch.
  profile_reset();
  profile_zone_begin("off");
  EXPECT_EQ(profile_stats().events, 0u);
}

}  // namespace iw::test_base
