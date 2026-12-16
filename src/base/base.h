#pragma once
#include "base/core.h"
#include "base/memory.h"
#include "base/array.h"
#include "base/str.h"
#include "base/hash.h"
#include "base/fn.h"
#include "base/math.h"
#include "base/profile.h"

namespace iw {

// Read-only memory-mapped file. Pages load on first touch, so opening a large font is cheap.
struct FileMap {
  const u8* data = nullptr;
  usize size = 0;
};
bool file_map(Str path, FileMap* out);
void file_unmap(FileMap* f);
bool file_read(Str path, Array<u8>* out);
// Not atomic: a crash mid-write leaves a partial file (the persistence layer adds atomic replace).
bool file_write(Str path, const void* data, usize size);
// Creates folder path and the missing folders above it. True when it exists afterwards.
bool dir_create(Str path);

// UTF-16 to null-terminated UTF-8 (unpaired surrogates become U+FFFD), stopping at the first NUL.
Str utf16_to_utf8(Arena& a, const u16* s, usize n);

#if IW_OS_WINDOWS
// Null-terminated UTF-16 copy of s, allocated in a.
wchar_t* utf8_to_wide(Arena& a, Str s);
#endif

// OS thread running fn. name shows in debuggers and profilers.
struct Thread;
Thread* thread_start(Fn<void()> fn, const char* name);
// Optional work: if the OS cannot create the thread, returns null without running fn.
// For example: if (Thread* t = thread_try_start(work, "warmup")) thread_join(t);
[[nodiscard]] Thread* thread_try_start(Fn<void()> fn, const char* name);
// Waits for fn to return, then frees the thread.
void thread_join(Thread* t);
// Lets the thread run on without a join: it frees itself once fn returns (fn must not need
// anything of the caller's after that). For threads that end themselves, like a render thread
// destroyed from a message it sent and is waiting on.
void thread_detach(Thread* t);
// Logical processors the process can run on (at least 1).
u32 cpu_count();

// A lock for data that threads share (an SRW lock on Windows, a pthread mutex elsewhere), and a
// condition variable to sleep on under it. Construct before use (zeroed memory is not a valid
// mutex everywhere); a static one may live until the process exits.
struct Mutex {
  alignas(8) u8 os[64];
  Mutex();
  ~Mutex();
  Mutex(const Mutex&) = delete;
  Mutex& operator=(const Mutex&) = delete;
};
void mutex_lock(Mutex* m);
void mutex_unlock(Mutex* m);
struct CondVar {
  alignas(8) u8 os[48];
  CondVar();
  ~CondVar();
  CondVar(const CondVar&) = delete;
  CondVar& operator=(const CondVar&) = delete;
};
// Releases m (locked by the caller), sleeps until woken, locks m again. Wakeups may be spurious:
// wait in a loop that checks the condition.
void cond_wait(CondVar* c, Mutex* m);
// cond_wait for at most timeout_ns: false when the time ran out (m is locked again either way).
// For waits on another thread that must not hang the caller for good (a driver stuck in a call).
bool cond_wait_for(CondVar* c, Mutex* m, u64 timeout_ns);
void cond_wake_one(CondVar* c);
void cond_wake_all(CondVar* c);

// An auto-reset event a thread waits on while another thread may need it to answer a window
// message meanwhile: a render thread presenting to (or resizing) a window the waiting thread owns
// can send it one and block until it is answered. wake_event_set lets one wait through (the next
// one, if none is waiting).
struct WakeEvent {
#if IW_OS_WINDOWS
  void* handle;
  void* timer = nullptr;  // ends timed waits at their deadline (made by the first one)
#else
  Mutex mu;
  CondVar cv;
  bool set = false;
#endif
  WakeEvent();
  ~WakeEvent();
  WakeEvent(const WakeEvent&) = delete;
  WakeEvent& operator=(const WakeEvent&) = delete;
};
void wake_event_set(WakeEvent* e);
// Waits at most timeout_ns for the event. On Windows, messages another thread sends to this
// thread's windows are answered while it waits (their handlers run here, as they would inside any
// call that sends to a window); elsewhere a plain wait. False: the time ran out (at the deadline:
// a 2 ms wait takes 2 ms, not the 15.6 ms of the Windows scheduler's tick). True: set, or a
// message was answered: check what is waited for again.
bool wake_event_wait(WakeEvent* e, u64 timeout_ns);
// The calling thread runs the handler of a message another thread sent it and that thread waits
// for the answer (Windows: InSendMessageEx, not yet replied); always false elsewhere. A wait for
// that thread from here would deadlock it until the send times out.
bool in_sent_message();

// Holds m for the scope.
struct [[nodiscard]] MutexLock {
  Mutex& m;
  explicit MutexLock(Mutex& mu) : m(mu) { mutex_lock(&m); }
  ~MutexLock() { mutex_unlock(&m); }
  MutexLock(const MutexLock&) = delete;
  MutexLock& operator=(const MutexLock&) = delete;
};

// 64-bit PCG-style random generator (deterministic, for tests and demo content).
struct Rng {
  u64 state = 0x853c49e6748fea9bull;
  u32 next() {
    u64 s = state;
    state = s * 6364136223846793005ull + 1442695040888963407ull;
    u32 x = (u32)(((s >> 18) ^ s) >> 27);
    u32 r = (u32)(s >> 59);
    return (x >> r) | (x << ((32 - r) & 31));
  }
  // Uniform in [0, n).
  u32 below(u32 n) { return (u32)(((u64)next() * n) >> 32); }
  f32 unit() { return (f32)(next() >> 8) * (1.0f / 16777216.0f); }
  f32 range(f32 lo, f32 hi) { return lo + (hi - lo) * unit(); }
};

}  // namespace iw
