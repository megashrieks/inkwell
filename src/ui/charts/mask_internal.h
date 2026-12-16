#pragma once
#include "gfx/stroke.h"
#include "text/glyph_atlas.h"
#include "ui/charts/geometry_internal.h"
#include "ui/charts/paint_binding_internal.h"
#include "ui/tree.h"
#include "ui/region_data.h"

namespace iw::ui::charts::detail {

// Dots: a disc at each sample of a line or area series.
enum class Mark : u8 { Area, Bar, Line, Pie, Radar, Radial, Dots };

template<typename F> inline F chart_callback(F f) {
  static_assert(sizeof(F) <= sizeof(void*), "chart callbacks capture one context pointer or handle");
  return f;
}

struct Shape {
  f64 low = 0, high = 1;  // value domain
  f32 inner = 0;          // pie hole, a fraction of the radius
  f32 grow = 0;           // pie: logical px the sectors reach past their resting radius
  f32 radius = 0;         // bar corners, logical px
  f32 bleed = 0;          // logical px the element extends past the plot on each side, for edge dots
  u32 categories = 0, group = 0, groups = 1;
  Mark mark = Mark::Line;
  LineShape line = LineShape::Linear;
  bool horizontal = false;
  bool fade = false;  // the ink fades from kFadeTop at the top of the marks to kFadeBottom at their bottom
  bool operator==(const Shape&) const = default;
};
static_assert(sizeof(Shape) == 48, "Shape is a padding-free effect dependency");

// Pies rest this many logical px inside the plot, the room an emphasized sector grows into.
constexpr f32 kPieGrow = 6;

// The sample runs a mask draws. Extents: per category, the lowest and highest
// end of its stacked bar segments (a segment rounds only the ends it shares).
enum : u32 { kValues, kLower, kEnds, kExtents, kRuns };

struct MaskInput {
  Shape shape;
  Slice<const f64> runs[kRuns];
  Slice<const u32> members;  // pie and radial: the sectors of this ink
  Str color;
  u32 generation = 0;
  iw::ui::detail::Region* source = nullptr;
};

constexpr f32 kFadeTop = 0.8f, kFadeBottom = 0.1f;

template<typename T> inline bool equal_chart_slice(Slice<const T> a, Slice<const T> b) {
  if (a.len != b.len) return false;
  if (a.data == b.data || !a.len) return true;
#ifdef IW_TEST_CHART_COMPARE
  IW_TEST_CHART_COMPARE(a.len);
#endif
  return !memcmp(a.data, b.data, a.len * sizeof(T));
}

// The vertical ramp of a fading fill over its own box, ink alpha already applied.
inline u16 fade_gradient(gpu::DrawList* dl, Rect box, Color ink) {
  auto at = [ink](f32 alpha) { return Color{ink.r, ink.g, ink.b, (u8)(ink.a * alpha + 0.5f)}; };
  const gpu::GradientStop stops[] = {{0, at(kFadeTop)}, {1, at(kFadeBottom)}};
  return dl->linear_gradient(box, 180, {stops, 2});
}

// Data changes ease the marks from what they showed to the new samples. The
// clock is the mask leaf's own opacity: every data generation flips it
// between 1 and 0.999 under a CSS transition, so the anim system paces the
// frames (none while idle, a jump under reduced motion) and the progress is
// how far the opacity has moved. 0.001 of opacity rounds away in 8-bit ink.
#define IW_CHART_LEAF "pointer-events-none absolute inset-0 w-full h-full transition-opacity duration-500 ease-out "
inline Str mask_leaf_classes(u32 generation) {
  return generation & 1 ? Str(IW_CHART_LEAF "text-(--chart-ink) opacity-[0.999]") : Str(IW_CHART_LEAF "text-(--chart-ink) opacity-100");
}
inline Str composite_leaf_classes(u32 generation) {
  return generation & 1 ? Str(IW_CHART_LEAF "opacity-[0.999]") : Str(IW_CHART_LEAF "opacity-100");
}
#undef IW_CHART_LEAF
struct TweenClock {
  f32 from = 1, to = 1;
  bool running() const { return from != to; }
  // A transition started this frame: el->style is where it starts, the computed style where it ends.
  bool start(const Element* el) {
    const Style* end = computed_style(el);
    from = el->style->opacity;
    to = end ? end->opacity : from;
    return running();
  }
  f64 progress(const Element* el) {
    if (!running()) return 1;
    const f32 now = el->style->opacity;
    if (now == to) { from = to; return 1; }
    return clamp(((f64)now - from) / ((f64)to - from), 0.0, 1.0);
  }
};
inline f64 ease_value(f64 from, f64 to, f64 t) {
  const f64 d = to - from;
  return __builtin_isfinite(d) ? from + d * t : from * (1 - t) + to * t;
}
// Eases the domain alongside samples, keeping jumped samples inside the scale.
inline void ease_domain(f64 low_from, f64 high_from, f64 low_to, f64 high_to, f64 t, bool eased, bool jumped, f64* low,
                        f64* high) {
  if (t >= 1 || (jumped && !eased)) {
    *low = low_to;
    *high = high_to;
    return;
  }
  *low = ease_value(low_from, low_to, t);
  *high = ease_value(high_from, high_to, t);
  if (jumped) {
    *low = min(*low, low_to);
    *high = max(*high, high_to);
  }
}

// One eased run: a copy of what was shown, toward the current target.
struct TweenRun {
  Array<f64> from, shown;
  void start(Slice<const f64> now) {
    from.clear();
    from.append(now.data, (u32)now.len);
  }
  // Mismatched runs and missing samples jump to their targets.
  Slice<const f64> at(Slice<const f64> target, f64 t, bool* eased = nullptr, bool* jumped = nullptr) {
    if (from.len != target.len || shown.len != target.len) {
      if (jumped)
        for (f64 b : target)
          if (__builtin_isfinite(b)) {
            *jumped = true;
            break;
          }
      return target;
    }
    for (u32 i = 0; i < target.len; ++i) {
      const f64 a = from[i], b = target[i];
      if (__builtin_isfinite(a) && __builtin_isfinite(b)) {
        shown[i] = ease_value(a, b, t);
        if (eased) *eased = true;
      } else {
        shown[i] = b;
        if (jumped && __builtin_isfinite(b)) *jumped = true;
      }
    }
    return shown.slice();
  }
};

struct ChartMask : ChartMaskBinding {
  Shape shape;
  Ui* owner = nullptr;
  Ref<Element*> leaf;
  iw::ui::detail::Region* source = nullptr;
  Slice<const f64> target[kRuns];  // the snapshot's runs
  Slice<const f64> show[kRuns];    // the runs drawn: the targets, or eased toward them
  f64 low = 0, high = 1;           // the domain drawn
  Array<u32> members;
  TweenRun runs[kRuns];
  TweenClock clock;
  f64 low_from = 0, high_from = 1, progress = 1;
  u32 generation = 0;
  gfx::Path path, outline;
  Array<u8> coverage;
  RectI crop, slot;
  i32 width = 0, height = 0;
  f32 pen = 0;
  u32 epoch = 0;

