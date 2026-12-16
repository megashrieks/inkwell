#pragma once
// Process memory from the inside: the address space walked region by region (Windows: VirtualQuery,
// and QueryWorkingSetEx for which pages are resident and private), split by what holds the pages:
// DLL images, file mappings, our heap (heap_alloc: base/memory.h), the process heap (the C
// runtime's malloc, GPU drivers, system DLLs), other heaps, our arenas, the buffers the caller
// names (labels), thread stacks and the rest (driver pools and other VirtualAlloc'd memory).
// Totals match Task Manager: "Memory" is private_resident, "Commit size" is commit.
//
//   perf::ProcessMemory m;
//   perf::process_memory(&m, labels);  // a few ms (the heaps are walked)
//   String s;
//   perf::process_memory_report(m, &s);
//
// Linux: totals from /proc/self/smaps_rollup and /proc/self/status (no split); macOS: task_info.
#include "base/base.h"

namespace iw::perf {

// A buffer to recognize in the walk: the region holding p is reported under name when the buffer
// is at least half of it (a small heap block shares its region with other allocations).
struct MemLabel {
  const void* p = nullptr;
  u64 size = 0;
  const char* name = "";
};

enum class MemKind : u8 { Image, Mapped, OurHeap, ProcessHeap, OtherHeap, Arena, Labeled, Stack, Other, Count };
const char* mem_kind_name(MemKind k);

struct MemRegion {
  u64 base = 0;
  u64 committed = 0;
  u64 resident = 0;  // private resident bytes
  MemKind kind = MemKind::Other;
  const char* name = "";  // label, or the image or mapped file's name (kept in ProcessMemory)
};

struct ProcessMemory {
  u64 private_resident = 0;  // private pages in the working set: Task Manager's "Memory"
  u64 shared_resident = 0;
  u64 commit = 0;            // private committed bytes: Task Manager's "Commit size"
  u64 kind_resident[(u32)MemKind::Count] = {};
  u64 kind_committed[(u32)MemKind::Count] = {};
  Array<MemRegion> top;      // the largest regions by private resident bytes
  String names;              // storage of the image and file names
  f64 walk_ms = 0;
};

// Walks the address space. top: how many of the largest regions to keep.
void process_memory(ProcessMemory* out, Slice<const MemLabel> labels = {}, u32 top = 12);
void process_memory_report(const ProcessMemory& m, String* out);

// The cheap totals (no walk): for a live display. Windows: private working set and commit.
struct MemoryTotals {
  u64 private_resident = 0;
  u64 commit = 0;
};
MemoryTotals memory_totals();

// Checkpoints attribute memory to the steps between them (startup phases, driver calls): each one
// walks the address space and keeps the totals, the per-kind sums, our own bytes (heap_use().live
// plus arena_committed_bytes) and the regions of 64 KB or more. Safe from any thread (a GPU
// device created on a worker checkpoints there); up to 48 are kept. Off the hot paths: a walk
// takes milliseconds.
void mem_checkpoint(Str name);
// What each step added: totals, ours, the kinds, then the regions that appeared, grew, shrank or
// went away by at least min_bytes (driver heaps show up as unnamed "other" or heap regions).
void mem_checkpoints_report(String* out, u64 min_bytes = 256 * 1024);
void mem_checkpoints_clear();

// Sleeps the calling thread (memory timelines: checkpoints a few seconds apart).
void sleep_ms(u32 ms);

}  // namespace iw::perf
