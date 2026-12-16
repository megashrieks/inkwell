#include "ui/runtime.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(Theme& self) {
  // The brand color in both modes, for every component, portal and the window chrome.
  return self.set_root_classes("[--primary:var(--color-violet-600)] [--primary-foreground:#fff] "
                               "[--primary-text:var(--color-violet-600)] [--ring:var(--color-violet-400)] "
                               "dark:[--primary:var(--color-violet-400)] "
                               "dark:[--primary-foreground:var(--color-violet-950)] "
                               "dark:[--primary-text:var(--color-violet-300)]");
}
