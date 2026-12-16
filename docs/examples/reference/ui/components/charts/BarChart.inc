#include "ui/layout.h"
#include "ui/components/charts.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  const f32 online[] = {80, 95, 88, 120, 110, 135};
  const f32 desk[] = {64, 70, 59, 82, 76, 90};
  const Str months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun"};
  const ChartSeries renewals[] = {
      {.values = {online, 6}, .key = "online"},
      {.values = {desk, 6}, .key = "desk"},
  };
  const ChartConfigEntry config[] = {
      {"online", "Online", "var(--chart-1)"},
      {"desk", "At the desk", "var(--chart-4)"},
  };
  return BarChart({.series = {renewals, 2}, .labels = {months, 6}, .bar_radius = 4,
                       .config = {config, 2}},
                  chart_tooltip(), chart_legend());
}
