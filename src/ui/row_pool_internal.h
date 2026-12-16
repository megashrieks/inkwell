#pragma once
// Storage of the virtual list rows that leave the rendered range, for the rows that come. The
// column of a mounted list is registered (register_rows), and the slot of a grouped list's pinned
// header, a column of one row: their elements are flagged as they mount, and as they unmount they
// give back their text storage (text::internal::RowRecycler), cold blocks and plain scroll
// records. The flagged elements that mount take them. Each list may keep its rendered rows times
// the most blocks of each kind one of its rows gave back (a whole row, or the cells that went from
// a row that stays in one render round), and a grouped list one pinned header's, also while none
// is pinned; the last list frees them all.
#include "ui/transient_labels_internal.h"
#include "ui/paint.h"

namespace iw::ui::transient_detail {

enum : u32 { kRowText, kRowCold, kRowScroll, kRowBlocks };

// Free heap blocks of one size, linked through their first word.
struct BlockList {
  struct Free { Free* next; };
  usize size;
  Free* head = nullptr;
  u32 count = 0;
  explicit BlockList(usize n) : size(n) {}
  BlockList(const BlockList&) = delete;
  BlockList& operator=(const BlockList&) = delete;
  ~BlockList() { clear(); }
  void push(void* p) {
    text::internal::spare_poison((u8*)p + sizeof(Free), size - sizeof(Free));
    Free* f = (Free*)p;
    f->next = head;
    head = f;
    count++;
  }
  void* pop() {
    Free* f = head;
    head = f->next;
    count--;
    text::internal::spare_unpoison(f, size);
    return f;
  }
  void trim(u32 cap) {
    while (count > cap) heap_free(pop());
  }
  void clear() { trim(0); }
};

struct RowLease;

struct RowPool {
  text::internal::RowRecycler text;
  BlockList colds{sizeof(ElementCold)};
  BlockList scrolls{sizeof(ScrollPainted)};
  RowLease* leases = nullptr;
  RowLease* last = nullptr;  // the lease of the last row done
  const Element* notifying = nullptr;  // a flagged element in Document::on_destroy
  u32 caps[kRowBlocks] = {};
  u32 pending[kRowBlocks] = {};  // what the row going away gave back so far, refused blocks included
  // What the cells that went from a row that stays gave back in this render round (a grid's line
  // that a filter thins: its cards go, the line stays). The tree learns it as a row's at the end of
  // every round (flush_cells), before it frees any element: the pointers never outlive the row and
  // its column.
  const Element* cells_row = nullptr;
  const Element* cells_column = nullptr;
  u32 cells[kRowBlocks] = {};

  RowPool() = default;
  RowPool(const RowPool&) = delete;
  RowPool& operator=(const RowPool&) = delete;

  void offer_text(TextLayout* t) {
    pending[kRowText]++;
    text.detach(t, caps[kRowText]);
  }
  bool offer_scroll(ScrollPainted* p) {
    pending[kRowScroll]++;
    if (scrolls.count >= caps[kRowScroll]) return false;
    scrolls.push(p);
    return true;
  }
  // Counted in pending when the element is notified (the block goes after its row is done).
  bool offer_cold(ElementCold* c) {
    if (colds.count >= caps[kRowCold]) return false;
    c->~ElementCold();
    colds.push(c);
    return true;
  }
  bool any_pending() const { return (pending[kRowText] | pending[kRowCold] | pending[kRowScroll]) != 0; }
  void row_done(const Element* column);
  // What pending counts came from cells of row, a row of column that stays.
  void cells_went(const Element* column, const Element* row);
  void flush_cells();
  void learn(const Element* column, const u32* given);
  void recompute();
};

// A mounted list's share of its document's pool (a hook of the list).
struct RowLease {
  Document* doc = nullptr;
  const Element* column = nullptr;
  u32 rows = 0;
  u32 per_row[kRowBlocks] = {};
  RowLease *next = nullptr, *prev = nullptr;

