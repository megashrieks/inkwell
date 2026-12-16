// Checked by clang -verify: props and captures with padding compile. Each props copy and each Fn
// clears its padding, so equal values compare equal by bytes.
#include "ui/tree.h"

// expected-no-diagnostics
namespace iw::ui {
struct PaddedMemoProps {
  u64 id;
  bool selected;
  bool operator==(const PaddedMemoProps&) const = default;
};
Node* PaddedRow(const PaddedMemoProps&);
Node* PaddedMemo() {
  return component(PaddedRow, {.id = 1});
}

struct IndexCapture {
  void* ptr;
  u32 index;
};
Fn<void(bool), sizeof(IndexCapture)> PaddedCallback(IndexCapture capture) {
  return [capture](bool on) { ((bool*)capture.ptr)[capture.index] = on; };
}
}  // namespace iw::ui
