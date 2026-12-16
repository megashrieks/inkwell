// Process memory from the inside (perf/memory.h).
#include "perf/memory.h"
#include "perf/sort.h"

#include <stdio.h>
#include <stdlib.h>

#if IW_OS_WINDOWS
#include <windows.h>
#else
#include <errno.h>
#include <pthread.h>
#include <time.h>
#if IW_OS_MACOS
#include <mach/mach.h>
#endif
#endif

namespace iw::perf {

const char* mem_kind_name(MemKind k) {
  switch (k) {
    case MemKind::Image: return "images (DLL/EXE pages written)";
    case MemKind::Mapped: return "file mappings";
    case MemKind::OurHeap: return "our heap (heap_alloc)";
    case MemKind::ProcessHeap: return "process heap (C runtime, drivers, system DLLs)";
    case MemKind::OtherHeap: return "other heaps (drivers, system DLLs)";
    case MemKind::Arena: return "our arenas";
    case MemKind::Labeled: return "named buffers";
    case MemKind::Stack: return "thread stacks";
    case MemKind::Other: return "other private (driver pools, VirtualAlloc)";
    case MemKind::Count: break;
  }
  return "?";
}

#if IW_OS_WINDOWS

namespace procmem_detail {

struct Range {
  u64 lo, hi;
  MemKind kind;
  const char* name;
  u64 size;  // labels: the buffer's size
};

// PROCESS_MEMORY_COUNTERS_EX2 (Windows 10 1809): private working set and commit.
struct CountersEx2 {
  DWORD cb, PageFaultCount;
  SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage, QuotaPeakNonPagedPoolUsage,
      QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage, PrivateUsage, PrivateWorkingSetSize, SharedCommitUsage;
};

// PSAPI_WORKING_SET_EX_INFORMATION (psapi.h): bit 0 of attrs: resident, bit 15: shared.
struct WsEx {
  void* address;
  ULONG_PTR attrs;
};

using GetInfoFn = BOOL(WINAPI*)(HANDLE, void*, DWORD);
using QueryWsFn = BOOL(WINAPI*)(HANDLE, void*, DWORD);
using MappedNameFn = DWORD(WINAPI*)(HANDLE, void*, char*, DWORD);

GetInfoFn get_info() {
  static GetInfoFn f = (GetInfoFn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetProcessMemoryInfo");
  return f;
}

// The kind of an allocation: the ranges first (heaps, arenas, labels), then its own attributes.
// A label names the allocation only when its buffer is at least half of it.
const Range* range_of(const Array<Range>& ranges, u64 base, u64 end, u64 committed) {
  const Range* best = nullptr;
  for (const Range& r : ranges) {
    if (!(base < r.hi && end > r.lo)) continue;
    if (r.kind == MemKind::Labeled && r.size * 2 < committed) continue;
    if (!best || (u32)r.kind > (u32)best->kind) best = &r;  // labels win
  }
  return best;
}

// Collects heap spans without allocating from any Windows heap while HeapLock is held.
struct RawSpans {
  struct Span {
    u64 lo, hi;
  };
  Span inline_buf[256];
  Span* data = inline_buf;
  u32 len = 0;
  u32 cap = IW_COUNT(inline_buf);
  bool vm = false;

  ~RawSpans() {
    if (vm) VirtualFree(data, 0, MEM_RELEASE);
  }
  void push(u64 lo, u64 hi) {
    if (len == cap) {
      u32 next_cap = cap * 2;
      Span* next = (Span*)VirtualAlloc(nullptr, (usize)next_cap * sizeof(Span), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
      if (!next) return;
      memcpy(next, data, (usize)len * sizeof(Span));
      if (vm) VirtualFree(data, 0, MEM_RELEASE);
      data = next;
      cap = next_cap;
      vm = true;
    }
    u32 n = len;
    data[n] = {lo, hi};
    len = n + 1;
  }
};

}  // namespace procmem_detail

MemoryTotals memory_totals() {
  using namespace procmem_detail;
  MemoryTotals t;
  CountersEx2 c = {};
  c.cb = sizeof c;
  if (GetInfoFn f = get_info(); f && f(GetCurrentProcess(), &c, sizeof c)) {
    t.private_resident = c.PrivateWorkingSetSize;
    t.commit = c.PrivateUsage;
  }
  return t;
}

void process_memory(ProcessMemory* out, Slice<const MemLabel> labels, u32 top) {
  using namespace procmem_detail;
  u64 t0 = time_ns();
  out->private_resident = out->shared_resident = out->commit = 0;
  for (u32 k = 0; k < (u32)MemKind::Count; k++) out->kind_resident[k] = out->kind_committed[k] = 0;
  out->top.clear();
  HANDLE proc = GetCurrentProcess();
  static QueryWsFn query_ws = (QueryWsFn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32QueryWorkingSetEx");
  static MappedNameFn mapped_name =
      (MappedNameFn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetMappedFileNameA");
  // Heaps: their regions and big blocks (which get regions of their own).
  Array<Range> ranges;
  HANDLE heaps[256];
  DWORD nh = GetProcessHeaps(IW_COUNT(heaps), heaps);
  HANDLE crt = GetProcessHeap(), ours = (HANDLE)heap_os_handle();  // the UCRT allocates from the process heap
  RawSpans spans;
  for (DWORD i = 0; i < min<DWORD>(nh, IW_COUNT(heaps)); i++) {
    MemKind kind = heaps[i] == ours ? MemKind::OurHeap : heaps[i] == crt ? MemKind::ProcessHeap : MemKind::OtherHeap;
    spans.len = 0;
    if (!HeapLock(heaps[i])) continue;
    PROCESS_HEAP_ENTRY e = {};
    while (HeapWalk(heaps[i], &e)) {
      u64 p = (u64)(uintptr_t)e.lpData;
      if (e.wFlags & PROCESS_HEAP_REGION) spans.push(p, p + e.cbData);
      else if ((e.wFlags & PROCESS_HEAP_ENTRY_BUSY) && e.cbData >= 256 * 1024) spans.push(p, p + e.cbData);
    }
    HeapUnlock(heaps[i]);
    for (u32 j = 0; j < spans.len; j++) ranges.push({spans.data[j].lo, spans.data[j].hi, kind, "", 0});
  }
  const void* arenas[1024];
  u32 na = arena_bases(arenas, IW_COUNT(arenas));
  for (u32 i = 0; i < na; i++) ranges.push({(u64)(uintptr_t)arenas[i], (u64)(uintptr_t)arenas[i] + 1, MemKind::Arena, "", 0});
  for (const MemLabel& l : labels) {
    if (!l.p) continue;
    u64 at = (u64)(uintptr_t)l.p;
    ranges.push({at, at + max<u64>(l.size, 1), MemKind::Labeled, l.name, l.size});
  }
  // The walk, one allocation (AllocationBase) at a time.
  constexpr u32 kBatch = 4096;
  WsEx* ws = (WsEx*)heap_alloc(sizeof(WsEx) * kBatch);
  u8* addr = nullptr;
  MEMORY_BASIC_INFORMATION mbi;
  MemRegion cur;
  bool have = false, guard = false;
  u64 cur_end = 0;
  auto flush = [&] {
    if (!have) return;
    if (guard && cur.kind == MemKind::Other) cur.kind = MemKind::Stack;
    const Range* r =
        cur.kind == MemKind::Image || cur.kind == MemKind::Mapped ? nullptr : range_of(ranges, cur.base, cur_end, cur.committed);
    if (r) {
      cur.kind = r->kind;
      if (r->name[0]) cur.name = r->name;
    }
    out->kind_resident[(u32)cur.kind] += cur.resident;
    out->kind_committed[(u32)cur.kind] += cur.committed;
    out->private_resident += cur.resident;
    out->top.push(cur);
    have = false;
  };
  while (VirtualQuery(addr, &mbi, sizeof mbi)) {
    u64 b = (u64)(uintptr_t)mbi.BaseAddress, size = mbi.RegionSize;
    if (mbi.State == MEM_COMMIT) {
      u64 ab = (u64)(uintptr_t)mbi.AllocationBase;
      if (!have || cur.base != ab) {
        flush();
        cur = {};
        cur.base = ab;
        cur.kind = mbi.Type == MEM_IMAGE ? MemKind::Image : mbi.Type == MEM_MAPPED ? MemKind::Mapped : MemKind::Other;
        cur.name = "";
        guard = false;
        have = true;
      }
      cur_end = b + size;
      // Commit charge: private pages, and an image's writable (copy-on-write) pages.
      constexpr DWORD kWritable = PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY | PAGE_READWRITE | PAGE_EXECUTE_READWRITE;
      if (mbi.Type == MEM_PRIVATE || (mbi.Type == MEM_IMAGE && (mbi.Protect & kWritable))) cur.committed += size;
      if (mbi.Protect & PAGE_GUARD) guard = true;
      // Which pages are resident, and private.
      u64 pages = size / 4096;
      for (u64 p = 0; p < pages && query_ws; p += kBatch) {
        u32 n = (u32)min<u64>(kBatch, pages - p);
        for (u32 i = 0; i < n; i++) ws[i].address = (void*)(uintptr_t)(b + (p + i) * 4096);
        if (!query_ws(proc, ws, n * (DWORD)sizeof(WsEx))) continue;
        for (u32 i = 0; i < n; i++) {
          if (!(ws[i].attrs & 1)) continue;
          if (ws[i].attrs >> 15 & 1) out->shared_resident += 4096;
          else cur.resident += 4096;
        }
      }
    }
    u8* next = (u8*)(uintptr_t)(b + size);
    if (next <= addr) break;
    addr = next;
  }
  flush();
  heap_free(ws);
  // The largest regions, with the names of their files.
  sort(out->top.data, out->top.len, [](const MemRegion& a, const MemRegion& b) { return a.resident > b.resident; });
  if (out->top.len > top) out->top.resize(top);
  out->names.clear();
  out->names.buf.reserve(out->top.len * 64 + 1);  // stable storage: names point into it
  for (MemRegion& r : out->top) {
    if ((r.kind != MemKind::Image && r.kind != MemKind::Mapped) || !mapped_name) continue;
    char path[512];
    DWORD n = mapped_name(proc, (void*)(uintptr_t)r.base, path, sizeof path);
    Str s(path, n);
    for (usize i = s.len(); i-- > 0;)
      if (s.ptr[i] == '\\') {
        s = sub(s, i + 1);
        break;
      }
    usize at = out->names.len();
    if (at + s.len() + 1 >= out->names.buf.cap) continue;
    out->names.append(s);
    out->names.append(Str("\0", 1));
    r.name = out->names.buf.data + at;
  }
  out->commit = memory_totals().commit;
  out->walk_ms = ms_since(t0);
}

void sleep_ms(u32 ms) { Sleep(ms); }

#else

void sleep_ms(u32 ms) {
  timespec ts = {(time_t)(ms / 1000), (long)(ms % 1000) * 1000000L};
  while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
  }
}

MemoryTotals memory_totals() {
  MemoryTotals t;
#if IW_OS_MACOS
  task_vm_info_data_t info;
  mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &n) == KERN_SUCCESS) {
    t.private_resident = info.phys_footprint;  // what Activity Monitor shows
    t.commit = info.internal + info.compressed;
  }
#else
  // Private pages resident (smaps_rollup), and the anonymous memory the process mapped (VmData).
  FILE* f = fopen("/proc/self/smaps_rollup", "rb");
  if (f) {
    char line[256];
    while (fgets(line, sizeof line, f)) {
      unsigned long long kb = 0;
      if (sscanf(line, "Private_Clean: %llu kB", &kb) == 1 || sscanf(line, "Private_Dirty: %llu kB", &kb) == 1)
        t.private_resident += kb * 1024;
    }
    fclose(f);
  }
  f = fopen("/proc/self/status", "rb");
  if (f) {
    char line[256];
    while (fgets(line, sizeof line, f)) {
      unsigned long long kb = 0;
      if (sscanf(line, "VmData: %llu kB", &kb) == 1) t.commit = kb * 1024;
    }
    fclose(f);
  }
#endif
  return t;
}

void process_memory(ProcessMemory* out, Slice<const MemLabel>, u32) {
  u64 t0 = time_ns();
  MemoryTotals t = memory_totals();
  out->private_resident = t.private_resident;
  out->commit = t.commit;
  out->top.clear();
  for (u32 k = 0; k < (u32)MemKind::Count; k++) out->kind_resident[k] = out->kind_committed[k] = 0;
  out->kind_resident[(u32)MemKind::Other] = t.private_resident;
  out->walk_ms = ms_since(t0);
}

#endif

namespace procmem_detail {

struct SnapRegion {
  u64 base, committed, resident;
  MemKind kind;
  char name[27];
};

struct Snapshot {
  char name[40];
  u64 time, thread;
  u64 private_resident, commit, ours;
  u64 kind_resident[(u32)MemKind::Count];
  SnapRegion* regions;
  u32 count;
};

Snapshot g_snaps[48];
u32 g_snap_count = 0;
#if IW_OS_WINDOWS
SRWLOCK g_snap_lock = SRWLOCK_INIT;
#else
// Statically initialized and never destroyed: holds no kernel resources.
pthread_mutex_t g_snap_lock = PTHREAD_MUTEX_INITIALIZER;
#endif
thread_local u8 g_thread_tag;  // its address tells the threads apart

struct SnapLock {
  SnapLock() {
#if IW_OS_WINDOWS
    AcquireSRWLockExclusive(&g_snap_lock);
#else
    pthread_mutex_lock(&g_snap_lock);
#endif
  }
  ~SnapLock() {
#if IW_OS_WINDOWS
    ReleaseSRWLockExclusive(&g_snap_lock);
#else
    pthread_mutex_unlock(&g_snap_lock);
#endif
  }
  SnapLock(const SnapLock&) = delete;
  SnapLock& operator=(const SnapLock&) = delete;
};

const char* kind_short(MemKind k) {
  switch (k) {
    case MemKind::Image: return "image";
    case MemKind::Mapped: return "mapped";
    case MemKind::OurHeap: return "our heap";
    case MemKind::ProcessHeap: return "proc heap";
    case MemKind::OtherHeap: return "other heap";
    case MemKind::Arena: return "arena";
    case MemKind::Labeled: return "ours";
    case MemKind::Stack: return "stack";
    default: return "other";
  }
}

}  // namespace procmem_detail

void mem_checkpoint(Str name) {
  using namespace procmem_detail;
  SnapLock lock;
  if (g_snap_count < IW_COUNT(g_snaps)) {
    ProcessMemory* pm = heap_new<ProcessMemory>();
    process_memory(pm, {}, ~0u);
    Snapshot& s = g_snaps[g_snap_count++];
    s = {};
    usize n = min<usize>(name.len(), sizeof s.name - 1);
    if (n) memcpy(s.name, name.ptr, n);
    s.time = time_ns();
    s.thread = (u64)(uintptr_t)&g_thread_tag;
    s.private_resident = pm->private_resident;
    s.commit = pm->commit;
    s.ours = heap_use().live + arena_committed_bytes();
    for (u32 k = 0; k < (u32)MemKind::Count; k++) s.kind_resident[k] = pm->kind_resident[k];
    u32 keep = 0;
    for (const MemRegion& r : pm->top) keep += r.resident >= 65536 || r.committed >= 65536;
    s.regions = (SnapRegion*)heap_alloc(sizeof(SnapRegion) * max(keep, 1u));
    for (const MemRegion& r : pm->top) {
      if (r.resident < 65536 && r.committed < 65536) continue;
      SnapRegion& o = s.regions[s.count++];
      o = {r.base, r.committed, r.resident, r.kind, {}};
      usize len = min<usize>(strlen(r.name), sizeof o.name - 1);
      memcpy(o.name, r.name, len);
    }
    heap_delete(pm);
  }
}

void mem_checkpoints_clear() {
  using namespace procmem_detail;
  SnapLock lock;
  for (u32 i = 0; i < g_snap_count; i++) {
    heap_free(g_snaps[i].regions);
    g_snaps[i].regions = nullptr;
    g_snaps[i].count = 0;
  }
  g_snap_count = 0;
}

void mem_checkpoints_report(String* out, u64 min_bytes) {
  using namespace procmem_detail;
  SnapLock lock;
  if (!g_snap_count) return;
  auto mb = [](i64 b) { return (f64)b / (1024.0 * 1024.0); };
  u64 main_thread = g_snaps[0].thread, t0 = g_snaps[0].time;
  out->append("Checkpoints: what each step added (MB; private resident, commit, ours = our heap + arenas), by kind,\n"
              "and the regions of at least ");
  out->appendf("%.2f MB that appeared (+), grew, shrank or went away (-) since the previous checkpoint\n", mb((i64)min_bytes));
  out->append("  step                                  ms   private   commit     ours  |  images  our heap  proc heap  "
              "other heaps  arenas  stacks  other\n");
  for (u32 i = 0; i < g_snap_count; i++) {
    const Snapshot& s = g_snaps[i];
    const Snapshot* p = i ? &g_snaps[i - 1] : nullptr;
    auto d = [&](u64 now, u64 before) { return mb((i64)now - (i64)before); };
    auto dk = [&](MemKind k) { return d(s.kind_resident[(u32)k], p ? p->kind_resident[(u32)k] : 0); };
    out->appendf("  %-26s%s %8.1f %+9.2f %+8.2f %+8.2f  | %+7.2f %+9.2f %+10.2f %+12.2f %+7.2f %+7.2f %+6.2f\n", s.name,
                 s.thread == main_thread ? "        " : " (worker)", (f64)(s.time - t0) * 1e-6,
                 d(s.private_resident, p ? p->private_resident : 0), d(s.commit, p ? p->commit : 0), d(s.ours, p ? p->ours : 0),
                 dk(MemKind::Image), dk(MemKind::OurHeap), dk(MemKind::ProcessHeap), dk(MemKind::OtherHeap), dk(MemKind::Arena),
                 dk(MemKind::Stack), dk(MemKind::Other));
    if (!p) continue;
    // Regions that changed: matched by base address.
    for (u32 a = 0; a < s.count; a++) {
      const SnapRegion& r = s.regions[a];
      const SnapRegion* old = nullptr;
      for (u32 b = 0; b < p->count && !old; b++)
        if (p->regions[b].base == r.base) old = &p->regions[b];
      i64 dr = (i64)r.resident - (i64)(old ? old->resident : 0), dc = (i64)r.committed - (i64)(old ? old->committed : 0);
      if ((u64)(dr < 0 ? -dr : dr) < min_bytes && (u64)(dc < 0 ? -dc : dc) < min_bytes) continue;
      out->appendf("      %s %+8.2f MB resident %+8.2f MB committed  0x%012llx  %-10s %s (now %.2f MB)\n", old ? " " : "+",
                   mb(dr), mb(dc), (unsigned long long)r.base, kind_short(r.kind), r.name, mb((i64)r.resident));
    }
    for (u32 b = 0; b < p->count; b++) {
      const SnapRegion& r = p->regions[b];
      bool kept = false;
      for (u32 a = 0; a < s.count && !kept; a++) kept = s.regions[a].base == r.base;
      if (kept || (r.resident < min_bytes && r.committed < min_bytes)) continue;
      out->appendf("      - %+8.2f MB resident %+8.2f MB committed  0x%012llx  %-10s %s\n", -mb((i64)r.resident),
                   -mb((i64)r.committed), (unsigned long long)r.base, kind_short(r.kind), r.name);
    }
  }
  const Snapshot& last = g_snaps[g_snap_count - 1];
  out->appendf("  at the last checkpoint: %.2f MB private resident, %.2f MB commit, %.2f MB ours\n\n", mb((i64)last.private_resident),
               mb((i64)last.commit), mb((i64)last.ours));
}

void process_memory_report(const ProcessMemory& m, String* out) {
  auto mb = [](u64 b) { return (f64)b / (1024.0 * 1024.0); };
  out->appendf("Process: %.2f MB private resident (Task Manager \"Memory\"), %.2f MB commit, %.2f MB shared resident "
               "(walk %.1f ms)\n",
               mb(m.private_resident), mb(m.commit), mb(m.shared_resident), m.walk_ms);
  for (u32 k = 0; k < (u32)MemKind::Count; k++) {
    if (!m.kind_resident[k] && !m.kind_committed[k]) continue;
    out->appendf("  %-48s %8.2f MB resident %8.2f MB committed\n", mem_kind_name((MemKind)k), mb(m.kind_resident[k]),
                 mb(m.kind_committed[k]));
  }
  if (m.top.len) out->append("  largest regions (private resident, committed, kind, name):\n");
  for (const MemRegion& r : m.top)
    out->appendf("    %8.2f MB %8.2f MB  0x%012llx  %-12s %s\n", mb(r.resident), mb(r.committed), (unsigned long long)r.base,
                 procmem_detail::kind_short(r.kind), r.name);
}

}  // namespace iw::perf
