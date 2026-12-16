#include "ui/overlay.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::overlay;

Placement example() {
  PlacementInput in;
  in.anchor = {130, 150, 230, 182};
  in.floating = {180, 96};
  in.boundary = {0, 0, 360, 200};
  in.side = SideBottom;
  in.align = AnchoredAlign::Center;
  in.side_offset = 6;
  in.padding = Insets(8);
  return compute_placement(in);
}
