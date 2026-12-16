# `ui/components/charts.h`

A chart draws numbers as a picture, so that a reader sees at a glance which
month was the busiest or which shelf lends the most books. This header has
two families of charts:

- `CartesianChart` sets numbers against a row of categories, such as months.
  The categories run along the bottom, a scale of values runs up the left
  side, and the numbers are bars, a line or a filled area. `BarChart`,
  `LineChart` and `AreaChart` are the same chart with the kind chosen for
  you.
- `PolarChart` draws around a center: slices of a circle (`PieChart`), rings
  (`RadialChart`) or a shape with a corner on each spoke of a wheel
  (`RadarChart`).

A chart copies your numbers and words while you call it, so they can live in
arrays that last only as long as your function, like the `const` arrays in
the examples below. It keeps its copy with the state of the component that
calls it, so you call it yourself, with no `component` around it.

Its words are 12 px (`text-xs`). The plot, the part that holds the marks, is
192 px tall (`h-48`) and as wide as the space around it. A tooltip and a
legend come as parts, after the props: see `chart_tooltip` and
`chart_legend` below.

Include `ui/layout.h` before `ui/components/charts.h`, as the examples below
do. The charts call `layout_observe` from it to follow their own size, and
their header does not include it yet.

```cpp
enum class CartesianKind : u8 {
  Area, Bar, Line
};
```

The marks a `CartesianChart` draws. `Bar` draws a bar for each value. `Line`
joins the values with a line 2 px wide. `Area` fills the space under that
line. `CartesianChartProps` starts with `Line`, and `BarChart`, `LineChart`
and `AreaChart` set the kind for you.

```cpp
struct CartesianChartProps {
  Slice<const ChartSeries> series;
  Slice<const Str> labels;
  CartesianKind kind = CartesianKind::Line;
  ChartCurve curve = ChartCurve::Linear;
  ChartFill fill = ChartFill::Solid;
  bool horizontal = false;
  bool stacked = false;
  bool dots = false;
  bool value_labels = false;
  bool grid = true, axes = true;
  f32 bar_radius = 0;
  f32 axis_width = 0;
  ChartConfig config;
  ChartFormat value_format = nullptr;
  ChartLabelFormat label_format = nullptr;
  Str classes;
  u64 data_revision = 0;
  Site site = {__builtin_FILE(), __builtin_LINE(), __builtin_COLUMN()};
};
```

Everything about one bar, line or area chart. Name the fields you set, as in
`{.series = {&books, 1}, .kind = CartesianKind::Bar}`:

| Field | What it does | Default |
|---|---|---|
| `series` | The rows of numbers, one `ChartSeries` each. Two series give each category two bars side by side, or draw two lines | none: always set it |
| `labels` | The names of the categories, one `Str` (a piece of text) each, such as `"Jan"`. The row under the plot names at most 6 of them, spread evenly: with 12 months, Jan, Mar, May, Jul, Sep and Dec. With no labels there is no row, and the tooltip calls the categories 1, 2, 3 | none |
| `kind` | Bars, a line or an area: see `CartesianKind` | `Line` |
| `curve` | The shape of a line, and of the top of an area: see `ChartCurve` | `Linear` |
| `fill` | How an area is filled: see `ChartFill` | `Solid` |
| `horizontal` | Bars only: lay the bars on their side, with the categories in a column at the left and the scale under the plot | `false` |
| `stacked` | Pile the series up instead of setting them side by side. Bars pile values above 0 upward and values below 0 downward. A line or an area starts each series on the total of the series before it | `false` |
| `dots` | Lines and areas only: a dot 6 px across on each value | `false` |
| `value_labels` | Each value as a number beside its mark: above a point of a line, past the end of a bar, or in the middle of its piece of a stacked bar | `false` |
| `grid` | A thin line across the plot at each number of the scale | `true` |
| `axes` | The numbers of the scale and the names of the categories. `false` leaves out both | `true` |
| `bar_radius` | How far the corners of a bar round, in px, at most half the bar's shorter side. `4` rounds all four corners of each bar; a stacked pile rounds only its two outer ends | `0`: square corners |
| `axis_width` | The width of the column at the left of the plot, in px | `0`: as wide as its widest word |
| `config` | Names and colors, found by key: see `ChartConfig` | none |
| `value_format` | Your function that writes a value as words: see `ChartFormat` | none: 2.5 shows as 2.5 |
| `label_format` | Your function that writes the name of a category: see `ChartLabelFormat` | none: the label as it is |
| `classes` | Your own classes for the plot, added after its own. `"h-64"` makes it 256 px tall instead of 192 px | none |
| `data_revision` | A number you raise whenever the data changes, so that the chart need not compare its copy with your arrays: see below | `0`: compare |
| `site` | Where in your code the props were made. The chart keeps its copy under it, so leave it as it is | the line that makes the props |