  ChartMask() : ChartMaskBinding{draw} {}
  ChartMask(ChartMask&&) = default;
  ~ChartMask() {
    if (owner) {
      if (auto slot = leaf.ptr(); slot && *slot && (*slot)->cold && (*slot)->cold->control == this)
        (*slot)->cold->control = nullptr;
      iw::ui::detail::retain_region_data(*owner, source, nullptr);
    }
  }

  // Eases from what is drawn now. Call before the old snapshot is released.
  void start_tween() {
    for (u32 r = 0; r < kRuns; ++r) runs[r].start(show[r]);
    low_from = low; high_from = high;
  }
  // Sets the drawn runs t of the way from the tween's start to the targets.
  void ease(f64 t) {
    progress = t;
    bool eased = false, jumped = false;
    for (u32 r = 0; r < kRuns; ++r) {
      if (t < 1 && runs[r].shown.len != target[r].len) runs[r].shown.resize((u32)target[r].len);
      const bool on_axis = r == kValues || r == kLower;
      show[r] = t < 1 ? runs[r].at(target[r], t, on_axis ? &eased : nullptr, on_axis ? &jumped : nullptr) : target[r];
    }
    ease_domain(low_from, high_from, shape.low, shape.high, t, eased, jumped, &low, &high);
  }

