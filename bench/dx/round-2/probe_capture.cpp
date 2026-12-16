#include "ui/tree.h"
using namespace iw;
using namespace iw::ui;
// 3. owning capture in Fn
static Node* App() {
  String name(Str("Ada"));
  return el(Tag::Button, "", "Greet")->on_click([name] { log_info("%s", name.c_str()); });
}
int main() { return 0; }

