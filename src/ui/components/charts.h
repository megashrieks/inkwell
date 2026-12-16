#pragma once
// Opt-in charts, after the registry's. Views are consumed during the call, including stack samples.
//   f32 values[] = {12, 97, 40};
//   ChartSeries sales{"Sales", {values, 3}};
//   BarChart({.series = {&sales, 1}}, chart_tooltip(), chart_legend());
// Tooltip and legend are parts, passed after the props in any order. A chart
// without chart_tooltip() has no hover layer (no cursor, active dots, tooltip
// or sector emphasis); one without chart_legend() has no legend. AreaChart,
// BarChart and LineChart set the kind of a CartesianChart; PieChart,
// RadarChart and RadialChart that of a PolarChart.
// Use classes on the plot to size it. Pie/radial charts use one series: each
// sample is a sector/ring. Radar and Cartesian charts share one domain across series.
// Short radar series connect only their available spokes on the longest series' category grid.
//   PieChart({.series = {&sales, 1}, .inner_radius = 0.4f}, chart_tooltip({.hide_label = true}));
// A config names series (by key) and pie/radial categories (by label) and
// gives each a color, typically a theme token. The chart root also sets
// --color-<key> to it so classes elsewhere in the chart can use it.
//   const ChartConfigEntry config[] = {{"desktop", "Desktop", "var(--chart-1)"},
//                                      {"mobile", "Mobile", "var(--chart-2)"}};
//   ChartSeries rows[] = {{.values = {desktop, 6}, .key = "desktop"}, {.values = {mobile, 6}, .key = "mobile"}};
//   AreaChart({.series = {rows, 2}, .labels = {months, 6}, .curve = ChartCurve::Natural,
//                  .fill = ChartFill::Gradient, .stacked = true, .config = {config, 2}},
//             chart_tooltip({.indicator = ChartIndicator::Line}), chart_legend());
// Finite samples contribute to the numeric axis; a missing line/area sample
// breaks its run and nonpositive pie weights occupy no angle. Tooltips use
// category labels (or one-based indices) and the original sample values;
// stacked marks, active dots and labels sit on the running totals, summed in
// f64 so stacks of large samples stay finite.
// Oversize plots scale their coverage for display. Multi-series marks
// share one chart texture; grouped bars integrate disjoint bands before
// blending. Sectors of one ink share a mask. Hover does not rerasterize
// unchanged marks or allocate once warm; a hovered pie sector grows by
// redrawing that one sector in a separate mask.
// Marks fade (and slide or zoom) in when a chart mounts. When the samples
// change, marks ease from what they showed to the new values (and domain)
// over 500ms, paced by the frame clock: an idle chart schedules no frames.
// Labels, ticks and the tooltip move at once.
// Axis labels sit in gutters inside the plot, on the side they render: value
// ticks left of vertical charts and categories left of horizontal bars, as
// wide as the widest label (or axis_width), and the other axis in a 24px row
// underneath. Value labels past a bar's end get room on that side. The
// tooltip sits beside the hovered category and stays inside the plot.
// Samples/labels/colors are snapshotted together. Unversioned inputs are
// compared by value. For O(1) validation of immutable or versioned models
// set data_revision and bump it whenever any input data changes.
#include "ui/charts/composite_internal.h"
#include "ui/components/common.h"

