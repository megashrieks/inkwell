#pragma once
#include "base/base.h"

namespace iw {

// A synchronous parallel loop. threads caps participation, including the caller. Helpers grow
// with demand; if the OS refuses a thread, future runs use the capacity already obtained.
// Reuse from one owner and destroy to join. Never call run recursively on this pool.
//   ParkedPool pool({.threads = 4, .stack_reserve = 256 * 1024, .name = "image rows"});
//   pool.run(height, [&](u32 y) { draw_row(image, y); });  // references are safe until return
// Hand-written pool cost: one targeted wake per participating helper, one completion barrier,
// and one relaxed claim per additional index. The callable is borrowed, not erased per
// index. No queue, per-run allocation, polling or idle timer.
class ParkedPool {
 public:
  struct Options {
    u32 threads = 1;
    usize stack_reserve = 0;  // bytes per helper; zero keeps the platform default
    const char* name = nullptr;
    void (*init_worker)() = nullptr;  // once per helper, before it takes any jobs
    const char* diagnostic() const {
      return threads ? nullptr : "ParkedPool: threads includes the caller; use 1 for serial work";
    }
  };
  explicit ParkedPool(Options options);
  ~ParkedPool();
  ParkedPool(const ParkedPool&) = delete;
  ParkedPool& operator=(const ParkedPool&) = delete;

  template<typename F> void run(u32 count, const F& f) {
    u32 participants = min(count, limit_);
    if (participants > slots_.len + 1) participants = grow(participants);
    if (participants < 2) {
      for (u32 i = 0; i < count; ++i) f(i);
      return;
    }
    struct Job {
      const F& f;
      u32 count;
      u64 next;
    } job{f, count, participants};
    dispatch(participants - 1, &job, [](void* p, u32 first) {
      auto& j = *static_cast<Job*>(p);
      j.f(first);
      for (;;) {
        u64 i = __atomic_fetch_add(&j.next, 1u, __ATOMIC_RELAXED);
        if (i >= j.count) break;
        j.f((u32)i);
      }
    });
  }

 private:
  using Drain = void (*)(void*, u32);
  struct Signal {
    u32 value = 0;
#if !IW_OS_WINDOWS
    CondVar cv;
#endif
  };
  struct Slot {
    Thread* thread = nullptr;
    Signal ready;
  };
  u32 grow(u32 participants);
  void dispatch(u32 helpers, void* job, Drain drain);
  void worker(Slot* slot, u32 index);
  void wait(Signal& s, u32 expected);
  void wake(Signal& s);

  Array<Slot*> slots_;
  String name_;
  usize stack_reserve_;
  void (*init_worker_)();
  u32 limit_;
  Signal remaining_;
  void* job_ = nullptr;
  Drain drain_ = nullptr;
#if !IW_OS_WINDOWS
  Mutex lock_;
#endif
};

}  // namespace iw
