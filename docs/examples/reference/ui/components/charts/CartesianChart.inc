#include "ui/layout.h"
#include "ui/components/charts.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  const f32 lent[] = {420, 250, 180, 150};
  const Str shelves[] = {"Fiction", "Children", "Science", "History"};
  const ChartSeries books{.label = "Books lent", .values = {lent, 4}};
  return CartesianChart({.series = {&books, 1}, .labels = {shelves, 4},
                             .kind = CartesianKind::Bar, .horizontal = true, .value_labels = true});
}
