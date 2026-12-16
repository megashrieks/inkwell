#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const TextSelection& self) {
  return self.collapsed();
}
