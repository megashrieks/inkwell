#include "ui/layout.h"
#include "ui/components/charts.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  const f32 hours[] = {14, 9, 5, 2};
  const Str tasks[] = {"Shelving", "Desk", "Events", "Repairs"};
  const ChartSeries week{.label = "Hours", .values = {hours, 4}};
  return PieChart({.series = {&week, 1}, .labels = {tasks, 4}, .inner_radius = 0.6f,
                       .value_labels = true,
                       .value_format = [](f64 h) { return fmt("%g h", h); }},
                  chart_legend());
}
