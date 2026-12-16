#include "ui/testing.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::testing;

decltype(auto) example(const Queries& self) {
  return self.query_all_by_role(Role::Alert);
}
