#pragma once
#include "base/hash.h"

#if IW_ASAN
extern "C" void __asan_poison_memory_region(void const volatile* addr, size_t size);
extern "C" void __asan_unpoison_memory_region(void const volatile* addr, size_t size);
#endif

namespace iw::ui { struct TextLayout; struct PositionedGlyphCache; }
namespace iw::text {
namespace internal {
// Idle recycled storage: garbage in debug builds and unreadable under ASan until it is handed out.
inline void spare_poison(void* p, usize n) {
  if (!p || !n) return;
#if IW_DEBUG
  memset(p, 0xA5, n);
#endif
#if IW_ASAN
  __asan_poison_memory_region(p, n);
#endif
}
inline void spare_unpoison(void* p, usize n) {
#if IW_ASAN
  if (p && n) __asan_unpoison_memory_region(p, n);
#else
  (void)p;
  (void)n;
#endif
}

// A document's detached small labels. Only the backing buffers survive, never layout
// results, font references or an element. Idle storage (including records) is capped.
struct LabelRecycler {
  struct Spare;
  Spare* first = nullptr;
  Spare* empty = nullptr;
  usize bytes = 0;
  LabelRecycler() = default;
  LabelRecycler(const LabelRecycler&) = delete;
  LabelRecycler& operator=(const LabelRecycler&) = delete;
  ~LabelRecycler();
  void clear();
  void detach_buffers(ui::TextLayout* t);
  void restore_buffers(ui::TextLayout* t, Str text);
};

// The text cells of virtual list rows that went, for the cells of rows that come (ui/row_pool_internal.h):
// text, line, ellipsis and shaping buffers and the positioned glyph cache, never layout results.
// A cell takes the newest record of its own text (its capacities), else the oldest record. At
// most cap records, empty ones included; none bigger than a menu label's budget.
struct RowRecycler {
  struct Record;
  Record* newest = nullptr;
  Record* oldest = nullptr;
  Record* shells = nullptr;  // records given back empty
  HashMap<u64, Record*> by_key;  // the newest record of each text
  u32 count = 0, idle = 0;  // records holding storage, shells
  usize bytes = 0;  // records and their storage
  RowRecycler() = default;
  RowRecycler(const RowRecycler&) = delete;
  RowRecycler& operator=(const RowRecycler&) = delete;
  ~RowRecycler();
  void detach(ui::TextLayout* t, u32 cap);
  void restore(ui::TextLayout* t, Str text);
  void trim(u32 cap);
  void clear();
  usize held() const;
};
}
}