The scale always includes 0, and it ends on a round number at or past your
largest value, in about 5 equal steps of 1, 2 or 5 times a power of ten:
values up to 190 get the scale 0, 50, 100, 150 and 200.

Each time it draws, a chart with `data_revision` 0 compares your series and
labels with its copy, number by number and letter by letter, and copies them
again only when something changed. A chart with `data_revision` set skips
the comparing: while the revision and the addresses and lengths of `series`
and `labels` stay the same, it keeps its copy. So if you change a value in
place, raise `data_revision` too, or the chart goes on showing the old
value.

```cpp
struct ChartSeries {
  Str label;
  Slice<const f32> values;
  Str color;
  Str key;
};
```

One row of numbers, such as the books lent in each month, with its name and
color:

| Field | What it does | Default |
|---|---|---|
| `label` | Its name in the legend and the tooltip | the name of its `key` in the config, then the key itself |
| `values` | The numbers, one for each category, as `{lent, 4}` | none |
| `color` | Its color, such as `"var(--chart-1)"` | the color of its `key` in the config, then a chart color of the theme by its place |
| `key` | A short name that finds it in the config, such as `"books"` | none |

`values` is a `Slice` of numbers: `{lent, 4}` says where they start, the
array `lent`, and how many there are, 4. A value that is not a finite
number, such as `NAN` from `math.h`, is a hole: with `{120, NAN, 132}` a line
has no stretch from the first category to the third, a bar chart has no bar
for the second, and the tooltip leaves that series out there.

