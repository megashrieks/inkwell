#include "ui/layout.h"
#include "ui/components/charts.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  const f32 books[] = {120, 145, 132, 170, 158, 190};
  const f32 films[] = {40, 52, 61, 58, 75, 90};
  const Str months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun"};
  const ChartSeries loans[] = {
      {.values = {books, 6}, .key = "books"},
      {.values = {films, 6}, .key = "films"},
  };
  const ChartConfigEntry config[] = {
      {"books", "Books", "var(--chart-1)"},
      {"films", "Films", "var(--chart-2)"},
  };
  return AreaChart({.series = {loans, 2}, .labels = {months, 6}, .curve = ChartCurve::Natural,
                        .fill = ChartFill::Gradient, .stacked = true, .config = {config, 2}},
                   chart_legend());
}
