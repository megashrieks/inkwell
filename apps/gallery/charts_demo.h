#pragma once
// Cartesian and polar charts with tooltips, legends and theme colors.
#include "example.h"
#include "ui/components/charts.h"

namespace gallery {

namespace chart_data {
inline constexpr Str kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun"};
inline constexpr f32 kDesktop[] = {186, 305, 237, 73, 209, 214};
inline constexpr f32 kMobile[] = {80, 200, 120, 190, 130, 140};
inline constexpr f32 kNet[] = {120, -60, 90, -30, 150, 40};
inline constexpr ChartConfigEntry kConfig[] = {{"desktop", "Desktop", "var(--chart-1)"},
                                               {"mobile", "Mobile", "var(--chart-2)"}};
inline constexpr Str kBrowsers[] = {"Chrome", "Safari", "Firefox", "Edge", "Other"};
inline constexpr f32 kVisitors[] = {275, 200, 187, 173, 90};
inline constexpr ChartConfigEntry kBrowserConfig[] = {
    {"Chrome", "Chrome", "var(--chart-1)"}, {"Safari", "Safari", "var(--chart-2)"},
    {"Firefox", "Firefox", "var(--chart-3)"}, {"Edge", "Edge", "var(--chart-4)"},
    {"Other", "Other", "var(--chart-5)"}};
}  // namespace chart_data

inline Slice<const Str> chart_months() { return {chart_data::kMonths, 6}; }
inline Slice<const ChartConfigEntry> chart_config() { return {chart_data::kConfig, 2}; }

inline Node* chart_card(Str title, Str description, Node* chart) {
  return Card({.classes = "w-full max-w-md"},
              CardHeader({}, CardTitle({}, title), CardDescription({}, description)),
              CardContent({}, chart));
}

inline Str chart_dollars(f64 v) { return fmt("$%g", v); }

// The registry's area chart variants.
inline Node* AreaChartDemo() {
  using namespace chart_data;
  const ChartSeries rows[] = {{.values = {kMobile, 6}, .key = "mobile"}, {.values = {kDesktop, 6}, .key = "desktop"}};
  const ChartSeries one[] = {{.values = {kDesktop, 6}, .key = "desktop"}};
  const CartesianChartProps single{.series = {one, 1}, .labels = chart_months(), .curve = ChartCurve::Natural,
                                   .config = chart_config()};
  const CartesianChartProps stacked{.series = {rows, 2}, .labels = chart_months(), .curve = ChartCurve::Natural,
                                    .stacked = true, .config = chart_config()};
  CartesianChartProps linear = single, step = single, gradient = stacked, axes = stacked;
  linear.curve = ChartCurve::Linear;
  step.curve = ChartCurve::Step;
  gradient.fill = ChartFill::Gradient;
  axes.value_format = chart_dollars;
  axes.axis_width = 48;
  return div("grid w-full gap-6 md:grid-cols-2",
                chart_card("Default", "A natural curve through each month.",
                           AreaChart(single, chart_tooltip({.indicator = ChartIndicator::Line}))),
                chart_card("Linear", "Straight segments between samples.",
                           AreaChart(linear, chart_tooltip({.indicator = ChartIndicator::Dot}))),
                chart_card("Step", "Each value holds until the next month.",
                           AreaChart(step, chart_tooltip({.hide_label = true}))),
                chart_card("Stacked", "Mobile on top of desktop.",
                           AreaChart(stacked, chart_tooltip({.indicator = ChartIndicator::Dot}))),
                chart_card("Gradient", "Fills fade from 80% to 10% of their ink.",
                           AreaChart(gradient, chart_tooltip({.indicator = ChartIndicator::Line}))),
                chart_card("Legend", "A legend under the plot.",
                           AreaChart(stacked, chart_tooltip({.indicator = ChartIndicator::Line}), chart_legend())),
                chart_card("Axes", "Formatted ticks in a fixed 48px gutter.",
                           AreaChart(axes, chart_tooltip({.indicator = ChartIndicator::Dashed}))));
}

inline Node* BarChartDemo() {
  using namespace chart_data;
  const ChartSeries rows[] = {{.values = {kDesktop, 6}, .key = "desktop"}, {.values = {kMobile, 6}, .key = "mobile"}};
  const ChartSeries net[] = {{.label = "Net", .values = {kNet, 6}, .color = "var(--chart-3)"}};
  return div("grid w-full gap-6 md:grid-cols-2",
                chart_card("Grouped", "Two series side by side, with rounded corners.",
                           BarChart({.series = {rows, 2}, .labels = chart_months(), .bar_radius = 4, .config = chart_config()},
                                    chart_tooltip({.indicator = ChartIndicator::Dashed}), chart_legend())),
                chart_card("Stacked", "Segments stack per month; only the stack's ends are round.",
                           BarChart({.series = {rows, 2}, .labels = chart_months(), .stacked = true, .bar_radius = 4,
                                         .config = chart_config()},
                                    chart_tooltip(), chart_legend({.vertical_align = ChartLegendAlign::Top}))),
                chart_card("Horizontal", "Bars grow from the left, labeled with their values.",
                           BarChart({.series = {rows, 1}, .labels = chart_months(), .horizontal = true, .value_labels = true,
                                         .grid = false, .bar_radius = 4, .config = chart_config(), .classes = "h-56"},
                                    chart_tooltip())),
                chart_card("Negative", "Values below zero extend down from the axis.",
                           BarChart({.series = {net, 1}, .labels = chart_months(), .value_labels = true},
                                    chart_tooltip({.hide_label = true}))));
}

inline Node* LineChartDemo() {
  using namespace chart_data;
  const ChartSeries rows[] = {{.values = {kDesktop, 6}, .key = "desktop"}, {.values = {kMobile, 6}, .key = "mobile"}};
  return div("grid w-full gap-6 md:grid-cols-2",
                chart_card("Dots", "Natural curves with a dot on each sample.",
                           LineChart({.series = {rows, 2}, .labels = chart_months(), .curve = ChartCurve::Natural,
                                          .dots = true, .config = chart_config()},
                                     chart_tooltip(), chart_legend())),
                chart_card("Labels", "Each sample's value above its dot.",
                           LineChart({.series = {rows, 1}, .labels = chart_months(), .dots = true, .value_labels = true,
                                          .grid = false, .config = chart_config()},
                                     chart_tooltip())));
}

inline Node* PieChartDemo() {
  using namespace chart_data;
  const ChartSeries visitors{.label = "Visitors", .values = {kVisitors, 5}};
  const Slice<const Str> browsers = {kBrowsers, 5};
  const Slice<const ChartConfigEntry> config = {kBrowserConfig, 5};
  return div("grid w-full gap-6 md:grid-cols-2",
                chart_card("Pie", "Sectors labeled with their values; the hovered one grows.",
                           PieChart({.series = {&visitors, 1}, .labels = browsers, .value_labels = true,
                                         .config = config, .classes = "h-56"},
                                    chart_tooltip(), chart_legend())),
                chart_card("Donut", "A hole in the middle, no tooltip heading.",
                           PieChart({.series = {&visitors, 1}, .labels = browsers, .inner_radius = 0.6f,
                                         .config = config, .classes = "h-56"},
                                    chart_tooltip({.hide_label = true}))));
}

template<CartesianKind K> Node* chart_kind_button(StateHandle<u8> kind, Str name) {
  return Button({.variant = kind.get() == (u8)K ? ButtonVariant::Default : ButtonVariant::Outline,
                     .size = ButtonSize::Sm, .on_click = [kind] { kind.set((u8)K); }}, name);
}

// One data set shown as an area, bar or line chart, switched with the buttons.
// Shuffling the data eases the marks to the new values.
inline Node* InteractiveChartDemo() {
  using namespace chart_data;
  StateHandle<u8> kind = use_state((u8)CartesianKind::Bar);
  StateHandle<u8> shift = use_state((u8)0);
  f32* desktop = alloc<f32>(6);
  f32* mobile = alloc<f32>(6);
  for (u32 i = 0; i < 6; ++i) desktop[i] = kDesktop[(i + shift.get()) % 6], mobile[i] = kMobile[(i + shift.get()) % 6];
  const ChartSeries rows[] = {{.values = {desktop, 6}, .key = "desktop"}, {.values = {mobile, 6}, .key = "mobile"}};
  return Card({.classes = "w-full max-w-2xl"},
              CardHeader({}, CardTitle({}, "Visitors"), CardDescription({}, "Desktop and mobile, January to June."),
                         CardAction({}, div("flex gap-2", chart_kind_button<CartesianKind::Area>(kind, "Area"),
                                                   chart_kind_button<CartesianKind::Bar>(kind, "Bar"),
                                                   chart_kind_button<CartesianKind::Line>(kind, "Line"),
                                                   Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm,
                                                               .on_click = [shift] { shift.set((u8)((shift.get() + 1) % 6)); }},
                                                          "Shuffle")))),
              CardContent({},
                          CartesianChart({.series = {rows, 2}, .labels = chart_months(),
                                              .kind = (CartesianKind)kind.get(), .curve = ChartCurve::Natural,
                                              .fill = ChartFill::Gradient, .bar_radius = 4, .config = chart_config(),
                                              .classes = "h-64"},
                                         chart_tooltip({.indicator = ChartIndicator::Line}), chart_legend())));
}

