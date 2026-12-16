#include "ui/components/card.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Card({},
              CardHeader({}, CardTitle({}, "No notes yet"),
                         CardDescription({}, "The notes you write show up here.")));
}