  // Subpixel bars are disjoint on the category axis. Add their exact covered
  // widths to each touched device column (row for horizontal bars). A pair
  // of differences covers an arbitrarily tall interior in constant work.
  template<typename Add> void bar_deltas(i32 cols, i32 rows, Add add) {
    const bool horiz = shape.horizontal;
    const auto values = show[kValues], lower = show[kLower];
    LinearScale axis{low, high, horiz ? 0.0f : (f32)rows, horiz ? (f32)rows : 0.0f};
    for (u32 i = 0; i < values.len; ++i) {
      const f64 from = i < lower.len ? lower[i] : 0, to = values[i];
      if (!__builtin_isfinite(from) || !__builtin_isfinite(to)) continue;
      Band b = band_at(0, (f32)cols, i, shape.categories);
      f32 pad = (b.end - b.start) * 0.1f;
      b = band_at(b.start + pad, b.end - pad, shape.group, shape.groups);
      f32 a = axis.at(from), z = axis.at(to);
      f32 lo = clamp(min(a, z), 0.0f, (f32)rows), hi = clamp(max(a, z), 0.0f, (f32)rows);
      if (!(lo < hi)) continue;
      i32 first = (i32)lo, last = (i32)ceilf(hi) - 1;
      for (i32 c = max(0, (i32)b.start); c < min(cols, (i32)ceilf(b.end)); ++c) {
        f32 weight = min(b.end, (f32)c + 1) - max(b.start, (f32)c);
        i32 d = c * (rows + 1);
        if (first == last) {
          f32 area = (hi - lo) * weight;
          add(d + first, area); add(d + first + 1, -area);
        } else {
          f32 head = (first + 1 - lo) * weight, tail = (hi - last) * weight;
          add(d + first, head); add(d + first + 1, weight - head);
          add(d + last, tail - weight); add(d + last + 1, -tail);
        }
      }
    }
  }

  void dense_bars(i32 w, i32 h) {
    const bool horiz = shape.horizontal;
    const i32 cols = horiz ? h : w, rows = horiz ? w : h;
    ArenaScope scope(scratch());
    f32* delta = (f32*)arena_alloc_zero(scratch(), (usize)cols * (rows + 1) * sizeof(f32), alignof(f32));
    bar_deltas(cols, rows, [&](i32 i, f32 value) { delta[i] += value; });
    crop = {0, 0, w, h};
    coverage.resize((u32)(w * h));
    for (i32 c = 0; c < cols; ++c) {
      f32 ink = 0;
      for (i32 r = 0; r < rows; ++r) {
        ink += delta[c * (rows + 1) + r];
        coverage[(u32)(horiz ? c * w + r : r * w + c)] = (u8)(clamp(ink, 0.0f, 1.0f) * 255 + 0.5f);
      }
    }
  }