inline Node* WetlandSurveyDemo() {
  constexpr Str hours[] = {"06h", "08h", "10h", "12h", "14h"};
  constexpr f32 calls[] = {4, 9, 7, 12, 6}, nests[] = {3, 5, 5, 8, 8};
  const ChartSeries sightings[] = {{"Calls heard", {calls, IW_COUNT(calls)}}, {"Nests found", {nests, IW_COUNT(nests)}}};
  constexpr Str habitats[] = {"Reeds", "Pond", "Marsh", "Bank"};
  constexpr f32 change[] = {3, -2, 4, -1}, visits[] = {18, 12, 8, 6};
  const ChartSeries changes{"Visit change", {change, IW_COUNT(change)}}, totals{"Visits", {visits, IW_COUNT(visits)}};
  const Slice<const Str> times{hours, IW_COUNT(hours)}, sites{habitats, IW_COUNT(habitats)};
  return div("grid w-full gap-6 md:grid-cols-2",
      chart_card("Nest count", "A step holds the last count until the next reading.",
                 LineChart({.series = {&sightings[1], 1}, .labels = times, .curve = ChartCurve::Step},
                           chart_tooltip())->test_id("survey-line")),
      chart_card("Change in visits", "Gains extend right of zero and losses extend left.",
                 BarChart({.series = {&changes, 1}, .labels = sites, .horizontal = true},
                          chart_tooltip())->test_id("survey-bars"))->test_id("survey-change-card"),
      chart_card("Calls and nests", "Compare the two readings on each of five hourly spokes.",
                 RadarChart({.series = {sightings, IW_COUNT(sightings)}, .labels = times},
                            chart_tooltip(), chart_legend())->test_id("survey-radar")),
      chart_card("Habitat visits", "Each ring shows visits relative to the busiest habitat.",
                 RadialChart({.series = {&totals, 1}, .labels = sites},
                             chart_tooltip(), chart_legend())->test_id("survey-radial")))->test_id("wetland-survey");
}

inline Node* ChartsDemo() {
  return div(kExampleList, example("Interactive", component(InteractiveChartDemo)),
                example("Area", component(AreaChartDemo)), example("Bar", component(BarChartDemo)),
                example("Line", component(LineChartDemo)), example("Pie", component(PieChartDemo)),
                example("Wetland survey", component(WetlandSurveyDemo)));
}

}  // namespace gallery
