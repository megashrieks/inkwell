#include "ui/tree.h"

using namespace iw::ui;

Node* example() {
  auto handle = use_ref();
  return div("inline-flex h-9 items-center justify-center rounded-md bg-primary px-3 text-sm font-medium "
                "text-primary-foreground",
                "Move")
      ->ref(handle)
      ->on_click([handle] {
        handle->set_translate(12, 0);  // Absolute logical pixels; layout does not move.
      });
}
