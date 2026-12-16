#pragma once
#include "ui/tree.h"

namespace iw::ui::detail {
// Replace the slot's region with an independent data block (zero bytes releases it). Pin it in each render
// that borrows the block; unlike a whole render it has no dependencies of its own.
void* replace_region_data(Ui& ui, Region*& slot, usize bytes);
// A retained consumer holds the immutable data block, not the render that referenced it.
void retain_region_data(Ui& ui, Region*& slot, Region* data);
// Like a subscription, but independent of other keys' occurrence at the same caller site.
// During verification a call absent from the last real render has no slot.
HookSlot* keyed_capture_slot(Ui& ui, Site site, u64 key, bool& fresh);
}