namespace iw::ui::components {

struct ChartSeries {
  Str label;  // defaults to the config label of key
  Slice<const f32> values;
  Str color;  // Line, area, bar or radar ink; defaults to the config color of key, then --chart-N.
  Str key;
};
// The display name and color of a series key or pie/radial category label.
struct ChartConfigEntry {
  Str key, label, color;
};
using ChartConfig = Slice<const ChartConfigEntry>;
// Value text for tooltips, value labels and the value axis (default "%g").
using ChartFormat = Str (*)(f64 value);
// Category text for the category axis and the tooltip heading.
using ChartLabelFormat = Str (*)(Str label);

enum class CartesianKind : u8 { Area, Bar, Line };
enum class PolarKind : u8 { Pie, Radar, Radial };
// Step holds each value until the next category; Natural is a smooth spline through every sample.
enum class ChartCurve : u8 { Linear, Step, Natural };
// Gradient areas fade from 80% to 10% of their ink from the top to the bottom
// of the area, under a solid line.
enum class ChartFill : u8 { Solid, Gradient };
enum class ChartIndicator : u8 { Dot, Line, Dashed, None };

struct ChartTooltipProps {
  ChartIndicator indicator = ChartIndicator::Dot;
  bool hide_label = false;  // no category heading
  bool cursor = true;       // a band (bars) or line at the hovered category
};
// The tooltip part: the registry's ChartTooltip with ChartTooltipContent.
struct ChartTooltip {
  ChartTooltipProps props;
};
inline ChartTooltip chart_tooltip(const ChartTooltipProps& p = {}) { return {p}; }

enum class ChartLegendAlign : u8 { Bottom, Top };
struct ChartLegendProps {
  ChartLegendAlign vertical_align = ChartLegendAlign::Bottom;
  bool hide_icon = false;
};
// The legend part: the registry's ChartLegend with ChartLegendContent.
struct ChartLegend {
  ChartLegendProps props;
};
inline ChartLegend chart_legend(const ChartLegendProps& p = {}) { return {p}; }

struct CartesianChartProps {
  Slice<const ChartSeries> series;
  Slice<const Str> labels;
  CartesianKind kind = CartesianKind::Line;
  ChartCurve curve = ChartCurve::Linear;  // lines and areas
  ChartFill fill = ChartFill::Solid;      // areas
  bool horizontal = false;                // bars
  bool stacked = false;                   // bars stack by sign; areas and lines add up
  bool dots = false;                      // a dot at each line or area sample
  bool value_labels = false;              // each sample's value next to its mark
  bool grid = true, axes = true;          // value grid lines; tick and category labels
  f32 bar_radius = 0;                     // corner radius, logical px; stacks round their outer ends only
  // The axis gutter left of the plot (value ticks, or the categories of
  // horizontal bars), logical px. 0 fits the widest label.
  f32 axis_width = 0;
  ChartConfig config;
  ChartFormat value_format = nullptr;
  ChartLabelFormat label_format = nullptr;
  Str classes;
  u64 data_revision = 0;
  Site site = {__builtin_FILE(), __builtin_LINE(), __builtin_COLUMN()};
};
struct PolarChartProps {
  Slice<const ChartSeries> series;
  Slice<const Str> labels;
  PolarKind kind = PolarKind::Pie;
  f32 inner_radius = 0;       // fraction of plot radius (pie/donut)
  bool value_labels = false;  // pie: each sector's value at its middle
  ChartConfig config;
  ChartFormat value_format = nullptr;
  ChartLabelFormat label_format = nullptr;
  Str classes;
  u64 data_revision = 0;
  Site site = {__builtin_FILE(), __builtin_LINE(), __builtin_COLUMN()};
};

namespace chart_detail {
using namespace iw::ui::charts::detail;

// A series as plotted: its upper edge (the samples, or their running totals)
// and, when stacked, its lower edge.
struct PlotRow {
  Slice<const f64> lower, upper;
};

// Render options the interaction layer reads.
struct ChartLook {
  ChartTooltipProps tooltip;
  ChartFormat value_format = nullptr;
  ChartLabelFormat label_format = nullptr;
};

struct ChartModel {
  Slice<const ChartSeries> series;
  Slice<const Str> labels;
  u32 count = 0;
  Mark mark = Mark::Line;
  f32 hole = 0;
  bool horizontal = false;
  f64 low = 0, high = 1;         // value domain
  Slice<const PlotRow> plots;    // per series
  Slice<const Str> names, inks;  // per series (cartesian, radar) or category (pie, radial)
  const ChartLook* look = nullptr;
};

inline Str chart_color(u32 i) {
  static constexpr Str tokens[] = {"var(--chart-1)", "var(--chart-2)", "var(--chart-3)", "var(--chart-4)", "var(--chart-5)"};
  return tokens[i % IW_COUNT(tokens)];
}
inline bool sectors(Mark mark) { return mark == Mark::Pie || mark == Mark::Radial; }
inline Str category(const ChartModel& m, u32 i) {
  return i < m.labels.len && m.labels[i].len() ? m.labels[i] : fmt("%u", i + 1);
}
inline Str category_text(const ChartModel& m, u32 i) {
  Str s = category(m, i);
  return m.look && m.look->label_format ? m.look->label_format(s) : s;
}
inline Str value_text(const ChartModel& m, f64 v) {
  return m.look && m.look->value_format ? m.look->value_format(v) : fmt("%g", v);
}
// Series k, or category k of a pie/radial chart.
inline Str entry_name(const ChartModel& m, u32 k) {
  if (k < m.names.len) return m.names[k];
  return sectors(m.mark) ? category(m, k) : m.series[k].label;
}
inline Str entry_ink(const ChartModel& m, u32 k) {
  if (k < m.inks.len) return m.inks[k];
  return !sectors(m.mark) && m.series[k].color.len() ? m.series[k].color : chart_color(k);
}
inline Slice<const f64> series_tops(const ChartModel& m, u32 k) { return m.plots[k].upper; }
inline const ChartConfigEntry* config_entry(ChartConfig config, Str key) {
  if (!key.len()) return nullptr;
  for (const auto& e : config) if (e.key == key) return &e;
  return nullptr;
}

struct ChartRows {
  Ui& ui;
  iw::ui::detail::Region* region = nullptr;
  Slice<const ChartSeries> series;
  Slice<const Str> labels;
  Slice<const f64> ends;
  Slice<const PlotRow> plots;
  Slice<const f64> extents;  // stacked bars: each category's lowest and highest segment end
  u64 revision = 0;
  uintptr_t row_source = 0, label_source = 0;
  usize source_labels = 0;
  u32 count = 0;
  u32 generation = 0;  // bumped by every new snapshot
  f64 low = 0, high = 0;
  Mark mark = Mark::Line;
  bool stacked = false;
  explicit ChartRows(Ui& view) : ui(view) {}
  ~ChartRows() { iw::ui::detail::retain_region_data(ui, region, nullptr); }
};

inline ChartRows* capture_rows(Slice<const ChartSeries> rows, Slice<const Str> labels,
                               Mark mark, bool stacked, u64 revision, Site site) {
  namespace tree = iw::ui::detail;
  Ui& ui = current_ui();
  auto* slot = tree::hook_get(ui, site, tree::HookKind::Subscription, tree::type_tag<ChartRows>());
  auto& r = slot->value ? *static_cast<ChartRows*>(slot->value) : *tree::hook_construct<ChartRows>(ui, slot, ui);
  stacked = stacked && !sectors(mark);
  bool same = r.region && r.mark == mark && r.stacked == stacked && r.series.len == rows.len && revision == r.revision;
  if (same && revision && !tree::verifying(ui))
    same = r.row_source == (uintptr_t)rows.data && r.label_source == (uintptr_t)labels.data && r.source_labels == labels.len;
  if (same && !revision) {
    same = r.labels.len == min(labels.len, (usize)r.count);
    for (usize i = 0; same && i < r.labels.len; ++i) same = r.labels[i] == labels[i];
    for (usize i = 0; same && i < rows.len; ++i) {
      const auto& a = rows[i]; const auto& b = r.series[i];
      same = a.label == b.label && a.color == b.color && a.key == b.key && equal_chart_slice(a.values, b.values);
    }
  }
  if (!same && !tree::verifying(ui)) {
    r.row_source = (uintptr_t)rows.data; r.label_source = (uintptr_t)labels.data; r.source_labels = labels.len;
    usize n = 0, chars = 0;
    r.count = 0;
    for (const auto& s : rows) {
      IW_CHECK(s.values.len <= UINT32_MAX);
      r.count = max(r.count, (u32)s.values.len);
      IW_CHECK(!__builtin_add_overflow(n, s.values.len, &n));
      IW_CHECK(!__builtin_add_overflow(chars, s.label.len(), &chars) && !__builtin_add_overflow(chars, s.color.len(), &chars) &&
               !__builtin_add_overflow(chars, s.key.len(), &chars));
    }
    labels.len = min(labels.len, (usize)r.count);
    for (Str label : labels) IW_CHECK(!__builtin_add_overflow(chars, label.len(), &chars));
    usize bytes = 1;
    auto add = [&](usize count, usize size) {
      usize part;
      IW_CHECK(!__builtin_mul_overflow(count, size, &part) && !__builtin_add_overflow(bytes, part, &bytes));
    };
    const bool split = stacked && mark == Mark::Bar;
    const usize ends_len = sectors(mark) ? r.count : 0, extents_len = split ? 2 * (usize)r.count : 0;
    // 8-aligned parts first, then the samples, then the text.
    add(rows.len, sizeof(ChartSeries)); add(rows.len, sizeof(PlotRow)); add(labels.len, sizeof(Str));
    add(ends_len, sizeof(f64)); add(extents_len, sizeof(f64)); add(n, (stacked ? 2 : 1) * sizeof(f64));
    add(n, sizeof(f32)); add(chars, 1);
    auto* dest = (ChartSeries*)tree::replace_region_data(ui, r.region, bytes);
    auto* plots = (PlotRow*)(dest + rows.len);
    auto* names = (Str*)(plots + rows.len);
    auto* ends = (f64*)(names + labels.len);
    auto* extents = ends + ends_len;
    auto* edges = extents + extents_len;
    auto* samples = (f32*)(edges + (stacked ? 2 : 1) * n);
    char* text = (char*)(samples + n);
    auto copy = [&](Str s) -> Str {
      if (!s.len()) return {};
      char* start = text;
      memcpy(text, s.ptr, s.len()); text += s.len();
      return {start, s.len()};
    };
    r.low = r.high = 0;
    auto extend = [&](f64 v) {
      if (__builtin_isfinite(v)) { r.low = min(r.low, v); r.high = max(r.high, v); }
    };
    for (usize i = 0; i < extents_len; i += 2) extents[i] = __builtin_inf(), extents[i + 1] = -__builtin_inf();
    ArenaScope scope(scratch());
    f64* positive = stacked ? (f64*)arena_alloc_zero(scratch(), (r.count + 1) * sizeof(f64), alignof(f64)) : nullptr;
    f64* negative = stacked ? (f64*)arena_alloc_zero(scratch(), (r.count + 1) * sizeof(f64), alignof(f64)) : nullptr;
    for (usize k = 0; k < rows.len; ++k) {
      auto v = rows[k].values;
      if (v.len) memcpy(samples, v.data, v.len * sizeof(f32));
#ifdef IW_TEST_CHART_SNAPSHOT
      IW_TEST_CHART_SNAPSHOT(v.len);
#endif
      dest[k] = {copy(rows[k].label), {samples, v.len}, copy(rows[k].color), copy(rows[k].key)};
      if (stacked) {
        stack_series(dest[k].values, positive, negative, split, edges, edges + v.len);
        plots[k] = {{edges, v.len}, {edges + v.len, v.len}};
        for (usize i = 0; split && i < v.len; ++i)
          if (__builtin_isfinite(edges[i]) && __builtin_isfinite(edges[v.len + i])) {
            extents[2 * i] = min(extents[2 * i], min(edges[i], edges[v.len + i]));
            extents[2 * i + 1] = max(extents[2 * i + 1], max(edges[i], edges[v.len + i]));
          }
        for (usize i = 0; i < 2 * v.len; ++i) extend(edges[i]);
        edges += 2 * v.len;
      } else {
        for (usize i = 0; i < v.len; ++i) extend(edges[i] = samples[i]);
        plots[k] = {{}, {edges, v.len}};
        edges += v.len;
      }
      samples += v.len;
    }
    for (usize i = 0; i < labels.len; ++i) names[i] = copy(labels[i]);
    if (sectors(mark) && rows.len) {
      PieSweep sweep(dest[0].values);
      for (u32 i = 0; i < r.count; ++i) {
        f32 v = dest[0].values[i];
        if (mark == Mark::Radial) ends[i] = __builtin_isfinite(v) && r.high > 0 ? max((f64)v, 0.0) / r.high : 0;
        else { f64 start; sweep.next(v, &start, &ends[i]); }
      }
    }
    r.series = {dest, rows.len}; r.labels = {names, labels.len};
    r.ends = {ends, ends_len};
    r.plots = {plots, rows.len};
    r.extents = {extents, extents_len};
    r.revision = revision; r.mark = mark; r.stacked = stacked;
    ++r.generation;
  } else if (!same) {
    tree::verify_mismatch(ui, site, "Chart data changed without a render");
    return nullptr;
  }
  tree::pin_region(ui, r.region);
  return &r;
}

struct Interaction {
  const ChartModel* model;
  const f64* ends;   // pie cumulative turns or radial fractions
  f32 pad = 0;       // logical px the hit area reaches past the frame, for edge dots
  Shape emphasis;    // pie: a hovered sector's shape
  iw::ui::detail::Region* source = nullptr;
};
// local: frame px; w, h: the frame's size. Cartesian picks clamp to the end
// categories, so dots overhanging the frame still pick theirs.
inline i32 hit_sample(const Interaction& p, V2 local, f32 w, f32 h) {
#ifdef IW_TEST_CHART_PICK
  IW_TEST_CHART_PICK(p.model);
#endif
  const ChartModel& m = *p.model;
  if (!m.count || w <= 0 || h <= 0) return -1;
  if (sectors(m.mark) || m.mark == Mark::Radar) {
    if (local.x < 0 || local.y < 0 || local.x >= w || local.y >= h) return -1;
    V2 d = local - V2{w * 0.5f, h * 0.5f};
    // A pie rests inside the plot by the room its hovered sector grows into.
    const f32 radius = min(w, h) * 0.5f - (m.mark == Mark::Pie ? kPieGrow : 0);
    if (radius <= 0) return -1;
    f32 r = length(d) / radius;
    if (r > 1 || (m.mark == Mark::Pie && r < m.hole)) return -1;
    f64 turn = atan2((f64)d.x, -(f64)d.y) / 6.2831853071795864769;
    turn -= floor(turn);
    if (m.mark == Mark::Radar) return (i32)((u32)floor(turn * m.count + 0.5) % m.count);
    if (m.mark == Mark::Radial) {
      u32 i = min((u32)(r * m.count), m.count - 1);
      return turn < p.ends[i] ? (i32)i : -1;
    }
    u32 a = 0, b = m.count;
    while (a < b) {
      u32 mid = a + (b - a) / 2;
      if (turn < p.ends[mid]) b = mid;
      else a = mid + 1;
    }
    return a < m.count ? (i32)a : -1;
  }
  f64 t = clamp(m.horizontal ? (f64)local.y / h : (f64)local.x / w, 0.0, 1.0);
  return (i32)min(m.count - 1, (u32)(m.mark == Mark::Bar ? t * m.count : floor(t * (m.count - 1) + 0.5)));
}

// Category i's center along the category axis, 0..1.
inline f64 category_center(const ChartModel& m, u32 i) {
  return m.mark == Mark::Bar ? (i + 0.5) / m.count : m.count == 1 ? 0.5 : (f64)i / (m.count - 1);
}
// v along the value axis, 0 at the low end.
inline f64 value_at(const ChartModel& m, f64 v) {
  return m.high > m.low ? (v - m.low) / (m.high - m.low) : 0.5;
}
inline Str percent(f64 t) { return fmt("%g%%", 100 * t); }

struct RestingPointer {
  Ref<Element*> leaf;
  V2 window;
  bool inside = false;
};

inline void update_sample(const Interaction& p, Element* leaf, const Document* doc, V2 window, StateHandle<i32> active) {
  V2 local;
  i32 next = leaf && element_local_point(leaf, doc, window, &local)
      ? hit_sample(p, local - V2{p.pad, p.pad}, leaf->rect.w() - 2 * p.pad, leaf->rect.h() - 2 * p.pad) : -1;
  if (next != active.get()) active.set(next);
}

inline Node* tooltip_row(const ChartModel& m, Str name, Str ink, f64 value, u32 key) {
  const ChartIndicator kind = m.look ? m.look->tooltip.indicator : ChartIndicator::Dot;
  Node* indicator = kind == ChartIndicator::Dot ? div("size-2.5 shrink-0 rounded-[2px] bg-(--chart-ink)")
      : kind == ChartIndicator::Line ? div("h-2.5 w-1 shrink-0 rounded-[2px] bg-(--chart-ink)")
      : kind == ChartIndicator::Dashed ? div("h-2.5 w-0 shrink-0 border-[1.5px] border-dashed border-(--chart-ink)")
      : nullptr;
  if (indicator) indicator->data("slot", "chart-indicator");
  return div("flex w-full items-center gap-2", indicator,
                div("flex flex-1 items-center justify-between gap-4 leading-none",
                       txt("text-muted-foreground", name),
                       txt("font-mono font-medium tabular-nums text-foreground", value_text(m, value))))
      ->var("--chart-ink", ink)->key(key);
}

// Places the measured tooltip beside the active category, on the other side
// when it does not fit, then clamps it into the plot. Its parent is the
// overlay, which covers the frame; the frame sits in the gutter row, which
// covers the plot.
inline void place_tooltip(Element* tip, const ChartModel& m, i32 index) {
  Element* frame = tip->parent ? tip->parent->parent : nullptr;
  Element* row = frame ? frame->parent : nullptr;
  if (!row || index < 0 || (u32)index >= m.count) return;
  const V2 at{frame->rect.x0 + row->rect.x0, frame->rect.y0 + row->rect.y0};
  const f32 fw = frame->rect.w(), fh = frame->rect.h(), pw = row->rect.w(), ph = row->rect.h();
  const f32 w = tip->rect.w(), h = tip->rect.h(), gap = 8;
  const f32 c = (f32)category_center(m, (u32)index) * (m.horizontal ? fh : fw);
  f32 x = fw - w, y = 0;
  if (sectors(m.mark) || m.mark == Mark::Radar) {
  } else if (m.horizontal) {
    y = c + gap;
    if (at.y + y + h > ph) y = c - gap - h;
  } else {
    x = c + gap;
    if (at.x + x + w > pw) x = c - gap - w;
  }
  // The near edge wins when the tooltip is larger than the plot.
  x = max(min(x, pw - at.x - w), -at.x);
  y = max(min(y, ph - at.y - h), -at.y);
  tip->set_offset({x, y});
}

inline Node* overlay_component(const Interaction& p) {
  auto active = use_state(-1);
  auto resize = use_state(0u);
  auto leaf = use_ref((Element*)nullptr);
  auto tip_ref = use_ref((Element*)nullptr);
  auto pointer = use_ref(RestingPointer{leaf, {}});
  struct Events {
    Interaction p; StateHandle<i32> active; StateHandle<u32> resize; Ref<RestingPointer> pointer; Ref<Element*> tip; Document* doc;
  };
  auto* events = alloc<Events>(1);
  *events = {p, active, resize, pointer, tip_ref, document()};
  use_layout_effect(chart_callback([events] {
    const auto& at = events->pointer.get();
    if (at.inside) update_sample(events->p, at.leaf.get(), events->doc, at.window, events->active);
  }), p.model, resize.get());
  const i32 index = active.get();
  use_layout_effect(chart_callback([events] {
    if (Element* tip = events->tip.get()) place_tooltip(tip, *events->p.model, events->active.get());
  }), p.model, index);
  const ChartModel& m = *p.model;
  const ChartTooltipProps tooltip = m.look ? m.look->tooltip : ChartTooltipProps{};
  const bool live = index >= 0 && (u32)index < m.count;
  Node *tip = nullptr, *cursor = nullptr, *dots = nullptr, *emphasis = nullptr;
  if (m.mark == Mark::Pie) {
    // Always mounted, so hovering only swaps the one sector it draws.
    u32* member = alloc<u32>(1);
    *member = live ? (u32)index : 0;
    emphasis = component(mask_component, MaskInput{p.emphasis, {{}, {}, {p.ends, m.count}, {}}, {member, live ? 1u : 0u},
                                              live ? entry_ink(m, (u32)index) : Str("transparent"), 0, p.source});
  }
  if (live) {
    const u32 at = (u32)index;
    const bool polar = sectors(m.mark) || m.mark == Mark::Radar;
    const f64 t = polar ? 0 : category_center(m, at);
    if (m.mark == Mark::Bar) {
      const Str cls = m.horizontal ? Str("absolute inset-x-0 top-(--chart-cursor) h-(--chart-band) bg-muted/50")
                                   : Str("absolute inset-y-0 left-(--chart-cursor) w-(--chart-band) bg-muted/50");
      if (tooltip.cursor)
        cursor = div(cls)->var("--chart-cursor", percent((f64)at / m.count))->var("--chart-band", percent(1.0 / m.count));
    } else if (!polar) {
      if (tooltip.cursor)
        cursor = div("absolute inset-y-0 left-(--chart-cursor) border-l border-border")->var("--chart-cursor", percent(t));
      dots = map(m.series, [&](const ChartSeries&, u32 k) -> Node* {
        auto tops = series_tops(m, k);
        if (at >= tops.len || !__builtin_isfinite(tops[at])) return nullptr;
        return div("absolute z-20 left-(--chart-x) top-(--chart-y) size-2.5 -translate-x-1/2 -translate-y-1/2 "
                      "rounded-full border-2 border-background bg-(--chart-ink)")
            ->var("--chart-x", percent(t))->var("--chart-y", percent(1 - value_at(m, tops[at])))
            ->var("--chart-ink", entry_ink(m, k))->data("slot", "chart-active-dot")->key(k);
      });
    }
    Node* heading = nullptr;
    Node* rows;
    if (sectors(m.mark)) {
      if (!tooltip.hide_label && m.series.len && m.series[0].label.len()) heading = txt("font-medium", m.series[0].label);
      const f32 v = m.series.len && at < m.series[0].values.len ? m.series[0].values[at] : __builtin_nanf("");
      rows = __builtin_isfinite(v) ? tooltip_row(m, entry_name(m, at), entry_ink(m, at), v, 0) : nullptr;
    } else {
      if (!tooltip.hide_label) heading = txt("font-medium", category_text(m, at));
      rows = map(m.series, [&](const ChartSeries& series, u32 k) -> Node* {
        if (at >= series.values.len || !__builtin_isfinite(series.values[at])) return nullptr;
        return tooltip_row(m, entry_name(m, k), entry_ink(m, k), series.values[at], k);
      });
    }
    tip = div("absolute left-0 top-0 z-20 grid min-w-32 items-start gap-1.5 rounded-lg border "
                 "border-border/50 bg-background px-2.5 py-1.5 text-xs shadow-xl",
                 heading, div("grid gap-1.5", rows))
        ->role("tooltip")->data("slot", "chart-tooltip")->ref(tip_ref);
  }
  // The pointer lands on the hit area, which reaches past the frame as far as
  // edge dots do. No z-index: the grown sector and the cursor paint under
  // the marks, the tooltip and dots above them.
  Node* hit = div(p.pad > 0 ? Str("absolute -inset-1 pointer-events-auto") : Str("absolute inset-0 pointer-events-auto"))
      ->data("slot", "chart-hit")->ref(leaf)
      ->on(EventType::PointerMove, chart_callback([events](Event& e) {
        auto& at = events->pointer.get();
        // Layout can notify before this render's layout effects. Signal a
        // repick; never borrow a render's model from the persistent observer.
        if (!at.inside) layout_observe(e.current, chart_callback([resize = events->resize](Element*) {
          if (resize.alive()) resize.set(resize.get() + 1);
        }));
        at.window = e.pos;
        at.inside = true;
        update_sample(events->p, e.current, events->doc, e.pos, events->active);
      }))->on_pointer_leave(chart_callback([events] {
        auto& at = events->pointer.get();
        at.inside = false;
        if (auto* el = at.leaf.get()) layout_observe(el, nullptr);
        if (events->active.get() >= 0) events->active.set(-1);
      }));
  return div("pointer-events-none absolute inset-0 w-full h-full", hit, emphasis, cursor, dots, tip)
      ->data("slot", "chart-interaction");
}

struct ChartOptions {
  Mark mark = Mark::Line;
  LineShape curve = LineShape::Linear;
  f32 hole = 0, radius = 0, axis_width = 0;
  bool horizontal = false, stacked = false, gradient = false, dots = false, value_labels = false;
  bool grid = true, axes = true;
  bool tooltip = false, legend = false;
  ChartLegendProps legend_props;
  ChartLook look;
  ChartConfig config;
  Str classes;
  u64 revision = 0;
  Site site;
};

// One raster layer of a series: its fill, its outline or its dots.
struct SeriesLayer {
  Mark mark;
  bool fade;
};
inline u32 series_layers(const ChartOptions& o, SeriesLayer* out) {
  u32 n = 0;
  if (o.mark == Mark::Area) {
    out[n++] = {Mark::Area, o.gradient};
    if (o.gradient) out[n++] = {Mark::Line, false};
  } else out[n++] = {o.mark, false};
  if (o.dots && (o.mark == Mark::Area || o.mark == Mark::Line)) out[n++] = {Mark::Dots, false};
  return n;
}

// Grid lines inside the frame, and the tick labels under horizontal charts,
// centered on their lines. Vertical charts label their ticks in the gutter.
inline Node* value_axis(const ChartModel& m, TickRange ticks, const ChartOptions& o) {
  const bool horizontal = m.horizontal;
  return repeat(ticks.count, [&](u32 i) {
    const f64 t = ticks.count > 1 ? (f64)i / (ticks.count - 1) : 0.5;
    // The far edge's line sits just inside the frame.
    const bool edge = ticks.count > 1 && (horizontal ? i + 1 == ticks.count : i == 0);
    Str line = !o.grid ? Str()
        : horizontal ? (edge ? Str("absolute inset-y-0 right-0 border-r border-border")
                             : Str("absolute inset-y-0 left-(--chart-pos) border-l border-border"))
                     : (edge ? Str("absolute inset-x-0 bottom-0 border-b border-border")
                             : Str("absolute inset-x-0 top-(--chart-pos) border-t border-border"));
    Str label = o.axes && horizontal
        ? Str("absolute top-full left-(--chart-pos) -translate-x-1/2 pt-1.5 whitespace-nowrap text-xs text-muted-foreground")
        : Str();
    Str pos = percent(horizontal ? t : 1 - t);
    return fragment(line.len() ? div(line)->var("--chart-pos", pos) : nullptr,
                       label.len() ? div(label, value_text(m, ticks.at(i)))->var("--chart-pos", pos) : nullptr)->key(i);
  });
}

// The categories the axis labels: at most six, spread evenly.
inline u32 shown_categories(u32 count) { return min(count, 6u); }
inline u32 shown_category(u32 count, u32 j) {
  const u32 shown = shown_categories(count);
  return shown > 1 ? (u32)((u64)j * (count - 1) / (shown - 1)) : 0;
}
// Category labels under vertical charts, centered on their categories.
inline Node* category_axis(const ChartModel& m) {
  return repeat(shown_categories(m.count), [&](u32 j) {
    const u32 i = shown_category(m.count, j);
    return div("absolute top-full left-(--chart-pos) -translate-x-1/2 pt-1.5 whitespace-nowrap text-xs text-muted-foreground",
                  category_text(m, i))->var("--chart-pos", percent(category_center(m, i)))->key(i);
  });
}
// A label in the left gutter, which is as tall as the frame: in flow, so the
// widest one sizes the gutter, and centered on its line pos (0..1, top down).
inline Node* gutter_label(Str text, f64 pos, u32 key) {
  return div("relative h-0 top-(--chart-pos)",
                div("-translate-y-1/2 whitespace-nowrap pr-2 text-right text-xs text-muted-foreground", text))
      ->var("--chart-pos", percent(pos))->key(key);
}
// Each sample's value beside its mark: past a bar's end (inside its segment
// when stacked), above a line or area point.
inline Node* cartesian_labels(const ChartModel& m, bool stacked) {
  const u32 n = (u32)m.series.len;
  return repeat(n, [&](u32 k) {
    auto values = m.series[k].values;
    return repeat((u32)values.len, [&](u32 i) -> Node* {
      const f32 v = values[i];
      if (!__builtin_isfinite(v)) return nullptr;
      const f64 top = series_tops(m, k)[i];
      f64 along = category_center(m, i), across = value_at(m, top);
      Str cls;
      if (m.mark == Mark::Bar) {
        Band b = band_at(0, 1, i, m.count);
        const f32 pad = (b.end - b.start) * 0.1f;
        b = band_at(b.start + pad, b.end - pad, stacked ? 0 : k, stacked ? 1 : n);
        along = (b.start + b.end) * 0.5;
        if (stacked) {
          across = value_at(m, (top + m.plots[k].lower[i]) * 0.5);
          cls = "-translate-x-1/2 -translate-y-1/2";
        } else if (m.horizontal) cls = v < 0 ? Str("-translate-x-full -translate-y-1/2 pr-1") : Str("-translate-y-1/2 pl-1");
        else cls = v < 0 ? Str("-translate-x-1/2 pt-1") : Str("-translate-x-1/2 -translate-y-full pb-1");
      } else cls = "-translate-x-1/2 -translate-y-full pb-2";
      const f64 x = m.horizontal ? across : along, y = m.horizontal ? along : 1 - across;
      return div(fmt("absolute left-(--chart-x) top-(--chart-y) whitespace-nowrap text-xs font-medium text-foreground %.*s",
                           (int)cls.len(), cls.ptr), value_text(m, v))
          ->var("--chart-x", percent(x))->var("--chart-y", percent(y))->key(i);
    })->key(k);
  });
}

// Pie values at each sector's middle, placed in px from the measured frame:
// the pie is centered, its radius half the shorter side less its hover room.
struct PieLabels {
  const ChartModel* model;
  Slice<const f64> ends;
};
inline Node* pie_labels_component(const PieLabels& p) {
  auto size = use_state(V2{});
  auto leaf = use_ref((Element*)nullptr);
  struct Watch {
    Ref<Element*> leaf; StateHandle<V2> size;
  };
  auto* watch = alloc<Watch>(1);
  *watch = {leaf, size};
  use_layout_effect(chart_callback([watch] {
    Element* el = watch->leaf.get();
    if (!el) return;
    const V2 now{el->rect.w(), el->rect.h()};
    if (watch->size.get().x != now.x || watch->size.get().y != now.y) watch->size.set(now);
    layout_observe(el, chart_callback([size = watch->size](Element* e) {
      const V2 box{e->rect.w(), e->rect.h()};
      if (size.alive() && (size.get().x != box.x || size.get().y != box.y)) size.set(box);
    }));
  }), 0);
  const ChartModel& m = *p.model;
  const V2 box = size.get();
  const f32 radius = min(box.x, box.y) * 0.5f - kPieGrow;
  Node* labels = nullptr;
  if (m.series.len && radius > 0) {
    auto values = m.series[0].values;
    const f32 along = m.hole > 0 ? (1 + m.hole) * 0.5f : 0.65f;
    labels = repeat((u32)p.ends.len, [&](u32 i) -> Node* {
      const f64 start = i ? p.ends[i - 1] : 0;
      if (!(p.ends[i] > start)) return nullptr;
      V2 at = polar_point(V2{box.x * 0.5f, box.y * 0.5f}, radius * along, (start + p.ends[i]) * 0.5);
      return div("absolute left-(--chart-x) top-(--chart-y) -translate-x-1/2 -translate-y-1/2 whitespace-nowrap "
                    "text-xs font-medium text-background", value_text(m, values[i]))
          ->var("--chart-x", fmt("%gpx", at.x))->var("--chart-y", fmt("%gpx", at.y))->key(i);
    });
  }
  return div("pointer-events-none absolute inset-0", labels)->data("slot", "chart-labels")->ref(leaf);
}

inline Node* legend(const ChartModel& m, const ChartLegendProps& p) {
  const u32 n = sectors(m.mark) ? m.count : (u32)m.series.len;
  return div(p.vertical_align == ChartLegendAlign::Top ? Str("flex flex-wrap items-center justify-center gap-4 pb-3")
                                                          : Str("flex flex-wrap items-center justify-center gap-4 pt-3"),
      repeat(n, [&](u32 i) {
        return div("flex items-center gap-1.5", p.hide_icon ? nullptr : div("size-2 shrink-0 rounded-[2px] bg-(--chart-ink)"),
                      entry_name(m, i))
            ->var("--chart-ink", entry_ink(m, i))->key(i);
      }))->data("slot", "chart-legend");
}

// Hidden copies of the value labels past horizontal bars' ends: in a gutter
// beside the frame they make it room for the widest.
template<typename F> inline Node* sizers(u32 count, F&& sizer) {
  return div("invisible flex flex-col", repeat(count, [&](u32 i) { return sizer(i); }))->aria("hidden", "true");
}

inline Node* chart(Slice<const ChartSeries> input, Slice<const Str> labels, const ChartOptions& o) {
  const Mark mark = o.mark;
  const bool polar_values = sectors(mark);
  IW_ASSERT((!polar_values || input.len <= 1) && "Pie and radial charts take one series: supply one value per sector or ring");
  const usize n = polar_values ? min(input.len, (usize)1) : input.len;
  auto* snapshot = capture_rows({input.data, n}, labels, mark, o.stacked, o.revision, o.site);
  if (!snapshot) return div(""); // verification already reported a mismatch; callers may chain attributes
  auto& data = *snapshot;
  auto series = data.series;
  const u32 count = data.count;
  TickRange ticks = nice_ticks(data.low, data.high == data.low ? 1 : data.high, 5);
  auto* look = alloc<ChartLook>(1);
  *look = o.look;
  // Names and inks: series (or pie/radial categories) resolved through the config.
  const u32 entries = polar_values ? count : (u32)n;
  Str* names = alloc<Str>(max(entries, 1u));
  Str* inks = alloc<Str>(max(entries, 1u));
  for (u32 i = 0; i < entries; ++i) {
    Str label = polar_values ? (i < data.labels.len ? data.labels[i] : Str()) : series[i].label;
    Str color = polar_values ? Str() : series[i].color;
    const auto* entry = config_entry(o.config, polar_values ? label : series[i].key);
    // A series' own label wins; a category's label is the config key, so its config label wins.
    names[i] = polar_values && entry && entry->label.len() ? str(entry->label)
             : label.len() ? label : entry && entry->label.len() ? str(entry->label)
             : polar_values ? fmt("%u", i + 1) : str(series[i].key);
    inks[i] = color.len() ? color : entry && entry->color.len() ? str(entry->color) : chart_color(i);
  }
  auto* m = alloc<ChartModel>(1);
  *m = {series, data.labels, count, mark, o.hole, o.horizontal, ticks.at(0), ticks.at(ticks.count - 1),
        data.plots, {names, entries}, {inks, entries}, look};
  const bool stacked = data.stacked;
  // Dots at the first and last samples overhang the frame: their marks bleed past it.
  const bool bleed = o.dots && (mark == Mark::Line || mark == Mark::Area);
  Shape shape{.low = m->low, .high = m->high, .inner = o.hole, .radius = o.radius, .bleed = bleed ? 4.0f : 0,
              .categories = count, .groups = stacked ? 1u : (u32)n, .mark = mark, .line = o.curve, .horizontal = o.horizontal};
  SeriesLayer layers[3];
  const u32 per_series = series_layers(o, layers);
  auto filled = [](Mark mk) { return mk == Mark::Area || mk == Mark::Bar; };
  Node* marks;
  if (polar_values && n) {
    // A mask per distinct ink holding every sector of that ink.
    u32* group = alloc<u32>(max(count, 1u));
    u32* first = alloc<u32>(max(count, 1u));
    u32 kinds = 0;
    for (u32 i = 0; i < count; ++i) {
      u32 g = 0;
      while (g < kinds && !(inks[first[g]] == inks[i])) ++g;
      if (g == kinds) first[kinds++] = i;
      group[i] = g;
    }
    u32* start = alloc<u32>(kinds + 1);
    u32* members = alloc<u32>(max(count, 1u));
    for (u32 g = 0; g <= kinds; ++g) start[g] = 0;
    for (u32 i = 0; i < count; ++i) ++start[group[i] + 1];
    for (u32 g = 0; g < kinds; ++g) start[g + 1] += start[g];
    for (u32 g = 0; g < kinds; ++g) first[g] = start[g];
    for (u32 i = 0; i < count; ++i) members[first[group[i]]++] = i;
    marks = repeat(kinds, [&](u32 g) {
      MaskInput in{shape, {{}, {}, data.ends, {}}, {members + start[g], start[g + 1] - start[g]}, inks[members[start[g]]],
                   data.generation, data.region};
      return component(mask_component, in)->key(g);
    });
  } else if (n > 1) {
    auto* rows = alloc<CompositeRow>(n * per_series);
    u32 r = 0;
    for (u32 k = 0; k < n; ++k)
      for (u32 l = 0; l < per_series; ++l)
        rows[r++] = {data.plots[k].upper, filled(layers[l].mark) ? data.plots[k].lower : Slice<const f64>{}, inks[k],
                     layers[l].mark, stacked ? 0u : k, layers[l].fade};
    marks = component(composite_component, CompositeInput{shape, {rows, r}, data.extents, data.generation, data.region});
  } else {
    marks = repeat((u32)n * per_series, [&](u32 j) {
      const u32 k = j / per_series;
      const SeriesLayer& layer = layers[j % per_series];
      Shape s = shape;
      s.group = 0; s.mark = layer.mark; s.fade = layer.fade;
      const bool fill = filled(layer.mark);
      MaskInput in{s, {data.plots[k].upper, fill ? data.plots[k].lower : Slice<const f64>{}, {},
                       layer.mark == Mark::Bar ? data.extents : Slice<const f64>{}},
                   {}, inks[k], data.generation, data.region};
      return component(mask_component, in)->key(j);
    });
  }
  marks = div(polar_values || mark == Mark::Radar ? Str("pointer-events-none absolute inset-0 animate-in fade-in-0 zoom-in-95 duration-500")
                 : bleed ? Str("pointer-events-none absolute -inset-1 animate-in fade-in-0 slide-in-from-bottom-2 duration-500")
                         : Str("pointer-events-none absolute inset-0 animate-in fade-in-0 slide-in-from-bottom-2 duration-500"),
                 marks)->data("slot", "chart-marks");
  const bool cartesian = !polar_values && mark != Mark::Radar;
  Node* axis = cartesian && (o.grid || o.axes)
      ? div("pointer-events-none absolute inset-0", value_axis(*m, ticks, o)) : nullptr;
  const bool has_categories = cartesian && o.axes && labels.len && count;
  Node* categories = has_categories && !o.horizontal
      ? div("pointer-events-none absolute inset-0", category_axis(*m)) : nullptr;
  Node* values = !o.value_labels || !count ? nullptr
      : cartesian ? div("pointer-events-none absolute inset-0", cartesian_labels(*m, stacked))->data("slot", "chart-labels")
      : mark == Mark::Pie ? component(pie_labels_component, PieLabels{m, data.ends}) : nullptr;
  Node* hover = nullptr;
  if (o.tooltip) {
    Shape grown = shape;
    grown.grow = kPieGrow;
    hover = component(overlay_component, Interaction{m, data.ends.data, bleed ? 4.0f : 0, grown, data.region});
  }
  // Which way value labels overhang single bars.
  bool positive = false, negative = false;
  if (mark == Mark::Bar && o.value_labels && !stacked)
    for (const auto& s : series)
      for (f32 v : s.values)
        if (__builtin_isfinite(v)) (v < 0 ? negative : positive) = true;
  // Dots and labels need room past the first and last samples and the top;
  // axis labels sit in gutters around the frame.
  const bool lines = mark == Mark::Line || mark == Mark::Area;
  u32 top = 0, right = 0, bottom = 0, left = 0;
  if (lines && (o.dots || o.value_labels)) top = 24, right = left = bottom = 12;
  if (mark == Mark::Bar && !o.horizontal) {
    if (positive) top = 24;
    if (negative) bottom = 24;
  }
  if (cartesian && o.axes) {
    top = max(top, 8u);
    if (o.horizontal) {
      if (!has_categories) left = max(left, 12u);
      right = max(right, 12u);
      bottom = max(bottom, 24u);
    } else {
      bottom = max(bottom, categories ? 24u : 8u);
      if (lines) right = max(right, 12u);
    }
  }
  // The left gutter holds the tick labels of vertical charts, the categories
  // of horizontal bars and room for the labels of negative horizontal bars;
  // the right one room for the labels of positive horizontal bars.
  const bool tick_gutter = cartesian && o.axes && !o.horizontal;
  const bool category_gutter = has_categories && o.horizontal;
  auto bar_label = [&](u32 i, bool below) -> Node* {
    const u32 k = i / max(count, 1u), j = i % max(count, 1u);
    if (k >= series.len || j >= series[k].values.len) return nullptr;
    const f32 v = series[k].values[j];
    if (!__builtin_isfinite(v) || (v < 0) != below) return nullptr;
    return div(below ? Str("h-0 whitespace-nowrap pr-1 text-xs font-medium") : Str("h-0 whitespace-nowrap pl-1 text-xs font-medium"),
                  value_text(*m, v))->key(i);
  };
  const u32 bar_labels = (u32)series.len * count;
  Node *before = nullptr, *after = nullptr;
  if (tick_gutter || category_gutter || (o.horizontal && negative)) {
    Node* axis_labels = tick_gutter ? repeat(ticks.count, [&](u32 i) {
          return gutter_label(value_text(*m, ticks.at(i)), 1 - value_at(*m, ticks.at(i)), i);
        })
        : category_gutter ? repeat(shown_categories(count), [&](u32 j) {
          const u32 i = shown_category(count, j);
          return gutter_label(category_text(*m, i), category_center(*m, i), i);
        })
        : nullptr;
    Node* room = o.horizontal && negative ? sizers(bar_labels, [&](u32 i) { return bar_label(i, true); }) : nullptr;
    const f32 width = axis_labels ? o.axis_width : 0;
    before = div(width > 0 ? fmt("relative shrink-0 flex flex-col w-[%gpx]", width) : Str("relative shrink-0 flex flex-col"),
                    axis_labels, room);
  }
  if (o.horizontal && positive)
    after = div("shrink-0", sizers(bar_labels, [&](u32 i) { return bar_label(i, false); }));
  Node* frame = div("relative flex-1 min-w-0", axis, hover, marks, values, categories)->data("slot", "chart-frame");
  Node* plot = div(detail::merge("relative h-48 w-full overflow-hidden", o.classes),
                      div(fmt("absolute inset-0 flex pt-[%upx] pr-[%upx] pb-[%upx] pl-[%upx]", top, right, bottom, left),
                             before, frame, after))
      ->data("slot", "chart-plot");
  Node* key = o.legend ? legend(*m, o.legend_props) : nullptr;
  Node* root = key && o.legend_props.vertical_align == ChartLegendAlign::Top ? div("text-xs", key, plot)
                                                                             : div("text-xs", plot, key);
  for (const auto& e : o.config)
    if (e.key.len() && e.color.len()) root->var(fmt("--color-%.*s", (int)e.key.len(), e.key.ptr), str(e.color));
  return root->data("slot", "chart");
}

inline LineShape line_shape(ChartCurve c) {
  return c == ChartCurve::Step ? LineShape::Step : c == ChartCurve::Natural ? LineShape::Natural : LineShape::Linear;
}

struct ChartParts {
  bool tooltip = false, legend = false;
  ChartTooltipProps tooltip_props;
  ChartLegendProps legend_props;
};
inline void add_part(ChartParts& parts, const ChartTooltip& p) { parts.tooltip = true; parts.tooltip_props = p.props; }
inline void add_part(ChartParts& parts, const ChartLegend& p) { parts.legend = true; parts.legend_props = p.props; }

inline f32 finite_nonneg(f32 v) { return __builtin_isfinite(v) && v > 0 ? v : 0; }
inline f32 finite_unit(f32 v) { return __builtin_isfinite(v) && v > 0 ? min(v, 1.0f) : 0; }

inline Node* cartesian_chart(const CartesianChartProps& p, const ChartParts& parts) {
  Mark mark = p.kind == CartesianKind::Area ? Mark::Area : p.kind == CartesianKind::Bar ? Mark::Bar : Mark::Line;
  return chart(p.series, p.labels, {
      .mark = mark, .curve = line_shape(p.curve), .radius = mark == Mark::Bar ? finite_nonneg(p.bar_radius) : 0,
      .axis_width = finite_nonneg(p.axis_width), .horizontal = mark == Mark::Bar && p.horizontal, .stacked = p.stacked,
      .gradient = mark == Mark::Area && p.fill == ChartFill::Gradient, .dots = p.dots, .value_labels = p.value_labels,
      .grid = p.grid, .axes = p.axes, .tooltip = parts.tooltip, .legend = parts.legend, .legend_props = parts.legend_props,
      .look = {parts.tooltip_props, p.value_format, p.label_format}, .config = p.config, .classes = p.classes,
      .revision = p.data_revision, .site = p.site});
}
inline Node* polar_chart(const PolarChartProps& p, const ChartParts& parts) {
  Mark mark = p.kind == PolarKind::Pie ? Mark::Pie : p.kind == PolarKind::Radar ? Mark::Radar : Mark::Radial;
  return chart(p.series, p.labels, {
      .mark = mark, .hole = mark == Mark::Pie ? finite_unit(p.inner_radius) : 0,
      .value_labels = p.value_labels, .tooltip = parts.tooltip, .legend = parts.legend, .legend_props = parts.legend_props,
      .look = {parts.tooltip_props, p.value_format, p.label_format}, .config = p.config, .classes = p.classes,
      .revision = p.data_revision, .site = p.site});
}
}  // namespace chart_detail

// Parts follow the props: chart_tooltip(...) and chart_legend(...), in any order.
template<typename... Parts> Node* CartesianChart(const CartesianChartProps& p, const Parts&... parts) {
  chart_detail::ChartParts with;
  (chart_detail::add_part(with, parts), ...);
  return chart_detail::cartesian_chart(p, with);
}
template<typename... Parts> Node* PolarChart(const PolarChartProps& p, const Parts&... parts) {
  chart_detail::ChartParts with;
  (chart_detail::add_part(with, parts), ...);
  return chart_detail::polar_chart(p, with);
}
template<typename... Parts> Node* AreaChart(CartesianChartProps p, const Parts&... parts) {
  p.kind = CartesianKind::Area;
  return CartesianChart(p, parts...);
}
template<typename... Parts> Node* BarChart(CartesianChartProps p, const Parts&... parts) {
  p.kind = CartesianKind::Bar;
  return CartesianChart(p, parts...);
}
template<typename... Parts> Node* LineChart(CartesianChartProps p, const Parts&... parts) {
  p.kind = CartesianKind::Line;
  return CartesianChart(p, parts...);
}
template<typename... Parts> Node* PieChart(PolarChartProps p, const Parts&... parts) {
  p.kind = PolarKind::Pie;
  return PolarChart(p, parts...);
}
template<typename... Parts> Node* RadarChart(PolarChartProps p, const Parts&... parts) {
  p.kind = PolarKind::Radar;
  return PolarChart(p, parts...);
}
template<typename... Parts> Node* RadialChart(PolarChartProps p, const Parts&... parts) {
  p.kind = PolarKind::Radial;
  return PolarChart(p, parts...);
}
}  // namespace iw::ui::components
