#pragma once
#include "text/label_recycler_internal.h"
#include "ui/tree.h"

namespace iw::ui::paint_detail {
// Reserve this many additional popup cache slots before paint, reusing free slots first.
void reserve_menu_slots(Document* doc, u32 needed);
void release_menu_spare(PaintState* ps);
}

namespace iw::ui::transient_detail {

// Menu definitions share one budget across closes. Only currently mounted popup roots
// admit labels; closing a menu never puts its trigger or unrelated portals into the pool.
struct RowPool;
struct Labels {
  text::internal::LabelRecycler buffers;
  bool (*contains)(const Element*) = nullptr;
  Array<Ref<Element*>> popups;  // committed content refs; portal trees are disjoint
  u32 leases = 0;
  RowPool* rows = nullptr;  // mounted virtual lists (ui/row_pool_internal.h)
};

template<bool> struct PopupRef {};
template<> struct PopupRef<true> { Ref<Element*> root; };

template<bool kMounted> struct LabelLease : PopupRef<kMounted> {
  Document* doc = nullptr;
  LabelLease() = default;
  LabelLease(const LabelLease&) = delete;
  LabelLease(LabelLease&& from) : PopupRef<kMounted>(from), doc(from.doc) { from.doc = nullptr; }
  ~LabelLease() { release(); }

  void bind(Document* d, bool (*contains)(const Element*), Ref<Element*> root = {}) {
    if (doc == d) {
      if constexpr (!kMounted) return;
      else if (this->root.index == root.index && this->root.gen == root.gen) return;
    }
    release();
    doc = d;
    if (!doc) return;
    if (!doc->transient_labels) doc->transient_labels = heap_new<Labels>();
    Labels& labels = *doc->transient_labels;
    if (!labels.contains) labels.contains = contains;
    IW_ASSERT(labels.contains == contains);
    ++labels.leases;
    if constexpr (kMounted) {
      this->root = root;
      labels.popups.push(root);
    }
  }

 private:
  void release() {
    if (!doc) return;
    Labels& labels = *doc->transient_labels;
    if constexpr (kMounted) {
      for (u32 i = 0; i < labels.popups.len; ++i)
        if (labels.popups[i].index == this->root.index && labels.popups[i].gen == this->root.gen) {
          labels.popups.remove_swap(i);
          break;
        }
    }
    if (!--labels.leases) {
      if (doc->paint_state) paint_detail::release_menu_spare(doc->paint_state);
      if (labels.rows) {  // the lists keep the document's labels
        labels.buffers.clear();
        labels.popups.release();
        labels.contains = nullptr;
      } else {
        heap_delete(&labels);
        doc->transient_labels = nullptr;
      }
    }
    doc = nullptr;
  }
};

inline bool menu_leased(const Document* doc) { return doc->transient_labels && doc->transient_labels->leases; }

inline text::internal::LabelRecycler* buffers_for(Document& doc, const Element* el) {
  Labels* labels = doc.transient_labels;
  return labels && labels->popups.len && labels->contains(el) ? &labels->buffers : nullptr;
}

}  // namespace iw::ui::transient_detail