Without a color of its own or from the config, series 1 gets
`var(--chart-1)` (#2563EB blue in Inkwell's light and dark themes), followed
by `var(--chart-2)` (#1B449D light, #7098F0 dark), `var(--chart-3)` (#648FEE
light, #2B58B9 dark), `var(--chart-4)` (#7D3B7F light, #8F6AAE dark purple),
and `var(--chart-5)` (#D51212 light, #F87171 dark red), and series 6 wraps
back to `var(--chart-1)`.

```cpp
struct ChartConfigEntry {
  Str key, label, color;
};
```

The name and color of one key. `{"books", "Books", "var(--chart-1)"}` names
the series that has `.key = "books"` Books and colors it with the theme's
first chart color. In a pie or radial chart the key is the label of a
category, such as `"Fiction"`, and the entry names and colors that slice or
ring.

The chart also sets the variable `--color-books` to that color, for classes
inside the chart: `.classes = "border border-(--color-books)"` draws a 1 px
border in the books color around the plot.

```cpp
using ChartConfig = Slice<const ChartConfigEntry>;
```

A list of `ChartConfigEntry`, given as `{config, 2}`: where the entries
start, and how many there are. A chart uses only the entries its series and
categories name, so one list can serve several charts.

```cpp
using ChartFormat = Str (*)(f64 value);
```

Your function that writes a value as words, for the scale, the value labels
and the tooltip. It gets the value and returns a `Str`. Without
one, a chart writes values the way `printf` does with `%g`: 120 as 120, 2.5
as 2.5 and 2500000 as 2.5e+06.

Write it as a lambda that captures nothing, as the donut example below does
with `[](f64 h) { return fmt("%g h", h); }`. Such a lambda turns
into a plain pointer to a function, which is what the field holds. `fmt`
makes words the way `printf` does, and keeps them for as long as the chart
needs them; a `char` array of the lambda's own would be gone before the
chart reads it.

```cpp
using ChartLabelFormat = Str (*)(Str label);
```

Your function that writes the name of a category, for the row under the
plot, the column of a horizontal bar chart and the heading of the tooltip.
It gets the label and returns a `Str`. With whole month names
in `labels`, `[](Str month) { return sub(month, 0, 3); }` shows January
as Jan: `sub` takes 3 letters of `month`, from letter 0. A pie or radial
chart does not call it.

```cpp
template<typename... Parts> Node* CartesianChart(const CartesianChartProps& p, const Parts&... parts);
```

Builds a bar, line or area chart and returns its node. After the props come
its parts, in any order: `chart_tooltip()` for a box with the values under
the pointer, and `chart_legend()` for a row of names and colors. A chart
without `chart_tooltip()` does not answer the pointer at all.

Around the frame that holds the marks, the plot keeps room for words. With
`axes` on, a line, area or upright bar chart has a column at the left as
wide as the widest number of the scale, 8 px from the frame (`pr-2`), and a
row 24 px tall underneath for the categories. A horizontal bar chart puts
the categories in the column and the numbers of the scale in the row. Over
the frame stay 8 px, or 24 px in a line or area chart with dots or value
labels, and in a bar chart with value labels over its bars.

When the chart first shows, its marks fade in and rise 8 px, over 500 ms.
When the numbers change, the marks glide from the old values to the new ones
over 500 ms, and the words change at once. When the system asks for reduced
motion, the marks change at once as well.

A screen reader and the keyboard cannot reach the tooltip, so if the numbers
matter, show them as words too, with `value_labels` or in a table.

Example (`CartesianChart.inc`):

```cpp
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
```

The books lent by each shelf of a library in one month. `lent` holds the 4
numbers and `shelves` their 4 names. `books` is the one series, named Books
lent, with `{lent, 4}` as its values, and `{&books, 1}` hands the chart that
one series: where it is, and that there is 1. `.kind = CartesianKind::Bar`
draws bars, `.horizontal = true` lays them on their side, and
`.value_labels = true` writes each value past the end of its bar.

The shelves stand in a column at the left and the scale runs under the bars,
in steps of 100 up to 500, the round number past 420. The bars are green,
the theme's first chart color, since the series has no color and the chart
has no config. Each bar fills 80% of its shelf's share of the height: 10%
stays free on either side.

```cpp
enum class PolarKind : u8 {
  Pie, Radar, Radial
};
```

The marks a `PolarChart` draws. `Pie` cuts a circle into a slice for each
category. `Radar` draws a shape with a corner on each spoke. `Radial` draws a
ring for each category. `PolarChartProps` starts with `Pie`, and `PieChart`,
`RadarChart` and `RadialChart` set the kind for you.

```cpp
struct PolarChartProps {
  Slice<const ChartSeries> series;
  Slice<const Str> labels;
  PolarKind kind = PolarKind::Pie;
  f32 inner_radius = 0;
  bool value_labels = false;
  ChartConfig config;
  ChartFormat value_format = nullptr;
  ChartLabelFormat label_format = nullptr;
  Str classes;
  u64 data_revision = 0;
  Site site = {__builtin_FILE(), __builtin_LINE(), __builtin_COLUMN()};
};
```

Everything about one pie, radar or radial chart. Name the fields you set, as
in `{.series = {&books, 1}, .kind = PolarKind::Pie}`:

| Field | What it does | Default |
|---|---|---|
| `series` | The numbers. A pie or radial chart takes one series, with a value for each slice or ring: it draws only the first, and a debug build stops on a second. A radar chart takes several | none: always set it |
| `labels` | The names of the categories: the slices, the rings or the spokes | none |
| `kind` | A pie, a radar or rings: see `PolarKind` | `Pie` |
| `inner_radius` | Pie only: a hole in the middle, as a share of the radius from 0 to 1. `0.6f` leaves a ring 40% of the radius wide: a donut | `0`: no hole |
| `value_labels` | Pie only: each slice's value in its middle | `false` |
| `config` | Names and colors: by category label in a pie or radial chart, by series key in a radar chart. See `ChartConfig` | none |
| `value_format` | Your function that writes a value as words: see `ChartFormat` | none: 2.5 shows as 2.5 |
| `label_format` | Radar only: your function that writes the category in the tooltip's heading. See `ChartLabelFormat` | none |
| `classes` | Your own classes for the plot, added after its own. `"h-64"` makes the plot 256 px tall, and the circle grows with its shorter side | none |
| `data_revision` | As in `CartesianChartProps` | `0`: compare |
| `site` | As in `CartesianChartProps`: leave it as it is | the line that makes the props |

In a pie or radial chart, each slice or ring takes its name and color from
the config entry whose key is its label. Without one, it keeps its label and
takes a chart color of the theme by its place: the first slice green, the
second orange. The series' own `color` is not used.

```cpp
template<typename... Parts> Node* PolarChart(const PolarChartProps& p, const Parts&... parts);
```

Builds a pie, radar or radial chart and returns its node. Its parts are the
same as those of `CartesianChart`, `chart_tooltip()` and `chart_legend()`,
in any order after the props. The circle sits in the middle of the plot, as
large as the plot's shorter side allows. The tooltip sits in the top right
corner of the plot rather than beside the pointer.

When the chart first shows, its shape fades in and grows from 95% of its
size, over 500 ms.

Example (`PolarChart.inc`):

```cpp
#include "ui/layout.h"
#include "ui/components/charts.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  const f32 lent[] = {420, 250, 180, 150};
  const Str shelves[] = {"Fiction", "Children", "Science", "History"};
  const ChartSeries books{.label = "Books lent", .values = {lent, 4}};
  return PolarChart({.series = {&books, 1}, .labels = {shelves, 4}, .kind = PolarKind::Pie},
                    chart_legend());
}
```

The same books lent as above, as a pie: `.kind = PolarKind::Pie` cuts a
circle into 4 slices, one for each shelf. Each slice is as wide as its share
of all 1000 books, so Fiction, with 420, gets 42% of the circle. The slices
start at the top and go clockwise, in the theme's chart colors: Fiction
green, Children orange, Science purple and History blue. The pie's radius
is half the plot's 192 px less 6 px, so 90 px: the 6 px are room for a slice
to grow into under the pointer.

`chart_legend()` adds the legend under the pie: a square of each slice's
color beside its name. Its note is further down.

```cpp
enum class ChartCurve : u8 {
  Linear, Step, Natural
};
```

The shape of a line, and of the top of an area. `Linear` joins the values
with straight lines. `Step` keeps each value level until the next category,
then jumps, like the steps of a stair. `Natural` bends one smooth curve
through every value. `CartesianChartProps` starts with `Linear`.

```cpp
enum class ChartFill : u8 {
  Solid, Gradient
};
```

How an area is filled. `Solid` fills it with its color, with no line on top.
`Gradient` fades the color from 80% at the top of the area to 10% at its
bottom, and draws a line 2 px wide in the full color along its top.
`CartesianChartProps` starts with `Solid`.

```cpp
template<typename... Parts> Node* AreaChart(CartesianChartProps p, const Parts&... parts);
```

Builds a `CartesianChart` with `kind` set to `Area`: it fills the space
between each series' line and 0, or the series under it when `stacked` is
`true`. A `kind` you give it is replaced.

Without `stacked`, a later series is drawn over an earlier one, and a solid
fill hides the parts of the earlier area it covers. A `Gradient` fill, or a
color that lets the page show through, such as
`"color-mix(in oklab, var(--chart-2) 60%, transparent)"`, keeps them both in
sight.

Example (`AreaChart.inc`):

```cpp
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
```

Books and films lent each month, the films piled on the books. The series
have keys and no labels, so their names come from the config:
`{"books", "Books", "var(--chart-1)"}` names the series with
`.key = "books"` Books and colors it green. `ChartCurve::Natural` bends the
edges into smooth curves, and `ChartFill::Gradient` fades each area from its
line down.

With `.stacked = true` the films start where the books end: in Jun the books
reach 190 and the films 190 + 90 = 280, so the scale goes up to 300.

```cpp
struct ChartTooltip {
  ChartTooltipProps props;
};
```

The tooltip part that `chart_tooltip()` returns, to pass after a chart's
props, as in `BarChart(props, chart_tooltip())`. It holds a
`ChartTooltipProps`. A chart has one tooltip: given two, it keeps the props
of the last.

```cpp
struct ChartTooltipProps {
  ChartIndicator indicator = ChartIndicator::Dot;
  bool hide_label = false;
  bool cursor = true;
};
```

How the tooltip looks:

| Field | What it does | Default |
|---|---|---|
| `indicator` | The mark before each name: see `ChartIndicator` | `Dot` |
| `hide_label` | `true` leaves out the heading: the category, such as Apr, or in a pie or radial chart the series' label | `false` |
| `cursor` | In a bar chart, a soft shade over the category under the pointer (`bg-muted/50`). In a line or area chart, a thin upright line through it | `true` |

```cpp
enum class ChartIndicator : u8 {
  Dot, Line, Dashed, None
};
```

The mark before each name in the tooltip, in the color of its series or
slice. `Dot` is a square 10 px across with corners rounded 2 px, `Line` a
bar 4 px wide and 10 px tall, and `Dashed` an upright dashed line 10 px
tall. `None` leaves the mark out.

```cpp
inline ChartTooltip chart_tooltip(const ChartTooltipProps& p = {});
```

Makes the tooltip part from its props, all of which have defaults:
`chart_tooltip()` for the defaults, or
`chart_tooltip({.indicator = ChartIndicator::Line})` for bars as marks.

With it, the chart follows the pointer over the plot and picks what is
under it: the band of the bar it is in, the nearest point of a line, the
slice or ring under it, or the nearest spoke of a radar. The tooltip shows
that category as a heading, then a row for each series: its mark, its name
in a muted color and, at the right end of the row, its value. A pie or
radial chart has one series, so its tooltip shows the series' label as the
heading and one row, for the slice or ring.

The tooltip is a box at least 128 px wide, on the page color, with a faint
border, corners rounded 9 px and a large shadow. It sits 8 px to the right
of the category, or 8 px to its left when it would not fit (below or above
it, in a horizontal bar chart), and stays inside the plot. In a line or area
chart, each series also gets a dot 10 px across at that category, ringed in
the page color. In a pie chart, the slice under the pointer grows 6 px
outward.

```cpp
template<typename... Parts> Node* BarChart(CartesianChartProps p, const Parts&... parts);
```

Builds a `CartesianChart` with `kind` set to `Bar`. Each category gets a
band of the frame's width; 10% of the band stays free on either side, and
the bars of the series share the rest side by side. A `kind` you give it is
replaced.

Example (`BarChart.inc`):

```cpp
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
```

Book renewals in each month, made online or at the desk. The config names
the two series and colors them: Online green, and At the desk blue, the
theme's fourth chart color (`var(--chart-4)`). `.bar_radius = 4` rounds the
corners of each bar by 4 px.

`chart_tooltip()` makes the chart answer the pointer, and in the picture
the pointer rests in the middle of the plot, which falls in Apr. A shade
covers the band of Apr, and the tooltip beside it shows Apr, then Online 120
and At the desk 82, each after a square of its color.

```cpp
struct ChartLegend {
  ChartLegendProps props;
};
```

The legend part that `chart_legend()` returns, to pass after a chart's
props, as in `PieChart(props, chart_legend())`. It holds a
`ChartLegendProps`. A chart has one legend: given two, it keeps the props of
the last.

```cpp
struct ChartLegendProps {
  ChartLegendAlign vertical_align = ChartLegendAlign::Bottom;
  bool hide_icon = false;
};
```

Where the legend goes and what it shows:

| Field | What it does | Default |
|---|---|---|
| `vertical_align` | Above or below the plot: see `ChartLegendAlign` | `Bottom` |
| `hide_icon` | `true` leaves out the colored squares, so only the names show | `false` |

```cpp
enum class ChartLegendAlign : u8 {
  Bottom, Top
};
```

`Bottom` puts the legend under the plot, 12 px below it (`pt-3`), and `Top`
puts it above the plot, 12 px over it (`pb-3`). The line chart below sets
`Top`, so its legend reads before the lines, like a title.

```cpp
inline ChartLegend chart_legend(const ChartLegendProps& p = {});
```

Makes the legend part from its props, all of which have defaults:
`chart_legend()` puts a legend under the plot. The legend is a row of
entries, centered, with 16 px between them (`gap-4`), and it wraps onto more
rows when it does not fit. Each entry is a square 8 px across in its color,
with corners rounded 2 px, then 6 px of space and the name. A bar, line,
area or radar chart lists its series; a pie or radial chart lists its
categories.

```cpp
template<typename... Parts> Node* LineChart(CartesianChartProps p, const Parts&... parts);
```

Builds a `CartesianChart` with `kind` set to `Line`: a line 2 px wide
through the values of each series, the first category at the left edge of
the frame and the last at its right edge. The plot keeps 12 px at the right
of the frame, so the name of the last category fits. A `kind` you give it is
replaced.

Example (`LineChart.inc`):

```cpp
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
```

Visits to a library's website in each month of this year and of last year.
The series have labels and there is no config, so they take the theme's
first two chart colors: This year green and Last year orange.
`.dots = true` puts a dot 6 px across on each value, and
`chart_legend({.vertical_align = ChartLegendAlign::Top})` puts the legend
above the plot.

With 12 months, the row under the plot names only 6, spread evenly: Jan,
Mar, May, Jul, Sep and Dec.

```cpp
template<typename... Parts> Node* PieChart(PolarChartProps p, const Parts&... parts);
```

Builds a `PolarChart` with `kind` set to `Pie`. Each value gets a slice as
wide as its share of the total, starting at the top and going clockwise; a
value of 0 or less gets no slice. With `value_labels`, each slice shows its
value in the page color, at 65% of the radius, or halfway across the ring
of a donut. A `kind` you give it is replaced.

Example (`PieChart.inc`):

```cpp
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
```

One week of a librarian's 30 hours, by task, as a donut.
`.inner_radius = 0.6f` leaves a hole in the middle, 60% of the radius, and
`.value_labels = true` writes each value in its piece.

`.value_format` is your function that writes those values: here a lambda
that gets its own `Ui` as `u` and the value as `h`, and returns
`fmt("%g h", h)`, so 14 shows as 14 h. A lambda that captures nothing,
written with `[]`, turns into the plain pointer to a function the field
holds.

```cpp
template<typename... Parts> Node* RadarChart(PolarChartProps p, const Parts&... parts);
```

Builds a `PolarChart` with `kind` set to `Radar`: a spoke for each category,
spread evenly around the center with the first pointing up, and for each
series a filled shape with a corner on each spoke, as far out as its value.
The scale runs from 0 at the center to a round number at the edge, as in a
bar chart: with values up to 9, the edge is 10. A `kind` you give it is
replaced.

A series needs at least 3 values, all of them finite numbers, or it draws
nothing. A series with fewer values than the categories joins only its own
spokes: 3 values on 5 spokes make a triangle over the first 3.

The chart draws only the shapes: no spokes, no rings and no names. With
`chart_tooltip()`, the tooltip names the spoke nearest the pointer and shows
each series' value on it.

Example (`RadarChart.inc`):

```cpp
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
```

Two readers' marks out of 10 for five kinds of book. The spokes are, from
the top and clockwise, Fiction, History, Poetry, Science and Travel. Ana's
shape is solid green. Ben's `.color` is 60% the theme's second chart color,
an orange, and 40% `transparent`, so Ana's shape shows through his:
`"color-mix(in oklab, var(--chart-2) 60%, transparent)"`. Ben's shape is
drawn after Ana's, and without that mix it would hide hers wherever they
overlap.

```cpp
template<typename... Parts> Node* RadialChart(PolarChartProps p, const Parts&... parts);
```

Builds a `PolarChart` with `kind` set to `Radial`: a ring for each category,
the first in the middle and each next one around it, all equally wide. The
first ring has no hole, so it is a slice of the disc in the middle. Each
ring's arc starts at the top and goes clockwise, as far as its value's share
of the largest value: the largest makes a full circle, and half of it a half
circle. A `kind` you give it is replaced.

Example (`RadialChart.inc`):

```cpp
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
```

Books read this year by three readers, listed from the fewest to the most so
that the full circle is on the outside. Ana's 12 is the largest value, so
her ring, the outermost, goes all the way round. Ben's 9 is three quarters
of 12, so his ring stops at 9 o'clock, and Chen's 7, in the middle, sweeps
7/12 of a turn, to 7 o'clock.
