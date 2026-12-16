#include "ui/layout.h"
#include "ui/components/charts.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  const f32 ana[] = {9, 6, 8, 4, 7};
  const f32 ben[] = {5, 9, 6, 8, 6};
  const Str genres[] = {"Fiction", "History", "Poetry", "Science", "Travel"};
  const ChartSeries readers[] = {
      {.label = "Ana", .values = {ana, 5}},
      {.label = "Ben", .values = {ben, 5},
       .color = "color-mix(in oklab, var(--chart-2) 60%, transparent)"},
  };
  return RadarChart({.series = {readers, 2}, .labels = {genres, 5}},
                    chart_tooltip(), chart_legend());
}
