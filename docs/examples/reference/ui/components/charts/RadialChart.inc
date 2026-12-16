#include "ui/layout.h"
#include "ui/components/charts.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  const f32 read[] = {7, 9, 12};
  const Str readers[] = {"Chen", "Ben", "Ana"};
  const ChartSeries books{.label = "Books read", .values = {read, 3}};
  return RadialChart({.series = {&books, 1}, .labels = {readers, 3}},
                     chart_tooltip(), chart_legend());
}