  RowLease() = default;
  RowLease(const RowLease&) = delete;
  RowLease& operator=(const RowLease&) = delete;
  RowLease(RowLease&& from) { IW_ASSERT(!from.doc); }
  ~RowLease() { release(); }
  void update(Document* d, Element* col, u32 rendered, u32 count);
  void release();
};

// Flags the column's elements and the elements that mount in it (tree.cpp).
void register_rows(Element* column);
// Whether el is a flagged element: only those take from the pool, so a row that comes back finds
// what its predecessor gave back, never less because an element elsewhere took it.
bool recycles(const Element* el);

inline RowPool* row_pool(Document* doc) { return doc->transient_labels ? doc->transient_labels->rows : nullptr; }

// The pool, while el is a flagged element in Document::on_destroy.
inline RowPool* rows_releasing(Document* doc, const Element* el) {
  RowPool* p = row_pool(doc);
  return p && p->notifying == el ? p : nullptr;
}

// One of column's rows gave back `given` blocks of each kind.
inline void RowPool::learn(const Element* column, const u32* given) {
  RowLease* l = last && last->column == column ? last : nullptr;
  for (RowLease* p = leases; !l && p; p = p->next)
    if (p->column == column) l = p;
  if (!l) return;
  last = l;
  bool grew = false;
  for (u32 k = 0; k < kRowBlocks; k++)
    if (given[k] > l->per_row[k]) {
      l->per_row[k] = given[k];
      grew = true;
    }
  if (grew) recompute();
}

inline void RowPool::row_done(const Element* column) {
  learn(column, pending);
  for (u32& n : pending) n = 0;
}

inline void RowPool::cells_went(const Element* column, const Element* row) {
  if (row != cells_row) {
    flush_cells();
    cells_row = row;
    cells_column = column;
  }
  for (u32 k = 0; k < kRowBlocks; k++) {
    cells[k] += pending[k];
    pending[k] = 0;
  }
}

// What mounts in a round holds no counted block yet (the cascade, layout, paint and effects make them),
// so the cells a row loses in a round give back at most what the row held as the round began, however
// often they go and come back. Except: a render's cold write (PaintRef::set_translate) gives a counted
// cold block to an element that had none, like one mounted earlier in the pass, at most one per element.
inline void RowPool::flush_cells() {
  if (!cells_row) return;
  learn(cells_column, cells);
  cells_row = cells_column = nullptr;
  for (u32& n : cells) n = 0;
}

inline void RowPool::recompute() {
  u32 next[kRowBlocks] = {};
  for (RowLease* l = leases; l; l = l->next)
    for (u32 k = 0; k < kRowBlocks; k++) next[k] += l->rows * l->per_row[k];
  for (u32 k = 0; k < kRowBlocks; k++) caps[k] = next[k];
  text.trim(caps[kRowText]);
  colds.trim(caps[kRowCold]);
  scrolls.trim(caps[kRowScroll]);
}

// rendered: the rows the list renders; count: its items. A list showing all its items keeps the
// share of its widest window, for the rows that come back when its items do.
inline void RowLease::update(Document* d, Element* col, u32 rendered, u32 count) {
  if (!d || !col) return;
  if (doc != d) {
    release();
    doc = d;
    if (!doc->transient_labels) doc->transient_labels = heap_new<Labels>();
    Labels& labels = *doc->transient_labels;
    if (!labels.rows) labels.rows = heap_new<RowPool>();
    next = labels.rows->leases;
    if (next) next->prev = this;
    labels.rows->leases = this;
  }
  if (column != col) {
    column = col;
    register_rows(col);
  }
  u32 r = count > rendered ? rendered : max(rows, rendered);
  if (r != rows) {
    rows = r;
    doc->transient_labels->rows->recompute();
  }
}

inline void RowLease::release() {
  if (!doc) return;
  Labels* labels = doc->transient_labels;
  RowPool* pool = labels->rows;
  (prev ? prev->next : pool->leases) = next;
  if (next) next->prev = prev;
  if (pool->last == this) pool->last = nullptr;
  if (!pool->leases) {
    heap_delete(pool);
    labels->rows = nullptr;
    if (!labels->leases) {
      heap_delete(labels);
      doc->transient_labels = nullptr;
    }
  } else pool->recompute();
  doc = nullptr;
  column = nullptr;
  next = prev = nullptr;
  rows = 0;
  for (u32& n : per_row) n = 0;
}

}  // namespace iw::ui::transient_detail
