#include "ui/tree.h"
using namespace iw;
using namespace iw::ui;
// 15. node kept in a ref across renders
static Node* App() {
  Ref<Node*> cached = use_ref<Node*>(nullptr);
  if (!cached.get()) cached.set(txt("", "cached"));
  return cached.get();
}
int main() { return 0; }

