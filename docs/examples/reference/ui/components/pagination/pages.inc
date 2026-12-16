#include "ui/components/pagination.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto page = use_state(5u);
  return Paginator({.page = page.get(), .count = 18, .on_change = [page](u32 n) { page.set(n); }});
}