  void build(i32 w, i32 h, f32 stroke) {
#ifdef IW_TEST_CHART_MASK_BUILD
    IW_TEST_CHART_MASK_BUILD();
#endif
    width = w; height = h; pen = stroke; crop = {};
    path.clear(); outline.clear();
    const Shape& s = shape;
    const f32 unit = stroke * 0.5f;  // stroke is two device px per logical px
    const f32 bleed = s.bleed * unit;
    const f32 right = max(0.0f, w - 2 * bleed), bottom = max(0.0f, h - 2 * bleed);
    V2 center{right * 0.5f, bottom * 0.5f};
    f32 radius = min(center.x, center.y);
    const auto v = show[kValues], base = show[kLower], ends = show[kEnds], extents = show[kExtents];
    LinearScale y{low, high, bottom, 0};
    if (s.mark == Mark::Pie || s.mark == Mark::Radial) {
      if (s.mark == Mark::Pie) radius = max(0.0f, radius - kPieGrow * unit);
      for (u32 i : members) {
        if (i >= ends.len) continue;
        if (s.mark == Mark::Pie)
          sector_path(&path, center, radius * s.inner, radius + s.grow * unit, i ? ends[i - 1] : 0, ends[i]);
        else
          sector_path(&path, center, radius * ((f32)i / s.categories), radius * ((f32)(i + 1) / s.categories), 0, ends[i]);
      }
    } else if (s.mark == Mark::Radar) {
      radar_path(&path, center, {low, high, 0, radius}, v, s.categories);
    } else if (s.mark == Mark::Bar) {
      if (s.categories > (u32)(s.horizontal ? h : w)) { dense_bars(w, h); return; }
      LinearScale value = s.horizontal ? LinearScale{low, high, 0, right} : y;
      for (u32 i = 0; i < v.len; ++i) {
        const f64 from = i < base.len ? base[i] : 0, to = v[i];
        if (!__builtin_isfinite(from) || !__builtin_isfinite(to)) continue;
        Band b = band_at(0, s.horizontal ? bottom : right, i, s.categories);
        f32 pad = (b.end - b.start) * 0.1f;
        b = band_at(b.start + pad, b.end - pad, s.group, s.groups);
        // A stacked segment rounds only the ends it shares with its whole stack.
        bool low_end = true, high_end = true;
        if (2 * i + 1 < extents.len) {
          low_end = min(from, to) == extents[2 * i];
          high_end = max(from, to) == extents[2 * i + 1];
        }
        bar_path(&path, bar_rect(b, value, from, to, s.horizontal), s.radius * unit, low_end, high_end, s.horizontal);
      }
    } else if (s.mark == Mark::Dots) {
      dots_path(&path, v, {0, s.categories ? (f64)s.categories - 1 : 0, 0, right}, y, stroke * 1.5f);
    } else {
      LinearScale x{0, s.categories ? (f64)s.categories - 1 : 0, 0, right};
      series_path(&path, v, x, y, s.line, s.mark == Mark::Area, base);
    }
    const gfx::Path* ink = &path;
    if (s.mark == Mark::Line) {
      gfx::stroke_path(path, {.width = stroke, .cap = gfx::LineCap::Round, .join = gfx::LineJoin::Round},
                       gfx::kFillTolerance, &outline);
      ink = &outline;
    }
    if (!ink->points.len) return;
#ifdef IW_TEST_CHART_POINTS
    IW_TEST_CHART_POINTS(ink->points.len);
#endif
    Rect inked = intersect(gfx::bounds(*ink, {}), {-bleed, -bleed, right + bleed, bottom + bleed});
    if (inked.empty()) return;
    crop = intersect(rect_cover({inked.x0 + bleed, inked.y0 + bleed, inked.x1 + bleed, inked.y1 + bleed}), {0, 0, w, h});
    if (crop.empty()) return;
    coverage.resize((u32)(crop.w() * crop.h()));
    gfx::FillLayer layer{ink, {.e = bleed - crop.x0, .f = bleed - crop.y0}};
    gfx::fill_layers({&layer, 1}, coverage.data, crop.w(), crop.h(), crop.w());
  }

