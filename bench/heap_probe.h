#pragma once
#include "harness.h"

namespace iw::bench {
// Calling-thread high-water mark of live requested bytes allocated in the probe, not cumulative
// traffic or process memory. A realloc replaces its old request; setup blocks are not charged
// until resized. Run one separate, untimed iteration so bookkeeping never enters the timer.
struct HeapProbe {
  struct Sample { u64 allocs = 0, peak = 0; };
  HashMap<void*, usize> requests;
  u64 live = 0;
  Sample measured;
  inline static thread_local HeapProbe* active = nullptr;

  void acquire(void* p, usize n) {
    active = nullptr;  // the shadow table's allocations are not workload
    requests.set(p, n);
    active = this;
    live += n;
    ++measured.allocs;
    measured.peak = max(measured.peak, live);
  }
  void release(void* p) {
    if (const usize* n = requests.find(p)) {
      live -= *n;
      requests.remove(p);
    }
  }
  template<typename F> static Sample sample(F&& fn) {
    HeapProbe probe;
    IW_CHECK(!active);
    active = &probe;
    fn();
    active = nullptr;
    return probe.measured;
  }
  template<typename F> static void measure(Bench& b, F&& fn) {
    auto result = sample(fn);
    b.metric("heap_allocs", (f64)result.allocs);
    b.metric("peak_heap_bytes", (f64)result.peak, "B");
  }
};
}  // namespace iw::bench

#define IW_HEAP_ACQUIRE(p, n) do { if (auto* probe = ::iw::bench::HeapProbe::active) probe->acquire(p, n); } while (0)
#define IW_HEAP_RELEASE(p) do { if (auto* probe = ::iw::bench::HeapProbe::active) probe->release(p); } while (0)
