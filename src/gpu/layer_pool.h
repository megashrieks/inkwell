#pragma once
#include "gpu/gpu.h"

namespace iw::gpu {

// Each backend owns its resources: layer_create initializes the rounded target (cleaning up
// partial failure), layer_free destroys and resets it, and bool(target) tests allocation.
struct LayerSlot {
  i32 w = 0, h = 0;
  bool busy = false;
  u64 used = 0;
};

template<typename Target> class LayerPool {
  Array<Target> slots;

public:
  const Target& operator[](u32 i) const { return slots[i]; }

  // Transfer a device-worker allocation into a fresh pool. Its idle lifetime starts at handoff.
  void adopt_first(Target& target, u64 now) {
    IW_ASSERT(slots.empty() && target && !target.busy);
    target.used = now;
    slots.push(move(target));
    target = {};
  }

  template<typename Owner> u32 acquire(Owner& owner, i32 w, i32 h, u64 now) {
    u32 best = kNoLayer;
    for (u32 i = 0; i < slots.len; ++i) {
      const Target& l = slots[i];
      if (!l || l.busy || l.w < w || l.h < h) continue;
      if (best == kNoLayer || (i64)l.w * l.h < (i64)slots[best].w * slots[best].h) best = i;
    }
    if (best == kNoLayer) {
      Target l{};
      l.w = (i32)align_up((usize)w, kLayerStep);
      l.h = (i32)align_up((usize)h, kLayerStep);
      if (!owner.layer_create(l)) return kNoLayer;
      best = 0;
      while (best < slots.len && slots[best]) ++best;
      if (best == slots.len) slots.push(move(l));
      else slots[best] = move(l);
    }
    reserve(best);
    slots[best].used = now;
    return best;
  }

  void release(u32 i) { slots[i].busy = false; }
  // CPU band preparation reserves all scratch canvases used by a band before planning the next.
  void reserve(u32 i) { slots[i].busy = true; }

  template<typename Owner> void trim(Owner& owner, u64 now, u64 keep = 1'000'000'000) {
    for (Target& l : slots) {
      if (!l || l.busy || now - l.used < keep) continue;
      owner.layer_free(l);
    }
  }

  // Called at backend teardown while its device/context is still available, even after an
  // interrupted frame: busy targets must be destroyed too. ARC-owned targets need no callback.
  template<typename Owner> void clear(Owner& owner) {
    for (Target& l : slots)
      if (l) owner.layer_free(l);
    slots.clear();
  }

  u32 count() const {
    u32 n = 0;
    for (const Target& l : slots) n += (bool)l;
    return n;
  }
};

}  // namespace iw::gpu