  static void draw(ChartMaskBinding* binding, const ContentPaint& cp, text::GlyphAtlas* atlas, Color color) {
    auto& m = *static_cast<ChartMask*>(binding);
    if (m.clock.running()) {
      const f64 t = m.clock.progress(cp.el);
      if (t != m.progress) { m.ease(t); m.width = 0; }
    }
    if (!color.a || cp.content.empty()) return;
    const f32 w = cp.content.w(), h = cp.content.h();
    // As with oversize icons, fit the mask to one plot; the quad still fills
    // the requested device box. Atlas eviction only recopies saved coverage.
    const f32 fit = min(1.0f, (atlas->plot - 2) / max(w, h));
    const i32 cols = max(1, (i32)roundf(w * fit)), rows = max(1, (i32)roundf(h * fit));
    f32 pen = 2 * cp.scale * fit;
    const bool rebuilt = cols != m.width || rows != m.height || pen != m.pen;
    if (rebuilt) m.build(cols, rows, pen);
    if (m.crop.empty()) return;
    const i32 cw = m.crop.w(), ch = m.crop.h();
    const bool reserve = m.epoch != atlas->epoch || cw > m.slot.w() || ch > m.slot.h();
    if (reserve) {
#ifdef IW_TEST_CHART_SLOT_RESERVE
      IW_TEST_CHART_SLOT_RESERVE();
#endif
      // A tween's crop changes every frame, and the atlas cannot free a rect: round
      // the slot up to a power of two (within the mask) so the crop grows into it.
      auto room = [](i32 v, i32 cap) { return min(cap, max(v, (i32)(1u << (32 - __builtin_clz((u32)v - 1 | 1))))); };
      const bool tween = m.clock.running();
      if (!text::atlas_alloc(atlas, tween ? room(cw, cols) : cw, tween ? room(ch, rows) : ch, &m.slot)) return;
      m.epoch = atlas->epoch;
    } else text::atlas_touch(atlas, m.slot);
    RectI texels{m.slot.x0, m.slot.y0, m.slot.x0 + cw, m.slot.y0 + ch};
    if (rebuilt || reserve) {
      u8* dst = atlas->pixels + texels.y0 * atlas->size + texels.x0;
      for (i32 y = 0; y < ch; ++y) {
        memcpy(dst, m.coverage.data + y * cw, cw);
        dst[cw] = 0;
        dst += atlas->size;
      }
      // When a crop shrinks, its filter border can lie inside the old ink.
      memset(dst, 0, (usize)cw + 1);
      atlas->dirty = unite(atlas->dirty, {texels.x0, texels.y0, texels.x1 + 1, texels.y1 + 1});
    }
    Rect dst{cp.content.x0 + w * m.crop.x0 / cols, cp.content.y0 + h * m.crop.y0 / rows,
             cp.content.x0 + w * m.crop.x1 / cols, cp.content.y0 + h * m.crop.y1 / rows};
    // A gradient spans the inked box, as an SVG gradient spans its shape's bounding box.
    const u16 fade = m.shape.fade ? fade_gradient(cp.dl, dst, color) : 0;
    gpu::Quad& quad = cp.dl->glyph(dst, texels, color, atlas->texture);
    if (m.shape.fade) cp.dl->fill_glyph_gradient(quad, fade);
  }
};

inline u64 members_hash(Slice<const u32> members) {
  u64 h = 1469598103934665603ull ^ members.len;
  for (u32 i : members) h = (h ^ i) * 1099511628211ull;
  return h;
}

inline Node* mask_component(const MaskInput& p) {
  auto state = use_ref(ChartMask{});
  auto leaf = use_ref((Element*)nullptr);
  struct Commit { Ref<ChartMask> state; Ref<Element*> leaf; MaskInput input; Ui* ui; };
  auto* commit = alloc<Commit>(1);
  *commit = {state, leaf, p, &current_ui()};
  use_layout_effect(chart_callback([commit] {
    auto* el = commit->leaf.get();
    if (!el) return;
    ChartMask& m = commit->state.get();
    const auto& input = commit->input;
    bool changed = !(m.shape == input.shape) || !equal_chart_slice<u32>(m.members.slice(), input.members);
    for (u32 r = 0; r < kRuns; ++r) changed |= !equal_chart_slice(m.target[r], input.runs[r]);
    const bool bound = el->cold && el->cold->control == static_cast<ChartMaskBinding*>(&m);
    // A new generation eases from what is drawn, before the old snapshot goes. A running
    // tween restarts too: the flipped opacity clock now runs the other way.
    if (bound && input.generation != m.generation && (changed || m.clock.running()) && m.clock.start(el)) m.start_tween();
    m.generation = input.generation;
    m.owner = commit->ui;
    m.leaf = commit->leaf;
    iw::ui::detail::retain_region_data(*m.owner, m.source, input.source);
    for (u32 r = 0; r < kRuns; ++r) m.target[r] = input.runs[r];
    if (changed || !bound) {
      if (!equal_chart_slice<u32>(m.members.slice(), input.members)) {
        m.members.clear();
        m.members.append(input.members.data, (u32)input.members.len);
      }
      m.shape = input.shape;
      m.width = 0;
      el->cold_block()->control = static_cast<ChartMaskBinding*>(&m);
      mark_dirty(el, DirtyPaint);
    }
    // Always: the drawn runs must not outlive the released snapshot.
    m.ease(m.clock.progress(el));
  }), p.shape, p.source, p.runs[kValues].data, p.runs[kLower].data, p.runs[kEnds].data, members_hash(p.members));
  return icon(mask_leaf_classes(p.generation), kChartMaskIcon)->var("--chart-ink", p.color)->aria("hidden", "true")->ref(leaf);
}
}  // namespace iw::ui::charts::detail