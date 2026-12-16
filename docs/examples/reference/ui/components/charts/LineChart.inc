#include "ui/layout.h"
#include "ui/components/charts.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  const f32 now[] = {310, 290, 340, 360, 410, 380, 450, 470, 430, 400, 420, 480};
  const f32 before[] = {280, 260, 300, 310, 330, 350, 360, 390, 370, 350, 360, 400};
  const Str months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  const ChartSeries visits[] = {
      {.label = "This year", .values = {now, 12}},
      {.label = "Last year", .values = {before, 12}},
  };
  return LineChart({.series = {visits, 2}, .labels = {months, 12}, .dots = true},
                   chart_legend({.vertical_align = ChartLegendAlign::Top}));
}
