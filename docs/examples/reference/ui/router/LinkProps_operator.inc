#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const LinkProps& self, const LinkProps& arg0) {
  return self.operator==(arg0);
}
