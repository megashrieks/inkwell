#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

// Equal Navigators are equal dependencies: the effect runs again only when signed_in or nav changes.
void example(Navigator nav, bool signed_in) {
  auto to_login = [nav, signed_in] {
    if (!signed_in) nav("/login");
  };
  use_effect(to_login, signed_in, nav);
}
